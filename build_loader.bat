@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"

rem --- Find vcvarsall.bat ---
set "VCVARS="
set "VW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VW%" (
    for /f "tokens=*" %%a in ('"%VW%" -latest -property installationPath 2^>nul') do (
        if exist "%%a\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%%a\VC\Auxiliary\Build\vcvarsall.bat"
    )
)
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Community"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Professional"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Enterprise"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\BuildTools"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community"
if not defined VCVARS call :try_path "%ProgramFiles%\Microsoft Visual Studio\2022\BuildTools"
if not defined VCVARS call :try_path "%ProgramFiles%\Microsoft Visual Studio\2022\Community"

if not defined VCVARS (
    echo [-] No se encontro Visual Studio ni Build Tools.
    pause
    exit /b 1
)

echo [*] Usando: %VCVARS%
call "%VCVARS%" x64 >nul 2>&1

echo [*] Compiling resources (embedding DLL + driver)...
rc /nologo loader.rc
if %errorlevel% neq 0 (
    echo [-] Resource compile FAILED
    pause
    exit /b 1
)

echo [*] Building GoToHack native loader...
cl /nologo /O2 /MT /EHsc /std:c++17 loader.cpp loader.res /Fe:GoToHack.exe /link advapi32.lib winhttp.lib shell32.lib

if %errorlevel% == 0 (
    echo [+] Build OK: GoToHack.exe
    del /q *.obj *.res 2>nul
    echo.
    echo     Un solo .exe con todo embebido.
    echo     Copiar GoToHack.exe a cualquier PC y listo.
) else (
    echo [-] Build FAILED
    pause
    exit /b 1
)
goto :eof

:try_path
if exist "%~1\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%~1\VC\Auxiliary\Build\vcvarsall.bat"
goto :eof
