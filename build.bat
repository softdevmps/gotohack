@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"

rem --- Find vcvarsall.bat ---
set "VCVARS="

rem Try vswhere (ships with VS 2017+ and Build Tools)
set "VW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VW%" (
    for /f "tokens=*" %%a in ('"%VW%" -latest -property installationPath 2^>nul') do (
        if exist "%%a\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%%a\VC\Auxiliary\Build\vcvarsall.bat"
    )
)

rem Fallback: check known paths
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Community"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Professional"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\Enterprise"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\BuildTools"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community"
if not defined VCVARS call :try_path "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Professional"
if not defined VCVARS call :try_path "%ProgramFiles%\Microsoft Visual Studio\2022\BuildTools"
if not defined VCVARS call :try_path "%ProgramFiles%\Microsoft Visual Studio\2022\Community"

if not defined VCVARS (
    echo [-] No se encontro Visual Studio ni Build Tools.
    echo     Instala "Build Tools for Visual Studio" desde:
    echo     https://visualstudio.microsoft.com/visual-cpp-build-tools/
    pause
    exit /b 1
)

echo [*] Usando: %VCVARS%
call "%VCVARS%" x64 >nul 2>&1

rem --- Build ---
set SRC=src\dllmain.cpp src\game.cpp src\hook.cpp src\esp.cpp src\menu.cpp src\aimbot.cpp
set INC=/Isrc
set LIBS=d3d11.lib d3d12.lib dxgi.lib d2d1.lib dwrite.lib dwmapi.lib dcomp.lib user32.lib ole32.lib
set OUT=esp_inject.dll

echo [*] Building injectable ESP...
cl /nologo /LD /EHa /O2 /std:c++17 /DUNICODE /D_UNICODE %INC% %SRC% /Fe:%OUT% /link %LIBS%

if %errorlevel% == 0 (
    echo [+] Build OK: %OUT%
    del /q *.obj *.exp *.lib 2>nul
) else (
    echo [-] Build FAILED
    pause
    exit /b 1
)
goto :eof

:try_path
if exist "%~1\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%~1\VC\Auxiliary\Build\vcvarsall.bat"
goto :eof