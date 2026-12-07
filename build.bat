@echo off
setlocal

if not exist build mkdir build

set "ARCH_FLAG="
set "OUT_BIN=build\naghme.exe"
if /i "%~1"=="32" set "ARCH_FLAG=-m32" & set "OUT_BIN=build\naghme-x86.exe"
if /i "%~1"=="x86" set "ARCH_FLAG=-m32" & set "OUT_BIN=build\naghme-x86.exe"
if /i "%~1"=="64" set "ARCH_FLAG=-m64" & set "OUT_BIN=build\naghme-x64.exe"
if /i "%~1"=="x64" set "ARCH_FLAG=-m64" & set "OUT_BIN=build\naghme-x64.exe"

set "SRCS=src\main.c src\platform.c src\tui.c src\audio.c src\library.c src\providers.c"

where cl >nul 2>nul
if %errorlevel%==0 (
    echo [naghme] building with msvc...
    cl /nologo /O2 /W3 /utf-8 /Isrc /Ivendor /Fe:build\naghme.exe %SRCS% ole32.lib
    goto :done
)

where gcc >nul 2>nul
if %errorlevel%==0 (
    echo [naghme] building with gcc %ARCH_FLAG%...
    gcc -std=c11 -O2 -Wall -Wextra %ARCH_FLAG% -Isrc -Ivendor %SRCS% -o "%OUT_BIN%" -lole32
    goto :done
)

echo [error] neither msvc (cl.exe) nor mingw (gcc.exe) found in path.
exit /b 1

:done
if %errorlevel% neq 0 (
    echo [error] build failed.
    exit /b 1
)
echo [naghme] build succeeded
