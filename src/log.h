#pragma once
#include <windows.h>

inline HANDLE g_logHandle = INVALID_HANDLE_VALUE;

inline void LogInit() {
    char path[MAX_PATH];
    if (GetEnvironmentVariableA("USERPROFILE", path, MAX_PATH)) {
        strcat_s(path, "\\Desktop\\esp_inject.log");
    } else {
        strcpy_s(path, "C:\\Users\\Mauri\\Desktop\\esp_inject.log");
    }
    g_logHandle = CreateFileA(path,
        GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

inline void LogClose() {
    if (g_logHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(g_logHandle);
        g_logHandle = INVALID_HANDLE_VALUE;
    }
}

inline void Log(const char* fmt, ...) {
    if (g_logHandle == INVALID_HANDLE_VALUE) return;
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int len = vsprintf_s(buf, sizeof(buf) - 2, fmt, args);
    va_end(args);
    if (len < 0) len = 0;
    buf[len] = '\n';
    DWORD written;
    WriteFile(g_logHandle, buf, len + 1, &written, NULL);
    FlushFileBuffers(g_logHandle);
}
