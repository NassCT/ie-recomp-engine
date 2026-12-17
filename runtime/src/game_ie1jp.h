// Inazuma Eleven (YEEJ, Japanese, 2008): engine data addresses (see game.h).
// NitroSDK 4.2 (relstep 30001), 68 overlays, no DS Protect, pure Shift-JIS text,
// Mobiclip decoder embedded in main ARM9 .rodata.
#pragma once

// No DS Protect overlay on YEEJ (NitroSDK 4.2): leave NTR_PROTECTED_OVERLAY undefined.

// NitroSDK 4.2 OS_IrqHandler ITCM literal pool entries (thread.cpp):
// 0x01FF8060 -> OS_IRQTable (0x027E0000), 0x01FF81D4 -> OSi_IrqThreadQueue (0x027E0060),
// 0x01FF81D8 -> OSi_ThreadInfo (0x020B8168).
#define NTR_ITCM_IRQ_TABLE_POOL 0x01FF8060u
#define NTR_ITCM_IRQ_QUEUE_POOL 0x01FF81D4u
#define NTR_ITCM_THREAD_INFO_POOL 0x01FF81D8u

// NitroSDK 4.2 CARDi_ReadRomWithCPU(CARDRomStat* p) reads src/dst/len from cardi_common
// (+0x1C/+0x20/+0x24) rather than from registers (hle.cpp).
#define NTR_CARDI_COMMON 0x020BA220u

// No cooperative Task_* coroutine scheduler in the 2008 Japanese build (unused).
#define NTR_TASK_CURRENT 0u
#define NTR_TASK_SP 0u

// Mobiclip decoder blob embedded in main ARM9 (config/ie1jp/code_blobs.tsv), run in the
// interpreter (hle.cpp).
#define NTR_MOBICLIP_BLOB 0x0209F580u

// NitroSDK heap table OSi_HeapInfo[arena], from the literal pool of OS_AllocFromHeap
// (0x02002C4C): the state dump reports the free memory of the main arena's heaps (diag.cpp).
#define NTR_OS_HEAP_INFO 0x020B83C8u

// HD text (text_hd.cpp): the font functions and objects of the engine, verified from
// Font_GlyphIndex (0x0201B1C8), NNS_G2dCharCanvasDrawChar (0x0201C0CC), and Fonts_Load (0x020384A0).
#define NTR_FONT_GLYPH_INDEX 0x0201B1C8u   // Font_GlyphIndex(font+4, code)
#define NTR_FONT_GLYPH_WIDTHS 0x0201B210u  // Font_GlyphWidths(font+4, glyph)
#define NTR_CANVAS_VTABLE_BG 0x02098F2Cu
#define NTR_CANVAS_VTABLE_OBJ 0x02098F38u
#define NTR_OBJ_SHAPES 0x02098F44u
// FONT8, RUBI8, FONT12 and FONT12T are stored at 0x020C82A0 + {0x18, 0x30, 0x74, 0x24} in Fonts_Load.
#define NTR_FONT_TABLE 0x020C82A0u
#define NTR_FONT_OFFSETS {0x18, 0x30, 0x74, 0x24}
#define NTR_FONT_NO_LEFT 0x21
#define NTR_FONT_BY_CELL 1

// Discord presence (discord.cpp): the overlay loaded in the main area (0x020FE6C0, start of
// overlays 0..14 in config/ie1jp/dsd). Verified on live boot & disassembly: 0 story, 1 match,
// 3 title, 4 movie.
#define NTR_PRESENCE_AREA 0x020FE6C0u
#define NTR_PRESENCE_SCREENS {0, Activity::Story}, {1, Activity::Match}, {3, Activity::Title}, {4, Activity::Movie}

// The match: display goals (ours, theirs, one byte each) at MatchObj (0x020DB6F0) + 0x150BC,
// copied from the authoritative counts at NTR_MATCH_GOALS_REAL (0x020C99A0 + 0x26, read by
// func_0204b448) by func_0206171c. The two teams sit at MatchObj + 0x164 (func_02060de4:
// r0 + 0x164 + (team << 6)), 64 bytes apiece. Pure Shift-JIS build: NTR_CHARSET_HIGH and
// NTR_PLACE_* remain undefined (FieldPlace 0x020D015C, map string 0x020D03D4), so Discord
// reports live match scores ("0 - 0") cleanly without mojibake.
#define NTR_MATCH_GOALS 0x020F07ACu
#define NTR_MATCH_GOALS_REAL 0x020C99C6u
#define NTR_MATCH_TEAMS 0x020DB854u
#define NTR_MATCH_TEAM_SIZE 0x40u
#define NTR_MATCH_TEAM_NAME 32

// Widescreen 3D sprite/character culling (wide_touch.cpp): NNS_G3dWorldPosToScrPos called
// by Sprite3D_IsOnScreen (0x0207eee8) to project 3D sprites into screen coordinates.
#define NTR_WIDE_WORLD_TO_SCR 0x0208CE60u

// Widescreen touch & bag (wide_touch.cpp): intentionally left undefined on YEEJ.
// Verified in ARM9/ov000 disassembly: Input_PollTouch (0x020393C8) writes TPData to 0x020FB620,
// but the 2008 Japanese release lacks EU IE1's draggable bag icon (backported from IE2):
// FieldMenu_Init (ov000 0x021048FC) places button 0x18 at fixed (224, 0) with no Bag_GetPlace,
// and FieldMenu_OnTouch (ov000 0x02105DC4) only handles tap (event == 2) with no drag branch
// or Bag_SetPlace. Keeping NTR_WIDE_TOUCH_* / NTR_WIDE_BAG_* undefined avoids field regressions.
