# Notes : construire sous Windows (sans WSL)

Testé le 2026-12-05 sous Windows 11 x64, avec CMake 4.4.4, Ninja 1.13.2, LLVM-MinGW 23.1.6 (UCRT) et Python 3.13.17.

## Tests Python amont

`python -m unittest discover -s tools/tests -t tools` : les 79 tests amont passent sous Windows, sans modification (90 avec nos tests `rom_info` et `ie2_config`).

## Build natif : ça marche

À la date de cette note, le recompilateur ne se configurait pas seul (`cmake -S recompiler` échouait car `recompiler/CMakeLists.txt` n'avait pas encore de `cmake_minimum_required` autonome — corrigé depuis, voir [`DEVELOPMENT.md`](../development/DEVELOPMENT.md)). Pour compiler le moteur complet, il faut configurer depuis la racine avec Ninja et Clang/LLVM-MinGW, comme le fait `tools/build.py` :

```powershell
cmake -G Ninja -S . -B build/cmake-rel -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake-rel --target ntr-recomp
cmake --build build/cmake-rel --target ntr-runtime
```

- La configuration télécharge **SDL3 3.4.18** (paquet MinGW officiel) et **Dear ImGui 1.92.9b**, avec `FetchContent`, dans `build/cmake-rel/_deps/`.
- Sans code généré, la cible du jeu (`ie2`) est sautée : « No generated code in build/recomp/gen; skipping the game target ». C'est normal en phase 1.
- Résultats : `recompiler/ntr-recomp.exe`, `runtime/libntr-runtime.a`, `libntr-common.a`, `libntr-ui.a` (le launcher en C++, `ie3-launcher`, a été retiré depuis : c'est IE Recomp qui installe et lance le jeu).

## À vérifier en phase 2 (avec le dump)

- `tools/build.py` sans `--windows` doit faire un build natif. Il lance `python3` dans sa doc, mais `python` suffit sous Windows. Il appelle `build/cmake-rel/recompiler/ntr-recomp` sans `.exe`, ce que Windows accepte normalement (l'extension `.exe` est ajoutée automatiquement). À confirmer au premier vrai build.
- `tools/build.py --windows` cherche `x86_64-w64-mingw32-g++` (compilation croisée depuis Linux). Sous Windows, on n'en a pas besoin : le build natif produit déjà un `.exe`.
- `tools/analyze.py dsd` a besoin de **ds-decomp 0.12.1** (variable `DSD`, ou `~/tools`) : c'est un téléchargement à faire valider le moment venu.
