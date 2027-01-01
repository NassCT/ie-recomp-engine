// Inazuma Eleven 2 - Tempete de Feu (BEEF): engine data addresses (see game.h).
#pragma once

// The game's objects on this cartridge, and the places counted from them (NTR_PLACE_*, NTR_MATCH_GOALS*,
// NTR_MATCH_TEAMS): made by tools/game_layout.py.
#include "../game/objects/ie2fr.h"
#include "../game/places.h"

// DS Protect lives in overlay 97 (config/ie2fr/dsprot.tsv): mods may not replace it (mods.cpp).
#define NTR_PROTECTED_OVERLAY 97u

// Cooperative tasks (runtime/src/task.cpp), from the literal pool of Task_Exit (0x020A01F0):
// current task index, then the saved sp of each task.
#define NTR_TASK_CURRENT 0x020FC764u
#define NTR_TASK_SP 0x020FC768u

// Mobiclip decoder blob (config/ie2fr/code_blobs.tsv, ov095), run in the interpreter (hle.cpp).
#define NTR_MOBICLIP_BLOB 0x0217E4D4u

// NitroSDK heap table OSi_HeapInfo[arena], from the literal pool of OS_AllocFromHeap
// (0x02007284): the state dump reports the free memory of the main arena's heaps (diag.cpp).
#define NTR_OS_HEAP_INFO 0x020BB2B8u

// HD text (text_hd.cpp): the font functions and objects of the engine. The font class has
// its vtable at 0x020AE490 (made by func_020338bc), FONT12T's subclass at 0x020AE4B8
// (func_02034fac); both draw like IE3's, see config/ie2fr/names.tsv.
#define NTR_FONT_GLYPH_INDEX 0x02025E70u   // Font_GlyphIndex(font+4, code)
#define NTR_FONT_GLYPH_WIDTHS 0x02025EB8u  // Font_GlyphWidths(font+4, glyph)
// From the literal pools of the functions after NNS_G2dCharCanvasDrawChar (0x02026E78,
// 0x02026EF8, 0x02026EFC), at the same place as in IE3.
#define NTR_CANVAS_VTABLE_BG 0x020A8344u
#define NTR_CANVAS_VTABLE_OBJ 0x020A8350u
#define NTR_OBJ_SHAPES 0x020A835Cu
// func_020405cc loads FONT8, RUBI8, FONT12 and FONT12T and keeps them at 0x020C456C + offset.
#define NTR_FONT_TABLE 0x020C456Cu
#define NTR_FONT_OFFSETS {0x4C, 0x74, 0x80, 0x84}
// IE2's draw functions add the letter's left offset (CWDH) to x only when the byte at +0x21 of
// the font object is 0 (func_020338bc sets it to 0).
#define NTR_FONT_NO_LEFT 0x21
// The menus of overlay 16 draw with NNS_G2dCharCanvasDrawChar from their own array of fonts
// (*0x02159E00, 8 bytes each): known by their cell, as all of IE2's fonts share the glyph order.
// Not met yet on the screens the tests reach. The red technique names with a white outline
// (Joueurs, Techniques) go through no font function: pictures, for texture packs (3.6). The
// names over a match's 3D cut-in are pictures too (mbv_c.pkb), drawn again by text_hd.cpp.
#define NTR_FONT_BY_CELL 1

// Overlays named in the session log when they load (dispatch.cpp): {overlay, name}.
#define NTR_SCREEN_NAMES {24, "Extras"}  // Galerie (scene 36); 28 is the Contact Mode keyboard

// Discord presence (discord.cpp): what the player is doing, from the overlay last loaded at the
// start of the main overlay area (0x020FCE40): 0 the story (walking, dialogues, scenes), 1 a
// match, 3 the title screen and its menus, 4 the start. Measured on 2026-12-06 on the route of
// test_ie2_match1.py (overlay 1 at 61 418, the match; overlay 0 at 68 805, the story again).
// The game never unloads them (only FS_LoadOverlay is followed), so the other areas, where an
// overlay stays after its screen is gone (48, the city map), say nothing reliable.
#define NTR_PRESENCE_AREA 0x020FCE40u
// {overlay, what it means}: discord.cpp's Activity (story, match, title screen).
#define NTR_PRESENCE_SCREENS {0, Activity::Story}, {1, Activity::Match}, {3, Activity::Title}, {4, Activity::Title}
// A video (Mobiclip) plays while overlay 95 is the one at this address; 94 takes its place
// after it (the intro, the hospital, the Alius Academy, the director's shelter: same route).
#define NTR_PRESENCE_MOVIE_AREA 0x02178740u
#define NTR_PRESENCE_MOVIE_OVERLAY 95

// The place on the Discord presence: the game writes the name of the place it shows (top
// screen, "Terrain de la rivière") at NTR_PLACE_NAME (40 bytes, the game's letters) with its
// label "<map>_mn" at NTR_PLACE_LABEL, when its banner appears; the current map is at
// NTR_PLACE_MAP ("mr02b03"). The name is the current place only while the label is the map's:
// after a change of map, until the banner, it still names the place before. Measured on
// 2026-12-06 on the route of test_ie2_match1.py (main memory every 1 500 frames).
// The region of the map, from its group ("mr09" of "mr09b01"), with the game's French names
// (logic/fr/BinderData_AREA.dat); the groups from the maps' names in SCRIPTINFOMAP.TXT (mr18,
// the caravan's trips, and mr00 have none).
#define NTR_PLACE_REGIONS {"mr01", "Tokyo"}, {"mr02", "Tokyo"}, {"mr03", "Tokyo"}, {"mr07", "Tokyo"}, \
    {"mr08", "Tokyo"}, {"mr99", "Tokyo"}, {"mr09", "Nara"}, {"mr10", "Hokkaïdo"}, {"mr11", "Kyoto"}, \
    {"mr12", "Ehime"}, {"mr13", "Osaka"}, {"mr17", "Osaka"}, {"mr14", "Fukuoka"}, {"mr15", "Okinawa"}, \
    {"mr16", "Mont Fuji"}
// The match: goals of the game's team (blue box), then the rival's (red box), one byte each;
// the two teams, 64 bytes apiece, the name first (32 bytes, "???" for a rival not met yet).
// Found by writing into the memory in match 1 and watching the top screen's score.
// That is the display copy (match object 0x020E8720 + 0x11958): the game refills it from
// the real goal counts, one byte per team at NTR_MATCH_GOALS_REAL, after every goal
// (func 0x0206C1EC), and the result of the match is decided from the real ones.
#define NTR_MATCH_TEAM_SIZE 0x40u
#define NTR_MATCH_TEAM_NAME 32
// The game's letters A1-DF (config/ie2fr/charset.tsv), in UTF-8; the others are ASCII.
// Technique names over a match's 3D cut-in: pictures data_iz/pic3d/script/<lang>/mbv_c.pkb, entry
// mbv_c<n>.pac_ for the technique record n of data_iz/logic/<lang>/command.dat (28 bytes, name
// index in command.STR at 0x14). text_hd.cpp draws them again with the HD font (1.7.c-22).
#define NTR_TECHNIQUE_NAMES 1
#define NTR_LANGUAGE "fr"          // of its files: data_iz/logic/fr
#define NTR_MENU_WORDS 0x020B29D0u  // the pointer to the table of its words, by number (field_menu.cpp)
#define NTR_CHARSET_HIGH \
    "Ù", "Ú", "Û", "Ü", "¿", "Í", "Ï", "Ð", "Ñ", "Ò", "Ó", "Ô", "Õ", "Ö", "Ø", "?", \
    "à", "á", "â", "ã", "ä", "œ", "æ", "ç", "è", "é", "ê", "ë", "ì", "í", "î", "ï", \
    "ð", "ñ", "ò", "ó", "ô", "õ", "ö", "„", "ù", "ú", "û", "ü", "ý", "€", "ÿ", "À", \
    "Á", "Â", "Ã", "Ä", "Œ", "Æ", "Ç", "È", "É", "Ê", "Ë", "Ì", "Î", "Ý", "¡"

// Widescreen touch (wide_touch.cpp): func_0203f1dc polls the touch screen each frame and copies
// the point (TPData: x, y, touch, validity, halfwords) to NTR_WIDE_TOUCH_DATA, which it hands to
// the touch listeners of the screens (func_0203f348).
#define NTR_WIDE_TOUCH_DATA 0x020C44E0u
// Pointer to the field's camera: sine and cosine of half the vertical field of view (field_zoom).
#define NTR_FIELD_CAMERA 0x020C457Cu
// The wide x is taken only while overlay 0 (the story: the field) is loaded, an address of its
// code (the bag's drag) telling it, and given only to a touch that began on the bag icon (the
// field's walk reads x as 8 bits).
#define NTR_WIDE_TOUCH_OVERLAY 0u
#define NTR_WIDE_TOUCH_OVERLAY_AT 0x02105FDCu
// The bag icon of the exploration screen (wide_touch.cpp): the drag (ov000 FieldMenu_OnTouch)
// calls Bag_SetPlace (func_0209e2c8) from NTR_WIDE_BAG_DRAG_RET with the icon's x clamped to
// 1..NTR_WIDE_BAG_MAX_X, and keeps it at menu + NTR_WIDE_BAG_ICON_X; Bag_GetPlace
// (func_0209e2d8) reads the place at base (0x020D3B60) + NTR_WIDE_BAG_PLACE.
#define NTR_WIDE_BAG_OVERLAY 0u
#define NTR_WIDE_BAG_DRAG_RET 0x02105FDCu
#define NTR_WIDE_BAG_DRAG_TOUCH_REG 9
#define NTR_WIDE_BAG_DRAG_MENU_REG 10
#define NTR_WIDE_BAG_ICON_X 0x104u
#define NTR_WIDE_BAG_PLACE 0x938u
#define NTR_WIDE_BAG_MAX_X 224
// The icon's sprite: menu + NTR_WIDE_BAG_SPRITE (x at + 0xA, shown flag at + 8); Sprite_SetShown
// (ov000 FieldIcon_Show: r0 the sprite, r1 shown) makes it again from x, y when shown.
#define NTR_WIDE_BAG_SPRITE 0xFAu
#define NTR_WIDE_BAG_SET_SHOWN 0x02100B40u

// Widescreen 3D sprite/character culling (wide_touch.cpp): NNS_G3dWorldPosToScrPos called
// by Sprite3D_IsOnScreen (0x0209855c) to project 3D sprites into screen coordinates.
#define NTR_WIDE_WORLD_TO_SCR 0x0202BC70u

// Match difficulty (match_ai.cpp, docs/modding/MATCH-AI.md). Measured on 2026-12-22 in the match of
// story3-sav121 (the fake emperors, 11 against 11) with NTR_WATCH and NTR_POKE.
// The match roster (main bss): one entry per player of both teams, NTR_MATCH_ROSTER_SIZE bytes
// each, our bench between the two teams; the ball's holder (ball + NTR_MATCH_BALL_HOLDER, -1:
// none) is a slot (+0xF4), not an index of the roster.
//   +0x94 FP, +0x96 TP, +0x98 six techniques, +0xD0 the match stats (MatchStats_Reset),
//   +0xE8 a pointer to the player's place (x, y, z, 1/4096 of a pixel, in ov001's bss),
//   +0xEC a pointer to his order (x, y where he runs to; NTR_MATCH_ORDER_STATE its state),
//   +0xF0 flags (0x40 the game plays him, 0x80 he keeps the goal: not always slot 0 or 16),
//   +0xF4 his slot: 0-15 the player's team, 16-31 the rivals, 32 and more the bench.
#define NTR_MATCH_ROSTER 0x020E0300u
#define NTR_MATCH_ROSTER_SIZE 0xFCu
#define NTR_MATCH_ROSTER_COUNT 32u
#define NTR_MATCH_ROSTER_STATS 0xD0u
#define NTR_MATCH_ROSTER_POS 0xE8u
#define NTR_MATCH_ROSTER_ORDER 0xECu
#define NTR_MATCH_ROSTER_LEVEL 0xAAu          // a byte: his level
#define NTR_MATCH_ROSTER_FLAGS 0xF0u
#define NTR_MATCH_KEEPER_FLAG 0x80u
#define NTR_MATCH_ROSTER_SLOT 0xF4u
#define NTR_MATCH_ROSTER_TP 0x96u
#define NTR_MATCH_ORDER_STATE 0x1Cu
#define NTR_MATCH_BALL 0x020C4940u
#define NTR_MATCH_BALL_HOLDER 0x48u
// The play screen (as tools/bot/ie2_match.py PLAY): the scene manager's current object (+0x80) of
// this class; its word +8 is 4 and its byte +0x20 is 1 while the ball is in open play.
#define NTR_MATCH_PLAY_MANAGER 0x0219B920u
#define NTR_MATCH_PLAY_CLASS 0x0212A908u
// A pointer to that scene manager (main bss), read first when it is set: the heap is not laid out
// the same on every cartridge.
#define NTR_MATCH_PLAY_MANAGER_PTR 0x020C44F0u
// The goals (pixels): x of their middle, y of the two goal lines.
#define NTR_MATCH_FIELD (NTR_MATCH_BALL + 0x4DCu)  // the field of the match: left, top, right, bottom
#define NTR_MATCH_GOAL_X 308.0f
#define NTR_MATCH_GOAL_NEAR_Y 22.0f
#define NTR_MATCH_GOAL_FAR_Y 698.0f
// The rivals' decisions (docs/modding/MATCH-AI.md, "Who decides what"): routines hooked in hard and
// expert (runtime hooks, mod_hooks.h), the same addresses on the European cartridges but ov094's.
//   MatchStats_Reset (main): a player's match stats from his base ones (the rivals' scaled after it)
//   ShotZone (ov094): rand(30) (+15 for some teams) > order +0x24: may the holder think of a shot?
//   ShotChance (main): rand(100) < the player's shot tendency (+0xC1) + the team's and the zone's
//   PassScore (main): the points of one receiver of an ordinary pass (PassChoose 0x02068888 keeps the best)
//   PassTarget (main): the first teammate (TeamMember order) a pass can reach -> target x, y
//   TeamMember (main): the i-th player (0-10) of a team (roster +0xB6)
#define NTR_MATCH_FN_STATS_RESET "0x02083760"  // MatchStats_Reset
#define NTR_MATCH_FN_SHOT_ZONE "ov094:0x02182ce8"
#define NTR_MATCH_FN_SHOT_CHANCE "0x020700a4"
#define NTR_MATCH_FN_PASS_SCORE "0x0206866c"
#define NTR_MATCH_FN_PASS_TARGET "0x02068294"
#define NTR_MATCH_FN_TEAM_MEMBER 0x0207B470u
#define NTR_MATCH_ROSTER_TEAM 0xB6u
// The rivals' commands in the duels (match_ai_hooks.cpp, MATCH-AI.md "The commands of a
// duel"): the three routines that pick them (field duel, shot, a keeper alone), and what they ask.
#define NTR_MATCH_STATE 0x020E8720u           // the match's work area
#define NTR_MATCH_COMMANDS 0xC1Cu              // in it: a pointer to the commands (command.dat, 0x1C each)
#define NTR_MATCH_DUEL_TYPES 0xC28u            // in it: a pointer to the power formulas (0x20 each)
#define NTR_MATCH_STORY_SHOT 0x119CEu          // in it: a byte, the next shot's technique is imposed
#define NTR_MATCH_ORDER_COMMAND 0x32u           // in an order: a command the story imposes (0: none)
#define NTR_MATCH_FN_DUEL_COMMAND "0x02076058"  // (match, side, u32* command)
#define NTR_MATCH_FN_SHOT_COMMAND "ov015:0x02144d18"
#define NTR_MATCH_FN_KEEPER_COMMAND "ov015:0x02145f58"
#define NTR_MATCH_FN_TECHNIQUES 0x020750A8u  // the techniques a player can use now
#define NTR_MATCH_FN_POWER 0x0206A130u       // Match_DuelPower
#define NTR_MATCH_FN_DUEL 0x0207749Cu        // the duel: +4 the holder's slot, +7 the defender's, +0x12 bit 8: in the air
#define NTR_MATCH_FN_KEEPER_OF 0x0207B888u   // (match, team)
#define NTR_MATCH_CHOICES 0x021319C8u         // the commands of the duel on now: ours, the rivals' (halfwords, 0: not chosen yet)
#define NTR_MATCH_CLOCK 0x020CA380u           // the time played of this half (1/30 s; 54 000 in a half)
#define NTR_MATCH_FN_HOLDER "0x02067504"     // Match_ShootOrPass (match, player): what the holder the game plays does; 1: a kick
#define NTR_MATCH_FN_SET_ACTION 0x02066260u  // Match_SetAction (match, player, action, receiver, target to run to, kick target, 0)
#define NTR_MATCH_FN_PASS_PAUSE 0x020716A4u  // (match, n): the pause before the next pass
#define NTR_MATCH_FN_SHOT_TARGET 0x01FFE87Cu // (match, player, flags, target): where he aims; flag 2: from anywhere
#define NTR_MATCH_FN_SHOT_RANGE 0x0214459Cu  // (match, player): how far he may shoot from; the game's AI: 0.8 of ours
#define NTR_MATCH_FN_SHOT_KIND 0x0207168Cu   // (match, n): 0: an ordinary shot
#define NTR_MATCH_FN_DRIBBLE "ov094:0x0217aef0"  // (match, player, place, flags): where the holder the game plays runs
// The rules that can be changed (match_rules.cpp): Match_DuelPower, the list of bonuses (match, n), Match_ResolveDuel
// (match, player, -, duel, distance) and the range of the shots
#define NTR_MATCH_FN_POWER_HOOK "0x0206a130"
#define NTR_MATCH_FN_BONUS "0x0206ce8c"
#define NTR_MATCH_FN_RESOLVE "ov094:0x0217da60"
#define NTR_MATCH_FN_RANGE_HOOK "ov015:0x021445c8"
#define NTR_MATCH_FN_TIRED 0x0207B974u         // (match, player): under 20 % of his FP

// What the closed online services gave (closed_services.cpp, docs/modding/CLOSED-SERVICES.md).
#define NTR_GIFTS 0x020CAD48u  // 4 bytes of the save's copy: items 1-8, ?, players, items 101-108
#define NTR_FN_DOWNLOAD_STATE "ov014:0x02100724"  // (screen, state): the Nintendo WFC download screen
// After a save is read: the "Save and quit?" of the download keeps only the first two bytes of NTR_GIFTS.
#define NTR_FN_SAVE_LOAD "0x020390f8"
#define NTR_FN_SECRET_UPDATE "ov003:0x0211e2f4"  // (screen): "Secret", the link with the other version

// Playing with the buttons and the text speed (button_play.cpp): which game's table, and how far this
// cartridge keeps the French one's data and overlays lower (tools/port_addresses.py).
#define NTR_BP_GAME 2
#define NTR_BP_SHIFT 0
