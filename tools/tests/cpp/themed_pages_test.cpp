// The menu's pages in the four looks of [video] theme (runtime/ui/themed_*.h), drawn offscreen with made-up players and
// things, in the six languages, wide and 4:3: what each area of a page needs can be clicked, every mode is drawn, nothing
// asks for an area that another page would take. Compiled and run by tools/tests/test_themed_pages.py when ntr-ui is built.
//
//   themed_pages_test SETTINGS.ini [FOLDER]    FOLDER: a picture of each page, look and shape there
#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include <ntr/common.h>
#include <ntr/native_binder.h>
#include <ntr/native_blog.h>
#include <ntr/native_equipment.h>
#include <ntr/native_formation.h>
#include <ntr/native_help.h>
#include <ntr/native_index.h>
#include <ntr/native_records.h>
#include <ntr/native_results.h>
#include <ntr/native_save.h>
#include <ntr/native_shirts.h>
#include <ntr/native_shop.h>
#include <ntr/native_tally.h>
#include <ntr/native_techniques.h>
#include <ntr/ui.h>
#include <imgui.h>

namespace ntr {
struct TracedLetter;
const TracedLetter* text_game_letter(char32_t, bool) { return nullptr; }
const TracedLetter* text_mod_letter(char32_t) { return nullptr; }
namespace window_text {
struct Letter {
    SDL_Texture* picture = nullptr;
    float x = 0, y = 0, w = 0, h = 0;
};
Letter letter(SDL_Renderer*, const TracedLetter&, float, float) { return {}; }
}  // namespace window_text
void log_printf(const char*, ...) {}
bool native_pages_exist() { return true; }
int field_menu_area(const std::vector<int>&) { return 0; }
}  // namespace ntr

namespace {

using namespace ntr;

int g_failed = 0;
void fail(const std::string& what) {
    if (g_failed++ < 40) std::fprintf(stderr, "FAIL: %s\n", what.c_str());
}

SDL_Window* g_window = nullptr;
SDL_Renderer* g_renderer = nullptr;
Config g_config;

struct Drawn {
    const char* name;
    std::set<int> needed;  // the areas a click has to reach
    std::function<int(PageTheme, const ui::PageMouse&)> draw;
};

int draw(const Drawn& page, PageTheme theme, const ui::PageMouse& mouse, const char* picture = nullptr) {
    const SDL_Rect corner{0, 0, 1, 1};
    SDL_SetRenderClipRect(g_renderer, picture ? nullptr : &corner);  // a click needs no picture
    SDL_SetRenderDrawColor(g_renderer, 255, 0, 255, 255);  // never seen: a page covers the window
    SDL_RenderClear(g_renderer);
    ui::begin_frame();
    const int area = page.draw(theme, mouse);
    if (picture) ui::end_frame(g_renderer);
    else ImGui::EndFrame();
    if (picture) {
        SDL_Surface* s = SDL_RenderReadPixels(g_renderer, nullptr);
        if (s) {
            const SDL_PixelFormatDetails* const f = SDL_GetPixelFormatDetails(s->format);
            for (int y = 0; y < s->h; y += 7)
                for (int x = 0; x < s->w; x += 7) {
                    Uint8 r, g, b;
                    Uint32 value = 0;
                    SDL_memcpy(&value, static_cast<Uint8*>(s->pixels) + y * s->pitch + x * f->bytes_per_pixel, f->bytes_per_pixel);
                    SDL_GetRGB(value, f, nullptr, &r, &g, &b);
                    if (r == 255 && !g && b == 255) return fail(std::string(page.name) + ": the game shows through"), SDL_DestroySurface(s), area;
                }
            if (*picture) SDL_SaveBMP(s, picture);
            SDL_DestroySurface(s);
        }
    }
    if (picture) SDL_RenderPresent(g_renderer);
    else SDL_FlushRenderer(g_renderer);
    return area;
}

const char* const kLong = "Super chaussures d'entraînement de légende";
TeamPlayer player(int i) {
    static const char* const names[] = {"Mark", "Jude", "Nathan", "Bobby", "Wolfgang", "Kevin", "Scotty", "Hurley Kane", "Maxwell"};
    TeamPlayer p;
    p.uid = 100 + i, p.name = names[i % 9], p.position = 1 + (i + 3) % 4, p.element = 1 + i % 4, p.level = 20 + i, p.captain = i == 0, p.locked = i == 3;
    return p;
}
TeamTechnique technique(int i) {
    TeamTechnique t;
    t.name = i % 3 ? "Main céleste" : "Tornade de feu inversée Z", t.kind = 1 + i % 5, t.element = i % 5, t.cost = 12 + 7 * i, t.level = i % 4, t.sign = "\0LCB"[i % 4];
    return t;
}

EquipView equipment(EquipMode mode, bool keeper) {
    EquipView v;
    v.ready = true, v.mode = mode, v.count = kEquipPlayers, v.player = 1, v.keeper = keeper, v.slot = keeper ? 3 : 1, v.lines = 12, v.scroll = 2, v.line = 4;
    for (int i = 0; i < kEquipPlayers; i++) v.players[i] = player(i);
    for (int i = 0; i < 4; i++) v.worn[i] = {i + 1, i == 2 ? kLong : "Bracelet de force", 22 + i, 1, {}};
    for (int i = 0; i < kEquipLines; i++) v.shown[i] = {i + 9, i % 2 ? kLong : "Pendentif", 22 + i % 4, 1 + i, {i, 0, -3, i % 3 ? 0 : 12, 0, 0, 5, i == 5 ? 20 : 0, 0}};
    for (int i = 0; i < kEquipStats; i++) v.stats[i] = 30 + i * 9, v.change[i] = i % 3 - 1;
    v.about = "Des chaussures très légères, faites pour les joueurs\nqui courent sans jamais s'arrêter.", v.can_take_off = true, v.option = 1;
    return v;
}

TechView techniques(TechMode mode) {
    TechView v;
    v.ready = true, v.mode = mode, v.count = kTechPlayers, v.player = 2, v.tp = 80, v.tp_max = 143, v.lines = 20, v.scroll = 3, v.line = 5, v.slot = mode == TechMode::Forget ? 4 : 1, v.other_form = true;
    for (int i = 0; i < kTechPlayers; i++) v.players[i] = player(i);
    for (int i = 0; i < kTechSlots; i++) v.slots[i] = {i != 3 && i != 5, technique(i), i == 1 ? 2 : i == 2 ? 1 : 0, true, {i == 1 ? 4 : -1, -1}, {i != 2, true}};
    for (int i = 0; i < kTechLines; i++) v.shown[i] = {true, technique(i + 1), i % 3 + 1, 0, TechCan(i == 2 ? 0 : i % 3)};
    for (int i = 0; i <= kTechPlayers; i++) v.can_mate[i] = i % 3 != 1;
    v.about = "Un arrêt puissant qui bloque les tirs grâce à une main géante.", v.learning = "Tornade de feu inversée Z", v.forgetting = "Main céleste", v.mate = 3;
    return v;
}

FormationView formation(FormMode mode, bool challenge) {
    FormationView v;
    v.ready = true, v.mode = mode, v.name = "Diamant 4-4-2", v.about = "Une formation équilibrée\npour tous les matchs", v.pitch = challenge ? 4 : kFormEleven;
    if (challenge) v.team = "Défi";
    for (int i = 0; i < kFormPlaces; i++) v.players[i] = player(i), v.fp[i] = 40 + i * 3, v.fp_max[i] = 90;
    constexpr int x[] = {80, 30, 60, 100, 130, 30, 60, 100, 130, 60, 100}, y[] = {160, 140, 145, 145, 140, 110, 115, 115, 110, 70, 70};
    for (size_t i = 0; i < 11; i++) v.next.x[i] = decltype(v.next.x[0] + 0)(x[i]), v.next.y[i] = decltype(v.next.y[0] + 0)(y[i]), v.next.role[i] = uint8_t(!i ? 1 : i < 5 ? 2 : i < 9 ? 3 : 4);
    v.now = v.next;
    if (mode == FormMode::Shapes) v.changes = true, v.now.y[9] = 100, v.now.x[5] = 90;
    if (mode == FormMode::Carry) {
        v.carried = 2, v.place = 6;
        for (int i = 0; i < kFormPlaces; i++) v.players[i].rated = true, v.players[i].gain = i - 6;
    }
    for (int i = 0; i < kFormShown; i++) {
        v.shown[i].item = i + 1, v.shown[i].name = i % 2 ? "Formation de base" : "Défense en papillon";
        for (int k = 0; k < kFormEleven; k++) v.shown[i].at[k] = {float(k) / 10, float(k * 3 % 11) / 10};
    }
    for (int i = 0; i < 3; i++) v.strength[i] = 40, v.strength_after[i] = 38 + 3 * i;
    v.count = 17, v.line = 3, v.current = 1, v.key = 5, v.other_form = true, v.can_players = true, v.option = 2;
    return v;
}

ShopView shop(ShopKind kind, ShopMode mode, bool selling = false) {
    ShopView v;
    v.ready = true, v.name = "Magasin de sport Inazuma", v.selling = selling, v.mode = mode, v.kind = kind, v.count = 14, v.scroll = 1, v.line = 3, v.money = 123456, v.total = 5400, v.amount = 12, v.most = 40, v.money_word = "Motivation";
    for (int i = 0; i < kShopLines; i++) {
        v.shown[i].item = i + 1, v.shown[i].name = i % 2 ? kLong : "Eau minérale", v.shown[i].kind = kind == ShopKind::Manual ? 15 : kind == ShopKind::Worn ? 22 : 1, v.shown[i].count = i % 3 * 4, v.shown[i].price = 150 * (i + 1), v.shown[i].fresh = i % 3 == 0;
        if (kind == ShopKind::Manual) v.shown[i].teaches = technique(i);
    }
    v.chosen = v.shown[2], v.about = "Une bouteille d'eau bien fraîche. Rend quelques PE.", v.points = 25;
    for (int i = 0; i < kShopPlayers; i++) {
        ShopPlayer& p = v.players[i];
        p.who = player(i), p.fp = 20 + i * 4, p.fp_max = 90, p.tp = 90 - i * 3, p.tp_max = 100, p.gain_fp = i % 4 ? 25 : 0, p.can = i % 4 != 0, p.has = i % 5 == 1;
        p.change[2] = 12 - i, p.change[6] = i, p.change[3] = -11;
    }
    return v;
}

SaveView save(SaveStep step, bool any, int since) {
    SaveView v;
    v.ready = true, v.step = step, v.any = any, v.since = since;
    for (SaveCard* c : {&v.now, &v.last}) {
        c->player = "Joueur", c->team = "Raimon", c->chapter = 9, c->hours = 27, c->minutes = 5, c->level = 34, c->members = 88;
        for (int i = 0; i < kSaveFaces; i++) c->faces[i] = player(i);
    }
    return v;
}

BlogView blog(bool long_text) {
    BlogView v;
    v.ready = true, v.count = 20, v.fresh = 3, v.line = 2, v.scroll = 1;
    for (int i = 0; i < kBlogLines; i++) v.shown[i] = {i % 2 ? "Le grand match contre la Royal Academy !" : "Bonjour", i % 3 == 0, player(i)};
    v.title = "Le grand match contre la Royal Academy !", v.author = player(2), v.reader = player(4);
    v.text = "On a gagné ! Toute l'équipe s'est entraînée très dur sous la pluie pour en arriver là.", v.comment = "Bravo à tous, continuez comme ça.";
    if (long_text) for (int i = 0; i < 2; i++) v.text += " " + v.text, v.comment += " " + v.comment;
    return v;
}

ShirtsView shirts(int count, int line, bool keeper) {
    ShirtsView v;
    v.ready = true, v.line = line, v.player = "Jean-Pierre Lapointe", v.keeper = keeper;
    for (int i = 0; i < count; i++) v.lines.push_back({i % 3 ? "Maillot Raimon" : "Maillot des Services secrets", i == 1});
    v.about = "Le jaune d'Inazuma. Symbole\nde lumière et d'espoir.";
    return v;
}

RecordsView records(int n) {
    RecordsView v;
    v.ready = true, v.hours = 102, v.minutes = 9, v.friendlies = 41, v.challenges = 120, v.recruited = 210, v.members = 99, v.index = 43, v.shirts = 100;
    for (int i = 0; i < n; i++) v.scorers[i] = {player(i), i + 1, 200 - i * 17}, v.players[i] = {player(i + 3), i + 1, 90 - i * 9};
    return v;
}

HelpView help(bool wheel, bool known) {
    HelpView v;
    v.ready = true, v.ie1 = true, v.count = kHelpSubjects, v.subject = 2, v.pages = 3, v.page = 1, v.wheel = wheel;
    for (int i = 0; i < kHelpSubjects; i++) v.known[i] = i != 7 && (known || i != 2), v.number[i] = i;
    return v;
}

IndexView index(int tab, IndexMode mode, IndexCell::Known chosen, const char* search = "") {
    IndexView v;
    v.ready = true, v.mode = mode, v.tab = tab, v.seen = 214, v.all = 1024, v.count = 300, v.line = 14, v.scroll = 1, v.group = 2, v.search = search;
    for (bool& on : v.tabs) on = true;
    if (tab == kIndexClub) for (const char* const letter : {"A", "D", "G", "J", "M", "P", "T", "W"}) v.groups.push_back({letter, true, v.groups.size() == 3});
    else for (int i = 0; i < 20; i++) v.groups.push_back({i % 2 ? "Académie militaire impériale" : "Zeus", i % 5 != 4, i % 3 == 0});
    for (int i = 0; i < kIndexShown; i++) v.shown[i] = {IndexCell::Known(i % 3), i % 4 == 1, player(i)};
    v.chosen = {chosen, false, player(4)};
    if (chosen != IndexCell::Known::No) v.full_name = "Maximilien Archibald de la Tour", v.school = "Académie militaire impériale", v.year = 2;
    v.about = "Un défenseur au grand cœur, toujours là quand son équipe a besoin de lui.\nIl adore les gâteaux.";
    return v;
}

BinderView binder(int tab, bool known, int people) {
    BinderView v;
    v.ready = true, v.tab = tab, v.sort = 1, v.count = 90, v.known = 31, v.line = 5, v.scroll = 2, v.page = 0, v.pages = people > 9 ? 3 : 1;
    for (int i = 0; i < kBinderLines; i++) v.shown[i] = {i % 4 != 2, i % 3 ? "Main céleste" : "Tornade de feu inversée Z", i % 5, tab == 4 ? 0 : 12 + 7 * i, i * 3 % 14, i % 3, "\0LCB"[i % 4]};
    v.chosen = v.shown[3], v.chosen.known = known;
    v.about = "Un tir en vrille entouré de flammes, que deux attaquants frappent en même temps après un saut spectaculaire.";
    for (int i = 0; i < people; i++) v.people.push_back(player(i));
    return v;
}

// `teams`: of the chosen one; the last who arranges matches was not met, the one before is done with.
TallyView tally(int teams, int met) {
    static const char* const names[] = {"Inazuma KFT", "Nouvelle Royal Academy", "Services secrets", "Zeus", "Meilleurs du pays B"};
    TallyView v;
    v.ready = true, v.chosen = 1;
    for (int i = 0; i < kTallyHosts; i++) v.hosts[i] = {i < met, player(i + 6), i == met - 1 ? 19 : 4 * i, 19};
    for (int i = 0; i < teams; i++) v.teams.push_back({i % 7 != 3, names[i % 5], player(i), i % 3, i % 3 ? 1 + i % 3 : 0});
    return v;
}

ResultsView results(int level, bool crested) {
    ResultsView v;
    v.ready = true, v.name = "Perf. Multi.";
    v.team = {true, crested ? "Inazuma Eleven United" : "Raimon", "Les invincibles de la légende", level, 999, player(1), crested, true};
    return v;
}

std::set<int> span(std::set<int> all, int first, int count) {
    for (int i = 0; i < count; i++) all.insert(first + i);
    return all;
}

template <class View, class Draw>
Drawn page(const char* name, std::set<int> needed, const View& view, Draw* with) {
    return {name, std::move(needed), [=](PageTheme theme, const ui::PageMouse& mouse) {
                View v = view;
                v.theme = theme;
                return with(g_config, g_renderer, v, mouse);
            }};
}

std::vector<Drawn> pages() {
    std::vector<Drawn> all;
    const auto equip = [&](const char* name, EquipMode mode, bool keeper, std::set<int> needed) { all.push_back(page(name, std::move(needed), equipment(mode, keeper), ui::equipment_page)); };
    std::set<int> team = span({kEquipBack, kEquipOk}, kEquipSlot, 3);
    for (int i = 0; i < kEquipPlayers; i++)
        if (i != 1) team.insert(kEquipPlayer + i);
    team = span(team, kEquipWear + 2, kEquipLines);
    std::set<int> keeper = team;
    keeper.insert({kEquipSlot + 3, kEquipOptionsOpen});
    equip("equipment", EquipMode::Slots, true, keeper);
    std::set<int> list = team;
    list.insert(kEquipOptionsOpen);  // the mouse goes over the list on its way there
    equip("equipment-list", EquipMode::List, false, list);
    equip("equipment-options", EquipMode::Options, true, span({kEquipBack}, kEquipOption, kEquipOptions));

    const auto tech = [&](const char* name, TechMode mode, std::set<int> needed) { all.push_back(page(name, std::move(needed), techniques(mode), ui::techniques_page)); };
    std::set<int> six = span(span({kTechBack}, kTechSlot, kTechSlots), kTechLearn + 3, kTechLines);
    std::set<int> first = six;
    first.insert({kTechOk, kTechOptionsOpen, kTechForm, kTechPlayer + 9});
    tech("techniques", TechMode::Slots, first);
    tech("techniques-manuals", TechMode::Manuals, six);
    tech("techniques-forget", TechMode::Forget, {kTechBack, kTechOk, kTechSlot + 4, kTechSlot + 5});
    tech("techniques-sure", TechMode::Sure, {kTechBack, kTechYes, kTechNo});
    tech("techniques-options", TechMode::Options, span({kTechBack}, kTechOption, kTechOptions));
    tech("techniques-places", TechMode::Places, {kTechBack, kTechOk, kTechPlace, kTechPlace + 1, kTechMate, kTechMate + 2, kTechMate + 16 - 1});
    tech("techniques-mates", TechMode::Mates, {kTechBack, kTechOk, kTechPlace, kTechPlace + 1, kTechMate, kTechMate + 2, kTechMate + 16 - 1});

    const auto form = [&](const char* name, FormMode mode, bool challenge, std::set<int> needed) { all.push_back(page(name, std::move(needed), formation(mode, challenge), ui::formation_page)); };
    const std::set<int> shapes = span({kFormBack, kFormOk}, kFormSet, kFormShown);
    std::set<int> pitch = shapes;
    pitch.insert({kFormOptionsOpen, kFormShapes, kFormChange});
    form("formation", FormMode::Team, false, pitch);
    form("formation-challenge", FormMode::Team, true, pitch);
    form("formation-carry", FormMode::Carry, false, span({kFormBack, kFormOk}, kFormPick, kFormPlaces));
    form("formation-shapes", FormMode::Shapes, false, shapes);
    form("formation-options", FormMode::Options, false, span({kFormBack}, kFormOption, kFormOptions));

    const auto sells = [&](const char* name, const ShopView& v, std::set<int> needed) { all.push_back(page(name, std::move(needed), v, ui::shop_page)); };
    const std::set<int> goods = span({kShopBack, kShopOk, kShopLess, kShopMore}, kShopPick + 1, kShopLines);
    sells("shop", shop(ShopKind::Gauge, ShopMode::List), goods);
    sells("shop-worn", shop(ShopKind::Worn, ShopMode::List), goods);
    ShopView two = shop(ShopKind::Worn, ShopMode::List);
    two.can_wear = true;
    std::set<int> puts = goods;
    puts.insert({kShopWear, kShopPlayer + 2, kShopPlayer + 15});
    sells("shop-puts-on", two, puts);
    two.mode = ShopMode::Who, two.player = 2;
    sells("shop-who", two, {kShopBack, kShopOk, kShopPlayer + 2, kShopPlayer + 15});
    sells("shop-manuals", shop(ShopKind::Manual, ShopMode::List), goods);
    sells("shop-sell", shop(ShopKind::Other, ShopMode::List, true), goods);
    sells("shop-sure", shop(ShopKind::Gauge, ShopMode::Sure), {kShopBack, kShopYes, kShopNo});

    for (const int count : {3, 0}) {  // the last deal, then what was put on
        ShopView told = shop(ShopKind::Worn, ShopMode::List);
        told.fresh = 1, told.done = "Crampons de passion", told.done_count = count;
        sells(count ? "shop-bought" : "shop-put-on", told, {kShopBack});
    }

    all.push_back(page("save", {kSaveBack, kSaveDo}, save(SaveStep::Ready, true, 65), ui::save_page));
    all.push_back(page("save-first", {kSaveBack, kSaveDo}, save(SaveStep::Ready, false, 0), ui::save_page));
    all.push_back(page("save-asking", {kSaveBack, kSaveDo}, save(SaveStep::Asking, true, -1), ui::save_page));
    all.push_back(page("save-saved", {kSaveBack}, save(SaveStep::Saved, true, 0), ui::save_page));
    std::set<int> posts = span({kBlogBack, kBlogNext}, kBlogLine, kBlogLines);
    posts.erase(kBlogLine + 1);  // the chosen one
    all.push_back(page("blog", posts, blog(false), ui::blog_page));
    all.push_back(page("blog-long", posts, blog(true), ui::blog_page));
    all.push_back(page("records", {kRecordsBack}, records(10), ui::records_page));
    all.push_back(page("records-new", {kRecordsBack}, records(0), ui::records_page));
    const std::set<int> tries = {kShirtsBack, kShirtsWear, kShirtsKeeper, kShirtsPlayerBefore, kShirtsPlayerNext};
    std::set<int> many = span(tries, kShirtsLine + 9, 10);
    many.erase(kShirtsLine + 18);  // the chosen one
    all.push_back(page("shirts", many, shirts(40, 18, false), ui::shirts_page));
    all.push_back(page("shirts-one", tries, shirts(1, 0, true), ui::shirts_page));
    std::set<int> subjects = span({kHelpBack, kHelpNext, kHelpTab, kHelpTab + 1}, kHelpSubject, kHelpSubjects);
    subjects.erase(kHelpSubject + 2);
    all.push_back(page("help", subjects, help(true, true), ui::help_page));
    subjects.erase(kHelpNext), subjects.insert(kHelpNext);
    all.push_back(page("help-unknown", subjects, help(false, false), ui::help_page));

    using Known = IndexCell::Known;
    const auto lists = [](int tab, int groups, int first) {
        std::set<int> out = span(span({kIndexBack, kIndexNew, kTeamSearch}, kIndexTab, kIndexTabs), kIndexCell, kIndexRows * index_columns(tab));
        for (int i = first; i < first + groups; i++)
            if (tab == kIndexClub || i % 5 != 4) out.insert(kIndexGroup + i);
        return out;
    };
    all.push_back(page("index", lists(kIndexClub, 8, 0), index(kIndexClub, IndexMode::Grid, Known::Whole), ui::index_page));
    all.push_back(page("index-rivals", lists(kIndexRivals, kIndexGroupsShown, 0), index(kIndexRivals, IndexMode::Grid, Known::Met), ui::index_page));
    all.push_back(page("index-groups", {kIndexBack, kIndexGroup, kIndexCell}, index(kIndexPlaces, IndexMode::Groups, Known::No), ui::index_page));
    all.push_back(page("index-typing", {kTeamSearchEnd, kTeamSearchClear, kIndexCell + 3}, index(kIndexClub, IndexMode::Typing, Known::Whole, "Mark"), ui::index_page));
    std::set<int> known = span(span({kBinderBack, kBinderSortNext, kBinderMore}, kBinderTab, kBinderTabs), kBinderLine, kBinderLines);
    known.erase(kBinderLine + 3);  // the chosen one
    all.push_back(page("binder", known, binder(0, true, 10), ui::binder_page));
    known.erase(kBinderMore);
    all.push_back(page("binder-unknown", known, binder(1, false, 0), ui::binder_page));
    all.push_back(page("binder-skills", known, binder(4, true, 3), ui::binder_page));
    std::set<int> hosts = span({kTallyBack}, kTallyHost, 4);
    hosts.erase(kTallyHost + 1);  // the chosen one
    all.push_back(page("tally", hosts, tally(23, 4), ui::tally_page));
    all.push_back(page("tally-few", hosts, tally(4, 4), ui::tally_page));
    all.push_back(page("tally-most", hosts, tally(33, 4), ui::tally_page));
    all.push_back(page("tally-new", {kTallyBack}, tally(0, 0), ui::tally_page));
    all.push_back(page("results", {kResultsBack}, results(27, false), ui::results_page));
    all.push_back(page("results-expert", {kResultsBack}, results(60, true), ui::results_page));
    return all;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    config_write_default(argv[1]);
    config_load(argv[1], g_config);
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "0");
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD);
    const std::vector<Drawn> all = pages();
    constexpr struct {
        PageTheme theme;
        const char* name;
    } kThemes[] = {{PageTheme::Inazuma, "inazuma"}, {PageTheme::Arcade, "arcade"}, {PageTheme::VictoryDark, "victory_dark"}, {PageTheme::VictoryLight, "victory_light"}};
    constexpr struct {
        int w, h;
        const char* name;
    } kShapes[] = {{1280, 720, "16x9"}, {960, 720, "4x3"}, {640, 360, "small"}};
    for (const auto& shape : kShapes) {
        g_window = SDL_CreateWindow("test", shape.w, shape.h, 0);
        g_renderer = SDL_CreateRenderer(g_window, nullptr);
        ui::init(g_window, g_renderer, 1.0f);
        for (const char* const language : {"fr", "en", "de", "es", "it", "ja"}) {
            g_config.set("ui", "language", language);
            set_language(g_config);
            const bool whole = std::string(language) == "fr";  // where every place is clicked
            for (const auto& look : kThemes) {
                // A double click on what asks the question is not its answer.
                constexpr struct {
                    const char *from, *question;
                    int yes, first, count;
                } kAsked[] = {{"shop", "shop-sure", kShopYes, kShopPick, 100}, {"techniques-manuals", "techniques-sure", kTechYes, kTechSlot + kTechOwn, kTechSlots - kTechOwn}};
                for (const auto& asked : kAsked) {
                    const auto named = [&](const char* name) -> const Drawn& { return *std::find_if(all.begin(), all.end(), [&](const Drawn& d) { return std::string(d.name) == name; }); };
                    for (int y = 4; whole && shape.w != 640 && y < shape.h; y += 8)
                        for (int x = 4; x < shape.w; x += 22) {
                            const ui::PageMouse mouse{.x = float(x), .y = float(y), .inside = true, .clicked = true, .held = true};
                            if (draw(named(asked.question), look.theme, mouse) != asked.yes) continue;
                            const int under = draw(named(asked.from), look.theme, mouse);
                            if (under >= asked.first && under < asked.first + asked.count) fail(std::string(asked.question) + " " + look.name + ": the answer is over a line");
                        }
                }
                for (const Drawn& one : all) {
                    const std::string name = std::string(one.name) + " " + look.name + " " + shape.name + " " + language;
                    const std::string picture = argc > 2 ? std::string(argv[2]) + "/" + one.name + "-" + look.name + "-" + shape.name + "-" + language + ".bmp" : std::string();
                    draw(one, look.theme, {}, picture.c_str());
                    if (!whole || shape.w == 640 || (shape.w == 960 && look.theme != PageTheme::Arcade)) continue;
                    std::set<int> missing = one.needed;
                    for (int y = 4; y < shape.h && !missing.empty(); y += 16)
                        for (int x = 4; x < shape.w && !missing.empty(); x += 22) {
                            const auto at = [&](bool clicked, bool held) { return ui::PageMouse{.x = float(x), .y = float(y), .inside = true, .clicked = clicked, .held = held}; };
                            missing.erase(draw(one, look.theme, at(true, true)));
                            missing.erase(draw(one, look.theme, at(false, false)));  // let go: a player of the pitch
                        }
                    for (const int area : missing) fail(name + ": nowhere to click for area " + std::to_string(area));
                }
            }
        }
        ui::native_kit_forget();
        ui::shutdown();
        SDL_DestroyRenderer(g_renderer);
        SDL_DestroyWindow(g_window);
    }
    SDL_Quit();
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
