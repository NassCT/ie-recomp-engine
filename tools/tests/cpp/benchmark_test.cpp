// Pure C++20 unit tests for runtime/include/ntr/benchmark.h + runtime/src/benchmark.cpp
// (roadmap 1.8.b). Compiled and executed by tools/tests/test_benchmark.py.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <ntr/benchmark.h>

namespace {

int g_failures = 0;

void expect(bool cond, const char* what) {
    if (!cond) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

void expect_near(double actual, double expected, double tol, const char* what) {
    if (std::fabs(actual - expected) > tol) {
        std::printf("FAIL: %s (got %.4f, expected %.4f +/- %.4f)\n", what, actual, expected, tol);
        g_failures++;
    }
}

std::string to_lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

void assert_log_hygiene(const std::string& log_text, const char* context) {
    const std::string lower = to_lower(log_text);
    const char* forbidden[] = {"missing", "not found", "error", "failed"};
    for (const char* word : forbidden) {
        if (lower.find(word) != std::string::npos) {
            std::printf("FAIL: log hygiene (%s): found forbidden word '%s' in:\n%s\n", context, word, log_text.c_str());
            g_failures++;
        }
    }
}

void test_fast_pc() {
    ntr::BenchmarkConfig cfg;
    cfg.scales = {1, 2, 3, 4};
    cfg.warmup_frames = 10;
    cfg.measure_frames = 60;

    ntr::BenchmarkRunner runner;
    int scale = runner.start(cfg, 2, false);
    expect(scale == 1, "fast PC starts at 1x");
    expect(runner.running(), "fast PC is running");

    // Fast PC: rest 2.0 ms + 0.55 ms * scale^2 -> at 4x total = 10.8 ms (well under 13.37 / 15.0 ms).
    int switches = 0;
    ntr::BenchmarkStep last_step;
    for (int phase = 0; phase < 4; ++phase) {
        for (uint32_t f = 0; f < cfg.warmup_frames + cfg.measure_frames; ++f) {
            const double s = double(scale);
            const double render3d = 0.55 * s * s;
            const double total = 2.0 + render3d;
            last_step = runner.record_frame(total, render3d, (f % 2) == 0, scale);
            if (last_step.scale_changed) {
                switches++;
                scale = last_step.next_scale;
            }
        }
    }

    expect(last_step.completed, "fast PC completes after 4 phases");
    expect(runner.completed(), "fast PC runner state is Completed");
    expect(switches == 4, "fast PC switches 1->2->3->4->restore");
    expect(scale == 2, "fast PC restores original scale 2 on completion");

    const ntr::BenchmarkReport& rep = runner.report();
    expect(rep.recommended_scale == 4, "fast PC recommends 4x");
    expect(rep.scales.size() == 4, "fast PC recorded 4 scales");
    for (const auto& st : rep.scales) {
        expect(st.sustainable, "fast PC all scales sustainable");
        expect(st.samples == 60, "fast PC 60 measured samples");
        expect(st.observed_3d_frames == 30, "fast PC observed 30 3D frames per phase");
    }
    assert_log_hygiene(rep.format_log_summary(), "fast_pc");
}

void test_mid_pc_p95_spike() {
    ntr::BenchmarkConfig cfg;
    cfg.scales = {1, 2, 3, 4};
    cfg.warmup_frames = 5;
    cfg.measure_frames = 100;

    ntr::BenchmarkRunner runner;
    int scale = runner.start(cfg, 2, true);
    expect(runner.original_was_auto(), "mid PC preserves original_was_auto");

    // 1x: 4 ms; 2x: 9 ms; 3x: mean ~11.5 ms (under 13.37) and only 5% over 16.714 (<= 5%),
    // EXCEPT 8 frames spike to 16.2..17.5 ms so p95 > 15.0 ms!
    // 4x: 22 ms.
    for (int phase = 0; phase < 4; ++phase) {
        for (uint32_t f = 0; f < cfg.warmup_frames + cfg.measure_frames; ++f) {
            double total = 4.0;
            double r3d = 1.5;
            if (scale == 2) {
                total = 9.0;
                r3d = 6.0;
            } else if (scale == 3) {
                const bool measured = f >= cfg.warmup_frames;
                const uint32_t m = measured ? (f - cfg.warmup_frames) : 0;
                if (measured && m >= 92) {
                    total = (m >= 97) ? 17.2 : 16.2;  // 8% >= 16.2 ms (p95 > 15.0), only 3% > 16.714
                    r3d = total - 2.5;
                } else {
                    total = 11.0;
                    r3d = 8.5;
                }
            } else if (scale == 4) {
                total = 22.0;
                r3d = 19.0;
            }
            const auto step = runner.record_frame(total, r3d, true, scale);
            if (step.scale_changed) scale = step.next_scale;
        }
    }

    const ntr::BenchmarkReport& rep = runner.report();
    expect(rep.completed, "mid PC completed");
    expect(rep.recommended_scale == 2, "mid PC recommends 2x when 3x p95 spikes");
    const auto* s2 = rep.find_scale(2);
    const auto* s3 = rep.find_scale(3);
    const auto* s4 = rep.find_scale(4);
    expect(s2 && s2->sustainable, "mid PC 2x sustainable");
    expect(s3 && !s3->sustainable && s3->mean_ms <= 13.37 && s3->p95_ms > 15.0 && s3->over_budget_pct <= 5.0,
           "mid PC 3x rejected specifically by p95 > 15.0 ms");
    expect(s4 && !s4->sustainable, "mid PC 4x unsustainable");
    assert_log_hygiene(rep.format_log_summary(), "mid_pc");
}

void test_slow_pc_and_ultra_slow_pc() {
    // Slow PC: 1x sustainable (~10 ms), 2x+ over budget (~19+ ms) -> recommends 1.
    {
        ntr::BenchmarkConfig cfg;
        cfg.scales = {1, 2, 3, 4};
        cfg.warmup_frames = 5;
        cfg.measure_frames = 40;
        ntr::BenchmarkRunner runner;
        int scale = runner.start(cfg, 3, false);
        while (runner.running()) {
            const double total = (scale == 1) ? 10.0 : (14.0 + 5.0 * scale);
            const auto step = runner.record_frame(total, total - 3.0, true, scale);
            if (step.scale_changed) scale = step.next_scale;
        }
        expect(scale == 3, "slow PC restores original scale 3");
        expect(runner.report().recommended_scale == 1, "slow PC recommends 1x");
        const auto* s1 = runner.report().find_scale(1);
        const auto* s2 = runner.report().find_scale(2);
        expect(s1 && s1->sustainable, "slow PC 1x sustainable");
        expect(s2 && !s2->sustainable, "slow PC 2x unsustainable");
        assert_log_hygiene(runner.report().format_log_summary(), "slow_pc");
    }

    // Ultra-slow PC: even 1x unsustainable (25 ms) -> minimum recommendation is still 1.
    {
        ntr::BenchmarkConfig cfg;
        cfg.scales = {1, 2};
        cfg.warmup_frames = 2;
        cfg.measure_frames = 20;
        ntr::BenchmarkRunner runner;
        int scale = runner.start(cfg, 2, false);
        while (runner.running()) {
            const auto step = runner.record_frame(25.0 * scale, 20.0 * scale, true, scale);
            if (step.scale_changed) scale = step.next_scale;
        }
        expect(runner.report().recommended_scale == 1, "ultra-slow PC clamps recommendation to min 1");
        expect(!runner.report().scales[0].sustainable, "ultra-slow PC 1x marked unsustainable");
        assert_log_hygiene(runner.report().format_log_summary(), "ultra_slow_pc");
    }
}

void test_zero_3d_menu_only_and_partial_3d() {
    // Menu-only (0 3D frames in all phases, fast 2D): stays conservative at default 2x.
    {
        ntr::BenchmarkConfig cfg;
        cfg.scales = {1, 2, 3, 4};
        cfg.warmup_frames = 4;
        cfg.measure_frames = 30;
        ntr::BenchmarkRunner runner;
        int scale = runner.start(cfg, 2, false);
        while (runner.running()) {
            const auto step = runner.record_frame(3.0, 0.0, false, scale);
            if (step.scale_changed) scale = step.next_scale;
        }
        const ntr::BenchmarkReport& rep = runner.report();
        expect(rep.observed_3d_frames == 0, "menu-only records 0 observed_3d_frames");
        expect(rep.recommended_scale == 2, "menu-only stays conservative at 2x");
        const std::string log = rep.format_log_summary();
        expect(log.find("0 3D frames observed") != std::string::npos, "menu-only notes 0 3D frames in log");
        assert_log_hygiene(log, "zero_3d");
    }

    // Menu-only on slow machine where only 1x sustains: recommends 1x (never pushes up to 2x).
    {
        ntr::BenchmarkConfig cfg;
        cfg.scales = {1, 2, 3, 4};
        cfg.warmup_frames = 2;
        cfg.measure_frames = 20;
        ntr::BenchmarkRunner runner;
        int scale = runner.start(cfg, 2, false);
        while (runner.running()) {
            const double total = (scale == 1) ? 8.0 : 22.0;
            const auto step = runner.record_frame(total, 0.0, false, scale);
            if (step.scale_changed) scale = step.next_scale;
        }
        expect(runner.report().recommended_scale == 1, "slow menu-only recommends 1x");
        assert_log_hygiene(runner.report().format_log_summary(), "slow_zero_3d");
    }

    // Partial 3D: 1x and 2x observed 3D and sustained, 3x and 4x were 2D-only -> capped at 2x.
    {
        ntr::BenchmarkConfig cfg;
        cfg.scales = {1, 2, 3, 4};
        cfg.warmup_frames = 2;
        cfg.measure_frames = 20;
        ntr::BenchmarkRunner runner;
        int scale = runner.start(cfg, 2, false);
        while (runner.running()) {
            const bool drew_3d = (scale <= 2);
            const auto step = runner.record_frame(5.0, drew_3d ? 2.0 : 0.0, drew_3d, scale);
            if (step.scale_changed) scale = step.next_scale;
        }
        expect(runner.report().observed_3d_frames == 40, "partial 3D counts 40 3D frames");
        expect(runner.report().recommended_scale == 2, "partial 3D caps 2D-only higher phases at 2x");
        assert_log_hygiene(runner.report().format_log_summary(), "partial_3d");
    }
}

void test_warmup_exclusion_and_stale_scale() {
    ntr::BenchmarkConfig cfg;
    cfg.scales = {1, 2};
    cfg.warmup_frames = 15;
    cfg.measure_frames = 20;

    ntr::BenchmarkRunner runner;
    int scale = runner.start(cfg, 2, false);
    expect(runner.in_warmup(), "starts in warmup");

    // Stale frame from old scale 2 while runner expects scale 1: ignored completely!
    for (int i = 0; i < 5; ++i) {
        const auto st = runner.record_frame(999.0, 900.0, true, 2);
        expect(!st.phase_finished && !st.scale_changed, "stale scale frame ignored");
    }
    expect(runner.completed_frames() == 0, "stale frames did not advance completed_frames");

    // Feed 15 huge spike warmup frames (500 ms each) -> MUST be excluded from stats!
    for (uint32_t i = 0; i < cfg.warmup_frames; ++i) {
        expect(runner.in_warmup(), "still in warmup during warmup frames");
        runner.record_frame(500.0, 450.0, true, scale);
    }
    expect(!runner.in_warmup(), "warmup ended after warmup_frames");

    // Feed 20 clean 6.0 ms measured frames for 1x.
    for (uint32_t i = 0; i < cfg.measure_frames; ++i) {
        const auto step = runner.record_frame(6.0, 2.0, true, scale);
        if (step.scale_changed) scale = step.next_scale;
    }
    expect(scale == 2, "advanced to 2x");
    expect(runner.in_warmup(), "2x starts in warmup");

    // Warmup spikes for 2x, then 8.0 ms clean measured frames.
    for (uint32_t i = 0; i < cfg.warmup_frames; ++i) {
        runner.record_frame(400.0, 350.0, true, scale);
    }
    for (uint32_t i = 0; i < cfg.measure_frames; ++i) {
        const auto step = runner.record_frame(8.0, 4.0, true, scale);
        if (step.scale_changed) scale = step.next_scale;
    }

    const ntr::BenchmarkReport& rep = runner.report();
    expect(rep.completed, "warmup test completed");
    expect_near(rep.scales[0].mean_ms, 6.0, 1e-6, "1x mean excludes 500 ms warmup");
    expect_near(rep.scales[0].max_ms, 6.0, 1e-6, "1x max excludes 500 ms warmup");
    expect_near(rep.scales[0].mean_3d_ms, 2.0, 1e-6, "1x 3D mean excludes warmup");
    expect(rep.scales[0].over_budget_frames == 0, "1x over_budget excludes warmup");
    expect_near(rep.scales[1].mean_ms, 8.0, 1e-6, "2x mean excludes 400 ms warmup");
    expect_near(rep.scales[1].max_ms, 8.0, 1e-6, "2x max excludes 400 ms warmup");
}

void test_percentile_math_and_over_budget_threshold() {
    // 101 samples: 0.0, 1.0, ..., 100.0 ms (shuffled order) -> exact p50=50, p95=95, p99=99, max=100, mean=50.
    {
        ntr::BenchmarkConfig cfg;
        cfg.scales = {1};
        cfg.warmup_frames = 0;
        cfg.measure_frames = 101;
        ntr::BenchmarkRunner runner;
        runner.start(cfg, 1, false);
        for (int i = 0; i < 101; ++i) {
            const int v = (i * 37) % 101;  // bijection mod 101
            runner.record_frame(double(v), double(v) * 0.5, true, 1);
        }
        const auto& s = runner.report().scales[0];
        expect(s.samples == 101, "percentile test 101 samples");
        expect_near(s.mean_ms, 50.0, 1e-6, "percentile mean == 50.0");
        expect_near(s.p50_ms, 50.0, 1e-6, "percentile p50 == 50.0");
        expect_near(s.p95_ms, 95.0, 1e-6, "percentile p95 == 95.0");
        expect_near(s.p99_ms, 99.0, 1e-6, "percentile p99 == 99.0");
        expect_near(s.max_ms, 100.0, 1e-6, "percentile max == 100.0");
        expect_near(s.mean_3d_ms, 25.0, 1e-6, "percentile mean_3d == 25.0");
    }

    // Over-budget threshold: 6 of 100 frames (6% > 5%) exceed 16.714 ms -> unsustainable even with low mean.
    {
        ntr::BenchmarkConfig cfg;
        cfg.scales = {1};
        cfg.warmup_frames = 0;
        cfg.measure_frames = 100;
        ntr::BenchmarkRunner runner;
        runner.start(cfg, 1, false);
        for (int i = 0; i < 100; ++i) {
            const double t = (i < 6) ? 17.0 : 8.0;
            runner.record_frame(t, 4.0, true, 1);
        }
        const auto& s = runner.report().scales[0];
        expect_near(s.over_budget_pct, 6.0, 1e-6, "6% over budget");
        expect(!s.sustainable, "6% over budget marked unsustainable");
    }

    // Mean threshold: all 100 frames at 14.0 ms (p95 = 14.0 <= 15.0, over_budget = 0%, BUT mean > 13.37) -> unsustainable.
    {
        ntr::BenchmarkConfig cfg;
        cfg.scales = {1};
        cfg.warmup_frames = 0;
        cfg.measure_frames = 100;
        ntr::BenchmarkRunner runner;
        runner.start(cfg, 1, false);
        for (int i = 0; i < 100; ++i) {
            runner.record_frame(14.0, 8.0, true, 1);
        }
        const auto& s = runner.report().scales[0];
        expect_near(s.mean_ms, 14.0, 1e-6, "mean 14.0 ms");
        expect_near(s.p95_ms, 14.0, 1e-6, "p95 14.0 ms");
        expect_near(s.over_budget_pct, 0.0, 1e-6, "0% over budget");
        expect(!s.sustainable, "mean 14.0 > 13.37 marked unsustainable");
    }
}

void test_cancel_mid_run_restores_original_scale() {
    ntr::BenchmarkConfig cfg;
    cfg.scales = {1, 2, 3, 4};
    cfg.warmup_frames = 5;
    cfg.measure_frames = 20;

    ntr::BenchmarkRunner runner;
    int scale = runner.start(cfg, 4, false);
    expect(scale == 1, "cancel test starts at 1x");

    // Complete 1x and run halfway through 2x.
    for (uint32_t i = 0; i < cfg.warmup_frames + cfg.measure_frames; ++i) {
        const auto step = runner.record_frame(5.0, 2.0, true, scale);
        if (step.scale_changed) scale = step.next_scale;
    }
    expect(scale == 2, "cancel test reached 2x");
    for (int i = 0; i < 10; ++i) {
        runner.record_frame(9.0, 6.0, true, scale);
    }
    expect(runner.progress() > 0.25 && runner.progress() < 0.50, "progress reflects mid-run");

    const int restored = runner.cancel();
    expect(restored == 4, "cancel returns original scale 4");
    expect(runner.cancelled(), "state is Cancelled");
    expect(!runner.running() && !runner.completed(), "neither running nor completed after cancel");
    expect(runner.current_scale() == 0, "current_scale is 0 after cancel");

    // Subsequent record_frame calls after cancel do nothing.
    const auto after = runner.record_frame(5.0, 2.0, true, 4);
    expect(!after.scale_changed && !after.phase_finished && !after.completed, "record_frame ignored after cancel");
    assert_log_hygiene(runner.report().format_log_summary(), "cancelled");
}

void test_config_and_flag_parsing() {
    const auto def = ntr::BenchmarkConfig::parse_scales("");
    expect(def == std::vector<int>({1, 2, 3, 4}), "empty scales falls back to 1,2,3,4");

    const auto custom = ntr::BenchmarkConfig::parse_scales("1, 2, 3, 4, 6");
    expect(custom == std::vector<int>({1, 2, 3, 4, 6}), "custom scales parsed");

    const auto clamped = ntr::BenchmarkConfig::parse_scales("0, 2, 99, 2, abc, -3, 6");
    expect(clamped == std::vector<int>({1, 2, 8, 6}), "scales clamped 1..8 and deduplicated");

    const auto cfg = ntr::BenchmarkConfig::from_strings("1,3,6", "12", "120", "/tmp/report.json");
    expect(cfg.scales == std::vector<int>({1, 3, 6}), "from_strings scales");
    expect(cfg.warmup_frames == 12, "from_strings warmup");
    expect(cfg.measure_frames == 120, "from_strings frames");
    expect(cfg.output_json_path == "/tmp/report.json", "from_strings out path");

    const auto invalid = ntr::BenchmarkConfig::from_strings("bad", "-1", "0", "");
    expect(invalid.scales == std::vector<int>({1, 2, 3, 4}), "invalid scales default");
    expect(invalid.warmup_frames == ntr::kBenchmarkDefaultWarmupFrames, "negative warmup default");
    expect(invalid.measure_frames == ntr::kBenchmarkDefaultMeasureFrames, "zero frames default");

    expect(ntr::benchmark_flag_enabled("1", {"ie2"}), "NTR_BENCHMARK=1 enables benchmark");
    expect(ntr::benchmark_flag_enabled("true", {"ie2"}), "NTR_BENCHMARK=true enables benchmark");
    expect(!ntr::benchmark_flag_enabled("0", {"ie2"}), "NTR_BENCHMARK=0 disables benchmark");
    expect(!ntr::benchmark_flag_enabled("false", {"ie2"}), "NTR_BENCHMARK=false disables benchmark");
    expect(!ntr::benchmark_flag_enabled(nullptr, {"ie2"}), "unset disables benchmark");
    expect(ntr::benchmark_flag_enabled("0", {"ie2", "--benchmark"}), "--benchmark CLI overrides");
}

void test_json_escaping_and_safe_paths(const std::string& tmp_dir) {
    // Escaping special chars: quotes, backslashes, newlines, tabs, control chars.
    const std::string raw = std::string("SDL_GPU \"Vulkan\" \\ path\nline2\t\x01\x1f");
    const std::string escaped = ntr::benchmark_json_escape(raw);
    expect(escaped == "SDL_GPU \\\"Vulkan\\\" \\\\ path\\nline2\\t\\u0001\\u001f", "JSON escape special chars");

    ntr::BenchmarkConfig cfg;
    cfg.scales = {1, 2};
    cfg.warmup_frames = 2;
    cfg.measure_frames = 10;
    ntr::BenchmarkRunner runner;
    int scale = runner.start(cfg, 2, false);
    runner.set_metadata("SDL_GPU \"Vulkan\" \\ test", "field\n\"Ehime\"");
    while (runner.running()) {
        const auto step = runner.record_frame(4.0 * scale, 2.0 * scale, true, scale);
        if (step.scale_changed) scale = step.next_scale;
    }

    const std::string json = runner.report().format_json();
    expect(json.find("\"completed\": true") != std::string::npos, "JSON completed true");
    expect(json.find("\"recommended_scale\": 2") != std::string::npos, "JSON recommended_scale 2");
    expect(json.find("SDL_GPU \\\"Vulkan\\\" \\\\ test") != std::string::npos, "JSON escaped renderer");
    expect(json.find("field\\n\\\"Ehime\\\"") != std::string::npos, "JSON escaped scene");

    // Safe path checks.
    expect(!ntr::is_safe_benchmark_output_path(""), "empty path rejected");
    expect(!ntr::is_safe_benchmark_output_path("../escape.json"), "relative parent traversal rejected");
    expect(!ntr::is_safe_benchmark_output_path("/tmp/sub/../escape.json"), "embedded parent traversal rejected");
    expect(!ntr::is_safe_benchmark_output_path("sub\\..\\escape.json"), "backslash parent traversal rejected");
    expect(!ntr::is_safe_benchmark_output_path("/tmp/dir/"), "trailing slash rejected");
    expect(!ntr::is_safe_benchmark_output_path("bad\npath.json"), "control char in path rejected");

    if (!tmp_dir.empty()) {
        expect(!ntr::is_safe_benchmark_output_path(tmp_dir), "existing directory rejected");
        const std::string out_file = tmp_dir + "/nested/report.json";
        expect(ntr::is_safe_benchmark_output_path(out_file), "nested output file accepted");
        expect(ntr::write_benchmark_report_json(out_file, runner.report()), "writes JSON file");

        std::ifstream in(out_file);
        std::string contents((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        expect(contents == json, "written JSON matches format_json()");

        // Symlink target must be rejected.
        std::error_code ec;
        const std::filesystem::path link_path = std::filesystem::path(tmp_dir) / "link.json";
        std::filesystem::create_symlink(out_file, link_path, ec);
        if (!ec) {
            expect(!ntr::is_safe_benchmark_output_path(link_path.string()), "symlink output target rejected");
            expect(!ntr::write_benchmark_report_json(link_path.string(), runner.report()), "refuses writing to symlink");
        }
    }

    // Idle report log hygiene.
    ntr::BenchmarkReport idle;
    assert_log_hygiene(idle.format_log_summary(), "idle");
}

}  // namespace

int main(int argc, char** argv) {
    const std::string tmp_dir = (argc >= 2 && argv[1]) ? argv[1] : "";
    test_fast_pc();
    test_mid_pc_p95_spike();
    test_slow_pc_and_ultra_slow_pc();
    test_zero_3d_menu_only_and_partial_3d();
    test_warmup_exclusion_and_stale_scale();
    test_percentile_math_and_over_budget_threshold();
    test_cancel_mid_run_restores_original_scale();
    test_config_and_flag_parsing();
    test_json_escaping_and_safe_paths(tmp_dir);

    if (g_failures > 0) {
        std::printf("%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
