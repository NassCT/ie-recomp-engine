// Fingerprints of the originals and our sentences (control_words.cpp). Made with tools/control_words.py,
// which says how to add a language: only the French cartridges were read. No text and no picture of the
// games here, only 64-bit numbers.

// The round buttons of the menus, 13 and 11 pixels wide (the square inside, two pixels in), by drawing.
constexpr Letter kLetters[] = {
    {0x2276AB39E18C1C82ull, A}, {0xC6879E490F0A2B82ull, A},
    {0xF24B6FA852073502ull, B}, {0x24BE8ED6A4FF92EFull, B}, {0xA60EBBB157457F0Bull, B}, {0x220AAA02C1FA3C7Bull, B},
    {0x8F90A3178B5A711Eull, B},
    {0x54DD5D77FE6D8C13ull, X}, {0x57E86A936B26C1BDull, X}, {0x80F2B0E93A1C7BC2ull, X}, {0xF48CFCBE1DB63886ull, X},
    {0x7877B0F844078D53ull, X}, {0xED149E3DF21C0CE5ull, X},
    {0x6AAAA50DEABFDE56ull, Y}, {0xBE09C70C484B1446ull, Y}, {0x40AED84315A34240ull, Y},
};

// "< L" and "R >": the tabs of a screen, then the pages of a list.
constexpr Tab kTabs[] = {
    {0x13FF8DB70B083DD0ull, L, 19, 10, 11, 2},
    {0xB8A404A0F0DE2206ull, R, 20, 10, 1, 2},
    {0xBDB303D65281A873ull, L, 12, 7, 6, 0},
    {0x6D2FE5EA5AB0B335ull, R, 12, 7, 1, 0},
};

// Messages that name the stylus, a DS button or the DS card, the same picture in both games but for one.
constexpr Note kNotes[] = {
    {0x580ED856CC9C25C0ull, 13, 11, 3, 3, 0x0055, Hand, -1, -1, 0, 0, 13, 11},  // wudn_w01: the finger that touches
    {0x6B009EDD442D0C63ull, 13, 11, 3, 3, 0x0055, Hand, -1, -1, 0, 0, 13, 11},  // indn_bg00: the finger that touches
    {0x2D8E824BE852F8CCull, 13, 11, 3, 3, 0x0055, Hand, -1, -1, 0, 0, 13, 11},  // indn_t01: the finger that touches
    {0xC8D7FC9ECA18B618ull, 37, 8, 19, 2, 0xB6DB, Kick, -1, -1, -93, -5, 176, 16},  // mbd_c13
    {0x48BFCF98648BBABAull, 38, 8, 20, 2, 0xB6CD, Kick, -1, -1, -93, -5, 176, 16},  // mbd_c14
    {0xCA0CB69A42E7661Dull, 36, 6, 3, 0, 0xB6DB, CancelPass, -1, -1, -74, -8, 176, 16},  // mbd_c10
    {0x7833D69A66195B5Cull, 196, 14, 160, 3, 0x4511, Loading, -1, -1, -17, -41, 228, 58},  // sfdn_w00
    {0x4F7ACA05887BBAE5ull, 142, 14, 106, 3, 0x4511, Saving, -1, -1, -44, -41, 228, 58},  // sfdn_w05
    {0xA57FA11D4CB3AF8Aull, 133, 12, 1, 5, 0x9243, LoadFailed, -1, -1, -33, -41, 184, 56},  // sfdn_w02
    {0x246538B957ACE352ull, 134, 12, 1, 5, 0x9243, SaveFailed, -1, -1, -23, -41, 184, 56},  // sfdn_w08
    {0x4F6478E6153F58EDull, 142, 13, 106, 3, 0x4511, Saving, -1, -1, -37, -40, 212, 52},  // save_w00
    {0x900FB9967BAA82A5ull, 163, 12, 44, 5, 0x9111, Settings, 32, 109, -2, -25, 196, 44},  // syup_bg02
    {0x8D1A16EA6963F5D9ull, 100, 14, 0, 0, 0x0000, RunButton, 80, 102, -20, -1, 136, 16},  // sydn_bg01 (IE1)
    {0x9928EF3AB5C6847Dull, 60, 9, 0, 0, 0x0000, RunButton, 95, 6, -25, 0, 116, 10},  // sydn_bg01 (IE2)
};

// Whole screens: our card, its page and number of pages, the light of the original. The comment is the
// name of the picture in the game's files.
constexpr Card kCards[] = {
    // Inazuma Eleven 1, French
    {0x18E7BD769FC084DEull, Burst, 1, 2, 123},  // mbd_tutorial_21
    {0xCFF69712AF563058ull, Burst, 0, 0, 123},  // mbd_tutorial_21a
    {0x9308449760C4A65Bull, Announce, 0, 0, 136},  // mpd_m01
    {0xE39F9A0DA80D5996ull, Move, 1, 6, 151},  // tt10
    {0x3132CC104BAE91BAull, Move, 0, 0, 151},  // tt10a
    {0x7683F806B1204872ull, Intercept, 1, 3, 148},  // tt11
    {0x85BBF67038F81B7Eull, Intercept, 0, 0, 148},  // tt11a
    {0x09104B4473B73F13ull, Pass, 2, 6, 149},  // tt20
    {0xE19EC5626CD5DE64ull, Pass, 0, 0, 149},  // tt20a
    {0x38A7418530B3FE5Full, PassAndGo, 2, 3, 150},  // tt21
    {0xF5D5021F82C40A70ull, PassAndGo, 0, 0, 149},  // tt21a
    {0x5C0FFC38C4495590ull, Plan, 3, 3, 141},  // tt22
    {0x89CB4E086CEA613Eull, Plan, 0, 0, 140},  // tt22a
    {0xEF238D266E1D19E0ull, Shoot, 3, 6, 146},  // tt23
    {0x5C3A0F98E6EF04FBull, Shoot, 0, 0, 145},  // tt23a
    {0xB05B3A82372980A2ull, Force, 1, 3, 155},  // tt27
    {0x2A8327EA0CADFC0Full, Force, 0, 0, 155},  // tt27a
    {0x60989BFD7801631Cull, Sprint, 2, 3, 155},  // tt28
    {0x4B7536F5D71109E4ull, Sprint, 0, 0, 155},  // tt28a
    {0x24998DC7071A9BFBull, Special, 0, 0, 133},  // tt30
    {0x827668B4EAB1012Full, TimeOut, 0, 0, 155},  // tt31
    {0x4BADF1E253FBF327ull, Walk, 4, 6, 165},  // tt80
    {0x7028C9AEE411AD72ull, Walk, 0, 0, 165},  // tt80a
    {0x3281DFA27243E9E4ull, Menu, 5, 6, 121},  // tt81
    {0xB61F80D3E3E168B5ull, Menu, 0, 0, 120},  // tt81a
    {0xAE9AF1C79A871192ull, Talk, 6, 6, 105},  // tt82
    {0x34DE3A16D7BECB74ull, Talk, 0, 0, 105},  // tt82a
    {0x5AEC8BD361EEA04Eull, Recap, 0, 0, 101},  // tt83a
    {0xB8A39F9826E19633ull, Swap, 0, 0, 116},  // tt85
    {0x5863420043389E4Eull, LongShot, 0, 0, 120},  // tt88
    // Inazuma Eleven 2, French
    {0xC34A7A829BE4D12Dull, Move, 1, 3, 152},  // tt10
    {0x0A0573F65AA5735Aull, Intercept, 1, 3, 148},  // tt11
    {0xE738837F4ACE8E87ull, Pass, 2, 3, 149},  // tt20
    {0xA419E6EC75BAA426ull, PassAndGo, 3, 3, 150},  // tt21
    {0x0E0B7EE6E89139F5ull, Plan, 3, 3, 140},  // tt22
    {0x4AFD0F19E1F51787ull, Shoot, 2, 3, 146},  // tt23
    {0xB13EB9A3AF5A1AD5ull, Force, 1, 3, 154},  // tt27
    {0x9B72A1815D96E313ull, Sprint, 2, 3, 155},  // tt28
    {0x769C828603FAA9A2ull, Special, 1, 6, 133},  // tt30
    {0x5E3A58B3D1A5C20Bull, TimeOut, 3, 3, 155},  // tt31
    {0x6A00F0A8B73B66ECull, Walk, 1, 4, 142},  // tt80
    {0x1888F1D22358D78Aull, Menu, 2, 4, 127},  // tt81
    {0x69403BF57A9162AAull, Talk, 3, 4, 110},  // tt82
    {0xC840DC6902C81572ull, Swap, 0, 0, 118},  // tt85
    {0x51E9139B43FEAB70ull, LongShot, 0, 0, 121},  // tt88
    {0x1ABCB6246CB88679ull, Burst, 1, 3, 124},  // tt91
};

// Lines of dialogue. {A}, {B}, {X}, {Y}: the player's key or button; {MOVE}: the stick, the arrows or
// the four keys. "\f" starts a page of the box: as many as the original. The rows are cut in the game.
constexpr Sentence kSentences[] = {
    // Inazuma Eleven 1
    {0xA269759AA03A9B69ull, "Ouvre le menu avec {X}.\fLà, va dans Inventaire, puis dans Objets."},
    {0x3FE2B28EE99D0DD4ull, "Choisis un objet dans la liste, puis valide avec {A}: il est utilisé!"},
    {0x5135431D9F53B7D5ull, "Ouvre encore le menu avec {X}, puis va dans Inventaire et dans Equipement."},
    {0x0C36DC840260EF45ull, "Place-toi sur la pièce à changer, puis valide avec {A}."},
    {0xDBBD2DDC0C965C51ull, "Pour enlever un objet porté, place-toi dessus, fais {Y} et choisis Retirer!"},
    {0x9DC98B209DFDBA9Full, "D'abord, une astuce pour aller plus vite.\fMarche en gardant {B} enfoncé: tu te mets à courir!\fCela se règle aussi: ouvre le menu avec {X}, puis va dans Système et Paramètres.\fPrends ce que tu préfères."},
    {0x438FACF0BC4CA169ull, "Envie de changer l'équipe? Ouvre le menu avec {X} et choisis Joueurs."},
    {0x2D660CC48E432B26ull, "Jette un œil à ta formation: ouvre le menu avec {X} et choisis Formation!"},
    // Inazuma Eleven 2
    {0xAB5D2E48B16D8FE8ull, "Eh bien, quelle hâte! Pour aller plus vite, garde {B} enfoncé et avance avec {MOVE}."},
    {0xDD73F343265A71ABull, "Garde {B} enfoncé et avance avec {MOVE}!"},
    {0x98F023FDAE3CC2F9ull, "Vas-y, garde {B} enfoncé et cours!"},
    {0xA66929711435FF60ull, "En retard? Garde {B} enfoncé et avance avec {MOVE}: tu iras bien plus vite."},
    {0x7F5F1136322D8D1Full, "Si tu lâches {B}, tu te remets à marcher."},
    {0x4AD65E3B407653E0ull, "Ton prochain objectif est écrit sous la carte."},
    {0x6EEB2557CE990DB5ull, "Pour marcher tranquillement, avance juste avec {MOVE}."},
    {0xC1F1BAB7A6E4966Cull, "Et si tu gardes {B} enfoncé en même temps, tu cours."},
    {0x40919F2DA5EE525Full, "Un trou de mémoire? Ouvre le menu avec {X}, puis va dans Système et dans Aide."},
    {0x57B615D01AC99F99ull, "Des matchs amicaux? C'est possible dès maintenant! D'autres équipes n'attendent que vous!"},
    {0x1ADFDE0B7BF98807ull, "Dans quelle équipe cherches-tu un joueur? Pour revenir en arrière, fais {B}."},
};
