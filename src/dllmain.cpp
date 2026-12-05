#include "stealth.h"
#include "hook.h"
#include "menu.h"
#include "core.h"
#include "log.h"

static HMODULE g_module = NULL;

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID);

extern "C" {
    typedef void (__cdecl *_PVFV)(void);
    extern _PVFV __xc_a[], __xc_z[];
}

static void WriteStepRaw(int step, const char* desc) {
    char up[MAX_PATH], path[MAX_PATH], buf[256];
    DWORD len = GetEnvironmentVariableA("USERPROFILE", up, MAX_PATH);
    if (len > 0 && len < MAX_PATH)
        wsprintfA(path, "%s\\Desktop\\esp_steps.txt", up);
    else
        wsprintfA(path, "C:\\Users\\Public\\Desktop\\esp_steps.txt");
    HANDLE h = CreateFileA(path, FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        int blen = wsprintfA(buf, "STEP %d: %s\r\n", step, desc);
        DWORD w; WriteFile(h, buf, blen, &w, NULL);
        FlushFileBuffers(h);
        CloseHandle(h);
    }
}

static DWORD WINAPI RetryHookThread(LPVOID) {
    WriteStep(80, "RetryHookThread started (proper TLS)");

    bool hookOk = false;
    __try { hookOk = HookInit(); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        char msg[128];
        wsprintfA(msg, "RetryHook EXCEPTION 0x%08X", GetExceptionCode());
        WriteStep(85, msg);
    }
    if (hookOk) {
        WriteStep(86, "RetryHook OK!");
        __try { ErasePEHeaders(g_module); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    } else {
        WriteStep(87, "RetryHook FAILED");
    }
    return 0;
}

extern "C" BOOL WINAPI _DllMainCRTStartup(HMODULE, DWORD, LPVOID);

#pragma comment(linker, "/ENTRY:SafeEntry")
extern "C" BOOL WINAPI SafeEntry(HMODULE hModule, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        char up[MAX_PATH], path[MAX_PATH];
        DWORD plen = GetEnvironmentVariableA("USERPROFILE", up, MAX_PATH);
        if (plen > 0 && plen < MAX_PATH)
            wsprintfA(path, "%s\\Desktop\\esp_steps.txt", up);
        else
            wsprintfA(path, "C:\\Users\\Public\\Desktop\\esp_steps.txt");
        DeleteFileA(path);
        WriteStepRaw(0, "SafeEntry enter");
    }

    // Try full CRT init (works on main PC where kernel thread has TLS)
    __try {
        return _DllMainCRTStartup(hModule, reason, reserved);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        if (reason == DLL_PROCESS_ATTACH) {
            char buf[128];
            wsprintfA(buf, "CRT crashed 0x%08X, calling DllMain directly", GetExceptionCode());
            WriteStepRaw(99, buf);
            // CRT failed — call DllMain directly (CRT functions still work via shared DLLs)
            __try {
                return DllMain(hModule, reason, reserved);
            } __except(EXCEPTION_EXECUTE_HANDLER) {
                wsprintfA(buf, "DllMain also crashed 0x%08X", GetExceptionCode());
                WriteStepRaw(98, buf);
            }
        }
        return TRUE;
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        __try {
            DisableThreadLibraryCalls(hModule);
            g_module = hModule;
            WriteStep(1, "DllMain enter");

            char marker_path[MAX_PATH];
            wsprintfA(marker_path, "%s\\esp_dllmain.txt", GetDesktopPath());
            HANDLE hMarker = CreateFileA(marker_path,
                GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hMarker != INVALID_HANDLE_VALUE) {
                const char* msg = "DllMain called\r\n";
                DWORD w; WriteFile(hMarker, msg, 16, &w, NULL);
                CloseHandle(hMarker);
            }
            WriteStep(2, "marker OK");

            LogInit();
            WriteStep(3, "LogInit OK");

            __try { LoadConfig(); }
            __except (EXCEPTION_EXECUTE_HANDLER) {
                WriteStep(90, "LoadConfig EXCEPTION");
            }
            WriteStep(4, "config done");

            WriteStep(5, "HookInit start");
            bool hookOk = false;
            __try { hookOk = HookInit(); }
            __except (EXCEPTION_EXECUTE_HANDLER) {
                char msg[128];
                wsprintfA(msg, "HookInit EXCEPTION 0x%08X", GetExceptionCode());
                WriteStep(6, msg);
            }

            if (hookOk) {
                WriteStep(7, "HookInit OK");
                __try { ErasePEHeaders(hModule); }
                __except (EXCEPTION_EXECUTE_HANDLER) {}
                WriteStep(8, "all done");
            } else {
                WriteStep(9, "HookInit failed -> retry on new thread");
                HANDLE hThread = CreateThread(NULL, 0, RetryHookThread, NULL, 0, NULL);
                if (hThread) CloseHandle(hThread);
            }

        } __except (EXCEPTION_EXECUTE_HANDLER) {
            char msg[128];
            wsprintfA(msg, "GLOBAL EXCEPTION 0x%08X", GetExceptionCode());
            WriteStep(100, msg);
        }
    }
    return TRUE;
}
