@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul 2>&1

set "ROOT=%~dp0"

echo ========================================================================
echo   APEX DEATHMATCH - Nettoyage local
echo ========================================================================

:: Efface la seule trace possible hors du dossier : l'identifiant anonyme du SDK Epic
if /I "%~1"=="epic" (
    if not exist "%ROOT%dist\game.exe" (
        echo [ERREUR] dist\game.exe est necessaire pour cette operation : lancez build.cmd
        exit /b 1
    )
    call "%ROOT%run.cmd" --eos-clean
    exit /b !ERRORLEVEL!
)

if exist "%ROOT%build" (
    echo Suppression de build\...
    rmdir /s /q "%ROOT%build"
)
if exist "%ROOT%.temp" (
    echo Suppression de .temp\...
    rmdir /s /q "%ROOT%.temp"
)

if /I "%~1"=="dist" (
    if exist "%ROOT%dist\game.exe" (
        echo Suppression de dist\game.exe ^(dist\saves\ preserve^)...
        del /f /q "%ROOT%dist\game.exe"
    )
)

if /I "%~1"=="all" (
    if exist "%ROOT%dist" (
        echo Suppression complete de dist\ ^(y compris saves\^)...
        rmdir /s /q "%ROOT%dist"
    )
)

if /I "%~1"=="purge" (
    if exist "%ROOT%dist" rmdir /s /q "%ROOT%dist"
    if exist "%ROOT%tools" (
        echo Suppression de tools\...
        rmdir /s /q "%ROOT%tools"
    )
    if exist "%ROOT%deps" (
        echo Suppression de deps\...
        rmdir /s /q "%ROOT%deps"
    )
)

echo.
echo [OK] Nettoyage termine.
echo Options disponibles :
echo   clean.cmd        - Supprime build\ et .temp\ ^(conserve tools\, deps\, dist\^)
echo   clean.cmd dist   - Supprime aussi dist\game.exe ^(conserve dist\saves\^)
echo   clean.cmd all    - Supprime aussi tout dist\ ^(y compris sauvegardes^)
echo   clean.cmd epic   - Efface l'identifiant anonyme Epic du profil Windows ^(a faire avant de supprimer le dossier^)
echo   clean.cmd purge  - Supprime tout sauf les sources ^(y compris tools\ et deps\^)
exit /b 0
