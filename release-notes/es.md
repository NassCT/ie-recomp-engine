# Notas de versión del kit del juego

Traducción de en.md, desde la versión 0.1.62: mismas versiones, mismas entradas. Las correcciones de hablantes nativos
son bienvenidas.

## 0.1.65

### Añadido
- **Dificultad de los partidos**: Normal, Difícil o Experto. En Experto, el equipo rival es claramente más fuerte.
- **Clima y hora del día**: nieve, lluvia, tormenta, niebla, pétalos, tarde o noche, o según la estación. Desactivado al principio.
- **Vuelven los regalos en línea de Nintendo**: 12 objetos y 60 jugadores, en Multijugador › Descargar. El cartucho japonés da menos.
- **Imágenes por segundo «Ilimitado»**: un 3D tan fluido como pueda tu PC.
- **Zoom de cámara, fuente del juego y velocidad del texto** para ajustar en el menú de pausa.
- **Accesibilidad**: filtros de color, alto contraste, menos destellos, tamaño del menú.
- **Menú de pausa en polaco y portugués de Brasil**, traducido por jugadores.

### Modificado
- **Los guardados rápidos anteriores a esta actualización ya no se cargan**: guarda en el menú del juego antes de actualizar. Tus partidas, ajustes y logros se conservan.
- **3D unas dos veces más rápido**, y más cercano a la DS.
- **Un menú de pausa más ordenado**. FXAA y FSR 1 desaparecen, y el 3D llega hasta ×8.
- **Pantalla panorámica**: la pantalla pequeña ya no tapa el juego.
- **Un registro más claro**: si el juego se cierra por un error, dice la causa y el lugar.

### Corregido
- **La partida del juego se escribe de una vez**: cerrar el juego en mal momento ya no la daña. Todavía no en el cartucho japonés.
- **Imagen**: jugadores ausentes en los bordes en panorámico, y defectos durante las supertécnicas.
- **Mando**: conectado durante el juego, también funciona en el menú de pausa.

## 0.1.64

### Corregido
- **Windows: el juego vuelve a prepararse con el launcher 0.1.32**: el kit 0.1.63 pedía dos bibliotecas de Windows que el launcher 0.1.32 no enlaza, y la preparación se detenía. Ahora se cargan durante la partida.

## 0.1.63

### Añadido
- **Cartuchos nuevos**: Inazuma Eleven (España), Inazuma Eleven 2 Tempesta di Fuoco y Bufera di Neve (Italia), e Inazuma Eleven 2 Tormenta de Fuego y Ventisca Eterna (España), cada uno con su mod de texto HD.
- **Inazuma Eleven (Japón) en vista previa**: el cartucho japonés se puede jugar, con sus tres ranuras de guardado. De momento sigue marcado como «Vista previa».
- **Español y alemán** en el menú de pausa y en los logros.
- **Segunda ventana**: la pantalla inferior puede abrirse en su propia ventana, para colocarla en otro monitor.
- **Límite de 30 fps**: se muestra un fotograma de cada dos mientras el juego, el sonido y los controles mantienen toda su velocidad.
- **Pantalla panorámica 16:10**: una nueva opción; Automático la elige en pantallas con esa forma, como la Steam Deck.
- **Prueba de rendimiento**: un botón en la página Pantalla recomienda la resolución 3D más alta que tu ordenador mantiene fluida.
- **Esquema de los controles**: la página Controles muestra una DS; haz clic en uno de sus botones para asignarle una tecla.
- **Logros en RecompLauncher**: el juego envía sus logros a RecompLauncher.
- **Discord para Inazuma Eleven**: dónde estás, tu partido y su marcador en directo, en todos los cartuchos de Inazuma Eleven.
- **FXAA, SMAA y AMD FSR 1 en Mac**.

### Modificado
- **Aviso cuando tu PC no puede**: por encima de ×2, si las imágenes llegan tarde o el sonido se corta un rato, el juego lo avisa una vez y el menú de pausa propone una resolución 3D más baja. Nada cambia sin tu elección.
- **Rebobinado más ligero**: con la 3D alta conserva sus 30 segundos y cuesta mucho menos.
- **3D más rápido a alta resolución**: se dibuja en hasta cuatro núcleos del procesador, unas 2,6 veces más rápido en ×4.
- **Una pantalla panorámica más amplia**: los personajes en 3D de los lados siguen visibles, y los cartuchos europeos de Inazuma Eleven tienen la pantalla táctil ampliada y la bolsa.

### Corregido
- **Chasquidos en el sonido** tras un momento exigente, y un retraso del sonido más largo al arrancar.
- **Una línea fina junto a los cuadros de diálogo** en pantalla panorámica.
- **Menú de pausa con mando**: B vuelve a la lista de páginas antes de cerrar el menú.
- **La bolsa en pantalla panorámica**: un solo toque vuelve a abrir el menú después de arrastrar la bolsa al borde de la pantalla.
- **Falso «archivo que falta»** en la página «Troubleshoot» de RecompLauncher.
- **Carpetas de Windows** con letras acentuadas o japonesas en su nombre.
- **Pantallas de 120 a 240 Hz**: una imagen fluida, sin cortes de imagen.
- **Un registro del juego que podía llenar el disco**, y archivos de ajustes dañados si el juego se cerraba mientras guardaba.
- **Muchas correcciones de estabilidad**: memoria, sonido, tareas en segundo plano e imagen.

## 0.1.62

### Añadido
- **Resolución 3D automática**: una nueva opción «Automático» sube o baja la resolución 3D según lo que tu ordenador pueda mantener fluido. ×2 sigue siendo el valor predeterminado.
- **Nombres de técnicas en HD**: con una fuente HD elegida en el mod «Texto HD», el nombre que aparece sobre una técnica durante un partido también se ve nítido.
- **Probado en macOS y Linux**: el kit se ha probado en un Mac con Apple Silicon y en Linux (Fedora).

### Modificado
- **Un mod de texto HD más claro**: su nombre indica lo que hace, y el juego trabaja menos cuando no hay ninguna fuente HD elegida.
- **Las tarjetas de guardado rápido** del menú de pausa tienen ahora las esquinas ligeramente redondeadas.

### Corregido
- **Menú de pausa con mando**: la cruceta recorre los ajustes, L/R cambian de página e ir a la derecha desde la lista de páginas siempre entra en la página.
- **Ralentizaciones a alta resolución 3D**: el juego mantiene su velocidad y el sonido ya no se corta cuando el ordenador no da abasto.
- **3D que temblaba o parpadeaba** entre nítido y pixelado tras un momento exigente.
- **Los fotogramas intermedios** se pausan automáticamente cuando el ordenador no da abasto.
- **Finas líneas oscuras en el suelo** a lo largo de los bordes del terreno 3D a alta resolución.
- **Pequeños saltos en el sonido** tras un fotograma retrasado.
- **Pantalla panorámica**: el lápiz táctil funciona en las bandas laterales, caminar con el lápiz ya no da media vuelta al pasar el borde, y los cartuchos europeos también reciben la pantalla táctil y la mochila ampliadas.
- **Los contornos** de los botones del menú de pausa ya no se ven discontinuos ni cortados.
- **Reiniciar desde el menú de pausa** funciona cuando el juego se inicia desde el lanzador.
- **Cierre inesperado al cargar un guardado rápido en 3D ×2 o superior**, bloqueo tras un fallo, datos de juego ilegibles que cerraban el juego sin aviso y archivos de ajustes guardados con el Bloc de notas.
