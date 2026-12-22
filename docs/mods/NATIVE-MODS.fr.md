# Mods natifs (mods de code)

*[English version](NATIVE-MODS.md)*

Les mods de données ([`MODS.md`](../modding/MODS.md)) remplacent les fichiers, les textures, la musique et le
texte du jeu. Les **mods natifs** changent son **code** : un mod apporte une petite bibliothèque (`.dll`, `.so`,
`.dylib`) que le jeu charge, et qui peut entourer ou remplacer n'importe quelle fonction recompilée du jeu, lire et
écrire sa mémoire, appeler ses fonctions, changer les boutons et l'écran tactile que le jeu voit, dessiner
par-dessus l'image et ajouter des options à la page Mods. Comme tout le jeu est recompilé en C++, chacune de ses
fonctions est une vraie fonction sur le PC : un mod s'y accroche directement, sans patcher de code machine.

L'idée suit le système de mods des recompilations N64 (Zelda64Recomp, N64Recomp) : des crochets avant, après ou à
la place d'une fonction, une API fournie par le moteur, un manifeste par mod. Le code est le nôtre.

| | Mod de données | Mod natif |
|---|---|---|
| Ce que c'est | des fichiers dans un dossier ou un `.zip` | un dossier avec `mod.json` et une bibliothèque compilée avec `ie_mod_api.h` |
| Change | fichiers NitroFS, données d'overlay, textures HD, musique | n'importe quelle fonction du jeu, les commandes, des affichages à l'écran, et tout ce que fait un mod de données |
| En ligne | permis | **refusé** (fair-play) : pas chargé pendant une session en ligne |
| Sauvegardes rapides | des emplacements à part par ensemble de mods | pareil, et une nouvelle version de la bibliothèque donne de nouveaux emplacements |
| Plateformes | toutes | Windows, Linux, macOS (Android : pas encore) |

## Comment ça marche

```
ntr-recomp ─► fn_main_0209b438(Cpu& c) {            chaque fonction du jeu
                  NTR_HOOK_GATE(4324u, body_...);    un test d'un octet : un mod s'y accroche ?
                  body_fn_main_0209b438(c);          non : son propre code, comme avant
              }
                         │ oui
                         ▼
              mod_hook_dispatch ─► crochets « avant » ─► remplacement (ou l'original) ─► crochets « après »
```

- **Porte.** `ntr-recomp` donne à chaque fonction un numéro et écrit une porte à son entrée (`NTR_HOOK_GATE`,
  `runtime/include/ntr/guest.h`). La porte lit un octet de `g_mod_hook_flags`, qui n'est différent de zéro que
  quand un mod s'accroche à cette fonction. Sans mod natif, un appel coûte une lecture et un saut bien prédit. Les
  appels directs, les appels par pointeur et les overlays passent tous par là. Une compilation avec
  `NTR_NO_MOD_HOOKS` la retire.
- **Registre.** `registry.cpp` (généré) donne à chaque fonction son numéro et, si elle en a un, son nom
  (`config/<jeu>/names.tsv`, noms du SDK). `runtime/src/mod_hooks.cpp` trouve `"Bag_SetPlace"`, `"0x0209b438"`,
  `"func_0209b438"` ou `"ov066:0x02167230"` (des overlays partagent les mêmes adresses : une fonction d'overlay se
  nomme avec son overlay) et garde les crochets.
- **Chargement.** `runtime/src/mods_native.cpp` : pour chaque mod **activé** (page Mods du launcher, `[mods]
  enabled`) avec un `mod.json` valide, charge la bibliothèque, vérifie ses dépendances et appelle `ie_mod_init`
  une fois, avant que le jeu démarre. Les crochets ne s'ajoutent que là ; ensuite les tables ne bougent plus (le
  code du jeu peut changer de fibre au milieu d'un appel accroché, rien ne doit bouger sous lui).
- **Fair-play.** Pendant une session en ligne, les mods natifs ne sont pas chargés du tout (`[mods] native mods
  are off online`), ni avec le test du démarrage en ligne (`NTR_ONLINE_BOOT_TEST=1`). Ordre des commandes dans
  une image : le joueur, puis le pilote automatique du démarrage en ligne et le filtre en ligne, puis les fonctions
  d'entrée des mods natifs (Solo seulement). La sauvegarde automatique en ligne appelle la routine de sauvegarde
  du jeu depuis le crochet d'image de `Task_RunAll` : elle passe par les portes des crochets comme tout appel du
  jeu, sans aucun crochet installé en ligne.

## Le dossier d'un mod

```
mods/
  sans-tactile/
    mod.ini          nom, version, description, game = YEEF, YEEP...  (ce que le launcher affiche)
    mod.json         la partie native (ci-dessous)
    settings.json    options de la page Mods du launcher et du menu pause (facultatif)
    native/
      sans_tactile.dll / .so / .dylib
    src/             les sources (facultatif ; ignoré par le jeu)
```

Un mod natif doit être un **dossier** (une bibliothèque ne se charge jamais depuis un `.zip`). Il peut aussi
contenir les fichiers d'un mod de données (`files/`, `hd/`, `music/`...). Comme tout mod, il s'installe
**désactivé**.

### `mod.json`

```json
{
  "id": "sans-tactile",
  "version": "1.0.0",
  "api_version": 1,
  "games": ["YEEF", "YEEP", "YEEI", "YEES"],
  "library": {
    "windows": "native/sans_tactile.dll",
    "linux": "native/sans_tactile.so",
    "macos": "native/sans_tactile.dylib"
  },
  "hooks": {
    "*": ["FieldMenu_OnTouch"],
    "YEEF": ["ov066:0x02167230"],
    "YEEP": ["ov066:0x02166cd0"]
  },
  "dependencies": [{"id": "autre-mod", "version": "1.2"}]
}
```

| Clé | |
|---|---|
| `id` | 1 à 64 lettres, chiffres, `-`, `_`, `.` ; sert aux dépendances et au journal |
| `version` | affichée dans le journal, comparée par les dépendances (`1.10` > `1.9`) |
| `api_version` | le `IE_MOD_API_VERSION` avec lequel le mod a été compilé ; un mod fait pour un jeu plus récent est refusé |
| `games` | codes de cartouche ; vide ou absent : toutes |
| `library` | la bibliothèque de chaque plateforme, un chemin dans le dossier |
| `hooks` | toutes les fonctions auxquelles la bibliothèque peut s'accrocher : une liste, ou des listes par cartouche (`"*"` pour toutes). Un crochet sur autre chose est refusé (`IE_ERR_UNDECLARED`) : le launcher et le joueur voient ce qu'un mod touche. Un nom qui n'existe pas dans ce jeu désactive le mod |
| `dependencies` | mods natifs qui doivent être activés et chargés **avant** celui-ci (avec une version minimale) |

## L'API (`runtime/include/ntr/ie_mod_api.h`)

C simple (C99), un seul en-tête, MIT : copie-le dans ton mod. Le mod ne se lie jamais au jeu ; tout passe par la
table de fonctions donnée à `ie_mod_init`. Les versions suivantes ne font qu'ajouter des membres (vérifier
`struct_size`). Celui-ci écrit dans le journal chaque fichier que le jeu ouvre (son `mod.json` déclare
`"hooks": ["FS_OpenFileEx"]`) :

```c
#include "ie_mod_api.h"

static const IeModApi* api;
static IeMod* self;

/* FS_OpenFileEx(FSFile* file, const char* path, u32 mode) : r1 est le chemin */
static int before_open(IeHookCall* call, void* user) {
    char path[64];
    uint32_t i;
    for (i = 0; i + 1 < sizeof path && (path[i] = (char)api->read8(call->args[1] + i)); i++) {}
    path[i] = 0;
    api->log(self, path);
    return IE_HOOK_CONTINUE;  /* ou IE_HOOK_SKIP : la fonction ne tourne pas (mettre r0 soi-même) */
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* a, IeMod* mod) {
    api = a;
    self = mod;
    if (api->hook(mod, "FS_OpenFileEx", IE_HOOK_PRE, before_open, NULL) < 0) return 1;
    return 0;  /* toute autre valeur désactive le mod */
}
```

| Fonction | |
|---|---|
| `log(mod, texte)` | une ligne dans le journal de session, `[mod <id>] texte` |
| `read8/16/32`, `write8/16/32`, `read_block`, `write_block` | mémoire du jeu |
| `reg_get(cpu, n)`, `reg_set(cpu, n, v)` | registres d'un appel accroché (0-15) |
| `find_function(cible, &overlay)` | adresse d'une fonction par nom ou adresse |
| `hook(mod, cible, type, fn, user)` | `IE_HOOK_PRE` (peut renvoyer `IE_HOOK_SKIP`), `IE_HOOK_POST` (r0 contient le résultat ; `call->args` garde les arguments d'entrée), `IE_HOOK_REPLACE` (à la place de la fonction ; `call_original(call)` la lance). Plusieurs remplacements s'enchaînent dans l'ordre de chargement. Seulement dans `ie_mod_init` |
| `hook_enable(mod, id, on)` | coupe et remet un crochet plus tard (une option) ; quand tous les crochets d'une fonction sont coupés, sa porte se referme |
| `call_original(call)` | dans un remplacement : le remplacement suivant, sinon l'original |
| `call_guest(cpu, adresse, args, n)` | dans un crochet : appelle une fonction du jeu (4 arguments au plus), garde tous les registres sauf r0 et renvoie r0 |
| `on_frame(mod, fn, user)` | une fois par image (60/s), aussi sans fenêtre |
| `on_input(mod, fn, user)` | une fois par image, avant que le jeu les lise : boutons DS tenus et juste appuyés, point touché ; les changer pour remapper des boutons ou toucher l'écran |
| `draw_text`, `draw_rect` | un affichage par-dessus le jeu pour cette image (pixels de la fenêtre, `0xRRGGBBAA`) |
| `setting(mod, option, défaut)` | le choix du joueur pour une option de `settings.json` |
| `frame()`, `overlay_at(adresse)` | le numéro de l'image ; l'overlay chargé à une adresse (-1 : aucun) |
| `file_size(chemin)`, `file_read(chemin, dst, capacité)` | un fichier du jeu (`data_iz/...`, toute casse) tel que le jeu le lira, mods de données et mods natifs chargés avant compris (-1 : pas de tel fichier) ; vérifier `struct_size` d'abord |
| `file_replace(mod, chemin, données, taille)` | un nouveau contenu pour un fichier du jeu (copié, jusqu'à 256 Mio), seulement dans `ie_mod_init` ; par la couche des fichiers du jeu (`runtime/src/game_files.h`), comme les fichiers d'un mod de données |

Les crochets tournent dans le fil du jeu, au milieu de son code : les garder courts, et ne pas garder les
pointeurs `IeHookCall` ou `IeCpu` après le retour.

## Les mods d'exemple (`examples/native-mods`)

```sh
cmake -S examples/native-mods -B build/native-mods && cmake --build build/native-mods
# -> build/native-mods/mods/<mod>/ : les copier dans le dossier mods/ du jeu, les activer dans le launcher
```

| Mod | Jeu | Ce qu'il montre |
|---|---|---|
| **Sans tactile** (`sans-tactile`) | IE1 (EU) | Le **clavier du nom** d'une nouvelle partie n'écrit qu'au toucher sur DS (la croix déplace un curseur, A ne fait rien) : le mod lit le curseur du jeu et **A touche la touche** dessous. Sur le terrain, **Select touche l'icône du sac** où que le joueur l'ait mise, trouvée par un **crochet « avant » sur `FieldMenu_OnTouch`**. Sur « Sortez votre stylet ! » avant un match, **A touche l'écran**, repéré par des crochets sur les méthodes de cet écran (overlay 66, par cartouche dans `mod.json`). Chaque partie est une option |
| **Marche rapide** (`marche-rapide`) | IE1 (EU) | `on_frame` et la mémoire : le pas du chef d'équipe est multiplié (×1,25, ×1,5, ×2) tant qu'aucun script d'événement ne tourne ; les murs arrêtent toujours la marche |
| **Debug overlay** (`debug-overlay`) | IE1, IE2 | un **crochet « après » sur `FS_OpenFileEx`** (les derniers fichiers ouverts, lus dans les arguments) et un crochet « avant » sur `FS_StartOverlay`, les overlays en place, la position du chef d'équipe, dessinés avec `draw_text` |
| **Sans tactile — matchs** (`sans-tactile-matchs`) | IE1 (EU) | Un **match sans stylet**. Sur DS, chaque action d'un match est un toucher : un tracé depuis le porteur du ballon, un toucher sur un coéquipier (passe), sur le but (tir), sur le ballon, et les commandes des duels sont des boutons tactiles. Un **crochet « avant » sur une méthode de l'écran de jeu du match** (`ov001`, appelée à chaque mise à jour ; `r0` est l'écran, `+8` l'état du match) dit au mod qu'un match est en cours ; `on_input` change alors les boutons en ces touchers, calculés à chaque image à partir des joueurs, du ballon et de la caméra en mémoire : **croix** = le porteur court dans ce sens, **A** = passe au coéquipier que montre la croix (ou au meilleur vers le but ; aussi pour l'engagement, les corners et les coups francs), **B** = tir, **A** sans le ballon = notre joueur le plus proche va le chercher, **L / X / R** = commande de gauche, du milieu, de droite d'un duel ou d'un choix de tir. Le stylet marche toujours |
| **Texte instantané** (`texte-instantane`) | IE1 (EU) | Un **crochet de remplacement** (`IE_HOOK_REPLACE`) sur la routine qui écrit les lettres d'un dialogue (`0x02057e80`) : il relance l'original (`call_original`, arguments remis avec `reg_set`) jusqu'à ce que les drapeaux de la fenêtre disent que la page est pleine ; chaque page s'affiche donc d'un coup. Le jeu écrit toujours chaque lettre ; une pause écrite dans le texte est gardée. Une option le coupe (`hook_enable`) |
| **Gains ×2** (`gains-x2`) | IE1 (EU) | Deux options, **désactivées par défaut** (×2, ×3) : l'**expérience** de l'écran des bonus après un match (`ov059`), par un crochet « avant » sur la routine qui ajoute de l'expérience à un joueur (`0x02082150`, `r2` multiplié avec `reg_set`), et les **points de prestige et d'amitié** de cet écran, par des crochets « avant » sur sa machine à états (multipliés dans l'objet de l'écran avec `write32` juste avant que le jeu les ajoute à la sauvegarde). Le jeu plafonne toujours les totaux |

Vérifié sur IE1 français (`YEEF`, `tools/tests/test_native_mods.py`) : les trois mods se chargent avec leurs 9
crochets ; une nouvelle partie se joue jusqu'au terrain avec les seuls boutons (le clavier tapé avec A) ; Select
ouvre le sac ; le chef d'équipe va 1,5 et 2 fois plus loin dans le même nombre d'images (mesuré : 12056 → 18234 →
24112 unités en 40 images). La partie « stylet » de Sans tactile n'est pas encore vérifiée en match.

Les trois mods plus récents, sur la même compilation :
- **Texte instantané** : le premier dialogue du terrain montre toute sa première page (trois lignes, 89 lettres) 6 images après A,
  contre aucune sans le mod (une lettre toutes les 2 images).
- **Gains ×2** : un outil de test (`tools/tests/native_mods/xp_caller.c`) appelle la routine d'expérience depuis un
  crochet, comme l'écran des bonus : 100 points en donnent 200 au premier joueur de l'équipe avec `experience = x2`, 100 avec les options
  désactivées. La partie prestige et amitié n'est pas encore vérifiée dans un vrai match (il faut le jouer jusqu'au
  bout).
- **Sans tactile — matchs** (avec une sauvegarde de test locale avant un match amical, `IE1_MATCH_SAVE` ; sauté
  sans elle) : A joue l'engagement (le ballon part ; sans le mod il attend un toucher), la croix fait courir le
  porteur, L choisit la commande de gauche du duel qui suit.

## Écrire le sien

1. Copier un dossier d'exemple, changer `mod.json` (`id`, `games`, `library`, `hooks`) et `mod.ini`.
2. Trouver les fonctions : `config/<jeu>/names.tsv` (noms), `build/recomp-<jeu>/manifest.tsv` (toutes les fonctions
   et leur overlay), `docs/OVERLAYS-IE1.md`, `docs/online/IE1-HOOKS.md`, et les compilations `NTR_TRACE`
   ([`DEVELOPMENT.md`](../development/DEVELOPMENT.md)).
3. Compiler la bibliothèque (n'importe quel compilateur C ou C++ ; sous Windows MinGW-w64 ou clang), la mettre
   dans `native/`.
4. Activer le mod ; le journal de session (`logs/sessions/`) montre `[mods] … native mod … loaded`, chaque crochet
   et tes lignes `log()`. `ie1 --check-mods` (ce que lance le launcher) signale un `mod.json` invalide.

## Limites et suite

- Android ne charge pas encore de mods natifs (le code doit y être signé dans l'appli).
- Un crochet se pose sur l'**entrée** d'une fonction ; changer le milieu d'une fonction veut dire la remplacer
  entière.
- Un mod natif est du code qui tourne avec les droits du jeu : n'installer que des mods dont on a confiance dans
  la source (les exemples fournissent la leur). La page Mods du launcher (branche `dev` du launcher, pas encore publiée) marque un mod
  natif d'un **badge « code »**, liste les **fonctions qu'il accroche** et ses dépendances (lues dans `mod.json`),
  refuse celui qui ne peut pas tourner sur ce PC (un `.zip`, pas de bibliothèque pour ce système, une API de mods
  plus récente que le kit, un kit sans mods natifs) et **demande la confiance** la première fois qu'une version
  d'un mod natif est activée (une nouvelle version de la bibliothèque redemande).
- Adresses : les mods d'exemple nomment la plupart des fonctions par leur adresse. Elles sont mesurées sur IE1
  français (`YEEF`) ; le programme principal est le même sur les quatre cartouches européennes et les overlays et
  données ne bougent que d'un décalage constant (`docs/online/IE1-HOOKS.md`), que les mods appliquent, mais seul
  `YEEF` est vérifié par les tests.
- Sans tactile — matchs ne couvre pas encore les zones de penalty, le placement d'un joueur avant un coup de pied
  arrêté (« Placez un joueur près du ballon »), ni les écrans après un but et à la mi-temps (les toucher, ou
  prendre le stylet) ; les matchs d'IE2 demandent leurs propres adresses.
