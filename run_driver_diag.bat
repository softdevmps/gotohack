@echo off
cd /d "%~dp0"
set "LOG=%~dp0driver_output.log"

echo ========================================= > "%LOG%"
echo   DRIVER LOAD - Captura de errores       >> "%LOG%"
echo   %date% %time%                          >> "%LOG%"
echo ========================================= >> "%LOG%"

echo [*] Cargando driver vmread...
echo [!] Esto necesita ejecutarse como ADMINISTRADOR
echo.

echo === DRIVER OUTPUT === >> "%LOG%"
driver\kdmapper.exe driver\vmread.sys >> "%LOG%" 2>&1
set DRIVER_EXIT=%errorlevel%
echo. >> "%LOG%"
echo Exit code: %DRIVER_EXIT% >> "%LOG%"

if %DRIVER_EXIT% == 0 (
    echo [+] Driver cargado OK (exit=0)
    echo [+] Driver cargado OK >> "%LOG%"
) else (
    echo [-] Error al cargar el driver (exit=%DRIVER_EXIT%)
    echo [-] FALLO (exit=%DRIVER_EXIT%) >> "%LOG%"
)

echo.
echo === POST-LOAD SHM CHECK === >> "%LOG%"
python -I diag_shm.py >> "%LOG%" 2>&1

echo.
echo Salida guardada en: driver_output.log
echo.
type "%LOG%"
echo.
pause
