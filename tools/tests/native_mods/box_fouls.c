/* Test helper (tools/tests/test_button_play.py), not an example: every foul is given as one in the
 * box, so that a match reaches a real penalty: the referee, the placement, the kicker who goes to
 * the ball by himself, the choice of the cell. all_penalties.c only shows that choice. The routine
 * that gives a foul (in ITCM, at the same address in the French IE1 and IE2) reads what the foul is
 * in the match (3: in the box). */
#include <string.h>

#include "ie_mod_api.h"

#define GIVE_FOUL "0x01ff85cc"
#define IN_THE_BOX 3

static const IeModApi* g_api;
static uint32_t g_kind; /* where the match keeps what the foul is */

static int give_foul(IeHookCall* call, void* user) {
    const uint32_t kind = g_api->reg_get(call->cpu, 0) + g_kind;
    (void)user;
    if (g_api->read32(kind)) g_api->write32(kind, IN_THE_BOX);
    return IE_HOOK_CONTINUE;
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    if (api->struct_size < sizeof(IeModApi)) return 1;
    g_api = api;
    g_kind = !strncmp(api->game_id, "ie1", 3) ? 0x118B4u : 0x11980u;
    return api->hook(mod, GIVE_FOUL, IE_HOOK_PRE, give_foul, 0) < 0 ? 2 : 0;
}
