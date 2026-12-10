# Notes : construire sous Linux

Testé le 2026-12-05 sous Ubuntu 24.04 x64, avec CMake 3.28.3, Ninja, GCC 13.3, Clang 18.1, Python 3.13 et SDL3 3.4.18 compilé depuis les sources.

## Ce qui marche

| | Résultat |
|---|---|
| Tests Python (`python3 -m unittest discover -s tools/tests -t tools`) | ✅ tous passent (6 sautés sans jeu compilé ni paquet du joueur) |
| Recompilateur `ntr-recomp` | ✅ |
| Runtime (`ntr-common`, `ntr-ui`, `ntr-runtime`) | ✅ |
| Le jeu (`ie2`) | ✅ avec le dump : `tools/extract.py`, `dsd rom extract` (overlays), puis `tools/build.py --game ie2fr` en 1 min 20. Il joue jusqu'à la première carte (voir le [rapport](rapport-technique.md), section « Étape 1 ») |

## Les prérequis

Ubuntu 24.04 n'a pas de paquet SDL3 : il faut le compiler une fois. Ses dépendances, pour une fenêtre X11 ou Wayland et le son :

```bash
sudo apt-get install -y cmake ninja-build g++ libx11-dev libxext-dev libxcursor-dev libxi-dev \
  libxrandr-dev libxss-dev libxfixes-dev libxtst-dev libwayland-dev libxkbcommon-dev \
  wayland-protocols libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev \
  libdrm-dev libgbm-dev libudev-dev libdbus-1-dev

curl -LO https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz
tar xzf SDL3-3.4.18.tar.gz
cmake -S SDL3-3.4.18 -B sdl-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
cmake --build sdl-build && sudo cmake --install sdl-build
```

## Compiler sans le jeu

```bash
cmake -S . -B build/cmake-rel-ie2fr -G Ninja -DCMAKE_BUILD_TYPE=Release -DNTR_GAME=ie2fr
cmake --build build/cmake-rel-ie2fr
```

- Sans code généré, la cible du jeu est sautée. C'est normal tant que le dump n'est pas passé dans le pipeline.
- `-DNTR_GAME=ie2fr` choisit `config/ie2fr` et les en-têtes d'IE2 (`known_dumps_ie2fr.h`, `game_ie2fr.h`). C'est la valeur par défaut : IE2 est pour l'instant le seul jeu.
- Si le téléchargement de Dear ImGui échoue (un proxy, par exemple), on peut le récupérer à part et le donner à CMake : `git clone --depth 1 --branch v1.92.9b https://github.com/ocornut/imgui`, puis ajouter `-DFETCHCONTENT_SOURCE_DIR_IMGUI=<chemin>` à la configuration.

## Compiler le jeu (avec le dump)

```bash
python3 tools/extract.py <dump IE2>.nds --game ie2fr              # données du jeu et build/ie2fr.pak
~/tools/ds-decomp-0.12.1/bin/dsd rom extract -r <dump IE2>.nds -o build/dsd-ie2fr/extract   # les overlays
python3 tools/build.py --game ie2fr                                # le jeu : build/cmake-rel-ie2fr/game/ie2
```

- `dsd` 0.12.1 vient des releases de ds-decomp (`dsd-linux-x86_64`, SHA-256 dans `tools/release.py`). La carte des fonctions (`config/ie2fr/dsd`) est déjà dans le dépôt : `analyze.py dsd` ne sert qu'à la refaire, et refuse d'écraser la carte sans `--force`.
- Avec un proxy qui bloque Dear ImGui, configurer d'abord le dossier du jeu avec `-DFETCHCONTENT_SOURCE_DIR_IMGUI=<chemin>` (voir plus haut) : `build.py` garde ce réglage.

## Le kit

L'ancien launcher en C++ (`ie3-launcher`) et son AppImage (`tools/appimage.py`) ont été retirés : le launcher est
IE Recomp (dépôt [ie-recomp](https://github.com/NassCT/ie-recomp)), qui télécharge le kit.

```bash
CMAKE_PREFIX_PATH=$HOME/sdl3 SDL3_DIR=$HOME/sdl3 python3 tools/release.py --platform linux --game ie2fr
python3 tools/check_package.py build/release/ie-recomp-kit-<version>-linux.zip
```

Avec `SDL3_DIR`, le kit contient SDL3 (`sdl3/`, en-têtes et `libSDL3.so*`) : le launcher compile et lie le jeu
avec, et il ne faut qu'un compilateur C++ sur le système.

## Les tests qui ouvrent une fenêtre

Deux tests du jeu ouvrent une vraie fenêtre : `test_ie2_fast_forward.py` (sous `xvfb-run`), et `test_ie2_mouse.py`, qui lance son propre écran virtuel et clique dedans avec `xdotool`. Sans écran, il faut :

```bash
sudo apt-get install -y xvfb xdotool
```

Sans ces outils, ces tests sont sautés (`tools/test_game.py` le signale sans compter une erreur).
