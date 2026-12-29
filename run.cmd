@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul 2>&1

set "ROOT=%~dp0"
set "DIST_DIR=%ROOT%dist"
set "EXE_PATH=%DIST_DIR%\game.exe"

if not exist "%EXE_PATH%" (
    echo [ERREUR] dist\game.exe est introuvable.
    echo Veuillez d'abord compiler le jeu avec : build.cmd
    exit /b 1
)

:: Commandes en mode texte : la sortie passe par .temp\ car game.exe est une application fenetree
set "TEXT_MODE="
if /I "%~1"=="--eos-check" set "TEXT_MODE=1"
if /I "%~1"=="--eos-clean" set "TEXT_MODE=1"
if /I "%~1"=="--dm-test"   set "TEXT_MODE=1"
if defined TEXT_MODE (
    if not exist "%ROOT%.temp" mkdir "%ROOT%.temp"
    pushd "%DIST_DIR%"
    "%EXE_PATH%" %* > "%ROOT%.temp\run.log"
    set "RC=!ERRORLEVEL!"
    popd
    type "%ROOT%.temp\run.log"
    exit /b !RC!
)

pushd "%DIST_DIR%"
"%EXE_PATH%" %*
set "RC=%ERRORLEVEL%"
popd

exit /b %RC%
