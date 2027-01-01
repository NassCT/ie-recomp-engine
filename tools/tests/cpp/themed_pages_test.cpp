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
#include <ntr/dialogue_box.h>
#include <ntr/native_binder.h>
#include <ntr/native_blog.h>
#include <ntr/native_bracket.h>
#include <ntr/native_equipment.h>
#include <ntr/native_formation.h>
#include <ntr/native_friendly.h>
#include <ntr/native_gallery.h>
#include <ntr/native_help.h>
#include <ntr/native_index.h>
#include <ntr/native_join.h>
#include <ntr/native_name.h>
#include <ntr/native_osaka.h>
#include <ntr/native_pass.h>
#include <ntr/native_records.h>
#include <ntr/native_relations.h>
#include <ntr/native_results.h>
#include <ntr/native_save.h>
#include <ntr/native_scout.h>
#include <ntr/native_search.h>
#include <ntr/native_shirts.h>
#include <ntr/native_shop.h>
#include <ntr/native_tally.h>
#include <ntr/native_techniques.h>
#include <ntr/native_train.h>
#include <ntr/native_travel.h>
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

// --- The story's pages ---
TeamView sheet(int i) {
    TeamView v;
    v.ready = true, v.chosen = player(i), v.element = v.chosen.element, v.fp = 80, v.fp_max = 89, v.tp = 70, v.tp_max = 106, v.full_name = "Nathan Jones-Delacroix", v.unknown = 2, v.compared = true, v.carried_name = "Kevin";
    v.profile = "Joueur dangereux qui coupe la pelouse du terrain\nà la machette, même quand personne ne le lui demande.";
    for (int k = 0; k < 4; k++) v.techniques.push_back(technique(k));
    for (int k = 0; k < 7; k++) v.stats[k] = 29 + 3 * k;
    return v;
}

TravelView travel(bool town, int region) {
    TravelView v;
    v.ready = true, v.town = town, v.region = region, v.cursor = 2, v.here = 3, v.stay = 3, v.back = region ? kTravelJapan : 3, v.objective = "Va voir l'entraîneur près du terrain, puis parle à toute l'équipe de Raimon.";
    for (int i = 1; i < 9; i++) v.places[i] = {i != 5, 0.1f + 0.1f * float(i), 0.15f + 0.3f * float(i % 3), 0.1f, 0.1f};
    if (region) v.places[kTravelJapan].open = v.places[kTravelCaravan].open = true;
    return v;
}

NameView name(NameUse use, int letters) {
    NameView v;
    v.ready = true, v.use = use, v.most = 8, v.cursor = 4, v.can_leave = true, v.capitals = true, v.refused = letters == 8;
    for (int i = 0; i < letters; i++) v.letters.push_back(i % 2 ? "é" : "W");
    for (int i = 0; i < 48; i++) v.keys.push_back({NameKeyKind::Letter, i / 12, float(i % 12), 1, std::string(1, char('A' + i % 26)), i});
    v.keys.push_back({NameKeyKind::Capitals, 4, 0, 2, "", 0}), v.keys.push_back({NameKeyKind::Accents, 4, 2, 2, "", 0}), v.keys.push_back({NameKeyKind::Space, 4, 4, 4, "", 0});
    v.keys.push_back({NameKeyKind::Erase, 4, 8, 2, "", 0}), v.keys.push_back({NameKeyKind::Ok, 4, 10, 2, "", 0});
    return v;
}

JoinView join(int members, bool room, const char* question) {
    JoinView v;
    v.ready = v.known = true, v.room = room, v.can_refuse = true, v.members = members, v.most = 100, v.place = 1, v.question = question, v.yes = true, v.sheet = sheet(4);
    if (room) v.places.emplace_back();
    for (int i = 0; i < members; i++) v.places.push_back(player(i + 4));
    return v;
}

TrainView train(TrainMode mode) {
    TrainView v;
    v.ready = true, v.mode = mode, v.stat = 2, v.hard = true, v.player = 1, v.yes = true, v.money = 99999, v.money_word = "Motivation", v.who = player(2), v.full = true;
    for (int i = 0; i < kTrainPlayers; i++) v.players[i] = {player(i), 40 + i, i % 3 ? 50 : 0, 1500, TrainWhy(i % 3)};
    for (int i = 0; i < kTrainStats; i++) v.before[i] = 60 + i, v.after[i] = 60 + i + (i == 2 ? 9 : 0);
    return v;
}

OsakaView osaka(bool done, int players) {
    OsakaView v;
    v.ready = true, v.done = done, v.chosen = 1, v.section = 5;
    for (int i = 0; i < kOsakaSections; i++) v.sections.push_back({i, i != 4});
    for (int i = 0; i < players; i++) v.players.push_back({player(i), {100 + i, 7}, {i % 4, 0}});
    return v;
}

PassView pass(PassMode mode) {
    PassView v;
    v.ready = true, v.mode = mode, v.count = kPassPlayers, v.player = 1, v.giver = 1, v.receiver = mode == PassMode::Giver ? -1 : 2, v.other_form = true, v.yes = true, v.money = 5000, v.money_word = "Motivation";
    for (int i = 0; i < kPassPlayers; i++) v.players[i] = player(i), v.gives[i] = i % 3 != 2;
    for (int i = 0; i < kPassSlots; i++) v.give[i] = v.place[i] = {true, technique(i + 1)}, v.price[i] = 700, v.why[i] = i ? PassWhy::Money : PassWhy::Fine;
    v.weak = true, v.about = "Un arrêt puissant qui bloque les tirs grâce à une main géante.";
    return v;
}

ScoutView scout(ScoutMode mode, int count, bool transfer) {
    ScoutView v;
    v.ready = true, v.mode = mode, v.count = count, v.line = 0, v.transfer = transfer, v.yes = true, v.points = 3000, v.points_word = "Amitié", v.sheet = sheet(1), v.from = "Club de shogi et de go";
    for (int i = 0; i < count; i++) v.players[i] = {player(i), 40 * (i + 1), ScoutWhy(i % 3)};
    return v;
}

SearchView search(bool transfer, int asked) {
    SearchView v;
    v.ready = true, v.transfer = transfer, v.level = 99, v.cell = 9, v.relations = true, v.any = true, v.place = 2, v.name = "Wolfgang", v.across = 6, v.asking = asked == 1, v.yes = true, v.refused = asked == 2;
    v.chosen[0] = 2, v.chosen[1] = 1, v.chosen[2] = 4;
    for (int i = 0; i < 15; i++) v.places.push_back(i % 2 ? "Journalisme" : "Athlétisme"), v.by_club = true;
    for (int i = 0; i < 22; i++) v.teams.push_back({i > 6, i % 2 ? "Tempête des Gémeaux" : "Zeus", player(i)});
    return v;
}

RelationsView relations(bool whole, bool asking) {
    RelationsView v;
    v.ready = v.known = true, v.whole = whole, v.asking = asking, v.yes = true, v.node = 4, v.free = 2, v.friendship = 5000, v.cost = 240, v.can = true, v.says = "A quitté le club et peut revenir.", v.sheet = sheet(5), v.note = asking ? RelationsView::Note::None : RelationsView::Note::Friendship;
    for (int i = 0; i < 40; i++) {
        RelationsNode n;
        n.state = RelationsNode::State(i % 4), n.x = 60 + 70 * (i % 8), n.y = 60 + 80 * (i / 8), n.gate = i % 7 == 6, n.back = i % 9 == 1, n.who = player(i), v.nodes.push_back(n);
        if (i % 8) v.links.push_back({i - 1, i, i % 2 == 0});
    }
    return v;
}

FriendlyView friendly(int way, int teams, FriendlyWord word) {
    FriendlyView v;
    v.ready = true, v.spot = 1, v.way = way, v.teams = teams, v.word = word, v.prize = kLong;
    v.condition = "Gagner le match sans utiliser une seule technique de tir, avec au moins trois buts d'écart et sans aucun remplacement !";
    for (int i = 0; i < 18; i++) {
        FriendlySpot s;
        s.kind = !i ? FriendlyKind::Start : i % 9 == 8 ? FriendlyKind::Chest : FriendlyKind::Match, s.x = i ? 60 + 48 * ((i - 1) % 9) : 20, s.y = i ? i < 10 ? 50 : 140 : 96;
        s.name = i % 2 ? "Chauffeurs de banc" : "Zeus", s.crest = player(i), s.known = i < 12, s.open = i < 6, s.wins = i, s.rank = i % 4, s.links[0] = i == 9 || i == 17 ? -1 : i + 1;
        if (!i) s.links[1] = 10;
        v.spots.push_back(s);
    }
    return v;
}

GalleryView gallery(bool music, bool open) {
    GalleryView v;
    v.ready = v.has_music = true, v.music = music, v.music_open = open, v.film = 9, v.scroll = 1, v.song = 14, v.playing = 2;
    for (int i = 0; i < 38; i++) v.films.push_back({i + 1, i % 3 != 0, "Le grand tournoi commence enfin sous le soleil de la ville", 0, {}});
    for (const int n : {13, 11, 15})
        for (int i = 0; i < n; i++) v.songs.push_back(i % 2 ? "La Tempête des Gémeaux - Les ballons noirs" : "Allons-y !"), v.in_group[n == 13 ? 0 : n == 11 ? 1 : 2]++;
    return v;
}

BracketView bracket(int round) {
    BracketView v;
    v.ready = v.national = true, v.round = round, v.us = 13, v.against = round < kBracketRounds ? 7 : -1;
    for (int i = 0; i < kBracketPlaces; i++) v.team[i] = {i == 4 ? nullptr : i % 2 ? "Inazuma KFT" : "Royal Academy", i == 13 ? round : i % 4 == 3 ? 2 : 0};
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

// The story's box, over a town's ground: a click on an answer gives its number.
DialoguePicture letters_picture(int w, int h, int until, uint64_t id) {
    DialoguePicture p;
    p.id = id, p.w = w, p.h = h, p.rgba.assign(size_t(w) * size_t(h) * 4, 0);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < until; x += 3)
            for (int c = 0; c < 4; c++) p.rgba[(size_t(y) * size_t(w) + size_t(x)) * 4 + size_t(c)] = c == 2 && y >= h / 2 ? 90 : 255;
    return p;
}

enum : int { kSaid = 1000 };
Drawn said(const char* name, std::set<int> needed, const DialogueView& view) {
    return {name, std::move(needed), [=](PageTheme theme, const ui::PageMouse& mouse) {
                const ImVec2 size = ImGui::GetIO().DisplaySize;
                ImGui::GetBackgroundDrawList()->AddRectFilled({0, 0}, size, IM_COL32(150, 130, 90, 255));
                std::vector<SDL_FRect> answers;
                ui::dialogue_box(g_config, g_renderer, view, {0, 0, size.x, size.y}, answers, theme);
                if (int(answers.size()) != view.answer_count) fail(std::string(name) + ": not every answer has a place");
                const SDL_FPoint at{mouse.x, mouse.y};
                for (size_t i = 0; mouse.clicked && i < answers.size(); i++)
                    if (SDL_PointInRectFloat(&at, &answers[i])) return kSaid + int(i);
                return -1;
            }};
}

void dialogues(std::vector<Drawn>& all) {
    static const DialoguePicture face = letters_picture(64, 64, 60, 1), name = letters_picture(64, 32, 40, 2), rows = letters_picture(64, 64, 64, 3);
    const auto line = [](const char32_t* text, uint32_t rgb) {
        std::vector<DialogueLetter> out;
        for (; *text; text++) out.push_back({.c = *text, .rgb = rgb});
        return out;
    };
    DialogueView v;  // nobody speaks, and some words have the game's colours
    v.rows = {line(U"Tu as trouvé ", 0xFFFFFF), {}, line(U"à l’école Raimon…", 0xFF6060)};
    for (const DialogueLetter& l : line(U"la clé du club", 0xF8F800)) v.rows[0].push_back(l);
    v.shown = 1000, v.waiting = true, v.beat = 1;
    all.push_back(said("talk-told", {}, v));
    v.face = &face, v.name = "Silvia Woods", v.shown = 20, v.waiting = false;
    all.push_back(said("talk", {}, v));
    v.answers = {"Oui", "Non", "Une réponse bien plus longue que les autres"}, v.answer_count = 3, v.chosen = 1;
    all.push_back(said("talk-asks", {kSaid, kSaid + 1, kSaid + 2}, v));
    v.name.clear(), v.name_picture = &name, v.answers.clear(), v.answers_picture = &rows, v.answer_count = 2, v.chosen = 0;
    all.push_back(said("talk-pictures", {kSaid, kSaid + 1}, v));
    all.push_back(said("talk-empty", {}, {}));
}

std::vector<Drawn> pages() {
    std::vector<Drawn> all;
    dialogues(all);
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
    std::set<int> towns = {kTravelBack};
    for (const int i : {1, 2, 3, 4, 6, 7, 8}) towns.insert(kTravelEntry + i);
    all.push_back(page("travel", towns, travel(true, 0), ui::travel_page));
    towns.insert({kTravelEntry + kTravelJapan, kTravelEntry + kTravelCaravan});
    all.push_back(page("travel-region", towns, travel(false, 1), ui::travel_page));
    const std::set<int> keys = span({kNameBack, kNameOk, kNameErase}, kNameKey, 53);
    all.push_back(page("name", keys, name(NameUse::Player, 4), ui::name_page));
    all.push_back(page("name-refused", keys, name(NameUse::Text, 8), ui::name_page));
    all.push_back(page("join", span({kJoinBack, kJoinOk}, kJoinPlace, 3), join(14, true, ""), ui::join_page));
    all.push_back(page("join-full", span({kJoinBack, kJoinOk}, kJoinPlace, 2), join(100, false, ""), ui::join_page));
    all.push_back(page("join-sure", {kJoinYes, kJoinNo}, join(100, false, "Kevin quitte le club pour laisser sa place à Wolfgang ?"), ui::join_page));
    std::set<int> trained = span({kTrainBack}, kTrainPick, kTrainPlayers), givers = span({kPassBack, kPassOk, kPassForm}, kPassPlayer, kPassPlayers), receivers = span({kPassBack, kPassOk}, kPassPlayer, kPassPlayers);
    for (int i = 2; i < kTrainPlayers; i += 3) trained.erase(kTrainPick + i), givers.erase(kPassPlayer + i);  // at their most; nothing to give
    receivers.erase(kPassPlayer + 1);                                                                       // who gives
    all.push_back(page("train", trained, train(TrainMode::List), ui::train_page));
    all.push_back(page("train-sure", {kTrainBack, kTrainYes, kTrainNo}, train(TrainMode::Sure), ui::train_page));
    all.push_back(page("train-done", {kTrainOk}, train(TrainMode::Done), ui::train_page));
    all.push_back(page("osaka", {kOsakaBack, kOsakaGo, kOsakaSection, kOsakaSection + 2, kOsakaSection + 3}, osaka(false, 0), ui::osaka_page));
    all.push_back(page("osaka-done", {kOsakaGo}, osaka(true, 16), ui::osaka_page));
    all.push_back(page("pass", givers, pass(PassMode::Giver), ui::pass_page));
    all.push_back(page("pass-receiver", receivers, pass(PassMode::Receiver), ui::pass_page));
    all.push_back(page("pass-technique", {kPassBack, kPassOk, kPassGive, kPassGive + 1}, pass(PassMode::Technique), ui::pass_page));
    all.push_back(page("pass-place", {kPassBack, kPassOk, kPassPlace, kPassPlace + 1}, pass(PassMode::Place), ui::pass_page));
    all.push_back(page("pass-sure", {kPassBack, kPassYes, kPassNo}, pass(PassMode::Sure), ui::pass_page));
    all.push_back(page("scout", span({kScoutBack, kScoutAgain, kScoutChange, kScoutOk}, kScoutLook + 1, 4), scout(ScoutMode::List, 5, false), ui::scout_page));
    all.push_back(page("scout-sure", {kScoutYes, kScoutNo}, scout(ScoutMode::Sure, 5, true), ui::scout_page));
    all.push_back(page("scout-again", {kScoutYes, kScoutNo}, scout(ScoutMode::Again, 1, false), ui::scout_page));
    all.push_back(page("search", span({kSearchBack, kSearchOk, kSearchClear}, kSearchCell + 4, 12 + 15), search(false, 0), ui::search_page));
    all.push_back(page("search-teams", span({kSearchBack}, kSearchCell + 7, 15), search(true, 0), ui::search_page));
    all.push_back(page("search-sure", {kSearchYes, kSearchNo}, search(true, 1), ui::search_page));
    all.push_back(page("search-refused", {kSearchBack}, search(true, 2), ui::search_page));
    all.push_back(page("relations", {kRelationsBack, kRelationsAsk, kRelationsZoom, kRelationsBefore, kRelationsAfter}, relations(false, false), ui::relations_page));
    all.push_back(page("relations-whole", span({kRelationsBack, kRelationsZoom}, kRelationsNode, 4), relations(true, false), ui::relations_page));
    all.push_back(page("relations-sure", {kRelationsYes, kRelationsNo}, relations(false, true), ui::relations_page));
    all.push_back(page("friendly", span({kFriendlyBack}, kFriendlySpot + 2, 4), friendly(-1, 1, FriendlyWord::None), ui::friendly_page));
    all.push_back(page("friendly-who", span({kFriendlyBack}, kFriendlyWay, 5), friendly(1, 3, FriendlyWord::None), ui::friendly_page));
    all.push_back(page("friendly-save", {kFriendlyYes, kFriendlyNo}, friendly(0, 3, FriendlyWord::Save), ui::friendly_page));
    for (const FriendlyWord word : {FriendlyWord::Prize, FriendlyWord::Condition, FriendlyWord::MultiEmpty, FriendlyWord::MultiCrest, FriendlyWord::TooFew}) all.push_back(page("friendly-word", {kFriendlyOk}, friendly(0, 1, word), ui::friendly_page));
    all.push_back(page("gallery", span({kGalleryBack, kGalleryTab + 1}, kGalleryFilm + 4, 20), gallery(false, true), ui::gallery_page));
    all.push_back(page("gallery-closed", span({kGalleryBack}, kGalleryFilm + 10, 14), gallery(false, false), ui::gallery_page));
    all.push_back(page("gallery-music", span({kGalleryBack, kGalleryTab}, kGallerySong, 39), gallery(true, true), ui::gallery_page));
    for (const int round : {0, 3, 4}) all.push_back(page("bracket", {kBracketBack}, bracket(round), ui::bracket_page));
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
