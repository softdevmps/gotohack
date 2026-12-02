@echo off
:: Este script necesita ejecutarse como ADMINISTRADOR
:: Click derecho -> Ejecutar como administrador

cd /d "%~dp0"

echo =========================================
echo   SETUP (Ejecutar como ADMIN)
echo =========================================
echo.

:: Verificar que somos admin
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo [!] NO estas ejecutando como Administrador!
    echo     Click derecho en este archivo -^> Ejecutar como administrador
    pause
    exit /b 1
)
echo [+] Ejecutando como Administrador

:: Crear directorio para los logs de la DLL precompilada
echo.
echo [*] Creando directorios para logs (ruta Puky hardcodeada en DLL)...
mkdir "C:\Users\Puky" 2>nul
mkdir "C:\Users\Puky\Desktop" 2>nul
mkdir "C:\Users\Puky\Desktop\DriverOrchestrator" 2>nul
mkdir "C:\Users\Puky\Desktop\DriverOrchestrator\df" 2>nul
mkdir "C:\Users\Puky\Desktop\DriverOrchestrator\df\LoaderV2" 2>nul
mkdir "C:\Users\Puky\Desktop\DriverOrchestrator\df\LoaderV2\injectable" 2>nul

if exist "C:\Users\Puky\Desktop" (
    echo [+] C:\Users\Puky\Desktop\ creado OK
    :: Give current user full control
    icacls "C:\Users\Puky" /grant "%USERNAME%:(OI)(CI)F" /T >nul 2>&1
    echo [+] Permisos configurados para %USERNAME%
) else (
    echo [-] No se pudo crear C:\Users\Puky\Desktop\
)

echo.
echo [*] Verificando estado del sistema...
echo.

:: Check test signing
echo --- Test Signing ---
bcdedit /enum {current} 2>nul | findstr /i "testsigning"
if %errorlevel% neq 0 (
    echo   [!] Test signing NO parece estar habilitado
    echo   [!] El driver puede necesitar: bcdedit /set testsigning on
    echo   [!] O deshabilitar Secure Boot en BIOS
)

:: Check driver signature enforcement
echo.
echo --- Driver Signature Enforcement ---
bcdedit /enum {current} 2>nul | findstr /i "nointegritychecks"

echo.
echo =========================================
echo   Setup completado
echo   Ahora podes ejecutar:
echo     1. run_driver_diag.bat (como Admin)
echo     2. Entrar al juego
echo     3. run_inject_diag.bat
echo =========================================
echo.
pause
