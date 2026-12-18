# IE Recomp engine: Inazuma Eleven 2 e Inazuma Eleven

[English](../../README.md) · [Français](../../README.fr.md) · **Italiano** · [日本語](README.ja.md) · [Español](README.es.md) · [Deutsch](README.de.md)

> [!NOTE]
> Traduzione del [README in inglese](../../README.md), che fa fede. La traduzione italiana (questa pagina e il
> menu pausa) attende la revisione di un madrelingua: le correzioni sono benvenute
> (`docs/lang/README.it.md`, `runtime/ui/lang/it.tsv`).

Un port nativo per PC e Android di **Inazuma Eleven 2** e di **Inazuma Eleven** (Nintendo DS) tramite **ricompilazione
statica**: il codice ARM del gioco è tradotto in C++ e compilato nativamente, e l'hardware del DS che usava (grafica 2D
e 3D, audio, touch screen, cartuccia, ARM7) è reimplementato attorno ad esso. Nessun emulatore.

<p align="center">
  <img src="../media/compare-field-ds.png" width="200" alt="La via ovest di Ehime sul DS, alla risoluzione del DS">
  <img src="../media/compare-field-recomp.webp" width="533" alt="Lo stesso momento nel port: 3D nitido in una finestra 16:9">
  <br><sub><b>A sinistra:</b> il DS (×1). <b>A destra:</b> lo stesso fotogramma nel port: 3D ×4, SMAA, testo HD, schermo panoramico 16:9.</sub>
</p>

**Per giocare, scarica il launcher: [IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest).**

> [!IMPORTANT]
> **Il gioco non è incluso.** Il repository e il kit non contengono né dati né codice del gioco: il launcher
> prepara e compila il gioco sul PC del giocatore a partire dal dump della **sua** cartuccia. È un progetto amatoriale
> senza scopo di lucro, senza alcun legame con LEVEL-5 o Nintendo.

## Come giocare

Il gioco si installa e si avvia con **IE Recomp**, il launcher del repository
[ie-recomp](https://github.com/NassCT/ie-recomp). Scarica il kit, controlla il dump del giocatore e compila il gioco
sul suo PC.

### Dump accettati (13 cartucce verificate)

| Gioco | Regione · Lingua | Codice | Avanzamento | SHA-1 del `.nds` |
|---|---|---|---|---|
| Inazuma Eleven 2 - Tempête de Feu | FRA · FR | `BEEF` | 100 % (storia + post-gioco) | `233487cc3526194a40cc0f83e6b69b771c48eb31` |
| Inazuma Eleven 2 - Tempête de Glace | FRA · FR | `BEBF` | 100 % (storia + post-gioco) | `8d14f2c396c52502f3c1b2386fb9b94648f1bd22` |
| Inazuma Eleven 2: Firestorm | EUR · EN | `BEEP` | ~10 % testato | `e4fc850fb5e574d5cce7b33ea333a4851eaea061` |
| Inazuma Eleven 2: Blizzard | EUR · EN | `BEBP` | ~10 % testato | `18f2efd017f9e17779dbbb2c6834fd5e46b7459c` |
| Inazuma Eleven 2: Tempesta di Fuoco | ITA · IT | `BEEI` | Testato | `c2c7469648bca819ba73a56f341d14806baf0bc5` |
| Inazuma Eleven 2: Bufera di Neve | ITA · IT | `BEBI` | Testato | `2a5a4673e45f674a2d69881c27f0e4507be774ac` |
| Inazuma Eleven 2: Tormenta de Fuego | ESP · ES | `BEES` | Testato | `d5332d94137e5378a548f7bb3a7b8431f353743a` |
| Inazuma Eleven 2: Ventisca Eterna | ESP · ES | `BEBS` | Testato | `2d261051432e60f74fb7fa0da747ff4f70816c88` |
| Inazuma Eleven | FRA · FR | `YEEF` | 100 % (storia + post-gioco) | `7fd6dfbd3821b17e0f8dbbf0bcea151c659d2b52` |
| Inazuma Eleven | EUR · EN | `YEEP` | ~5 % testato | `d55169c0b93d26b4037379d3b81a61b5404945e5` |
| Inazuma Eleven | ITA · IT | `YEEI` | ~5 % testato | `c9208e3548a690bf74a481c4eaad61277fe862e5` |
| Inazuma Eleven | ESP · ES | `YEES` | Testato | `bd19705d83b1ccaf512ee873ff6ff574d8e211de` |
| イナズマイレブン | JPN · JA | `YEEJ` | **Anteprima** (avvio, cap. 1 e salvataggio verificati) | `e74f1ccb2e948dea1f094a89df6247ce4fd631da` |

Sono accettati solo questi 13 dump non modificati. Ogni cartuccia europea contiene una sola lingua: le cartucce
italiane giocano in italiano (e le due edizioni di Inazuma Eleven 2, *Tempesta di Fuoco* e *Bufera di Neve*,
condividono un unico eseguibile con la mod inclusa `TexteHD-it`). La cartuccia giapponese del 2008 (`YEEJ`,
NitroSDK 4.2, 68 overlay) è contrassegnata come **Anteprima** in attesa di una partita completa
([`OVERLAYS-IE1.md`](../OVERLAYS-IE1.md)).

## Cosa aggiunge il port

- **3D multi-core e GPU:** risoluzione 3D da ×1 a ×10 la risoluzione del DS (o scelta «Auto», predefinita ×2), rasterizzatore multi-core a bande di 16 righe (×2,60 a ×4, identico al bit) con benchmark integrato (`--benchmark` o menu pausa), filtro texture, anti-aliasing (FXAA, SMAA) e AMD FSR 1 tramite `SDL_GPU` (shader precompilati Vulkan SPIR-V, Direct3D 12 DXIL e Metal MSL 2.3 nativi macOS); limite opzionale a **30 fps** (mantenendo il gioco a 60 Hz) per gli strumenti di generazione fotogrammi.
- **Schermi e schermo panoramico:** quattro disposizioni degli schermi (sovrapposti, affiancati, schermo singolo, ibrido), una **seconda finestra indipendente** opzionale per lo schermo inferiore e un'unica impostazione «**Schermo panoramico**» (Auto di base, 16:10, 16:9, 21:9 o Disattivo) che allarga il 3D, `BOX_TEST` GX e il culling dei personaggi 3D.
- **Comfort:** 6 salvataggi rapidi, riavvolgimento, avanzamento rapido e Auto-A.
- **Comandi e menu pausa in 6 lingue:** tastiera, mouse sul touch screen e controller (con stilo sullo stick destro), tutti riassegnabili tramite uno **schema interattivo del Nintendo DS** nella pagina Comandi; menu pausa in **6 lingue** — inglese (predefinito), francese, italiano, giapponese, spagnolo e tedesco.
- **Obiettivi, Discord e Android v1:** obiettivi locali per salvataggio in 6 lingue con ponte **Recomp Achievements** (`RL_SESSION`) per RecompLauncher, presenza su Discord (sempre attiva, inclusi luoghi e punteggi in diretta su IE1 e IE2), le mod in patch BPS (`TexteHD-it` inclusa) e un'unica app host **Android v1** (`io.github.nassct.ierecomp`) in 6 lingue con moduli `.iemod` e copie di backup `.zip` via SAF ([`ANDROID.md`](../development/ANDROID.md)).

> [!NOTE]
> **Limiti.** Il 3D è disegnato dal processore a bande orizzontali di 16 righe (da 1 a 4 thread automatici, fino a 16 con `NTR_3D_THREADS`) e il suo costo cresce con il quadrato della scala: da ×6 in su serve una CPU potente. SMAA, FXAA e FSR 1 richiedono `SDL_GPU` (Vulkan, Direct3D 12 o Metal tramite MSL 2.3). Lo schermo panoramico allarga il 3D del motore A, `BOX_TEST` GX e `Sprite3D_IsOnScreen` su tutte le cartucce: il 2D resta in 4:3 al centro e gli oggetti esclusi altrove nel codice ARM possono ancora mancare ai lati. Dettagli (in inglese): [`GRAPHICS.md`](../graphics/GRAPHICS.md).

## Comandi

Menu pausa: Esc. Avanzamento rapido: Tab (tenere premuto) o F2. Salvataggi rapidi: F5 salva, F9 carica. Riavvolgimento: R
(tenere premuto). Schermo intero: F11. Tutti i comandi sono nel [README in inglese](../../README.md#controls) e nella
pagina Comandi del menu pausa (con lo schema interattivo del Nintendo DS).
