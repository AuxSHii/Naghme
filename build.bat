@echo off
setlocal

if not exist build mkdir build

set "SRCS=src\main.c src\platform.c src\tui.c src\audio.c src\library.c src\providers.c"

where cl >nul 2>nul
if %errorlevel%==0 (
    echo [naghme] building with msvc...
    cl /nologo /O2 /W3 /utf-8 /Isrc /Ivendor /Fe:build\naghme.exe %SRCS% ole32.lib
    goto :done
)

where gcc >nul 2>nul
if %errorlevel%==0 (
    echo [naghme] building with gcc...
    gcc -std=c11 -O2 -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8 -Isrc -Ivendor %SRCS% -o build\naghme.exe -lole32
    goto :done
)

echo [error] neither msvc (cl.exe) nor mingw (gcc.exe) found in path.
exit /b 1

:done
if %errorlevel% neq 0 (
    echo [error] build failed.
    exit /b 1
)
echo [naghme] build succeeded: build\naghme.exe
