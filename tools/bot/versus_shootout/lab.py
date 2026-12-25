import re
R='runtime/src/'
p=R+'versus.cpp'; s=open(p).read()
s=s.replace('#include <cstdio>','#include <cstdio>\n#include <cstring>',1)
s=s.replace('''// Nobody holds the other player: when''','''//LAB-BEGIN
} extern int g_lab_cfg[4]; namespace {
uint32_t g_lab_seed = 0; int g_lab_plan = -1, g_lab_at = 0, g_lab_again = 0, g_lab_longest = 0; std::string g_lab_last;
uint32_t lab_rand(uint32_t n) { g_lab_seed = g_lab_seed * 1103515245u + 12345u; return (g_lab_seed >> 12) % n; }
constexpr uint32_t kM = 0x020E8720;
uint32_t lab_struct() { return kM + 0x1170C; }
std::string lab_state() {
    char b[400]; const uint32_t st = lab_struct(); int n = int(int8_t(rd8(kM + 0xBE7))); const uint32_t cur = g_v.role == VersusRole::Host ? st + (n > 0 ? 0x18 * n : 0) : st;
    std::snprintf(b, sizeof b, "score %d %d r%d now %d %d | cmd %x %x cells %d %d ready %d %d | st[%d] %x %x f%x cells %d %d who %d %d | fl %x %x lg %x q %x", rd32(kM+0x5B4), rd32(kM+0x5B8), rd32(kM+0x5BC), rd32(kM+0x5C0), rd32(kM+0x5C4),
        rd16(0x021319c8), rd16(0x021319ca), rd32(0x021319d0), rd32(0x021319d4), rd8(0x021319b0), rd8(0x021319b1), n, rd16(cur+8), rd16(cur+10), rd8(cur+0x10), rd8(cur+0x12), rd8(cur+0x13), rd8(cur+0xC), rd8(cur+0xD),
        rd16(kM+0x11910), rd16(kM+0x11912), 0, rd8(0x020CA3FF));
    return b;
}
int lab_result(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu); const uint32_t a = c.r[0], b = c.r[1], lr = c.r[14];
    NTR_LOG("[kick] f%llu RESULT %d from %08x | %s\\n", (unsigned long long)g_v.frames, b, lr, lab_state().c_str());
    c.r[0] = a, c.r[1] = b; if (g_lab_cfg[3] & 16) { modhooks::call_original(hook); return IE_HOOK_CONTINUE; } return on_kick_result(hook, nullptr);
}
int lab_resolve(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    NTR_LOG("[kick] f%llu resolve %x %x %d %d\\n", (unsigned long long)g_v.frames, c.r[1], c.r[2], c.r[3], rd32(c.r[13]));
    modhooks::call_original(hook); const uint32_t r = c.r[0];
    NTR_LOG("[kick] f%llu resolved | %s\\n", (unsigned long long)g_v.frames, lab_state().c_str());
    c.r[0] = r; return IE_HOOK_CONTINUE;
}
int lab_over(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    if (rd8(0x020CA3FF) == 12) { c.r[0] = 0; return IE_HOOK_CONTINUE; }
    modhooks::call_original(hook); return IE_HOOK_CONTINUE;
}
uint32_t g_lab_play = 0;
int lab_state_set(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    if (rd8(0x020CA3FF) >= 11 || c.r[1] >= 0x3C) NTR_LOG("[st] f%llu %x -> %x lr %08x then %x\\n", (unsigned long long)g_v.frames, rd32(c.r[0] + 8), c.r[1], c.r[14], rd32(0x02131998)); g_lab_play = c.r[0];
    modhooks::call_original(hook); return IE_HOOK_CONTINUE;
}
int lab_round(IeHookCall* hook, void*) {
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu);
    NTR_LOG("[st] f%llu ROUND END lr %08x state %x\\n", (unsigned long long)g_v.frames, c.r[14], g_lab_play ? rd32(g_lab_play + 8) : 0);
    modhooks::call_original(hook); return IE_HOOK_CONTINUE;
}
void lab_order(uint32_t play, uint32_t packet) {
    static uint32_t a = ~0u, b = ~0u; static int k = -1; const uint32_t st = rd32(play + 8), n = rd32(packet + 0xC); const int kind = rd8(packet + 0x1F);
    if (rd8(0x020CA3FF) >= 11 && (a != st || b != n || k != kind)) NTR_LOG("[st] f%llu order %u kind %x state %u | here %x heard %u then %x\\n", (unsigned long long)g_v.frames, n, kind, rd8(packet + 3), st, rd32(g_at.heard), rd32(0x02131998));
    a = st, b = n, k = kind;
}
int g_lab_wait = 500;
int lab_ball(IeHookCall* hook, void*) {  // flag 8: goals out of nothing, in play, by the game's own routine
    Cpu& c = *reinterpret_cast<Cpu*>(hook->cpu); const int period = rd8(0x020CA3FF);
    if (g_v.phase == Phase::Match && g_v.role == VersusRole::Host && (g_lab_cfg[3] & 8) && g_v.arrived && period < 11 && period % 3 == 1 && int8_t(rd8(kM + 0xBEF)) == 0 && --g_lab_wait <= 0) {
        g_lab_wait = 150 + int(lab_rand(500)); const uint32_t side = lab_rand(2); NTR_LOG("[goal] f%llu given to %u\\n", (unsigned long long)g_v.frames, side);
        const uint32_t r0 = c.r[0], r1 = c.r[1], r2 = c.r[2], r3 = c.r[3], rect = call(c, 0x02086658, side), ball = 0x020C4940; const int x = (int(rd32(rect)) + int(rd32(rect + 8))) / 2, y = (int(rd32(rect + 4)) + int(rd32(rect + 12))) / 2;
        NTR_LOG("[goal] rect %x %x %x %x ball %x %x holder %x flags %x\\n", rd32(rect), rd32(rect + 4), rd32(rect + 8), rd32(rect + 12), rd32(ball), rd32(ball + 4), rd32(ball + 0x48), rd8(ball + 0x59));
        wr32(ball, uint32_t(x)), wr32(ball + 4, uint32_t(y)); c.r[0] = r0, c.r[1] = r1, c.r[2] = r2, c.r[3] = r3;
    }
    modhooks::call_original(hook); return IE_HOOK_CONTINUE;
}
void lab_tick() {
    if (std::getenv("KICKLAB") && g_v.phase == Phase::Match) { static int a = 0, b = 0; const int x = rd8(0x020CA408), y = rd8(0x020CA409); if (x != a || y != b) { a = x, b = y; NTR_LOG("[goal] f%llu GOALS %d %d period %d clock %d\\n", (unsigned long long)g_v.frames, x, y, rd8(0x020CA3FF), rd32(0x020CA380)); } }
    static int was = -1, held = 0; const int period = rd8(0x020CA3FF);
    if (std::getenv("KICKSELF") && g_v.phase == Phase::Match) { if (period != was) was = period, held = 0; else if (++held == ((g_lab_cfg[3] & 8) ? 6000 : 40) && (period == 1 || period == 4 || period == 7 || period == 10)) wr32(0x020CA380, 0xD2A0), wr32(0x020CA384, 0xD2A0); }
    if (!std::getenv("KICKLAB") || g_v.phase != Phase::Match || rd8(0x020CA3FF) < 11) return;
    if (std::getenv("KICKSELF") && rd8(0x020CA3FF) == 12 && rd32(kM+0x5C0) == 0 && rd32(kM+0x5C4) == 0 && rd32(kM+0x5BC) > 1) wr32(kM+0x5B4, 3), wr32(kM+0x5B8, 3);
    if (std::getenv("KICKTRACE")) { std::string now = lab_state(); if (now != g_lab_last) NTR_LOG("[kt] f%llu %s\\n", (unsigned long long)g_v.frames, now.c_str()); g_lab_last = now; }
}
void lab_answer(MatchWait now) {
    if (!std::getenv("KICKLAB") || rd8(0x020CA3FF) != 12) return;
    if (!g_lab_seed) g_lab_seed = uint32_t(std::atoi(std::getenv("KICKLAB"))) * 7919u + (g_v.role == VersusRole::Host ? 1u : 77777u);
    if ((g_lab_cfg[3] & 2) && lab_rand(45) == 0) { const uint16_t keys[] = {0x001, 0x002, 0x004, 0x008, 0x400, 0x800, 0x100, 0x200}; g_keys = keys[lab_rand(8)]; g_v.held = 0; NTR_LOG("[kick] f%llu press %x (wait %d)\\n", (unsigned long long)g_v.frames, g_keys, int(now)); }
    if (now == MatchWait::Choice) {
        if (g_lab_plan < 0) {
            g_lab_plan = int(lab_rand(8)); g_lab_again = 0; const int left = g_v.mine_left + g_v.since;
            g_lab_at = g_lab_plan <= 1 ? int(lab_rand(90)) : g_lab_plan == 2 ? left - 3 + int(lab_rand(7)) : g_lab_plan == 3 ? 100000 : g_lab_plan == 5 ? left - int(lab_rand(3)) : int(lab_rand(60));
            if (g_lab_plan == 4) g_lab_again = 1 + int(lab_rand(3)); if (g_lab_plan >= 6) g_lab_again = 1 + int(lab_rand(6));
            NTR_LOG("[kick] f%llu plan %d at %d\\n", (unsigned long long)g_v.frames, g_lab_plan, g_lab_at);
        }
        if (g_v.since >= g_lab_at && ((g_v.since - g_lab_at) % 20 == 0 || g_lab_plan == 5)) button_play_answer(MatchWait::Choice, 0);
    } else if (now == MatchWait::ChoiceMade) {
        if (g_lab_plan == 5 && g_v.since < g_lab_at + 4) button_play_answer(MatchWait::Choice, 0);
        if (g_lab_again > 0 && lab_rand(g_lab_plan >= 6 ? 12 : 20) == 0) { g_lab_again--; g_lab_at = g_v.since + 1 + int(lab_rand(g_lab_plan == 6 ? 40 : 8)); button_play_lab_back(); }
    } else if (now == MatchWait::Text) { static int every = 0; if (g_v.since == 1) every = lab_rand(3) ? 5 + int(lab_rand(60)) : 0; if (every && g_v.since % every == 0) button_play_answer(MatchWait::Text, 0); }
    else if (now == MatchWait::Order) { if (g_v.since % 30 == 0) g_keys = button_play_answer(MatchWait::Order, g_v.since / 30), g_v.held = 0; if (g_v.since > 200 && lab_rand(60) == 0) button_play_answer(MatchWait::Choice, 0); }
}
void lab_cfg() {
    const char* f = std::getenv("KICKCFG"); if (!f || g_v.frames % 30) return;
    int v[4]; if (FILE* h = std::fopen(f, "r")) { if (std::fscanf(h, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]) == 4 && std::memcmp(v, g_lab_cfg, sizeof v)) { std::memcpy(g_lab_cfg, v, sizeof v); NTR_LOG("[kick] f%llu CONFIG %d %d %d %d\\n", (unsigned long long)g_v.frames, v[0], v[1], v[2], v[3]); } std::fclose(h); }
}
//LAB-END

// Nobody holds the other player: when''',1)
s=s.replace('''    if (now == MatchWait::None || (now == MatchWait::Text && brief)) {
''','''    if (now == MatchWait::None && g_v.gone > 60) g_lab_plan = -1, g_lab_again = 0;
    if (now == MatchWait::None || (now == MatchWait::Text && brief)) {
''',1)
s=s.replace('''    if (theirs(now)) {
        g_v.theirs_left =''','''    lab_answer(now);
    if (theirs(now)) {
        g_v.theirs_left =''',1)
s=s.replace('''        g_v.mine_left = g_v.theirs_left = p.longest * kSecond;
''','''        g_v.mine_left = g_v.theirs_left = p.longest * kSecond;
        if (std::getenv("KICKLAB") && rd8(0x020CA3FF) == 12) g_v.mine_left = 150;
        else if (std::getenv("KICKSELF")) g_v.mine_left = (g_lab_cfg[3] & 8) && now == MatchWait::Choice ? 60 + int(lab_rand(200)) : 4;
''',1)
s=s.replace('''{1, at.kick_result_fn, on_kick_result}};''','''{1, at.kick_result_fn, std::getenv("KICKLAB") ? lab_result : on_kick_result}, {1, 0x02128EC0, std::getenv("KICKLAB") ? lab_resolve : nullptr}, {15, 0x02142D48, std::getenv("KICKSELF") ? lab_ball : nullptr}, {1, 0x0210060C, std::getenv("KICKLAB") ? lab_state_set : nullptr}, {1, 0x02129308, std::getenv("KICKLAB") ? lab_round : nullptr}, {-1, 0x0206DE78, std::getenv("KICKLAB") ? lab_over : nullptr}};''',1)
s=s.replace('''        std::snprintf(where, sizeof where, "ov%03d:0x%08x", overlay, address);
''','''        if (!fn) continue;
        if (overlay < 0) std::snprintf(where, sizeof where, "0x%08x", address); else
        std::snprintf(where, sizeof where, "ov%03d:0x%08x", overlay, address);
''',1)
s=s.replace('''    if (g_v.order_held % 10 == 1)''','''    lab_tick(); lab_cfg();
    if (g_v.order_held % 10 == 1)''',1)
open(p,'w').write(s)
s=s.replace("    if (g_v.phase == Phase::Match && g_v.role == VersusRole::Join && kind != 0 &&","    lab_order(play, packet);\n    if (!(g_lab_cfg[3] & 4) && g_v.phase == Phase::Match && g_v.role == VersusRole::Join && kind != 0 &&",1)
s=s.replace("    if (hold) wr8(packet + kOrderKind, order & 0xF0);","    if (g_v.order_held == 1) NTR_LOG(\"[kick] f%llu HELD kind %u state %x\\n\", (unsigned long long)g_v.frames, kind, rd32(play + 8));\n    if (hold) wr8(packet + kOrderKind, order & 0xF0);",1)
s=s.replace("constexpr uint32_t kPlayState = 8, kPlayFilmOver","} extern int g_lab_cfg[4]; namespace {\nconstexpr uint32_t kPlayState = 8, kPlayFilmOver",1)
open(p,'w').write(s)
s=s.replace("} extern int g_lab_cfg[4]; namespace {","} extern int g_lab_cfg[4]; namespace {\nvoid lab_order(uint32_t play, uint32_t packet);",1)
open(p,'w').write(s)
p=R+'button_play.cpp'; s=open(p).read()
s=s.replace('''void button_play_wait_tick() {''','''void button_play_lab_back() {  //LAB
    Area all[kMaxAreas]; const int n = read_areas(all);
    for (int i = 0; i < n; i++) if (all[i].id == kAreaBack) { act(ButtonAct::Press, all[i].cx(), all[i].cy()); return; }
    for (int i = 0; i < n; i++) if (all[i].id > 1) { act(ButtonAct::Press, all[i].cx(), all[i].cy()); return; }
}

void button_play_wait_tick() {''',1)
open(p,'w').write(s)
s=s.replace("    if (valid(bottom) && overlay_at(rd32(bottom)) == kFrench.order_overlay) return MatchWait::Order;","    if ((g_lab_cfg[3] & 1) ? overlay_at(at(kFrench.bottom_area)) == kFrench.order_overlay : (valid(bottom) && overlay_at(rd32(bottom)) == kFrench.order_overlay)) return MatchWait::Order;",1)
s=s.replace("MatchWait button_play_wait(MatchWait before) {","extern int g_lab_cfg[4];\nMatchWait button_play_wait(MatchWait before) {",1)
open(p,'w').write(s)
p=R+'button_play.h'; s=open(p).read()
s=s.replace('void button_play_wait_tick();','void button_play_wait_tick();\nvoid button_play_lab_back();  //LAB',1); open(p,'w').write(s)
p=R+'gpu3d.cpp'; s=open(p).read()
s=s.replace("void gpu3d_frame_start() {","void gpu3d_frame_start() {\n    static const bool lab = std::getenv(\"KICKSELF\"); if (lab) { gx.render_due = false; gx.frozen.clear(); return; }",1); open(p,'w').write(s)
p=R+'gpu2d.cpp'; s=open(p).read()
s=s.replace("void gpu_render_line(uint32_t line) {","void gpu_render_line(uint32_t line) {\n    static const bool lab = std::getenv(\"KICKSELF\"); if (lab) { g_capture_on = false; return; }",1); open(p,'w').write(s)
p=R+'wm_link.cpp'; s=open(p).read()
s=s.replace("""    bool receive(std::vector<uint8_t>& message) override {
        uint8_t buffer[2048];""","""    std::deque<std::vector<uint8_t>> stash_; uint64_t theirs_tick_ = 0;
    void sync() {
        static const bool on = std::getenv("KICKSELF"); if (!on) return;
        uint8_t t[9] = {'T'}; std::memcpy(t + 1, &g_tick, 8); const sockaddr_in to = address(theirs_);
        if (g_tick % 2 == 0) (void)::sendto(fd_, t, 9, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
        for (int tries = 0; theirs_tick_ + 5 < g_tick; ) {
            pollfd p{fd_, POLLIN, 0}; if (::poll(&p, 1, 200) == 0) { (void)::sendto(fd_, t, 9, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to); if (++tries > 600) std::_Exit(3); }
            std::vector<uint8_t> m; while (take(m)) stash_.push_back(m);
        }
    }
    bool receive(std::vector<uint8_t>& message) override {
        if (!stash_.empty()) { message = std::move(stash_.front()); stash_.pop_front(); return true; }
        return take(message);
    }
    bool take(std::vector<uint8_t>& message) {
        uint8_t buffer[2048];""",1)
s=s.replace("""            if (ntohs(from.sin_port) != theirs_) continue;
""","""            if (ntohs(from.sin_port) != theirs_) continue;
            if (n == 9 && buffer[0] == 'T') { uint64_t t; std::memcpy(&t, buffer + 1, 8); theirs_tick_ = std::max(theirs_tick_, t); continue; }
""",1)
s=s.replace("""    int fd_;
    uint16_t mine_, theirs_;
};""","""    int fd_;
    uint16_t mine_, theirs_;
};
LocalLink* g_lab_local = nullptr;""",1)
s=s.replace("void wm_link_tick() { g_tick++; }","void wm_link_tick() { g_tick++; if (g_lab_local) g_lab_local->sync(); }",1)
s=s.replace("    return std::make_unique<LocalLink>(fd, uint16_t(mine), uint16_t(theirs));","    auto l = std::make_unique<LocalLink>(fd, uint16_t(mine), uint16_t(theirs)); g_lab_local = l.get(); return l;",1)
s=s.replace("#include <cstdio>","#include <cstdio>\n#include <cstring>\n#include <poll.h>",1)
s=s.replace('''held_.push_back({g_tick + frames_, std::move(m)});''','''{ frames_ = g_lab_cfg[0]; const uint32_t jit = uint32_t(g_lab_cfg[1]), loss = uint32_t(g_lab_cfg[2]); static uint32_t r = 12345u + side(); r = r * 1103515245u + 12345u; const uint32_t v = r >> 12;
            uint64_t due = g_tick + frames_ + (jit ? v % (jit + 1) : 0) + (loss && (v / 7) % 1000 < loss ? 12 + 2 * frames_ : 0); if (!held_.empty()) due = std::max(due, held_.back().first); held_.push_back({due, std::move(m)}); }''',1)
s=s.replace('class DelayedLink final','int g_lab_cfg[4] = {1, 0, 0, 0};  // delay, jitter, loss per 1000, old order\nclass DelayedLink final',1).replace('namespace {\nint','int',1)
s=s.replace('int g_lab_cfg[4]','} int g_lab_cfg[4]',1).replace('// delay, jitter, loss per 1000, old order\n','\nnamespace {\n',1)
if '<cstdlib>' not in s: s=s.replace('#include <','#include <cstdlib>\n#include <algorithm>\n#include <',1)
open(p,'w').write(s)
