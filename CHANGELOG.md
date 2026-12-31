# Changelog

Une partie par version. GitHub affiche dans la release celle qui porte le numéro de `kGameVersion` (`src/config.h`).

## 3.11.1

**Journal de blocage**
- Le jeu écrit maintenant, pendant la partie, ce qu'il est en train de faire : ville, étape du dessin, armes actives, mémoire. S'il ne répond plus, ou s'il s'arrête sur une erreur, ce journal reste sur le disque.
- Au lancement suivant, il est gardé dans le dossier `saves`, sous le nom `blocage_DATE.txt` (les cinq derniers). C'est le fichier à transmettre si le jeu ou le pilote de la carte graphique plante. Il ne contient aucun nom de joueur et n'est jamais envoyé tout seul.

**Cel-shading plus léger**
- En qualité Réaliste, le cel-shading utilise enfin les mêmes effets allégés que le reste du jeu, pour la même image. Dans notre essai sur une RX 7800 XT : environ 33 % d'images par seconde en plus.

**En ligne**
- Compatible avec la 3.11.0.

## 3.11.0

**Le Garage**
- Cliquez sur la carte du pilote dans le menu principal : l'Interceptor, la Muscle et le Juggernaut ont maintenant chacun leur réglage, utilisé en solo comme en multijoueur. « Copier sur les deux autres » donne le même aux trois.
- Carrosserie, style, peinture, pays, accessoire, klaxon, effet de kill et pare-chocs à pointes s'y règlent devant la voiture qui tourne. Ce qui est verrouillé se voit et s'écoute déjà, avec le niveau ou le défi demandé.
- « Préparer le combat » est allégé. Un clic sur la voiture ouvre le Garage.
- Votre voiture actuelle est recopiée sur les trois véhicules.

**40 niveaux de pilote** (toujours rien qui avantage en combat)
- Au moins une récompense par niveau. Ce que vous aviez reste acquis, et les nouveautés déjà gagnées vous attendent, signalées sur la carte du pilote.
- 13 accessoires absurdes : canard gonflable, corne de licorne, moustache géante, casseroles de mariage, clé de jouet mécanique, cuvette de toilettes, bouée flamant rose, nain de jardin, aileron de requin, oreilles de lapin, grille-pain qui éjecte ses tartines à chaque kill, hélice et couronne géante. Un adversaire sur trois en porte un.
- 6 peintures : drapeau de 12 pays, disco ball, vache, pastèque, fromage à trous et zèbre.
- 6 klaxons : hymne national (les premières notes, 12 pays), chèvre, coussin péteur, accordéon, rire de méchant et kazoo.
- 5 effets de kill : bulles de savon, pop-corn, pluie de canards, piste de danse et arc-en-ciel.
- Deux nouveaux titres, aux niveaux 30 et 40.

**Mortier orbital**
- Il remplace la salve orbitale, toujours dans les largages orbitaux. Un clic tire six obus à la suite : chacun cherche tout seul une voiture à moins de 250 m et la détruit d'un coup.
- Si personne n'est à portée, l'arme est gardée.
- Tout le monde est prévenu : annonce avec le nom du tireur, alarme, cercle rouge sous chaque cible.
- Pour s'en sortir : les leurres font perdre la cible à l'obus, un tunnel protège, un gros freinage au dernier moment aussi. Les immeubles arrêtent les obus.

**En ligne**
- Tout le monde doit avoir la 3.11.0 : elle ne joue pas avec les versions précédentes.

### Et tout le contenu de la 3.10.0, jamais publiée seule

**Des villes qui changent**
- Nouvelle ville à chaque partie : vous choisissez Neon City, Miami ou Hong Kong, le plan est tiré au hasard. En ligne, tout le monde joue dans la ville de l'hôte.
- Changer de ville dans les menus tire aussi un nouveau plan, même en revenant sur une ville déjà vue.
- Des contours irréguliers : le bord de la ville avance et recule, le périphérique le suit. Fini les villes carrées.
- Cinq quartiers, chacun avec ses hauteurs, ses couleurs et son mobilier : affaires, vieux centre, industriel, parc et chantier. Ils se lisent aussi sur la carte.
- Un plan vraiment différent : avenues en diagonale, canaux, grandes places et collines tirés au hasard. Neon City peut maintenant avoir des canaux ou des collines.
- Nouveaux bâtiments : entrepôts dans l'industriel, immeubles en construction et grues sur les chantiers.
- Un même numéro de plan ne donne plus la même ville qu'en 3.9.0.

**Voix entre les joueurs, en ligne**
- On s'entend quand on est proche : fort à côté, plus rien à 90 m. Au choix : touche pour parler (T) ou micro ouvert.
- Voix après un kill : quand un joueur en détruit un autre, leurs deux micros s'ouvrent 2,5 secondes, sans distance. Seulement si les deux l'ont acceptée.
- Coupée au départ : la question est posée une seule fois, à l'entrée du premier salon en ligne. La voix, et la voix après un kill, se coupent séparément dans le nouvel onglet Options > Voix.
- Un voyant rouge s'affiche tant que votre micro est ouvert, et N le coupe à tout moment. On peut aussi ne plus entendre un joueur.
- Les voix passent par les serveurs d'Epic Games jusqu'aux joueurs du salon qui ont activé la voix. Pas de voix en réseau local.

**Combat plus lisible**
- Mines : une lampe rouge les signale jusqu'à 150 m, un disque rouge montre où elles se déclenchent, et un bip discret prévient quand vous roulez droit dessus.
- Sons placés dans l'espace : un combat lointain s'entend faiblement, étouffé et du bon côté. Au-delà d'une certaine distance, on ne l'entend plus.

**Voitures**
- Quatre carrosseries par véhicule, à choisir dans le Garage : coupé, break de chasse, prototype ou long capot pour l'Interceptor ; fastback, pick-up, break ou hot-rod pour la Muscle ; camion, fourgon, tracteur ou coin blindé pour le Juggernaut.
- Seule l'apparence change : mêmes PV, même vitesse, même taille pour les tirs. Les adversaires en ont aussi de toutes les formes.
- Votre voiture actuelle ne change pas tant que vous ne choisissez pas une autre carrosserie.

**À débloquer en jouant** (rien de tout cela n'avantage en combat, et tout ce qui existait reste libre)
- Un élément nouveau à chaque niveau de pilote, du niveau 2 au niveau 16. L'expérience déjà gagnée compte.
- Peintures : carbone, caméléon, néon, chrome et or.
- Klaxons : camion, ah-ou-ga, sirène, cucaracha et 8-bit.
- Effets de kill, vus par tout le monde sur l'explosion de votre victime : confettis, flammes vertes, éclairs, feu d'artifice et pluie d'or.
- Six pièces rares par défi : peinture lave (25 immeubles tombés), peinture galaxie (5 victoires), klaxon canard (10 kills à la roquette), klaxon train (10 kills en percutant), effet fantôme (10 kills au missile guidé), effet supernova (5 kills d'affilée). Le compte des défis commence avec cette version, sauf pour les victoires.
- L'écran de fin annonce ce que vous venez de débloquer.

**Plus fluide**
- Même image, moins de calcul : débris, passants, mobilier, voitures volantes, halos des lampes, pluie et mini-carte coûtent moins cher au processeur. Sur notre PC d'essai, en 1280 x 720 et en Ultra : +16 % de FPS à Hong Kong, environ +65 % à Neon City et à Miami. Quand c'est la carte graphique qui limite, le gain est plus faible.

**Corrigé**
- Immeubles à coins arrondis : plus de fentes ni de pointes sombres dans les bords de toit, les balcons et les corniches, de près comme de loin.

**Commandes** : klaxon sur H ou croix haut de la manette, parler sur T ou clic du stick droit, couper le micro sur N. Tout est modifiable dans les options.

**En ligne** : chacun voit la carrosserie, la peinture et l'effet de kill des autres, et entend leur klaxon.

## 3.9.0

**Nouveau rendu réaliste**
- Façades, rues, végétation, eau, ciel et lumières refaits dans les trois villes, avec des textures photo.
- Cinq niveaux graphiques : Performance, Bas, Moyen, Élevé et Ultra. Performance garde l'ancien rendu, allégé pour les petits PC.
- FPS visés : le jeu baisse la finesse de la 3D quand le PC ne suit pas, et la remonte dès qu'il peut.
- Mesurer les FPS : chaque niveau est chronométré dans les trois villes, le résultat est écrit dans `mesure_fps.txt`.
- Les textures (environ 100 Mo) se téléchargent une seule fois, au premier lancement.

**Combat**
- Gatling : elle surchauffe après 4,2 s de tir continu et se bloque 3 s, mais refroidit plus vite.
- Plaquage mortel : percutez un adversaire pour l'écraser contre un mur.
- Immeubles renversés : la roquette et le missile les font tomber à l'opposé du tireur, la Gatling vers lui.
- Bornes d'armes : l'arme proposée est visible en 3D, avec son nom et sa couleur.
- Épaves : une voiture détruite laisse tomber son arme.
- Bots : quatre caractères, kamikaze, chasseur, démolisseur et charognard.
- Porteur de la frappe orbitale : toutes les 2 minutes, un convoi blindé ou une citerne en or traverse la ville, annoncé et marqué en doré. Détruisez-le et ramassez la frappe. La citerne en or est deux fois plus solide qu'une citerne ordinaire.
- Tirs et décor : les balles, les missiles et la visée ne traversent plus les bretelles du périphérique, les glissières, les tremplins ni les ruines.
- Bots : ils ne mitraillent plus une façade quand un adversaire se trouve juste derrière.
- Frappe orbitale : douze cercles rouges apparaissent dans la ville, la moitié sur la route d'adversaires tirés au hasard. 2,5 s plus tard, des colonnes de feu y tombent l'une après l'autre : 150 dégâts dans le cercle, rien en dehors. Les tunnels protègent, et le tireur n'est pas épargné.
- Trois armes rares sur les bornes, à usage unique :
  - Patate chaude : une bombe de 8 s se colle à un adversaire, qui s'en débarrasse en touchant une autre voiture.
  - Trou noir : aspire les voitures à 30 m pendant 3 s, puis explose.
  - Fantôme : invisible sur la carte et impossible à verrouiller pendant 8 s, jusqu'au premier tir.
- Séisme : annoncé 5 s avant, il fait tomber plusieurs immeubles d'un quartier.
- Nitro illimitée pour tous pendant 20 s, de temps en temps.
- Dérapage : un long dérapage recharge la nitro.
- Switch : une arme rare des bornes, à usage unique. Elle échange votre place avec un adversaire au hasard, chacun garde sa voiture et ses PV. Les missiles qui vous suivaient visent l'autre, et s'il meurt dans les 3 s, le kill est pour vous.
- Missile guidé : plus lent (270 km/h) et moins agile, un virage serré au bon moment l'esquive.
- Leurres : lâchés dans la dernière demi-seconde, ils renvoient le missile à son tireur.

**Lisibilité**
- Écran de combat allégé : place et kills en haut à gauche, une seule ligne d'annonce, vie et arme en bas. Le classement complet s'affiche en gardant Tab (Select à la manette).
- Alerte missile : une flèche, le temps restant, et du rouge seulement du côté d'où il arrive.
- Adversaires entourés de rouge, le plus recherché en doré. Voitures garées et circulation plus ternes.
- Most Wanted : plus de colonne de lumière sur votre voiture, un halo plus discret. Chez un adversaire, la colonne s'efface de près et le losange reste affiché, même pendant un autre événement (sauf en Fantôme).
- Murets des quais, des bretelles et des tunnels marqués de bandes jaunes et noires.
- Ruines d'immeubles : elles épousent la pente au lieu de flotter au-dessus du sol.

**Confort**
- Le menu s'affiche tout de suite, la ville se prépare en arrière-plan. Changer de ville ne bloque plus le menu.
- Premier lancement d'une version : les effets sont compilés par un second jeu invisible, le menu reste fluide pendant ce temps (une vingtaine de secondes).
- Écran gris pendant le compte à rebours et en fin de partie.
- Cris des passants variés.
- Halo lumineux au sol autour des voitures retiré.
- Compteur de FPS stable, et kill cam tenue jusqu'au retour en jeu.

**En ligne** : tous les joueurs doivent avoir la 3.9.0.
