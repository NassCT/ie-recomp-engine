// Fingerprints of the originals and our sentences (control_words.cpp). Made with tools/control_words.py,
// which says how to add a language: the French, English, Spanish, Italian and Japanese (IE1) cartridges were read, both
// versions of IE2 in French and English. No text and no picture of the games here, only 64-bit numbers.

// The round buttons of the menus, 13 and 11 pixels wide (the square inside, two pixels in), by drawing.
constexpr Letter kLetters[] = {
    {0x2276AB39E18C1C82ull, A}, {0xC6879E490F0A2B82ull, A},
    {0xF24B6FA852073502ull, B}, {0x24BE8ED6A4FF92EFull, B}, {0xA60EBBB157457F0Bull, B}, {0x220AAA02C1FA3C7Bull, B},
    {0x8F90A3178B5A711Eull, B},
    {0x54DD5D77FE6D8C13ull, X}, {0x57E86A936B26C1BDull, X}, {0x80F2B0E93A1C7BC2ull, X}, {0xF48CFCBE1DB63886ull, X},
    {0x7877B0F844078D53ull, X}, {0xED149E3DF21C0CE5ull, X},
    {0x9E163900BBA95175ull, A}, {0xDEE80C9CA9E3D597ull, B},  // grey (IE1 Japan)
    {0x6AAAA50DEABFDE56ull, Y}, {0xBE09C70C484B1446ull, Y}, {0x40AED84315A34240ull, Y},
};

// "< L" and "R >": the tabs of a screen, then the pages of a list.
constexpr Tab kTabs[] = {
    {0x13FF8DB70B083DD0ull, L, 19, 10, 11, 2},
    {0xB8A404A0F0DE2206ull, R, 20, 10, 1, 2},
    {0xBDB303D65281A873ull, L, 12, 7, 6, 0},
    {0x6D2FE5EA5AB0B335ull, R, 12, 7, 1, 0},
};

// Messages that name the stylus, a DS button or the DS card, most of them the same picture in both games.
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
    {0x288ECA5B94F86FF1ull, 25, 7, 1, 1, 0xB6DB, Kick, -1, -1, -39, -8, 176, 16},  // mbd_c13 (English)
    {0x6296F2DF9C37EFCDull, 29, 7, 2, 1, 0xB6D9, Kick, -1, -1, -26, -8, 176, 16},  // mbd_c14 (English)
    {0x3BA956BE4015DDECull, 39, 5, 21, 0, 0xB6D9, CancelPass, -1, -1, -42, -8, 176, 16},  // mbd_c10 (English)
    {0xFB5372DCA43F4565ull, 144, 12, 86, 7, 0x9115, Loading, -1, -1, -38, -42, 228, 58},  // sfdn_w00 (English)
    {0xA428983F9FF76093ull, 148, 12, 1, 4, 0xA18D, Saving, -1, -1, -45, -41, 228, 58},  // sfdn_w05 (English)
    {0x4FCBF7826CC041ECull, 104, 13, 81, 7, 0xA491, LoadFailed, -1, -1, -20, -41, 184, 56},  // sfdn_w02 (English)
    {0x6630851397B9A212ull, 60, 11, 13, 5, 0x9449, SaveFailed, -1, -1, -24, -42, 184, 56},  // sfdn_w08 (English)
    {0x839D363F730D34B5ull, 148, 12, 1, 4, 0xA18D, Saving, -1, -1, -38, -40, 212, 52},  // save_w00 (English)
    {0xDF6AB83F35DB53E1ull, 141, 14, 48, 4, 0xBC89, Settings, 41, 109, -11, -25, 196, 44},  // syup_bg02 (English)
    {0x0B897A3B7DC88484ull, 100, 14, 0, 0, 0x0000, RunButton, 80, 102, -20, -1, 136, 16},  // sydn_bg01 (IE1, English)
    {0xC3385EA0FA4814D6ull, 26, 4, 2, 0, 0x9B6D, Kick, -1, -1, -61, -8, 176, 16},  // mbd_c13 (Italian)
    {0xE4249ADEBD51F044ull, 38, 5, 1, 0, 0xB6DB, Kick, -1, -1, -114, -8, 176, 16},  // mbd_c14 (Italian)
    {0x2B8B02C81FD4C26Bull, 52, 6, 28, 0, 0xB6DB, CancelPass, -1, -1, -114, -8, 176, 16},  // mbd_c10 (Italian)
    {0x1DC9491D0E0B54E8ull, 209, 14, 51, 4, 0x9AF1, Loading, -1, -1, -11, -40, 228, 58},  // sfdn_w00 (Italian)
    {0x40DA8FD8318A56CEull, 166, 14, 134, 6, 0xA151, Saving, -1, -1, -42, -41, 228, 58},  // sfdn_w05 (Italian)
    {0xD31A59B2E081F479ull, 162, 13, 5, 5, 0x9245, LoadFailed, -1, -1, -17, -40, 184, 56},  // sfdn_w02 (Italian)
    {0xBE809CA3C4DA0A85ull, 180, 14, 6, 5, 0x9245, SaveFailed, -1, -1, -3, -41, 184, 56},  // sfdn_w08 (Italian)
    {0xB88FD4EA67CBAE50ull, 165, 14, 133, 6, 0xA151, Saving, -1, -1, -36, -40, 212, 52},  // save_w00 (Italian)
    {0x54CD2DFDD25C39D0ull, 125, 15, 57, 5, 0x488D, Settings, 65, 108, -35, -24, 196, 44},  // syup_bg02 (Italian)
    {0x590BA9717396007Dull, 100, 14, 0, 0, 0x0000, RunButton, 80, 102, -20, -1, 136, 16},  // sydn_bg01 (IE1, Italian)
    {0xF8C89A2EF23B8079ull, 147, 12, 87, 7, 0xA225, Saving, -1, -1, -38, -40, 212, 52},  // save_w00 (IE2, English)
    {0x20E6AC4C5646DDAFull, 60, 9, 0, 0, 0x0000, RunButton, 95, 6, -25, 0, 116, 10},  // sydn_bg01 (IE2, English)
    {0xC1A4DA2D8B911E72ull, 62, 11, 13, 5, 0x9449, SaveFailed, -1, -1, -24, -42, 184, 56},  // svdn_i03 (English)
    {0xE365E81D3AD7B7D9ull, 84, 13, 7, 9, 0xAA8F, Saving, -1, -1, -64, -20, 212, 52},  // save_w00 (IE1, Japanese)
    {0x2B398DF36E104457ull, 126, 13, 32, 0, 0xA105, LoadFailed, -1, -1, -29, -6, 184, 56},  // sfdn_i09 (IE1, Japanese)
    {0x9402E320785C5D8Dull, 126, 13, 33, 0, 0x5085, SaveFailed, -1, -1, -29, -6, 184, 56},  // svdn_i03 (IE1, Japanese)
    {0x4005B21260C1B514ull, 32, 7, 15, 1, 0xA955, Kick, -1, -1, -31, -6, 176, 16},  // mbd_c13 (Spanish)
    {0x32B5A50C3E086E42ull, 32, 7, 15, 1, 0xA955, Kick, -1, -1, -32, -6, 176, 16},  // mbd_c14 (Spanish)
    {0xD86EB5F0F2838C28ull, 43, 7, 10, 1, 0xB6DB, CancelPass, -1, -1, -69, -6, 176, 16},  // mbd_c10 (Spanish)
    {0x46AA338EFD26EF8Bull, 175, 12, 9, 3, 0x844B, Loading, -1, -1, -44, -24, 228, 58},  // sfdn_w00 (IE1, Spanish)
    {0x057029CCC30EC1BBull, 165, 12, 0, 3, 0xD3D1, Saving, -1, -1, -43, -42, 228, 58},  // sfdn_w05 (IE1, Spanish)
    {0x77E24CD7ECAFB198ull, 141, 11, 58, 4, 0xA249, LoadFailed, -1, -1, -31, -6, 184, 56},  // sfdn_w02 (IE1, Spanish)
    {0x0041CE4CC2D660DBull, 144, 11, 56, 4, 0xA249, SaveFailed, -1, -1, -26, -6, 184, 56},  // sfdn_w08 (IE1, Spanish)
    {0x78590489977A293Dull, 165, 12, 0, 3, 0xA7A3, Saving, -1, -1, -35, -41, 212, 52},  // save_w00 (IE1, Spanish)
    {0xAB7B1B5E4312B68Bull, 155, 12, 33, 3, 0xA44B, Settings, 41, 92, -11, -8, 196, 44},  // syup_bg02 (IE1, Spanish)
    {0xF31E2BC2984C0F89ull, 171, 12, 19, 4, 0x9245, Loading, -1, -1, -42, -24, 228, 58},  // sfdn_w00 (IE2, Spanish)
    {0x78ACDF3D5400942Bull, 150, 30, 57, 4, 0x9245, Saving, -1, -1, -46, -23, 228, 58},  // sfdn_w05 (IE2, Spanish)
    {0xCCE4626191532F74ull, 139, 11, 33, 4, 0x8A51, LoadFailed, -1, -1, -27, -6, 184, 56},  // sfdn_w02 (IE2, Spanish)
    {0x9C726E0B2048423Full, 145, 11, 96, 3, 0xA645, SaveFailed, -1, -1, -26, -6, 184, 56},  // sfdn_w08 (IE2, Spanish)
    {0x364DF9988F3F974Eull, 150, 29, 56, 4, 0x9245, Saving, -1, -1, -34, -22, 212, 52},  // save_w00 (IE2, Spanish)
    {0x17ED73D4AC21ADB3ull, 100, 14, 0, 0, 0x0000, RunButton, 80, 102, -62, -1, 220, 16},  // sydn_bg01 (IE1, Spanish)
    {0x738B7EFD6615DEA4ull, 60, 9, 0, 0, 0x0000, RunButton, 95, 6, -65, 0, 196, 10},  // sydn_bg01 (IE2, Spanish)
    {0xDDD54615BE7D8F82ull, 60, 9, 0, 0, 0x0000, RunButton, 95, 6, -25, 0, 116, 10},  // sydn_bg01 (IE2, Italian)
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
    // Inazuma Eleven 1, English
    {0x4F1CE60C9EA0D984ull, Burst, 1, 2, 123},  // mbd_tutorial_21
    {0x2A2F31B34BF67306ull, Burst, 0, 0, 123},  // mbd_tutorial_21a
    {0x07D6DF779C99449Bull, Announce, 0, 0, 136},  // mpd_m01
    {0x97514DE688681E9Bull, Move, 1, 6, 151},  // tt10
    {0xCDFDE306BA863D17ull, Move, 0, 0, 150},  // tt10a
    {0xA27DA5897197A697ull, Intercept, 1, 3, 147},  // tt11
    {0x30202975EA346CCFull, Intercept, 0, 0, 147},  // tt11a
    {0x69EBD066D98622A3ull, Pass, 2, 6, 149},  // tt20
    {0x1466B3A218FDF1EDull, Pass, 0, 0, 148},  // tt20a
    {0xBA9368E6ECFECE28ull, PassAndGo, 2, 3, 148},  // tt21
    {0x05D69E393D890F58ull, PassAndGo, 0, 0, 148},  // tt21a
    {0xEA8E535886EE62A8ull, Plan, 3, 3, 141},  // tt22
    {0x85F620E9013CD6FFull, Plan, 0, 0, 141},  // tt22a
    {0x2061777A2CB2D3ACull, Shoot, 3, 6, 146},  // tt23
    {0x0B43E16F12D664CFull, Shoot, 0, 0, 146},  // tt23a
    {0x6068203DD09ACCB6ull, Force, 1, 3, 155},  // tt27
    {0x19DB0D51045203C7ull, Force, 0, 0, 155},  // tt27a
    {0x6DBF9E830E0906E6ull, Sprint, 2, 3, 155},  // tt28
    {0x82394C2CB9085EA6ull, Sprint, 0, 0, 155},  // tt28a
    {0xF1F143C8674FAEEDull, Special, 0, 0, 135},  // tt30
    {0x74AA6CD91650FDC4ull, TimeOut, 0, 0, 154},  // tt31
    {0xD997C9B1D1B321DAull, Walk, 4, 6, 162},  // tt80
    {0x6D08EB95DABF869Cull, Walk, 0, 0, 162},  // tt80a
    {0x35F0E92541220908ull, Menu, 5, 6, 119},  // tt81
    {0xAF112EE2C863741Full, Menu, 0, 0, 119},  // tt81a
    {0x36363940349DA7CDull, Talk, 6, 6, 105},  // tt82
    {0xAD55EEA7505475B5ull, Talk, 0, 0, 104},  // tt82a
    {0x8FE7D6E48302C8E5ull, Recap, 0, 0, 102},  // tt83a
    {0x859CAC432E4746EEull, Swap, 0, 0, 114},  // tt85
    {0xDB2A42E8B8EBA17Cull, LongShotS, 0, 0, 116},  // tt88
    // Inazuma Eleven 2, English
    {0x10A22AF8A7B00F70ull, Move, 1, 3, 151},  // tt10
    {0x295ECA000A1B8F24ull, Pass, 2, 3, 149},  // tt20
    {0x21E3ED37D36F5D50ull, PassAndGo, 3, 3, 148},  // tt21
    {0xD4F3B2016AB24899ull, Plan, 3, 3, 141},  // tt22
    {0x248CCBFBE8634BDBull, Shoot, 2, 3, 146},  // tt23
    {0xFF65FF35A7430B32ull, Force, 1, 3, 155},  // tt27
    {0x02176B8505583941ull, Sprint, 2, 3, 156},  // tt28
    {0x5EC4A073FB793415ull, Special, 1, 6, 135},  // tt30
    {0x712C9B52DC6A7CC8ull, TimeOut, 3, 3, 154},  // tt31
    {0x8DD79606C5EF5B42ull, Walk, 1, 4, 142},  // tt80
    {0x94F83A9E98BDCEC1ull, Menu, 2, 4, 121},  // tt81
    {0x8485106F6AE4B05Aull, Talk, 3, 4, 110},  // tt82
    {0xC889FCE0CED5389Cull, Swap, 0, 0, 120},  // tt85
    {0xEED8CD5F281A594Full, LongShotS, 0, 0, 119},  // tt88
    {0x19739DC7570303BFull, Burst, 1, 3, 124},  // tt91
    // Inazuma Eleven 1, Italian
    {0x48D8E4DAE1486D14ull, Burst, 1, 2, 122},  // mbd_tutorial_21
    {0x203D6E0AB7553A2Dull, Burst, 0, 0, 122},  // mbd_tutorial_21a
    {0xE88AFA4F81686938ull, Announce, 0, 0, 136},  // mpd_m01
    {0x7A6EFEB64A4D163Cull, Move, 1, 6, 151},  // tt10
    {0xC8780FD1AD4C36B2ull, Move, 0, 0, 151},  // tt10a
    {0xF3635AB78E5908E7ull, Intercept, 1, 3, 149},  // tt11
    {0xC7F36D41AD419A2Bull, Intercept, 0, 0, 149},  // tt11a
    {0x9E839001AF073CD7ull, Pass, 2, 6, 149},  // tt20
    {0x10383DD6BE27CDBAull, Pass, 0, 0, 149},  // tt20a
    {0x440B871EA8D88444ull, PassAndGo, 2, 3, 150},  // tt21
    {0x7F340ED0809EE01Cull, PassAndGo, 0, 0, 150},  // tt21a
    {0x0610758FDFABB90Dull, Plan, 3, 3, 140},  // tt22
    {0xF818C12DB01D6EFDull, Plan, 0, 0, 140},  // tt22a
    {0x4D1D83325310A31Full, Shoot, 3, 6, 145},  // tt23
    {0x9D532ACA726A2479ull, Shoot, 0, 0, 145},  // tt23a
    {0xB63B01E1785951BFull, Force, 1, 3, 156},  // tt27
    {0x25ED42047A4BC3C5ull, Force, 0, 0, 156},  // tt27a
    {0x16E3BDFDCE154EF5ull, Sprint, 2, 3, 156},  // tt28
    {0xFE5069AA5C89AE3Dull, Sprint, 0, 0, 155},  // tt28a
    {0x4A728FFF2E1D174Aull, Special, 0, 0, 134},  // tt30
    {0x34CE92966F571CFBull, TimeOut, 0, 0, 153},  // tt31
    {0xA40581554A3737A6ull, Walk, 4, 6, 162},  // tt80
    {0x4286B7BBB5B2B986ull, Walk, 0, 0, 162},  // tt80a
    {0x6F915F65999CC5DBull, Menu, 5, 6, 119},  // tt81
    {0x967F7DD10FE028B2ull, Menu, 0, 0, 119},  // tt81a
    {0xD3E7D3067E9A0846ull, Talk, 6, 6, 102},  // tt82
    {0x8A7AEAD4B631D09Dull, Talk, 0, 0, 102},  // tt82a
    {0x8D11BB45E32AD1ABull, Recap, 0, 0, 101},  // tt83a
    {0x0FAD590BB06F79A4ull, Swap, 0, 0, 118},  // tt85
    {0x5369CA98B0066AE1ull, LongShotS, 0, 0, 119},  // tt88
    // Inazuma Eleven 2, Italian: the page of the match and tt11 are IE1's
    {0x2DDACB9029EC5122ull, Move, 1, 3, 152},  // tt10
    {0x4F3EDFA72670BE61ull, Pass, 2, 3, 149},  // tt20
    {0x16C09632E1A31BEBull, PassAndGo, 3, 3, 151},  // tt21
    {0x4668540888F91784ull, Plan, 3, 3, 140},  // tt22
    {0x2623043750BC429Aull, Shoot, 2, 3, 146},  // tt23
    {0x0C077A915BDAB5C4ull, Force, 1, 3, 156},  // tt27
    {0x7BE6A0C333AAF3E4ull, Sprint, 2, 3, 156},  // tt28
    {0x1CA70042FEFB042Bull, Special, 1, 6, 135},  // tt30
    {0xF2B70CA6403D3A8Eull, TimeOut, 3, 3, 154},  // tt31
    {0x47A5667D82A9DFE5ull, Walk, 1, 4, 143},  // tt80
    {0x78407481D7EE8CF5ull, Menu, 2, 4, 127},  // tt81
    {0x3384C9E21053ADDBull, Talk, 3, 4, 108},  // tt82
    {0x0C8CC161500AA062ull, Swap, 0, 0, 117},  // tt85
    {0x05F0DA5FBB300138ull, LongShot, 0, 0, 119},  // tt88
    {0x3C41119FBEAA0B45ull, Burst, 1, 3, 123},  // tt91
    // Inazuma Eleven 1, Spanish
    {0x5BD7E76F002EECD4ull, Burst, 1, 2, 122},  // mbd_tutorial_21
    {0xC98A6E5AA9497DCAull, Burst, 0, 0, 122},  // mbd_tutorial_21a
    {0xC19BB17376662D52ull, Announce, 0, 0, 136},  // mpd_m01
    {0x92B4558529AFD3D8ull, Move, 1, 6, 151},  // tt10
    {0x4796B0B2D691DF3Full, Move, 0, 0, 151},  // tt10a
    {0x172EC8B8E8B25E7Full, Intercept, 1, 3, 148},  // tt11
    {0x17D26457C1EB7317ull, Intercept, 0, 0, 148},  // tt11a
    {0x79D0D73038C71AA5ull, Pass, 2, 6, 149},  // tt20
    {0x3AF6C26B5E313131ull, Pass, 0, 0, 149},  // tt20a
    {0xA5484A9F202512A4ull, PassAndGo, 2, 3, 149},  // tt21
    {0x8BD9F3CCB70BDBFEull, PassAndGo, 0, 0, 149},  // tt21a
    {0x47345A81A987A9B7ull, Plan, 3, 3, 142},  // tt22
    {0x1C70A80F9E74E14Cull, Plan, 0, 0, 142},  // tt22a
    {0x2D8A4FCD98E91404ull, Shoot, 3, 6, 146},  // tt23
    {0x489CE8A3BD45817Eull, Shoot, 0, 0, 146},  // tt23a
    {0xB3B8D1115D9E34BAull, Force, 1, 3, 156},  // tt27
    {0x705E73AAB184F7D3ull, Force, 0, 0, 156},  // tt27a
    {0x875703A022D95346ull, Sprint, 2, 3, 156},  // tt28
    {0x946302426E8ECD49ull, Sprint, 0, 0, 155},  // tt28a
    {0x8C898B14AFA7CFA1ull, Special, 0, 0, 134},  // tt30
    {0x7BA1AB50777B1518ull, TimeOut, 0, 0, 156},  // tt31
    {0x07D9A28BE617AA9Dull, Walk, 4, 6, 163},  // tt80
    {0xD6A887CCD16635F6ull, Walk, 0, 0, 163},  // tt80a
    {0xADE75C9BA2E1D5C8ull, Menu, 5, 6, 122},  // tt81
    {0xABE222918B227D90ull, Menu, 0, 0, 121},  // tt81a
    {0x58589057214B0423ull, Talk, 6, 6, 105},  // tt82
    {0x489D0B749320AE0Dull, Talk, 0, 0, 104},  // tt82a
    {0x8FACB57616637C10ull, Recap, 0, 0, 102},  // tt83a
    {0xB91E2FCF4FA30572ull, Swap, 0, 0, 116},  // tt85
    {0xBAD16E96D18CF386ull, LongShotS, 0, 0, 119},  // tt88
    // Inazuma Eleven 2, Spanish: the page of the match and tt11 are IE1's
    {0x88D5B831643A1C46ull, Move, 1, 3, 152},  // tt10
    {0x6D344EA12263B278ull, Pass, 2, 3, 150},  // tt20
    {0xAC2053103F5CB783ull, PassAndGo, 3, 3, 149},  // tt21
    {0x08EB79CA4478F777ull, Plan, 3, 3, 141},  // tt22
    {0x91B7B41E28095477ull, Shoot, 2, 3, 147},  // tt23
    {0xF6C95E5B373B2215ull, Force, 1, 3, 155},  // tt27
    {0x7E2DA39090C10F82ull, Sprint, 2, 3, 156},  // tt28
    {0xFD53489ABC351917ull, Special, 1, 6, 136},  // tt30
    {0x3711B4FD760DD5D8ull, TimeOut, 3, 3, 156},  // tt31
    {0x85A1DA6EF78779C1ull, Walk, 1, 4, 142},  // tt80
    {0x7A3E1A36D15B6F69ull, Menu, 2, 4, 123},  // tt81
    {0x2EA3AE4D48E264E9ull, Talk, 3, 4, 112},  // tt82
    {0xA072E25AEBF5070Aull, Swap, 0, 0, 118},  // tt85
    {0x4D0DF14785A8EB0Aull, LongShot, 0, 0, 121},  // tt88
    {0x43473C7360E7704Dull, Burst, 1, 3, 125},  // tt91
    // Inazuma Eleven 1, Japanese: tt81 shows how to walk with the stylus. Its burning phase starts by itself (three
    // players have shot), so its page is true as it is.
    {0xCC3E2BC0DF3E63E7ull, AnnounceAuto, 0, 0, 136},  // mpd_m01
    {0xC6E818E660DCBB32ull, Move, 1, 6, 151},  // tt10
    {0x8F5EE2187764925Full, Move, 0, 0, 150},  // tt10a
    {0xE9BBCA122192F90Cull, Intercept, 1, 3, 149},  // tt11
    {0x939743D2600BF71Bull, Intercept, 0, 0, 148},  // tt11a
    {0x18744912366634DEull, Pass, 2, 6, 150},  // tt20
    {0xF31FD4B6572C5325ull, Pass, 0, 0, 150},  // tt20a
    {0xE7C7FD077842D314ull, PassAndGo, 2, 3, 149},  // tt21
    {0xE3DA750291F5AEC0ull, PassAndGo, 0, 0, 149},  // tt21a
    {0xBF2BDEE7ECA19591ull, Plan, 3, 3, 136},  // tt22
    {0x1FC4BEAF144497B0ull, Plan, 0, 0, 136},  // tt22a
    {0xB7AF4710186A8701ull, Shoot, 3, 6, 145},  // tt23
    {0xBF8B21F5362507D1ull, Shoot, 0, 0, 145},  // tt23a
    {0xB8E9B3D9B2445A15ull, Force, 1, 3, 156},  // tt27
    {0x5732250691F5D82Full, Force, 0, 0, 156},  // tt27a
    {0x0D041693A8A934ECull, Sprint, 2, 3, 157},  // tt28
    {0x9B3928113C6F2CFCull, Sprint, 0, 0, 156},  // tt28a
    {0xC1149920315B2CD2ull, Special, 0, 0, 136},  // tt30
    {0xBC8CE37D81286AE0ull, TimeOut, 0, 0, 156},  // tt31
    {0x8BC13E7274772D8Dull, Walk, 4, 6, 160},  // tt80
    {0x201A517EE9F41A66ull, Walk, 0, 0, 159},  // tt80a
    {0x3D97980FF20951AAull, Menu, 5, 6, 122},  // tt81
    {0x5704F3158F1B4D4Cull, Menu, 0, 0, 122},  // tt81a
    {0x4D0932DA42B0DC12ull, Talk, 6, 6, 108},  // tt82
    {0x912A5D846385A316ull, Talk, 0, 0, 107},  // tt82a
    {0xCDB843A9A2E0401Full, Recap, 0, 0, 105},  // tt83a
};

// Lines of dialogue. {A}, {B}, {X}, {Y}: the player's key or button; {MOVE}: the stick, the arrows or
// the four keys. "\f" starts a page of the box: as many as the original. The rows are cut in the game.
constexpr Sentence kSentences[] = {
    // Inazuma Eleven 1, French
    {0xA269759AA03A9B69ull, "fr", "Ouvre le menu avec {X}.\fLà, va dans Inventaire, puis dans Objets."},
    {0x3FE2B28EE99D0DD4ull, "fr", "Choisis un objet dans la liste, puis valide avec {A}: il est utilisé!"},
    {0x5135431D9F53B7D5ull, "fr", "Ouvre encore le menu avec {X}, puis va dans Inventaire et dans Equipement."},
    {0x0C36DC840260EF45ull, "fr", "Place-toi sur la pièce à changer, puis valide avec {A}."},
    {0xDBBD2DDC0C965C51ull, "fr", "Pour enlever un objet porté, place-toi dessus, fais {Y} et choisis Retirer!"},
    {0x9DC98B209DFDBA9Full, "fr", "D'abord, une astuce pour aller plus vite.\fMarche en gardant {B} enfoncé: tu te mets à courir!\fCela se règle aussi: ouvre le menu avec {X}, puis va dans Système et Paramètres.\fPrends ce que tu préfères."},
    {0x438FACF0BC4CA169ull, "fr", "Envie de changer l'équipe? Ouvre le menu avec {X} et choisis Joueurs."},
    {0x2D660CC48E432B26ull, "fr", "Jette un œil à ta formation: ouvre le menu avec {X} et choisis Formation!"},
    // Inazuma Eleven 2, French
    {0xAB5D2E48B16D8FE8ull, "fr", "Eh bien, quelle hâte! Pour aller plus vite, garde {B} enfoncé et avance avec {MOVE}."},
    {0xDD73F343265A71ABull, "fr", "Garde {B} enfoncé et avance avec {MOVE}!"},
    {0x98F023FDAE3CC2F9ull, "fr", "Vas-y, garde {B} enfoncé et cours!"},
    {0xA66929711435FF60ull, "fr", "En retard? Garde {B} enfoncé et avance avec {MOVE}: tu iras bien plus vite."},
    {0x7F5F1136322D8D1Full, "fr", "Si tu lâches {B}, tu te remets à marcher."},
    {0x4AD65E3B407653E0ull, "fr", "Ton prochain objectif est écrit sous la carte."},
    {0x6EEB2557CE990DB5ull, "fr", "Pour marcher tranquillement, avance juste avec {MOVE}."},
    {0xC1F1BAB7A6E4966Cull, "fr", "Et si tu gardes {B} enfoncé en même temps, tu cours."},
    {0x40919F2DA5EE525Full, "fr", "Un trou de mémoire? Ouvre le menu avec {X}, puis va dans Système et dans Aide."},
    {0x57B615D01AC99F99ull, "fr", "Des matchs amicaux? C'est possible dès maintenant! D'autres équipes n'attendent que vous!"},
    {0x1ADFDE0B7BF98807ull, "fr", "Dans quelle équipe cherches-tu un joueur? Pour revenir en arrière, fais {B}."},
    // Inazuma Eleven 1, English
    {0xC32F6D2AA19982E7ull, "en", "Open the menu with {X}.\fSelect Inventory, then Items."},
    {0x6EC343E0FC6207E9ull, "en", "Choose an item in the list, then use it with {A}!"},
    {0x5B90EBBFCB2662B6ull, "en", "Open the menu with {X} again, then select Inventory and Equip..."},
    {0x876D1E43BCFF82D0ull, "en", "To change something you wear, select it and press {A}: pick what takes its place!"},
    {0x5013A21C7BA119A5ull, "en", "To take something off, select it, press {Y} and choose Unequip!"},
    {0x892EB69C7328C82Eull, "en", "First, a tip to get around faster.\fHold {B} while you move and you start to run!\fYou can choose what {B} does: open the menu with {X}, then select System and Settings."},
    {0xAD923883CEBE6108ull, "en", "Want to change the team? Open the menu with {X}, then select Friends and Swap."},
    {0x74694BB7C30D6540ull, "en", "Open the menu with {X}, then select Formation and Match to check your team."},
    {0x8FA0D4B1589A5156ull, "en", "Take a look at your team: open the menu with {X}, then select Formation and Match."},
    {0xB524122D2FEE19E7ull, "en", "You can read all this again: open the menu with {X}, then select System and Help!\fHave a look there when in doubt. Good luck!"},
    {0xD606F1B22AB22CC0ull, "en", "The menu you open with {X} has a Save option.\fIt records everything you've done so far.\fUse it whenever you want to take a break."},
    {0x6368C859A26F6AFEull, "en", "Have you seen Save in the menu you open with {X}?\fIt records everything you've done so far."},
    {0x0A18B17720251A95ull, "en", "To choose a partner, open the menu with {X}, then select Inventory and Special Moves.\fNext, pick the move that needs a partner."},
    // Inazuma Eleven 2, English
    {0x5C5D83634B35E3BAull, "en", "My, what a hurry! To go faster, hold {B} and move with {MOVE}."},
    {0x149D62A5DD74B40Dull, "en", "Hold {B} and move with {MOVE}!"},
    {0x883F5C0C2DD7DACCull, "en", "That's it, keep holding {B} and run!"},
    {0x9CE180341FF96EEAull, "en", "Running late? Hold {B} and move with {MOVE}: you'll get there much faster."},
    {0x1BE990E166566507ull, "en", "Let go of {B} and you walk again."},
    {0x258BA4065C74F33Cull, "en", "Your next destination is written under the map."},
    {0xF1B3AD43E4A734E0ull, "en", "To take it easy, just move with {MOVE}."},
    {0xF1E3E181E36B9578ull, "en", "Hold {B} at the same time and you run."},
    {0xE8BB1C1876C46225ull, "en", "Forgotten something? Open the menu with {X}, then select System and Help."},
    {0xDC523295966C153Aull, "en", "Friendly matches? You can play them from now on! Other teams are waiting for you!"},
    {0x9ED9FB75F5374C8Bull, "en", "Which team do you want to recruit from? Press {B} to go back."},
    // Inazuma Eleven 1, Italian
    {0x13D31C46ECF71F9Dull, "it", "Apri il menu con {X}.\fPoi seleziona CARTELLA e OGGETTI."},
    {0xC6E6DC91FA3FDC95ull, "it", "Scegli un oggetto dall'elenco e usalo con {A}."},
    {0xCBE2A52DB858BAAAull, "it", "Apri di nuovo il menu con {X}, poi seleziona CARTELLA e EQUIP."},
    {0x022A1F8EA4C561A4ull, "it", "Per cambiare un oggetto che indossi, selezionalo e conferma con {A}."},
    {0x90B2A18C4CAD8509ull, "it", "Per togliere un oggetto che indossi, selezionalo e usa {Y}."},
    {0x284D6A8FF2B67DB9ull, "it", "Prima di tutto, un trucco per andare più veloce.\fCammina tenendo premuto {B}: inizierai a correre!\fPuoi scegliere cosa fa {B}: apri il menu con {X}, poi seleziona SISTEMA e IMPOSTAZIONI."},
    {0x62ED17F0490966CCull, "it", "Vuoi cambiare i giocatori? Apri il menu con {X} e seleziona AMICI."},
    {0x854D7105089B44B1ull, "it", "Dai un'occhiata allo schema di gioco: apri il menu con {X} e seleziona TATTICHE."},
    {0x31E5C4A137DF1E7Full, "it", "Puoi rileggere tutto questo: apri il menu con {X}, poi seleziona SISTEMA e AIUTO.\fÈ utile quando hai un dubbio. In bocca al lupo!"},
    {0xD53266FFDA72589Dull, "it", "Nel menu che apri con {X} c'è l'opzione SALVA.\fRegistra tutti i progressi che hai fatto finora."},
    // Inazuma Eleven 2, Italian
    {0xA3940894EF0E06FFull, "it", "Hai fretta, vero? Per andare più veloce, tieni premuto {B} e muoviti con {MOVE}."},
    {0x6FB5AAA1CF2E9B64ull, "it", "Tieni premuto {B} e muoviti con {MOVE}!"},
    {0x34E98E0D006AF2C8ull, "it", "Così, continua a tenere premuto {B} e corri!"},
    {0xB8C6299017821359ull, "it", "Se lasci {B}, torni a camminare."},
    {0x24D4AF6AB202C8A2ull, "it", "La tua prossima destinazione è scritta sotto la mappa."},
    {0x077A3BCCB8F57CF7ull, "it", "Per camminare con calma, muoviti solo con {MOVE}."},
    {0x3D3212E806DFC57Full, "it", "Se nel frattempo tieni premuto {B}, corri."},
    {0x8FDE4CFD1635C2A4ull, "it", "La tua prossima destinazione è scritta sotto la mappa."},
    {0x22B390F2F2C5926Aull, "it", "Hai dimenticato qualcosa? Apri il menu con {X}, poi seleziona SISTEMA e AIUTO."},
    {0xAF4BB72D7EB17FE4ull, "it", "Partite amichevoli? Da adesso puoi giocarle! Altre squadre vi aspettano!"},
    {0xBA2130D0D0BC3D56ull, "it", "Da quale squadra vuoi prendere un giocatore? Per tornare indietro, usa {B}."},
    // Inazuma Eleven 1, Spanish
    {0x74F18A3960202A84ull, "es", "Abre el menú con {X}.\fDespués entra en Inventario y elige Objetos."},
    {0x6A167D771469CCBEull, "es", "Elige un objeto de la lista y úsalo con {A}."},
    {0x3962971645A6C58Cull, "es", "Abre otra vez el menú con {X}, entra en Inventario y luego en Equipación..."},
    {0x7513233F707905D5ull, "es", "Para cambiar algo que lleves puesto, selecciónalo y confirma con {A}."},
    {0x562832414D9C7B4Aull, "es", "Para quitarte algo que lleves puesto, selecciónalo, usa {Y} y elige Quitar."},
    {0xFA29F41D5EC929C7ull, "es", "Lo primero, un truco para ir más rápido.\fCamina con {B} sin soltar: ¡empezarás a correr!\fTambién puedes elegir lo que hace {B}: abre el menú con {X}, entra en Recursos y luego en Ajustes."},
    {0x77CF1BDCA02AAA6Dull, "es", "¿Quieres cambiar a los jugadores? Abre el menú con {X} y entra en Jugadores."},
    {0xBF5EBEEE4E5218E3ull, "es", "Echa un vistazo a la formación del partido: abre el menú con {X} y elige Estrategia."},
    {0xE30D2B4422B1BB78ull, "es", "Puedes volver a leer todo esto: abre el menú con {X}, entra en Recursos y luego en Tutoriales.\fMíralo cuando tengas dudas. ¡Buena suerte!"},
    {0xA9A558ABC780FC7Dull, "es", "En el menú que abres con {X} está la opción Guardar.\fGuarda todo lo que has hecho hasta ahora.\fÚsala cuando quieras tomarte un descanso."},
    {0x29AE161BBBF05281ull, "es", "¿Has visto Guardar en el menú que abres con {X}?\fGuarda todo lo que has hecho hasta ahora."},
    {0x1C0E64A03057B244ull, "es", "Para elegir un compañero, abre el menú con {X}, entra en Inventario y luego en Supertécnicas.\fDespués, elige la supertécnica que necesita un compañero."},
    // Inazuma Eleven 2, Spanish
    {0x9857D55168DD807Cull, "es", "¡Vaya, qué prisa! Para ir más rápido, mantén {B} y muévete con {MOVE}."},
    {0x63A832FF6F50D132ull, "es", "¡Mantén {B} y muévete con {MOVE}!"},
    {0x5DC09BFA15CD40EBull, "es", "¡Eso es, no sueltes {B} y corre!"},
    {0xD118375B46CBB417ull, "es", "¿Llegas tarde? Mantén {B} y muévete con {MOVE}: irás mucho más rápido."},
    {0xD611B93DA38A9120ull, "es", "Si sueltas {B}, vuelves a caminar."},
    {0xDACFD8FF413C3035ull, "es", "Tu próximo destino está escrito debajo del mapa."},
    {0xD69240530A3964C3ull, "es", "Para caminar con calma, muévete solo con {MOVE}."},
    {0x6B99153CEB1E4F60ull, "es", "Si además mantienes {B}, corres."},
    {0xF30260FE8DDFE216ull, "es", "¿Se te ha olvidado algo? Abre el menú con {X}, entra en Recursos y luego en Tutoriales."},
    {0x060A554008BA746Dull, "es", "¿Partidos amistosos? ¡Ya puedes jugarlos! ¡Hay otros equipos esperándoos!"},
    {0x85133E7B72D56902ull, "es", "¿De qué equipo quieres fichar a un jugador? Para volver atrás, usa {B}."},
    // Inazuma Eleven 1, Japanese: [kanji|furigana], as in the game; a row may be cut at a space, which is not shown,
    // or at a wide one, which is.
    {0x9C45E5035BEF29A5ull, "ja", "いまの [説明|せつめい]は　【{X}】で メニューを ひらいて 【システム】に すすめば いつでも [見|み]られるぜ！\fまよったら のぞいてみな。　じゃあ がんばれよ！"},
    {0xE6D939EE51A4E72Dull, "ja", "メニューは　【{X}】で ひらくんだ。\fその なかに　【アイテム】って のが あるだろ？"},
    {0xFB179ACE1CA37F5Full, "ja", "つかいたい アイテムに あわせて　【{A}】を [押|お]せば いいんだぜ！"},
    {0x237E7A83197CC04Eull, "ja", "もういちど　【{X}】で メニューを ひらいて　【なかま】の 【そうび】に すすんだら"},
    {0xAC8FCEACA75200C3ull, "ja", "とりかえたい そうびに あわせて　【{A}】で べつの そうびを えらぶんだ！"},
    {0x0D7110944F21409Aull, "ja", "つけている そうびを　はずすなら 【{X}】だぜ！"},
    {0xE84C0468B885C22Cull, "ja", "さいしょに　はやく [走|はし]る コツね。\f【{B}】を おしたまま　{MOVE}で [動|うご]くと ダッシュに なるのさ。\fおくれそうな [時|とき]は　ほんとに たすかるんだよね。"},
    {0xF50EA9F8CCC06E50ull, "ja", "さいしょに　はやく [走|はし]る コツね。\f【{B}】を おしたまま　{MOVE}で [動|うご]くと ダッシュに なるのさ。\fおくれそうな [時|とき]は　ほんとに たすかるんだよね。"},
    {0xB297BEFBB8593D2Bull, "ja", "それから　【{X}】で メニューを ひらくと　【セーブ】が あるでしょ？\fここまでの できごとを　[記録|きろく]して おけるんだ。\fあそびを やめる まえに　わすれずに やっておくのさ。"},
    {0x7F23CACC57C873FEull, "ja", "それから　【{X}】で メニューを ひらくと　【セーブ】が あるでしょ？\fここまでの できごとを　[記録|きろく]して おけるんだ。"},
    {0x72C51579BEC290EEull, "ja", "だれを だすか きめるなら　【{X}】で メニューを ひらいて　「なかま」の 「いれかえ」に すすんでね。"},
    {0x8824226F9D051DE8ull, "ja", "だれを だすか きめるなら　【{X}】で メニューを ひらいて　「なかま」の 「いれかえ」に すすんでね。"},
    {0xFB9C3DCDABB2820Dull, "ja", "【{X}】で メニューを ひらいて　【せんじゅつ】を えらべば　フォーメーションを [確認|かくにん]できるぞい。"},
    {0x4ADBC48E56947E93ull, "ja", "【{X}】で メニューを ひらいて　【せんじゅつ】を えらべば　フォーメーションを [確認|かくにん]できるよ！"},
};
