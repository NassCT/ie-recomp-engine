// Built-in performance benchmark (roadmap 1.8.b, docs/graphics/PERFORMANCE.md).
//
// Measures live frame work and 3D rendering times across a sequence of 3D resolution scales
// (default 1x, 2x, 3x, 4x), excluding per-scale warmup frames, and recommends the highest
// sustainable 3D resolution scale for the host PC.
//
// Pure C++20 logic without SDL or ImGui: compiled and tested standalone by
// tools/tests/cpp/benchmark_test.cpp (tools/tests/test_benchmark.py).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ntr {

constexpr double kBenchmarkDefaultBudgetMs = 16.714;       // 59.83 Hz DS frame
constexpr double kBenchmarkDefaultP95LimitMs = 15.0;       // 90% of frame budget
constexpr double kBenchmarkDefaultMeanLimitMs = 13.37;     // 80% of frame budget
constexpr double kBenchmarkDefaultMaxOverBudgetPct = 5.0;  // <= 5% over-budget frames
constexpr uint32_t kBenchmarkDefaultWarmupFrames = 30;     // ~0.5 s at 60 Hz
constexpr uint32_t kBenchmarkDefaultMeasureFrames = 900;   // ~15 s per scale (~62 s for 4 scales)
constexpr int kBenchmarkMinScale = 1;
constexpr int kBenchmarkMaxScale = 8;

struct BenchmarkConfig {
    std::vector<int> scales = {1, 2, 3, 4};
    uint32_t warmup_frames = kBenchmarkDefaultWarmupFrames;
    uint32_t measure_frames = kBenchmarkDefaultMeasureFrames;
    double target_budget_ms = kBenchmarkDefaultBudgetMs;
    double p95_limit_ms = kBenchmarkDefaultP95LimitMs;
    double mean_limit_ms = kBenchmarkDefaultMeanLimitMs;
    double max_over_budget_pct = kBenchmarkDefaultMaxOverBudgetPct;
    std::string output_json_path;

    // Parses comma/semicolon/space-separated scale values (e.g. "1,2,3,4,6"), clamped to 1..8
    // and deduplicated in order. Falls back to {1, 2, 3, 4} when empty or unparseable.
    static std::vector<int> parse_scales(const std::string& spec);

    // Builds configuration from explicit env-var string values (nullptr = default).
    static BenchmarkConfig from_strings(const char* scales_spec, const char* warmup_spec,
                                        const char* frames_spec, const char* out_path);

    // Reads NTR_BENCHMARK_SCALES, NTR_BENCHMARK_WARMUP, NTR_BENCHMARK_FRAMES, NTR_BENCHMARK_OUT.
    static BenchmarkConfig from_env();
};

struct BenchmarkScaleStats {
    int scale = 1;
    uint32_t samples = 0;
    uint32_t observed_3d_frames = 0;
    uint32_t over_budget_frames = 0;
    double mean_ms = 0.0;
    double p50_ms = 0.0;
    double p95_ms = 0.0;
    double p99_ms = 0.0;
    double max_ms = 0.0;
    double mean_3d_ms = 0.0;
    double over_budget_pct = 0.0;
    bool sustainable = false;
};

struct BenchmarkReport {
    bool completed = false;
    bool cancelled = false;
    int recommended_scale = 1;
    uint32_t observed_3d_frames = 0;
    double target_budget_ms = kBenchmarkDefaultBudgetMs;
    double p95_limit_ms = kBenchmarkDefaultP95LimitMs;
    double mean_limit_ms = kBenchmarkDefaultMeanLimitMs;
    double max_over_budget_pct = kBenchmarkDefaultMaxOverBudgetPct;
    std::string renderer;
    std::string scene;
    std::vector<BenchmarkScaleStats> scales;

    // Clean [bench] log lines for session logs. Never emits RecompLauncher troubleshoot
    // trigger words ("missing", "not found", "error", "failed").
    std::string format_log_summary() const;

    // Pretty-printed JSON report for automated testing and profiling.
    std::string format_json() const;

    // Finds the stats entry for `scale`, or nullptr if that scale was not recorded.
    const BenchmarkScaleStats* find_scale(int scale) const;
};

// Escapes UTF-8 text as a JSON string value (without surrounding quotes).
std::string benchmark_json_escape(const std::string& text);

// Safe output-path validation and JSON writer for NTR_BENCHMARK_OUT.
// Rejects empty paths, control characters, parent-directory traversal (".."),
// trailing separators, existing directories, and symlink targets.
bool is_safe_benchmark_output_path(const std::string& path);
bool write_benchmark_report_json(const std::string& path, const BenchmarkReport& report);

// Returns true when NTR_BENCHMARK is truthy or "--benchmark" appears in `args`.
bool benchmark_flag_enabled(const char* env_value, const std::vector<std::string>& args);

enum class BenchmarkState {
    Idle,
    Running,
    Completed,
    Cancelled,
};

struct BenchmarkStep {
    bool scale_changed = false;
    int next_scale = 0;  // 3D scale to switch to when scale_changed is true
    bool phase_finished = false;
    bool completed = false;
    BenchmarkScaleStats finished_phase;
};

class BenchmarkRunner {
public:
    // Begins a new run, saving the caller's current scale (and whether resolution_3d was auto)
    // so it can be cleanly restored on completion or cancellation. Returns the initial 3D scale.
    int start(const BenchmarkConfig& config, int original_scale, bool original_was_auto = false);

    // Records one rendered frame's total work and 3D work (in milliseconds).
    // Warmup frames are excluded from statistics. When `active_scale > 0` and differs from
    // `current_scale()`, the frame is treated as stale from the prior phase and ignored.
    BenchmarkStep record_frame(double total_ms, double render_3d_ms, bool drew_3d, int active_scale = 0);

    // Cancels a running benchmark and returns the original 3D scale to restore.
    int cancel();

    // Resets state to Idle and clears the stored report.
    void reset();

    void set_metadata(const std::string& renderer, const std::string& scene);

    BenchmarkState state() const { return state_; }
    bool running() const { return state_ == BenchmarkState::Running; }
    bool completed() const { return state_ == BenchmarkState::Completed; }
    bool cancelled() const { return state_ == BenchmarkState::Cancelled; }

    int current_scale() const;
    int original_scale() const { return original_scale_; }
    bool original_was_auto() const { return original_was_auto_; }
    bool in_warmup() const;
    size_t current_phase_index() const { return phase_index_; }
    size_t total_phases() const { return config_.scales.size(); }
    uint32_t completed_frames() const;
    uint32_t total_frames() const;
    double progress() const;

    const BenchmarkConfig& config() const { return config_; }
    const BenchmarkReport& report() const { return report_; }

private:
    BenchmarkScaleStats finalize_phase();
    int choose_recommendation() const;

    BenchmarkState state_ = BenchmarkState::Idle;
    BenchmarkConfig config_;
    BenchmarkReport report_;
    int original_scale_ = 2;
    bool original_was_auto_ = false;
    size_t phase_index_ = 0;
    uint32_t phase_frame_ = 0;
    std::vector<double> samples_ms_;
    double sum_total_ms_ = 0.0;
    double sum_3d_ms_ = 0.0;
    uint32_t phase_3d_frames_ = 0;
    uint32_t phase_over_budget_ = 0;
};

}  // namespace ntr
