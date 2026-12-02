@echo off
cd /d "%~dp0"

rem --- Prefer inject.exe (no Python needed) ---
if exist "inject.exe" (
    echo [*] Usando inject.exe
    inject.exe --dll esp_inject.dll
    pause
    exit /b %errorlevel%
)

rem --- Fallback: Python ---
set "PY="
if exist "..\python\python.exe" set "PY=..\python\python.exe"
if not defined PY (
    where python >nul 2>&1
    if not errorlevel 1 set "PY=python"
)
if not defined PY if exist "%LocalAppData%\Programs\Python\Python312\python.exe" set "PY=%LocalAppData%\Programs\Python\Python312\python.exe"
if not defined PY if exist "%LocalAppData%\Programs\Python\Python311\python.exe" set "PY=%LocalAppData%\Programs\Python\Python311\python.exe"

if not defined PY (
    echo [-] No se encontro inject.exe ni Python.
    pause
    exit /b 1
)

echo [*] Usando Python: %PY%
"%PY%" inject.py --dll esp_inject.dll
pause