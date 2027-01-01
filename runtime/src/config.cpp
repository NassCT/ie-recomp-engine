// Player settings: an INI file next to the executable (NTR_CONFIG picks another one).
//
// "key = value" lines under [section] headers; lines starting with ; or # are comments.
// Keys and sections are case-insensitive. The defaults are the text below, read before the
// player's file, so keys missing from it (older versions, deleted by hand) keep their default.
// The same text, with the comments in the game's interface language, is what gets written
// on the first windowed run and what config_save() follows.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

#include <ntr/common.h>
#include <ntr/mod_settings.h>

#include "known_dumps.h"  // NTR_GAME_TITLE and NTR_FILE_STEM
#include "safe_file.h"


namespace ntr {

namespace {

const char kDefaultConfig[] = R"(; Settings of the )" NTR_GAME_TITLE R"( port.
; Created on the first run. Delete this file to go back to the defaults.
; The NTR_SCALE, NTR_3D_SCALE and NTR_MUTE variables, when set, come first.

[video]
; Written by the game: which defaults this file was made with. An older file moves to the new ones once.
defaults_from = 2
; Widescreen: auto, 16:10, 16:9, 21:9 or off. auto picks from the shape of the display the
; window is on (its width over its height): 2.05 or wider (21:9) gives 21:9, 1.68 to 2.05
; (16:9) gives 16:9, 1.50 to 1.68 (16:10, 3:2) gives 16:10, narrower (4:3, 5:4) gives off;
; picked again when the window moves to another display or the display's mode changes. On,
; one screen is large in a 16:10, 16:9 or 21:9 window, the other small over it (picture in
; picture), and the 3D is widened to the window: it shows more on the left and the right, and
; the touch screen takes the stylus over its whole width. The 2D (menus, texts) stays 4:3 in
; the middle. Experimental: things the game does not draw beside its 4:3 view are missing
; from the sides. The mouse moves the small screen (right button, or left on the top screen)
; and resizes it (wheel over it); a double click on it puts it back at its default place and
; size. Older files: layout = wide or ultrawide is read as 16:9 or 21:9 (whatever their
; widescreen = true or false).
widescreen = auto
; Screen layout, when widescreen is off (or auto picks off):
;   hybrid: 16:9 window (sized from the monitor's height), both screens in a column on one
;     side and the bottom one enlarged beside them;
;   stacked: the two screens one above the other, as on the DS, black bars around;
;   side-by-side: the two screens next to each other;
;   single: one screen only (the bottom one, or the top one with swap_screens), any window;
;   phone: for touch screens (the default on Android), the screens as phone_screens says with
;     the touch controls of [touch]; widescreen does not apply.
; Older files: wide_layout = true is read as hybrid, false as stacked.
layout = hybrid
; In the phone layout: auto (stacked when the screen is upright, side by side when it is
; held sideways), stacked or side-by-side. The layout button of the touch controls switches.
phone_screens = auto
; In hybrid, the side of the two small screens: left, or right (the enlarged screen then on
; the left).
wide_side = left
; In widescreen, where the small screen goes: top-left, top-center, top-right,
; middle-left, middle-right, bottom-left, bottom-center, bottom-right, or custom (at pip_x,
; pip_y: its top-left corner, in percent of the window's width and height).
pip_spot = bottom-right
pip_x = 70
pip_y = 65
; Height of the small screen, in percent of the window's height (10 to 60).
pip_size = 30
; Swap the two screens: the top one large (widescreen, single) or enlarged (hybrid), the
; bottom one first (stacked, side-by-side), or the top one in the main window and the
; bottom one in the second window (second_window). The "swap_screens" shortcut switches.
swap_screens = false
; Open the top screen (or the bottom one with swap_screens) in a second independent window,
; so it can be moved onto another monitor. The main window shows the other screen full size
; (and widescreen when widescreen is on, with no small overlay over it). Closing the second
; window turns this off and goes back to a single window. Does not apply in the phone layout.
second_window = false
; Window size, in multiples of 256x384 (only with layout = stacked or side-by-side).
window_scale = 2
; Internal resolution of the 3D: 1 (the DS's) to 8, or auto (the highest one the processor
; keeps at full speed, chosen while playing). Above 4 it needs a processor with
; several cores.
resolution_3d = 2
; Pictures in between: the 3D moves at every refresh of the screen instead of 30 times a second
; (60, 75, 120, 144 Hz...; above 60 Hz not with vsync = off or second_window). Only with
; resolution_3d above 1; the picture comes 8 to 17 thousandths of a second later on average.
; When the PC does not follow, there are fewer of them, or none, for a while.
interpolate_3d = false
; Smoothed 3D textures (bilinear filter; the DS does not filter). Only with resolution_3d above 1.
smooth_textures = false
; The game's slow fades in small steps instead of the DS's 16 (false: as on the DS).
smooth_fades = true
; Open in full screen (the "fullscreen" shortcut switches).
fullscreen = true
; Image scaling: nearest (the DS's pixels) or lcd (with the DS screen's grid).
filter = nearest
; The game's pictures and textures drawn again with smooth outlines (menus, icons, faces, scenery).
; Those outlines are guessed: small faces change. Better with resolution_3d above 2.
hd_textures = false
; Smoothed edges of the 3D, on the finished image: off or smaa (the HUD and the texts do not
; change). Not with api = d3d11 or opengl.
post_aa = off
; Graphics API of the window: auto (Direct3D 12 or Vulkan through SDL_GPU, else Direct3D 11 on
; Windows and OpenGL on Linux), d3d11 (Windows only), opengl, or, through SDL_GPU, vulkan and
; d3d12 (Windows only).
; If the chosen one does not open, the game uses the default. Read when the game opens.
api = auto
; What draws the 3D: software (the processor, the reference) or gpu (the graphics card: any 3D
; resolution at nearly no cost for the processor; being tested). gpu needs api = auto, vulkan
; or d3d12; when the card or its driver cannot do it, the processor draws, and the log says why.
renderer = software
; True anti-aliasing with renderer = gpu: the 3D is drawn 2, 3 or 4 times finer in both
; directions and averaged. off, 2, 3 or 4.
supersampling = off
; Scale only by whole multiples, with black bars around (with layout = stacked, side-by-side,
; or second_window).
integer_scale = false
; Vsync: auto, on or off. auto: on a display at about 60 Hz (or 120), each frame is shown in
; step with the screen and the game follows the screen's pace (0.3 % faster than a DS, nobody
; hears it): no judder and no tearing when the picture scrolls; on other displays (75, 144 Hz),
; as off. on: also on those displays (no tearing; a frame now and then is shown twice). off:
; the game keeps the DS's own pace, 59.83 frames/s (the picture may judder or tear while it
; scrolls, mostly in full screen).
vsync = auto
; Presentation frame rate cap: 60 (default, every DS frame) or 30 (every second frame, paced
; cleanly at 30 frames/s while the game, its sound and its controls keep running at full 60 Hz
; DS speed). Useful with frame generation tools (such as Lossless Scaling) to double 30 to
; 60 fps without slowing down gameplay; disables interpolate_3d while active. unlimited: with
; interpolate_3d, as many pictures in between as the PC makes, without vsync, on any display (not
; with second_window); the game keeps its speed, and the PC works as hard as it can.
fps_cap = 60
; The pictures per second, in the top left corner of the game.
show_fps = true
; What the game's text is written in: ds (the DS's pixels) or modern (another
; font, not the game's, at the window's resolution).
text_font = ds
; Camera zoom in the towns: 60 to 120 percent. Less pulls the camera back and shows more of the
; place; 100 is the game's own view. Matches do not change.
camera_zoom = 100
; Theme of the launcher, of the pause menu and of the modern menus: inazuma (dark blue), arcade (orange,
; with the game's letters), victory_dark (dark blue) or victory_light (light).
theme = inazuma
; The game's menus (IE1 and IE2): original (the DS's screens) or modern (the menu, "Players" and "Items"
; on large pages, in the theme; the other screens stay the DS's).
game_menus = original
; The hour and the weather of the outdoor places and of the matches, seen from resolution_3d 2 on; the graphics
; card then draws the 3D when it can, whatever renderer says. sky_time: game (as in the game), clock (your PC's), cycle
; (a day in 24 minutes), evening or night.
sky_time = game
; game (as in the game), changing (another every ten minutes), snow, rain, storm (its lightning is a soft
; flash of light), fog or petals.
sky_weather = game
; With changing: only what the month has (snow in winter, petals in spring).
sky_seasons = false
; The light of the scenes: game (as in the game), soft (soft shadows where things touch) or full (these and, outdoors,
; the sun on the walls). From resolution_3d 2 on, by the graphics card when it can.
lighting = game
; The special techniques mark the pitch: burnt grass, ice, torn turf, for half a minute. Only a picture: the match
; does not change.
ground_marks = false

[audio]
; Volume from 0 to 100 (0 = no sound).
volume = 35
; The music and the sound effects beside each other, from 0 to 100, under the volume above (100: as
; the game plays them). The voices go with the effects; the videos' sound with the music.
music_volume = 100
effects_volume = 100
; No sound at all (the volume stays as it is).
mute = false
; No sound while the game's window is in the background (another window has the focus).
mute_unfocused = false
; How each sound channel goes from one sample to the next: off (the DS: each sample is held,
; the faithful sound), linear or cubic (smoother, softens the hiss of instruments played above
; their recorded pitch; not what the DS does).
interpolation = off
; Native sound (test): the game's music tracks and sound effects are played by the port's own
; sequencer, mixed in high quality (band-limited interpolation), instead of the DS sound
; channels. Voices and the videos' sound stay as they are. native_reverb adds a light room
; reverb to the music.
native_sound = false
native_reverb = false

[game]
; Fast-forward speed: 2 to 10 (times the normal one). If the processor cannot keep up, it stays
; at the most it can reach.
fast_forward_speed = 3
; Rewind: holding the "rewind" shortcut goes back in time. Keeps up to rewind_seconds seconds
; (5 to 120) in memory; costs a little processor and up to about 256 MB of memory.
rewind = true
rewind_seconds = 30
; Match difficulty: normal (the original game), hard or expert (the
; rival team presses, marks, chooses its duels better except in the Japanese IE1, and its stats are
; 10 or 80 % higher, more against a stronger team: at least 90 or 150 % of the stats of yours, except in the
; Japanese IE1); in expert their shots also follow our keeper, and their keeper our best striker.
; Never online (fair play). Shown in the pause menu's Game page.
match_difficulty = normal
; Dialogue text speed: game (as in the game), fast (three letters a frame) or instant (a page at
; once). Also online. Shown in the pause menu's Game page.
text_speed = game
; Playing with the buttons: true (the buttons do what the stylus does, matches included) or false (as on the DS: a
; match is played with the stylus or the mouse). Shown in the pause menu's Controls page.
button_play = false
; How a match is played with the buttons: second (our player is picked by himself and stops with the stick, the
; teammate a pass goes to is shown, L held stops the match to draw the runs) or first (the way of before).
button_style = first
; A train from Inazuma Eleven to Inazuma Eleven 2 and back: an agent on the square of the station,
; once both games are prepared and their stations open (being tested).
station = false
; Android: when the app goes to the background, a savestate of the moment is taken, and the
; next launch goes on from it if the system closed the app meanwhile.
suspend_state = true
; The game's save: a file of the saves/ folder (the launcher picks it in Play).
save = )" NTR_FILE_STEM R"(.sav

; Off in this version: photo mode, the goal replays and their two shortcuts; these settings do nothing.
; Photo mode (the photo_mode shortcut, or the pause menu's Photo page): the game stops, the 3D
; scene can be seen from anywhere and saved as a PNG. size: the photo, 1 to 4 times the 3D
; resolution (x16 at most). Goal replays (the goal_replay shortcut, or the Photo page): the last
; goal of a match again, from replay_seconds (4 to 15) before it, then the match goes on where
; it was; needs game.rewind. replay_offer: a notice offers it for 5 seconds after each goal.
; replay_speed: 100, 50 or 25 (%). Solo only.
[photo]
size = 4
replay_offer = true
replay_seconds = 10
replay_speed = 50

; Touch controls of the phone layout (video.layout = phone): auto (shown on a touch screen
; while no gamepad is connected), on or off; how opaque they are (10 to 100 %) and their size
; (50 to 200 %, 100 = a tenth of the screen's short side per unit); autohide: they fade out
; after that many seconds without a touch and come back at the next one (0 to 60, 0 = never).
[touch]
controls = auto
opacity = 60
size = 100
autohide = 5
haptic = false
left_handed = false

; Mods of the mods/ folder that are on: folder and .zip names, separated by commas. When two
; mods change the same file, the later one wins. The launcher's Mods tab keeps this list.
[mods]
enabled =

; Language of the launcher and of the game's pause menu: en (English), fr (French), it
; (Italian), ja (Japanese), es (Spanish), de (German) or a community language such as pt-BR
; (Brazilian Portuguese), the PC's at the first start; the launcher or the pause menu's Game page sets it. The game's own text does not change (translation mods do that).
[ui]
language = en
; A notice in the corner of the screen when an achievement is unlocked (the list is in the
; pause menu and in the launcher's Achievements tab).
achievement_popups = true
; A card with the match's statistics after the final whistle (goals, possession, shots...);
; the pause menu shows them too during a match.
match_stats = false
; Speedrun timer (Solo only): in-game time in a corner of the screen, splits at each chapter and
; each match won, a personal best in speedrun/<game>.json (and .lss for LiveSplit). Corner:
; top_left, top_right, bottom_left or bottom_right. L + R + Select held for one second starts a
; new run.
speedrun_timer = false
speedrun_corner = top_left
; Button icons of the pause menu: auto (those of the device used last: the keyboard, or the
; controller pressed last, Xbox, PlayStation or Nintendo), xbox, playstation, nintendo or
; keyboard. The same choice as the launcher's Settings -> Controls, which writes it here.
; Discord Rich Presence (your profile shows that you are playing, with the chapter and the
; team level) is always on: it only works with the Discord app open on this PC, nothing goes
; online. Older files' discord_presence is no longer read.
button_icons = auto

; Accessibility (the pause menu's page of that name). color_filter: off, protanopia, deuteranopia or
; tritanopia: recolours the finished picture so that the colours that colour vision mixes up
; are easier to tell apart (daltonization; greys, black and white do not change);
; color_strength: how much, 0 to 100 %. ui_scale: size of the pause menu and of the notices,
; 75 to 200 %. high_contrast: pause menu on a plain black frame, brighter text, thicker
; outline; on phones, white touch symbols and stronger outlines. reduce_flashes: softens the sudden white flashes of the whole screen (super
; techniques): the brightness rises a little at a time instead. hold_toggles: the keys held for
; fast forward and auto A switch them on and off with a press instead.
[accessibility]
color_filter = off
color_strength = 100
ui_scale = 100
high_contrast = false
match_markers = false
reduce_flashes = false
hold_toggles = false

; Keyboard: keys separated by commas; leave empty to turn off. With by_position = true, a key
; is named after its place on a US (QWERTY) keyboard, whatever the layout: W A S D here are the
; keys Z Q S D of a French (AZERTY) keyboard, and the pause menu and the launcher show them so.
; Names: https://wiki.libsdl.org/SDL3/SDL_Scancode without "SDL_SCANCODE_" (A to Z, 0 to 9,
; Return, Escape, Backspace, Tab, Space, Up, Left Shift, F1...). With by_position = false, the
; names are the ones the layout prints (SDL key names), as in older files.
; DS buttons: A B X Y L R START SELECT UP DOWN LEFT RIGHT.
; Shortcuts: menu (pause, with the settings), fast_forward (hold) and fast_forward_toggle
; (fast forward), turbo (hold) and turbo_toggle (automatic A), screenshot, debug_dump (state
; in the session log, in logs), fullscreen, save_state and load_state (quick save in the chosen
; slot) and state_slot_prev / state_slot_next (pick the slot, 1 to 6), rewind (hold: back in
; time), pause (pauses and resumes, without a menu; twice quickly freezes the image without
; darkening it), swap_screens (the two screens trade places), touch (hold: the stylus touches the
; bottom screen at the gamepad's cursor) and touch_tap (a short touch there). Screenshots go to
; the screenshots folder, as PNG. Online only (IE1): online_players (hold: the players here),
; online_chat (the chat line) and online_friends (the online menu on the friends); they may use
; the keys of fast_forward and turbo, which do nothing online. On a gamepad without an
; online_chat button, a short press of online_players opens the chat. Off in this version: photo_mode (photo mode)
; and goal_replay (the last goal again, see [photo]).
[keyboard]
by_position = true
A = V, J
B = C, K
X = X, I
Y = Z, U
L = Q, Space
R = E, O
START = Return
SELECT = Left Shift, Right Shift, Backspace
UP = W, Up
DOWN = S, Down
LEFT = A, Left
RIGHT = D, Right
menu = Escape
fast_forward = Tab
fast_forward_toggle = F2
turbo = F
turbo_toggle = F3
screenshot = F12
debug_dump = F8
fullscreen = F11
save_state = F5
load_state = F9
state_slot_prev = F6
state_slot_next = F7
rewind = R
pause = P
swap_screens = F4
touch =
touch_tap =
online_players = Tab
online_chat = T
online_friends = F
photo_mode = F10
goal_replay = G

; Gamepad: the same buttons and shortcuts. Buttons by position: south, east, west, north
; (DS A = east, as on a Nintendo controller). by_label = true: while A, B, X and Y have not been changed, they follow the
; letters printed on the gamepad (on an Xbox one A = south; on a PlayStation one, cross for A, circle for B); also back, start, guide, leftshoulder,
; rightshoulder, leftstick, rightstick, dpup, dpdown, dpleft, dpright.
; Axes: leftx, lefty, rightx, righty with + or - (lefty- = stick up), and lefttrigger,
; righttrigger.
; Stylus: cursor_stick (right, left or off) moves a cursor over the bottom screen; touch (hold)
; puts the stylus down at the cursor (moving it meanwhile drags), touch_tap taps there.
; cursor_speed: 1 to 10; cursor_acceleration: slower near the middle of the stick, faster when
; it stays pushed all the way.
; rumble: off, light, medium or strong: short vibrations in the matches (a trial, NTR_TRIALS=1).
[gamepad]
by_label = true
A = east
B = south
X = north
Y = west
L = leftshoulder
R = rightshoulder
START = start
SELECT = back
UP = dpup, lefty-
DOWN = dpdown, lefty+
LEFT = dpleft, leftx-
RIGHT = dpright, leftx+
menu = guide
fast_forward = righttrigger
fast_forward_toggle =
turbo =
turbo_toggle =
screenshot =
debug_dump =
fullscreen =
save_state =
load_state =
state_slot_prev =
state_slot_next =
rewind = lefttrigger
pause =
swap_screens =
touch = leftstick
touch_tap = rightstick
online_players = lefttrigger
online_chat =
online_friends = righttrigger
photo_mode =
goal_replay =
cursor_stick = right
cursor_speed = 4
cursor_acceleration = true
rumble = off

; Mod options (Settings -> Mods), one per line: "<mod folder> / <option> = <choice>".
[mod_settings]
)";

// The same settings with French comments. Keys, values and order must match kDefaultConfig
// (tools/tests/test_config_fr.py).
const char kDefaultConfigFr[] = R"(; Réglages du port de )" NTR_GAME_TITLE R"(.
; Créé au premier lancement. Supprimez ce fichier pour revenir aux réglages par défaut.
; Les variables NTR_SCALE, NTR_3D_SCALE et NTR_MUTE, quand elles existent, passent avant.

[video]
; Écrit par le jeu : les valeurs de départ de ce fichier. Un fichier plus ancien passe une fois aux nouvelles.
defaults_from = 2
; Écran large : auto, 16:10, 16:9, 21:9 ou off. auto choisit d'après la forme de l'écran où
; est la fenêtre (sa largeur divisée par sa hauteur) : 2,05 ou plus large (21:9) donne 21:9,
; de 1,68 à 2,05 (16:9) donne 16:9, de 1,50 à 1,68 (16:10, 3:2) donne 16:10, plus étroit
; (4:3, 5:4) donne off ; choisi à nouveau quand la fenêtre passe sur un autre écran ou que
; l'écran change de mode. Activé, un écran est en grand dans une fenêtre 16:10, 16:9 ou 21:9,
; l'autre en petit par-dessus (incrustation), et la 3D est élargie à la fenêtre : elle en
; montre plus à gauche et à droite, et l'écran tactile prend le stylet sur toute sa largeur.
; La 2D (menus, textes) reste en 4:3 au milieu. Expérimental : ce que le jeu ne dessine pas
; à côté de sa vue 4:3 manque sur les côtés. La souris déplace le petit écran (bouton droit,
; ou gauche sur l'écran du haut) et le redimensionne (molette dessus) ; un double-clic dessus
; le remet à sa place et à sa taille de base. Anciens fichiers : layout = wide ou ultrawide
; est lu comme 16:9 ou 21:9 (quel que soit leur widescreen = true ou false).
widescreen = auto
; Disposition des écrans, quand l'écran large est désactivé (ou qu'auto choisit off) :
;   hybrid : fenêtre 16:9 (taille d'après la hauteur de l'écran), les deux écrans en colonne
;     d'un côté et celui du bas agrandi à côté ;
;   stacked : les deux écrans l'un sur l'autre, comme sur la DS, bandes noires autour ;
;   side-by-side : les deux écrans côte à côte ;
;   single : un seul écran (celui du bas, ou celui du haut avec swap_screens), toute fenêtre ;
;   phone : pour les écrans tactiles (par défaut sur Android), les écrans comme le dit
;     phone_screens, avec les commandes tactiles de [touch] ; l'écran large ne s'applique pas.
; Anciens fichiers : wide_layout = true est lu comme hybrid, false comme stacked.
layout = hybrid
; Dans la disposition phone : auto (l'un sur l'autre quand l'écran est droit, côte à côte
; quand il est tenu en largeur), stacked ou side-by-side. Le bouton de disposition des
; commandes tactiles bascule.
phone_screens = auto
; En hybrid, le côté des deux petits écrans : left (gauche) ou right (droite, l'écran agrandi
; à gauche).
wide_side = left
; En écran large, place du petit écran : top-left, top-center, top-right, middle-left,
; middle-right, bottom-left, bottom-center, bottom-right, ou custom (à pip_x, pip_y : son coin
; en haut à gauche, en pourcentage de la largeur et de la hauteur de la fenêtre).
pip_spot = bottom-right
pip_x = 70
pip_y = 65
; Hauteur du petit écran, en pourcentage de la hauteur de la fenêtre (10 à 60).
pip_size = 30
; Inverser les deux écrans : celui du haut en grand (écran large, single) ou agrandi
; (hybrid), celui du bas en premier (stacked, side-by-side), ou celui du haut dans la fenêtre
; principale et celui du bas dans la deuxième fenêtre (second_window). Le raccourci
; "swap_screens" bascule.
swap_screens = false
; Ouvre l'écran du haut (ou celui du bas avec swap_screens) dans une deuxième fenêtre
; indépendante, à poser sur un autre moniteur. La fenêtre principale montre l'autre écran en
; grand (et en écran large s'il est activé, sans petit écran par-dessus). Fermer la deuxième
; fenêtre revient à une seule fenêtre. Ne s'applique pas dans la disposition phone.
second_window = false
; Taille de la fenêtre, en multiples de 256x384 (seulement avec layout = stacked ou side-by-side).
window_scale = 2
; Résolution interne de la 3D : 1 (celle de la DS) à 8, ou auto (la plus haute que le
; processeur tient à pleine vitesse, choisie pendant la partie). Au-dessus de 4, il
; faut un processeur à plusieurs cœurs.
resolution_3d = 2
; Images intermédiaires : la 3D bouge à chaque rafraîchissement de l'écran au lieu de 30 fois par
; seconde (60, 75, 120, 144 Hz... ; au-dessus de 60 Hz, pas avec vsync = off ni second_window).
; Seulement avec resolution_3d au-dessus de 1 ; l'image arrive en moyenne 8 à 17 millièmes de
; seconde plus tard. Si le PC ne suit pas, il y en a moins, ou aucune, pendant un moment.
interpolate_3d = false
; Textures de la 3D lissées (filtre bilinéaire ; la DS ne filtre pas). Seulement avec
; resolution_3d au-dessus de 1.
smooth_textures = false
; Les fondus lents du jeu par petits crans au lieu des 16 de la DS (false : comme sur la DS).
smooth_fades = true
; Ouvrir en plein écran (le raccourci "fullscreen" bascule).
fullscreen = true
; Agrandissement de l'image : nearest (les pixels de la DS) ou lcd (avec la grille de l'écran DS).
filter = nearest
; Les images et les textures du jeu redessinées avec des contours lisses (menus, icônes, visages,
; décor). Ces contours sont approximatifs : les petits visages changent. Mieux avec resolution_3d au-dessus de 2.
hd_textures = false
; Contours de la 3D lissés, sur l'image finie : off (désactivé) ou smaa (le HUD et les textes ne
; changent pas). Pas avec api = d3d11 ou opengl.
post_aa = off
; API graphique de la fenêtre : auto (Direct3D 12 ou Vulkan par SDL_GPU, sinon Direct3D 11
; sous Windows et OpenGL sous Linux), d3d11 (Windows seulement), opengl, ou, par SDL_GPU,
; vulkan et d3d12 (Windows seulement). Si celle choisie ne s'ouvre pas, le jeu prend celle par défaut.
; Pris en compte à l'ouverture du jeu.
api = auto
; Ce qui dessine la 3D : software (le processeur, la référence) ou gpu (la carte graphique :
; n'importe quelle résolution 3D presque sans coût pour le processeur ; en test). gpu demande
; api = auto, vulkan ou d3d12 ; si la carte ou son pilote n'y arrive pas, le processeur dessine
; et le journal dit pourquoi.
renderer = software
; Vrai anticrénelage avec renderer = gpu : la 3D est dessinée 2, 3 ou 4 fois plus fine dans les
; deux sens, puis moyennée. off (désactivé), 2, 3 ou 4.
supersampling = off
; Agrandir seulement en multiples entiers, avec des bandes noires autour (avec
; layout = stacked, side-by-side ou second_window).
integer_scale = false
; Synchronisation verticale : auto, on ou off. auto : sur un écran à environ 60 Hz (ou 120),
; chaque image est montrée au rythme de l'écran et le jeu suit ce rythme (0,3 % plus vite
; qu'une DS, inaudible) : ni saccades ni déchirures quand l'image défile ; sur les autres
; écrans (75, 144 Hz), comme off. on : aussi sur ces écrans (pas de déchirure ; de temps en
; temps une image montrée deux fois). off : le jeu garde le rythme propre de la DS,
; 59,83 images/s (l'image peut saccader ou se déchirer en défilant, surtout en plein écran).
vsync = auto
; Limite d'images affichées par seconde : 60 (par défaut, chaque image de la DS) ou 30 (une
; image sur deux, au rythme régulier de 30 images/s tandis que le jeu, le son et les commandes
; restent à la vitesse complète de 60 Hz de la DS). Utile avec les outils de génération d'images
; (comme Lossless Scaling) pour doubler de 30 à 60 i/s sans ralentir le jeu ; désactive
; interpolate_3d tant qu'elle est active. unlimited : avec interpolate_3d, autant d'images
; intermédiaires que le PC en fait, sans vsync, sur n'importe quel écran (pas avec
; second_window) ; le jeu garde sa vitesse, et le PC travaille autant qu'il peut.
fps_cap = 60
; Les images par seconde, dans le coin en haut à gauche du jeu.
show_fps = true
; L'écriture du jeu : ds (les pixels de la DS) ou modern (une autre
; police, qui n'est pas celle du jeu, à la résolution de la fenêtre).
text_font = ds
; Zoom de la caméra en ville : de 60 à 120 pour cent. Moins recule la caméra et montre plus du
; lieu ; 100 est la vue du jeu. Les matchs ne changent pas.
camera_zoom = 100
; Thème du launcher, du menu Pause et des menus modernes : inazuma (bleu sombre), arcade (orange, avec
; les lettres du jeu), victory_dark (bleu nuit) ou victory_light (clair).
theme = inazuma
; Les menus du jeu (IE1 et IE2) : original (les écrans de la DS) ou modern (le menu, « Joueurs » et « Objets »
; sur de grandes pages, dans le thème ; les autres écrans restent ceux de la DS).
game_menus = original
; L'heure et la météo des lieux en plein air et des matchs, visibles à partir de resolution_3d 2 ; la carte
; graphique dessine alors la 3D si elle le peut, quoi que dise renderer. sky_time : game (comme dans le jeu), clock (l'heure du PC), cycle
; (une journée en 24 minutes), evening (soir) ou night (nuit).
sky_time = game
; game (comme dans le jeu), changing (une autre toutes les dix minutes), snow (neige), rain (pluie), storm
; (orage ; ses éclairs sont une lumière douce), fog (brume) ou petals (pétales).
sky_weather = game
; Avec changing : seulement ce que le mois permet (neige en hiver, pétales au printemps).
sky_seasons = false
; La lumière des scènes : game (comme dans le jeu), soft (ombres douces là où les choses se touchent) ou full (avec, dehors,
; le soleil sur les murs). À partir de resolution_3d 2, par la carte graphique si elle le peut.
lighting = game
; Les techniques spéciales marquent le terrain : herbe brûlée, glace, terre arrachée, pendant une demi-minute.
; Seulement une image : le match ne change pas.
ground_marks = false

[audio]
; Volume de 0 à 100 (0 = sans son).
volume = 35
; La musique et les effets sonores l'un par rapport à l'autre, de 0 à 100, sous le volume ci-dessus
; (100 : comme dans le jeu). Les voix vont avec les effets ; le son des vidéos, avec la musique.
music_volume = 100
effects_volume = 100
; Couper le son (le volume reste tel qu'il est).
mute = false
; Couper le son quand la fenêtre du jeu est en arrière-plan (une autre fenêtre est active).
mute_unfocused = false
; Passage d'un échantillon au suivant sur chaque canal : off (la DS : chaque échantillon est
; tenu, le son fidèle), linear ou cubic (plus doux, adoucit le souffle des instruments joués
; plus haut que leur enregistrement ; la DS ne le fait pas).
interpolation = off
; Son natif (essai) : les musiques et les bruitages du jeu sont joués par le séquenceur du
; portage, mixés en haute qualité (interpolation à bande limitée), au lieu des canaux son de la
; DS. Les voix et le son des vidéos restent tels quels. native_reverb ajoute une légère
; réverbération à la musique.
native_sound = false
native_reverb = false

[game]
; Vitesse de l'avance rapide : 2 à 10 (fois la normale). Si le processeur ne suit pas, elle
; reste au maximum qu'il peut atteindre.
fast_forward_speed = 3
; Retour en arrière : maintenir le raccourci "rewind" remonte le temps. Garde jusqu'à
; rewind_seconds secondes (5 à 120) en mémoire ; coûte un peu de processeur et jusqu'à
; 256 Mo de mémoire environ.
rewind = true
rewind_seconds = 30
; Difficulté des matchs : normal (le jeu d'origine), hard (difficile) ou expert (l'équipe adverse
; presse, marque, choisit mieux ses actions dans les duels sauf dans IE1 japonais, et ses stats sont
; 10 ou 80 % plus hautes, davantage contre une équipe plus forte : au moins 90 ou 150 % des
; stats de la tienne, sauf dans IE1 japonais) ; en expert, leurs tirs suivent aussi notre gardien, et leur
; gardien notre meilleur tireur. Jamais en ligne (fair-play). Dans la page Jeu du menu pause.
match_difficulty = normal
; Vitesse du texte des dialogues : game (comme dans le jeu), fast (rapide, trois lettres par image)
; ou instant (une page d'un coup). Aussi en ligne. Dans la page Jeu du menu pause.
text_speed = game
; Jouer avec les boutons : true (les boutons font ce que fait le stylet, matchs compris) ou false (comme sur
; DS : un match se joue au stylet ou à la souris). Dans la page Commandes du menu pause.
button_play = false
; Comment un match se joue avec les boutons : second (notre joueur est choisi tout seul et s'arrête avec le stick, le
; coéquipier qui recevra la passe est montré, L tenu arrête le match pour tracer les courses) ou first (comme avant).
button_style = first
; Un train entre Inazuma Eleven et Inazuma Eleven 2 : un agent sur la place de la gare, quand les deux
; jeux sont préparés et leurs gares ouvertes (à l'essai).
station = false
; Android : quand l'appli passe en arrière-plan, une sauvegarde rapide du moment est faite, et
; le lancement suivant reprend à partir d'elle si le système a fermé l'appli entre-temps.
suspend_state = true
; La sauvegarde du jeu : un fichier du dossier saves/ (le launcher le choisit dans Jouer).
save = )" NTR_FILE_STEM R"(.sav

; Éteints dans cette version : le mode photo, le ralenti des buts et leurs deux raccourcis ; ces réglages ne font rien.
; Mode photo (raccourci photo_mode, ou la page Photo du menu pause) : le jeu s'arrête, on voit la
; scène 3D de n'importe où et on l'enregistre en PNG. size : la photo, 1 à 4 fois la résolution
; 3D (x16 au plus). Ralenti des buts (raccourci goal_replay, ou la page Photo) : le dernier but
; d'un match revu depuis replay_seconds (4 à 15) secondes avant, puis le match reprend où il en
; était ; demande game.rewind. replay_offer : une notice le propose 5 secondes après chaque but.
; replay_speed : 100, 50 ou 25 (%). En solo seulement.
[photo]
size = 4
replay_offer = true
replay_seconds = 10
replay_speed = 50

; Commandes tactiles de la disposition phone (video.layout = phone) : auto (affichées sur un
; écran tactile tant qu'aucune manette n'est branchée), on ou off ; leur opacité (10 à 100 %)
; et leur taille (50 à 200 %, 100 = un dixième du petit côté de l'écran par unité) ; autohide :
; elles s'effacent après ce nombre de secondes sans toucher l'écran et reviennent au toucher
; suivant (0 à 60, 0 = jamais).
[touch]
controls = auto
opacity = 60
size = 100
autohide = 5
haptic = false
left_handed = false

; Mods du dossier mods/ activés : les noms des dossiers et des .zip, séparés par des virgules.
; Quand deux mods changent le même fichier, celui qui vient après l'emporte. L'onglet Mods du
; launcher tient cette liste.
[mods]
enabled =

; Langue du launcher et du menu pause du jeu : en (anglais), fr (français), it (italien), ja
; (japonais), es (espagnol), de (allemand) ou une langue de la communauté comme pt-BR (portugais
; du Brésil), celle du PC au premier lancement ; le launcher ou la page Jeu du menu pause la règle. Le texte du jeu ne change pas (pour cela, il y a les mods de traduction).
[ui]
language = en
; Notification dans le coin de l'écran quand un succès est débloqué (la liste est dans le menu
; pause et dans l'onglet Succès du launcher).
achievement_popups = true
; Une carte avec les statistiques du match après le coup de sifflet final (buts, possession,
; tirs…) ; le menu pause les montre aussi pendant un match.
match_stats = false
; Chrono de speedrun (Solo seulement) : temps de jeu dans un coin de l'écran, temps intermédiaires
; à chaque chapitre et à chaque match gagné, record personnel dans speedrun/<jeu>.json (et .lss
; pour LiveSplit). Coin : top_left, top_right, bottom_left ou bottom_right. L + R + Select
; maintenus une seconde lancent une nouvelle course.
speedrun_timer = false
speedrun_corner = top_left
; Icônes des boutons du menu pause : auto (celles de l'appareil utilisé en dernier : le clavier,
; ou la dernière manette appuyée, Xbox, PlayStation ou Nintendo), xbox, playstation, nintendo
; ou keyboard (clavier). Le même choix que dans Paramètres -> Commandes du launcher, qui l'écrit
; ici. La présence Discord (votre profil montre que vous jouez, avec le chapitre et le niveau
; de l'équipe) est toujours active : elle ne marche qu'avec l'application Discord ouverte sur
; ce PC, rien ne part sur Internet. Le discord_presence des anciens fichiers n'est plus lu.
button_icons = auto

; Accessibilité (la page de ce nom du menu pause). color_filter : off, protanopia, deuteranopia ou
; tritanopia (protanopie, deutéranopie, tritanopie) : recolore l'image finale pour que les
; couleurs que cette vision confond se distinguent mieux (gris, noir et blanc inchangés) ;
; color_strength : l'intensité, de 0 à 100 %. ui_scale : taille du menu pause et des
; notifications, de 75 à 200 %. high_contrast : menu pause sur un cadre noir uni, texte plus
; clair, contour plus épais ; sur téléphone, symboles tactiles blancs et contours marqués. reduce_flashes : adoucit les éclairs blancs de tout l'écran
; (supertechniques) : la luminosité monte peu à peu. hold_toggles : les touches maintenues de
; l'avance rapide et du A automatique s'activent et se coupent d'un appui.
[accessibility]
color_filter = off
color_strength = 100
ui_scale = 100
high_contrast = false
match_markers = false
reduce_flashes = false
hold_toggles = false

; Clavier : touches séparées par des virgules ; laisser vide pour désactiver. Avec
; by_position = true, une touche porte le nom de sa place sur un clavier américain (QWERTY),
; quelle que soit la disposition : W A S D ici sont les touches Z Q S D d'un clavier français
; (AZERTY), et le menu pause et le launcher les affichent ainsi. Noms :
; https://wiki.libsdl.org/SDL3/SDL_Scancode sans le "SDL_SCANCODE_" (A à Z, 0 à 9, Return,
; Escape, Backspace, Tab, Space, Up, Left Shift, F1...). Avec by_position = false, ce sont les
; noms imprimés par la disposition (noms de touches de SDL), comme dans les anciens fichiers.
; Boutons de la DS : A B X Y L R START SELECT UP DOWN LEFT RIGHT.
; Raccourcis : menu (pause, avec les réglages), fast_forward (maintenir) et fast_forward_toggle
; (avance rapide), turbo (maintenir) et turbo_toggle (A automatique), screenshot, debug_dump
; (état dans le journal de la session, dans logs), fullscreen, save_state et load_state
; (sauvegarde rapide dans l'emplacement choisi) et state_slot_prev / state_slot_next
; (choisissent l'emplacement, de 1 à 6), rewind (maintenir : retour en arrière), pause (met en
; pause et reprend, sans menu ; deux fois vite fige l'image sans l'assombrir), swap_screens
; (les deux écrans échangent leur place), touch (maintenir : le stylet touche l'écran du bas au
; curseur de la manette) et touch_tap (une touche brève à cet endroit). Les captures
; (screenshot) vont dans le dossier screenshots, en PNG. En ligne seulement (IE1) :
; online_players (maintenir : les joueurs ici), online_chat (la ligne du chat) et online_friends
; (le menu en ligne sur les amis) ; ils peuvent prendre les touches de fast_forward et de turbo,
; qui ne font rien en ligne. Sur une manette sans bouton online_chat, un appui court sur
; online_players ouvre le chat. Éteints dans cette version : photo_mode (mode photo) et goal_replay (revoir
; le dernier but, voir [photo]).
[keyboard]
by_position = true
A = V, J
B = C, K
X = X, I
Y = Z, U
L = Q, Space
R = E, O
START = Return
SELECT = Left Shift, Right Shift, Backspace
UP = W, Up
DOWN = S, Down
LEFT = A, Left
RIGHT = D, Right
menu = Escape
fast_forward = Tab
fast_forward_toggle = F2
turbo = F
turbo_toggle = F3
screenshot = F12
debug_dump = F8
fullscreen = F11
save_state = F5
load_state = F9
state_slot_prev = F6
state_slot_next = F7
rewind = R
pause = P
swap_screens = F4
touch =
touch_tap =
online_players = Tab
online_chat = T
online_friends = F
photo_mode = F10
goal_replay = G

; Manette : les mêmes boutons et raccourcis. Boutons par leur position : south, east, west,
; north (A de la DS = east, comme sur une manette Nintendo). by_label = true : tant que A, B, X et Y n'ont pas été
; changés, ils suivent les lettres de la manette (Xbox : A = south ; PlayStation : croix pour A, rond pour B) ; aussi back, start, guide,
; leftshoulder, rightshoulder, leftstick, rightstick, dpup, dpdown, dpleft, dpright.
; Axes : leftx, lefty, rightx, righty avec + ou - (lefty- = stick vers le haut), et
; lefttrigger, righttrigger.
; Stylet : cursor_stick (right, left ou off) déplace un curseur sur l'écran du bas ; touch
; (maintenir) pose le stylet au curseur (le déplacer pendant ce temps fait glisser), touch_tap
; touche brièvement à cet endroit. cursor_speed : 1 à 10 ; cursor_acceleration : plus lent près
; du centre du stick, plus rapide quand il reste poussé à fond.
; rumble : off, light, medium ou strong : courtes vibrations dans les matchs (un essai, NTR_TRIALS=1).
[gamepad]
by_label = true
A = east
B = south
X = north
Y = west
L = leftshoulder
R = rightshoulder
START = start
SELECT = back
UP = dpup, lefty-
DOWN = dpdown, lefty+
LEFT = dpleft, leftx-
RIGHT = dpright, leftx+
menu = guide
fast_forward = righttrigger
fast_forward_toggle =
turbo =
turbo_toggle =
screenshot =
debug_dump =
fullscreen =
save_state =
load_state =
state_slot_prev =
state_slot_next =
rewind = lefttrigger
pause =
swap_screens =
touch = leftstick
touch_tap = rightstick
online_players = lefttrigger
online_chat =
online_friends = righttrigger
photo_mode =
goal_replay =
cursor_stick = right
cursor_speed = 4
cursor_acceleration = true
rumble = off

; Options des mods (Réglages → Mods), une par ligne : "<dossier du mod> / <option> = <choix>".
[mod_settings]
)";

// Written with the comments in the language of the version's interface (its cartridge's
// language, ui_language of dumps.json): French or English.
bool french_comments() {
    const char* language = game_version().ui_language;
    return language[0] == 'f' && language[1] == 'r';
}

bool g_mobile_phone_layout =
#ifdef __ANDROID__
    true;
#else
    false;
#endif
bool g_mobile_suspend_state = true;

// A default text for the version being played: its title in the first line, its own save
// file (ie2firestorm.sav, ie2blizzard.sav), so that the versions never share a save. The
// interface language is the PC's at the first start, else English (the owner's choice, 2026-12-24; host.cpp, the launcher).
std::string for_version(const char* text) {
    std::string out = text;
    const GameVersion& v = game_version();
    auto replace = [&out](const std::string& from, const std::string& to) {
        const size_t at = out.find(from);
        if (at != std::string::npos) out.replace(at, from.size(), to);
    };
    replace(NTR_GAME_TITLE, v.title);
    replace("save = " NTR_FILE_STEM ".sav", std::string("save = ") + v.stem + ".sav");
    if (g_mobile_phone_layout) {
        // Phones (roadmap 2.7.e, decision 0010): the phone layout, and the 3D at the DS's own
        // size, which keeps 60 frames/s and the battery on every phone (the menu offers more).
        replace("\nlayout = hybrid\n", "\nlayout = phone\n");
        replace("\nresolution_3d = 2\n", "\nresolution_3d = 1\n");
    }
    if (!g_mobile_suspend_state) {
        replace("\nsuspend_state = true\n", "\nsuspend_state = false\n");
    }
    return out;
}

const char* default_text() { return french_comments() ? kDefaultConfigFr : kDefaultConfig; }

bool is_blank(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

std::string strip(const std::string& text) {
    size_t first = 0, last = text.size();
    while (first < last && is_blank(text[first])) ++first;
    while (last > first && is_blank(text[last - 1])) --last;
    return text.substr(first, last - first);
}

std::string to_lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool is_comment(const std::string& line) { return line.empty() || line[0] == ';' || line[0] == '#'; }

bool is_section(const std::string& line) { return !line.empty() && line.front() == '[' && line.back() == ']'; }

std::string section_name(const std::string& line) { return to_lower(strip(line.substr(1, line.size() - 2))); }

std::string entry_key(const std::string& section, const std::string& key) { return to_lower(section) + "." + to_lower(key); }

// Reads INI lines into `out`. Entries from the player's file remember their line number;
// the built-in defaults use 0.
void read_ini(std::istream& in, bool from_file, Config& out) {
    std::string raw, section;
    for (int number = 1; std::getline(in, raw); ++number) {
        // A UTF-8 byte order mark (Notepad, some editors) would hide the first section's name.
        if (number == 1 && raw.rfind("\xEF\xBB\xBF", 0) == 0) raw.erase(0, 3);
        const std::string line = strip(raw);
        if (is_comment(line)) continue;
        if (is_section(line)) {
            section = section_name(line);
            continue;
        }
        const size_t equals = line.find('=');
        if (equals == std::string::npos) {
            NTR_LOG("[config] %s:%d: expected \"key = value\"\n", out.path.c_str(), number);
            continue;
        }
        Config::Entry& entry = out.entries[section + "." + to_lower(strip(line.substr(0, equals)))];
        entry.value = strip(line.substr(equals + 1));
        entry.line = from_file ? number : 0;
    }
}

// The built-in defaults of the version being played (read once per version).
const Config& defaults() {
    static std::map<const GameVersion*, Config> built_in;
    auto [it, added] = built_in.try_emplace(&game_version());
    if (added) {
        std::istringstream text(for_version(kDefaultConfig));
        read_ini(text, false, it->second);
    }
    return it->second;
}

bool starts_with(const std::string& text, const char* prefix) { return text.rfind(prefix, 0) == 0; }

bool parse_int_strict(const std::string& raw, int& out) {
    const std::string text = strip(raw);
    if (text.empty()) return false;
    const char* begin = text.data();
    const char* const end = begin + text.size();
    if (*begin == '+') {
        ++begin;
        if (begin == end || *begin == '-' || *begin == '+') return false;
    }
    int value = 0;
    const auto [ptr, ec] = std::from_chars(begin, end, value, 10);
    if (ec != std::errc() || ptr != end) return false;
    out = value;
    return true;
}

}  // namespace

// Files from before video.widescreen = off|16:9|21:9: the wide (16:9) and ultrawide (21:9)
// layouts, with widescreen = true or false for their 3D. The layout now gives the window
// both shapes at once: layout = wide or ultrawide becomes widescreen = 16:9 or 21:9 (and the
// layout the default, hybrid); a true or false left over becomes 16:9 or 21:9 under those
// layouts, off under the others (where it did nothing).
namespace {

void migrate_widescreen(Config& config) {
    Config::Entry& layout = config.entries["video.layout"];
    const std::string shape = to_lower(layout.value);
    const char* wide = shape == "wide" ? "16:9" : shape == "ultrawide" ? "21:9" : nullptr;
    Config::Entry& widescreen = config.entries["video.widescreen"];
    const std::string v = to_lower(widescreen.value);
    if (wide) {
        layout.value = "hybrid";
        if (v != "16:10" && v != "16:9" && v != "21:9") widescreen.value = wide;
        if (widescreen.line == 0) widescreen.line = layout.line;
    } else if (v == "true" || v == "false" || v == "1" || v == "0" || v == "yes" || v == "no") {
        widescreen.value = "off";
    }
}

// Display choices taken away: an older file, or a launcher that still writes them, gets the nearest one left, without a word.
void migrate_display(Config& config) {
    Config::Entry& edges = config.entries["video.post_aa"];
    if (to_lower(edges.value) == "fxaa") edges.value = "smaa";
    Config::Entry& size = config.entries["video.resolution_3d"];
    Config::Entry& font = config.entries["video.text_font"];
    // Our own interface: "new" was written in every file while it was the start, chosen or not. The size of the 3D that
    // came with it is not a choice either: the text looks rough there.
    const auto screens = config.entries.find("video.interface"), filter = config.entries.find("video.filter");
    if (screens != config.entries.end() && to_lower(screens->second.value) == "new") {
        const bool plain = to_lower(config.entries["video.layout"].value) == "phone" ||
                           (filter != config.entries.end() && to_lower(filter->second.value) == "lcd");
        if (!plain && size.value == "2") size.value = "auto";
    }
    if (size.value == "9" || size.value == "10") size.value = "8";
    // "sharp", then "game_hd", were written in every file while each was the start, chosen or not (a choice is now
    // "modern"): both follow the start, the DS's letters. So does "traced", a choice taken away: the owner found that it
    // bends the game's letters.
    if (const std::string v = to_lower(font.value); v == "sharp" || v == "game_hd" || v == "traced") font.value = "ds";
    // The theme was also the choice of the menus: "original" was the DS's, the two others ours.
    Config::Entry &theme = config.entries["video.theme"], &menus = config.entries["video.game_menus"];
    if (const std::string v = to_lower(theme.value); v == "orange" || v == "white") {
        theme.value = v == "orange" ? "arcade" : "victory_light";
        if (menus.line == 0) menus.value = "modern", menus.line = theme.line;
    } else if (v == "flame" || v == "snow") {  // their names for one evening
        theme.value = v == "flame" ? "arcade" : "victory_light";
    } else if (v != "arcade" && v != "victory_dark" && v != "victory_light") {
        theme.value = "inazuma";
    }
    // Taken out of the menus (the owner's choice, 2026-12-24): our own interface and the choice of the pause menu. The
    // code reads a missing entry as the DS's own, and NTR_INTERFACE still turns the interface on.
    for (const char* gone : {"video.interface", "video.native_screens", "video.upscaler", "ui.pause_menu"})
        config.entries.erase(gone);
}

// The defaults changed on 2026-12-26 (the owner's choice), and every older file holds the ones before, chosen or not: what is
// still at an old default follows, once (video.defaults_from, which config_save writes).
void migrate_defaults(Config& config) {
    if (config.entries["video.defaults_from"].line != 0) return;
    const auto moved = [&](const char* key, const char* from, const char* to) {
        if (Config::Entry& e = config.entries[key]; to_lower(e.value) == from) e.value = to;
    };
    if (to_lower(config.entries["video.layout"].value) != "phone") moved("video.resolution_3d", "auto", "2");
    moved("video.show_fps", "false", "true");
    moved("game.fast_forward_speed", "4", "3");
}

// Choices hidden for now, their code kept (the owner's choice, 2026-12-26): a file that has one on must not leave it on, as no menu
// could turn it off. NTR_TRIALS=1 leaves them to the file (tests, and our own trials).
void hide_trials(Config& config) {
    if (const char* trials = std::getenv("NTR_TRIALS"); trials && *trials == '1') return;
    // "Smooth" (a picture at each refresh) is gone from the menus: Unlimited is the nearest.
    if (config.get_bool("video", "interpolate_3d") && config.get("video", "fps_cap") == "60")
        config.entries["video.fps_cap"].value = "unlimited";
    static const char* const kHidden[][2] = {{"game.button_play", "false"}, {"ui.match_stats", "false"}, {"ui.speedrun_timer", "false"},
                                             {"video.ground_marks", "false"}, {"video.lighting", "game"}, {"touch.haptic", "false"},
                                             {"touch.left_handed", "false"}, {"gamepad.rumble", "off"}};
    for (const auto& [key, off] : kHidden) config.entries[key].value = off;
    static const char* const kHiddenSky[][2] = {{"video.sky_time", "dawn"}, {"video.sky_weather", "blizzard"}, {"video.sky_weather", "leaves"},
                                                {"video.sky_weather", "clouds"}};
    for (const auto& [key, trial] : kHiddenSky)
        if (config.entries[key].value == trial) config.entries[key].value = "game";
}

}  // namespace

namespace {
void take_settings(const std::string& path, std::istream& file, Config& out) {
    out = defaults();
    out.path = path;
    read_ini(file, true, out);
    // Files from before video.layout: wide_layout = true was the hybrid layout, false the
    // stacked one.
    const auto old = out.entries.find("video.wide_layout");
    if (old != out.entries.end()) {
        Config::Entry& layout = out.entries["video.layout"];
        if (layout.line == 0) {
            const std::string v = to_lower(old->second.value);
            layout.value = v == "false" || v == "0" || v == "no" ? "stacked" : "hybrid";
            layout.line = old->second.line;
        }
        out.entries.erase(old);
    }
    migrate_widescreen(out);
    migrate_display(out);
    migrate_defaults(out);
    hide_trials(out);
    NTR_LOG("[config] settings from %s\n", path.c_str());
}
}  // namespace

bool config_load(const std::string& path, Config& out) {
    std::ifstream file(fs_path(path));
    if (file) return take_settings(path, file, out), true;
    out = defaults();
    out.path = path;
    return false;
}

bool config_load_kept(const std::string& path, Config& out, ConfigFile& found) {
    using safe_file::State;
    std::string text;
    const State state = safe_file::load(fs_path(path), text, safe_file::whole_ini);
    found = state == State::Repaired ? ConfigFile::Repaired : state == State::Lost ? ConfigFile::Lost : ConfigFile::Whole;
    if (state == State::Missing) {
        out = defaults();
        out.path = path;
        return false;
    }
    std::istringstream file(state == State::Lost ? std::string() : text);
    take_settings(path, file, out);
    if (found != ConfigFile::Whole)
        NTR_LOG("[config] %s was damaged (kept beside it as .damaged): %s\n", path.c_str(), state == State::Lost ? "the defaults" : "the last good copy");
    return true;
}

bool ini_parse(const std::string& text, const std::string& name, Config& out) {
    out = Config();
    out.path = name;
    std::istringstream in(text);
    read_ini(in, true, out);
    return true;
}

bool ini_load(const std::string& path, Config& out) {
    out = Config();
    out.path = path;
    std::ifstream file(fs_path(path));
    if (!file) return false;
    read_ini(file, true, out);
    return true;
}

bool config_write_default(const std::string& path) {
    if (path.empty() || !safe_file::write(fs_path(path), for_version(default_text()))) return false;
    NTR_LOG("[config] wrote the default settings to %s\n", path.c_str());
    return true;
}

const Config::Entry* Config::find(const std::string& section, const std::string& key) const {
    auto it = entries.find(entry_key(section, key));
    return it != entries.end() ? &it->second : nullptr;
}

std::string Config::get(const std::string& section, const std::string& key) const {
    const Entry* entry = find(section, key);
    return entry ? entry->value : std::string();
}

int Config::get_int(const std::string& section, const std::string& key, int min, int max) const {
    const Entry* entry = find(section, key);
    int value = 0;
    const bool valid = entry && parse_int_strict(entry->value, value) && value >= min && value <= max;
    if (valid) return value;
    if (!entry || entry->line == 0) return min;
    warn(*entry, "\"" + entry->value + "\" is not a number from " + std::to_string(min) + " to " + std::to_string(max));
    return defaults().get_int(section, key, min, max);
}

bool Config::get_bool(const std::string& section, const std::string& key) const {
    const Entry* entry = find(section, key);
    if (!entry) return false;
    static const char* const kTrue[] = {"true", "1", "yes", "sim", "oui"};
    static const char* const kFalse[] = {"false", "0", "no", "non"};
    const std::string value = to_lower(entry->value);
    for (const char* word : kTrue)
        if (value == word) return true;
    for (const char* word : kFalse)
        if (value == word) return false;
    if (entry->line == 0) return false;
    warn(*entry, "\"" + entry->value + "\" is not true or false");
    return defaults().get_bool(section, key);
}

void Config::set(const std::string& section, const std::string& key, const std::string& value) {
    Entry& entry = entries[entry_key(section, key)];
    entry.value = value;
    if (entry.line == 0) entry.line = -1;  // set by the launcher: no longer the default
}

std::string config_default(const std::string& section, const std::string& key) { return defaults().get(section, key); }

int config_3d_scale(const Config& cfg, int max_scale) {
    const std::string asked = to_lower(strip(cfg.get("video", "resolution_3d")));
    if (asked == "auto") return 0;
    const int scale = cfg.get_int("video", "resolution_3d", 1, max_scale);  // an invalid value is logged
    int value = 0;
    if (parse_int_strict(asked, value) && value >= 1 && value <= max_scale) return scale;
    return config_default("video", "resolution_3d") == "auto" ? 0 : scale;
}

void set_language(const Config& config) {
    const Config::Entry* entry = config.find("ui", "language");
    const std::string value = entry ? to_lower(entry->value) : std::string();
    Language chosen = Language::English;
    if (language_from_code(value, chosen)) {
        set_language(chosen);
        return;
    }
    // The launcher has languages this menu does not ("pl"): English, with no warning. Only what
    // cannot be a language's code gets one.
    const size_t base = std::min(value.find_first_of("-_"), value.size());
    const bool code = (base == 2 || base == 3) &&
                      std::all_of(value.begin(), value.begin() + std::ptrdiff_t(base), [](char c) { return c >= 'a' && c <= 'z'; });
    if (entry && !value.empty() && !code) config.warn(*entry, "\"" + entry->value + "\" is not a language code (en, fr, pt-BR...)");
    set_language(Language::English);
}

bool config_save(const std::string& path, const Config& config) {
    // The default text with each setting replaced by the current value; comments stay.
    std::istringstream defaults(for_version(default_text()));
    std::string text, raw, section;
    while (std::getline(defaults, raw)) {
        const std::string line = strip(raw);
        const size_t equals = line.find('=');
        if (is_section(line)) {
            section = section_name(line);
        } else if (!is_comment(line) && equals != std::string::npos) {
            const std::string key = strip(line.substr(0, equals));
            const std::string value = config.get(section, key);
            raw = key + " =" + (value.empty() ? std::string() : " " + value);
            // The trials that are in no menu and not in the default text: kept as the player wrote them (match_rules.h, match_chain.h).
            if (section == "game" && key == "match_difficulty") {
                for (const char* trial : {"match_rules", "chain_shots"}) {
                    if (const std::string kept = config.get("game", trial); !kept.empty()) raw += "\n" + std::string(trial) + " = " + kept;
                }
            }
        }
        text += raw + "\n";
    }
    // Mod options have no defaults: appended under [mod_settings], the last section.
    const std::string prefix = std::string(kModSettingsSection) + ".";
    for (const auto& [key, entry] : config.entries) {
        if (starts_with(key, prefix.c_str()) && !entry.value.empty())
            text += key.substr(prefix.size()) + " = " + entry.value + "\n";
    }
    return !path.empty() && safe_file::write(fs_path(path), text, safe_file::Flush::No);  // one a step of a slider; there is a good copy (config_keep_copy)
}

void config_keep_copy(const std::string& path) {
    if (!path.empty()) safe_file::keep_copy(fs_path(path), safe_file::whole_ini);
}

void Config::warn(const Entry& entry, const std::string& message) const {
    NTR_LOG("[config] %s:%d: %s\n", entry.line ? path.c_str() : "defaults", entry.line, message.c_str());
}

void config_set_mobile_defaults(bool phone_layout, bool suspend_state) {
    g_mobile_phone_layout = phone_layout;
    g_mobile_suspend_state = suspend_state;
}

}  // namespace ntr
