# Changelog

Une partie par version. GitHub affiche dans la release celle qui porte le numéro de `kGameVersion` (`src/config.h`).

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
