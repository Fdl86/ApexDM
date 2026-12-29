@echo off
setlocal enabledelayedexpansion
chcp 65001 <nul >nul 2>&1

set "ROOT=%~dp0"
set "OUT_HEADER=%ROOT%src\eos_config_local.h"
set "SAVES_DIR=%ROOT%dist\saves"
set "OUT_INI=%SAVES_DIR%\eos.ini"

echo ========================================================================
echo   APEX DEATHMATCH - Configuration des identifiants Epic Online Services
echo ========================================================================
echo.
echo Ce script enregistre vos 5 identifiants EOS sur ce PC :
echo   src\eos_config_local.h  (compiles dans dist\game.exe, pour vous et vos amis)
echo.
echo Astuce : clic droit dans cette fenetre cmd pour coller chaque valeur.
echo Ne partagez jamais src\eos_config_local.h sur un depot Git public.
echo.

set "EOS_PRODUCT_ID="
set "EOS_SANDBOX_ID="
set "EOS_DEPLOYMENT_ID="
set "EOS_CLIENT_ID="
set "EOS_CLIENT_SECRET="

set /p "EOS_PRODUCT_ID=1/5 Product ID    : "
set /p "EOS_SANDBOX_ID=2/5 Sandbox ID    : "
set /p "EOS_DEPLOYMENT_ID=3/5 Deployment ID : "
set /p "EOS_CLIENT_ID=4/5 Client ID     : "
set /p "EOS_CLIENT_SECRET=5/5 Client Secret : "

:: Suppression d'eventuels espaces autour
for %%V in (EOS_PRODUCT_ID EOS_SANDBOX_ID EOS_DEPLOYMENT_ID EOS_CLIENT_ID EOS_CLIENT_SECRET) do (
    for /f "tokens=* delims= " %%A in ("!%%V!") do set "%%V=%%A"
)

if "!EOS_PRODUCT_ID!"=="" goto :missing
if "!EOS_SANDBOX_ID!"=="" goto :missing
if "!EOS_DEPLOYMENT_ID!"=="" goto :missing
if "!EOS_CLIENT_ID!"=="" goto :missing
if "!EOS_CLIENT_SECRET!"=="" goto :missing

(
    echo #pragma once
    echo // Fichier genere localement par configure_eos.cmd - NE PAS PUBLIER SUR UN DEPOT PUBLIC.
    echo #define EOS_CFG_PRODUCT_ID    "!EOS_PRODUCT_ID!"
    echo #define EOS_CFG_SANDBOX_ID    "!EOS_SANDBOX_ID!"
    echo #define EOS_CFG_DEPLOYMENT_ID "!EOS_DEPLOYMENT_ID!"
    echo #define EOS_CFG_CLIENT_ID     "!EOS_CLIENT_ID!"
    echo #define EOS_CFG_CLIENT_SECRET "!EOS_CLIENT_SECRET!"
) > "%OUT_HEADER%"

if exist "%OUT_INI%" (
    echo # Identifiants EOS locaux ^(surcharge optionnelle au lancement^)
    echo productId=!EOS_PRODUCT_ID!
    echo sandboxId=!EOS_SANDBOX_ID!
    echo deploymentId=!EOS_DEPLOYMENT_ID!
    echo clientId=!EOS_CLIENT_ID!
    echo clientSecret=!EOS_CLIENT_SECRET!
) > "%OUT_INI%"

echo.
echo [OK] Identifiants enregistres dans :
echo      - src\eos_config_local.h
echo.
echo Lancez ensuite build.cmd ^(s'il n'est pas deja en cours^), puis : run.cmd --eos-check
exit /b 0

:missing
echo.
echo [ERREUR] Tous les 5 identifiants sont obligatoires. Aucun fichier modifie.
exit /b 1
