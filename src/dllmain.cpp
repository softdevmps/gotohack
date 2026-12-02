#include "stealth.h"
#include "hook.h"
#include "menu.h"
#include "core.h"
#include "log.h"

static HMODULE g_module = NULL;

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        g_module = hModule;

        char markerPath[MAX_PATH];
        if (GetEnvironmentVariableA("USERPROFILE", markerPath, MAX_PATH))
            strcat_s(markerPath, "\\Desktop\\esp_dllmain.txt");
        else
            strcpy_s(markerPath, "C:\\Users\\Mauri\\Desktop\\esp_dllmain.txt");
        HANDLE hMarker = CreateFileA(markerPath,
            GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hMarker != INVALID_HANDLE_VALUE) {
            const char* msg = "DllMain called\r\n";
            DWORD w; WriteFile(hMarker, msg, 16, &w, NULL);
            CloseHandle(hMarker);
        }

        LogInit();
        LoadConfig();
        Log("DllMain: manual mapped, no CreateThread");

        if (!HookInit()) {
            Log("HookInit FAILED");
            LogClose();
            return TRUE;
        }
        Log("HookInit OK — Present hooked on game render thread");

        ErasePEHeaders(hModule);
    }
    return TRUE;
}
