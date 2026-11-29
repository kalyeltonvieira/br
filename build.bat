@echo off
setlocal EnableExtensions
cd /d "%~dp0"

echo ========================================
echo   Linguagem BR - Runtime nativo C++
echo ========================================

where g++ >nul 2>nul
if errorlevel 1 (
    echo ERRO: g++ nao encontrado. Instale MinGW-w64 ou MSYS2.
    exit /b 9009
)

if not exist "build\runtime" mkdir "build\runtime"
if not exist "bin" mkdir "bin"

rem Usa o caminho informado pelo setup-msys2 quando disponível; fora da CI, deriva pelo g++.
if defined MSYS2_LOCATION (
    set "MINGW_ROOT=%MSYS2_LOCATION%\mingw64"
    set "MINGW_BIN=%MSYS2_LOCATION%\mingw64\bin\"
) else (
    set "MINGW_GXX="
    for /f "delims=" %%I in ('where g++ 2^>nul') do if not defined MINGW_GXX set "MINGW_GXX=%%I"
    if not defined MINGW_GXX (
        echo ERRO: g++ nao encontrado no PATH.
        goto :erro
    )
    for %%I in ("%MINGW_GXX%") do set "MINGW_BIN=%%~dpI"
    for %%I in ("%MINGW_BIN%..") do set "MINGW_ROOT=%%~fI"
)
rem Prioriza o compilador e as bibliotecas do mesmo prefixo MSYS2 para evitar mistura de toolchains.
set "PATH=%MINGW_BIN%;%PATH%"
set "SQLITE_DLL=%MINGW_BIN%libsqlite3-0.dll"
if not exist "%MINGW_ROOT%\include\sqlite3.h" (
    echo ERRO: sqlite3.h nao encontrado em "%MINGW_ROOT%\include".
    goto :erro
)
if not exist "%SQLITE_DLL%" (
    echo ERRO: SQLite DLL nao encontrada em "%SQLITE_DLL%".
    goto :erro
)

echo Compilando runtime/src/main.cpp...
g++ -std=c++17 -O2 -Wall -Wextra -Iruntime\include -I"%MINGW_ROOT%\include" -c runtime\src\main.cpp -o build\runtime\main.o
if errorlevel 1 goto :erro

echo Compilando servico_arquivo.cpp...
g++ -std=c++17 -O2 -Wall -Wextra -Iruntime\include -c runtime\src\servico_arquivo.cpp -o build\runtime\servico_arquivo.o
if errorlevel 1 goto :erro

echo Compilando servico_rede.cpp...
g++ -std=c++17 -O2 -Wall -Wextra -Iruntime\include -c runtime\src\servico_rede.cpp -o build\runtime\servico_rede.o
if errorlevel 1 goto :erro

echo Compilando servico_gui.cpp...
g++ -std=c++17 -O2 -Wall -Wextra -Iruntime\include -c runtime\src\servico_gui.cpp -o build\runtime\servico_gui.o
if errorlevel 1 goto :erro

echo Linkando runtime...
g++ build\runtime\main.o build\runtime\servico_arquivo.o build\runtime\servico_rede.o build\runtime\servico_gui.o -o bin\br.exe -L"%MINGW_ROOT%\lib" -lws2_32 -luser32 -lgdi32 -lsqlite3
if errorlevel 1 goto :erro

echo Copiando bibliotecas nativas para bin...
copy /Y "%SQLITE_DLL%" "bin\libsqlite3-0.dll" >nul
if errorlevel 1 goto :erro
for %%F in (libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll zlib1.dll) do (
    if exist "%MINGW_BIN%%%F" (
        copy /Y "%MINGW_BIN%%%F" "bin\%%F" >nul
        if errorlevel 1 goto :erro
    )
)

echo.
echo Build concluido: bin\br.exe
echo Testando runtime...
bin\br.exe --version
exit /b %ERRORLEVEL%

:erro
echo.
echo ERRO: build nativo nao concluido.
exit /b 1
