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

rem Descobre a raiz MINGW a partir da DLL do SQLite instalada pelo MSYS2.
set "SQLITE_DLL="
for /f "delims=" %%I in ('where libsqlite3-0.dll 2^>nul') do if not defined SQLITE_DLL set "SQLITE_DLL=%%I"
if not defined SQLITE_DLL (
    echo ERRO: libsqlite3-0.dll nao encontrada. Instale mingw-w64-x86_64-sqlite3.
    goto :erro
)
for %%I in ("%SQLITE_DLL%") do set "SQLITE_BIN=%%~dpI"
for %%I in ("%SQLITE_BIN%..") do set "MINGW_ROOT=%%~fI"
if not exist "%MINGW_ROOT%\include\sqlite3.h" (
    echo ERRO: sqlite3.h nao encontrado em "%MINGW_ROOT%\include".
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

echo Copiando biblioteca SQLite para bin...
copy /Y "%SQLITE_DLL%" "bin\libsqlite3-0.dll" >nul
if errorlevel 1 goto :erro

echo.
echo Build concluido: bin\br.exe
echo Testando runtime...
bin\br.exe --version
exit /b %ERRORLEVEL%

:erro
echo.
echo ERRO: build nativo nao concluido.
exit /b 1
