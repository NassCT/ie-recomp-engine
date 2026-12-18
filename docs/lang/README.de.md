# IE Recomp Engine: Inazuma Eleven 2 und Inazuma Eleven

[English](../../README.md) · [Français](../../README.fr.md) · [Italiano](README.it.md) · [日本語](README.ja.md) · [Español](README.es.md) · **Deutsch**

> [!NOTE]
> Übersetzung der [englischen README](../../README.md), die maßgeblich ist. Rückmeldungen und Verbesserungen von
> Muttersprachlern zur deutschen Übersetzung (dieser Seite und des Pausenmenüs) sind willkommen
> (`docs/lang/README.de.md`, `runtime/ui/lang/de.tsv`).

Ein nativer PC- und Android-Port von **Inazuma Eleven 2** (*Feuersturm* / *Tempête de Feu* / *Firestorm* / *Tempesta di
Fuoco* / *Tormenta de Fuego* und *Eissturm* / *Tempête de Glace* / *Blizzard* / *Bufera di Neve* / *Ventisca Eterna*)
und **Inazuma Eleven** (Nintendo DS) durch **statische Rekompilierung**: Der ARM-Code des Spiels wird in C++ übersetzt
und nativ kompiliert, während die genutzte DS-Hardware (2D- und 3D-Grafik, Ton, Touchscreen, Spielmodul, ARM7) darum
herum neu implementiert wird. Kein Emulator.

<p align="center">
  <img src="../media/compare-field-ds.png" width="200" alt="Weststraße in Ehime auf dem Nintendo DS in Originalauflösung">
  <img src="../media/compare-field-recomp.webp" width="533" alt="Derselbe Moment in IE Recomp: scharfes 3D im 16:9-Fenster">
  <br><sub><b>Links:</b> der DS (×1). <b>Rechts:</b> dasselbe Bild im Port: 3D ×4, SMAA, HD-Text, Breitbild 16:9.</sub>
</p>

**Zum Spielen lade den Launcher herunter: [IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest).**

> [!IMPORTANT]
> **Das Spiel ist nicht enthalten.** Weder das Repository noch das Kit enthalten Spieldaten oder Spielcode: Der Launcher
> bereitet das Spiel auf deinem PC aus einem Dump **deines eigenen** Moduls vor und kompiliert es dort. Dies ist ein
> nicht-kommerzielles Fanprojekt ohne Verbindung zu LEVEL-5 oder Nintendo.

## So spielst du

Installation und Start erfolgen über **IE Recomp**, den Launcher aus dem Repository
[ie-recomp](https://github.com/NassCT/ie-recomp). Er lädt das Kit herunter, prüft deinen Dump und kompiliert das Spiel
auf deinem PC.

### Unterstützte Dumps (13 geprüfte Module)

| Spiel | Region · Sprache | Code | Fortschritt | SHA-1 der `.nds` |
|---|---|---|---|---|
| Inazuma Eleven 2 - Tempête de Feu | FRA · FR | `BEEF` | 100 % (Story + Postgame) | `233487cc3526194a40cc0f83e6b69b771c48eb31` |
| Inazuma Eleven 2 - Tempête de Glace | FRA · FR | `BEBF` | 100 % (Story + Postgame) | `8d14f2c396c52502f3c1b2386fb9b94648f1bd22` |
| Inazuma Eleven 2: Firestorm | EUR · EN | `BEEP` | ~10 % getestet | `e4fc850fb5e574d5cce7b33ea333a4851eaea061` |
| Inazuma Eleven 2: Blizzard | EUR · EN | `BEBP` | ~10 % getestet | `18f2efd017f9e17779dbbb2c6834fd5e46b7459c` |
| Inazuma Eleven 2: Tempesta di Fuoco | ITA · IT | `BEEI` | Getestet | `c2c7469648bca819ba73a56f341d14806baf0bc5` |
| Inazuma Eleven 2: Bufera di Neve | ITA · IT | `BEBI` | Getestet | `2a5a4673e45f674a2d69881c27f0e4507be774ac` |
| Inazuma Eleven 2: Tormenta de Fuego | ESP · ES | `BEES` | Getestet | `d5332d94137e5378a548f7bb3a7b8431f353743a` |
| Inazuma Eleven 2: Ventisca Eterna | ESP · ES | `BEBS` | Getestet | `2d261051432e60f74fb7fa0da747ff4f70816c88` |
| Inazuma Eleven | FRA · FR | `YEEF` | 100 % (Story + Postgame) | `7fd6dfbd3821b17e0f8dbbf0bcea151c659d2b52` |
| Inazuma Eleven | EUR · EN | `YEEP` | ~5 % getestet | `d55169c0b93d26b4037379d3b81a61b5404945e5` |
| Inazuma Eleven | ITA · IT | `YEEI` | ~5 % getestet | `c9208e3548a690bf74a481c4eaad61277fe862e5` |
| Inazuma Eleven | ESP · ES | `YEES` | Getestet | `bd19705d83b1ccaf512ee873ff6ff574d8e211de` |
| イナズマイレブン | JPN · JA | `YEEJ` | **Vorschau** (Start, Kap. 1 und Speichern geprüft) | `e74f1ccb2e948dea1f094a89df6247ce4fd631da` |

Es werden ausschließlich diese 13 unveränderten Dumps akzeptiert. Die beiden Editionen von *Inazuma Eleven 2* teilen
sich pro Sprache eine gemeinsame ausführbare Datei. Das japanische Modul von 2008 (`YEEJ`, NitroSDK 4.2, 68 Overlays,
ohne DS Protect) bleibt bis zum vollständigen Durchspielen als **Vorschau** gekennzeichnet
([`OVERLAYS-IE1.md`](../OVERLAYS-IE1.md)).

## Was der Port hinzufügt

- **Mehrkern-3D und GPU-Nachbearbeitung:** 3D-Auflösung von ×1 bis ×10 der DS-Größe (oder „Automatisch“, Standard ×2), Mehrkern-Rasterisierer in 16-Zeilen-Streifen (×2,60 schneller bei ×4, bitidentisch) mit integriertem Leistungsbenchmark (`--benchmark` oder Pausenmenü), Texturfilterung, Kantenglättung (FXAA, SMAA) und AMD FSR 1 über `SDL_GPU` (vorkompilierte Vulkan-SPIR-V-, Direct3D-12-DXIL- und native macOS-Metal-MSL-2.3-Shader) sowie eine optionale **30-fps-Anzeigegrenze** (bei vollen 60 Hz Spielgeschwindigkeit) für Frame-Generation-Tools.
- **Bildschirme und Breitbild:** vier Bildschirmanordnungen (übereinander, nebeneinander, Einzelbildschirm, Hybrid), ein optionales **zweites unabhängiges Fenster** für den unteren Bildschirm und eine einzige „**Breitbild**“-Einstellung (Standard Automatisch, 16:10, 16:9, 21:9 oder Aus), die 3D, GX `BOX_TEST` und das 3D-Charakter-Culling erweitert.
- **Komfort:** 6 Schnellspeicherungen, Zurückspulen, Vorspulen und Auto-A.
- **Steuerung und 6-sprachige Oberfläche:** Tastatur, Maus auf dem Touchscreen und Controller (Touchpen-Zeiger auf dem rechten Stick, sodass Spiele komplett mit Controller spielbar sind), alles frei belegbar über ein **interaktives Nintendo-DS-Schaubild** auf der Seite Steuerung; Pausenmenü in **6 Sprachen**: Englisch (Standard), Französisch, Italienisch, Japanisch, Spanisch und Deutsch.
- **Erfolge, Discord und Android v1:** lokale Erfolge pro Spielstand in 6 Sprachen mit **Recomp-Achievements**-Brücke (`RL_SESSION`) für RecompLauncher, Discord Rich Presence (immer aktiv, inklusive Orte und Live-Spielstände in IE1 und IE2), Mods als BPS-Patches sowie eine einzige **Android-v1**-Host-App (`io.github.nassct.ierecomp`) in 6 Sprachen für `.iemod`-Spielmodule mit `.zip`-Sicherungen über Android SAF ([`ANDROID.md`](../development/ANDROID.md)).

> [!NOTE]
> **Grenzen.** Das 3D wird auf der CPU in horizontalen 16-Zeilen-Streifen gerendert (automatisch 1 bis 4 Threads, bis zu 16 über `NTR_3D_THREADS`), und der Aufwand wächst quadratisch mit der Skalierung: Ab ×6 ist eine starke CPU nötig. SMAA, FXAA und FSR 1 setzen `SDL_GPU` (Vulkan, Direct3D 12 oder Metal über MSL 2.3) voraus. Breitbild erweitert das 3D von Engine A, GX `BOX_TEST` und `Sprite3D_IsOnScreen` in allen Modulen: 2D bleibt in der Mitte im Format 4:3, und außerhalb dieser Prüfungen vom ARM-Code ausgeblendete Objekte können am Rand noch auftauchen. Details (auf Englisch): [`GRAPHICS.md`](../graphics/GRAPHICS.md).

## Steuerung

Pausenmenü: Esc. Vorspulen: Tab (gedrückt halten) oder F2. Schnellspeicherungen: F5 speichern, F9 laden. Zurückspulen: R
(gedrückt halten). Vollbild: F11. Alle Tasten stehen in der [englischen README](../../README.md#controls) und auf der
Seite Steuerung des Pausenmenüs (mit dem interaktiven Nintendo-DS-Schaubild).
