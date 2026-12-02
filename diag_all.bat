@echo off
cd /d "%~dp0"
set "LOG=%~dp0diag_output.log"

echo ========================================= > "%LOG%"
echo   DIAGNOSTICO COMPLETO - ESP             >> "%LOG%"
echo   %date% %time%                          >> "%LOG%"
echo ========================================= >> "%LOG%"
echo.

echo [1/6] Verificando archivos necesarios...
echo. >> "%LOG%"
echo === ARCHIVOS === >> "%LOG%"

for %%F in (driver\kdmapper.exe driver\vmread.sys esp_inject.dll inject.exe inject.py) do (
    if exist "%%F" (
        echo   [OK] %%F >> "%LOG%"
    ) else (
        echo   [FALTA] %%F >> "%LOG%"
        echo   [!] FALTA: %%F
    )
)

echo. >> "%LOG%"
echo === SISTEMA === >> "%LOG%"
echo   Usuario: %USERNAME% >> "%LOG%"
echo   Desktop: %USERPROFILE%\Desktop >> "%LOG%"
echo   Arch: %PROCESSOR_ARCHITECTURE% >> "%LOG%"

echo. >> "%LOG%"
echo === SECURE BOOT / TEST SIGNING === >> "%LOG%"
bcdedit /enum {current} 2>&1 | findstr /i "testsigning" >> "%LOG%" 2>&1
if %errorlevel% neq 0 echo   (no se pudo leer bcdedit - necesita admin?) >> "%LOG%"

echo. >> "%LOG%"
echo === DRIVER SIGNATURE ENFORCEMENT === >> "%LOG%"
bcdedit /enum {current} 2>&1 | findstr /i "nointegritychecks" >> "%LOG%" 2>&1

echo. >> "%LOG%"
echo === PROCESOS DEL JUEGO === >> "%LOG%"
tasklist /FI "IMAGENAME eq DeltaForceClient-Win64-Shipping.exe" 2>&1 >> "%LOG%"
tasklist /FI "IMAGENAME eq deltaforce*" 2>&1 >> "%LOG%"

echo.
echo [2/6] Verificando Python...
echo. >> "%LOG%"
echo === PYTHON === >> "%LOG%"
where python >> "%LOG%" 2>&1
python --version >> "%LOG%" 2>&1

echo.
echo [3/6] Verificando Visual Studio / Build Tools...
echo. >> "%LOG%"
echo === BUILD TOOLS === >> "%LOG%"
set "VW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VW%" (
    echo   vswhere encontrado >> "%LOG%"
    "%VW%" -latest -property installationPath >> "%LOG%" 2>&1
) else (
    echo   [!] vswhere NO encontrado >> "%LOG%"
)

echo.
echo [4/6] Verificando SHM del driver (si esta cargado)...
echo. >> "%LOG%"
echo === SHM CHECK === >> "%LOG%"
python -I diag_shm.py >> "%LOG%" 2>&1

echo.
echo [5/6] Verificando logs anteriores...
echo. >> "%LOG%"
echo === LOGS PREVIOS === >> "%LOG%"
set "DESK=%USERPROFILE%\Desktop"
if exist "%DESK%\esp_inject.log" (
    echo   esp_inject.log EXISTE: >> "%LOG%"
    type "%DESK%\esp_inject.log" >> "%LOG%" 2>&1
) else (
    echo   esp_inject.log no existe >> "%LOG%"
)
if exist "%DESK%\esp_dllmain.txt" (
    echo   esp_dllmain.txt EXISTE >> "%LOG%"
) else (
    echo   esp_dllmain.txt no existe >> "%LOG%"
)

echo.
echo [6/6] Verificando esp_inject.dll...
echo. >> "%LOG%"
echo === DLL CHECK === >> "%LOG%"
if exist esp_inject.dll (
    for %%A in (esp_inject.dll) do echo   Size: %%~zA bytes  Modified: %%~tA >> "%LOG%"
    python -I -c "import struct; f=open('esp_inject.dll','rb'); d=f.read(2); f.close(); print('  PE magic:', 'OK' if d==b'MZ' else 'BAD')" >> "%LOG%" 2>&1
) else (
    echo   [!] esp_inject.dll NO EXISTE - necesitas compilar con build.bat >> "%LOG%"
)

echo.
echo =========================================
echo   Diagnostico guardado en: diag_output.log
echo =========================================
echo.
type "%LOG%"
echo.
pause
