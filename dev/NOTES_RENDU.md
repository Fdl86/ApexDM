# Premier lancement sans blocage (`prepare.*`), mesure sur la RX 7800 XT d'Eric
- Cause : le pilote AMD compile les effets a la premiere utilisation, par exe (cache `OglCache`). Pendant ce temps `SwapBuffers` attend, quel que soit le fil : jusqu'a 3,4 s d'un coup, 20 s au total. Chaque nouvelle version repart de zero.
- Essaye sans succes : second acces a la carte (5c, plus lent encore), `glProgramBinary`, cache rempli par un autre processus pendant que le jeu est ouvert (il n'est lu qu'au demarrage).
- Solution : le jeu visible ne compile rien (`waiting`). Il lance `game.exe --prepare N`, fenetre cachee, qui charge, dessine tous les niveaux, puis prend sa place (`Passage`, memoire partagee). `saves/effets.txt` note que c'est fait : les lancements suivants chargent dans le jeu meme.
- Un nouvel effet ou une nouvelle option graphique doit etre dessine une fois dans le bloc `if (second)`, sinon il bloquera a sa premiere utilisation.
- Essais : `APEX_ALONE=1` coupe le second jeu. Pour revoir un premier lancement : copier `game.exe` sous un nom jamais utilise. `saves/freezes_menu.txt` : images lentes du premier jeu.
- Les deux acces de `loading.cpp` sont coupes, `APEX_TWOCONTEXTS=1` les remet.

---

# Essai 6 : cinq optimisations, niveau Performance, mesure des FPS (base 5c)

## Optimisations (`gfx::savings`, actives par defaut, coupees une par une par la mesure)
1. `streetOnce` : profondeur de la rue d'abord, couleur ensuite. Pas dans le retroviseur.
2. `keepShadows` : ombres fixes (immeubles, mobilier) gardees dans une carte plus large de 256 texels, recopiee puis completee par ce qui bouge. Refaite quand la camera sort de la marge, ou quand la cle change (immeuble qui s'effondre, soleil). Voir `Realism::AskFixed`, `BeginFixed`, `BeginShadowOver`. Tout objet qui projette une ombre doit etre classe fixe ou mobile dans la boucle des ombres.
3. `fewReads` : 6 + 8 lectures d'ombre, motif tourne a chaque image. Seulement avec "Image stable", qui fait la moyenne. Le numero d'image passe dans `uShadow.y` (3 + pas/128).
4. `farProps` : mobilier lointain simplifie (`GetStreetPropModel(k, true)`).
5. `seenWater` : reflets calcules seulement si une requete d'occlusion a vu de l'eau dans les 45 dernieres images.

## Niveau PERFORMANCE
- Position 0 de `kGraphicsPresets` : Bas = 1, Ultra = 4. Rendu Standard, `lightMode` : mobilier a 140 m au plus, une seule passe finale (mode 6).
- Les textures photo ne sont lues qu'a la demande (`Realism::NeedPhotos`, fil de travail). Le rendu Standard sert en attendant.

## Mesure (`benchmark.*`, `runBenchmark` dans main.cpp)
- Options, Graphismes, "Mesurer les FPS", ou `--benchmark`. 3 villes x 5 niveaux, Ultra sans les 5 optimisations, puis chaque optimisation sur image fixe. Ecrit `mesure_fps.txt`.
- L'ancienne ville est rendue avant le chrono, sinon deux villes occupent la memoire de la carte.
- `APEX_BENCH_SEC` : duree par mesure, pour les tests. Les valeurs tres courtes ne veulent rien dire.

## Verifie, en rendu logiciel uniquement
- Temps par image en Ultra, camera en mouvement, 1280x720, mediane sans / avec : Neon 645 / 434 ms, Miami 586 a 609 / 404, Hong Kong 702 / 587.
- Mode de mesure en conduite, Miami, 640x360 : 327 / 215 ms. A 320x200 l'ecart disparait, le calcul des pixels ne compte presque plus.
- Images contre 5c, camera en mouvement : 44 a 49 dB. Avec et sans optimisations : au plus 0,23 % des pixels changent nettement.
- Aucune mesure sur une vraie carte graphique : le gain reel et les 200 FPS du niveau Performance restent a confirmer.

---

# Essai 5 : essai 4 + lot 1 (confort et immersion)

## Chargement
- `src/loading.*` (`bg::`) : un fil de travail calcule, tout appel a la carte graphique passe par `bg::OnMain`, execute par `bg::Pump(budget)` a chaque image. Ne jamais appeler OpenGL depuis ce fil autrement.
- `main.cpp` : `startCityJob` / `pollCityJob` / `takeCity` construisent la ville suivante dans une seconde `CityArena`, puis echange. `followCity` decide quoi construire, `asked` = partie demandee en attente de sa ville.
- Tests et captures chargent sur place. `APEX_BG=1` les force par le fil de travail, `APEX_NOWORLD=1` ne dessine pas la ville (essais de menus sans carte graphique).
- Journal : `[LOAD] ... plus longue pause`, `[LOAD] premieres images de la ville`.

- 5b : ne jamais attendre avec un delai (`wait_for`, `wait_until`, `sleep_for`) dans la boucle principale. winpthreads compte ces delais avec `GetTickCount64`, qui avance par pas de 15,6 ms : `bg::Pump` bloquait le jeu a 64 FPS dans l'essai 5.

## Jeu
- `HudAndMenus::GreyAmount` + `Renderer::SetGrey` : gris au compte a rebours et en fin de partie. `endDelaySec` 2,6 -> 3,4 s.
- `ScreenBlood` : gouttes quand la voiture du joueur touche un pieton. Cle `blood` du fichier de reglages (l'ancienne `showBlood` n'est plus lue).
- `DeathmatchWorld::GetMissileThreat` : alerte. En ligne, la visee d'un humain distant n'est pas transmise : seul le missile l'est.
- Cris : 6 voix, 5 cris de peur et 3 de douleur chacune (`AudioSystem::BuildVoices`).
- Captures : `--demo 12` compte a rebours, 18 missile, 19 visee, 20 sang, 21 fin de partie.

## Verifie
- Image de jeu identique au bit pres a l'essai 4 (hors nouveautes), chargement direct ou en arriere-plan.
- `--dm-test` complet sous Wine : 0 echec. Navigation reelle sous Linux et Wine : ville changee, defilement rapide, lancement pendant le chargement, annulation, fermeture pendant le chargement.
- Aucune mesure sur une vraie carte graphique, sons controles en niveau mais pas a l'oreille.

---

# Essai 4 : essai 3 optimise, meme image

## Ce qui a change (tout est dans `src/gfx.cpp`, `renderer.cpp`, `realism.cpp`, `city_ground.cpp`)
- `gfx::Pack` / `Upload` : sommets partages (28 octets, index 16 bits), 6 faces separees par immeuble, sol par carres de 48 m, index "position seule" pour les ombres.
- `gfx::SetLit*` : les uniformes du shader principal passent par une copie, envoyee a chaque variante quand elle sert. Ne plus appeler `SetShaderValue(lightingShader_, ...)`.
- `Specialise()` : variantes de `kArcadeFS` par matiere, par remplacement de texte. Une nouvelle matiere ou un nouvel usage d'uniforme doit y etre verifie. Ombres : `kDepth` / `kDepthCut`.
- `gfx::Occlusion` : requetes d'occlusion, reponse 4 images plus tard, boites elargies selon la vitesse de la camera.
- Ordre : immeubles du plus proche au plus lointain, rue, ciel (profondeur maximale), puis le reste. `visible()` utilise le vrai champ de vision.
- Textures : `textures/<n>.tex` (BC5 normale, BC4 hauteur, BC7 couleur, niveaux compris), faites par `outils/totex.cpp` (bibliotheque bc7enc_rdo) depuis les PNG de l'essai 3. Sans ces fichiers, les PNG sont encore lus.

## Verifie
- Images : PSNR 54 a 62 dB contre l'essai 3 avant compression des textures, 42 a 51 dB apres (dont un biais du pilote logiciel).
- Camera en mouvement, avec et sans occlusion : images identiques au bit pres.
- Bancs `--dm-test` complet sous Wine ; `--smoke-test` complet trop lent en logiciel : ses 12 scenes ont ete rendues en version courte sous Linux et comparees a l'essai 3.
- Compteurs par image, essai 3 -> essai 4 (1280x720, Ultra, nuit de pluie) : Neon 1143 -> 647 appels, 10,2 -> 3,9 M sommets ; Miami 1312 -> 726, 12,6 -> 4,7 M ; Hong Kong 1878 -> 1126, 18,8 -> 6,6 M.
- Temps en rendu logiciel, textures decompressees (la decompression est materielle sur une vraie carte) : Neon 691 -> 468 ms, Miami 743 -> 505, Hong Kong 961 -> 505.
- Aucune mesure sur une vraie carte graphique.

---

# Essai 3 : sources et pistes d'optimisation

Base 3.8.1 + essais 1 a 3. C'est exactement le code de `ApexDeathmatch_Realiste_essai3.zip`.
Aucun identifiant ni SDK Epic : `eos_config_local.h` est absent, le jeu en ligne Epic est donc inactif (reseau local OK).

## Essai 5c : ce qui a change
- Fils de travail avec leur propre acces a la carte (`loading.cpp`, 2 fenetres cachees partagees). `bg::OnGpu` : textures, tampons, programmes, sur le fil courant. `bg::OnMain` : VAO et FBO, non partages. `APEX_ONECONTEXT=1` coupe ce chemin (tout repasse par `Pump`).
- Jamais d'attente minutee dans la boucle principale (`wait_for`, `sleep_for`) : granularite de 15,6 ms sous Windows.
- `gfx::WarmShader` dessine une fois chaque programme sur le fil de travail ; `gfx::PrepareOther` prepare les autres familles apres le demarrage.
- Mesure du premier lancement etalee sur les images du menu (`startTrial`, `stepTrial`). Sauvegardes ecrites par un fil (`Persistence::Flush` pour attendre). Sons fabriques par un fil.
- `hitch.h` : `saves/freezes.txt`, ecrit a la sortie normale, liste les images lentes et leur cause.
- `blackbox.*` : `saves/journal_partie.txt`, ecrit par un fil pendant la partie, meme quand la boucle principale est bloquee. Nouvelle etape du dessin : `blackbox::Draw("nom")` a son debut (20 par image au plus), hors du retroviseur (`stage()`).
- Trois familles de variantes (`gfx::FamilyOf`) : 0 = realiste, 1 = standard, 2 = realiste avec cel-shading. Comparer des FPS : les deux `game.exe` doivent porter le meme nom (dossiers separes), sinon le pilote AMD ne les traite pas pareil.
- Pluie : impacts au sol ancres au monde (carre de 44 m qui se replie), plus autour de la camera.
- Facades lointaines : `floor(fragColor.rg * 255.0 + 0.5)`. Sans le `+ 0.5`, le style changeait d'un pixel et d'une image a l'autre.
- Rebords des tunnels : bloc dans `BuildRoadMeshes`, geometrie seulement, collisions inchangees.

## Compiler
- `./build_windows.sh` : .exe Windows depuis Linux (mingw-w64 posix). `./build_linux.sh` : version de travail.
- Tests : `ApexDeathmatch_Realiste.exe --dm-test` (0 echec sous Wine : `env -i HOME=/root PATH=/usr/bin:/bin WINEPREFIX=... xvfb-run -a wine64 ...`).
  Sous Linux (`out_linux/game --dm-test`), 2 anomalies attendues dues au faux reseau : echec "MISE A JOUR" et plantage final dans `TestLanLoopback`.
- `--smoke-test` : banc de rendu par scenes. Capture : `--shot x.png --screen none --at 0.05 --level 0..3 --city 0|1|2 --ambiance 3|1 --seed 2083 --size 1280x720 --plan --view 40,2.4,24,-6,18,50`.
- `outils/camera_mobile_dev.patch` : camera qui avance (APEX_PAN), pour mesurer le scintillement et comparer deux images.
- Changer un .h oblige a tout recompiler.

## Mesures disponibles
- Eric : 150 FPS de moyenne en Ultra (RX 7800 XT). Aucune mesure par passe : rien n'a ete profile sur une vraie carte.
- Regles du jeu, 10 a 12 voitures : 0,24 a 0,34 ms par pas (sous Wine).
- Immeubles en Ultra : Miami 22,0 M sommets / 755 Mo, Neon 20,5 M / 705 Mo, Hong Kong 28,4 M / 974 Mo.
- Hong Kong par niveau : Bas 589 Mo, Moyen 764, Eleve 849, Ultra 974.

## Ce qui coute le plus, A MON AVIS (lecture du code, a confirmer par des mesures GPU)
1. Geometrie des immeubles : maillages complets et non indexes (`city_buildings.cpp`, `Dress`, `Walls`). Pistes : index, sommets compacts, niveau intermediaire, distances `lodDist` de `kGfx`.
2. Ville dessinee plusieurs fois : reflet plan (`BeginReflection`, diviseur 3), 2 ombres 2048 (la lointaine 1 image sur 4), retroviseur. Pistes : maillage simple dans ces passes, tri par visibilite, occlusion.
3. Shader principal `kArcadeFS` (100 Ko, un seul shader pour toutes les matieres) : photos, relief, 16 lampes, flaques bicubiques. Pistes : pre-passe de profondeur, variantes par matiere, sorties anticipees.
4. Transparents : fumees, explosions, neons additifs (`kFxFS`), jusqu'a 1700 particules. Pistes : demi-definition.
5. Pleine image : occlusion et lumiere volumetrique (demi-definition), image stable (`Realism::Steady`, 9 lectures couleur + 9 profondeur), bloom, FXAA.
6. Processeur : pietons articules (moins de 55 m), cables, debris dessines un par un en mode immediat.

## Pieges
- Maillage simple et detaille d'un immeuble doivent consommer autant de `RngNext(rng_)` ; `Dress` a son propre tirage.
- `Realism::Steady` passe avant la pluie, les tirs et la fumee, sinon il les efface.
- La profondeur du reflet (`reflRb_`) doit rester attachee, sinon les reflets redeviennent chaotiques.
- `kProtoVer` = 11 (3.8.1 = 10). Correctif FPS propre a cet essai : au moment de fusionner, n'en garder qu'un.
- Paquet du jeu : moins de 100 Mo (limite de la mise a jour).
