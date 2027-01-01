// Inazuma Eleven (YEEI, Italian): engine data addresses (see game.h). The French cartridge's
// (game_ie1.h) carried over by tools/port_addresses.py --from ie1 --to ie1it --header
// runtime/src/game_ie1.h: every reference of the French code to an address gives the same answer
// here. The code is the French cartridge's but for the language (one function); the data, the
// BSS and the overlays sit 0x200 bytes lower. Keep this file in step with game_ie1.h.
#pragma once

// The game's objects on this cartridge, and the places counted from them (NTR_PLACE_*, NTR_MATCH_GOALS*,
// NTR_MATCH_TEAMS): made by tools/game_layout.py.
#include "../game/objects/ie1it.h"
#include "../game/places.h"

// DS Protect (1.28) lives in overlay 90 (config/ie1it/dsprot.tsv): mods may not replace it (mods.cpp).
#define NTR_PROTECTED_OVERLAY 90u

// Cooperative tasks (runtime/src/task.cpp), from the literal pool of Task_Exit: current task
// index, then the saved sp of each task.
#define NTR_TASK_CURRENT 0x020FCAB0u
#define NTR_TASK_SP 0x020FCAB4u

// Mobiclip decoder blob (config/ie1it/code_blobs.tsv, ov088), run in the interpreter (hle.cpp).
#define NTR_MOBICLIP_BLOB 0x0217A334u

// NitroSDK heap table OSi_HeapInfo[arena], from the literal pool of OS_AllocFromHeap: the
// state dump reports the free memory of the main arena's heaps (diag.cpp).
#define NTR_OS_HEAP_INFO 0x020BB6F8u

// HD text (text_hd.cpp): the font functions and objects of the engine, the same functions as
// IE2's (game_ie2fr.h), found by their sizes and literal pools.
#define NTR_FONT_GLYPH_INDEX 0x02025CFCu   // Font_GlyphIndex(font+4, code)
#define NTR_FONT_GLYPH_WIDTHS 0x02025D44u  // Font_GlyphWidths(font+4, glyph)
#define NTR_CANVAS_VTABLE_BG 0x020A4830u
#define NTR_CANVAS_VTABLE_OBJ 0x020A483Cu
#define NTR_OBJ_SHAPES 0x020A4848u
// FONT8, RUBI8, FONT12 and FONT12T are kept at this table + offset, as in IE2.
#define NTR_FONT_TABLE 0x020C4998u
#define NTR_FONT_OFFSETS {0x4C, 0x74, 0x80, 0x84}
#define NTR_FONT_NO_LEFT 0x21
#define NTR_FONT_BY_CELL 1

// Discord presence (discord.cpp): the overlay loaded in the main area (the start of
// overlays 0 to 14 in config/ie1it/dsd) says what the player does: the same overlays as the
// French cartridge's, 0 the story, 1 a match, 3 the title screen, 4 the startup screen, 88 the
// Mobiclip video decoder (its own area; checked headless by test_ie1_regions.py).
#define NTR_PRESENCE_AREA 0x020FCB40u
#define NTR_PRESENCE_SCREENS {0, Activity::Story}, {1, Activity::Match}, {3, Activity::Title}, {4, Activity::Title}
#define NTR_PRESENCE_MOVIE_AREA 0x021745A0u
#define NTR_PRESENCE_MOVIE_OVERLAY 88

// The place on the Discord presence (BSS, 0x200 lower than game_ie1.h; FieldPlace 0x020D4080,
// PlaceBannerBase 0x020D44E4 verified unanimously by tools/port_addresses.py).

// The match: goals and team names (BSS, 0x200 lower than game_ie1.h; MatchObj 0x020E8C00 and
// NTR_MATCH_GOALS_REAL 0x020CAAC6 verified unanimously by tools/port_addresses.py).
#define NTR_MATCH_TEAM_SIZE 0x40u
#define NTR_MATCH_TEAM_NAME 32

// Match difficulty: the French cartridge's (game_ie1.h) moved by its bss and overlay shift
// (0x200 lower, tools/port_addresses.py --from ie1 --to ie1it: every reference agrees; the scene
// manager moved by the same shift, as the match bot's, not measured on this cartridge).
// IE1 shares IE2's match engine, measured on 2026-12-22 in a friendly match against Occulte (Silvia's friendly matches, save at
// StoryFlag 4170) with the match bot and memory reads. The roster entry is IE2's (0xFC bytes,
// +0xD0 the match stats, +0xE8 place, +0xEC order, +0xF0 flags, +0xF4 slot, +0xB6 team), the orders
// too (0x90 bytes, +0x1C the action: the same 0x0E, 0x2D, 0x2F, 0x02 runs, 0x18/0x19 dribbles,
// 0x1B shots). SetAction, PassTarget, ShotChance and MatchStats_Reset read the same offsets as IE2's.
// A rival keeper is not always slot 16 (Shuriken's is 26): flag 0x80 of +0xF0 marks both keepers.
// The field is longer: the keepers stand at y 44 and 719 at the kick-off, the goal lines are ~14 px
// behind them (a goal put the ball at y 746).
#define NTR_MATCH_ROSTER 0x020E07E0u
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
#define NTR_MATCH_BALL 0x020C4C80u
#define NTR_MATCH_BALL_HOLDER 0x48u
// The play screen (tools/bot/ie1_match.py PLAY): the match's scene manager (no pointer to it was
// found in main's bss) and the class of its play object (ov001's .data).
#define NTR_MATCH_PLAY_MANAGER 0x02197760u
#define NTR_MATCH_PLAY_CLASS 0x021298F4u
#define NTR_MATCH_FIELD (NTR_MATCH_BALL + 0x59Cu)  // the field of the match: left, top, right, bottom
#define NTR_MATCH_GOAL_X 307.0f
#define NTR_MATCH_GOAL_NEAR_Y 30.0f
#define NTR_MATCH_GOAL_FAR_Y 733.0f
// The routines (tools/port_addresses.py --from ie2fr --to ie1, every reference agreeing): ShotZone
// sits in IE1's overlay 87 (IE2's 94).
#define NTR_MATCH_FN_STATS_RESET "0x02081b44"  // MatchStats_Reset
#define NTR_MATCH_FN_SHOT_ZONE "ov087:0x0217ebd8"
#define NTR_MATCH_FN_SHOT_CHANCE "0x0206f09c"
#define NTR_MATCH_FN_PASS_SCORE "0x020678d0"
#define NTR_MATCH_FN_PASS_TARGET "0x020674f8"
#define NTR_MATCH_FN_TEAM_MEMBER 0x02079E90u
// The commands of the duels: as game_ie1.h (tools/port_addresses.py, every reference agreeing).
#define NTR_MATCH_STATE 0x020E8C00u           // the match's work area
#define NTR_MATCH_COMMANDS 0xBB8u              // in it: a pointer to the commands (command.dat, 0x1C each)
#define NTR_MATCH_DUEL_TYPES 0xBC4u            // in it: a pointer to the power formulas (0x20 each)
#define NTR_MATCH_STORY_SHOT 0x11902u          // in it: a byte, the next shot's technique is imposed
#define NTR_MATCH_ORDER_COMMAND 0x32u           // in an order: a command the story imposes (0: none)
#define NTR_MATCH_FN_DUEL_COMMAND "0x02074f90"  // (match, side, u32* command)
#define NTR_MATCH_FN_SHOT_COMMAND "ov015:0x02143300"
#define NTR_MATCH_FN_KEEPER_COMMAND "ov015:0x02144558"
#define NTR_MATCH_FN_TECHNIQUES 0x02074210u  // the techniques a player can use now
#define NTR_MATCH_FN_POWER 0x02069394u       // Match_DuelPower
#define NTR_MATCH_FN_DUEL 0x0207620Cu        // the duel: +4 the holder's slot, +7 the defender's, +0x12 bit 8: in the air
#define NTR_MATCH_FN_KEEPER_OF 0x0207A2A8u   // (match, team)
#define NTR_MATCH_CHOICES 0x021309C8u         // the commands of the duel on now: ours, the rivals' (halfwords, 0: not chosen yet)
#define NTR_MATCH_CLOCK 0x020CAA40u           // the time played of this half (1/30 s; 54 000 in a half)
#define NTR_MATCH_FN_HOLDER "0x02066768"     // Match_ShootOrPass (match, player): what the holder the game plays does; 1: a kick
#define NTR_MATCH_FN_SET_ACTION 0x020654CCu  // Match_SetAction (match, player, action, receiver, target to run to, kick target, 0)
#define NTR_MATCH_FN_PASS_PAUSE 0x02070610u  // (match, n): the pause before the next pass
#define NTR_MATCH_FN_SHOT_TARGET 0x01FFEC70u // (match, player, flags, target): where he aims; flag 2: from anywhere
#define NTR_MATCH_FN_SHOT_RANGE 0x02142B84u  // (match, player): how far he may shoot from; the game's AI: 0.8 of ours
#define NTR_MATCH_FN_SHOT_KIND 0x020705F8u   // (match, n): 0: an ordinary shot
#define NTR_MATCH_FN_DRIBBLE "ov087:0x02176d58"  // (match, player, place, flags): where the holder the game plays runs
// The rules that can be changed (match_rules.cpp): Match_DuelPower, the list of bonuses (match, n), Match_ResolveDuel
// (match, player, -, duel, distance) and the range of the shots
#define NTR_MATCH_FN_POWER_HOOK "0x02069394"
#define NTR_MATCH_FN_BONUS "0x0206c0c0"
#define NTR_MATCH_FN_RESOLVE "ov087:0x02179958"
#define NTR_MATCH_FN_RANGE_HOOK "ov015:0x02142bb0"
#define NTR_MATCH_FN_TIRED 0x0207A394u         // (match, player): under 20 % of his FP
// The game's single-byte letters A1-DF (config/ie1it/charset.tsv, identical to ie1), in UTF-8.
// Technique names that are pictures: data_iz/pic2d/cmd/<lang> (mbd_c) and data_iz/pic3d/script/<lang> (mbv_c), text_hd.cpp.
#define NTR_TECHNIQUE_NAMES 1
#define NTR_LANGUAGE "it"          // of its files: data_iz/logic/it
#define NTR_MENU_WORDS 0x020AFFF8u  // the pointer to the table of its words, by number (field_menu.cpp)
#define NTR_CHARSET_HIGH \
    "Ù", "Ú", "Û", "Ü", "¿", "Í", "Ï", "Ð", "Ñ", "Ò", "Ó", "Ô", "Õ", "Ö", "Ø", "?", \
    "à", "á", "â", "ã", "ä", "œ", "æ", "ç", "è", "é", "ê", "ë", "ì", "í", "î", "ï", \
    "ð", "ñ", "ò", "ó", "ô", "õ", "ö", "„", "ù", "ú", "û", "ü", "ý", "€", "ÿ", "À", \
    "Á", "Â", "Ã", "Ä", "Œ", "Æ", "Ç", "È", "É", "Ê", "Ë", "Ì", "Î", "Ý", "¡"

// Widescreen touch and the bag icon (wide_touch.cpp), as in game_ie1.h: the same code in main
// (Input_PollTouch 0x0203F0DC, Bag_SetPlace 0x0209B438, Bag_GetPlace 0x0209B448); the touch
// point in BSS and overlay 0 (FieldMenu_OnTouch 0x021056EC, Sprite_SetShown 0x02100698) sit
// 0x200 lower here. Checked byte-for-byte on YEEI.
#define NTR_WIDE_TOUCH_DATA 0x020C4920u
// Pointer to the field's camera: sine and cosine of half the vertical field of view (field_zoom).
#define NTR_FIELD_CAMERA 0x020C4A30u
#define NTR_WIDE_TOUCH_OVERLAY 0u
#define NTR_WIDE_TOUCH_OVERLAY_AT 0x021058E8u
#define NTR_WIDE_BAG_OVERLAY 0u
#define NTR_WIDE_BAG_DRAG_RET 0x021058E8u
#define NTR_WIDE_BAG_DRAG_TOUCH_REG 8
#define NTR_WIDE_BAG_DRAG_MENU_REG 9
#define NTR_WIDE_BAG_ICON_X 0x104u
#define NTR_WIDE_BAG_PLACE 0x938u
#define NTR_WIDE_BAG_MAX_X 224
#define NTR_WIDE_BAG_SPRITE 0xFAu
#define NTR_WIDE_BAG_SET_SHOWN 0x02100698u

// Widescreen 3D sprite/character culling (wide_touch.cpp): NNS_G3dWorldPosToScrPos called
// by Sprite3D_IsOnScreen (0x02095c74) to project 3D sprites into screen coordinates.
#define NTR_WIDE_WORLD_TO_SCR 0x0202BAFCu

// What the closed online services gave (closed_services.cpp, docs/modding/CLOSED-SERVICES.md):
// carried from the French cartridge with tools/port_addresses.py, every reference agrees.
#define NTR_GIFTS 0x020CB400u  // 4 bytes of the save's copy: items 1-8, ?, players, items 101-108
#define NTR_FN_DOWNLOAD_STATE "ov014:0x02100470"  // (screen, state): the Nintendo WFC download screen
// After a save is read: IE1's own "Save and quit?" of the download keeps only the first two bytes of
// NTR_GIFTS, so the players and the items 101-104 are given back here (closed_services.cpp).
#define NTR_FN_SAVE_LOAD "0x02039164"

// Playing with the buttons and the text speed (button_play.cpp): which game's table, and how far this
// cartridge keeps the French one's data and overlays lower (tools/port_addresses.py).
#define NTR_BP_GAME 1
#define NTR_BP_SHIFT (0x200u)
