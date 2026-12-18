# Motor IE Recomp: Inazuma Eleven 2 e Inazuma Eleven

[English](../../README.md) · [Français](../../README.fr.md) · [Italiano](README.it.md) · [日本語](README.ja.md) · **Español** · [Deutsch](README.de.md)

> [!NOTE]
> Traducción del [README en inglés](../../README.md), que es el documento de referencia. La traducción al español
> (esta página y el menú de pausa) agradece cualquier corrección de hablantes nativos (`docs/lang/README.es.md`,
> `runtime/ui/lang/es.tsv`).

Un port nativo para PC y Android de **Inazuma Eleven 2** (*Tormenta de Fuego* y *Ventisca Eterna*, así como las demás
ediciones europeas) e **Inazuma Eleven** (Nintendo DS) mediante **recompilación estática**: el código ARM del juego se
traduce a C++ y se compila de forma nativa, mientras que el hardware de la DS que utilizaba (gráficos 2D y 3D, sonido,
pantalla táctil, cartucho, ARM7) se reimplementa a su alrededor. Sin emulador.

<p align="center">
  <img src="../media/compare-field-ds.png" width="200" alt="Calle oeste de Ehime en Nintendo DS a la resolución original">
  <img src="../media/compare-field-recomp.webp" width="533" alt="El mismo instante en IE Recomp: 3D nítido en una ventana 16:9">
  <br><sub><b>Izquierda:</b> la DS (×1). <b>Derecha:</b> el mismo fotograma en el port: 3D ×4, SMAA, texto HD, pantalla panorámica 16:9.</sub>
</p>

**Para jugar, descarga el lanzador: [IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest).**

> [!IMPORTANT]
> **El juego no está incluido.** El repositorio y el kit no contienen ningún dato ni código del juego: el lanzador
> prepara y compila el juego en tu ordenador a partir del volcado de **tu propio** cartucho. Es un proyecto de fans sin
> ánimo de lucro y sin relación alguna con LEVEL-5 ni Nintendo.

## Cómo jugar

El juego se instala y se inicia con **IE Recomp**, el lanzador del repositorio
[ie-recomp](https://github.com/NassCT/ie-recomp). Descarga el kit, comprueba el volcado de tu cartucho y compila el
juego en tu ordenador.

### Volcados aceptados (13 cartuchos verificados)

| Juego | Región · Idioma | Código | Progreso | SHA-1 del `.nds` |
|---|---|---|---|---|
| Inazuma Eleven 2 - Tempête de Feu | FRA · FR | `BEEF` | 100 % (historia + postjuego) | `233487cc3526194a40cc0f83e6b69b771c48eb31` |
| Inazuma Eleven 2 - Tempête de Glace | FRA · FR | `BEBF` | 100 % (historia + postjuego) | `8d14f2c396c52502f3c1b2386fb9b94648f1bd22` |
| Inazuma Eleven 2: Firestorm | EUR · EN | `BEEP` | ~10 % probado | `e4fc850fb5e574d5cce7b33ea333a4851eaea061` |
| Inazuma Eleven 2: Blizzard | EUR · EN | `BEBP` | ~10 % probado | `18f2efd017f9e17779dbbb2c6834fd5e46b7459c` |
| Inazuma Eleven 2: Tempesta di Fuoco | ITA · IT | `BEEI` | Probado | `c2c7469648bca819ba73a56f341d14806baf0bc5` |
| Inazuma Eleven 2: Bufera di Neve | ITA · IT | `BEBI` | Probado | `2a5a4673e45f674a2d69881c27f0e4507be774ac` |
| Inazuma Eleven 2: Tormenta de Fuego | ESP · ES | `BEES` | Probado | `d5332d94137e5378a548f7bb3a7b8431f353743a` |
| Inazuma Eleven 2: Ventisca Eterna | ESP · ES | `BEBS` | Probado | `2d261051432e60f74fb7fa0da747ff4f70816c88` |
| Inazuma Eleven | FRA · FR | `YEEF` | 100 % (historia + postjuego) | `7fd6dfbd3821b17e0f8dbbf0bcea151c659d2b52` |
| Inazuma Eleven | EUR · EN | `YEEP` | ~5 % probado | `d55169c0b93d26b4037379d3b81a61b5404945e5` |
| Inazuma Eleven | ITA · IT | `YEEI` | ~5 % probado | `c9208e3548a690bf74a481c4eaad61277fe862e5` |
| Inazuma Eleven | ESP · ES | `YEES` | Probado | `bd19705d83b1ccaf512ee873ff6ff574d8e211de` |
| イナズマイレブン | JPN · JA | `YEEJ` | **Vista previa** (inicio, cap. 1 y guardado verificados) | `e74f1ccb2e948dea1f094a89df6247ce4fd631da` |

Solo se aceptan estos 13 volcados sin modificar. Cada cartucho europeo contiene un único idioma: los cartuchos españoles
se juegan en español (las dos ediciones de *Inazuma Eleven 2*, *Tormenta de Fuego* y *Ventisca Eterna*, comparten un
solo ejecutable e incluyen el mod `TexteHD-es`). El cartucho japonés de 2008 (`YEEJ`, NitroSDK 4.2, 68 overlays) se
mantiene etiquetado como **Vista previa** a la espera de una partida completa ([`OVERLAYS-IE1.md`](../OVERLAYS-IE1.md)).

## Qué añade el port

- **3D multinúcleo y posprocesado GPU:** resolución 3D de ×1 a ×10 la de la DS (o «Automático», ×2 por defecto), rasterizador multinúcleo por franjas de 16 filas (×2,60 a ×4, idéntico bit a bit) con prueba de rendimiento integrada (`--benchmark` o menú de pausa), filtrado de texturas, antialiasing (FXAA, SMAA) y AMD FSR 1 mediante `SDL_GPU` (shaders precompilados Vulkan SPIR-V, Direct3D 12 DXIL y Metal MSL 2.3 nativos para macOS); límite opcional de **30 fps** (manteniendo el juego a 60 Hz) para herramientas de generación de fotogramas.
- **Pantallas y pantalla panorámica:** cuatro disposiciones de pantallas (apiladas, lado a lado, pantalla única, híbrido), una **segunda ventana independiente** opcional para la pantalla inferior y un único ajuste «**Pantalla panorámica**» (Automático por defecto, 16:10, 16:9, 21:9 o Desactivado) que amplía el 3D, `BOX_TEST` GX y el recorte de personajes 3D.
- **Comodidad:** 6 guardados rápidos, rebobinado, avance rápido y A automático.
- **Controles e interfaz en 6 idiomas:** teclado, ratón en la pantalla táctil y mandos (cursor de lápiz táctil en el stick derecho para jugar los partidos solo con mando), todo reasignable desde un **esquema interactivo de la Nintendo DS** en la página Controles; menú de pausa en **6 idiomas**: inglés (predeterminado), francés, italiano, japonés, español y alemán.
- **Logros, Discord y Android v1:** logros locales por partida guardada en 6 idiomas con puente **Recomp Achievements** (`RL_SESSION`) para RecompLauncher, presencia de Discord (siempre activa, con ubicaciones y marcadores en directo en IE1 e IE2), mods en parches BPS (`TexteHD-es` incluido) y aplicación anfitriona única **Android v1** (`io.github.nassct.ierecomp`) en 6 idiomas con módulos `.iemod` y copias de seguridad `.zip` mediante SAF ([`ANDROID.md`](../development/ANDROID.md)).

> [!NOTE]
> **Límites.** El 3D se renderiza en la CPU por franjas horizontales de 16 filas (de 1 a 4 hilos automáticamente, hasta 16 con `NTR_3D_THREADS`) y su coste crece con el cuadrado de la escala: a partir de ×6 hace falta un procesador potente. SMAA, FXAA y FSR 1 requieren `SDL_GPU` (Vulkan, Direct3D 12 o Metal mediante MSL 2.3). La pantalla panorámica amplía el 3D del motor A, `BOX_TEST` GX y `Sprite3D_IsOnScreen` en todos los cartuchos: el 2D permanece en 4:3 en el centro y los objetos descartados en otras partes del código ARM pueden seguir apareciendo en los bordes. Detalles (en inglés): [`GRAPHICS.md`](../graphics/GRAPHICS.md).

## Controles

Menú de pausa: Esc. Avance rápido: Tab (mantener pulsado) o F2. Guardados rápidos: F5 guardar, F9 cargar. Rebobinado: R
(mantener pulsado). Pantalla completa: F11. Todos los controles están en el [README en inglés](../../README.md#controls)
y en la página Controles del menú de pausa (con el esquema interactivo de la Nintendo DS).
