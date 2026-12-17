// Inazuma Eleven (YEEF, French): engine data addresses (see game.h). Found from IE2's
// (game_ie2fr.h) by the same functions (tools/port_names.py) and their literal pools.
// The code of IE1 is the same as IE2's engine; its overlays are other ones.
#pragma once

// DS Protect (1.28) lives in overlay 90 (config/ie1/dsprot.tsv): mods may not replace it (mods.cpp).
#define NTR_PROTECTED_OVERLAY 90u

// Cooperative tasks (runtime/src/task.cpp), from the literal pool of Task_Exit: current task
// index, then the saved sp of each task.
#define NTR_TASK_CURRENT 0x020FCCB0u
#define NTR_TASK_SP 0x020FCCB4u

// Mobiclip decoder blob (config/ie1/code_blobs.tsv, ov088), run in the interpreter (hle.cpp).
#define NTR_MOBICLIP_BLOB 0x0217A534u

// NitroSDK heap table OSi_HeapInfo[arena], from the literal pool of OS_AllocFromHeap: the
// state dump reports the free memory of the main arena's heaps (diag.cpp).
#define NTR_OS_HEAP_INFO 0x020BB8F8u

// HD text (text_hd.cpp): the font functions and objects of the engine, the same functions as
// IE2's (game_ie2fr.h), found by their sizes and literal pools.
#define NTR_FONT_GLYPH_INDEX 0x02025CFCu   // Font_GlyphIndex(font+4, code)
#define NTR_FONT_GLYPH_WIDTHS 0x02025D44u  // Font_GlyphWidths(font+4, glyph)
#define NTR_CANVAS_VTABLE_BG 0x020A4830u
#define NTR_CANVAS_VTABLE_OBJ 0x020A483Cu
#define NTR_OBJ_SHAPES 0x020A4848u
// FONT8, RUBI8, FONT12 and FONT12T are kept at this table + offset, as in IE2.
#define NTR_FONT_TABLE 0x020C4B98u
#define NTR_FONT_OFFSETS {0x4C, 0x74, 0x80, 0x84}
#define NTR_FONT_NO_LEFT 0x21
#define NTR_FONT_BY_CELL 1

// Discord presence (discord.cpp): the overlay loaded in the main area (0x020FCD40 in IE1, the
// start of overlays 0 to 5 in config/ie1/dsd) says what the player does. Checked headless:
// overlay 0 is the story (a save continued on the school grounds), 3 the title screen
// (test_ie1_boot.py), 88 the intro video's Mobiclip decoder (its own area, 0x021747A0). The
// match's overlay is not measured yet.
#define NTR_PRESENCE_AREA 0x020FCD40u
#define NTR_PRESENCE_SCREENS {0, Activity::Story}, {3, Activity::Title}
#define NTR_PRESENCE_MOVIE_AREA 0x021747A0u
#define NTR_PRESENCE_MOVIE_OVERLAY 88

// No screen names for the session log (NTR_SCREEN_NAMES), no Discord places or match score
// yet: IE1's overlays and data are other ones than IE2's and have not been measured
// (discord.cpp then shows the chapter and team of the save).
// NTR_CHARSET_HIGH (the letters of discord.cpp's place and team names) comes with them; the
// letters themselves are IE2's (config/ie1/charset.tsv).

// Widescreen touch (wide_touch.cpp): Input_PollTouch (0x0203F0DC) polls the touch screen each
// frame into a ring of 3 TPData (0x020C4B60) and copies the last good one to NTR_WIDE_TOUCH_DATA,
// which func_0203f248 hands to the screen touch listeners.
#define NTR_WIDE_TOUCH_DATA 0x020C4B20u
// The wide x is taken only while overlay 0 (the story: the field) is loaded, and lent only to a
// touch that began on the bag icon (the field's walk stores x as 8 bits in ov000 0x02110F34).
#define NTR_WIDE_TOUCH_OVERLAY 0u
#define NTR_WIDE_TOUCH_OVERLAY_AT 0x02105AE8u
// The bag icon of the exploration screen (wide_touch.cpp): FieldMenu_OnTouch (ov000 0x021058EC,
// menu in r9, touch point in r8) calls Bag_SetPlace (0x0209B438) from NTR_WIDE_BAG_DRAG_RET with
// x clamped to 1..NTR_WIDE_BAG_MAX_X, keeping it at menu + NTR_WIDE_BAG_ICON_X; Bag_GetPlace
// (0x0209B448) reads base (0x020D4280) + NTR_WIDE_BAG_PLACE.
#define NTR_WIDE_BAG_OVERLAY 0u
#define NTR_WIDE_BAG_DRAG_RET 0x02105AE8u
#define NTR_WIDE_BAG_DRAG_TOUCH_REG 8
#define NTR_WIDE_BAG_DRAG_MENU_REG 9
#define NTR_WIDE_BAG_ICON_X 0x104u
#define NTR_WIDE_BAG_PLACE 0x938u
#define NTR_WIDE_BAG_MAX_X 224
#define NTR_WIDE_BAG_RIGHT 30
// The icon's sprite: menu + NTR_WIDE_BAG_SPRITE (x at + 0xA, shown flag at + 8); Sprite_SetShown
// (ov000 0x02100898: r0 the sprite, r1 shown) rebuilds it from x, y when shown.
#define NTR_WIDE_BAG_SPRITE 0xFAu
#define NTR_WIDE_BAG_SET_SHOWN 0x02100898u

// Widescreen 3D sprite/character culling (wide_touch.cpp): NNS_G3dWorldPosToScrPos called
// by Sprite3D_IsOnScreen (0x02095c74) to project 3D sprites into screen coordinates.
#define NTR_WIDE_WORLD_TO_SCR 0x0202BAFCu
