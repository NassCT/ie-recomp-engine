// The player's controls in the game's words and pictures (runtime/src/control_words.cpp), without the game.
// With files (256 x 192 RGB15, little-endian): prints the marks found in each, for test_control_words.py.
#include <ntr/control_words.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>

using namespace ntr;

#define CHECK(x) \
    do { \
        if (!(x)) { \
            std::printf("line %d: %s\n", __LINE__, #x); \
            return 1; \
        } \
    } while (0)

static bool g_on = true;

int main(int argc, char** argv) {
    std::vector<uint16_t> px(256 * 192);
    std::vector<ControlMark> marks;
    if (argc > 2 && std::strcmp(argv[1], "--mixed") == 0) {
        // The picture as a quarter of what the screen shows (an appearing message): found, and by how much it shows.
        std::ifstream(argv[2], std::ios::binary).read(reinterpret_cast<char*>(px.data()), std::streamsize(px.size() * 2));
        g_control_words_on = [] { return true; };
        std::vector<uint16_t> shown = px;
        for (size_t i = 0; i < shown.size(); i++) shown[i] = uint16_t((i * 7919) & 0x7FFF);
        const std::vector<uint8_t> weight(256, 4);
        for (const bool mixed : {false, true}) {
            for (uint32_t y = 0; y < 192; y++) {
                const uint16_t* plain = mixed ? px.data() + y * 256 : nullptr;
                control_words_line(true, y, shown.data() + y * 256, plain, weight.data(), 0);
            }
            control_words_vblank(true);
            std::printf("%zu", control_marks(0).size());
            for (const ControlMark& m : control_marks(0)) std::printf(" %.2f", double(m.shown));
            std::printf("\n");
        }
        // The same picture in a fade: its colours no longer tell it, the engine does, with how dark it is.
        const std::vector<uint8_t> whole(256, 16);
        for (uint32_t y = 0; y < 192; y++) control_words_line(true, y, shown.data() + y * 256, px.data() + y * 256, whole.data(), 0, 12);
        control_words_vblank(true);
        for (const ControlMark& m : control_marks(0)) std::printf("%.2f %s\n", double(m.shown), m.light < 0.3f ? "dark" : "light");
        // Something over it in the fade, that goes: only its lines are given again (NTR_NATIVE_2D), the others are the same.
        const std::vector<uint16_t> over(256, 0x1234);
        for (const bool there : {true, false}) {
            for (uint32_t y = 0; y < 192; y++) {
                if (y < 90 || y >= 98) control_words_same_line(true, y, true, 0);
                else control_words_line(true, y, there ? over.data() : shown.data() + y * 256, there ? over.data() : px.data() + y * 256, whole.data(), 0, 12);
            }
            control_words_vblank(true);
            std::printf("%zu\n", control_marks(0).size());
        }
        return 0;
    }
    if (argc > 1) {
        for (int i = 1; i < argc; i++) {
            std::ifstream(argv[i], std::ios::binary).read(reinterpret_cast<char*>(px.data()), std::streamsize(px.size() * 2));
            control_marks_in(px.data(), marks);
            std::printf("picture %d:", i);
            for (const ControlMark& m : marks) std::printf(" %d@%d,%d,%dx%d,%.2f", int(m.what), m.x, m.y, m.w, m.h, double(m.light));
            std::printf("\n");
        }
        return 0;
    }

    // The fingerprint: the same drawing in other colours, not another drawing.
    std::mt19937 rng(1);
    for (uint16_t& p : px) p = uint16_t(rng() % 7 * 1111);
    const uint64_t print = control_fingerprint(px.data(), 256, 64, 32);
    std::vector<uint16_t> other = px;
    for (uint16_t& p : other) p = uint16_t(p + 3);
    CHECK(control_fingerprint(other.data(), 256, 64, 32) == print);
    other[256 * 31 + 63] = other[256 * 31 + 63] == 3 ? 1114 : 3;
    CHECK(control_fingerprint(other.data(), 256, 64, 32) != print);

    // Nothing is found in noise or in a plain screen, and a full scan is short.
    double worst = 0;
    for (int kind = 0; kind < 4; kind++) {
        for (uint16_t& p : px) {
            p = kind == 0 ? 0x7FFF : kind == 1 ? uint16_t(rng() & 0x7FFF) : kind == 2 ? uint16_t(rng() % 2 ? 0x7FFF : 0) : uint16_t(rng() % 3 ? 0x01FF : 0x7FFF);
        }
        const auto from = std::chrono::steady_clock::now();
        control_marks_in(px.data(), marks);
        worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
        CHECK(marks.empty());
    }
    std::printf("longest scan %.2f ms\n", worst);

    // Our sentences: the player's words in them, and nothing at all when a button has no key.
    const auto word = [](const char* b, const char* language) -> std::string { return std::strcmp(language, "fr") != 0 ? "?" : std::strcmp(b, "A") == 0 ? "Entrée" : std::strcmp(b, "MOVE") == 0 ? "Z Q S D" : ""; };
    CHECK(control_sentence("Fais {A} avec {MOVE}.", "fr", word) == "Fais Entrée avec Z Q S D.");
    CHECK(control_sentence("Fais {B}.", "fr", word).empty());
    CHECK(control_sentence("Fais {A}.", "fr", nullptr).empty());
    CHECK(control_game_bytes("été ○") == "\xBAt\xBA \x81\x9B");
    CHECK(control_game_bytes("¡¿ÁÍÓÚ") == "\xDF\xA5\xD1\xA6\xAB\xA2");
    CHECK(control_game_bytes("\nа").empty());  // a Cyrillic letter
    // The Japanese cartridge: Shift-JIS, wide letters, and the furigana beside the message.
    CHECK(control_japanese_bytes("Aで ァヶん") == "\x82\x60\x82\xC5 \x83\x40\x83\x96\x82\xF1");
    CHECK(control_japanese_bytes("ムメ") == "\x83\x80\x83\x81");  // on both sides of the byte left out
    CHECK(control_japanese_bytes("鬱").empty());
    const ControlLine line = control_line(control_japanese_bytes("あ\n[見|み]る\f[記録|きろく]"));
    CHECK(line.text == control_japanese_bytes("あ\n見る\f記録") && line.letters == 5 && line.rubies.size() == 2);
    CHECK(line.rubies[0].at == 1 && line.rubies[0].letters == 1 && line.rubies[0].text == control_japanese_bytes("み"));
    CHECK(line.rubies[1].at == 3 && line.rubies[1].letters == 2 && line.rubies[1].text == control_japanese_bytes("きろく"));
    CHECK(control_text_for(control_text_fingerprint(reinterpret_cast<const uint8_t*>("Bonjour!"), 8)) == nullptr);

    // Another device: the marks go at once and come back.
    g_control_words_on = [] { return g_on; };
    for (uint32_t y = 0; y < 192; y++) control_words_line(true, y, px.data() + y * 256, nullptr, nullptr, 0);
    control_words_vblank(true);
    CHECK(control_marks(0).empty() && control_marks(1).empty());
    std::printf("ok\n");
    return 0;
}
