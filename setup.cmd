@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul 2>&1

set "ROOT=%~dp0"
set "TOOLS_DIR=%ROOT%tools"
set "DEPS_DIR=%ROOT%deps"
set "TEMP_DIR=%ROOT%.temp"

set "TEMP=%TEMP_DIR%"
set "TMP=%TEMP_DIR%"

set "W64_VER=1.23.0"
set "W64_URL=https://github.com/skeeto/w64devkit/releases/download/v%W64_VER%/w64devkit-%W64_VER%.zip"
set "W64_ARCHIVE=%TEMP_DIR%\w64devkit-%W64_VER%.zip"
set "W64_SHA256=5c7dce6762be3e0dba648a9317790444c0e2f1ef3e677315c115727d7a549539"

set "RAYLIB_VER=5.5"
set "RAYLIB_URL=https://github.com/raysan5/raylib/archive/refs/tags/%RAYLIB_VER%.tar.gz"
set "RAYLIB_ARCHIVE=%TEMP_DIR%\raylib-%RAYLIB_VER%.tar.gz"
set "RAYLIB_SHA256=aea98ecf5bc5c5e0b789a76de0083a21a70457050ea4cc2aec7566935f5e258e"

echo ========================================================================
echo   APEX DEATHMATCH - Installation locale portable (0 trace Windows)
echo ========================================================================
echo Dossier racine : %ROOT%
echo.

where curl.exe >nul 2>&1
if errorlevel 1 (
    echo [ERREUR] curl.exe est introuvable. Windows 10/11 natif est requis.
    exit /b 1
)

where tar.exe >nul 2>&1
if errorlevel 1 (
    echo [ERREUR] tar.exe est introuvable. Windows 10/11 natif est requis.
    exit /b 1
)

where certutil.exe >nul 2>&1
if errorlevel 1 (
    echo [ERREUR] certutil.exe est introuvable pour la verification SHA256.
    exit /b 1
)

if not exist "%TOOLS_DIR%" mkdir "%TOOLS_DIR%"
if not exist "%DEPS_DIR%" mkdir "%DEPS_DIR%"
if not exist "%TEMP_DIR%" mkdir "%TEMP_DIR%"

:: --- 1. w64devkit ---
if exist "%TOOLS_DIR%\w64devkit\bin\g++.exe" (
    echo [OK] w64devkit deja present dans tools\w64devkit
) else (
    echo [1/2] Telechargement de w64devkit v%W64_VER%...
    "%SystemRoot%\System32\curl.exe" -fL --retry 3 -o "%W64_ARCHIVE%" "%W64_URL%"
    if errorlevel 1 (
        echo [ERREUR] Echec du telechargement de w64devkit.
        exit /b 1
    )
    call :VerifySha256 "%W64_ARCHIVE%" "%W64_SHA256%"
    if errorlevel 1 (
        del /f /q "%W64_ARCHIVE%" >nul 2>&1
        exit /b 1
    )
    echo Extraction de w64devkit dans tools\...
    "%SystemRoot%\System32\tar.exe" -xf "%W64_ARCHIVE%" -C "%TOOLS_DIR%"
    if errorlevel 1 (
        echo [ERREUR] Echec de l'extraction de w64devkit.
        exit /b 1
    )
    del /f /q "%W64_ARCHIVE%" >nul 2>&1
    if not exist "%TOOLS_DIR%\w64devkit\bin\g++.exe" (
        echo [ERREUR] g++.exe introuvable apres extraction dans tools\w64devkit\bin\.
        exit /b 1
    )
    echo [OK] w64devkit installe localement.
)
echo.

:: --- 2. raylib ---
if exist "%DEPS_DIR%\raylib-%RAYLIB_VER%\src\raylib.h" (
    echo [OK] raylib %RAYLIB_VER% deja present dans deps\raylib-%RAYLIB_VER%
) else (
    echo [2/2] Telechargement de raylib %RAYLIB_VER%...
    "%SystemRoot%\System32\curl.exe" -fL --retry 3 -o "%RAYLIB_ARCHIVE%" "%RAYLIB_URL%"
    if errorlevel 1 (
        echo [ERREUR] Echec du telechargement de raylib.
        exit /b 1
    )
    call :VerifySha256 "%RAYLIB_ARCHIVE%" "%RAYLIB_SHA256%"
    if errorlevel 1 (
        del /f /q "%RAYLIB_ARCHIVE%" >nul 2>&1
        exit /b 1
    )
    echo Extraction de raylib dans deps\...
    "%SystemRoot%\System32\tar.exe" -xf "%RAYLIB_ARCHIVE%" -C "%DEPS_DIR%"
    if errorlevel 1 (
        echo [ERREUR] Echec de l'extraction de raylib.
        exit /b 1
    )
    del /f /q "%RAYLIB_ARCHIVE%" >nul 2>&1
    if not exist "%DEPS_DIR%\raylib-%RAYLIB_VER%\src\raylib.h" (
        echo [ERREUR] raylib.h introuvable apres extraction dans deps\raylib-%RAYLIB_VER%\src\.
        exit /b 1
    )
    echo [OK] raylib %RAYLIB_VER% installe localement.
)

echo.
echo ========================================================================
echo   Setup termine avec succes ! Lancez maintenant : build.cmd
echo ========================================================================
exit /b 0

:VerifySha256
set "VFILE=%~1"
set "EXPECTED=%~2"
set "ACTUAL="
for /f "skip=1 delims=" %%H in ('certutil.exe -hashfile "%VFILE%" SHA256') do (
    if not defined ACTUAL set "ACTUAL=%%H"
)
if not defined ACTUAL (
    echo [ERREUR] Impossible de calculer le SHA256 de %VFILE%.
    exit /b 1
)
set "ACTUAL=!ACTUAL: =!"
if /I not "!ACTUAL!"=="!EXPECTED!" (
    echo [ERREUR] Empreinte SHA256 invalide pour : %VFILE%
    echo   Attendu : !EXPECTED!
    echo   Obtenu  : !ACTUAL!
    exit /b 1
)
echo [OK] SHA256 verifie : !ACTUAL!
exit /b 0
