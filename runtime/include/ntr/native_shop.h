// A shop's "Buy" and "Sell" screens as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): what the
// shop has, or the bag's things that can be sold, with their price, and what the chosen one would do for each of the team.
//
// The game's own screens (overlays 47 and 80 of IE1, 52 and 87 of IE2) do not run. What is sold, the prices and the
// limits are the game's (runtime/src/native_shop.cpp).
#pragma once

#include <cstdint>
#include <string>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kShopLines = 9;                        // shown at once
constexpr int kShopPlayers = 16, kShopColumns = 2;   // the team, on two columns
constexpr int kShopStats = 9;                        // the seven stats in the sheet's order, then FP and TP

// The page's areas.
enum ShopArea {
    kShopPrevious = kPagePrevious, kShopNext = kPageNext,
    kShopYes = 0x1A, kShopNo = 0x1B,
    kShopBack = 0x34, kShopOk = 0x36, kShopWear = 0x37, kShopLess = 0x38, kShopMore = 0x39,
    kShopPlayer = 0x100,  // + place in the team
    kShopPick = 0x2000,   // + line
};

enum class ShopMode { List, Sure, Who };          // Who: the one to put the chosen thing on
enum class ShopWhy { Fine, Money, Full };         // why not even one can be bought
enum class ShopKind { Other, Gauge, Worn, Manual };  // what the team's side shows of the chosen thing

struct ShopItem {
    int item = 0;    // 0: no line
    std::string name;
    int kind = 0;    // of the cartridge's list, as page_item_icon has them
    int count = 0;   // in the bag
    int price = 0;   // of one
    bool fresh = false;  // IE2: a manual the club has never had
    TeamTechnique teaches;  // a manual: no name for the others
};

struct ShopPlayer {
    TeamPlayer who;
    int fp = 0, fp_max = 0, tp = 0, tp_max = 0, gain_fp = 0, gain_tp = 0;
    int change[kShopStats] = {};       // against what they wear in its place
    bool can = false;                  // could wear it, or learn it
    bool has = false;                  // wears it, or knows it
};

struct ShopView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    std::string name;                  // the shop's
    bool selling = false;
    ShopMode mode = ShopMode::List;
    ShopItem shown[kShopLines];
    int count = 0, scroll = 0, line = 0;
    ShopItem chosen;
    ShopKind kind = ShopKind::Other;
    std::string about;                 // the cartridge's words on it, on two lines
    int points = 0;                    // Gauge: given back; 999: all of them
    int amount = 1, most = 0;
    ShopWhy why = ShopWhy::Fine;
    int money = 0, total = 0;
    std::string money_word;            // what the cartridge calls them
    ShopPlayer players[kShopPlayers];
    int player = 0;
    bool can_wear = false;             // the chosen thing is in the bag, for somebody
    bool yes = false;
    float fresh = 0;                   // the last deal, 1 to 0
    std::string done;                  // the name of what was bought, sold or put on
    int done_count = 0;                // 0: put on
};

// The page to draw now; false: it is not open.
bool native_shop_view(ShopView& out);

}  // namespace ntr
