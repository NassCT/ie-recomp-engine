# Moteur IE Recomp : Inazuma Eleven 2 et Inazuma Eleven

[English](README.md) · **Français** · [Italiano](docs/lang/README.it.md) · [日本語](docs/lang/README.ja.md) · [Español](docs/lang/README.es.md) · [Deutsch](docs/lang/README.de.md)

<p align="center">
  <img src="docs/media/compare-field-ds.png" width="200" alt="Rue ouest d'Ehime sur Nintendo DS : la carte sur l'écran du haut, la ville en 3D sur celui du bas, à la résolution d'origine">
  <img src="docs/media/compare-field-recomp.webp" width="533" alt="Le même instant dans IE Recomp : la ville en 3D nette dans une fenêtre 16:9, la carte en petit écran dans un coin">
  <br><sub><b>À gauche :</b> la DS (×1, les deux écrans comme sur la console). <b>À droite :</b> la même image dans le port : 3D ×4, SMAA, texte HD, écran large 16:9.</sub>
</p>

Un portage PC et Android natif d'**Inazuma Eleven 2** (Tempête de Feu / Firestorm / Tempesta di Fuoco / Tormenta de Fuego et Tempête de Glace / Blizzard / Bufera di Neve / Ventisca Eterna) et d'**Inazuma Eleven** (Nintendo DS) par **recompilation statique** : le code ARM du jeu est traduit en C++ puis compilé nativement, et le matériel DS utilisé par le jeu (graphismes 2D et 3D, son, écran tactile, cartouche, ARM7) est réimplémenté autour. Aucun émulateur.

**Pour jouer, récupère le launcher : [IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest).** Il télécharge le kit de ce moteur, vérifie ton dump et compile le jeu sur ton PC.

> [!IMPORTANT]
> **Le jeu n'est pas inclus.** Le dépôt et le kit ne contiennent aucune donnée ni aucun code du jeu : le launcher prépare et compile le jeu sur le PC du joueur à partir d'un dump de **sa propre** cartouche. Ce projet de fan est à but non lucratif et sans aucune affiliation avec LEVEL-5 ou Nintendo.

<p align="center">
  <img src="docs/media/compare-match-ds.png" width="200" alt="Une technique spéciale en match contre Epsilon sur DS">
  <img src="docs/media/compare-match-recomp.webp" width="533" alt="La même technique spéciale dans le port, 3D nette dans une fenêtre 16:9">
  <br><sub>Une technique spéciale en match (« Pluie de météores », cartouche française), DS et portage, même image.</sub>
</p>

## Ce que le portage ajoute

- **3D multi-cœur et post-traitement GPU :** résolution 3D de ×1 à ×10 la taille de la DS (ou « Auto », par défaut), rastériseur multi-cœur par bandes de 16 lignes (gain ×2,60 en ×4, identique au bit près) avec benchmark de performance intégré (`--benchmark`), lissage des textures, lissage des contours (SMAA) sur `SDL_GPU` (shaders précompilés Vulkan SPIR-V, Direct3D 12 DXIL et Metal MSL 2.3 natifs macOS) ; limite d'affichage optionnelle à **30 i/s** (jeu maintenu à 60 Hz) pour les outils de génération d'images.
- **Affichage et écran large :** quatre dispositions des écrans (superposés, côte à côte, écran unique, hybride), une **deuxième fenêtre indépendante** optionnelle pour l'écran du bas, et un seul réglage « **Écran large** » (Auto par défaut, 16:10, 16:9, 21:9 ou Désactivé) qui élargit la 3D, le tri GX `BOX_TEST` et les personnages 3D, avec l'autre écran en petit écran déplaçable et redimensionnable à la souris.
- **Confort :** 6 sauvegardes rapides, retour en arrière, accélération et A automatique.
- **Commandes et interface en 6 langues :** clavier, souris sur l'écran tactile et manettes (curseur de stylet sur le stick droit permettant de jouer les matchs entièrement à la manette), tous reconfigurables via un **schéma interactif de la Nintendo DS** dans la page Commandes ; menu pause et avis en **6 langues** : anglais (par défaut), français, italien, japonais, espagnol et allemand.
- **Succès, Discord et diagnostic :** succès locaux par sauvegarde en 6 langues avec pont **Recomp Achievements** (`RL_SESSION`) pour RecompLauncher, présence Discord (toujours active, lieux et scores de match en direct sur IE1 et IE2), et journal de session avec relecture exacte pour les rapports de bug (F8).
- **Application hôte Android v1 :** une seule application hôte sans données du jeu (`io.github.nassct.ierecomp`) traduite en 6 langues qui charge les modules `.iemod` compilés sur PC, avec commandes tactiles, titres d'origine des cartouches, sécurité de reprise rapide (emplacement 0) et copies de sécurité `.zip` vérifiées via SAF Android ([`ANDROID.md`](docs/development/ANDROID.md)).
- **Mods :** dossiers ou archives `.zip` par patchs BPS sans données du jeu ([`MODS.md`](docs/modding/MODS.md)) ; les mods de texte HD fournis (`TexteHD`, `TexteHD-en`, `TexteHD-it`, `TexteHD-es`) redessinent le texte du jeu à la résolution de la fenêtre avec la police choisie (désactivés par défaut).

<p align="center">
  <img src="docs/media/widescreen-21-9.webp" width="740" alt="Ehime en écran large 21:9 : la 3D élargie, la carte en petit écran dans un coin">
  <br><sub>Écran large 21:9 (expérimental).</sub>
</p>

> [!NOTE]
> **Limites.** Le rastériseur 3D tourne sur le processeur par bandes horizontales de 16 lignes (1 à 4 fils automatiquement, jusqu'à 16 avec `NTR_3D_THREADS`) ; son coût augmente avec le carré de l'échelle (environ 4 ms par image en ×1 et 11 ms en ×4 sur le PC du développeur), donc ×6 et au-delà demandent un processeur puissant. Le lissage des contours (SMAA) exige `SDL_GPU` (Vulkan, Direct3D 12 ou Metal via MSL 2.3) et n'agit que sur la 3D ; le lissage des textures, l'interpolation, le texte HD et les textures HD demandent une échelle supérieure à ×1. L'écran large élargit la 3D du moteur A, le tri GX `BOX_TEST` et `Sprite3D_IsOnScreen` sur toutes les cartouches : la 2D reste en 4:3 au centre, certains objets écartés ailleurs dans le code ARM peuvent encore apparaître sur les bords, et les écrans sans 3D restent en 4:3. Détails : [`GRAPHICS.md`](docs/graphics/GRAPHICS.md).

## Dumps acceptés (13 cartouches vérifiées)

| Jeu | Région · Langue | Code | Avancement | SHA-1 du `.nds` |
|---|---|---|---|---|
| Inazuma Eleven 2 : Tempête de Feu | FRA · FR | `BEEF` | 100 % (histoire + après-jeu) | `233487cc3526194a40cc0f83e6b69b771c48eb31` |
| Inazuma Eleven 2 : Tempête de Glace | FRA · FR | `BEBF` | 100 % (histoire + après-jeu) | `8d14f2c396c52502f3c1b2386fb9b94648f1bd22` |
| Inazuma Eleven 2: Firestorm | EUR · EN | `BEEP` | Chapitres essayés | `e4fc850fb5e574d5cce7b33ea333a4851eaea061` |
| Inazuma Eleven 2: Blizzard | EUR · EN | `BEBP` | Chapitres essayés | `18f2efd017f9e17779dbbb2c6834fd5e46b7459c` |
| Inazuma Eleven 2: Tempesta di Fuoco | ITA · IT | `BEEI` | Testé | `c2c7469648bca819ba73a56f341d14806baf0bc5` |
| Inazuma Eleven 2: Bufera di Neve | ITA · IT | `BEBI` | Testé | `2a5a4673e45f674a2d69881c27f0e4507be774ac` |
| Inazuma Eleven 2: Tormenta de Fuego | ESP · ES | `BEES` | Testé | `d5332d94137e5378a548f7bb3a7b8431f353743a` |
| Inazuma Eleven 2: Ventisca Eterna | ESP · ES | `BEBS` | Testé | `2d261051432e60f74fb7fa0da747ff4f70816c88` |
| Inazuma Eleven | FRA · FR | `YEEF` | 100 % (histoire + après-jeu) | `7fd6dfbd3821b17e0f8dbbf0bcea151c659d2b52` |
| Inazuma Eleven | EUR · EN | `YEEP` | Chapitres essayés | `d55169c0b93d26b4037379d3b81a61b5404945e5` |
| Inazuma Eleven | ITA · IT | `YEEI` | Chapitres essayés | `c9208e3548a690bf74a481c4eaad61277fe862e5` |
| Inazuma Eleven | ESP · ES | `YEES` | Testé | `bd19705d83b1ccaf512ee873ff6ff574d8e211de` |
| イナズマイレブン | JPN · JA | `YEEJ` | **Aperçu** (démarrage, ch. 1, sauvegarde vérifiés) | `e74f1ccb2e948dea1f094a89df6247ce4fd631da` |

Seuls ces 13 dumps non modifiés sont acceptés (`config/<jeu>/dumps.json`, avec la `region` et les `languages` de chaque cartouche).
*Avancement* : part du jeu parcourue sur cette cartouche ; les versions européennes « testées » exécutent le même programme qu'une version française à 100 %. « Chapitres essayés » : un moment dans chaque chapitre (marcher, menus, sauvegarde, dialogue, début de match), depuis des sauvegardes de la version française.
Pour Inazuma Eleven 2 (`ie2fr`, `ie2en`, `ie2it`, `ie2es`), les deux éditions partagent un seul exécutable par langue (le contenu propre à chaque édition provient de la cartouche du joueur) ; chaque cartouche européenne d'IE1 (`ie1`, `ie1en`, `ie1it`, `ie1es`) possède sa propre langue.
La cartouche japonaise *イナズマイレブン* de 2008 (`ie1jp`, `YEEJ`) repose sur une compilation NitroSDK 4.2 distincte (68 overlays, sans DS Protect ; [`OVERLAYS-IE1.md`](docs/OVERLAYS-IE1.md)) et conserve l'étiquette **Aperçu** en attendant une partie complète.

<a id="commandes"></a>
<details>
<summary><b>Commandes</b></summary>

Les touches sont assignées par position sur le clavier : sur un clavier français (AZERTY) elles correspondent au tableau ci-dessous ; sur un clavier QWERTY, les mêmes emplacements donnent W A S D, Q E et Z X C V.

| DS | Clavier (libellés AZERTY) | Manette |
|---|---|---|
| Croix directionnelle | Z Q S D ou flèches | Croix ou stick gauche |
| A / B / X / Y | V / C / X / W | Boutons par position, comme sur une manette Nintendo |
| L / R | A / E | Gâchettes hautes |
| Start / Select | Entrée / Maj ou Retour arrière | Start / Back |
| Écran tactile | Souris sur l'écran du bas | Stick droit pour déplacer le curseur ; clic stick gauche maintient le stylet (glisser), clic stick droit tape |

Menu pause : Échap. Accélération : Tab (maintenu) ou F2 (sur manette : R2 maintenu). A automatique : F (maintenu) ou F3. Sauvegardes rapides : F5 sauvegarder, F9 charger, F6 et F7 changer d'emplacement. Retour en arrière : R (maintenu ; sur manette : L2 maintenu). Pause : P. Inverser les écrans : F4. Marquer un problème dans le journal : F8. Plein écran : F11. Capture d'écran : F12.
Le schéma visuel interactif de la DS et les réglages du curseur stylet (stick, vitesse, accélération) se trouvent dans la page Commandes du menu pause.
Tout est modifiable dans `ie2firestorm.ini`, le launcher ou le menu pause.

</details>

## Compiler le moteur

Le moteur prend en charge plusieurs jeux (`config/<jeu>`, `runtime/src/known_dumps_<jeu>.h`, `runtime/src/game_<jeu>.h`) ; chaque jeu se compile depuis la même arborescence (`--game ie1en`) et le kit les contient tous.

<details>
<summary><b>Étapes de compilation</b></summary>

Prérequis : Python 3.12+, CMake 3.28+, Ninja, un compilateur C++20 (GCC ou Clang ; MinGW-w64 / llvm-mingw sous Windows) et SDL3, plus le dump de ta cartouche.

```sh
python3 tools/extract.py retail.nds        # une fois : vérifie le dump, écrit build/ie2fr.pak
python3 tools/build.py                     # recompile et construit build/cmake-rel-ie2fr/game/ie2
./build/cmake-rel-ie2fr/game/ie2
python3 -m unittest discover -s tools/tests -t tools   # tests (aucune ROM requise)
```

Compilation Windows, assemblage du kit, analyse statique et variables d'environnement de test : [`docs/development/DEVELOPMENT.md`](docs/development/DEVELOPMENT.md).

</details>

## Documentation

| Document | Contenu |
|---|---|
| [Développement](docs/development/DEVELOPMENT.md) | Structure du dépôt, compilation, kit, analyse statique, réglages, journaux et variables d'environnement |
| [Android](docs/development/ANDROID.md) | Application hôte unique (`io.github.nassct.ierecomp`) en 6 langues, modules `.iemod`, sauvegardes SAF et commandes tactiles |
| [Bot de match](docs/development/BOT.md) | Installer et lancer le bot de match sans fenêtre |
| [Mods](docs/modding/MODS.md) | Format des mods, patchs BPS, texte HD et packs de textures HD, outils |
| [Texte](docs/modding/IE2-TEXT.md), [données](docs/modding/IE2-DATA.md) et [sauvegarde IE2](docs/modding/IE2-SAVE.md) ; [données](docs/modding/IE1-DATA.md) et [sauvegarde IE1](docs/modding/IE1-SAVE.md) | Traduire le jeu, exporter joueurs/techniques/équipes/objets en JSON et inspecter les sauvegardes |
| [Graphismes](docs/graphics/GRAPHICS.md) et [Performances](docs/graphics/PERFORMANCE.md) | Moteurs de rendu GPU, shaders Metal MSL, anti-crénelage, mise à l'échelle, écran large, cadence d'images et benchmark |
| [Succès RecompLauncher](docs/recomp-achievements/README.md) | Listes d'événements `RL_SESSION` et mode test local |
| [Le portage IE2](docs/ie2/README.md) | Rapport technique, notes de compilation Windows/Linux, interface multilingue |
| [Journal des modifications](CHANGELOG.md) | Historique détaillé des changements (en français) |

## Contribuer

- Ne valide jamais de ROM, dump, fichier extrait, sauvegarde ni morceau de code du jeu (`.gitignore` bloque les cas courants). Les mods s'échangent sous forme de patchs `.bps`.
- Lance les vérifications avant une pull request : `python3 -m unittest discover -s tools/tests -t tools`, `python3 tools/shaders.py --check`, `python3 tools/gen_known_dumps.py --check`, `python3 tools/ui_lang.py check`, `python3 tools/recomp_achievements.py --check` et `python3 tools/release_notes.py --check`.
- Branches : `main` est le moteur public (versions publiées) ; `dev` est la branche d'intégration contenant tous les jeux, testée par le porteur ; les branches thématiques sont fusionnées dans `dev` une fois stables ([`DEVELOPMENT.md`](docs/development/DEVELOPMENT.md#branches)).

## Crédits

- [ds-decomp](https://github.com/AetiasHax/ds-decomp) (Aetias) : carte des fonctions (`config/ie2fr/dsd`) ; `dsd` est encore fourni dans le kit pour les anciens launchers (déchiffrement DS Protect : crédit à taxicat1).
- [SDL3](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), [SMAA](https://www.iryoku.com/smaa/), [AMD FidelityFX FSR 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR) ainsi que les polices de l'interface et de `TexteHD` (SIL Open Font License). Leurs licences sont incluses dans `licenses/` du kit ou à côté des fichiers.
- [Ghidra](https://github.com/NationalSecurityAgency/ghidra), pour l'analyse statique.
- [FFCCEOT-Recomp](https://github.com/JonathanDC64/FFCCEOT-Recomp), recompilation statique d'un jeu DS, ainsi que [melonDS](https://github.com/melonDS-emu/melonDS) et [GBATEK](https://problemkaputt.de/gbatek.htm) pour la documentation matérielle.
- Merci à matheus2x, dont le portage d'Inazuma Eleven 3 a servi de point de départ à ce projet.

## Mentions légales

Le code du moteur est placé sous [licence MIT](LICENSE) (issu du portage sous licence MIT de matheus2x, dont la mention de droits d'auteur est conservée). Les composants tiers conservent leurs licences respectives (résumées dans [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)). Les captures d'écran dans `docs/media/` montrent le jeu de LEVEL-5.

*Inazuma Eleven* et ses personnages appartiennent à LEVEL-5 Inc. Une copie légitime du jeu est nécessaire pour jouer. Les fichiers `.pak` et exécutables générés (comme `ie2firestorm.pak` et `ie2.exe`) contiennent les données et le code du jeu : ils sont réservés à un usage strictement personnel et ne doivent pas être redistribués.
