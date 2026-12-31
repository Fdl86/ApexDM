# AGENTS.md — Règles permanentes du projet

Ce fichier définit les règles non négociables pour **toutes** les conversations et développements de ce projet.

## Langue & communication
- Répondre en **français**.
- Rester concis, factuel et honnête sur ce qui a été testé (notamment distinguer ce qui est vérifié sous Linux vs non exécuté sous un vrai Windows).

## Contraintes techniques non négociables
1. **Stack** : C++ (sobre, style simple et lisible) ou C11 + **`raylib`** + **`w64devkit`**.
2. **100 % procédural par code** :
   - Aucun asset externe à télécharger, acheter ou modéliser (ni `.glb`, ni `.png`, ni `.wav`, ni polices propriétaires).
   - Modèles 3D low-poly, textures, ciel/nuages, tracé/décor de piste et audio (moteur, pneus, chocs, bips) sont générés par code.
   - Exception depuis la 3.9.0 : les textures photo du dossier `textures\` (Poly Haven, CC0), avec repli procédural si elles manquent.
   - Exception : la police par défaut intégrée à `raylib` (ou une police vectorielle/bitmap générée) est acceptable.
3. **Compilation locale via `cmd` — 100 % portable, zéro trace Windows** :
   - Tout vit dans **un seul dossier racine**. Supprimer ce dossier supprime tout.
   - Scripts fournis : `setup.cmd`, `build.cmd`, `run.cmd`, `clean.cmd`.
   - Chaque script utilise `setlocal` et des chemins relatifs à **`%~dp0`** (le projet doit fonctionner même déplacé sur une clé USB).
   - **Interdits absolus** : `setx`, modification du `PATH` global, écriture dans le registre Windows, installateurs `.msi`/`.exe`, droits administrateur, `winget`, `choco`, `vcpkg` global.
   - `setup.cmd` utilise uniquement **`curl.exe`** et **`tar.exe`** (natifs Windows 10/11) pour télécharger et extraire `w64devkit` dans `tools\` et `raylib` dans `deps\`.
   - `setup.cmd` fige des versions précises et vérifie si possible l'empreinte **SHA256** (`certutil -hashfile` natif Windows) avant extraction.
   - `build.cmd` redirige `TEMP` et `TMP` vers `%~dp0.temp\` pendant la compilation.
   - Liaison **statique** (`-static -static-libgcc -static-libstdc++` + libs système Windows requises par `raylib`) afin de produire un **unique `dist\game.exe` autonome**, sans DLL MinGW ni `vc_redist`.
4. **Sauvegardes 100 % locales** :
   - Configuration, records, meilleurs temps et futurs replays/ghosts sont écrits **uniquement** dans `dist\saves\` (créé à côté de `game.exe`).
   - **Jamais** d'écriture dans `%APPDATA%`, `%LOCALAPPDATA%`, `Documents\` ni dans le registre.

## Bonnes pratiques d'architecture
- **Pas de temps fixe (`fixed timestep`)** pour la physique (ex. 60 Hz ou 120 Hz), indépendant du framerate d'affichage.
- **Physique arcade** (priorité au plaisir de conduite, au drift et à la lisibilité) — ne pas introduire de moteur physique rigide lourd (Bullet/PhysX).
- **Séparation propre** : physique/course, génération procédurale (véhicules, circuit, textures), IA, audio procédural, rendu, HUD/menus, entrées, persistance locale.
- **Zéro dépendance magique cachée** : toute constante clé de gameplay (vitesses, adhérence, timers, dégâts) regroupée dans des structures de paramètres faciles à régler.
- **Livraison** : à chaque jalon important, vérifier la compilation de son côté, cocher le lot dans `SUIVI.md`, et livrer un `.zip` propre du projet (sans `tools\`, `deps\`, `build\`, `.temp\`, ni binaires inutiles si le format est le ZIP léger).

## Suivi économe
- Lire `SUIVI.md` (60 lignes max) puis `dev\ETAT.txt` (une ligne, écrite par `dev\build.ps1`) : rien d'autre n'est nécessaire pour savoir où on en est.
- Avant d'ouvrir un fichier de `src\` : `dev\ou.ps1 citerne` (ou `missile rampe`, `"trou noir"`, un nom du code) donne les fonctions, leurs lignes et les réglages de `config.h`. Lire ensuite seulement ces plages (`offset` / `limit`), jamais un gros fichier entier. S'il manque un mot d'Eric, l'ajouter dans `dev\mots.txt`.
- Ne pas écrire de journal à chaque compilation. `SUIVI.md` change seulement en fin de lot ou quand une décision change.
- Compiler avec `dev\build.ps1` (incrémental), `build.cmd` une fois par livraison.

## Travailler avec Eric
- Avant de compiler ou de faire des captures : `Get-Process game`. Si le jeu est ouvert, ne pas le fermer, attendre.
- Un retour peut porter sur une ancienne version : regarder quel `dist\saves` a changé en dernier avant de corriger.
- À la fin d'un lot : un court message, un `dist\` complet et à jour (jeu, DLL, README, textures), `kGameVersion` augmenté et une partie `## x.y.z` en français dans `CHANGELOG.md`, affichée dans la release GitHub.
- Eric fait lui-même les commits et les envois. `git` n'est pas dans le PATH : celui de GitHub Desktop est dans `%LOCALAPPDATA%\GitHubDesktop\app-*\resources\app\git\cmd\git.exe`.
- Il trouve qu'il y a déjà beaucoup de touches : ne pas en ajouter sans lui demander.
- Ne jamais afficher ni envoyer `epic.txt`, `src\eos_config_local*`, un `eos.ini`, ni un `game.exe` compilé ici (il contient les identifiants) : pour partager le jeu, `dev\zip.ps1 -Play`.
- `clean.cmd epic` seulement avec son accord. Ne pas modifier `E:\Temp\MonJeuCourse` (Apex Retro GP) ni `E:\Temp\JeuClaude`.

## Limites Windows connues (honnêteté technique)
Les scripts et le jeu ne laissent aucune trace d'installation, mais l'OS Windows gère hors de notre contrôle : le cache de shaders du pilote GPU (NVIDIA/AMD/Intel), Prefetch, et les analyses Defender/SmartScreen sur un `.exe` local non signé. Ne pas prétendre pouvoir les supprimer.
