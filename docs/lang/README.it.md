# IE Recomp engine: Inazuma Eleven 2 e Inazuma Eleven

> [!NOTE]
> Traduzione del [README in inglese](../../README.md), che fa fede. La traduzione italiana (questa pagina e il
> menu di pausa) attende la revisione di un madrelingua: le correzioni sono benvenute
> (`docs/lang/README.it.md`, `runtime/ui/lang/it.tsv`).

Un port nativo per PC di **Inazuma Eleven 2** e di **Inazuma Eleven** (Nintendo DS) tramite **ricompilazione
statica**: il codice ARM del gioco è tradotto in C++ e compilato per il PC, e l'hardware del DS che usava (grafica 2D
e 3D, audio, touch screen, cartuccia, ARM7) è reimplementato attorno ad esso. Nessun emulatore.

> [!IMPORTANT]
> **Il gioco non è incluso.** Il repository e il kit non contengono né dati né codice del gioco: il launcher
> prepara e compila il gioco sul PC del giocatore a partire dal dump della **sua** cartuccia. È un progetto amatoriale
> senza scopo di lucro, senza alcun legame con LEVEL-5 o Nintendo.

## Come giocare

Il gioco si installa e si avvia con **IE Recomp**, il launcher del repository
[ie-recomp](https://github.com/NassCT/ie-recomp). Scarica il kit, controlla il dump del giocatore e compila il gioco
sul suo PC.

| Gioco | Codice | SHA-1 del `.nds` |
|---|---|---|
| Inazuma Eleven 2 - Tempête de Feu (Francia) | `BEEF` | `233487cc3526194a40cc0f83e6b69b771c48eb31` |
| Inazuma Eleven 2 - Tempête de Glace (Francia) | `BEBF` | `8d14f2c396c52502f3c1b2386fb9b94648f1bd22` |
| Inazuma Eleven (Francia), in corso | `YEEF` | `7fd6dfbd3821b17e0f8dbbf0bcea151c659d2b52` |
| Inazuma Eleven (Europa, inglese), in corso | `YEEP` | `d55169c0b93d26b4037379d3b81a61b5404945e5` |
| Inazuma Eleven (Italia), in corso | `YEEI` | `c9208e3548a690bf74a481c4eaad61277fe862e5` |

Sono accettati solo questi dump non modificati. Ogni cartuccia europea di Inazuma Eleven contiene una sola lingua, la
propria: la cartuccia italiana gioca in italiano. La cartuccia giapponese (`YEEJ`) non è ancora supportata.

## Cosa aggiunge il port

- 3D da 1× a 10× la risoluzione del DS, anti-aliasing (FXAA, SMAA) e AMD FSR 1; sei disposizioni degli schermi.
- 5 savestate, riavvolgimento, avanti veloce e auto-A.
- Tastiera, mouse sul touch screen e controller, tutti riassegnabili.
- Un menu di pausa in italiano, inglese, francese o giapponese: parte nella lingua della cartuccia (l'italiano per
  quella italiana) e si cambia nella pagina Generale.
- Obiettivi locali per salvataggio, mod, presenza su Discord.

## Comandi

Menu di pausa: Esc. Avanti veloce: Tab (tenere premuto) o F2. Savestate: F5 salva, F9 carica. Riavvolgimento: R
(tenere premuto). Schermo intero: F11. Tutti i comandi sono nel [README in inglese](../../README.md#controls) e nella
pagina Comandi del menu di pausa.
