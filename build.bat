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
    gcc -std=gnu11 -O2 -Wall -Wextra ^
        -D_WIN32_WINNT=0x0A00 ^
        -DWINVER=0x0A00 ^
        -DENABLE_VIRTUAL_TERMINAL_PROCESSING=0x0004 ^
        -DDISABLE_NEWLINE_AUTO_RETURN=0x0008 ^
        src\main.c src\platform.c src\tui.c -o build\naghme.exe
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
