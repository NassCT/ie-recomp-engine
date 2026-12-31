// Unit tests for runtime/src/ie2_online_hooks.cpp (IE2 online hooks, private test) and the parts
// of ie1_online_hooks.cpp they reuse with IE2's tables. Compiled and run by
// tools/tests/test_ie2_online_hooks.py. Every number below was read in IE2's binary or live on
// the French Tempête de Feu (docs/online/IE2-HOOKS.md); no game data.
#include <tuple>
#include <ntr/common.h>
#include <ntr/ie2_online_hooks.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace ntr {
void log_printf(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    va_end(args);
}
}  // namespace ntr

using namespace ntr::online;

namespace {

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

void put_u32(std::vector<uint8_t>& ram, uint32_t addr, uint32_t v) {
    const size_t o = addr - kArm9MainRamBase;
    for (int i = 0; i < 4; i++) ram[o + size_t(i)] = uint8_t(v >> (8 * i));
}

void put_str(std::vector<uint8_t>& ram, uint32_t addr, const char* s) {
    size_t o = addr - kArm9MainRamBase;
    while (*s) ram[o++] = uint8_t(*s++);
    ram[o] = 0;
}

void test_scope() {
    Cartridge c{};
    expect(online_game_of(Cartridge::Ie1Fr) == 1 && online_game_of(Cartridge::Ie1Es) == 1, "scope: IE1 is game 1");
    expect(online_game_of(Cartridge::Ie2FrFire) == 2 && online_game_of(Cartridge::Ie2FrBlizzard) == 2, "scope: IE2 is game 2");
    expect(is_ie2_online_cartridge("BEEF", c) && c == Cartridge::Ie2FrFire, "scope: BEEF");
    expect(is_ie2_online_cartridge("BEBF", c) && c == Cartridge::Ie2FrBlizzard, "scope: BEBF");
    expect(is_ie2_online_cartridge("ie2fr", c) && c == Cartridge::Ie2FrFire, "scope: ie2fr build ID");
    expect(is_ie2_online_cartridge("ie2en", c) && c == Cartridge::Ie2EnFire && is_ie2_online_cartridge("ie2it", c) &&
               c == Cartridge::Ie2ItFire && is_ie2_online_cartridge("ie2es", c) && c == Cartridge::Ie2EsFire, "scope: the other build IDs");
    for (const char* code : {"BEEP", "BEBP", "BEEI", "BEBI", "BEES", "BEBS"}) {
        expect(is_ie2_online_cartridge(code, c) && online_game_of(c) == 2 && !is_online_cartridge(code, c, false) &&
                   is_online_cartridge(code, c, true), "scope: the other European IE2 cartridges, behind the flag too");
    }
    for (const char* other : {"BEEJ", "BEBJ", "YEEJ", "YEEF", ""}) {
        expect(!is_ie2_online_cartridge(other, c), "scope: only the European IE2 cartridges");
    }
    // Behind the flag: refused without it, as before; IE1 never depends on it.
    expect(!is_online_cartridge("BEEF", c, false) && !is_online_cartridge("BEBF", c, false), "scope: IE2 refused without the flag");
    expect(is_online_cartridge("BEEF", c, true) && c == Cartridge::Ie2FrFire, "scope: IE2 accepted with the flag");
    expect(is_online_cartridge("YEEP", c, false) && c == Cartridge::Ie1En, "scope: IE1 without the flag");
    // The test runs without NTR_ONLINE_IE2: the environment form refuses IE2.
    expect(!online_ie2_enabled() && !is_online_cartridge("BEEF", c), "scope: NTR_ONLINE_IE2 unset, IE2 refused");
    expect(is_online_cartridge("YEEF", c) && c == Cartridge::Ie1Fr, "scope: IE1 unchanged");
}

void test_tables() {
    const Ie1OverworldAddresses a = ie2_overworld_addresses(Cartridge::Ie2FrFire);
    const Ie1OverworldAddresses b = ie2_overworld_addresses(Cartridge::Ie2FrBlizzard);
    expect(a.place_map_str_addr == 0x020D44B8u && b.place_map_str_addr == a.place_map_str_addr, "tables: map name (NTR_PLACE_MAP)");
    expect(a.char_mgr_ptr_addr == 0x020C4614u, "tables: CharacterManager pointer");
    expect(a.event_running_addr == 0x020D97B8u + 0x6A88u && a.event_state_addr == 0x020D97B8u + 0x6A9Cu, "tables: event script manager");
    expect(a.scene_mgr_ptr_addr == 0x020C44F0u, "tables: g_app + 0x30");
    expect(a.g3d_glb_addr == 0x020BF338u, "tables: NNS_G3dGlb");
    expect(a.presence_overlay_area == 0x020FCE40u && a.movie_overlay_area == 0x02178740u && a.movie_overlay_id == 95,
           "tables: overlays of game_ie2fr.h");
    expect(a.char_mgr_party_handles_offset == 0x28u && a.char_mgr_party_count_offset == 0x38u &&
               a.char_mgr_entities_offset == 0x40u,
           "tables: IE2's CharacterManager header");
    expect(a.field_hud_scene_id == 0x83u && a.field_alt_scene_id == 0x82u, "tables: field scenes");
    expect(a.area_id_addr == 0 && a.chapter_addr == 0, "tables: no area byte (the map name is used)");
    for (uint32_t addr : {a.place_map_str_addr, a.char_mgr_ptr_addr, a.event_running_addr, a.event_state_addr,
                          a.scene_mgr_ptr_addr, a.g3d_glb_addr}) {
        expect(addr >= kArm9MainRamBase && addr < kArm9MainRamEnd && addr % 4 == 0,
               "tables: addresses in main RAM, aligned");
    }
    // The other languages: the same table, lower.
    for (const auto& [fire, blizzard, shift] : {std::tuple{Cartridge::Ie2EnFire, Cartridge::Ie2EnBlizzard, 0x620u},
                                                std::tuple{Cartridge::Ie2ItFire, Cartridge::Ie2ItBlizzard, 0x3C0u},
                                                std::tuple{Cartridge::Ie2EsFire, Cartridge::Ie2EsBlizzard, 0x1E0u}}) {
        for (Cartridge cart : {fire, blizzard}) {
            const Ie1OverworldAddresses o = online_overworld_addresses(cart);
            expect(ie2_bss_shift(cart) == shift && o.place_map_str_addr == a.place_map_str_addr - shift &&
                       o.char_mgr_ptr_addr == a.char_mgr_ptr_addr - shift && o.scene_mgr_ptr_addr == a.scene_mgr_ptr_addr - shift &&
                       o.event_running_addr == a.event_running_addr - shift && o.g3d_glb_addr == a.g3d_glb_addr - shift &&
                       o.presence_overlay_area == a.presence_overlay_area - shift && o.movie_overlay_area == a.movie_overlay_area - shift &&
                       o.field_alt_scene_id == a.field_alt_scene_id, "tables: another language");
            const Ie1SaveAddresses save = ie1_save_addresses(cart), french = ie1_save_addresses(Cartridge::Ie2FrFire);
            expect(save.manager_addr == french.manager_addr - shift && save.slot_addr == french.slot_addr - shift &&
                       save.save_fn == french.save_fn && save.poll_fn == french.poll_fn, "tables: the save in another language");
        }
    }
    const Ie1BootAddresses boot = ie2_boot_addresses(Cartridge::Ie2FrFire);
    expect(boot.app_addr == 0x020C44C0u, "tables: boot (g_app)");
    // The generic forms pick the right game; IE1's tables are untouched.
    expect(online_overworld_addresses(Cartridge::Ie2FrFire).char_mgr_ptr_addr == a.char_mgr_ptr_addr, "tables: generic IE2");
    const Ie1OverworldAddresses ie1 = online_overworld_addresses(Cartridge::Ie1Fr);
    expect(ie1.char_mgr_ptr_addr == 0x020C4C2Cu && ie1.char_mgr_entities_offset == kIe1CharMgrEntitiesOffset &&
               ie1.field_alt_scene_id == kIe1FieldHudSceneId,
           "tables: generic IE1 unchanged");
    expect(online_boot_addresses(Cartridge::Ie1Fr).app_addr == 0x020C4B00u, "tables: IE1 g_app");
}

// A RAM image laid out as on the Ehime street (live, BEEF): leader Mark (handle 0x100) in slot 0,
// three followers stacked on him, the field scene, no event.
struct Ie2Ram {
    std::vector<uint8_t> ram = std::vector<uint8_t>(kArm9MainRamSize, 0);
    Ie1OverworldAddresses a = ie2_overworld_addresses(Cartridge::Ie2FrFire);
    static constexpr uint32_t kMgr = 0x02187880u;
    static constexpr uint32_t kScene = 0x0219B780u;
    Ie2Ram() {
        put_str(ram, a.place_map_str_addr, "mr12b03");
        put_u32(ram, a.char_mgr_ptr_addr, kMgr);
        put_u32(ram, kMgr + 0x28, 0x100);
        put_u32(ram, kMgr + 0x2C, 0xB00);
        put_u32(ram, kMgr + 0x30, 0x300);
        put_u32(ram, kMgr + 0x34, 0x500);
        put_u32(ram, kMgr + 0x38, 4);
        const uint32_t handles[4] = {0x100, 0x500, 0xB00, 0x300};
        for (uint32_t s = 0; s < 4; s++) {
            const uint32_t e = kMgr + 0x40 + s * kIe1CharEntityStride;
            put_u32(ram, e + kIe1EntityHandleOffset, handles[s]);
            put_u32(ram, e + kIe1EntityAnimIdOffset, kIe1AnimIdIdle);
            put_u32(ram, e + kIe1EntityPosXOffset, 0x5330 - s * 0x10);
            put_u32(ram, e + kIe1EntityPosYOffset, 0xFFFFEB30u);
            put_u32(ram, e + kIe1EntityPosZOffset, 0xFFFFF800u);
        }
        put_u32(ram, kMgr + 0x40 + kIe1EntityFacingOffset, 1);  // NE (byte)
        put_u32(ram, a.scene_mgr_ptr_addr, kScene);
        put_u32(ram, kScene + kIe1SceneMgrSubSceneIdOffset, 0x83);
    }
    Arm9RamView view() const {
        Arm9RamView v;
        v.main_ram = ram.data();
        v.main_ram_size = ram.size();
        v.active_main_overlay = 0;
        v.active_movie_overlay = 94;
        return v;
    }
};

void test_reader() {
    Ie2Ram r;
    Ie1OverworldSnapshot s;
    expect(read_ie1_overworld_from_ram(r.view(), r.a, s) && s.in_overworld && s.has_coordinates && !s.busy,
           "reader: IE2 free overworld");
    expect(s.map_code == "mr12b03" && s.map_id == map_code_to_id("mr12b03", 0), "reader: map from its name");
    expect(std::fabs(s.x - 0x5330 / 4096.0f) < 1e-4f && std::fabs(s.y + 0x14D0 / 4096.0f) < 1e-4f &&
               std::fabs(s.z + 0.5f) < 1e-4f && s.dir == 1 && s.anim == 0,
           "reader: the leader's position and facing");
    uint32_t leader = 0;
    expect(resolve_ie1_player_entity(r.view(), r.a, leader) && leader == Ie2Ram::kMgr + 0x40, "reader: leader in slot 0");
    // IE1's layout on IE2's memory finds no leader: the header offsets matter.
    expect(!resolve_ie1_player_entity(r.view(), r.a.char_mgr_ptr_addr, leader), "reader: IE1 layout does not fit IE2");

    // Walking east: 0xC351 at 0x140 (fx32) is a walk.
    put_u32(r.ram, Ie2Ram::kMgr + 0x40 + kIe1EntityAnimIdOffset, kIe1AnimIdMove);
    put_u32(r.ram, Ie2Ram::kMgr + 0x40 + kIe1EntitySpeedOffset, 0x140);
    expect(read_ie1_overworld_from_ram(r.view(), r.a, s) && s.anim == 1, "reader: walking");

    // The field's other scene is still the field; the menu (0x8D) and a dialogue are busy.
    put_u32(r.ram, Ie2Ram::kScene + kIe1SceneMgrSubSceneIdOffset, 0x82);
    expect(read_ie1_overworld_from_ram(r.view(), r.a, s) && !s.busy, "reader: scene 0x82 is the free field");
    put_u32(r.ram, Ie2Ram::kScene + kIe1SceneMgrSubSceneIdOffset, 0x8D);
    expect(read_ie1_overworld_from_ram(r.view(), r.a, s) && s.busy, "reader: the X menu is busy");
    put_u32(r.ram, Ie2Ram::kScene + kIe1SceneMgrSubSceneIdOffset, 0x83);
    put_u32(r.ram, r.a.event_running_addr, 1);
    put_u32(r.ram, r.a.event_state_addr, 2);
    expect(read_ie1_overworld_from_ram(r.view(), r.a, s) && s.busy, "reader: a dialogue is busy");

    // Not the overworld: the title (3), a video (95).
    Arm9RamView v = r.view();
    v.active_main_overlay = 3;
    expect(!read_ie1_overworld_from_ram(v, r.a, s), "reader: title screen");
    v = r.view();
    v.active_movie_overlay = 95;
    expect(!read_ie1_overworld_from_ram(v, r.a, s), "reader: video");
}

// When a map opens IE2 stacks the followers on the leader: four characters stand on the feet
// (live polygons, BEEF, Ehime). The leader is the one at the feet' depth (polygon ID 9).
void test_stacked_party_billboard() {
    const Ie1ScreenPoint foot{127.5f, 95.5f, 28.499f};
    auto poly = [](float x0, float x1, float y0, float y1, float w, uint32_t tex, uint32_t pal, uint32_t attr) {
        Ie1FramePolygon p;
        p.min_x = x0, p.max_x = x1, p.min_y = y0, p.max_y = y1, p.mean_w = w, p.teximage = tex, p.palette = pal, p.attr = attr;
        return p;
    };
    const std::vector<Ie1FramePolygon> polys = {
        poly(112.1f, 143.9f, 65.3f, 97.0f, 116740, 0x2D204480, 0xB1, 0x091E38C0),  // leader, ID 9
        poly(112.1f, 143.9f, 65.3f, 97.0f, 116740, 0x2D2044C0, 0xB3, 0x091E38C0),
        poly(112.0f, 143.8f, 64.5f, 96.1f, 116930, 0x2D204500, 0xB5, 0x0A1E38C0),  // followers
        poly(112.0f, 143.8f, 64.5f, 96.1f, 116930, 0x2D204540, 0xB7, 0x0A1E38C0),
        poly(111.8f, 143.6f, 64.9f, 96.6f, 116816, 0x2D204580, 0xB9, 0x0B1E38C0),
        poly(111.8f, 143.6f, 64.9f, 96.6f, 116816, 0x2D2045C0, 0xBB, 0x0B1E38C0),
        poly(111.6f, 143.4f, 63.8f, 95.5f, 116842, 0x2D204600, 0xBD, 0x0C1E38C0),
        poly(111.6f, 143.4f, 64.8f, 96.5f, 116840, 0x2D204640, 0xBF, 0x0C1E38C0),
        poly(112.1f, 158.7f, 77.6f, 96.6f, 118738, 0x2D204480, 0xB1, 0x300830C0),  // shadows
        poly(112.1f, 158.7f, 77.6f, 96.6f, 118738, 0x2D2044C0, 0xB3, 0x300830C0),
        poly(112.0f, 158.6f, 76.8f, 95.8f, 118926, 0x2D204500, 0xB5, 0x300830C0),
    };
    const std::vector<size_t> group = select_ie1_leader_billboard(polys, foot);
    expect(group == std::vector<size_t>({0, 1, 8, 9}), "billboard: the leader of a stacked party, with its shadow");
}

// The automatic online save on IE2 (docs/online/IE2-HOOKS.md, section 6): the field menu's
// « Sauvegarde » call in overlay 51, one table for Feu and Glace.
void test_autosave_table() {
    const Ie1SaveAddresses fire = ie1_save_addresses(Cartridge::Ie2FrFire);
    const Ie1SaveAddresses ice = ie1_save_addresses(Cartridge::Ie2FrBlizzard);
    expect(fire.mapped() && ice.mapped(), "autosave: IE2 mapped");
    expect(fire.manager_addr == 0x020C4BD0u && fire.slot_addr == 0x020CA878u, "autosave: IE2 manager and slot byte");
    expect(fire.save_fn == 0x0203838Cu && fire.poll_fn == 0x02038CDCu, "autosave: IE2 Save and Poll");
    expect(kIe2SaveGameFn == fire.save_fn && kIe2SavePollFn == fire.poll_fn, "autosave: IE2 constants");
    expect(fire.manager_addr == ice.manager_addr && fire.slot_addr == ice.slot_addr && fire.save_fn == ice.save_fn &&
               fire.poll_fn == ice.poll_fn,
           "autosave: Feu and Glace share one table");
    const Ie1SaveAddresses ie1 = ie1_save_addresses(Cartridge::Ie1Fr);
    expect(ie1.save_fn != fire.save_fn && ie1.poll_fn != fire.poll_fn && ie1.manager_addr != fire.manager_addr,
           "autosave: IE2 never calls IE1's addresses");
    // The policy is the same object: a calm IE2 overworld saves after the settle frames.
    Ie1AutoSave p;
    p.start(10);
    Ie1AutoSaveInput in;
    in.story_mode = in.in_overworld = in.has_coordinates = true;
    in.map_id = 1202;
    bool started = false;
    for (int f = 0; f < 200 && !started; f++) started = p.tick(in);
    expect(started, "autosave: due on IE2's calm overworld");
    p.on_started(0);
    p.on_polled(0);
    expect(p.take_outcome() == Ie1AutoSave::Outcome::Saved && p.saves() == 1, "autosave: IE2 save done");
}

}  // namespace

int main() {
    test_scope();
    test_tables();
    test_reader();
    test_stacked_party_billboard();
    test_autosave_table();
    if (g_failures == 0) {
        std::printf("ok\n");
        return 0;
    }
    std::printf("%d failure(s)\n", g_failures);
    return 1;
}
