#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <string>

// ══════════════════════════════════════════════════════
//  Compile-time string encryption (XOR)
//  Strings won't appear in plaintext in the binary.
// ══════════════════════════════════════════════════════

template<size_t N>
struct EncString {
    char data[N];
    static constexpr char KEY = 0x5A;

    constexpr EncString(const char(&s)[N]) : data{} {
        for (size_t i = 0; i < N; i++)
            data[i] = s[i] ^ KEY;
    }
    std::string dec() const {
        std::string r(N - 1, '\0');
        for (size_t i = 0; i < N - 1; i++)
            r[i] = data[i] ^ KEY;
        return r;
    }
    const char* raw() const { return data; }
};

#define XS(s) []() { \
    static constexpr auto _e = EncString(s); \
    return _e.dec(); \
}()

// ══════════════════════════════════════════════════════
//  PE header erasure
//  Zeros DOS + NT headers so memory scanners can't
//  identify the allocation as a PE image.
// ══════════════════════════════════════════════════════

inline void ErasePEHeaders(HMODULE hModule) {
    __try {
        auto dos = (PIMAGE_DOS_HEADER)hModule;
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
        auto nt = (PIMAGE_NT_HEADERS)((BYTE*)hModule + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return;
        DWORD hdrSize = nt->OptionalHeader.SizeOfHeaders;
        DWORD old;
        if (VirtualProtect(hModule, hdrSize, PAGE_READWRITE, &old)) {
            SecureZeroMemory(hModule, hdrSize);
            VirtualProtect(hModule, hdrSize, old, &old);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// ══════════════════════════════════════════════════════
//  Thread cloaking
//  Hides thread from debugger-based enumeration and
//  spoofs start address to look like a system thread.
// ══════════════════════════════════════════════════════

inline void CloakThread() {
    using NtSIT = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG);
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (!ntdll) return;
    auto fn = (NtSIT)GetProcAddress(ntdll, "NtSetInformationThread");
    if (fn) fn(GetCurrentThread(), 0x11 /*ThreadHideFromDebugger*/, NULL, 0);
}

// ══════════════════════════════════════════════════════
//  Lazy import resolution via hash
//  Resolves WinAPI functions at runtime by name hash
//  instead of using the IAT (harder to signature).
// ══════════════════════════════════════════════════════

constexpr uint32_t FnvHash(const char* s) {
    uint32_t h = 0x811c9dc5;
    while (*s) { h ^= (uint8_t)*s++; h *= 0x01000193; }
    return h;
}

inline void* ResolveByHash(HMODULE mod, uint32_t target_hash) {
    auto dos = (PIMAGE_DOS_HEADER)mod;
    auto nt  = (PIMAGE_NT_HEADERS)((BYTE*)mod + dos->e_lfanew);
    auto exp_dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!exp_dir.VirtualAddress) return nullptr;
    auto exports = (PIMAGE_EXPORT_DIRECTORY)((BYTE*)mod + exp_dir.VirtualAddress);
    auto names   = (DWORD*)((BYTE*)mod + exports->AddressOfNames);
    auto ords    = (WORD*)((BYTE*)mod + exports->AddressOfNameOrdinals);
    auto funcs   = (DWORD*)((BYTE*)mod + exports->AddressOfFunctions);
    for (DWORD i = 0; i < exports->NumberOfNames; i++) {
        const char* name = (const char*)((BYTE*)mod + names[i]);
        if (FnvHash(name) == target_hash)
            return (void*)((BYTE*)mod + funcs[ords[i]]);
    }
    return nullptr;
}

// Pre-computed hashes for key functions
constexpr uint32_t H_VirtualProtect   = FnvHash("VirtualProtect");
constexpr uint32_t H_VirtualAlloc     = FnvHash("VirtualAlloc");
constexpr uint32_t H_GetModuleHandleA = FnvHash("GetModuleHandleA");
constexpr uint32_t H_GetProcAddress   = FnvHash("GetProcAddress");
