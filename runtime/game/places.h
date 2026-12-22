// Places of the game's memory counted from its objects (objects/<config>.h, generated): one line for
// every cartridge of a game instead of one address per cartridge. Included by
// runtime/src/game_<config>.h. New code uses runtime/game/state.h, which has these by name.
#pragma once

// The current map ("mr01b04"), the last banner's label ("mr01b04_mn") and name, in FieldPlace.
#if NTR_OBJ_GAME == 1
#define NTR_PLACE_MAP (NTR_OBJ_FIELD_PLACE + 0x588u)
#else
#define NTR_PLACE_MAP (NTR_OBJ_FIELD_PLACE + 0x958u)
#endif
#define NTR_PLACE_LABEL (NTR_OBJ_FIELD_PLACE + 0x468u)
#define NTR_PLACE_NAME (NTR_OBJ_FIELD_PLACE + 0x4A8u)

// The goals, ours then theirs, one byte each: shown on the top screen (in the match object), and the
// real count, ahead of it (in the save data). The two teams' names are in the match object.
#if NTR_OBJ_GAME == 1
#define NTR_MATCH_GOALS (NTR_OBJ_MATCH + 0x1188Cu)
#define NTR_MATCH_GOALS_REAL (NTR_OBJ_SAVE_DATA + 0x86u)
#else
#define NTR_MATCH_GOALS (NTR_OBJ_MATCH + 0x11958u)
#define NTR_MATCH_GOALS_REAL (NTR_OBJ_SAVE_DATA + 0x88u)
#endif
#define NTR_MATCH_TEAMS (NTR_OBJ_MATCH + 0x17Cu)
