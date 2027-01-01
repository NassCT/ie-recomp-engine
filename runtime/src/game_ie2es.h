// Inazuma Eleven 2: Tormenta de Fuego and Ventisca Eterna, Spanish cartridges (BEES, BEBS):
// engine data addresses (see game.h). The same program as the French one (game_ie2fr.h): its
// code below 0x020A0604 is at the same addresses; the BSS and every overlay load 0x1E0 lower.
// Each address was found again in the same literal pools as ie2fr's (same offset in the same
// module), or is in the BSS.
#pragma once

// The game's objects on this cartridge, and the places counted from them (NTR_PLACE_*, NTR_MATCH_GOALS*,
// NTR_MATCH_TEAMS): made by tools/game_layout.py.
#include "../game/objects/ie2es.h"
#include "../game/places.h"

// DS Protect lives in overlay 97 (config/ie2es/dsprot.tsv): mods may not replace it (mods.cpp).
#define NTR_PROTECTED_OVERLAY 97u

// Cooperative tasks (runtime/src/task.cpp), from the literal pool of Task_Exit (0x020A01F0):
// current task index, then the saved sp of each task.
#define NTR_TASK_CURRENT 0x020FC584u
#define NTR_TASK_SP 0x020FC588u

// Mobiclip decoder blob (config/ie2es/code_blobs.tsv, ov095), run in the interpreter (hle.cpp).
#define NTR_MOBICLIP_BLOB 0x0217E2F4u

// NitroSDK heap table OSi_HeapInfo[arena], from the literal pool of OS_AllocFromHeap
// (0x02007284): the state dump reports the free memory of the main arena's heaps (diag.cpp).
#define NTR_OS_HEAP_INFO 0x020BB0D8u

// HD text (text_hd.cpp): the font functions and objects of the engine, same code as ie2fr.
#define NTR_FONT_GLYPH_INDEX 0x02025E70u   // Font_GlyphIndex(font+4, code)
#define NTR_FONT_GLYPH_WIDTHS 0x02025EB8u  // Font_GlyphWidths(font+4, glyph)
// From the literal pools of the functions after NNS_G2dCharCanvasDrawChar (0x02026E78,
// 0x02026EF8, 0x02026EFC), at the same place as in ie2fr.
#define NTR_CANVAS_VTABLE_BG 0x020A8344u
#define NTR_CANVAS_VTABLE_OBJ 0x020A8350u
#define NTR_OBJ_SHAPES 0x020A835Cu
// func_020405cc loads FONT8, RUBI8, FONT12 and FONT12T and keeps them at 0x020C438C + offset.
#define NTR_FONT_TABLE 0x020C438Cu
#define NTR_FONT_OFFSETS {0x4C, 0x74, 0x80, 0x84}
// IE2's draw functions add the letter's left offset (CWDH) to x only when the byte at +0x21 of
// the font object is 0 (func_020338bc sets it to 0).
#define NTR_FONT_NO_LEFT 0x21
#define NTR_FONT_BY_CELL 1

// Overlays named in the session log when they load (dispatch.cpp): {overlay, name}.
#define NTR_SCREEN_NAMES {24, "Extras"}

// Discord presence (discord.cpp): what the player is doing, from the overlay last loaded at the
// start of the main overlay area (0x020FCC60): 0 the story, 1 a match, 3 the title screen and
// its menus, 4 the start.
#define NTR_PRESENCE_AREA 0x020FCC60u
#define NTR_PRESENCE_SCREENS {0, Activity::Story}, {1, Activity::Match}, {3, Activity::Title}, {4, Activity::Title}
// A video (Mobiclip) plays while overlay 95 is the one at this address; 94 takes its place after it.
#define NTR_PRESENCE_MOVIE_AREA 0x02178560u
#define NTR_PRESENCE_MOVIE_OVERLAY 95

// The place on the Discord presence (BSS, 0x1E0 lower than ie2fr; FieldPlace base 0x020D3980).
// The region of the map, from its group ("mr09" of "mr09b01"), with the game's Spanish names
// (data_iz/logic/sp/BinderData_AREA.dat).
#define NTR_PLACE_REGIONS {"mr01", "Tokio"}, {"mr02", "Tokio"}, {"mr03", "Tokio"}, {"mr07", "Tokio"}, \
    {"mr08", "Tokio"}, {"mr99", "Tokio"}, {"mr09", "Nara"}, {"mr10", "Hokkaido"}, {"mr11", "Kioto"}, \
    {"mr12", "Ehime"}, {"mr13", "Osaka"}, {"mr17", "Osaka"}, {"mr14", "Fukuoka"}, {"mr15", "Okinawa"}, \
    {"mr16", "Monte Fuji"}

// The match: goals and team names (BSS, 0x1E0 lower than ie2fr; match object 0x020E8540 + 0x11958).
#define NTR_MATCH_TEAM_SIZE 0x40u
#define NTR_MATCH_TEAM_NAME 32

// Match difficulty (match_ai.cpp, docs/modding/MATCH-AI.md "Other cartridges"): ie2fr's addresses
// carried by tools/port_addresses.py (every reference agrees); main's code is at the same place,
// the bss and the overlays 0x1E0 lower. The scene manager is reached through its pointer
// (0x1E0 lower too, the bss shift; the heap object itself is not measured here).
#define NTR_MATCH_ROSTER 0x020E0120u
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
#define NTR_MATCH_ROSTER_TEAM 0xB6u
#define NTR_MATCH_ORDER_STATE 0x1Cu
#define NTR_MATCH_BALL 0x020C4760u
#define NTR_MATCH_BALL_HOLDER 0x48u
#define NTR_MATCH_PLAY_MANAGER_PTR 0x020C4310u
#define NTR_MATCH_PLAY_CLASS 0x0212A728u
#define NTR_MATCH_FIELD (NTR_MATCH_BALL + 0x4DCu)  // the field of the match: left, top, right, bottom
#define NTR_MATCH_GOAL_X 308.0f
#define NTR_MATCH_GOAL_NEAR_Y 22.0f
#define NTR_MATCH_GOAL_FAR_Y 698.0f
#define NTR_MATCH_FN_STATS_RESET "0x02083760"
#define NTR_MATCH_FN_SHOT_ZONE "ov094:0x02182b08"
#define NTR_MATCH_FN_SHOT_CHANCE "0x020700a4"
#define NTR_MATCH_FN_PASS_SCORE "0x0206866c"
#define NTR_MATCH_FN_PASS_TARGET "0x02068294"
#define NTR_MATCH_FN_TEAM_MEMBER 0x0207B470u
// The commands of the duels: as game_ie2fr.h (tools/port_addresses.py, every reference agreeing).
#define NTR_MATCH_STATE 0x020E8540u           // the match's work area
#define NTR_MATCH_COMMANDS 0xC1Cu              // in it: a pointer to the commands (command.dat, 0x1C each)
#define NTR_MATCH_DUEL_TYPES 0xC28u            // in it: a pointer to the power formulas (0x20 each)
#define NTR_MATCH_STORY_SHOT 0x119CEu          // in it: a byte, the next shot's technique is imposed
#define NTR_MATCH_ORDER_COMMAND 0x32u           // in an order: a command the story imposes (0: none)
#define NTR_MATCH_FN_DUEL_COMMAND "0x02076058"  // (match, side, u32* command)
#define NTR_MATCH_FN_SHOT_COMMAND "ov015:0x02144b38"
#define NTR_MATCH_FN_KEEPER_COMMAND "ov015:0x02145d78"
#define NTR_MATCH_FN_TECHNIQUES 0x020750A8u  // the techniques a player can use now
#define NTR_MATCH_FN_POWER 0x0206A130u       // Match_DuelPower
#define NTR_MATCH_FN_DUEL 0x0207749Cu        // the duel: +4 the holder's slot, +7 the defender's, +0x12 bit 8: in the air
#define NTR_MATCH_FN_KEEPER_OF 0x0207B888u   // (match, team)
#define NTR_MATCH_CHOICES 0x021317E8u         // the commands of the duel on now: ours, the rivals' (halfwords, 0: not chosen yet)
#define NTR_MATCH_CLOCK 0x020CA1A0u           // the time played of this half (1/30 s; 54 000 in a half)
#define NTR_MATCH_FN_HOLDER "0x02067504"     // Match_ShootOrPass (match, player): what the holder the game plays does; 1: a kick
#define NTR_MATCH_FN_SET_ACTION 0x02066260u  // Match_SetAction (match, player, action, receiver, target to run to, kick target, 0)
#define NTR_MATCH_FN_PASS_PAUSE 0x020716A4u  // (match, n): the pause before the next pass
#define NTR_MATCH_FN_SHOT_TARGET 0x01FFE87Cu // (match, player, flags, target): where he aims; flag 2: from anywhere
#define NTR_MATCH_FN_SHOT_RANGE 0x021443BCu  // (match, player): how far he may shoot from; the game's AI: 0.8 of ours
#define NTR_MATCH_FN_SHOT_KIND 0x0207168Cu   // (match, n): 0: an ordinary shot
#define NTR_MATCH_FN_DRIBBLE "ov094:0x0217ad10"  // (match, player, place, flags): where the holder the game plays runs
// The rules that can be changed (match_rules.cpp): Match_DuelPower, the list of bonuses (match, n), Match_ResolveDuel
// (match, player, -, duel, distance) and the range of the shots
#define NTR_MATCH_FN_POWER_HOOK "0x0206a130"
#define NTR_MATCH_FN_BONUS "0x0206ce8c"
#define NTR_MATCH_FN_RESOLVE "ov094:0x0217d880"
#define NTR_MATCH_FN_RANGE_HOOK "ov015:0x021443e8"
#define NTR_MATCH_FN_TIRED 0x0207B974u         // (match, player): under 20 % of his FP
// The game's letters A1-DF (config/ie2es/charset.tsv, the same fonts as ie2fr's), in UTF-8;
// technique names over a match's 3D cut-in read data_iz/pic3d/script/sp/mbv_c.pkb + logic/sp/command.*.
#define NTR_TECHNIQUE_NAMES 1
#define NTR_LANGUAGE "sp"          // of its files: data_iz/logic/sp
#define NTR_MENU_WORDS 0x020B29E8u  // the pointer to the table of its words, by number (field_menu.cpp)
#define NTR_CHARSET_HIGH \
    "Ù", "Ú", "Û", "Ü", "¿", "Í", "Ï", "Ð", "Ñ", "Ò", "Ó", "Ô", "Õ", "Ö", "Ø", "?", \
    "à", "á", "â", "ã", "ä", "œ", "æ", "ç", "è", "é", "ê", "ë", "ì", "í", "î", "ï", \
    "ð", "ñ", "ò", "ó", "ô", "õ", "ö", "„", "ù", "ú", "û", "ü", "ý", "€", "ÿ", "À", \
    "Á", "Â", "Ã", "Ä", "Œ", "Æ", "Ç", "È", "É", "Ê", "Ë", "Ì", "Î", "Ý", "¡"

// Widescreen touch and the bag icon (wide_touch.cpp), as in game_ie2fr.h: the same code in main
// (Input_PollTouch 0x0203F1DC, Bag_SetPlace 0x0209E2C8, Bag_GetPlace 0x0209E2D8); the touch
// point in BSS and overlay 0 (FieldMenu_OnTouch 0x02105BF8, Sprite_SetShown 0x02100960) sit
// 0x1E0 lower here.
#define NTR_WIDE_TOUCH_DATA 0x020C4300u
// Pointer to the field's camera: sine and cosine of half the vertical field of view (field_zoom).
#define NTR_FIELD_CAMERA 0x020C439Cu
#define NTR_WIDE_TOUCH_OVERLAY 0u
#define NTR_WIDE_TOUCH_OVERLAY_AT 0x02105DFCu
#define NTR_WIDE_BAG_OVERLAY 0u
#define NTR_WIDE_BAG_DRAG_RET 0x02105DFCu
#define NTR_WIDE_BAG_DRAG_TOUCH_REG 9
#define NTR_WIDE_BAG_DRAG_MENU_REG 10
#define NTR_WIDE_BAG_ICON_X 0x104u
#define NTR_WIDE_BAG_PLACE 0x938u
#define NTR_WIDE_BAG_MAX_X 224
#define NTR_WIDE_BAG_SPRITE 0xFAu
#define NTR_WIDE_BAG_SET_SHOWN 0x02100960u

// Widescreen 3D sprite/character culling (wide_touch.cpp): NNS_G3dWorldPosToScrPos called
// by Sprite3D_IsOnScreen (0x0209855c) to project 3D sprites into screen coordinates.
#define NTR_WIDE_WORLD_TO_SCR 0x0202BC70u

// What the closed online services gave (closed_services.cpp, docs/modding/CLOSED-SERVICES.md):
// carried from the French cartridge with tools/port_addresses.py, every reference agrees.
#define NTR_GIFTS 0x020CAB68u  // 4 bytes of the save's copy: items 1-8, ?, players, items 101-108
#define NTR_FN_DOWNLOAD_STATE "ov014:0x02100544"  // (screen, state): the Nintendo WFC download screen
// After a save is read: the "Save and quit?" of the download keeps only the first two bytes of NTR_GIFTS.
#define NTR_FN_SAVE_LOAD "0x020390f8"
#define NTR_FN_SECRET_UPDATE "ov003:0x0211e114"  // (screen): "Secret", the link with the other version

// Playing with the buttons and the text speed (button_play.cpp): which game's table, and how far this
// cartridge keeps the French one's data and overlays lower (tools/port_addresses.py).
#define NTR_BP_GAME 2
#define NTR_BP_SHIFT (0x1E0u)
