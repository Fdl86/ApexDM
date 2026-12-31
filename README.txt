========================================================================
  APEX DEATHMATCH - Combat automobile en ville destructible
  C++17 + raylib 5.5 + w64devkit | aucun installateur
========================================================================

DEMARRAGE (Windows 10 / 11, sans droits administrateur)
------------------------------------------------------------------------
Dans un terminal `cmd` ouvert dans ce dossier :
   setup.cmd    télécharge et vérifie (SHA256) w64devkit et raylib
   build.cmd    compile dist\game.exe
   run.cmd      lance le jeu (run.cmd --deathmatch : combat direct)

Nettoyage :
   clean.cmd          supprime build\ et .temp\
   clean.cmd dist     supprime aussi dist\game.exe (garde dist\saves\)
   clean.cmd purge    supprime tout sauf les sources

COMMANDES (par défaut)
------------------------------------------------------------------------
                    Clavier / souris              Manette
  Conduire        : ZQSD, WASD ou flèches         Stick gauche, RT / LT
  Gatling         : Clic gauche / Ctrl gauche     RB
  Arme spéciale   : Clic droit / E                LB
  Nitro + capacité: Maj gauche                    A
  Leurres         : F                             B
  Frein à main    : Espace                        X
  Caméra          : C                             Y
  Vue arrière     : V                             Clic stick gauche (L3)
  Klaxon          : H                             Croix haut
  Classement      : Tab (maintenir)               Select
  Parler (voix)   : T (maintenir)                 Clic stick droit (R3)
  Couper le micro : N                             -
  Pause           : Echap ou P                    Start
  Plein écran     : F11                           -

Automatique : une voiture coincée est remise sur la route. Cette action et la
musique suivante (aussi dans le menu Pause) peuvent recevoir une touche.
Pendant le combat, la souris reste dans la fenêtre. Pause ou Alt+Tab la libère.

Changer une touche : Options > Contrôles. Choisir l'action et la colonne
(clavier ou souris, deuxième touche, manette), valider, puis appuyer sur la
nouvelle touche. Une touche déjà prise est échangée. Suppr efface une case,
« Réinitialiser par défaut » remet tout. L'aide du jeu suit vos touches.

GRAPHISMES
------------------------------------------------------------------------
Options > Graphismes > Niveau graphique : Performance, Bas, Moyen, Elevé ou
Ultra. Au premier lancement, le jeu mesure le PC et choisit un niveau. Chaque
réglage reste modifiable : reflets, ombres, détail de la ville, définition
interne (50 à 100 %).
- FPS visés : le jeu baisse la finesse de la 3D quand le PC ne suit pas, et la
  remonte dès qu'il peut. Pour dépasser la fréquence de l'écran, couper aussi la
  VSync (Options > Affichage).
- Mesurer les FPS : environ 4 minutes, résultat dans mesure_fps.txt.
- Textures HD (environ 100 Mo) : téléchargées une fois, dans le dossier textures
  à côté du jeu. Sans elles, le jeu calcule ses propres surfaces. Performance et
  Bas n'en ont pas besoin.
  Photos : Poly Haven (polyhaven.com), licence CC0.

LE GARAGE ET LES NIVEAUX
------------------------------------------------------------------------
- Cliquer sur la carte du pilote dans le menu principal, ou sur l'image de la
  voiture dans « Préparer le combat ».
- Chacun des trois véhicules a son réglage : carrosserie, style, peinture, pays,
  accessoire, klaxon, effet de kill, pare-chocs à pointes. « Copier sur les deux
  autres » donne le même aux trois. Il sert en solo et en multijoueur.
- 40 niveaux de pilote, au moins une récompense à chacun, et six défis. Ce qui
  est verrouillé se voit et s'écoute déjà, avec le niveau ou le défi demandé.
- Le pays choisit à la fois le drapeau (peinture DRAPEAU) et l'hymne (klaxon
  HYMNE NATIONAL), douze pays en tout.
- Rien n'avantage en combat, sauf les pointes, libres pour tous.

LE JEU
------------------------------------------------------------------------
- Solo contre 5 à 11 voitures pilotées par l'ordinateur, ou jusqu'à 8 joueurs.
- Trois véhicules, chacun avec une capacité déclenchée par la nitro quand sa
  jauge est pleine :
    Interceptor (110 PV, rapide)  : lame, passe sous une voiture et la retourne.
    Muscle (150 PV)               : harpon. Un appui l'arme 1,5 s (même sans
      nitro) : la première voiture à moins de 48 m, devant ou à côté, est prise.
    Juggernaut (190 PV, lent)     : bulldozer, traverse les immeubles moyens.
      Son point faible est à l'arrière : +50 % de dégâts.
- L'arme spéciale se voit sur la voiture, les tirs partent de son lanceur.
- Les façades cassent sous les tirs : immeuble abîmé, éventré, puis effondré.
- Ambiance « Dynamique » : le jour, la nuit et la météo changent en cours de
  partie. Les ambiances fixes restent disponibles.
- Pads orange : arme spéciale. Pads verts : réparation.
- Durée, limite de kills, ville et ambiance au choix. Le plan de la ville est
  tiré au hasard à chaque partie ; en ligne, tout le monde joue dans la ville de
  l'hôte. Son numéro est affiché : à donner si vous signalez un problème.
- Mines : une lampe rouge les signale jusqu'à 150 m et un disque montre leur zone.
  Un bip discret prévient quand vous roulez droit dessus. Rien sur la carte.
- Les sons viennent du bon côté et baissent avec la distance.
- Nitro : la jauge remonte en frôlant voitures et murs à grande vitesse, et à
  chaque kill.
- Pare-chocs à pointes (à monter dans le Garage) : embroche jusqu'à 8
  piétons. Plus la brochette est longue, plus vos points sont multipliés. Un gros
  choc les décroche, une explosion fait tout perdre. L'option « Sang » se coupe
  dans Options > Affichage.
- Grues de chantier : tirer sur le câble pour lâcher la boule de démolition.
- Citerne folle : elle traverse la ville de temps en temps et explose très fort.
- Un immeuble abattu tremble 1 à 3 secondes, puis tombe du côté touché et peut
  entraîner ses voisins.
- Deux roquettes ou deux missiles directs détruisent n'importe quelle voiture.
- Missile : un virage serré au bon moment l'esquive. Les leurres le détournent ;
  lâchés dans la dernière demi-seconde, ils le renvoient au tireur.
- Switch (rare, sur les pads) : échange votre place avec un adversaire au hasard.
  S'il meurt dans les 3 secondes, le kill est pour vous.
- Patate chaude (rare, sur les pads) : colle une bombe de 8 secondes à un
  adversaire. Celui qui la porte s'en débarrasse en touchant une autre voiture.
- Trou noir (rare, sur les pads) : aspire les voitures proches, puis explose.
- Fantôme (rare, sur les pads) : hors des cartes et des viseurs pendant 8
  secondes, jusqu'à votre premier tir.
- Frappe orbitale : elle se gagne en détruisant le convoi blindé ou la citerne en or, qui passe toutes les 2 minutes.
  Quittez les cercles rouges ou descendez dans un tunnel : la frappe tombe
  2,5 secondes après l'alerte.
- Mortier orbital (largage orbital seulement) : un clic, six obus à la suite.
  Chacun cherche tout seul une voiture à moins de 250 m du tireur et la détruit.
  Tout le monde est prévenu. Pour s'en sortir : leurres, tunnel ou gros freinage
  au dernier moment. Les immeubles arrêtent les obus.
- Contour rouge : adversaire. Contour doré : le plus recherché.

MISES A JOUR
------------------------------------------------------------------------
Au lancement, le jeu regarde la dernière version publiée sur
https://github.com/Fdl86/ApexDM/releases. Si elle est plus récente, il la
télécharge, l'installe et redémarre tout seul (Echap : plus tard). Si elle est
égale ou plus ancienne, ou sans internet, il démarre normalement. Tout reste
dans le dossier du jeu, les sauvegardes ne sont pas touchées.
Pour couper : Options > Affichage > Mise à jour auto.

JOUER A PLUSIEURS
------------------------------------------------------------------------
Chaque joueur a besoin de la même version : game.exe et, pour jouer en ligne,
EOSSDK-Win64-Shipping.dll dans le même dossier. Aucun compte Epic nécessaire.
- En ligne : l'hôte choisit Multijoueur > Créer une partie en ligne. Les autres
  ouvrent Multijoueur > Navigateur de serveurs, choisissent la partie, entrent
  puis se mettent « Prêt ». L'hôte lance le combat.
- Réseau local : l'hôte choisit Héberger en LAN direct. Les autres passent par
  le même navigateur, ou tapent l'adresse IP de l'hôte. Port UDP 27055 : si
  Windows demande l'autorisation du pare-feu, accepter les réseaux privés.
- Vérifier la connexion Epic : run.cmd --eos-check

VOIX ENTRE LES JOUEURS (en ligne seulement, pas en réseau local)
------------------------------------------------------------------------
Coupée au départ. La question est posée une seule fois, à l'entrée du premier
salon en ligne. Tout se règle ensuite dans Options > Voix (aussi dans le salon et
dans le menu Pause).
- Trois modes : coupée, touche pour parler (T) ou micro ouvert.
- Voix de proximité : on s'entend bien jusqu'à 15 m, puis de moins en moins,
  jusqu'au silence à 90 m. Dans le salon, tout le monde s'entend.
- Voix après un kill : quand un joueur en détruit un autre, leurs deux micros
  s'ouvrent 2,5 secondes, sans touche et sans distance. Seulement si les deux
  l'ont acceptée. Elle se coupe à part, sans couper le reste de la voix.
- Un voyant rouge « MICRO OUVERT » reste affiché tant que votre micro est ouvert.
  N le coupe à tout moment. Il se ferme aussi quand vous quittez la fenêtre.
- On peut ne plus entendre un joueur : ligne à son nom dans la page Voix.
- Les voix passent par les serveurs d'Epic Games et arrivent à tous les joueurs du
  salon qui ont activé la voix ; c'est leur jeu qui ne fait entendre que les
  joueurs proches ou l'adversaire du kill. Le jeu n'enregistre rien.

TRACES SUR LE PC
------------------------------------------------------------------------
Ce projet ne modifie ni le PATH, ni le registre, ni %APPDATA%. Tout vit dans
ce dossier : réglages et sauvegardes sont dans dist\saves\.
Si le jeu ou le pilote graphique se bloque, un journal reste dans ce dossier :
blocage_DATE.txt, créé au lancement suivant. Il n'est envoyé à personne.
Restent gérés par Windows et le pilote, hors de notre contrôle : cache de
shaders de la carte graphique, Prefetch, avis SmartScreen / Defender.
En ligne, le SDK Epic garde un identifiant anonyme dans le profil Windows. Le
jeu efface à la fermeture celui qu'il a créé ; s'il en reste un (jeu coupé
brutalement, ancienne version), clean.cmd epic l'efface, à faire avant de
supprimer le dossier.

CONDITIONS
------------------------------------------------------------------------
Le jeu est fourni tel quel, sans aucune garantie, et s'utilise à vos risques.
Il contient des composants d'Epic Online Services (EOSSDK-Win64-Shipping.dll),
propriété d'Epic Games. Epic Games ne donne aucune garantie et n'assume aucune
responsabilité ni obligation envers vous au titre de ces composants. Ils ne
peuvent être utilisés qu'avec ce jeu.
