@echo off
setlocal
if exist "%~dp0bin\br.exe" (
    "%~dp0bin\br.exe" %*
    exit /b %ERRORLEVEL%
)
if exist "%~dp0dist\br.exe" (
    "%~dp0dist\br.exe" %*
    exit /b %ERRORLEVEL%
)
echo [BR] Runtime nativo nao encontrado.
echo [BR] Compile primeiro com: make -C runtime build
echo [BR] Ou execute build.bat na raiz do repositorio.
exit /b 9009
