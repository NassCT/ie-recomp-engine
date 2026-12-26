# Notes de version du kit du jeu

Traduction de en.md : mêmes versions, mêmes entrées.

## 0.1.65

### Ajouts
- **Difficulté des matchs** : Normal, Difficile ou Expert. En Expert, l'équipe adverse est nettement plus forte.
- **Météo et heure du jour** : neige, pluie, orage, brouillard, pétales, soir ou nuit, ou selon la saison. Désactivé au départ.
- **Les cadeaux en ligne de Nintendo sont de retour** : 12 objets et 60 joueurs, dans Multijoueur › Téléchargement. La cartouche japonaise en donne moins.
- **Images par seconde « Illimité »** : une 3D aussi fluide que ton PC le peut.
- **Zoom caméra, police du jeu et vitesse du texte** à régler dans le menu pause.
- **Accessibilité** : filtres de couleurs, contraste élevé, moins d'éclairs, taille du menu.
- **Menu pause en polonais et en portugais du Brésil**, traduit par des joueurs.

### Changé
- **Les sauvegardes rapides d'avant cette mise à jour ne se chargent plus** : sauvegarde dans le menu du jeu avant de mettre à jour. Tes sauvegardes, réglages et succès sont gardés.
- **Une 3D environ deux fois plus rapide**, et plus proche de la DS.
- **Un menu pause mieux rangé**. FXAA et FSR 1 disparaissent, et la 3D va jusqu'à ×8.
- **Écran large** : le petit écran ne cache plus le jeu.
- **Un journal plus clair** : si le jeu plante, il dit la cause et l'endroit.

### Corrigé
- **La sauvegarde du jeu s'écrit d'un coup** : fermer le jeu au mauvais moment ne l'abîme plus. Pas encore sur la cartouche japonaise.
- **Image** : joueurs absents sur les bords en écran large, et défauts pendant les supertechniques.
- **Manette** : branchée pendant le jeu, elle marche aussi dans le menu pause.

## 0.1.64

### Corrigé
- **Windows : le jeu se prépare de nouveau avec le launcher 0.1.32** : le kit 0.1.63 demandait deux bibliothèques Windows que le launcher 0.1.32 n'ajoute pas, et la préparation s'arrêtait. Elles sont maintenant chargées pendant la partie.

## 0.1.63

### Ajouts
- **Nouvelles cartouches** : Inazuma Eleven (Espagne), Inazuma Eleven 2 Tempesta di Fuoco et Bufera di Neve (Italie), et Inazuma Eleven 2 Tormenta de Fuego et Ventisca Eterna (Espagne), chacune avec son mod de texte HD.
- **Inazuma Eleven (Japon) en aperçu** : la cartouche japonaise se joue, avec ses trois emplacements de sauvegarde. Elle reste marquée « Aperçu » pour l'instant.
- **Espagnol et allemand** dans le menu pause et les succès.
- **Deuxième fenêtre** : l'écran du bas peut s'ouvrir dans sa propre fenêtre, à poser sur un autre moniteur.
- **Limite à 30 i/s** : une image sur deux est affichée pendant que le jeu, le son et les commandes gardent toute leur vitesse.
- **Écran large 16:10** : un nouveau choix ; Auto le prend sur les écrans de cette forme, comme le Steam Deck.
- **Test de performance** : un bouton de la page Affichage conseille la plus haute résolution 3D que ton PC tient sans ralentir.
- **Schéma des commandes** : la page Commandes montre une DS ; clique sur un de ses boutons pour lui donner une touche.
- **Succès dans RecompLauncher** : le jeu envoie ses succès à RecompLauncher.
- **Discord pour Inazuma Eleven** : où tu es, ton match et son score en direct, sur toutes les cartouches d'Inazuma Eleven.
- **FXAA, SMAA et AMD FSR 1 sur Mac**.

### Changé
- **Avertissement quand ton PC ne suit pas** : au-dessus de ×2, si les images arrivent en retard ou si le son coupe un moment, le jeu le signale une fois et le menu pause propose une résolution 3D plus basse. Rien ne change sans ton choix.
- **Retour en arrière plus léger** : en 3D haute, il garde ses 30 secondes et coûte beaucoup moins.
- **3D plus rapide en haute résolution** : dessinée sur jusqu'à quatre cœurs du processeur, environ 2,6 fois plus vite en ×4.
- **Un écran large plus large** : les personnages en 3D sur les côtés restent visibles, et les cartouches européennes d'Inazuma Eleven ont l'écran tactile élargi et le sac.

### Corrigé
- **Clics dans le son** après un moment chargé, et retard du son plus long au démarrage.
- **Trait fin à côté des boîtes de dialogue** en écran large.
- **Menu pause à la manette** : B revient à la liste des pages avant de fermer le menu.
- **Le sac en écran large** : un seul toucher ouvre de nouveau le menu après avoir glissé le sac au bord de l'écran.
- **Faux « fichier manquant »** dans la page Dépanner de RecompLauncher.
- **Dossiers Windows** dont le nom contient des lettres accentuées ou japonaises.
- **Écrans de 120 à 240 Hz** : une image fluide, sans déchirure.
- **Journal du jeu qui pouvait remplir le disque**, et fichiers de réglages abîmés si le jeu se fermait pendant un enregistrement.
- **Nombreuses corrections de stabilité** : mémoire, son, tâches de fond et image.

## 0.1.62

### Ajouts
- **Résolution 3D automatique** : un nouveau choix « Auto » monte ou baisse la résolution 3D selon ce que ton PC tient sans ralentir. ×2 reste le réglage par défaut.
- **Noms des techniques en HD** : avec une police HD choisie dans le mod « Texte HD », le nom affiché au-dessus d'une technique en match est net lui aussi.
- **macOS et Linux testés** : le kit est testé sur un Mac à puce Apple et sous Linux (Fedora).

### Changé
- **Un mod de texte HD plus clair** : son nom dit ce qu'il fait, et le jeu travaille moins quand aucune police HD n'est choisie.
- **Les cartes des sauvegardes rapides** du menu pause ont des coins légèrement arrondis.

### Corrigé
- **Menu pause à la manette** : la croix parcourt les réglages, L/R changent de page, et aller à droite depuis la liste des pages entre toujours dans la page.
- **Ralentissements en haute résolution 3D** : le jeu garde sa vitesse et le son ne coupe plus quand le PC ne suit pas.
- **3D qui tremblait ou passait de nette à pixelisée** après un moment chargé.
- **Les images intermédiaires** se mettent en pause d'elles-mêmes quand le PC ne suit pas.
- **Fines lignes sombres au sol** le long des bords du terrain 3D en haute résolution.
- **Petits sauts dans le son** après une image en retard.
- **Écran large** : le stylet agit dans les bandes de côté, marcher au stylet ne fait plus demi-tour passé le bord, et les cartouches européennes ont aussi le tactile et le sac élargis.
- **Les contours** des boutons du menu pause ne sont plus en pointillés ni coupés.
- **Redémarrer depuis le menu pause** fonctionne quand le jeu est lancé par le launcher.
- **Plantage au chargement d'une sauvegarde rapide en 3D ×2 ou plus**, blocage après un plantage, données du jeu illisibles qui fermaient le jeu sans rien dire, et fichiers de réglages enregistrés par le Bloc-notes.

## 0.1.61

### Ajouts
- **Inazuma Eleven 2 en anglais** : les cartouches européennes, Firestorm et Blizzard, sont prises en charge, avec leurs propres sauvegardes, réglages, succès et présence Discord, et le menu pause en anglais.
- **Menus en italien et en japonais** : le menu pause existe aussi en italien et en japonais. Il démarre en anglais et se change dans le launcher ou dans Général. Ces traductions sont nouvelles : les corrections de locuteurs natifs sont les bienvenues.
- **Écran tactile à la manette** : le stick droit déplace un curseur sur l'écran du bas, un clic du stick gauche maintient le stylet posé (pour tracer passes et courses en match) et un clic du stick droit touche ; les matchs se jouent maintenant avec une manette seule (Steam Deck, Big Picture). Vitesse et accélération dans Commandes.
- **Couper le son** : la page Son coupe le son du jeu, ou seulement quand sa fenêtre n'est pas active (désactivé par défaut).
- **Effacer une sauvegarde rapide** : la corbeille sur la carte d'une sauvegarde rapide l'efface, après confirmation.

### Changé
- **Nouveaux réglages par défaut** : une nouvelle installation démarre en plein écran, avec l'écran large sur Auto, le volume à 35 et les menus en anglais. Les réglages que vous avez déjà changés sont gardés.
- **Écran large sur Auto** : un nouveau premier choix, Auto, prend 16:9, 21:9 ou Désactivé d'après la forme de votre écran, et choisit à nouveau quand la fenêtre passe sur un autre écran.
- **Petit écran remis en place** : un double-clic sur le petit écran avec le bouton droit de la souris le remet à sa place et à sa taille habituelles ; un message en jaune sous ses réglages explique la souris.
- **Icônes des boutons selon ce que vous utilisez** : sur Auto, les menus montrent les touches du clavier après un appui sur une touche, et les boutons de la dernière manette utilisée (Xbox, PlayStation ou Nintendo).
- **Présence Discord toujours active** : elle n'a plus de réglage ; comme avant, elle ne s'affiche que si l'application Discord est ouverte.
- **Écran large en un seul réglage** : Affichage a maintenant un seul choix « Écran large », Désactivé, 16:9 ou 21:9, qui donne sa forme à la fenêtre et élargit la 3D en même temps ; il remplace les dispositions Large et Ultra-large et l'option « 3D en écran large », et votre choix actuel est gardé.
- **Charger une sauvegarde rapide demande confirmation** : comme pour enregistrer par-dessus, puisque là où vous en êtes dans le jeu est perdu.
- **Touches par leur place** : Commandes a un interrupteur pour lier les touches à la lettre imprimée dessus plutôt qu'à leur place sur le clavier.
- **Retour en arrière à la manette** : maintenir L2 revient en arrière, maintenir R2 accélère toujours.

### Corrigé
- **Les sauvegardes rapides reviennent avec leurs mods** : chaque ensemble de mods qui change les fichiers du jeu a ses propres emplacements de sauvegarde rapide, et ils reviennent maintenant dès que les mêmes mods sont réactivés, même après un nouvel enregistrement dans l'éditeur du launcher ou un mod remis sous un autre nom. Le menu pause indique à quels mods vont les emplacements.
- **Personnages nets avec le FSR 1, le SMAA, le FXAA et le lissage des textures** : les personnages sur les cartes, les portraits, les boîtes de texte et les menus que le jeu dessine en 3D gardent leurs pixels nets ; ces options ne touchent plus que le reste de la 3D (sol, bâtiments).
- **Défilement fluide** : l'image ne saccade plus et ne se déchire plus en défilant, surtout en plein écran. Un nouveau réglage Synchro verticale dans Affichage (Auto par défaut) montre chaque image au rythme des écrans à 60 Hz ; le jeu tourne alors 0,3 % plus vite, ce qui ne s'entend ni ne se voit.
- **Micro-coupures du son** : moins de ces rares coupures très courtes, comme un casque débranché un instant : sauvegarder dans le jeu ne bloque plus une image, le son a un peu plus de marge, et quand il doit s'arrêter (une image très en retard, la pause, le chargement d'une sauvegarde rapide) il s'éteint en fondu au lieu de se couper.
- **Coupures du son** : charger une sauvegarde rapide ou revenir en arrière n'ajoute plus de retard au son, et le journal note chaque moment où le son s'interrompt, pour traquer les craquements restants (une résolution 3D trop haute pour le processeur en cause).
- **Écran tactile en écran large** : en 16:9 et 21:9, la souris et le curseur du stylet à la manette touchent maintenant l'écran du bas sur toute sa largeur, plus seulement au milieu. Le jeu, lui, s'arrête au bord de son écran d'origine : un toucher sur les côtés agit sur ce bord, et le sac se fait glisser jusqu'à lui mais pas au-delà.
- **Menu pause dans les quatre langues** : « Redémarrer » s'affiche de nouveau en entier, les boutons Sauvegarder et Charger se partagent la largeur selon leur texte, les textes ne débordent plus des bords des boutons, et le curseur du volume ne cache plus « 100 % ».
- **Succès en italien et en japonais** : leurs noms et descriptions sont traduits, et la police japonaise contient tous leurs caractères.

## 0.1.60

### Ajouts
- **Inazuma Eleven 1** : le kit fabrique aussi Inazuma Eleven 1 depuis votre cartouche française, anglaise ou italienne, avec ses propres sauvegardes, réglages, succès et présence Discord.
- **Disposition des écrans** : un seul réglage « Disposition des écrans » dans Affichage : Superposés, Côte à côte, Un seul écran, Hybride, Large et Ultra-large, avec un petit second écran que vous pouvez déplacer et agrandir.
- **3D en écran large (expérimental)** : en disposition Large et Ultra-large, la 3D peut remplir la largeur en plus au lieu d'afficher des bandes.
- **Lissage des échantillons** : une nouvelle option du Son qui adoucit les instruments du jeu ; coupée par défaut pour garder le son de la DS.
- **Mods de musique** : un mod peut remplacer un morceau joué par le jeu (cartes, matchs, menus) par son propre fichier son.

### Changé
- **Menu pause refait** : même style que le launcher, texte plus grand, et les réglages sans effet sont grisés.
- **Chaque réglage à un seul endroit** : l'affichage, le son, l'avance rapide, le retour en arrière et les notifications des succès se règlent dans le menu pause ; la langue se choisit dans le launcher ou dans Général.

### Corrigé
- **Son** : plus de craquements, et le son ne se décale plus de l'image avec le temps ; le volume et la hauteur sont maintenant ceux de la DS.
- **Menus sans fil** : Nintendo WFC ne reste plus sur un écran blanc, et la création d'un échange se laisse annuler.
- **Contours du ballon et des personnages** : les contours tombent juste avec l'anticrénelage.
- **Anticrénelage et FSR 1** : ils marchent maintenant quand l'API graphique est sur « Auto ».

## 0.1.59

### Ajouts
- **Inazuma Eleven 2 Tempête de Glace** : le jeu lit maintenant la cartouche française de Tempête de Glace en plus de Tempête de Feu, avec ses propres sauvegardes, réglages et sauvegardes rapides.

### Changé
- **Invitez vos amis depuis Discord** : pendant que vous jouez, vos amis peuvent demander à rejoindre depuis votre profil et vous pouvez les inviter depuis une conversation. Le multijoueur lui-même viendra plus tard ; pour l'instant, cela ouvre leur launcher.
- **Noms de fichiers d'après le nom anglais de chaque version** : les fichiers de Tempête de Feu s'appellent maintenant ie2firestorm, ceux de Tempête de Glace ie2blizzard. Les fichiers aux anciens noms sont toujours lus.

### Corrigé
- **Sauvegardes rapides et mods** : chaque ensemble de mods a maintenant ses propres emplacements de sauvegarde rapide. Activer ou désactiver des mods n'écrase plus et ne cache plus vos sauvegardes rapides, et elles reviennent quand les mêmes mods sont de nouveau activés.

## 0.1.58

### Modifié
- **L'icône du jeu** : la fenêtre du jeu et son bouton dans la barre des tâches affichent maintenant l'icône de votre cartouche (celle que la DS montre dans son menu), lue dans la cartouche à chaque lancement.
- **Journaux de session en anglais** : les journaux de chaque session de jeu (dossier logs) sont maintenant entièrement en anglais, et le fichier d'historique s'appelle history.txt.

## 0.1.57

### Modifié
- **Les lettres du jeu par défaut** : le mod « TexteHD » garde maintenant les lettres du jeu, qui restent nettes à toutes les résolutions. Les polices Atkinson Hyperlegible et Rubik sont toujours là : choisissez-en une dans les options du mod (page Mods).

## 0.1.56

### Modifié
- **3D plus fluide plus souvent** : avec « 3D plus fluide (60 i/s) », les images intermédiaires apparaissent maintenant aussi quand la caméra bouge et que des éléments du décor entrent dans le champ ou en sortent, dans les scènes comme en match. Avant, la 3D repassait à 30 images par seconde environ une fois sur huit.

## 0.1.55

### Modifié
- **Packs de textures HD sans à-coups** : les images d’un pack de textures sont maintenant lues en arrière-plan, le jeu ne se fige plus un instant en entrant dans un nouveau lieu ; chaque image apparaît dès qu’elle est prête.

## 0.1.54

### Ajouté
- **Textures lissées** : une nouvelle option (launcher : Réglages, Affichage ; menu pause : Affichage) filtre les images de la 3D au lieu de montrer leurs pixels, sans bord sombre autour des feuillages et des grillages. Coupée par défaut, comme sur DS ; seulement avec la résolution 3D au-dessus de ×1.

## 0.1.53

### Ajouté
- **Packs de textures HD** : un mod peut maintenant remplacer les images des scènes 3D (le terrain, les joueurs, la ville) par des versions plus nettes, jusqu’à 16 fois plus grandes, visibles avec la résolution 3D au-dessus de ×1. Pour les moddeurs : voir « HD textures » dans le guide des mods.

## 0.1.52

### Modifié
- **Moins gourmand pour le processeur** : les couches 2D des écrans s’assemblent plus vite, chaque image prend environ 30 % de temps en moins en résolution normale et en ×2, avec exactement la même image. Le jeu tourne mieux sur les PC modestes.

## 0.1.51

### Modifié
- **La 3D en haute définition plus rapide** : les scènes 3D se dessinent environ un sixième plus vite quand la résolution 3D est augmentée, avec exactement la même image. Moins de ralentissements en ×3 et ×4.

## 0.1.50

### Modifié
- **Les cinématiques sur Discord** : pendant une vidéo du jeu, ton profil Discord affiche « Regarde une cinématique ».

## 0.1.49

### Modifié
- **La région sur Discord** : ton profil Discord affiche aussi la région où tu te trouves, avant le lieu (« Chapitre 1 · Tokyo · Cour du collège »), avec les noms du jeu : Tokyo, Nara, Hokkaïdo, Kyoto, Ehime, Osaka, Fukuoka, Okinawa, Mont Fuji.

## 0.1.48

### Corrigé
- **Traînées bleues sur l’écran Formation** : le terrain de l’écran Formation (Menu, Formation, Match ou Défi) n’a plus de lignes bleues qui le traversent en diagonale.

## 0.1.47

### Modifié
- **Le score du match sur Discord** : pendant un match, ton profil Discord affiche le score à côté de « En match » (« En match · 2 - 1 »), avec le nom des deux équipes quand le jeu connaît l’adversaire.

## 0.1.46

### Modifié
- **Discord montre où tu es** : à côté de ton chapitre, ton profil Discord affiche le lieu où tu te trouves, avec le nom du jeu (« Chapitre 1 · Cour du collège »). Juste après un changement de lieu, tant que le jeu n’a pas affiché le nouveau nom, seul le chapitre est affiché.

## 0.1.45

### Modifié
- **Discord montre ce que tu fais** : sous ton chapitre, ton profil Discord affiche maintenant « En mode histoire », « En match » ou « Écran titre ». Le niveau de ton équipe passe dans la bulle du logo.

## 0.1.44

### Ajouté
- **Bouton « Rejoindre » sur Discord** : pendant que tu joues, tes amis voient un bouton « Rejoindre » sur ta présence Discord. Le multijoueur n’est pas encore là : pour l’instant, le bouton ouvre leur launcher et leur dit qu’il arrive bientôt.

## 0.1.43

### Modifié
- **Discord affiche Inazuma Eleven Recomp** : ton profil Discord affiche « Joue à Inazuma Eleven Recomp » avec le logo du launcher et le badge du jeu, ton chapitre (ou « Histoire terminée ») et le niveau de ton équipe. Seulement avec l’application Discord ouverte sur ton PC ; tu peux le couper dans Paramètres, À propos, dans le launcher.

## 0.1.42

### Modifié
- **Nouveau look pour le menu pause** : le menu du jeu ressemble maintenant au launcher : boutons penchés, mêmes couleurs bleu et orange, mêmes polices (Kanit pour les titres, Barlow pour le texte). Les cases à cocher des réglages deviennent des interrupteurs.

## 0.1.41

### Ajouté
- **Le jeu, fabriqué sur ton PC** : le launcher transforme ta propre cartouche d’Inazuma Eleven 2 en jeu pour PC. Rien du jeu n’est téléchargé : seulement les outils qui le fabriquent.
- **Texte HD bien net** : les lettres des dialogues, des menus et des noms de lieux peuvent être redessinées en haute résolution. Active le mod « TexteHD » dans la page Mods.
- **3D plus fluide (au choix)** : la 3D peut tourner à 60 images par seconde au lieu de 30. Active-la dans Affichage, Réglages avancés (« Images intermédiaires ») ; elle est coupée par défaut.
- **Noms des boutons de la manette** : la page Commandes affiche le nom de chaque bouton de ta manette (Xbox, PlayStation ou Nintendo).
- **Réglages des mods dans ta langue** : les mods peuvent afficher leurs réglages en français, sinon en anglais.
