// What the native screens share: the game's state by name (runtime/game/state.h), its own library called from the
// runtime, the pages that take the place of its scenes, and the state a page keeps in the game's memory.
//
// Only the code's addresses are here, written as the French cartridges of IE1 and IE2 have them (docs/features/
// NATIVE-SCREENS.md) and carried to the other languages' (game_address.h); where the data is comes from the game layer's tables.
#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include <ntr/guest.h>
#include <ntr/native_page.h>
#include <ntr/native_team.h>

#include "../game/state.h"
#include "formations.h"
#include "game.h"
#include "game_address.h"
#include "runtime.h"

#ifdef NTR_EUROPEAN
#define NTR_NATIVE_SCREENS 1

namespace ntr {
struct FieldMenuTeam;
}

namespace ntr::native {

// --- The cartridge's code ----------------------------------------------------------------------------------------

constexpr bool kIe1 = NTR_BP_GAME == 1;
constexpr uint32_t per_game(uint32_t ie1, uint32_t ie2) { return moved(kIe1 ? ie1 : ie2); }

// The game's own library, the same routines in both games.
namespace code {
constexpr uint32_t kEntryByUid = per_game(0x02131074u, 0x02131E74u);
constexpr uint32_t kPlaySound = per_game(0x0203B33Cu, 0x0203B560u);
constexpr uint32_t kFadeOut = per_game(0x02132B88u, 0x02133A24u);
constexpr uint32_t kFadeOutOne = per_game(0x02132BACu, 0x02133A48u);  // (screen, frames): the first routine calls it for each
constexpr uint32_t kRefreshTeam = per_game(0x0207C6B4u, 0x0207DD4Cu);
constexpr uint32_t kStat = per_game(0x0207F7CCu, 0x020810A0u);
constexpr uint32_t kTechniqueLevel = per_game(0x01FFF00Cu, 0x01FFEC40u);
constexpr uint32_t kUsualForm = per_game(0x0206F70Cu, 0x0207071Cu);
constexpr uint32_t kOtherForm = per_game(0x0206F750u, 0x02070760u);
constexpr uint32_t kChangeForm = per_game(0x020823A0u, 0x02083FD4u);
constexpr uint32_t kWalkers = per_game(0x02078844u, 0x02079B4Cu);
constexpr uint32_t kWalkersMost = per_game(0x02076848u, 0x02077AD8u);
constexpr uint32_t kAddWalker = per_game(0x0207B780u, 0x0207CD64u);
constexpr uint32_t kRemoveWalker = per_game(0x0207BDF8u, 0x0207D404u);
constexpr uint32_t kAddMember = per_game(0x0207B28Cu, 0x0207C870u);
constexpr uint32_t kRemoveMember = per_game(0x0207BEE8u, 0x0207D510u);
constexpr uint32_t kMemberAt = per_game(0x0207D244u, 0x0207E8E8u);  // (tables, list, spot 1 to 16): the uid, 0 none
constexpr uint32_t kFreeSpot = per_game(0x0206DFA4u, 0x0206F008u);
constexpr uint32_t kFreeWalk = per_game(0x0206DFA4u, 0x0206EF94u);
constexpr uint32_t kPlacesDone = per_game(0x02082F3Cu, 0x02084C0Cu);
constexpr uint32_t kSide = per_game(0x02131F1Cu, 0x02132D2Cu);
constexpr uint32_t kForgetWalker = per_game(0x0207C064u, 0x0207D68Cu);
constexpr uint32_t kForgetMember = per_game(0x0207C110u, 0x0207D740u);
constexpr uint32_t kLeaveClub = per_game(0x0207BFD0u, 0x0207D5F8u);
constexpr uint32_t kLeftField = per_game(0x020FEA3Cu, 0x020FEE68u);
constexpr uint32_t kMovePlace = per_game(0x02035A58u, 0x02035BCCu);
constexpr uint32_t kClearPlace = per_game(0x020359D8u, 0x02035B4Cu);
constexpr uint32_t kUnitRead = per_game(0x0207A5C0u, 0x0207BB90u);
constexpr uint32_t kEntity = per_game(0x02085BB4u, 0x020883A4u);
constexpr uint32_t kEntityPosition = per_game(0x02084CF0u, 0x020874CCu);
constexpr uint32_t kSetEntityPosition = per_game(0x02084CACu, 0x02087488u);
constexpr uint32_t kSetEntityFacing = per_game(0x02084D7Cu, 0x02087558u);
constexpr uint32_t kCharacterOf = per_game(0x02085D88u, 0x02088578u);
constexpr uint32_t kStopCharacter = per_game(0x0208620Cu, 0x020889FCu);
constexpr uint32_t kRemoveCharacter = per_game(0x02085B4Cu, 0x0208833Cu);
constexpr uint32_t kSpawn = per_game(0x020859C0u, 0x020881A4u);
constexpr uint32_t kFollow = per_game(0x02086164u, 0x02088954u);
constexpr uint32_t kCharacterAt = per_game(0x02085BA4u, 0x02088394u);
constexpr uint32_t kShowCharacter = per_game(0x02084E08u, 0x020875E4u);
constexpr uint32_t kTrail = per_game(0x020864F4u, 0x02088CE4u);
constexpr uint32_t kTrailPlace = per_game(0x02085228u, 0x02087A04u);
constexpr uint32_t kTrailPosition = per_game(0x020864FCu, 0x02088CECu);
constexpr uint32_t kPutCharacter = per_game(0x02085EC0u, 0x020886B0u);
constexpr uint32_t kTurnCharacter = per_game(0x02085E30u, 0x02088620u);
constexpr uint32_t kBody = per_game(0x02085BFCu, 0x020883ECu);
constexpr uint32_t kLookOf = per_game(0x02087464u, 0x02089C54u);
constexpr uint32_t kDropLook = per_game(0x020877E0u, 0x02089FD0u);
constexpr uint32_t kLooksDone = per_game(0x020879E4u, 0x0208A1D4u);
constexpr uint32_t kLoadLook = per_game(0x020878ACu, 0x0208A09Cu);
constexpr uint32_t kWearLook = per_game(0x02087500u, 0x02089CF0u);
// The menu's items, what is worn, the formation.
constexpr uint32_t kItemUse = per_game(0x02077EECu, 0x020791F4u);  // (tables, uid, item, 0): on a player, one less in the bag; 0: done
constexpr uint32_t kItemUsed = per_game(0x0206F064u, 0x0207006Cu);  // (tables): counted, for a match
constexpr uint32_t kItemDiscard = per_game(0x02076BA0u, 0x02077E30u);  // (tables, item, how many, 0)
constexpr uint32_t kTakeOff = per_game(0x02077BA0u, 0x02078EA4u);  // (tables, uid, place, 1 to work the stats out): back to the bag
constexpr uint32_t kWear = per_game(0x0207793Cu, 0x02078C24u);  // (tables, uid, item, place, 1): from the bag; 0: done
constexpr uint32_t kWearGloves = per_game(0x02076C98u, 0x02077F34u);  // (tables, side, item): for every goalkeeper of the team
constexpr uint32_t kSwapSpots = per_game(0x02180EFCu, 0x02184E10u);  // (tables, side, place, place): of the match's team, from 1
constexpr uint32_t kSetFormation = per_game(0x021823D8u, 0x0218634Cu);  // (tables, side, number, of a challenge, of the wireless team, 1)
constexpr uint32_t kLoadFormation = per_game(0x01FFBBB0u, 0x01FFBC5Cu);  // (tables, number, 0 for our side, 0)
constexpr uint32_t kFormationDone = per_game(0x0207C6B4u, 0x0207DD4Cu);  // (tables, side, 0, 0)
constexpr uint32_t kFormationCheck = per_game(0x021822ACu, 0x02186220u);  // (tables, side): 0: this team can play
constexpr uint32_t kMembersBySpot = per_game(0x02182070u, 0x02185FE4u);  // (tables, side, 1 for a challenge): the team's list follows the places
constexpr uint32_t kLeadBack = per_game(0x0207C720u, 0x0207DDB8u);  // (tables, entry): the team's captain
constexpr uint32_t kKeepsGoal = per_game(0x0207E334u, 0x0207FBC8u);
constexpr uint32_t kGetTeam = per_game(0x0206A964u, 0x0206B704u);  // (tables, side)
// The shops.
constexpr uint32_t kShopGoods = per_game(0x02076A7Cu, 0x02077D0Cu);  // (tables, u16s written, how many, 0): of the shop asked for
constexpr uint32_t kOwned = per_game(0x020766E8u, 0x02077978u);  // (tables, item): in the bag and worn
constexpr uint32_t kBuy = per_game(0x02076620u, 0x020778B0u);  // (tables, item, how many); 0: done
constexpr uint32_t kSell = per_game(0x02076F50u, 0x02078220u);  // the same
// The training spots.
constexpr uint32_t kStatRoom = per_game(0x0207DAC0u, 0x0207F334u);  // (tables, entry, stat): what training can still add
constexpr uint32_t kRaiseStat = per_game(0x0207D830u, 0x0207EF50u);  // (tables, entry, stat, by, 1 to do it): by how much it goes up
constexpr uint32_t kRoleOf = per_game(0x02078F14u, 0x0207A334u);  // (tables, entry): in the match's formation, 1 the goalkeeper
constexpr uint32_t kGiveMoney = per_game(0x020767CCu, 0x02077A5Cu);  // (tables, how much, with its sign)
constexpr uint32_t kTellStory = per_game(0x0209B7B0u, 0x0209E684u);  // (its flags, what happened, a number)
constexpr uint32_t kRandom = per_game(0x02130F04u, 0x02131D04u);  // (under how much)
// The techniques.
constexpr uint32_t kLoadLearning = per_game(0x01FFDBB0u, 0x01FFD81Cu);  // (tables): what the manuals ask of a player (cmd_cond.dat)
constexpr uint32_t kDropLearning = per_game(0x01FFDCC4u, 0x01FFD930u);
constexpr uint32_t kCanLearn = per_game(0x020731C4u, 0x0207405Cu);  // (tables, entry, the technique's record, 1)
constexpr uint32_t kLearn = per_game(0x02073094u, 0x02073F2Cu);  // (tables, uid, technique, place); 0: refused
constexpr uint32_t kPartners = per_game(0x02073A9Cu, 0x02074934u);  // (tables, entry, place, two uids written, 0): those chosen
constexpr uint32_t kCanPartner = per_game(0x02073DF8u, 0x02074C90u);  // (tables, entry, place, the partner's entry, 0); 0: yes
constexpr uint32_t kSetPartners = per_game(0x020740CCu, 0x02074F64u);  // (tables, entry, place, their entries)
// IE2 only: its screen asks more of the library than IE1's.
constexpr uint32_t kKnownTechnique = moved(0x0207180Cu);
constexpr uint32_t kTechniqueId = moved(0x0208221Cu);
constexpr uint32_t kMemberList = moved(0x02084D28u);
constexpr uint32_t kHasMember = moved(0x02081CC0u);
constexpr uint32_t kWalkerList = moved(0x02084D18u);  // (tables, side): the four of the challenges
constexpr uint32_t kWalkerPlace = moved(0x02081FE4u);  // (that list, line, place, whether there is one)
constexpr uint32_t kUseSavedTeam = moved(0x02084D34u);  // (tables, which of the three wireless teams)
constexpr uint32_t kStoreSavedTeam = moved(0x02084E68u);
}  // namespace code

// --- The game ----------------------------------------------------------------------------------------------------

// Its state, and where its objects are: filled when the pages' hooks run, never null in a page.
const game::State& state();
uint32_t at(game::Symbol symbol);
inline uint32_t tables() { return at(game::Symbol::match); }        // the match object: the team and its library
inline uint32_t save_data() { return at(game::Symbol::save_data); }
inline uint32_t asked() { return at(game::Symbol::screen_asked); }  // how a screen was asked for, what it leaves behind

// A match is being prepared or played: from the page before it to its end. Then Formation, Equipment and Techniques open
// from the placement and the time-out, and the bag stays shut.
inline bool in_match() { return rd8(tables() + per_game(0x118F4u, 0x119C0u)); }

// Whether one of the inventory's screens is asked for on this console: the wireless games and the other side's team keep
// the cartridge's. Then the screen it was opened from, 0 for the menu itself. `multiplayer`: also for the team of the
// wireless matches.
inline bool field_menu_asks(bool multiplayer = false) {
    const uint32_t a = asked();
    return !rd8(a + 0x68u) && (multiplayer || !rd8(a + 0x71u)) && !rd8(a + 0x72u) && !rd8(save_data() + 0x1Au);
}
inline uint32_t opened_from() { return rd8(asked() + 0x74u) ? 0x5Au : rd8(asked() + 0x75u) ? 0x71u : 0u; }

// Two switches of the game that lift every ban on moving a player.
constexpr uint32_t kNothingForbidden = per_game(0x020CBEC1u, 0x020CB7B1u), kNothingForbidden2 = per_game(0x020C4B9Au, 0x020C456Fu);

inline bool valid(uint32_t p) { return p >= 0x02000000u && p < 0x023F0000u; }

// A file of the cartridge, read once; an entry of a pack of files (<base>.pkh, <base>.pkb), empty when it is not there.
const std::vector<uint8_t>& native_file(const char* path);
std::vector<uint8_t> native_packed(const char* base, uint32_t id);

// A face over a shirt of the cartridge's list, for who is in no roster: as native_portrait.
struct Face {
    uint16_t head = 0;
    uint8_t build = 0, neck = 0;
    bool girl = false;
};
bool native_face(const Face& face, uint32_t shirt, uint32_t variant, TeamPlayer& out, bool unpack = true);

// A line of one of the cartridge's lists, by its size and its number; none past the end.
struct Line {
    const uint8_t* at;
    int u8(size_t i) const { return at[i]; }
    int u16(size_t i) const { return at[i] | at[i + 1] << 8; }
    std::string text(size_t i, size_t size) const;
};
std::optional<Line> cartridge_line(const char* path, size_t size, size_t number);

// The list of everyone, unitbase.dat: the line of its number, that of a player's uid.
constexpr size_t kUnitLine = 0x60;
std::optional<Line> cartridge_unit(int number);
int unit_of(int uid);  // 0: nobody
bool unit_player(const Line& unit, uint32_t shirt, TeamPlayer& out, bool unpack = true);  // as native_face, with their name

std::string letters_at(uint32_t address, size_t size);              // the game's letters, up to the first 0
std::string item_name(uint32_t item);

// A line of the cartridge's list of items (item.dat, docs/modding/IE2-DATA.md).
struct Item {
    uint8_t kind = 0;      // 1 drink, 2 food, 3 meal, 11 and 12 the story's, 14 formation, 15 manual, 17 tactic, 21 to 25 worn
    uint16_t effect = 0, price = 0;
    uint16_t line = 0;     // of item.STR: what the game says of it
    uint16_t which = 0;    // its number among those of its kind: a formation's
    // The last ten bits of the effect are a number with its sign, the two first say of what: 0 points given back, 1 a
    // line of the bonuses.
    int number() const { return effect & 0x400 ? -int(effect & 0x3FF) : effect & 0x3FF; }
    bool worn() const { return effect >> 14 == 1; }
};
Item item_at(uint32_t item);               // kind 0: none
std::string item_words(uint32_t item);     // on two lines at most
struct ItemBonus {
    int fp = 0, tp = 0, stats[7] = {};  // in the sheet's order
};
ItemBonus item_bonus(const Item& item);       // of something worn
uint16_t other_form(uint32_t uid);            // the same player in another form (unitchange.dat), 0: none
const std::vector<uint16_t>& items_sorted();  // in the order of the cartridge's own lists

// A place of a formation on the cartridge's small pitch (fmtsm.dat): from 0, the goalkeeper's; 0, 0: none.
struct FormationPlace {
    int x = 0, y = 0;
};
FormationPlace formation_place(uint32_t number, int place);

// The formation `number`, for the big pitch: one the cartridge does not name is told by where its places are.
team::Formation pitch_shape(uint32_t number);

// A hook's guest state, and a call of a routine from it: up to four arguments in registers, the rest on the stack.
struct Game {
    Cpu& c;

    uint32_t operator()(uint32_t address, std::initializer_list<uint32_t> args) const {
        const Cpu saved = c;
        const uint32_t* a = args.begin();
        const uint32_t n = uint32_t(args.size());
        if (n > 4) c.r[13] -= ((n - 4) * 4 + 7) & ~7u;
        for (uint32_t i = 0; i < n; i++) {
            if (i < 4) c.r[i] = a[i];
            else wr32(c.r[13] + 4 * (i - 4), a[i]);
        }
        c.r[14] = 0;
        call_address(c, address);
        const uint32_t result = c.r[0];
        c = saved;
        return result;
    }
};

inline uint32_t entry_by_uid(const Game& game, uint32_t uid) { return game(code::kEntryByUid, {uid, 0}); }
void sound(const Game& game, uint32_t number);  // 0: none
void refresh_team(const Game& game);
void read_stats(const Game& game, uint32_t entry, int16_t (&stats)[8]);  // the level, then the seven stats

// Everything of a player's sheet but the stats. The techniques' levels are the game's to work out: ask_levels in the
// page's frame, for the player shown.
void read_sheet(uint32_t entry, TeamView& v);
// The two teams of a match, 0 ours: their line in the game's tables, +0x20 the number of the crest, +0x22 the formation's.
inline uint32_t team_line(uint32_t side) { return tables() + 0x17Cu + side * 0x40u; }
inline uint32_t team_crest(uint32_t side) { return rd16(team_line(side) + 0x20u); }
// A picture of the cartridge that fills a screen: its 256 x 192 pixels (RGB15), false when it is not one. Then four times
// larger for the window, with a new number.
bool whole_screen(const std::string& path, std::vector<uint16_t>& out);
TeamPicture enlarge_screen(std::vector<uint16_t> screen, uint32_t& id, bool whole = true, int width = 256, int height = 192);  // not `whole`: clear where nothing is drawn
// A picture of an archive (.SPF_), `across` tiles wide: its pixels (RGB15, art2d::kDrawn on those drawn), empty when it is
// not there. `ground`: its first colour where nothing is drawn.
std::vector<uint16_t> archive_picture(const char* path, std::string_view name, int across, bool ground = false);
void crest(uint32_t team, TeamPlayer& out, bool large = true);  // a team's crest, by its number; `large`: 64 pixels a side; else the 32 of IE1's trees
void ask_levels(const Game& game, uint32_t entry);
// The technique whose name to show: the European cartridges left two of them in Japanese, Darren's own God Hand and Majin
// the Hand, which have the names of Mark's.
constexpr uint32_t technique_named(uint32_t id) { return id == 0xBB ? 0xA2u : id == 0xBA ? 0xB6u : id; }
// A technique of the cartridge's table, at the level of the player whose levels were asked; false: none.
bool read_technique(uint32_t id, uint32_t entry, TeamTechnique& t);
std::string technique_words(uint32_t id);     // on two lines at most
// What the table has of partners: how many, and what they need (0: they are not chosen).
struct Partners {
    uint8_t count = 0, needs = 0;
};
Partners technique_partners(uint32_t id);

// --- The pages ---------------------------------------------------------------------------------------------------

// The buttons just pressed, the arrows that repeat while held, and the area clicked (-1: none).
struct PageInput {
    uint16_t pressed = 0, repeated = 0;
    int area = -1;
};

// A page takes the place of one of the cartridge's scenes: when the game asks for that scene it gets the page's, a
// number no table of the game knows, so the scene before closes as usual, no overlay is loaded, and the two screens
// stay empty until the page leaves.
struct Page {
    uint32_t scene;                                     // the cartridge's
    bool (*wanted)();                                   // false: this time the DS screen (a use the page does not have)
    void (*frame)(const Game& game, const PageInput&);  // once a frame of the game
    void (*forget)();               // another state of the game was loaded: what the page keeps outside it is dropped
    void (*off)(const Game& game);  // the DS screens are asked for while the page is open: its state is put in order
    bool alone = false;             // the cartridge's scene is on the first screen only: the other one keeps its own
    uint32_t second = ~0u;          // what the game asks for on the second screen when it opens this one, ~0: the same scene
};
extern const Page kTeamPage, kSoloTeamPage, kMultiTeamPage, kItemsPage, kEquipmentPage, kFormationPage, kTechniquesPage, kShopPage, kTrainPage, kTrainedPage, kPassPage, kScoutPage, kTransferPage, kSearchPage, kTeamsPage, kIndexPage, kBlogPage, kRecordsPage, kTallyPage, kResultsPage, kBinderPage, kBracketPage, kSavePage, kHelpPage, kRelationsPage, kEmblemPage, kEmblemQuestionPage;  // native_<page>.cpp; native_game.cpp has the list

// The team of the wireless games, "Perf. Multi." (field_menu.cpp): asked of the game in each frame that shows it, then what is
// said of it, and what the cartridge calls its line of the menu.
void ask_results(const Game& game);
bool read_results(FieldMenuTeam& out);
std::string results_word();

bool scene_on(uint32_t scene);  // a page for that scene: pages_on(), or the theme has it
PageTheme theme_on();                // of the pages, None with the dark ones
bool over_on();                      // pages_on() or a theme: for a page over the cartridge's scene that both have
bool pages_on();         // asked for, hooked, and the game layer knows this cartridge: state() can be used
int take_page_area();    // the area clicked, for a page over a screen of the game's: -1 for none
void drop_page_areas();  // what was clicked and not taken
// The shirts' page is over the cartridge's scene (native_shirts.cpp): the buttons the scene gets, once a frame.
uint16_t shirts_frame(const Game& game, uint16_t pressed, int area);
bool shirts_here();  // drawn or not: a replay, which shows the DS screen, takes the clicks too
void shirts_forget();
// The same for the page of the friendly matches (native_friendly.cpp).
uint16_t friendly_frame(const Game& game, uint16_t pressed, int area);
void friendly_forget();
// And for the new member's (native_join.cpp), which has all the buttons.
uint16_t join_frame(const Game& game, PageInput in);
void join_forget();
// And for the name entry's (native_name.cpp), which has all the buttons.
uint16_t name_frame(const Game& game, PageInput in);
void name_forget();
// And for the title's (native_title.cpp).
uint16_t title_frame(const Game& game, PageInput in);
void title_forget();
void title_returns();  // a page over the title gives B: the title's comes back
// And for the map to travel by (native_travel.cpp).
uint16_t travel_frame(const Game& game, PageInput in);
void travel_forget();
// And for the title's gallery (native_gallery.cpp).
uint16_t gallery_frame(const Game& game, PageInput in);
void gallery_forget();
// And for its extras (native_extras.cpp).
uint16_t extras_frame(const Game& game, PageInput in);
void extras_forget();
// And for the training centre (native_osaka.cpp).
uint16_t osaka_frame(const Game& game, PageInput in);
void osaka_forget();
// The cartridge's own settings (game_settings.cpp): an area from kSettingsArea on, whatever screen is shown. Past those of
// the pages and of the field's menu (ntr/field_menu.h).
constexpr int kSettingsArea = 0x202000, kSettingsAreas = 4;
void take_settings(const Game& game, int area);
uint32_t scene_object_of(uint32_t screen);  // 0: none, or it is another page's

uint32_t scene_now();             // the first screen's, 0: none
uint32_t second_scene_now();  // the same for the second screen, the top one on the field
uint32_t scene_base();            // the mode's own, below the screens that it opened: the field, the multiplayer menus...
bool page_open(uint32_t scene);   // the page that replaces `scene` has the two screens, and nothing else is asked for
bool page_shown(uint32_t scene);  // the same, while the pages are asked for: what the window draws
// To another scene, 0: to the one before; `first`: that scene is on the first screen only, the other goes back.
void leave_page(const Game& game, uint32_t scene, uint32_t to, bool first = false);

// One more scene over a screen's: it comes back to the page.
void push_page(const Game& game, uint32_t screen, uint32_t scene);

constexpr int kFadeFrames = 6;
void fade_out(const Game& game);
// Something was chosen on a page opened by the story. Like the DS screens, the page stays until the story, which has a last
// word to say over it, darkens the screen: true then. Where nobody says anything it is after a second. `frames`: the
// page's, counted from kFadeFrames on.
bool story_over(const Game& game, int16_t& frames);
// How dark a page is while it opens and closes.
inline float darkness(int frames, int leaving) {
    if (leaving) return 1 - float(leaving) / float(kFadeFrames);
    return frames >= kFadeFrames ? 0.0f : 1 - float(frames) / float(kFadeFrames);
}

// --- What a page keeps ------------------------------------------------------------------------------------------

// In the game's memory, so that savestates and the rewind have it: the end of the area where the screens' overlays are
// loaded, none of which is there while a page shows. Then a few bytes for the game's routines.
constexpr uint32_t kKept = per_game(0x0216F400u, 0x02172C00u), kKeptSize = 0xF00u, kScratch = kKept + kKeptSize;

// The first word: which page it is and the version of what it keeps. A savestate with another version of a page opens
// it afresh, from what the game has.
constexpr uint32_t kept_mark(uint32_t scene, uint32_t version) { return 0x50000000u | (scene & 0xFFF) << 12 | (version & 0xFFF); }

template <class Kept>
Kept load_kept() {
    static_assert(sizeof(Kept) <= kKeptSize);
    std::array<uint32_t, sizeof(Kept) / 4> words;
    static_assert(sizeof words == sizeof(Kept));
    for (size_t i = 0; i < words.size(); i++) words[i] = rd32(kKept + uint32_t(4 * i));
    return std::bit_cast<Kept>(words);
}

template <class Kept>
void store_kept(const Kept& kept) {
    const auto words = std::bit_cast<std::array<uint32_t, sizeof(Kept) / 4>>(kept);
    for (size_t i = 0; i < words.size(); i++) wr32(kKept + uint32_t(4 * i), words[i]);
}

}  // namespace ntr::native
#endif
