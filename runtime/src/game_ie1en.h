// Inazuma Eleven (YEEP, English): engine data addresses (see game.h). The French cartridge's
// (game_ie1.h) carried over by tools/port_addresses.py --from ie1 --to ie1en --header
// runtime/src/game_ie1.h: every reference of the French code to an address gives the same answer
// here. The code is the French cartridge's but for the language (one function); the data, the
// BSS and the overlays sit 0x560 bytes lower. Keep this file in step with game_ie1.h.
#pragma once

// DS Protect (1.28) lives in overlay 90 (config/ie1en/dsprot.tsv): mods may not replace it (mods.cpp).
#define NTR_PROTECTED_OVERLAY 90u

// Cooperative tasks (runtime/src/task.cpp), from the literal pool of Task_Exit: current task
// index, then the saved sp of each task.
#define NTR_TASK_CURRENT 0x020FC750u
#define NTR_TASK_SP 0x020FC754u

// Mobiclip decoder blob (config/ie1en/code_blobs.tsv, ov088), run in the interpreter (hle.cpp).
#define NTR_MOBICLIP_BLOB 0x02179FD4u

// NitroSDK heap table OSi_HeapInfo[arena], from the literal pool of OS_AllocFromHeap: the
// state dump reports the free memory of the main arena's heaps (diag.cpp).
#define NTR_OS_HEAP_INFO 0x020BB398u

// HD text (text_hd.cpp): the font functions and objects of the engine, the same functions as
// IE2's (game_ie2fr.h), found by their sizes and literal pools.
#define NTR_FONT_GLYPH_INDEX 0x02025CFCu   // Font_GlyphIndex(font+4, code)
#define NTR_FONT_GLYPH_WIDTHS 0x02025D44u  // Font_GlyphWidths(font+4, glyph)
#define NTR_CANVAS_VTABLE_BG 0x020A4834u
#define NTR_CANVAS_VTABLE_OBJ 0x020A4840u
#define NTR_OBJ_SHAPES 0x020A484Cu
// FONT8, RUBI8, FONT12 and FONT12T are kept at this table + offset, as in IE2.
#define NTR_FONT_TABLE 0x020C4638u
#define NTR_FONT_OFFSETS {0x4C, 0x74, 0x80, 0x84}
#define NTR_FONT_NO_LEFT 0x21
#define NTR_FONT_BY_CELL 1

// Discord presence (discord.cpp): the overlay loaded in the main area (the start of
// overlays 0 to 5 in config/ie1en/dsd) says what the player does: the same overlays as the
// French cartridge's, 0 the story, 3 the title screen, 88 the intro video's Mobiclip decoder (its
// own area; checked headless by test_ie1_regions.py). The match's overlay is not measured yet.
#define NTR_PRESENCE_AREA 0x020FC7E0u
#define NTR_PRESENCE_SCREENS {0, Activity::Story}, {3, Activity::Title}
#define NTR_PRESENCE_MOVIE_AREA 0x02174240u
#define NTR_PRESENCE_MOVIE_OVERLAY 88

// No screen names for the session log (NTR_SCREEN_NAMES), no Discord places or match score
// yet: IE1's overlays and data are other ones than IE2's and have not been measured
// (discord.cpp then shows the chapter and team of the save).
// NTR_CHARSET_HIGH (the letters of discord.cpp's place and team names) comes with them; the
// letters themselves are IE2's (config/ie1en/charset.tsv).

// Widescreen touch and the bag icon (wide_touch.cpp), as in game_ie1.h: the same code in main
// (Input_PollTouch 0x0203F0DC, Bag_SetPlace 0x0209B438, Bag_GetPlace 0x0209B448); the touch
// point in BSS and overlay 0 (FieldMenu_OnTouch 0x0210538C, Sprite_SetShown 0x02100338) sit
// 0x560 lower here. Checked byte-for-byte on YEEP.
#define NTR_WIDE_TOUCH_DATA 0x020C45C0u
#define NTR_WIDE_TOUCH_OVERLAY 0u
#define NTR_WIDE_TOUCH_OVERLAY_AT 0x02105588u
#define NTR_WIDE_BAG_OVERLAY 0u
#define NTR_WIDE_BAG_DRAG_RET 0x02105588u
#define NTR_WIDE_BAG_DRAG_TOUCH_REG 8
#define NTR_WIDE_BAG_DRAG_MENU_REG 9
#define NTR_WIDE_BAG_ICON_X 0x104u
#define NTR_WIDE_BAG_PLACE 0x938u
#define NTR_WIDE_BAG_MAX_X 224
#define NTR_WIDE_BAG_RIGHT 30
#define NTR_WIDE_BAG_SPRITE 0xFAu
#define NTR_WIDE_BAG_SET_SHOWN 0x02100338u

// Widescreen 3D sprite/character culling (wide_touch.cpp): NNS_G3dWorldPosToScrPos called
// by Sprite3D_IsOnScreen (0x02095c74) to project 3D sprites into screen coordinates.
#define NTR_WIDE_WORLD_TO_SCR 0x0202BAFCu
