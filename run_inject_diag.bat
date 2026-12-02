@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"
set "LOG=%~dp0inject_output.log"

echo ========================================= > "%LOG%"
echo   INJECT - Captura de errores            >> "%LOG%"
echo   %date% %time%                          >> "%LOG%"
echo ========================================= >> "%LOG%"

echo [*] Verificando requisitos previos...

echo. >> "%LOG%"
echo === PRE-CHECK === >> "%LOG%"

rem Check game is running
tasklist /FI "IMAGENAME eq DeltaForceClient-Win64-Shipping.exe" 2>&1 | findstr /i "deltaforceclient" > nul 2>&1
if %errorlevel% neq 0 (
    echo [!] ADVERTENCIA: Delta Force no parece estar corriendo!
    echo [!] Delta Force NO detectado >> "%LOG%"
) else (
    echo [+] Delta Force detectado
    echo [+] Delta Force detectado >> "%LOG%"
    tasklist /FI "IMAGENAME eq DeltaForceClient-Win64-Shipping.exe" >> "%LOG%" 2>&1
)

rem Check SHM
echo. >> "%LOG%"
echo === SHM STATUS === >> "%LOG%"
python -I diag_shm.py >> "%LOG%" 2>&1

rem Check DLL
if not exist esp_inject.dll (
    echo [-] esp_inject.dll NO existe!
    echo [-] DLL falta >> "%LOG%"
    pause
    exit /b 1
)

echo.
echo [*] Ejecutando inject.exe...
echo. >> "%LOG%"
echo === INJECT OUTPUT === >> "%LOG%"

if exist "inject.exe" (
    inject.exe --dll esp_inject.dll >> "%LOG%" 2>&1
    set INJ_EXIT=!errorlevel!
) else (
    echo [!] inject.exe no encontrado, usando Python...
    echo [*] Fallback a Python >> "%LOG%"
    python -I inject.py --dll esp_inject.dll >> "%LOG%" 2>&1
    set INJ_EXIT=!errorlevel!
)

echo. >> "%LOG%"
echo Exit code: !INJ_EXIT! >> "%LOG%"

echo.
echo === POST-INJECT CHECK === >> "%LOG%"

rem Check BOTH paths (Mauri desktop + Puky desktop for precompiled DLL)
set "DESK=%USERPROFILE%\Desktop"
set "PUKY=C:\Users\Puky\Desktop"
set "MARKER_FOUND=0"
set "LOG_FOUND=0"

for %%D in ("%DESK%" "%PUKY%") do (
    if exist "%%~D\esp_dllmain.txt" (
        echo [+] DllMain marker encontrado en %%~D >> "%LOG%"
        echo [+] DllMain ejecuto OK! (%%~D)
        set "MARKER_FOUND=1"
    )
    if exist "%%~D\esp_inject.log" (
        echo. >> "%LOG%"
        echo === ESP LOG (%%~D) === >> "%LOG%"
        type "%%~D\esp_inject.log" >> "%LOG%" 2>&1
        echo [+] Log de ESP encontrado en %%~D
        set "LOG_FOUND=1"
    )
)

if "!MARKER_FOUND!"=="0" (
    echo [-] DllMain marker NO encontrado en ninguna ruta >> "%LOG%"
    echo [-] DllMain no escribio su marker (ni en %DESK% ni en %PUKY%)
)
if "!LOG_FOUND!"=="0" (
    echo [-] No hay log de ESP en ninguna ruta >> "%LOG%"
)

echo.
echo =========================================
echo   Salida completa guardada en: inject_output.log
echo =========================================
echo.
type "%LOG%"
echo.
pause
