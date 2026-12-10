# Documentation du port d'Inazuma Eleven 2

Ce dossier décrit le port d'Inazuma Eleven 2 : son histoire, la compilation, l'interface en français. Le reste de `docs/` décrit le moteur (développement, mods, graphismes) et les formats d'IE2 (`docs/modding/IE2-*.md`).

| Document | Contenu |
|---|---|
| [rapport-technique.md](rapport-technique.md) | Ce qui a été fait pour faire tourner IE2 : extraction, recompilation, premier démarrage, chaque blocage trouvé et sa correction |
| [windows-notes.md](windows-notes.md) | Compiler sous Windows (CMake, Ninja, LLVM-MinGW) |
| [linux-notes.md](linux-notes.md) | Compiler sous Linux (SDL3 depuis les sources), fabriquer le kit |
| [interface-francais.md](interface-francais.md) | L'interface en français : le catalogue, l'outil `ui_lang.py`, les règles de traduction |
| [../../CHANGELOG.md](../../CHANGELOG.md) | Ce qui a changé dans ce dépôt |

Ce qui concerne tout le projet est dans le dépôt chapeau [NassCT/ie-recomp-projet](https://github.com/NassCT/ie-recomp-projet) :
- la [feuille de route](https://github.com/NassCT/ie-recomp-projet/blob/main/docs/feuille-de-route.md) ;
- les [décisions](https://github.com/NassCT/ie-recomp-projet/blob/main/docs/decisions/README.md) ;
- les [règles de travail](https://github.com/NassCT/ie-recomp-projet/blob/main/CONTRIBUER.md).

## Commandes utiles

```powershell
python tools/extract.py "<ton dump IE2>.nds"                # données du jeu, une fois (ie2fr est le jeu par défaut)
python tools/build.py                                        # compiler le jeu
python tools/build.py --trace                                # version qui enregistre les fonctions appelées
python -m unittest discover -s tools/tests -t tools          # tous les tests
python tools/ui_lang.py check                                # l'interface est-elle entièrement traduite en français ?
```
