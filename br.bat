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
echo [BR] Compile primeiro com: build.bat
echo [BR] Ou use: python build.py (somente para construir o executavel).
exit /b 9009
