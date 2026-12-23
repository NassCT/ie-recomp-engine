/* Test helper (tools/tests/test_button_play.py), not an example: every foul counts as one in the
 * box, so that a match gives a penalty to test the choice of the goal's cell for the shooter and the
 * keeper. The game's "is this zone of the pitch a box" (its two boxes are zones 4 and 8) always
 * says yes. */
#include <string.h>

#include "ie_mod_api.h"

static const IeModApi* g_api;

static int in_the_box(IeHookCall* call, void* user) {
    (void)user;
    g_api->reg_set(call->cpu, 0, 1);
    return 0;
}

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    const char* target = !strcmp(api->game_id, "ie1jp")      ? "0x02062c28"
                         : !strncmp(api->game_id, "ie1", 3) ? "0x0206c80c"
                                                            : "0x0206d5d8";
    if (api->struct_size < sizeof(IeModApi)) return 1;
    g_api = api;
    return api->hook(mod, target, IE_HOOK_REPLACE, in_the_box, 0) < 0 ? 2 : 0;
}
