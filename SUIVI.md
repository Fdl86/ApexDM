# SUIVI (seul document de suivi, 60 lignes maximum)

Règle : ne modifier ce fichier qu'à la fin d'un lot ou quand une décision change. Le résultat des compilations et des
tests est écrit tout seul, en une ligne, dans `dev\ETAT.txt`. L'ancien journal est figé dans `archives\PROGRESS.md` :
ne plus le lire ni l'écrire.

## Décisions
- Deathmatch uniquement. Apex Retro GP reste un jeu séparé (autre dossier), on n'y touche pas.
- Solo et multijoueur (Epic en ligne et LAN), activé depuis la v3.5.0 (`kMultiplayerEnabled` dans `config.h`).
- Toutes les options graphiques d'origine restent dans le menu.
- Nom provisoire : APEX DEATHMATCH.
- Villes : Neon City (existante), Miami (plate, soleil, plage, canaux, Art déco), Hong Kong (nuit, pluie, collines, ruelles, port).

## Lots
- [x] Lots 1 à 4 (v3.0.0 à v3.3.0) : solo sans F1/GP/WRC, voitures et armes procédurales, spawn aléatoire, noms, toast, Miami et Hong Kong
- [x] v3.4.0 : murs, verrouillage missile sur tout l'écran, rampes visibles ; rendu réaliste (ombres, ciel HDR, relief, reflets, occlusion, volumétrique, étalonnage)
- [x] v3.5.0 : multijoueur activé, image lissée entre deux pas de simulation (`BeginSmoothView`), lignes sombres sur les explosions et halo sous la voiture corrigés
- [x] v3.5.1 : lissage contrôlé de 30 à 360 images/s et en cadence variable (tests FLUIDITE), `frame_pacer.h` suit les changements de cadence
- [x] v3.6.0 : niveaux graphiques et mesure au premier lancement (`autoscale.h`), carte 340 m et triangles haut/bas, enseignes et tunnels, effondrements par sections et effet domino, gatling rééquilibrée, piétons et pointes, nitro et frôlements, grues, citerne, touches modifiables
- [x] v3.7.0 : release GitHub automatique, mise à jour au lancement, identifiants Epic dans les secrets du dépôt
- [x] v3.8.0 : visée des IA, équilibrage des 3 voitures, capacités sur la nitro, leurres et replacement automatiques, lanceurs visibles, façades destructibles, ambiance dynamique, fin de partie sans arrêt
- [x] v3.8.1 : 2 coups directs pour toute voiture, leurres manuels (F / B), souris tenue dans la fenêtre, immeubles qui tremblent 1 à 3 s et ne montent plus, harpon armé 1,5 s, IA plus naturelles
- [ ] v3.9.0 (pas encore sortie) : rendu réaliste (essais 1 à 6), 5 niveaux graphiques, FPS visés, mesure des FPS, menus sans blocage, compteur de FPS stable, kill cam tenue jusqu'au retour en jeu, changelog dans la release, lot gameplay (plaquage, immeubles orientés, armes sur les bornes et les épaves, IA à caractère, convoi, séisme, nitro, dérapage), lot 1 lisibilité (écran allégé et classement sur Tab, contour des adversaires, murets marqués, missile 270 km/h, leurres qui renvoient, Switch), lot armes rares (frappe orbitale, patate chaude, trou noir, fantôme) et ruines qui suivent la pente, lot tirs et porteur (visée et tirs arrêtés par la forme dessinée des bretelles, glissières, tremplins et ruines ; convoi ou citerne en or toutes les 2 min ; Most Wanted allégé)

## Où est quoi (`src\`)
| Sujet | Fichiers |
|---|---|
| Réglages de jeu (vitesses, dégâts, armes : `kDM`), options, version | `config.h` |
| Combat, IA, armes, score | `deathmatch.*`, tests dans `deathmatch_tests.cpp` |
| Piétons, brochette, nitro, frôlements, grues, citerne, effondrements / convoi, séisme, nitro illimitée | `city_life.cpp` / `city_events.cpp` |
| Capacités (lame, harpon, bulldozer) / lanceurs, départs de tir, traînées / façades, trous, coins arrachés / frappe orbitale, patate chaude, trou noir, fantôme | `abilities.cpp` / `launchers.cpp` / `facades.cpp` / `rare_weapons.cpp` |
| Ville : tracé et bretelles / plan, collisions, routes / sol, rues, eau / immeubles | `city_plan.h` / `city_arena.*` / `city_ground.cpp` / `city_buildings.cpp`, `city_mesh.h` |
| Modèles des voitures | `vehicles.*` (cache, dessin), `vehicle_build.cpp` (formes), `car_look.*` (style par nombre 0..65535) |
| Rendu, shaders, caméra, effets | `renderer.*`, `fx_types.h` |
| Ombres, ciel HDR, textures de relief, reflets, occlusion, lumière volumétrique (qualité Réaliste) | `realism.*` |
| Menus et options / combat / multijoueur | `hud.cpp` / `hud_deathmatch.inl` / `hud_multiplayer.inl` |
| Second jeu invisible du premier lancement (compile les effets, puis prend la place du menu) / fils de travail, textures et maillages compactés, images lentes / mesure des FPS / FPS visés | `prepare.*` / `loading.*`, `gfx.*`, `hitch.h` / `benchmark.*` / `autoscale.h` |
| Sons, musique | `audio.*`, `music.*` |
| Boucle de jeu, ligne de commande | `main.cpp` |
| Sauvegardes, niveau du pilote, réseau, commandes | `persistence.*`, `profile.*`, `net.*`, `input.*` |

## Commandes
- `build.cmd` : compilation de référence. `run.cmd` : lancer.
- `dev\build.ps1 -Test` : compilation rapide des seuls fichiers modifiés, puis tests (5 parties en même temps, `DM_PART` = 1 à 5, puis le rendu seul), puis `dev\ETAT.txt`.
- `dist\game.exe --shot image.png --screen menu|setup|multi|browser|lobby|hud|pause|results|none --city 0..2 --at 5 --cam 0..3 --view x,y,z,tx,ty,tz --look N --weapon 1..11 --level 0..4 --demo 1..31 --mirror --cel` : capture (`--demo` : effondrement, boule, citerne, brochette, piéton, lanceur de près, tir, lame, harpon, bulldozer, façade ; 28 à 31 : frappe orbitale, patate chaude, trou noir, fantôme, avec `--warp secondes` ; `--demo 3 --cam 1` : citerne en or ; `--demo 26` : prime, `--cam 1` = la vôtre).
- `dist\game.exe --eos-check` : essai complet sur les serveurs Epic avec deux joueurs de test (salon, navigateur, entrée, départ, échange).
- `dev\zip.ps1` : `-Play` sans identifiants (transmissible), `-Ami` avec identifiants et DLL Epic (à donner de la main à la main, jamais en ligne).

## À savoir
- Dépôt public : `Fdl86/ApexDM` (nom dans `depot.txt`). Eric fait lui-même les envois. L'ancien `.git` d'Apex Retro GP est dans `archives\ancien_git_apexretrogp`.
- Chaque envoi sur `main` : `.github\workflows\release.yml` compile, teste, publie. Version = `kGameVersion` (3 nombres) + numéro donné par GitHub. Une compilation locale passe avant toutes les releases de même numéro : augmenter `kGameVersion` à chaque lot.
- Changelog en français dans chaque release (demande d'Eric) : `release.yml` affiche la partie `## x.y.z` de `CHANGELOG.md`, et s'arrête si elle manque.
- Textures : `textures\` (dans Git), publiées à part dans `Textures.zip` car le jeu refuse un paquet de plus de 100 Mo. Si elles changent : augmenter `kTexturePack` (`update.h`) et `textures\pack.txt`.
- Rendu : règles et pièges dans `dev\NOTES_RENDU.md`, à lire avant de toucher à `gfx.*`, `realism.*`, `loading.*` ou à la boucle des ombres.
- Mise à jour au lancement : `update.*`, lit `version.txt` puis `ApexDeathmatch.zip` dans la dernière release. Essai local : `--update-test http://127.0.0.1:port/`.
- Identifiants Epic : `src\eos_config_local.h` (saisie : `build.cmd eos`), brouillés dans l'exe par `hidden_text.h`. Jamais dans Git, les sources livrées ou le fil. Sur GitHub : 6 secrets, saisie aidée par `secrets_github.cmd`. `dev\check_secrets.ps1` bloque un commit qui en contiendrait.
- SDK Epic : non publiable en clair (contrat Epic), donc chiffré dans `deps\epic_sdk.bin` (`dev\epic_sdk.ps1 -Pack` après un changement de SDK).
- Idées 2, 3, 5, 6, 9 et 10 de la liste de propositions : non retenues par Eric, ne pas les refaire.
- Équilibrage voulu par Eric : Gatling 2,6 / 3,5 / 4,5 s, immeuble en 3 à 4 s, 30 à 50 immeubles par partie. Propositions D et E du Juggernaut, choix de la cible du missile et « x2 » sur les armes d'épave non retenus.
- Jamais essayé de mon côté : partie entre deux vrais PC, manette, écoute du son, PC modeste. Protocole réseau 15 : hôte et clients en 3.9.0.
