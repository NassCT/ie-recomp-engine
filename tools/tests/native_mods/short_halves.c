/* Test helper (tools/tests/test_native_mods.py), not an example: shortens the first half of the
 * 11-a-side matches, so that a test plays a whole match in a few thousand frames. It patches the
 * game's match rules (data_iz/logic/fr/gamerule.dat, 72 bytes a rule, the first half's length at
 * +0x08: 1 800 in every 11-a-side rule, docs/modding/IE2-DATA.md) through the mod API's file
 * layer (file_read, file_replace), as a data mod would. SHORT_HALF gives the new length (60). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ie_mod_api.h"

#define RULES "data_iz/logic/fr/gamerule.dat"
#define RULE_SIZE 72
#define FIRST_HALF 0x08

static unsigned char g_rules[256 * RULE_SIZE];

IE_MOD_EXPORT int ie_mod_init(const IeModApi* api, IeMod* mod) {
    const char* env = getenv("SHORT_HALF");
    const unsigned half = env ? (unsigned)atoi(env) : 60u;
    int64_t size;
    int i, changed = 0;
    char line[96];
    if (api->struct_size < sizeof(IeModApi)) return 1;
    size = api->file_size(RULES);
    if (size <= 0 || size > (int64_t)sizeof g_rules) return 2;
    if (api->file_read(RULES, g_rules, sizeof g_rules) != size) return 3;
    for (i = 0; (i + 1) * RULE_SIZE <= size; i++) {
        unsigned char* at = g_rules + i * RULE_SIZE + FIRST_HALF;
        if (at[0] + 256 * at[1] != 1800) continue;
        at[0] = (unsigned char)(half & 0xFF);
        at[1] = (unsigned char)(half >> 8);
        changed++;
    }
    if (api->file_replace(mod, RULES, g_rules, (uint32_t)size) != 0) return 4;
    snprintf(line, sizeof line, "first half of %d rules: 1800 -> %u", changed, half);
    api->log(mod, line);
    return 0;
}
