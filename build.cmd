@echo off
setlocal enabledelayedexpansion
chcp 65001 <nul >nul 2>&1

set "ROOT=%~dp0"
set "W64_BIN=%ROOT%tools\w64devkit\bin"
set "RAYLIB_SRC=%ROOT%deps\raylib-5.5\src"
set "SRC_DIR=%ROOT%src"
set "EOS_INC=%ROOT%deps\eos\SDK\Include"
set "EOS_DLL=%ROOT%deps\eos\SDK\Bin\EOSSDK-Win64-Shipping.dll"
:: xaudio2_9redist.dll (voix) : placee dans game.exe par voice.cpp
set "EOS_X64=%ROOT%deps\eos\SDK\Bin\x64"
set "BUILD_DIR=%ROOT%build"
set "RL_OBJ_DIR=%BUILD_DIR%\raylib_obj"
set "APP_OBJ_DIR=%BUILD_DIR%\obj"
set "DIST_DIR=%ROOT%dist"
set "TEMP_DIR=%ROOT%.temp"
set "MODULES=persistence input city_arena city_ground city_buildings city_life city_events abilities rare_weapons mortar launchers facades car_look vehicle_build accessories vehicles prop_models deathmatch deathmatch_tests music audio loading gfx bc7decomp realism renderer screen_blood benchmark voice net profile update prepare blackbox hud main"

:: Verification des prerequis locaux
if not exist "%W64_BIN%\g++.exe" (
    echo [ERREUR] w64devkit est introuvable dans tools\w64devkit\.
    echo Veuillez d'abord executer : setup.cmd
    exit /b 1
)
if not exist "%RAYLIB_SRC%\raylib.h" (
    echo [ERREUR] raylib 5.5 est introuvable dans deps\raylib-5.5\.
    echo Veuillez d'abord executer : setup.cmd
    exit /b 1
)

:: Isolation complete de TEMP, TMP et PATH (uniquement pour ce script)
if not exist "%TEMP_DIR%" mkdir "%TEMP_DIR%"
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"
if not exist "%RL_OBJ_DIR%" mkdir "%RL_OBJ_DIR%"
if not exist "%APP_OBJ_DIR%" mkdir "%APP_OBJ_DIR%"
if not exist "%DIST_DIR%" mkdir "%DIST_DIR%"

set "TEMP=%TEMP_DIR%"
set "TMP=%TEMP_DIR%"
set "PATH=%W64_BIN%;%PATH%"

:: Arguments (ordre libre) : rebuild  = recompile aussi raylib
::                           eos      = saisir les identifiants Epic (multijoueur en ligne)
set "FORCE_RAYLIB=0"
set "FORCE_EOS=0"
for %%A in (%*) do (
    if /I "%%~A"=="rebuild"  set "FORCE_RAYLIB=1"
    if /I "%%~A"=="eos"      set "FORCE_EOS=1"
)

echo ========================================================================
echo   APEX DEATHMATCH - Compilation statique portable (w64devkit + raylib 5.5)
echo ========================================================================

:: --- Identifiants Epic : seulement sur demande, "build.cmd eos" ---
if "%FORCE_EOS%"=="1" (
    call "%ROOT%configure_eos.cmd"
    if errorlevel 1 echo   [INFO] Identifiants Epic non modifies, la compilation continue.
)
if exist "%SRC_DIR%\eos_config_local.h" if not exist "%EOS_INC%\eos_sdk.h" (
    echo   [ATTENTION] Identifiants Epic presents, mais le SDK manque dans deps\eos\SDK\.
    echo   Telechargez "EOS C SDK" sur https://dev.epicgames.com/portal ^(SDK ^& Release Notes^)
    echo   puis copiez son dossier SDK pour obtenir deps\eos\SDK\Include\eos_sdk.h.
)

:: --- Etape 1 : Compilation de libraylib.a (mise en cache dans build\) ---
if "%FORCE_RAYLIB%"=="1" if exist "%BUILD_DIR%\libraylib.a" del /f /q "%BUILD_DIR%\libraylib.a" >nul 2>&1

if not exist "%BUILD_DIR%\libraylib.a" (
    echo [1/3] Compilation de raylib 5.5 ^(bibliotheque statique^)...
    for %%F in (rcore rshapes rtextures rtext rmodels raudio utils rglfw) do (
        echo   CC %%F.c
        gcc.exe -c -O3 -DPLATFORM_DESKTOP -DGRAPHICS_API_OPENGL_33 -I"%RAYLIB_SRC%" -I"%RAYLIB_SRC%\external\glfw\include" "%RAYLIB_SRC%\%%F.c" -o "%RL_OBJ_DIR%\%%F.o"
        if errorlevel 1 (
            echo [ERREUR] Echec de compilation de %%F.c
            exit /b 1
        )
    )
    ar.exe rcs "%BUILD_DIR%\libraylib.a" "%RL_OBJ_DIR%\rcore.o" "%RL_OBJ_DIR%\rshapes.o" "%RL_OBJ_DIR%\rtextures.o" "%RL_OBJ_DIR%\rtext.o" "%RL_OBJ_DIR%\rmodels.o" "%RL_OBJ_DIR%\raudio.o" "%RL_OBJ_DIR%\utils.o" "%RL_OBJ_DIR%\rglfw.o"
    if errorlevel 1 (
        echo [ERREUR] Echec de creation de build\libraylib.a
        exit /b 1
    )
    echo [OK] build\libraylib.a cree.
) else (
    echo [1/3] build\libraylib.a deja present ^(utilisez "build.cmd rebuild" pour forcer^).
)

:: --- Etape 2 : Compilation des sources C++ du jeu ---
echo [2/3] Compilation des sources C++...
set "OBJ_LIST="
set "EOS_FLAGS="
if exist "%EOS_INC%\eos_sdk.h" (
    set "EOS_FLAGS=-DHAVE_EOS_SDK=1 -I"%EOS_INC%" -I"%EOS_X64%" -Wa,-I"%EOS_X64%""
    echo   [INFO] EOS SDK detecte dans deps\eos\SDK\Include
) else (
    echo   [INFO] EOS SDK non detecte ^(compilation sans EOS^).
)

:: Version (src\config.h), numero de compilation et depot (depot.txt) : GitHub impose les siens par APEX_VERSION, APEX_BUILD et APEX_REPO
set "V_REPO=%APEX_REPO%"
set "V_NUM=%APEX_VERSION%"
set "V_BUILD=%APEX_BUILD%"
if not defined V_REPO if exist "%ROOT%depot.txt" set /p V_REPO=<"%ROOT%depot.txt"
if not defined V_NUM for /f tokens^=2^ delims^=^" %%V in ('findstr /c:"kGameVersion = " "%SRC_DIR%\config.h"') do set "V_NUM=%%V"
if not defined V_BUILD set "V_BUILD=0"
(
    echo #define APEX_REPO "!V_REPO!"
    echo #define APEX_VERSION "!V_NUM!"
    echo #define APEX_BUILD !V_BUILD!
) > "%BUILD_DIR%\build_info.h"
echo   [INFO] Version !V_NUM!.!V_BUILD!, mises a jour depuis !V_REPO!

for %%F in (%MODULES%) do (
    echo   CXX %%F.cpp
    g++.exe -c -std=c++17 -O3 -DNDEBUG -ffunction-sections -fdata-sections -Wall -Wextra -Wno-missing-field-initializers -I"%RAYLIB_SRC%" -I"%SRC_DIR%" -I"%BUILD_DIR%" !EOS_FLAGS! "%SRC_DIR%\%%F.cpp" -o "%APP_OBJ_DIR%\%%F.o"
    if errorlevel 1 (
        echo [ERREUR] Echec de compilation de src\%%F.cpp
        exit /b 1
    )
    set "OBJ_LIST=!OBJ_LIST! "%APP_OBJ_DIR%\%%F.o""
)

:: --- Etape 3 : Edition de liens 100%% statique ---
echo [3/3] Edition de liens statique vers dist\game.exe...
g++.exe -o "%DIST_DIR%\game.exe" !OBJ_LIST! "%BUILD_DIR%\libraylib.a" -O3 -static -static-libgcc -static-libstdc++ -mwindows -Wl,--gc-sections -lopengl32 -lgdi32 -lwinmm -lole32 -luuid -lws2_32 -lwinhttp -lbcrypt -Wl,-s
if errorlevel 1 (
    echo [ERREUR] Echec de l'edition de liens.
    exit /b 1
)

if exist "%EOS_DLL%" (
    copy /Y "%EOS_DLL%" "%DIST_DIR%\EOSSDK-Win64-Shipping.dll" >nul
    echo [OK] EOSSDK-Win64-Shipping.dll copie dans dist\
)
copy /Y "%ROOT%README.txt" "%DIST_DIR%\README.txt" >nul
if exist "%ROOT%textures\pack.txt" xcopy "%ROOT%textures" "%DIST_DIR%\textures" /E /I /Y /D /Q >nul

echo.
echo ========================================================================
echo   Compilation reussie : dist\game.exe
echo   Lancez le jeu avec : run.cmd
echo   Essai direct du Deathmatch : run.cmd --deathmatch
if defined EOS_FLAGS if exist "%SRC_DIR%\eos_config_local.h" echo   Tester la connexion Epic : run.cmd --eos-check
echo ========================================================================
exit /b 0
