# Rapport : IE2 Tempête de Feu dans le pipeline d'IE3

Dump : `BEEF`, éditeur `01`, 268 435 456 octets, SHA-1 `233487cc3526194a40cc0f83e6b69b771c48eb31` (voir `config/ie2fr/dumps.json`).

## Extraction et analyse (2026-12-05)

| Étape | Commande | Résultat |
|---|---|---|
| Extraction | `python tools/extract.py <ie2.nds> --config config/ie2fr --out build/extract-ie2fr --pak build/ie2fr.pak` | OK sans modification de l'outil : NitroSDK 5.5, ARM9 `0x7a6a0 → 0xc2018` octets, autoloads `0x01ff8000` / `0x027e0000`, 98 overlays, 1 309 fichiers, paquet de 249 Mio |
| Carte des fonctions | `python tools/analyze.py --game ie2fr dsd <ie2.nds>` (ds-decomp 0.12.1) | OK : 101 modules, **14 578 fonctions**, 8 avertissements « appel au milieu d'une fonction » (labels externes ajoutés) |

Pour comparer, IE3 The Ogre a 136 modules et 16 054 fonctions dans la carte dsd.

## Traduction en C++ par ntr-recomp (2026-12-05)

Commandes : les 4 premières de `build.build_commands("ie2fr", windows_host=True)`, c'est-à-dire `analyze.py --game ie2fr manifest`, la configuration CMake de `build/cmake-rel-ie2fr`, la compilation de la cible `ntr-recomp`, puis `ntr-recomp build/recomp-ie2fr/manifest.tsv build/recomp-ie2fr/gen`.

Statistiques (`build/recomp-ie2fr/gen/stats.txt`) :

| | IE2 (ce rapport) | IE3 (README amont) |
|---|---|---|
| Fonctions traduites | **14 586** (les 14 578 fonctions de la carte, plus 8 entrées ajoutées par ntr-recomp, dont 5 trouvées à l'intérieur de fonctions au passage 1) | 16 057 |
| Instructions | 675 282 | — |
| Non gérées | **1** | — |
| Hooks HLE | 0 (`config/ie2fr/hle.tsv` est vide) | 53 |
| Code généré | 116 fichiers, 76 Mo | — |
| Durée | ~2 s | — |

La seule instruction non gérée est `ov097:0x0217AE90`, « fell off function end » (dans `ov097_0.cpp`). Les dernières instructions de la fonction ressemblent à des **données décodées comme du code** (mots `0x0217e17c`, `0x00000000`). **Hypothèse à vérifier :** c'est un bloc de code que dsd a mal délimité, comme le décodeur Mobiclip d'IE3 (`config/boej/code_blobs.tsv`, `ov127`). Il pourrait aussi s'agir d'une fonction qui saute ailleurs par un pointeur. À regarder si le jeu passe par cet overlay au démarrage.

**Vérifié le 2026-12-06 (feuille de route 1.8.a).** Après les corrections qui ont suivi, il reste 3 instructions non gérées. Aucune n'est du code que le jeu exécute :
- `ov097 0x0217AE90` (« fell off function end ») : la fonction finit par une table d'adresses (à partir de 0x0217AE54) placée après un saut toujours pris. Le code calcule `r0 = pc + 4`, puis saute si r0 n'est pas nul, ce qui est toujours le cas ; les mots qui suivent ne sont jamais exécutés.
- `ov095 0x021802CC` (accès coprocesseur) et `0x021802D0` (`cdp`) : une table d'octets qui commence en 0x021802C8, au milieu d'une fonction. Les appelants la sautent et vont directement à 0x021802DC.

Il n'y a donc rien à corriger dans `ntr-recomp`. Si le jeu y arrivait quand même, il s'arrêterait avec « unhandled at » dans le journal, et les tests de jeu le vérifient.


## Premier build (2026-12-05)

`python tools/build.py --game ie2fr --jobs 8` : OK en moins d'une minute, avec 238 étapes Ninja. On obtient `build/cmake-rel-ie2fr/game/boej.exe` (26 Mo), et `build/ie2fr.pak` est placé à côté sous le nom `boej.pak`.

Deux problèmes du build **natif Windows**, sans rapport avec IE2, sont apparus et ont été corrigés dans `tools/build.py` (avec des tests) :
1. `SDL3.dll` n'était copiée à côté de l'exe que pour la compilation croisée (`--windows`). Le jeu s'arrêtait aussitôt avec `0xC0000135` (DLL introuvable), sans aucun log.
2. LLVM-MinGW lie `libc++` et `libunwind` dynamiquement par défaut, ce qui donnait le même `0xC0000135`. Le build natif Windows passe maintenant `-DCMAKE_EXE_LINKER_FLAGS=-static`, comme `cmake/toolchains/llvm-mingw-x86_64.cmake`. L'exe ne dépend plus que de `SDL3.dll` et des DLL système.

## Premier démarrage (2026-12-05)

Commande (sans fenêtre, accéléré, sans son, arrêt à l'image 1800, soit environ 30 s de jeu à 60 images/s) :

```powershell
$env:NTR_HEADLESS='1'; $env:NTR_FAST='1'; $env:NTR_MUTE='1'; $env:NTR_EXIT_FRAME='1800'
$env:NTR_SCREENSHOT_FRAMES='60,300,600,1200,1790'; $env:NTR_SCREENSHOT="<dossier>\shots\ie2-%d.bmp"
build\cmake-rel-ie2fr\game\boej.exe
```

**Résultat : le jeu démarre, ne plante pas, tourne 1 800 images et s'arrête proprement (code 0, en 1,3 s). Mais il reste bloqué tout au début de son initialisation, avec les deux écrans noirs.**

| Observation | Valeur | Ce que ça veut dire |
|---|---|---|
| Paquet et dump | `[rom] game data package … made from dump 233487cc…`, sans avertissement de code jeu | l'identité générée (tâche 4) marche : `BEEF` est accepté |
| Démarrage ARM9 | `[boot] ARM9 02000000..0207A6A0, entry 02000800` | le binaire ARM9 d'IE2 est chargé et lancé |
| Affichage | `DISPCNT A/B 00000000`, `POWCNT1 0000`, VRAM non allouée, `BG0-3CNT` à 0 | le jeu n'a jamais allumé l'écran |
| Captures 60/300/600/1200/1790 | 256×384, **une seule couleur (`#000000`)** | écrans noirs du début à la fin |
| Interruptions | `IME 0`, `IE 00040008` (minuteur 0 et réception IPC/PXI), `IF 00000008` | le maître des interruptions n'a jamais été activé |
| Overlays | `active overlays: none` | aucun overlay chargé |
| Threads | 4 threads (`020BD3A8`, `020BB110`, `020BE8C0`, `020BB050`), tous en `waiting` | tout le monde attend |
| Logs `NTR_LOG_THREAD`, `NTR_LOG_IRQ`, `NTR_LOG_CARD` (démarrage de 20 images) | **aucune ligne** | aucun changement de thread, aucune interruption, aucun accès carte |
| Performance | 0,72 ms par image en moyenne | le jeu ne fait presque rien |

**Mauvais jeu :** l'exe IE2 lancé avec un paquet d'un autre jeu refuse de démarrer. Le test `tools/tests/test_wrong_game.py` le fait avec un paquet synthétique de code `BOEJ`. Le jeu affiche « error: … is a package or dump of game BOEJ; this executable runs Inazuma Eleven 2 - Tempete de Feu (BEEF) » et s'arrête avec le code 1, avant `[boot]`. Avant la correction, il démarrait quand même et plantait (« unhandled at 00000000 »).

Les captures et les logs sont dans `build/cmake-rel-ie2fr/game/` (`shots/`, `boot.log`, `boot-diag.log`), un dossier ignoré par git.

## Causes probables (entrée de la phase 2b)

On sait seulement que l'ARM9 d'IE2 tourne, ne plante pas, et attend avant d'avoir activé les interruptions, sans jamais en recevoir ni changer de thread. Les pistes, de la plus probable à la moins probable, chacune reliée à l'inventaire (`docs/ie2/inventaire-boej.md`, archivé après le retrait d'IE3 DS, section « Spécifique au moteur IE3 ») :

1. **La poignée de main ARM9 ↔ ARM7 au démarrage (PXI/IPCSYNC).** Au démarrage, le NitroSDK attend que l'ARM7 réponde, et l'ARM7 est ici réimplémenté en HLE pour IE3. IE2 est en **NitroSDK 5.5** ; si le protocole ou l'ordre attendu diffère de ce que fait le HLE d'IE3, l'ARM9 attend indéfiniment. `IE` contient justement le bit de réception IPC. *Piste à vérifier en premier.* Cela touche `runtime/src/pxi.cpp`, `boot.cpp`, et les services ARM7 (`arm7_*.cpp`).
2. **Des hooks HLE manquants.** `config/ie2fr/hle.tsv` est vide, alors qu'IE3 en a 53. Certains remplacent des fonctions du NitroSDK ou du runtime CodeWarrior qui, recompilées telles quelles, pourraient attendre du matériel que le runtime n'émule pas (des boucles sur des registres, par exemple). Pour les retrouver dans IE2 : comparer les octets des fonctions nommées d'IE3 avec la carte d'IE2.
3. **L'initialisation de la carte et de la sauvegarde** (`arm7_card.cpp`). Moins probable, puisque `NTR_LOG_CARD` ne montre **aucun** accès : le jeu n'arrive pas jusque-là.
4. **Le code de démarrage du firmware** (`boot.cpp`), générique a priori : l'ARM9 est bien chargé et lancé à `0x02000800`.

**Prochaine étape proposée (phase 2b) :** faire un build `--trace` (`NTR_TRACE`, avec enregistrement des entrées de fonctions) pour connaître **la dernière fonction exécutée** et la boucle où l'ARM9 tourne. Il faut ensuite comparer avec ce que le HLE d'IE3 attend à cet endroit. Ghidra (environ 500 Mo, plus un JDK, à faire valider) aiderait à lire ces fonctions, mais n'est pas obligatoire au départ.

## Phase 2b : jusqu'à la vidéo d'intro (2026-12-05)

**Résultat : IE2 affiche l'écran « Edité par Nintendo », puis joue sa vidéo d'intro (Mobiclip, sous-titres français) jusqu'au logo du titre, sans planter, en 1 800 images.** Ghidra n'a pas été nécessaire.

Méthode : `python tools/build.py --game ie2fr --trace`, puis `NTR_PROFILE=10-20` (nombre d'entrées par fonction sur les images 10 à 20). La boucle chaude se lit dans le code généré (`build/recomp-ie2fr/gen`), où chaque instruction garde son mot ARM en commentaire.

Les quatre blocages, dans l'ordre où ils sont apparus :

| # | Symptôme (profil ou log) | Cause | Correction |
|---|---|---|---|
| 1 | `OS_SleepThread` (`02006060`) et `OS_SelectThread` (`02006140`) appelés ~4 500 fois par image ; tous les threads en attente | Aucun hook HLE : `OS_SaveContext`/`OS_LoadContext` changent de pile, ce que le code recompilé ne peut pas faire | `config/ie2fr/hle.tsv` : les 27 hooks NitroSDK, CodeWarrior et moteur d'IE3 dont IE2 a le même code (pas les hooks de texte, de police ni de furigana, propres à IE3) |
| 2 | `WaitByLoop` (BIOS, `02000500`) ~40 000 fois par image, appelé par `func_02006598` | Le NitroSDK 5 d'IE2 (`OS_GetConsoleType`) attend que l'ARM7 écrive en `0x02FFFFFA` (`HW_MMEMCHECKER_SUB`) le test de la taille de la RAM ; le SDK d'IE3 ne le lit pas | `runtime/src/boot.cpp` écrit `1` (4 Mio, une DS du commerce) |
| 3 | `unhandled at 02009630: indirect call` (« inside main but not a function entry ») | Des routines de copie rapide après `MI_CpuCopy8`, que dsd a classées comme données (IE3 a le même trou en `0x02007d04`, jamais appelé) | `config/ie2fr/code_blobs.tsv` |
| 4 | `unhandled at 0217E4D4` dans l'overlay 95, vers l'image 320 | Le décodeur Mobiclip, le **même** bloc de `0x659C` octets que l'overlay 127 d'IE3 | `code_blobs.tsv` + hook `mobiclip_decode`, dont l'adresse vient maintenant de `runtime/src/game_<jeu>.h` |

**Retrouver les fonctions d'IE3 dans IE2 :** `tools/port_names.py` reporte les 410 noms de `config/boej/names.tsv`. Une fonction est reconnue quand elle et ses 3 voisines de chaque côté ont exactement les mêmes tailles dans IE2, à un seul endroit (un seul côté suffit si l'autre a changé). Résultat : **386 noms reportés, 21 non trouvés** (surtout du code propre à IE3 : `NitroMain`, polices). Les adresses des fonctions vitales ont été vérifiées séparément, par leurs instructions caractéristiques (opcodes CP15 du cache et de `OS_Halt`, registre `ROMDATA` de la carte, l'ordonnanceur qui appelle `OS_SaveContext`/`OS_LoadContext`) et par le profil. Le test `tools/tests/test_port_names.py` les fixe.

```powershell
python tools/port_names.py --to ie2fr          # écrit config/ie2fr/names.tsv
python tools/analyze.py --game ie2fr names     # l'applique à config/ie2fr/dsd
```

**Adresses propres à chaque jeu :** le runtime d'IE3 avait trois adresses de données du moteur écrites en dur. Il s'agit de la tâche courante et de la table des piles des tâches (`task.cpp`, `diag.cpp`), et du bloc Mobiclip (`hle.cpp`). Elles sont maintenant dans `runtime/src/game_boej.h` et `game_ie2fr.h`, choisies par CMake avec `NTR_GAME`, comme `known_dumps_<jeu>.h`. Pour IE2, elles sont lues dans le réservoir de constantes de `Task_Exit` (`0x020FC764`, `0x020FC768`). L'agencement de l'ITCM (`OS_IrqHandler` et ses constantes en `0x01FF8050`, `0x01FF81A8` et `0x01FF81AC`) est identique dans les deux jeux, donc `thread.cpp` n'a pas changé.

**Test :** `tools/tests/test_ie2_boot.py` lance l'exe IE2 sur 600 images avec le paquet du joueur. Il vérifie que le jeu va jusqu'au bout, que les threads changent, qu'`IME` passe à 1 et que l'overlay vidéo 95 est actif. Il est sauté sans build ou sans paquet.

**Pas encore vérifié :**
- la suite après le logo (écran titre, menus, partie) ;
- l'entrée des boutons ;
- le son ;
- les sauvegardes ;
- la fidélité de l'image par rapport à une vraie DS. La vidéo est sur l'écran du bas et l'écran du haut est en fondu noir, ce qui semble normal mais reste à comparer.

## Étape 1 : de l'écran titre à la première carte (2026-12-05, sous Linux)

**Résultat : sans aucune correction du code, IE2 va de la vidéo d'intro jusqu'à la première promenade dans le quartier.** Le reste de la vidéo se passe avec A, et l'écran titre s'affiche (« Nouvelle partie »). Ensuite viennent la saisie du nom de la sauvegarde (clavier à l'écran, validation au toucher sur « OK »), les avertissements, la cinématique d'ouverture, la chambre de Mark et la maison (3D en bas, plan en haut, dialogues en français avec portraits), puis la rue : mini-carte, objectif « Entraînement aujourd'hui! Direction la rivière! ». Mark se déplace aux flèches, et un dialogue se déclenche quand il croise Andy.

Le blocage d'avant n'en était pas un. En phase 2b, les tests s'arrêtaient à l'image 1 800, au milieu de la vidéo d'intro, qui dure environ 90 s, sans jamais appuyer sur un bouton.

Méthode : jeu compilé sous Linux (`tools/build.py --game ie2fr`, 1 min 20 avec 8 cœurs ; `docs/ie2/linux-notes.md`), puis lancé sans fenêtre avec des entrées scriptées (`NTR_INPUT`) et des captures (`NTR_SCREENSHOT_FRAMES`). 19 000 images (5 min 17 s de jeu) prennent environ 60 s, à 3,4 ms par image en moyenne.

| Image | Ce qu'on voit | Overlays actifs |
|---|---|---|
| 2 990 | écran titre, « Nouvelle partie » | 3, 15, 94 |
| 3 700 | clavier « Saisissez un nom. » | 3, 15, 45, 94 |
| 9 000 – 10 500 | chambre puis maison de Mark, dialogues | 0, 3, 15, 45, 94 |
| 14 000 – 19 000 | la rue (« Résidences »), objectif, Mark marche, dialogue avec Andy | 0, 3, 15, 45, 94 |

**Test :** `tools/tests/test_ie2_newgame.py` rejoue ce parcours. Il vérifie l'écran titre (overlay 3), le clavier, puis le terrain (overlay 0) avec une scène 3D en bas et un plan en haut, compare deux images pour vérifier que Mark a bougé, et contrôle qu'aucun code non traduit n'est appelé. Le parcours est déterministe : les mêmes images donnent les mêmes captures d'une fois à l'autre. Les captures du jeu ne sont pas versionnées (ce sont des données du jeu).

**Pas encore vérifié :** le premier match (2D et 3D, techniques spéciales), le son, la fidélité de l'image par rapport à une vraie DS. Les 3 instructions que ntr-recomp ne sait pas traduire (`stats.txt` : une `cdp`, un accès coprocesseur, une fin de fonction) n'ont pas été atteintes sur ce parcours.

### La sauvegarde (étape 1.4)

**Résultat : la sauvegarde marche sans correction.** Depuis le menu du jeu (X : Joueurs, Techniques, Inventaire, Formation, Infos, Système, Sauvegarde), « Sauvegarde » écrit la partie et affiche « Sauvegarde effectuée. ». Au lancement suivant, l'écran titre propose « Continuer » ; le jeu affiche « Chargement effectué. » et Mark reprend dans la rue, au même endroit.

- **La puce :** IE2 appelle `CARD_IdentifyBackup` avec le type 0. Le runtime choisit alors `0x1001`, une EEPROM de 512 Kbit (64 Kio), la puce qu'IE3 utilise déjà. Rien à changer.
- **Le fichier :** 65 536 octets. Un en-tête de 0x40 octets (« INAZUMA2_12_EU », puis le code `BEEF`), suivi des données du jeu (un bloc de 0xD2AC octets). Environ 32 000 octets sont écrits, le reste reste effacé (0xFF).
- **Les échanges** (`NTR_LOG_CARD=1`) : à l'enregistrement, le jeu lit l'en-tête, puis programme la puce par pages de 256 octets (129 écritures, requête 8) et relit chaque page pour la vérifier (129 vérifications, requête 9). Au chargement, il lit l'en-tête puis les données (requête 6).
- **Les sauvegardes d'état** du runtime (`NTR_STATE_SAVE`, `NTR_STATE_LOAD`) marchent aussi avec IE2 : une partie figée dans la rue repart à l'identique.

**Test :** `tools/tests/test_ie2_save.py` fait deux lancements. Le premier rejoue la nouvelle partie, finit le dialogue avec Andy, ouvre le menu et sauvegarde. Le second repart du fichier écrit, choisit « Continuer » et vérifie qu'on revient sur le terrain (overlay 0, plan en haut, rue en 3D en bas). Il contrôle aussi le fichier : taille, en-tête, données écrites. Durée : 1 min 40.

**Pas encore vérifié :** une sauvegarde faite sur une vraie DS et relue par le port, et l'inverse (étape 1.4.e de la feuille de route). Le format est le même (un fichier brut de 64 Kio, comme ceux que lisent les émulateurs et les outils de copie de sauvegarde), mais il faut l'essayer avec une vraie sauvegarde.

**Une sauvegarde d'émulateur (DeSmuME) :** une partie de *Tempête de Glace* (code `BEBP`, chapitre 10, niveau 42, 34 joueurs, 28 h) se charge dans le port. Le fichier `.dsv` fait 65 658 octets : les 64 Kio de la puce, puis 122 octets ajoutés par DeSmuME, à retirer. Le jeu accepte le code `BEBP` tel quel. Une copie où le code est remplacé par `BEEF` donne le même résultat. La somme de contrôle de l'en-tête est un CRC32 des octets 4 à 0x3F, rangé aux octets 0 à 3 ; c'est vérifié sur cette sauvegarde et sur celles du port. Le fichier reste hors des dépôts. Ce n'est pas encore la sauvegarde d'une vraie DS (1.4.e).

**D'une version du port à l'autre (1.4.c) :** le fichier reste l'image brute de la puce, sans rien du port dedans ([décision 0004](https://github.com/NassCT/ie-recomp-projet/blob/main/docs/decisions/0004-format-des-sauvegardes.md)) : toute version du port, une DS ou un émulateur le lit. L'écriture passe par un fichier temporaire renommé ensuite (jamais de sauvegarde à moitié écrite), et la première écriture d'une session garde la sauvegarde d'avant dans `<sauvegarde>.bak` (`runtime/src/arm7_card.cpp`). `test_ie2_save.py` part d'une puce effacée et vérifie cette copie.

**Ce que le launcher lit dans une sauvegarde d'IE2 (2.3.d) :** contrairement à celle d'IE3, elle n'est pas chiffrée et n'a qu'une copie. Après l'en-tête (0x40 octets), un bloc de 0x80 octets commence par le CRC32 de ses octets 0x44 à 0xBF ; à partir de 0x50, on y trouve les mêmes champs que dans le résumé d'IE3 : le temps de jeu en images, le chapitre, le niveau, l'effectif, le nom du joueur (0x5C), puis le nom de l'équipe (0x74). Pour le chapitre, des copies modifiées d'une sauvegarde (CRC recalculé) ont été comparées avec l'écran « Continuer » du jeu : les valeurs 1 à 10 s'affichent telles quelles ; au-delà, le jeu montre « Chap. 10 » avec un éclair (l'histoire est finie). La page des sauvegardes du launcher affiche maintenant tout ça, avec le nom de l'équipe à la place des visages d'IE3. `ie3-launcher --save-info <fichier>` donne le même résumé dans un terminal ; `test_ie2_save_info.py` le vérifie sur des sauvegardes fabriquées par le test (le format seulement, aucune donnée du jeu).

## L'écran noir à l'hôpital (1.7.c-1)

**Symptôme.** Après la vidéo de l'hôpital, l'écran du bas devient noir au début du dialogue (« Docteur, c'est incro… »), alors qu'il devrait afficher la chambre et le dialogue. L'écran du haut, lui, est noir dans d'autres scènes du jeu de base (à la rivière, par exemple) : c'est normal, le porteur l'a confirmé.

**Ce qui se passe.**
1. **Le manque de mémoire.** Le jeu demande 0x1A50 octets avec `new` et son tas principal (le tas 0 de l'arène principale, 240 Kio) n'a plus que 4,5 Kio de libre. `new` lance `std::bad_alloc`. Le dérouleur d'exceptions de CodeWarrior (`__throw` 0x02025C84, 0x02025B10) parcourt alors des cadres de pile sans fin, et l'image reste noire.
2. **La fuite.** Le tas fond de 4 à 7 Kio à chaque changement de zone. À chaque changement, l'anti-piratage (ov015 0x0214F498, avec l'overlay 97) assemble l'adresse d'une fonction à partir de 4 octets écrits bit par bit par ses vérifications, puis l'appelle (0x0214F954). Si toutes les vérifications passent, c'est 0x0214F9D8, qui ne fait rien. Si une seule échoue, c'est 0x0214FA00, la « punition » : elle alloue un bloc au hasard (table 0x02168F5C) et ne le libère jamais.
3. **La vérification qui échoue.** Les 4 vérifications d'ov097 sont rangées derrière des fonctions relais qui contrôlent leur propre code. Elles sont chiffrées en mémoire et ne sont déchiffrées qu'au moment de l'appel (0x02179D24, puis 0x02179DE8 pour les rechiffrer). Chacune additionne les résultats de deux sous-vérifications et teste que la somme est un multiple de 241. Deux sous-vérifications échouaient : 0x0217A19C et 0x0217A6E8. Elles pilotent elles-mêmes le bus de la carte (`REG_ROMCTRL` 0x040001A4, commande B7h) :
   - elles lisent à l'adresse `capacité + 1000h`, la capacité venant de l'octet 14h de l'en-tête (ici 256 Mio) ;
   - elles comparent le CRC32 de ces données à celui d'une lecture normale à 8000h.

   Sur une vraie carte, la puce ne décode que les bits d'adresse de sa capacité. Elle relit donc 1000h, et comme 0000h-7FFFh renvoie les données de 8000h-81FFh, le résultat est le même qu'à 8000h. Le runtime, lui, lisait au-delà de l'image et renvoyait 0xFF.

**Correction.** `card_start` (`runtime/src/io.cpp`) masque l'adresse avec la capacité de la puce avant d'appliquer la règle 0000h-7FFFh, comme le fait une vraie carte. Les 4 vérifications passent (4 octets = 0x0214F9D8 à chaque changement de zone). Le tas garde environ 150 Kio libres tout au long du parcours, et le dialogue de l'hôpital continue (« Alors, Julia… va… »). Les données lues sont les vraies : une empreinte des blocs lus à 8000h, A000h, D000h, 2C000h et 2D000h est la même dans le port et dans le dump.

**Essai abandonné.** Le code d'ov097 est rechiffré en mémoire après le démarrage de l'overlay. J'ai d'abord cru que le code recompilé ne correspondait pas à celui qui s'exécute, et j'ai fait tourner l'overlay dans l'interpréteur, sur les octets en mémoire. Le résultat n'a pas changé : le fichier de l'overlay contient le code en clair, et une fonction déchiffrée au moment de son appel est identique à ce fichier, donc à ce que le recompilateur a traduit. Cet essai a été retiré.

**Outils ajoutés pour l'enquête, et gardés :**
- le vidage d'état donne la mémoire libre des tas de l'arène principale (`NTR_OS_HEAP_INFO` 0x020BB2B8, lu dans `OS_AllocFromHeap`) ;
- `NTR_TRACE_AT=adresse`, dans le build `--trace`, montre les 256 fonctions appelées avant cette fonction, ainsi que les registres et la pile ;
- une lecture hors de la mémoire indique la fonction qui l'a faite.

**Test :** `tools/tests/test_ie2_hospital.py` rejoue le début de l'histoire jusqu'au dialogue de l'hôpital (51 000 images, environ 3 minutes). Il vérifie la mémoire libre (plus de 100 Kio) et le dialogue affiché à l'image 50 700.

## Le duel du gardien qui ignore les touches (1.7.c-2)

**Symptôme.** Au premier match (contre « ??? »), les duels sur le terrain marchent : on touche « Tacle » ou « Dribble » et le duel se joue. Au premier tir adverse, le duel du gardien (« Tir adverse ! Que faire ? », boutons Arrêt et Coup de poing) ignore toute touche, l'appui long, A et X. Le jeu continue de tourner, mais le duel attend pour toujours.

**Ce qui se passe.**
1. **Le duel attend les deux choix.** L'objet du duel (0x0219B9E8, état en +0x0C) a deux cases de commande de 16 bits, une par équipe, en 0x021319C8. L'état 0x21 (`0x021042D8`) attend qu'elles soient toutes les deux non nulles. Au duel du gardien, l'équipe adverse a choisi (0x14) et la nôtre reste à 0.
2. **Le choix de l'IA et celui du joueur ne viennent pas du même endroit.** En changeant d'état (`0x02100078`), le duel enregistre tout seul le choix de l'IA : `0x02103EB8` pour un duel sur le terrain, `0x02104194` pour le gardien. Le choix du joueur vient de l'écran tactile : la touche est suivie par `0x0210509C`, puis `0x021080B4` répartit selon le mode du match (en +0x08 de l'objet : 0xB pour un duel sur le terrain, 0xD pour le gardien). En mode 0xB, `0x0210B89C` cherche le bouton touché et `0x0210B5E0` écrit la commande (journal : image 64452 de la partie de test).
3. **Le mode 0xD n'était pas traduit.** `0x021080B4` répartit avec une table de sauts : `subs r3, r12, #0xB ; addpl pc, pc, r3, lsl #2`, puis 9 entrées pour les modes 0xB à 0x13. Une entrée sur deux est un simple retour (`ldmfd sp!, {r3, pc}`). `ntr-recomp` ne trouve pas de `cmp r3, #max` avant la table : il compte donc ses entrées, mais il s'arrêtait à la première qui n'était pas un `b`. Il n'a gardé que le mode 0xB, et le code des modes 0xD, 0xF, 0x11 et 0x13 n'a jamais été traduit. En mode 0xD, la touche tombait dans « rien à faire ».

**Correction.** `switch_case_count` (`recompiler/src/translator.cpp`) compte maintenant comme entrées de table, en plus de `b`, les retours sans condition (`ldm` avec `pc`, `bx lr`). Une entrée de trop ne pose pas de problème, car le processeur saute au même endroit pour cet indice ; une entrée de moins perd les cas qui suivent. Les cibles hors de la fonction sont écartées. Trois tables du jeu étaient coupées : ov001 0x021080C8 et, dans ov003, 0x02101FA8 et 0x02107E0C. Cela fait 202 instructions traduites en plus. Au duel du gardien, « Arrêt » fonctionne : Mark attrape le ballon, et le match continue avec les duels suivants.

**Pistes écartées en chemin :**
- l'anti-piratage : celui du match (ov001 0x020FE388) passe ;
- le son : IE2 n'envoie aucune commande du séquenceur (`NTR_DUMP_SND`) ;
- l'octet 0x119CE de l'état du match : il commande une action spéciale liée à une jauge, et non le contrôle par le joueur.

**Outils ajoutés pour l'enquête, et gardés :**
- `NTR_POKE=début-fin:adresse=octet` écrit un octet à chaque image d'une plage ;
- `NTR_TRACE_FROM=image` retarde `NTR_TRACE_AT` ;
- `NTR_TRACE_LOG=adresse,adresse,…` (build `--trace`) écrit chaque appel de ces fonctions, avec l'image, l'appelant et r0 à r3. C'est ce journal qui a montré que `0x0210B5E0` n'était jamais appelé au duel du gardien ;
- la comparaison de deux profils (`NTR_PROFILE`), avec et sans touche, a montré que la touche arrivait bien jusqu'au code du match.

**Tests :** `tools/tests/test_ie2_match1.py` rejoue l'histoire depuis une nouvelle partie jusqu'au duel du gardien (66 300 images). Il touche « Arrêt » et vérifie que notre commande arrive. `tools/tests/test_recomp_switch.py` traduit une petite fonction écrite pour le test, dont la table contient un retour, et vérifie que les cas qui suivent le retour sont gardés.

## Le son (1.6.a)

**Question.** Le pilote son du port (`runtime/src/arm7_sound.cpp`, l'ARM7 simulé) a été écrit pour IE3. IE2 utilise une version plus ancienne du NitroSDK. Est-ce que le son sort ?

**Mesure (2026-12-06).** Le son est enregistré en WAV avec `NTR_WAV`, sans fenêtre, puis on mesure son niveau (RMS, sur 16 bits) seconde par seconde :
- démarrage : 2 secondes de silence ;
- vidéo d'intro : de 1 900 à 3 600. Les fréquences principales sont des notes et leurs octaves (392 et 784 Hz, par exemple), et les deux canaux se ressemblent (corrélation de 0,8) : c'est de la musique, pas du bruit ;
- écran titre : environ 1 300, stable ;
- premier match, depuis le savestate du duel du gardien : de 2 200 à 5 100.

Aucun échantillon n'est saturé. Deux lancements donnent exactement les mêmes niveaux : le son est déterministe, comme l'image.

**Conclusion.** Le pilote son marche avec IE2 sans correction. Comme IE3, IE2 joue sa musique lui-même et envoie à l'ARM7 des commandes de canaux, sans passer par le séquenceur du SDK. `NTR_DUMP_SND` en montre 4 569 pendant les 600 images du duel du gardien, et aucune n'est inconnue du pilote. Reste à écouter le résultat (1.6.b) : la justesse des instruments, les voix et les effets se jugent à l'oreille.

**Test :** `tools/tests/test_ie2_sound.py` (15 secondes) enregistre les 3 600 premières images. Il vérifie le silence du début, le son de la vidéo, la musique de l'écran titre, l'absence de saturation et la ressemblance des deux canaux.

## Les performances (1.8.b)

**Mesure (2026-12-06).** Le début de l'histoire (19 000 images, jusqu'à la rue en 3D), sans fenêtre et sans attendre (`NTR_FAST`). On mesure le temps de calcul de chaque image ; le budget est de 16,7 ms (60 images par seconde). Le processeur est un serveur à 4 cœurs ; `taskset` limite le jeu à 2 cœurs, puis à 1, pour imiter un PC modeste.

| Cœurs | 3D 1x | 3D 2x (par défaut) | 3D 4x |
|---|---|---|---|
| 4 | 3,3 ms | 5,4 ms (6 images trop lentes) | 8,2 ms (618 images trop lentes) |
| 2 | 3,5 ms | 6,3 ms (11) | — |
| 1 | 3,8 ms | 7,8 ms (117) | — |

Les images trop lentes tombent surtout aux chargements (le pire : 31 à 37 ms, une image isolée).

**Ce qui coûte.** Un échantillonnage avec `gdb` (30 relevés de toutes les tâches, dans la rue, 3D en 4x) trouve surtout le dessin des triangles de la 3D (`draw_polygon`, `sample`, dans les tâches qui se partagent les bandes de l'image), puis la 2D (`render_engine_line`). Le code du jeu traduit n'apparaît presque jamais.

**Conclusion.** Sur un PC à 2 cœurs, le réglage par défaut (3D en 2x) tient largement. Sur un processeur à un cœur, ou deux fois plus lent que ce serveur, il vaut mieux `resolution_3d = 1`. La vraie mesure sur le PC du porteur reste à faire (le journal de session donne `[perf]`). Le rendu par la carte graphique (3.2) est la piste pour la 3D en haute résolution.

## Chapitre 1 après le premier match (1.7.b)

**Joué le 2026-12-06**, par entrées scriptées, à partir d'une nouvelle partie. Chaque étape a été cherchée depuis un savestate de l'étape d'avant, en regardant les captures (la flèche rose de la carte du haut est Mark). Ce qui marche, dans l'ordre :
- la cour du collège, la vidéo de l'Académie Alius (sous-titres en français), « Explorez la zone ouest!! » ;
- le « Club de foot » détruit, « Trouvez un accès au sous-sol! » ; le trou sous les décombres se trouve à gauche puis en haut, au pied de l'escalier cassé (un « ! » jaune s'affiche au-dessus de Mark) ;
- « Entrée abri » (un escalier et un couloir en 3D), puis « Abri du directeur » : la salle de contrôle, deux vidéos, « Allez au collège Umbrella! » ;
- au retour vers la cour, les joueurs de Janus barrent la route : un match « Défi » à 4 contre 4 (« Marquez 1 but en premier! »), joué jusqu'au bout par le « bot » du test du match 1 ;
- les personnages à qui on parle (un « ! » ou une bulle au-dessus de la tête).

Aucune correction n'a été nécessaire.

**La suite, jusqu'au collège Umbrella.** Dans la « Cour du collège », la caméra est de biais : les flèches de la croix bougent Mark en diagonale sur la carte du haut (HAUT+DROITE va vers la droite de la carte, BAS+DROITE vers le bas). La sortie est la flèche violette en bas de la carte : on y arrive par le terrain, puis « Afficher la carte de la ville? » (Oui). Sur la carte de la ville, « Umbrella » se touche en bas à gauche. Au collège Umbrella : la porte principale est fermée, une scène avec Nelly et Celia, puis un nouvel objectif, « Entrez à Umbrella via le passage secret! ». Le passage est à gauche de la grille, dans les buissons : un trou dans le petit mur (un élève crie « Au secours… »). Dedans, on descend jusqu'à la grille, puis on remonte le long du poteau bleu de droite jusqu'au terrain.

**Le match 2, contre « Tempête des Gémeaux ».** Une scène avec Janus, puis le match. Il est écrit pour être perdu : la 1re mi-temps finit 0-10, Axel Blaze rejoint l'équipe (écran « Ajout de membre » : toucher une place vide, puis OK), et la 2e mi-temps se joue jusqu'au bout. Dans ce match, les actions normales sont grisées pendant les duels : pour le gardien, seule « Main céleste » est active ; pour un tir (« Choisir un tir! »), « Tir » et « Lob » sont grisés, seules les techniques spéciales marchent (« Éclair pulvérisant », à droite). Un duel qui semble bloqué attend donc juste la bonne touche : ce n'est pas un bug du port. Le bot du test touche, une fois toutes les 40 images : « Retour au match » après un but, « Fuite »/« Suite », le bouton des techniques (128,175), puis la 1re et la 2e technique (30,170 et 215,170). Après le match : la scène de l'hôpital (Mark, Hillman, Timmy) et l'objectif « Rendez-vous au terrain de foot de Raimon! ». Les techniques et leurs animations en 3D s'affichent correctement.

**Après l'hôpital : la caravane.** On sort de l'hôpital par l'escalier de gauche du 1er étage, puis par l'entrée du hall (en passant à droite de la fille qui garde les chaussons). Sur la carte de la ville, Raimon ; au bord du terrain, la scène avec le directeur, la vidéo du terrain qui s'ouvre et de la caravane d'Inazuma, la vidéo de la nouvelle entraîneuse, puis l'objectif « Trouvez d'autres joueurs! Encore trois! ». Un nouveau lieu s'affiche sur la carte, la « Gare » : Erik et Bobby y reviennent de Kirkwood, et Erik rejoint l'équipe (écran « Ajout de membre », « Encore deux! »). Les matchs aléatoires se lancent aussi en ville (« Boulets boucanés », « Mouligas pugnaces », « Ailiers cannés ») et « Fuite » marche. Les deux joueurs qui manquent ne sont pas encore trouvés (la gare, la rivière, son terrain et le terrain de Raimon ont été visités) : c'est une question de parcours, pas un bug du port.

En chemin, ce qui marche aussi :
- les **matchs aléatoires** : en marchant, un match « Défi » à 4 contre 4 se lance (Arapèdes rapides, Onze des chèvres, Les polis gones…). Il se joue jusqu'à la fin du temps, ou on le quitte avec « Fuite » (« Vous avez perdu 2 points de motivation ») ;
- la **source** du collège Umbrella, qui soigne l'équipe pour 4 points de motivation (« Tous les joueurs sont déjà en pleine forme! »).

**Test :** `tools/tests/test_ie2_chapter1.py` rejoue tout depuis une nouvelle partie jusqu'à la fin du match « Défi » (118 500 images, environ 7 minutes). Il vérifie les vidéos de l'abri (overlay 95) et que le match « Défi » se joue jusqu'au retour sur le terrain (overlay 66, puis overlay 0).

## La 3D en haute résolution (3.1)

**Mesuré le 2026-12-06** au collège Umbrella (la 3D du terrain), 600 images sans fenêtre, sur ce serveur à 4 cœurs, avec `NTR_3D_SCALE` de 1 à 10 :

| 3D | Image | Temps moyen par image | Images de plus de 16,7 ms |
|---|---|---|---|
| 1x | 256 × 384 | 3,8 ms | 1 |
| 2x | 512 × 768 | 6,1 ms | 1 |
| 4x | 1024 × 1536 | 10,2 ms | 16 |
| 6x | 1536 × 2304 | 17,1 ms | 300 |
| 8x | 2048 × 3072 | 25,4 ms | 299 |
| 10x | 2560 × 3840 | 36,3 ms | 303 |

- Toutes les échelles marchent avec IE2. Réduite à la taille de la DS, l'image en haute résolution reste fidèle à celle en 1x (écart moyen de 1,6 sur 255 : seuls les bords sont plus lisses).
- Ce qui gagne en finesse : les bords du décor en 3D et les ombres. Les personnages du terrain sont des images plates (des sprites) : ils restent en gros pixels, c'est normal.
- Sur ce serveur, la 3D tient 60 images par seconde jusqu'à 4x. Au-delà, il faut un processeur plus rapide, ou le rendu par la carte graphique (3.2).

## L'anticrénelage, FSR 1 et les filtres (3.2, 3.3, 3.7)

**Vérifié le 2026-12-06** au collège Umbrella, dans une vraie fenêtre (Xvfb, deux écrans l'un sur l'autre en 3x, 768 × 1152), avec Vulkan en logiciel (lavapipe de Mesa : `apt-get install mesa-vulkan-drivers`). Le journal confirme chaque réglage (`[host] renderer: SDL_GPU (vulkan)`, `post_aa: …`, `upscaler: …`). Écart moyen avec l'image de base (Vulkan, 3D en 2x, sans effet), sur 255 :

| Réglage | Écart | Ce qu'on voit |
|---|---|---|
| `post_aa = fxaa` | 0,2 | les bords de la 3D un peu adoucis |
| `post_aa = smaa` | 0,1 | pareil, encore plus discret ; le HUD ne change pas |
| `upscaler = fsr1` (3D en 1x) | 1,8 | la 3D agrandie par FSR 1 jusqu'à la taille de la fenêtre, nette |
| `filter = nearest` (OpenGL) | 0,2 | pixels nets (la même image, par OpenGL) |
| `filter = linear` | 5,0 | image lissée |
| `filter = sharp` | 0,4 | pixels nets, sans tailles inégales |
| `filter = lcd` | 18,6 | la grille de l'écran de la DS |

Tout marche avec IE2 sans correction. Le rendu par la carte graphique (3.2) marche donc en Vulkan ; Direct3D 12 ne peut se vérifier que sous Windows (PC du porteur).

## Musique, bruitages et voix (1.6.b)

**Mesuré le 2026-12-06**, avec `NTR_WAV` (le son enregistré) et `NTR_DUMP_SND` (les commandes du pilote son), à partir de deux savestates : 10 secondes de marche devant l'hôpital, et 25 secondes du match 2 avec un duel de gardien (« Main céleste »). `tools/snd_report.py` trie les sons lancés :
- IE2 n'utilise pas le séquenceur du SDK : tout passe par des échantillons lancés canal par canal (commande 14), en ADPCM surtout, et quelques-uns en PCM 8 bits ;
- **la musique** : des échantillons qui bouclent (111 sur 130 sur la carte), sur les 16 canaux ;
- **les bruitages** : des échantillons courts joués une fois (433 dans le match, presque aucun en marchant) ;
- **les voix** : de longs échantillons joués une fois (12 à 28 Ko), lancés en même temps sur deux canaux avec la même adresse (gauche et droite). Il y en a 7 dans le match, autour des « Main céleste », et aucun sur la carte. Le volume monte à ce moment-là (5 800 contre 2 500 en moyenne).

Le son est bien fait de notes, pas de bruit : la « platitude » du spectre reste entre 0,001 et 0,1 (un bruit blanc est proche de 1). Aucune commande inconnue, aucun son coupé. Ce qui reste : que le porteur écoute (la justesse des voix et des bruitages ne se vérifie qu'à l'oreille).
