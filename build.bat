@echo off
setlocal

if not exist build mkdir build

where cl >nul 2>nul
if %errorlevel%==0 (
    echo [naghme] Building with MSVC...
    cl /nologo /O2 /W3 /utf-8 /Fe:build\naghme.exe src\main.c src\platform.c src\tui.c
    goto :done
)

where gcc >nul 2>nul
if %errorlevel%==0 (
    echo [naghme] Building with GCC...
    gcc -std=c11 -O2 -Wall -Wextra src\main.c src\platform.c src\tui.c -o build\naghme.exe
    goto :done
)

echo [error] Neither MSVC (cl.exe) nor MinGW (gcc.exe) found in PATH.
exit /b 1

:done
if %errorlevel% neq 0 (
    echo [error] Build failed.
    exit /b 1
)
echo [naghme] Build succeeded: build\naghme.exe
