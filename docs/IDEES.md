# Idées pour la suite (moteur DS : IE1 et IE2)

Idées originales qui ne sont pas encore dans la feuille de route, classées par **intérêt ÷ effort** (le haut du
tableau d'abord). Intérêt et effort de 1 (faible) à 5 (fort) ; « Appui » dit sur quoi l'idée peut se construire
dans le moteur d'aujourd'hui. Une idée retenue par le porteur passe dans la feuille de route du dépôt chapeau.

| # | Idée | Intérêt | Effort | Appui |
|---|---|---|---|---|
| 1 | **Graines du randomizer partagées et succès par graine** : la graine affichée sur l'écran de pause et dans la présence Discord, un « défi de la semaine » (une graine commune), des succès propres à une partie randomisée (finir le chapitre 1 avec une graine) | 4 | 1 | `tools/ie_randomizer.py`, `randomizer.json`, Recomp Achievements, présence Discord |
| 2 | **Chrono de speedrun et temps intermédiaires** : un chrono en surimpression qui démarre à « Nouvelle partie » et se découpe tout seul à chaque match gagné de l'histoire (lu dans `games.dat` / la mémoire du match), fichier de temps compatible LiveSplit, catégories (Any %, Randomizer). **Fait** (branche `speedrun-stats`, [`SPEEDRUN-STATS.md`](features/SPEEDRUN-STATS.md)) ; reste : la catégorie Randomizer | 5 | 2 | lecture du match en cours (0x020E891C), surimpression du menu pause, journal |
| 3 | **Écran de statistiques de fin de match** : tirs, arrêts, techniques réussies, possession, homme du match, lus pendant le match et montrés après le coup de sifflet ; historique des matchs dans le launcher. **Fait** pour la carte et le menu pause (IE2 français, [`SPEEDRUN-STATS.md`](features/SPEEDRUN-STATS.md)) ; restent l'homme du match, l'historique dans le launcher et les autres cartouches | 4 | 2 | `NTR_WATCH` a déjà trouvé les lectures de la zone du match ; la surimpression ImGui |
| 4 | **Accessibilité** *(fait en partie, branche `accessibility` : filtres de couleur avec correction, taille et contraste du menu, éclairs adoucis, appui au lieu de maintien ; reste le texte HD plus grand)* : palettes pour daltoniens (filtre de couleur sur l'image finale : protanopie, deutéranopie, tritanopie), texte HD plus grand, sous-titres plus contrastés, maintien des touches remplacé par des bascules | 4 | 2 | shaders de l'image finale (FSR, filtres), texte HD (`hd_text.py`) |
| 5 | **Mode streamer (Twitch)** : cacher le nom du joueur et de la sauvegarde, sortie « propre » sans surimpression pour OBS, votes du chat qui choisissent une option de chaos (avec un randomizer en direct entre deux matchs) | 3 | 2 | fenêtre seconde (`test_second_window.py`), options du randomizer |
| 6 | **Entraînement des techniques** : depuis le menu pause, rejouer un duel (tir contre gardien, dribble contre défenseur) avec la technique et les joueurs de son choix, à l'infini, pour apprendre les timings | 4 | 3 | savestates (duel sauvegardé), éditeur de joueurs (`ie2_data.py`) |
| 7 | **Tournois personnalisés** : choisir 4 à 16 équipes du jeu (ou modifiées), un tableau à élimination, chaque match lancé comme un amical (`games.dat` réécrit à la volée), résultats dans le launcher | 4 | 3 | `games.dat` (adversaire, niveau, terrain, règle, musique) déjà modifiable et vérifié |
| 8 | **Ralenti des buts** : garder les dernières secondes du match en mémoire (comme le retour en arrière) et les rejouer au ralenti après un but, avec export en GIF/MP4 | 4 | 3 | tampon du retour en arrière (30 s), captures d'écran du moteur |
| 9 | **Nouvelle partie + (« New Game + »)** : recommencer l'histoire avec l'équipe, les niveaux et les objets de la fin, adversaires mis à niveau (niveau des matchs +40 par le même mécanisme que `chaos_levels`) | 4 | 3 | éditeur de sauvegarde (`ie2_save.py`), `games.dat` niveau |
| 10 | **Mode photo** : figer le match, caméra libre (rotation, zoom, hauteur) autour des joueurs, masquer l'interface, capture en résolution 3D maximale | 4 | 4 | moteur 3D (matrices de projection), résolution 3D ×N, captures |
| 11 | **Matchs « boss » remixés** : rejouer un match de l'histoire déjà gagné avec l'adversaire au niveau 99, des règles 4 contre 4 inventées (`gamerule.dat` : objectifs `lead`, `hold`, `steal`) et un classement de score | 3 | 2 | règles et objectifs de `gamerule.dat` (vérifiés en jeu) |
| 12 | **Album des joueurs** : une page du launcher qui montre tous les joueurs déjà recrutés dans la sauvegarde, avec leurs techniques et leur fiche (`unitbase.STR`), comme un Pokédex | 3 | 2 | lecteur de sauvegarde, tables des joueurs |
| 13 | **Commentaires en direct** : petites phrases traduites dans les 6 langues pendant le match (« Quel arrêt ! », « Contre-attaque ! ») déclenchées par les événements du match | 2 | 3 | statistiques du match (idée 3), catalogues de traduction |

## Ordre conseillé

1, 2 et 3 d'abord : peu d'effort, visibles tout de suite, et 2 et 3 partagent la lecture du match en cours.
Ensuite 4 (accessibilité, attendue par les joueurs), puis 6, 7 et 9 qui réutilisent les outils de données déjà
vérifiés. 8 et 10 touchent le moteur 3D et viennent après.
