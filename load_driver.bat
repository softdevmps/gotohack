@echo off
cd /d "%~dp0"

echo [*] Cargando driver vmread...
echo [!] Necesitas ejecutar esto como ADMINISTRADOR
echo.

driver\kdmapper.exe driver\vmread.sys

if %errorlevel% == 0 (
    echo.
    echo [+] Driver cargado OK
    echo [*] Ahora podes ejecutar inject.bat
) else (
    echo.
    echo [-] Error al cargar el driver
    echo     Asegurate de ejecutar como Administrador
)

echo.
pause