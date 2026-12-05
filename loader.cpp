/*
 * GoToHack Native Loader v2.0
 * Reemplazo nativo de GoToHack.py — sin Python, sin PyInstaller.
 *
 * Build: build_loader.bat
 */

#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")

// Resource IDs (must match loader.rc)
#define IDR_ESP_DLL    101
#define IDR_KDMAPPER   102
#define IDR_VMREAD     103

// ══════════════════════════════════════════════════════
// CONFIG
// ══════════════════════════════════════════════════════

static const wchar_t* SERVER_HOST = L"157.245.170.123";
static const int SERVER_PORT = 7777;

// SHM protocol (must match vmread.h)
static const wchar_t* SHM_NAME  = L"Global\\GsMonShm";
static const wchar_t* EVT_REQ   = L"Global\\GsMonReq";
static const wchar_t* EVT_RESP  = L"Global\\GsMonResp";
static const DWORD SHM_SIZE     = 0x10000;
static const DWORD SHM_MAGIC    = 0x474F4C44;
static const DWORD SHM_DATA_OFF = 0x100;
static const DWORD SHM_MAX_DATA = SHM_SIZE - SHM_DATA_OFF;

#define CMD_VM_READ    1
#define CMD_VM_WRITE   3
#define CMD_VM_ALLOC   4
#define CMD_VM_FREE    5
#define CMD_VM_PROTECT 6
#define CMD_VM_THREAD  7

#define STS_IDLE  0
#define STS_DONE  2

#define PROT_RW  PAGE_READWRITE
#define PROT_RX  PAGE_EXECUTE_READ
#define PROT_RWX PAGE_EXECUTE_READWRITE

#define IMAGE_REL_BASED_DIR64_   10
#define IMAGE_REL_BASED_HIGHLOW_ 3
#define IMAGE_ORDINAL_FLAG64_    0x8000000000000000ULL
#define SECTION_MEM_EXECUTE_     0x20000000
#define SECTION_MEM_WRITE_       0x80000000

// ══════════════════════════════════════════════════════
// CONSOLE
// ══════════════════════════════════════════════════════

static void InitConsole() {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(h, &mode);
    SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}

static void banner() {
    system("cls");
    printf("\n");
    printf("  \033[36m+=======================================+\033[0m\n");
    printf("  \033[36m|\033[0m       \033[1;33mGoToHack\033[0m \033[37mLoader v2.0\033[0m          \033[36m|\033[0m\n");
    printf("  \033[36m|\033[0m       \033[90mDelta Force ESP Overlay\033[0m        \033[36m|\033[0m\n");
    printf("  \033[36m|\033[0m       \033[90mNative Edition\033[0m                 \033[36m|\033[0m\n");
    printf("  \033[36m+=======================================+\033[0m\n");
    printf("\n");
}

static void status(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    printf("  \033[90m[\033[33m*\033[90m]\033[0m ");
    vprintf(fmt, ap); printf("\n");
    va_end(ap);
}

static void success(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    printf("  \033[90m[\033[32m+\033[90m]\033[0m ");
    vprintf(fmt, ap); printf("\n");
    va_end(ap);
}

static void error(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    printf("  \033[90m[\033[31m-\033[90m]\033[0m ");
    vprintf(fmt, ap); printf("\n");
    va_end(ap);
}

static void WaitExit() {
    printf("\n  Presiona Enter para salir...");
    fflush(stdout);
    getchar();
}

// ══════════════════════════════════════════════════════
// UTILITY
// ══════════════════════════════════════════════════════

static void GetExeDir(char* dir, int maxLen) {
    GetModuleFileNameA(NULL, dir, maxLen);
    char* last = strrchr(dir, '\\');
    if (last) *(last + 1) = '\0';
}

static bool ExtractResource(int resId, const char* outPath) {
    HRSRC hRes = FindResourceA(NULL, MAKEINTRESOURCEA(resId), RT_RCDATA);
    if (!hRes) return false;
    HGLOBAL hData = LoadResource(NULL, hRes);
    if (!hData) return false;
    DWORD size = SizeofResource(NULL, hRes);
    void* data = LockResource(hData);
    if (!data || size == 0) return false;

    HANDLE h = CreateFileA(outPath, GENERIC_WRITE, 0, NULL,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w;
    WriteFile(h, data, size, &w, NULL);
    CloseHandle(h);
    return w == size;
}

static char g_tempDir[MAX_PATH] = {};

static void InitTempDir() {
    char tmp[MAX_PATH];
    GetTempPathA(MAX_PATH, tmp);
    sprintf(g_tempDir, "%sGoToHack_%lu", tmp, GetCurrentProcessId());
    CreateDirectoryA(g_tempDir, NULL);
}

static void CleanTempDir() {
    if (!g_tempDir[0]) return;
    char pat[MAX_PATH];
    sprintf(pat, "%s\\*", g_tempDir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == '.') continue;
            char fp[MAX_PATH];
            sprintf(fp, "%s\\%s", g_tempDir, fd.cFileName);
            DeleteFileA(fp);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(g_tempDir);
}

static bool RunCapture(const char* cmd, char* output, int maxLen) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hRead, hWrite;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return false;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si = {}; si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = hWrite;
    si.hStdError  = hWrite;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi = {};
    char cmdLine[512];
    sprintf(cmdLine, "cmd /c %s", cmd);

    BOOL ok = CreateProcessA(NULL, cmdLine, NULL, NULL, TRUE,
                              CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(hWrite);
    if (!ok) { CloseHandle(hRead); return false; }

    DWORD r; int total = 0;
    while (ReadFile(hRead, output + total, maxLen - total - 1, &r, NULL) && r > 0)
        total += r;
    output[total] = '\0';

    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hRead);
    return total > 0;
}

static char* TrimLine(char* s) {
    while (*s == ' ' || *s == '\t') s++;
    char* end = s + strlen(s) - 1;
    while (end > s && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n'))
        *end-- = '\0';
    return s;
}

// ══════════════════════════════════════════════════════
// MD5
// ══════════════════════════════════════════════════════

static void MD5Hash(const char* input, char* output) {
    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    BYTE hash[16]; DWORD hashLen = 16;

    CryptAcquireContextA(&hProv, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT);
    CryptCreateHash(hProv, CALG_MD5, 0, 0, &hHash);
    CryptHashData(hHash, (const BYTE*)input, (DWORD)strlen(input), 0);
    CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0);
    CryptDestroyHash(hHash);
    CryptReleaseContext(hProv, 0);

    for (int i = 0; i < 16; i++)
        sprintf(output + i * 2, "%02x", hash[i]);
    output[32] = '\0';
}

// ══════════════════════════════════════════════════════
// HWID (same logic as GoToHack.py)
// ══════════════════════════════════════════════════════

static void GetHWID(char* hwid) {
    char parts[1024] = {}; int plen = 0;

    // MachineGuid
    HKEY hKey;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography",
                       0, KEY_READ | KEY_WOW64_64KEY, &hKey) == ERROR_SUCCESS) {
        char guid[256] = {}; DWORD sz = sizeof(guid); DWORD type;
        if (RegQueryValueExA(hKey, "MachineGuid", NULL, &type,
                              (BYTE*)guid, &sz) == ERROR_SUCCESS) {
            plen += sprintf(parts + plen, "%s", guid);
        }
        RegCloseKey(hKey);
    }

    // Disk serial
    char buf[2048] = {};
    if (RunCapture("wmic diskdrive get serialnumber", buf, sizeof(buf))) {
        char* ctx = NULL;
        char* line = strtok_s(buf, "\r\n", &ctx);
        while (line) {
            char* trimmed = TrimLine(line);
            if (*trimmed && _strnicmp(trimmed, "SerialNumber", 12) != 0) {
                if (plen > 0) parts[plen++] = '|';
                plen += sprintf(parts + plen, "%s", trimmed);
                break;
            }
            line = strtok_s(NULL, "\r\n", &ctx);
        }
    }

    // Baseboard serial
    memset(buf, 0, sizeof(buf));
    if (RunCapture("wmic baseboard get serialnumber", buf, sizeof(buf))) {
        char* ctx = NULL;
        char* line = strtok_s(buf, "\r\n", &ctx);
        while (line) {
            char* trimmed = TrimLine(line);
            if (*trimmed && _strnicmp(trimmed, "SerialNumber", 12) != 0
                && strcmp(trimmed, "To be filled by O.E.M.") != 0) {
                if (plen > 0) parts[plen++] = '|';
                plen += sprintf(parts + plen, "%s", trimmed);
                break;
            }
            line = strtok_s(NULL, "\r\n", &ctx);
        }
    }

    if (plen == 0) {
        char name[256]; DWORD sz = sizeof(name);
        GetComputerNameA(name, &sz);
        strcpy(parts, name);
    }

    MD5Hash(parts, hwid);
}

// ══════════════════════════════════════════════════════
// KEY STORAGE
// ══════════════════════════════════════════════════════

static void GetConfigPath(char* path, int maxLen) {
    char appdata[MAX_PATH];
    if (GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH))
        sprintf(path, "%s\\GoToHack\\config.json", appdata);
    else
        strcpy(path, "config.json");
}

static bool LoadSavedKey(char* key, int maxLen) {
    char path[MAX_PATH]; GetConfigPath(path, MAX_PATH);
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ,
                            NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;

    char buf[512] = {}; DWORD r;
    ReadFile(h, buf, sizeof(buf) - 1, &r, NULL);
    CloseHandle(h);

    char* p = strstr(buf, "\"key\"");
    if (!p) return false;
    p = strchr(p + 5, '"');
    if (!p) return false;
    p++;
    char* end = strchr(p, '"');
    if (!end || end == p) return false;

    int len = (int)(end - p);
    if (len >= maxLen) len = maxLen - 1;
    memcpy(key, p, len);
    key[len] = '\0';
    return true;
}

static void SaveKey(const char* key) {
    char path[MAX_PATH]; GetConfigPath(path, MAX_PATH);
    char dir[MAX_PATH]; strcpy(dir, path);
    char* last = strrchr(dir, '\\');
    if (last) { *last = '\0'; CreateDirectoryA(dir, NULL); }

    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    char buf[256];
    int len = sprintf(buf, "{\"key\": \"%s\"}", key);
    DWORD w; WriteFile(h, buf, len, &w, NULL);
    CloseHandle(h);
}

// ══════════════════════════════════════════════════════
// KEY VALIDATION (HTTP)
// ══════════════════════════════════════════════════════

static bool ValidateKey(const char* key, const char* hwid, char* errBuf, int errLen) {
    char body[256];
    sprintf(body, "{\"key\":\"%s\",\"hwid\":\"%s\"}", key, hwid);

    HINTERNET hSession = WinHttpOpen(L"GTH/2.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (!hSession) { strcpy(errBuf, "WinHttpOpen failed"); return false; }

    DWORD timeout = 10000;
    WinHttpSetOption(hSession, WINHTTP_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    WinHttpSetOption(hSession, WINHTTP_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

    HINTERNET hConn = WinHttpConnect(hSession, SERVER_HOST, SERVER_PORT, 0);
    if (!hConn) {
        WinHttpCloseHandle(hSession);
        strcpy(errBuf, "no se pudo conectar al server");
        return false;
    }

    HINTERNET hReq = WinHttpOpenRequest(hConn, L"POST", L"/validate",
        NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!hReq) {
        WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSession);
        strcpy(errBuf, "request failed");
        return false;
    }

    const wchar_t* hdr = L"Content-Type: application/json";
    BOOL sent = WinHttpSendRequest(hReq, hdr, (DWORD)-1,
        (LPVOID)body, (DWORD)strlen(body), (DWORD)strlen(body), 0);
    if (!sent) {
        WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSession);
        strcpy(errBuf, "no se pudo conectar al server");
        return false;
    }

    if (!WinHttpReceiveResponse(hReq, NULL)) {
        WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSession);
        strcpy(errBuf, "server no responde");
        return false;
    }

    DWORD statusCode = 0, sz = sizeof(statusCode);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                         NULL, &statusCode, &sz, NULL);

    char resp[1024] = {}; DWORD rd, total = 0;
    while (WinHttpReadData(hReq, resp + total, sizeof(resp) - total - 1, &rd) && rd > 0)
        total += rd;

    WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSession);

    if (statusCode == 200 && strstr(resp, "true"))
        return true;

    char* ep = strstr(resp, "\"error\"");
    if (ep) {
        ep = strchr(ep + 7, '"');
        if (ep) { ep++; char* ee = strchr(ep, '"');
            if (ee) { int l = (int)(ee - ep); if (l >= errLen) l = errLen - 1;
                memcpy(errBuf, ep, l); errBuf[l] = '\0'; return false; }
        }
    }
    sprintf(errBuf, "HTTP %lu", statusCode);
    return false;
}

// ══════════════════════════════════════════════════════
// DRIVER
// ══════════════════════════════════════════════════════

static bool DriverLoaded() {
    HANDLE h = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SHM_NAME);
    if (h) { CloseHandle(h); return true; }
    return false;
}

static bool LoadDriver() {
    char kdm[MAX_PATH], vmr[MAX_PATH];

    // Extract from embedded resources
    sprintf(kdm, "%s\\kdmapper.exe", g_tempDir);
    sprintf(vmr, "%s\\vmread.sys", g_tempDir);

    if (!ExtractResource(IDR_KDMAPPER, kdm)) {
        error("No se pudo extraer kdmapper.exe"); return false;
    }
    if (!ExtractResource(IDR_VMREAD, vmr)) {
        error("No se pudo extraer vmread.sys"); return false;
    }

    status("Cargando driver...");
    char cmdLine[MAX_PATH * 2];
    sprintf(cmdLine, "\"%s\" \"%s\"", kdm, vmr);

    STARTUPINFOA si = {}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessA(NULL, cmdLine, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        error("No se pudo ejecutar kdmapper"); return false;
    }

    WaitForSingleObject(pi.hProcess, 30000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);

    if (exitCode != 0) {
        error("kdmapper fallo (exit=%lu)", exitCode); return false;
    }
    success("Driver cargado");
    Sleep(1000);
    return true;
}

// ══════════════════════════════════════════════════════
// FIND GAME
// ══════════════════════════════════════════════════════

static DWORD FindGame() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe = {}; pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"DeltaForceClient-Win64-Shipping.exe") == 0) {
                pid = pe.th32ProcessID; break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static DWORD WaitForGame() {
    status("Esperando Delta Force...");
    for (int i = 0; i < 100; i++) {
        DWORD pid = FindGame();
        if (pid) { success("Delta Force: PID %lu", pid); return pid; }
        Sleep(3000);
    }
    error("Timeout esperando el juego");
    return 0;
}

// ══════════════════════════════════════════════════════
// KERNEL BRIDGE
// ══════════════════════════════════════════════════════

class KernelBridge {
    HANDLE hMap_, hReq_, hResp_;
    BYTE*  shm_;

    void w32(DWORD off, DWORD v)    { *(DWORD*)(shm_ + off) = v; }
    void w64(DWORD off, uint64_t v) { *(uint64_t*)(shm_ + off) = v; }
    DWORD    r32(DWORD off) { return *(DWORD*)(shm_ + off); }
    uint64_t r64(DWORD off) { return *(uint64_t*)(shm_ + off); }

    bool Send(DWORD cmd, DWORD pid, uint64_t addr, DWORD size,
              DWORD prot, uint64_t param, const void* data, DWORD dataLen) {
        w32(0x04, cmd);
        w32(0x08, STS_IDLE);
        w32(0x0C, pid);
        w64(0x10, addr);
        w32(0x18, size);
        w64(0x20, param);
        w32(0x2C, prot);
        if (data && dataLen > 0) {
            DWORD n = dataLen < SHM_MAX_DATA ? dataLen : SHM_MAX_DATA;
            memcpy(shm_ + SHM_DATA_OFF, data, n);
        }
        SetEvent(hReq_);
        WaitForSingleObject(hResp_, 10000);
        return r32(0x08) == STS_DONE;
    }

public:
    bool ok;

    KernelBridge() : hMap_(0), hReq_(0), hResp_(0), shm_(0), ok(false) {
        hMap_ = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SHM_NAME);
        if (!hMap_) return;
        shm_ = (BYTE*)MapViewOfFile(hMap_, FILE_MAP_ALL_ACCESS, 0, 0, SHM_SIZE);
        if (!shm_) return;
        if (*(DWORD*)shm_ != SHM_MAGIC) return;
        hReq_  = OpenEventW(EVENT_ALL_ACCESS, FALSE, EVT_REQ);
        hResp_ = OpenEventW(EVENT_ALL_ACCESS, FALSE, EVT_RESP);
        if (!hReq_ || !hResp_) return;
        ok = true;
    }

    ~KernelBridge() {
        if (shm_)  UnmapViewOfFile(shm_);
        if (hMap_)  CloseHandle(hMap_);
        if (hReq_)  CloseHandle(hReq_);
        if (hResp_) CloseHandle(hResp_);
    }

    bool Write(DWORD pid, uint64_t addr, const void* data, DWORD size) {
        const BYTE* p = (const BYTE*)data;
        DWORD off = 0;
        while (off < size) {
            DWORD chunk = size - off;
            if (chunk > SHM_MAX_DATA) chunk = SHM_MAX_DATA;
            if (!Send(CMD_VM_WRITE, pid, addr + off, chunk, 0, 0, p + off, chunk))
                return false;
            off += chunk;
        }
        return true;
    }

    bool Read(DWORD pid, uint64_t addr, void* buf, DWORD size) {
        if (size > SHM_MAX_DATA) return false;
        if (!Send(CMD_VM_READ, pid, addr, size, 0, 0, NULL, 0)) return false;
        memcpy(buf, shm_ + SHM_DATA_OFF, size);
        return true;
    }

    uint64_t Alloc(DWORD pid, DWORD size, DWORD prot = PROT_RWX) {
        if (Send(CMD_VM_ALLOC, pid, 0, size, prot, 0, NULL, 0))
            return r64(0x20);
        return 0;
    }

    bool Free(DWORD pid, uint64_t addr) {
        return Send(CMD_VM_FREE, pid, addr, 0, 0, 0, NULL, 0);
    }

    bool Protect(DWORD pid, uint64_t addr, DWORD size, DWORD prot) {
        return Send(CMD_VM_PROTECT, pid, addr, size, prot, 0, NULL, 0);
    }

    bool RemoteThread(DWORD pid, uint64_t start, uint64_t param = 0) {
        return Send(CMD_VM_THREAD, pid, start, 0, 0, param, NULL, 0);
    }
};

// ══════════════════════════════════════════════════════
// PE PARSER
// ══════════════════════════════════════════════════════

struct PESection { char name[9]; DWORD vsize, vrva, rawSize, rawPtr, chars; };

struct PEInfo {
    DWORD numSec, sizeOfImage, sizeOfHdrs, entryRVA;
    uint64_t imageBase;
    DWORD importRVA, importSize;
    DWORD exceptRVA, exceptSize;
    DWORD relocRVA, relocSize;
    DWORD tlsRVA, tlsSize;
    PESection sec[64];
    bool valid;

    PEInfo(const BYTE* d, DWORD len) : valid(false) {
        if (len < 0x40 || *(const WORD*)d != 0x5A4D) return;
        DWORD elf = *(const DWORD*)(d + 0x3C);
        if (elf + 0x200 > len) return;
        const BYTE* fh = d + elf + 4;
        numSec = *(const WORD*)(fh + 2);
        WORD optSz = *(const WORD*)(fh + 16);
        const BYTE* oh = fh + 20;
        imageBase   = *(const uint64_t*)(oh + 24);
        sizeOfImage = *(const DWORD*)(oh + 56);
        sizeOfHdrs  = *(const DWORD*)(oh + 60);
        entryRVA    = *(const DWORD*)(oh + 16);
        const BYTE* dd = oh + 112;
        importRVA = *(const DWORD*)(dd+8);  importSize = *(const DWORD*)(dd+12);
        exceptRVA = *(const DWORD*)(dd+24); exceptSize = *(const DWORD*)(dd+28);
        relocRVA  = *(const DWORD*)(dd+40); relocSize  = *(const DWORD*)(dd+44);
        tlsRVA    = *(const DWORD*)(dd+72); tlsSize    = *(const DWORD*)(dd+76);
        if (numSec > 64) numSec = 64;
        const BYTE* s0 = oh + optSz;
        for (DWORD i = 0; i < numSec; i++) {
            const BYTE* s = s0 + i * 40;
            memcpy(sec[i].name, s, 8); sec[i].name[8] = '\0';
            sec[i].vsize   = *(const DWORD*)(s + 8);
            sec[i].vrva    = *(const DWORD*)(s + 12);
            sec[i].rawSize = *(const DWORD*)(s + 16);
            sec[i].rawPtr  = *(const DWORD*)(s + 20);
            sec[i].chars   = *(const DWORD*)(s + 36);
        }
        valid = true;
    }
};

// ══════════════════════════════════════════════════════
// INJECTION
// ══════════════════════════════════════════════════════

static DWORD SecProt(DWORD c) {
    bool x = (c & SECTION_MEM_EXECUTE_) != 0;
    bool w = (c & SECTION_MEM_WRITE_) != 0;
    if (x && w) return PROT_RWX;
    if (x) return PROT_RX;
    return PROT_RW;
}

static void DoRelocs(BYTE* img, PEInfo& pe, int64_t delta) {
    if (!pe.relocRVA || delta == 0) return;
    DWORD off = pe.relocRVA;
    while (off < pe.relocRVA + pe.relocSize) {
        DWORD bRVA  = *(DWORD*)(img + off);
        DWORD bSize = *(DWORD*)(img + off + 4);
        if (bSize == 0) break;
        int n = (bSize - 8) / 2;
        for (int i = 0; i < n; i++) {
            WORD entry = *(WORD*)(img + off + 8 + i * 2);
            BYTE type = entry >> 12;
            WORD eoff = entry & 0xFFF;
            DWORD rva = bRVA + eoff;
            if (type == IMAGE_REL_BASED_DIR64_)
                *(uint64_t*)(img + rva) += delta;
            else if (type == IMAGE_REL_BASED_HIGHLOW_)
                *(DWORD*)(img + rva) += (DWORD)delta;
        }
        off += bSize;
    }
}

static bool DoImports(BYTE* img, PEInfo& pe) {
    if (!pe.importRVA) return true;
    DWORD off = pe.importRVA;
    bool anyFail = false;
    while (true) {
        DWORD iltRVA  = *(DWORD*)(img + off);
        DWORD nameRVA = *(DWORD*)(img + off + 12);
        DWORD iatRVA  = *(DWORD*)(img + off + 16);
        if (nameRVA == 0) break;

        const char* dll = (const char*)(img + nameRVA);
        HMODULE mod = GetModuleHandleA(dll);
        if (!mod) mod = LoadLibraryA(dll);
        if (!mod) {
            error("Import DLL no encontrada: %s", dll);
            anyFail = true; off += 20; continue;
        }

        DWORD tOff = iatRVA;
        DWORD oOff = iltRVA ? iltRVA : iatRVA;
        while (true) {
            uint64_t tv = *(uint64_t*)(img + oOff);
            if (tv == 0) break;
            FARPROC fn;
            if (tv & IMAGE_ORDINAL_FLAG64_)
                fn = GetProcAddress(mod, MAKEINTRESOURCEA(tv & 0xFFFF));
            else {
                DWORD hRVA = (DWORD)(tv & 0x7FFFFFFF);
                fn = GetProcAddress(mod, (const char*)(img + hRVA + 2));
            }
            if (fn)
                *(uint64_t*)(img + tOff) = (uint64_t)fn;
            tOff += 8; oOff += 8;
        }
        off += 20;
    }
    return !anyFail;
}

struct CaveInfo { uint64_t addr; BYTE orig[16]; const char* mod; };

static bool FindCave(CaveInfo* c, int minSz = 16) {
    const char* mods[] = { "kernel32.dll", "ntdll.dll", "kernelbase.dll" };
    for (int m = 0; m < 3; m++) {
        HMODULE mod = GetModuleHandleA(mods[m]);
        if (!mod) continue;
        BYTE* base = (BYTE*)mod;
        DWORD elf = *(DWORD*)(base + 0x3C);
        WORD nSec = *(WORD*)(base + elf + 6);
        WORD optSz = *(WORD*)(base + elf + 20);
        for (int si = 0; si < nSec; si++) {
            BYTE* s = base + elf + 24 + optSz + si * 40;
            DWORD vsz = *(DWORD*)(s + 8);
            DWORD vrva = *(DWORD*)(s + 12);
            DWORD ch = *(DWORD*)(s + 36);
            if (!(ch & 0x20000000)) continue;
            BYTE* sec = base + vrva;
            int bStart = 0, bLen = 0, rStart = 0, rLen = 0;
            for (DWORD j = 0; j < vsz; j++) {
                if (sec[j] == 0xCC || sec[j] == 0x00) {
                    if (rLen == 0) rStart = j;
                    rLen++;
                    if (rLen > bLen) { bStart = rStart; bLen = rLen; }
                } else rLen = 0;
            }
            if (bLen >= minSz) {
                c->addr = (uint64_t)(sec + bStart);
                memcpy(c->orig, sec + bStart, minSz);
                c->mod = mods[m];
                return true;
            }
        }
    }
    return false;
}

static bool WriteRem(KernelBridge& kb, DWORD pid, uint64_t addr,
                      const void* data, DWORD size) {
    if (kb.Write(pid, addr, data, size)) return true;
    HANDLE h = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!h) return false;
    SIZE_T w;
    BOOL r = WriteProcessMemory(h, (LPVOID)addr, data, size, &w);
    CloseHandle(h);
    return r != FALSE;
}

static uint64_t AllocRem(KernelBridge& kb, DWORD pid, DWORD size,
                          DWORD prot = PROT_RWX) {
    uint64_t a = kb.Alloc(pid, size, prot);
    if (a) return a;
    HANDLE h = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!h) return 0;
    LPVOID p = VirtualAllocEx(h, NULL, size, MEM_COMMIT | MEM_RESERVE, prot);
    CloseHandle(h);
    return (uint64_t)p;
}

static bool Inject(DWORD pid, const char* dllPath) {
    char up[MAX_PATH] = {};
    GetEnvironmentVariableA("USERPROFILE", up, MAX_PATH);
    if (!up[0]) strcpy(up, "C:\\Users\\Public");

    char tmp[MAX_PATH];
    sprintf(tmp, "%s\\Desktop\\esp_dllmain.txt", up); DeleteFileA(tmp);
    sprintf(tmp, "%s\\Desktop\\esp_inject.log", up);  DeleteFileA(tmp);
    sprintf(tmp, "%s\\Desktop\\esp_steps.txt", up);   DeleteFileA(tmp);

    // Read DLL
    HANDLE hFile = CreateFileA(dllPath, GENERIC_READ, FILE_SHARE_READ,
                                NULL, OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE) { error("No se pudo abrir la DLL"); return false; }
    DWORD fileSz = GetFileSize(hFile, NULL);
    BYTE* raw = (BYTE*)malloc(fileSz);
    DWORD rd; ReadFile(hFile, raw, fileSz, &rd, NULL);
    CloseHandle(hFile);

    PEInfo pe(raw, fileSz);
    if (!pe.valid) { error("PE invalido"); free(raw); return false; }

    KernelBridge kb;
    if (!kb.ok) { error("Driver no disponible"); free(raw); return false; }

    // Alloc remote
    uint64_t base = AllocRem(kb, pid, pe.sizeOfImage, PROT_RWX);
    if (!base) { error("Alloc fallo"); free(raw); return false; }

    // Map sections
    BYTE* img = (BYTE*)calloc(1, pe.sizeOfImage);
    memcpy(img, raw, pe.sizeOfHdrs);
    for (DWORD i = 0; i < pe.numSec; i++) {
        DWORD cp = pe.sec[i].rawSize < pe.sec[i].vsize ? pe.sec[i].rawSize : pe.sec[i].vsize;
        if (cp > 0 && pe.sec[i].rawPtr > 0)
            memcpy(img + pe.sec[i].vrva, raw + pe.sec[i].rawPtr, cp);
    }

    DoRelocs(img, pe, (int64_t)(base - pe.imageBase));
    DoImports(img, pe);

    // TLS
    uint64_t tlsData = 0, tlsIdx = 0;
    if (pe.tlsRVA && pe.tlsSize) {
        uint64_t tStart = *(uint64_t*)(img + pe.tlsRVA);
        uint64_t tEnd   = *(uint64_t*)(img + pe.tlsRVA + 8);
        tlsIdx = *(uint64_t*)(img + pe.tlsRVA + 16);
        DWORD tZero = *(DWORD*)(img + pe.tlsRVA + 32);
        DWORD tplSz = (DWORD)(tEnd - tStart);
        DWORD totalSz = tplSz + tZero;
        if (totalSz > 0 && tStart >= base) {
            DWORD tplOff = (DWORD)(tStart - base);
            BYTE* td = (BYTE*)calloc(1, totalSz);
            memcpy(td, img + tplOff, tplSz);
            tlsData = AllocRem(kb, pid, totalSz > 256 ? totalSz : 256, PROT_RW);
            if (tlsData) {
                WriteRem(kb, pid, tlsData, td, totalSz);
                status("TLS: %u bytes", totalSz);
            }
            free(td);
        }
    }

    // Write image
    if (!WriteRem(kb, pid, base, img, pe.sizeOfImage)) {
        error("Write fallo"); free(img); free(raw); return false;
    }
    status("Imagen mapeada (%u bytes)", pe.sizeOfImage);

    // Section protections
    for (DWORD i = 0; i < pe.numSec; i++)
        kb.Protect(pid, base + pe.sec[i].vrva, pe.sec[i].vsize, SecProt(pe.sec[i].chars));

    // Code cave
    CaveInfo cave = {};
    if (!FindCave(&cave)) { error("No code cave"); free(img); free(raw); return false; }

    // Flag
    uint64_t flag = AllocRem(kb, pid, 16, PROT_RW);
    if (!flag) { error("Flag alloc fallo"); free(img); free(raw); return false; }
    BYTE zeros[16] = {};
    WriteRem(kb, pid, flag, zeros, 16);

    // Resolve helpers
    uint64_t entry = base + pe.entryRVA;
    HMODULE hNt = GetModuleHandleA("ntdll.dll");
    HMODULE hK  = GetModuleHandleA("kernel32.dll");
    uint64_t rtlAft    = hNt ? (uint64_t)GetProcAddress(hNt, "RtlAddFunctionTable") : 0;
    uint64_t tlsAlloc  = hK  ? (uint64_t)GetProcAddress(hK, "TlsAlloc") : 0;
    uint64_t tlsSetVal = hK  ? (uint64_t)GetProcAddress(hK, "TlsSetValue") : 0;

    // Build shellcode
    BYTE sc[512]; int p = 0;
    #define E(b)   sc[p++]=(BYTE)(b)
    #define E4(v)  do{*(DWORD*)(sc+p)=(DWORD)(v);p+=4;}while(0)
    #define E8(v)  do{*(uint64_t*)(sc+p)=(uint64_t)(v);p+=8;}while(0)

    E(0x48);E(0x83);E(0xEC);E(0x28);           // sub rsp,0x28

    E(0x48);E(0xB8);E8(flag);                   // mov rax, flag
    E(0xC7);E(0x00);E4(0xAAAA);                 // mov [rax], 0xAAAA

    if (pe.exceptRVA && pe.exceptSize && rtlAft) {
        E(0x48);E(0xB9);E8(base + pe.exceptRVA);
        E(0xBA);E4(pe.exceptSize / 12);
        E(0x49);E(0xB8);E8(base);
        E(0x48);E(0xB8);E8(rtlAft);
        E(0xFF);E(0xD0);
    }

    if (tlsData && tlsIdx && tlsAlloc && tlsSetVal) {
        E(0x48);E(0xB8);E8(tlsAlloc);           // mov rax, TlsAlloc
        E(0xFF);E(0xD0);                         // call rax
        E(0x48);E(0xB9);E8(tlsIdx);             // mov rcx, &tls_index
        E(0x89);E(0x01);                         // mov [rcx], eax
        E(0x89);E(0xC1);                         // mov ecx, eax
        E(0x48);E(0xBA);E8(tlsData);            // mov rdx, tls_data
        E(0x48);E(0xB8);E8(tlsSetVal);          // mov rax, TlsSetValue
        E(0xFF);E(0xD0);                         // call rax
    }

    E(0x48);E(0xB9);E8(base);                   // rcx = hModule
    E(0x48);E(0xC7);E(0xC2);E4(1);             // rdx = DLL_PROCESS_ATTACH
    E(0x4D);E(0x31);E(0xC0);                    // r8 = 0
    E(0x48);E(0xB8);E8(entry);                  // rax = entry
    E(0xFF);E(0xD0);                             // call rax

    E(0x48);E(0xB8);E8(flag);                   // mov rax, flag
    E(0xC7);E(0x00);E4(1);                      // mov [rax], 1
    E(0x48);E(0x83);E(0xC4);E(0x28);           // add rsp,0x28
    E(0xC3);                                     // ret

    int scLen = p;

    uint64_t scAddr = AllocRem(kb, pid, scLen + 64, PROT_RWX);
    if (!scAddr) { error("SC alloc fallo"); free(img); free(raw); return false; }
    WriteRem(kb, pid, scAddr, sc, scLen);

    // Trampoline -> code cave
    BYTE tramp[14];
    tramp[0] = 0xFF; tramp[1] = 0x25;
    *(DWORD*)(tramp + 2) = 0;
    *(uint64_t*)(tramp + 6) = scAddr;

    uint64_t cavePage = cave.addr & ~0xFFFULL;
    kb.Protect(pid, cavePage, 0x1000, PROT_RWX);
    WriteRem(kb, pid, cave.addr, tramp, 14);
    kb.Protect(pid, cavePage, 0x1000, PROT_RX);

    status("Code cave en %s", cave.mod);
    status("Creando thread...");

    bool threadOk = kb.RemoteThread(pid, cave.addr, 0);
    if (!threadOk) {
        status("Kernel thread fallo, probando CRT...");
        HANDLE hProc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
        if (hProc) {
            DWORD tid;
            HANDLE hT = CreateRemoteThread(hProc, NULL, 0,
                (LPTHREAD_START_ROUTINE)cave.addr, NULL, 0, &tid);
            CloseHandle(hProc);
            if (hT) { CloseHandle(hT); threadOk = true;
                success("Thread via CRT (tid=%lu)", tid); }
        }
        if (!threadOk) {
            error("Thread fallo"); free(img); free(raw); return false;
        }
    } else {
        success("Thread creado (kernel)");
    }

    // Wait for result
    char stepsPath[MAX_PATH], markerPath[MAX_PATH];
    sprintf(stepsPath, "%s\\Desktop\\esp_steps.txt", up);
    sprintf(markerPath, "%s\\Desktop\\esp_dllmain.txt", up);

    bool ok = false, alive = false;
    for (int i = 0; i < 100; i++) {
        Sleep(200);
        BYTE buf[16];
        if (kb.Read(pid, flag, buf, 16)) {
            DWORD fv = *(DWORD*)buf;
            if (fv == 0xAAAA && !alive) {
                alive = true;
                status("Thread VIVO - DllMain ejecutando...");
            }
            if (fv == 1) { ok = true; break; }
        }
        if (GetFileAttributesA(stepsPath) != INVALID_FILE_ATTRIBUTES ||
            GetFileAttributesA(markerPath) != INVALID_FILE_ATTRIBUTES) {
            ok = true; break;
        }
    }

    if (!ok) {
        BYTE buf[16] = {}; kb.Read(pid, flag, buf, 16);
        DWORD fv = *(DWORD*)buf;
        if (fv == 0) error("Thread NUNCA ejecuto (flag=0) - ACE lo mato?");
        else if (fv == 0xAAAA) error("DllMain CRASHEO o colgo (flag=0xAAAA)");
        else error("Flag desconocido: 0x%X", fv);
    }

    // Show diagnostic steps
    Sleep(500);
    if (GetFileAttributesA(stepsPath) != INVALID_FILE_ATTRIBUTES) {
        printf("\n"); status("Diagnostic steps:");
        HANDLE hS = CreateFileA(stepsPath, GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (hS != INVALID_HANDLE_VALUE) {
            char sbuf[4096] = {}; DWORD sr;
            ReadFile(hS, sbuf, sizeof(sbuf) - 1, &sr, NULL);
            CloseHandle(hS);
            char* ctx = NULL;
            char* ln = strtok_s(sbuf, "\r\n", &ctx);
            while (ln) { printf("      %s\n", ln); ln = strtok_s(NULL, "\r\n", &ctx); }
        }
    }

    // Restore cave
    kb.Protect(pid, cavePage, 0x1000, PROT_RWX);
    WriteRem(kb, pid, cave.addr, cave.orig, 16);
    kb.Protect(pid, cavePage, 0x1000, PROT_RX);

    kb.Free(pid, flag);
    kb.Free(pid, scAddr);
    free(img); free(raw);
    return ok;
}

// ══════════════════════════════════════════════════════
// MAIN
// ══════════════════════════════════════════════════════

int main() {
    InitConsole();
    banner();

    if (!IsUserAnAdmin()) {
        error("Ejecuta como ADMINISTRADOR");
        error("Click derecho -> Ejecutar como administrador");
        WaitExit(); return 1;
    }

    InitTempDir();

    // HWID
    char hwid[33];
    GetHWID(hwid);
    status("HWID: %.8s...%.8s", hwid, hwid + 24);

    // Key
    char key[128] = {}, saved[128] = {};
    if (LoadSavedKey(saved, sizeof(saved))) {
        printf("  \033[90m    Key guardada: %.8s...\033[0m\n", saved);
        printf("  Usar key guardada? [S/n]: ");
        fflush(stdout);
        char ch[16] = {}; fgets(ch, sizeof(ch), stdin);
        ch[strcspn(ch, "\r\n")] = '\0';
        if (ch[0] == '\0' || ch[0] == 's' || ch[0] == 'S' ||
            ch[0] == 'y' || ch[0] == 'Y')
            strcpy(key, saved);
        else {
            printf("  Ingresa tu key: "); fflush(stdout);
            fgets(key, sizeof(key), stdin);
            key[strcspn(key, "\r\n")] = '\0';
        }
    } else {
        printf("  \033[33mIngresa tu key:\033[0m "); fflush(stdout);
        fgets(key, sizeof(key), stdin);
        key[strcspn(key, "\r\n")] = '\0';
    }

    if (!key[0]) { error("Key vacia"); CleanTempDir(); WaitExit(); return 1; }

    // Validate
    status("Validando key...");
    char err[256] = {};
    if (!ValidateKey(key, hwid, err, sizeof(err))) {
        error("Key invalida: %s", err); CleanTempDir(); WaitExit(); return 1;
    }
    success("Key valida!");
    SaveKey(key);

    // Driver
    if (DriverLoaded()) {
        success("Driver ya cargado");
    } else {
        if (!LoadDriver()) { CleanTempDir(); WaitExit(); return 1; }
        if (!DriverLoaded()) { error("Driver no disponible"); CleanTempDir(); WaitExit(); return 1; }
    }

    // Game
    DWORD pid = FindGame();
    if (!pid) pid = WaitForGame();
    else success("Delta Force: PID %lu", pid);
    if (!pid) { CleanTempDir(); WaitExit(); return 1; }

    // Extract DLL from embedded resource
    char dll[MAX_PATH];
    sprintf(dll, "%s\\esp_inject.dll", g_tempDir);
    if (!ExtractResource(IDR_ESP_DLL, dll)) {
        error("No se pudo extraer esp_inject.dll");
        CleanTempDir(); WaitExit(); return 1;
    }

    // Inject
    printf("\n");
    status("Inyectando...");
    bool injected = Inject(pid, dll);

    // Clean ALL traces
    CleanTempDir();
    char up2[MAX_PATH] = {};
    GetEnvironmentVariableA("USERPROFILE", up2, MAX_PATH);
    if (up2[0]) {
        char fp[MAX_PATH];
        sprintf(fp, "%s\\Desktop\\esp_steps.txt", up2);    DeleteFileA(fp);
        sprintf(fp, "%s\\Desktop\\esp_dllmain.txt", up2);  DeleteFileA(fp);
        sprintf(fp, "%s\\Desktop\\esp_inject.log", up2);   DeleteFileA(fp);
    }

    if (injected) {
        printf("\n");
        printf("  \033[1;32m======================================\033[0m\n");
        printf("  \033[1;32m  GoToHack ACTIVO - Buena partida!\033[0m\n");
        printf("  \033[1;32m======================================\033[0m\n");
    } else {
        printf("\n");
        error("Inyeccion fallo");
    }

    WaitExit();
    return 0;
}
