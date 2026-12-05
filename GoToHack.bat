@echo off
cd /d "%~dp0"

rem --- Find Python ---
set "PY="
if exist "python\python.exe" set "PY=python\python.exe"
if not defined PY (
    where python >nul 2>&1
    if not errorlevel 1 set "PY=python"
)
if not defined PY if exist "%LocalAppData%\Programs\Python\Python312\python.exe" set "PY=%LocalAppData%\Programs\Python\Python312\python.exe"
if not defined PY if exist "%LocalAppData%\Programs\Python\Python311\python.exe" set "PY=%LocalAppData%\Programs\Python\Python311\python.exe"
if not defined PY if exist "%LocalAppData%\Programs\Python\Python313\python.exe" set "PY=%LocalAppData%\Programs\Python\Python313\python.exe"

if not defined PY (
    echo [-] No se encontro Python.
    pause
    exit /b 1
)

echo [*] Python: %PY%
"%PY%" "%~dp0GoToHack.py" %*
