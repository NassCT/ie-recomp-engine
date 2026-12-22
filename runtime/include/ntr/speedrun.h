// Speedrun timer with splits (docs/features/SPEEDRUN-STATS.md): in-game time counted in the
// game's own frames, automatic splits on story milestones, a personal best and best segments
// kept in a splits file per game, compared live with LiveSplit's colours. Pure logic: the
// game side (speedrun_game.cpp) feeds it frames and milestones, the pause menu and the corner
// overlay (ui.cpp) only read it.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ntr {

class Json;

// The DS shows 59.8261 frames a second (560 190 cycles of 33.513982 MHz each).
constexpr double kDsFramesPerSecond = 59.8261;

// "1:02:03.456" (hours only when there are some), "-0:01.250" for a negative delta when
// `sign` is set ("+0:01.250" for a positive one).
std::string speedrun_format(int64_t frames, bool sign = false);

struct SpeedrunSplit {
    std::string name;    // "Chapter 3", "Win: Royal Academy"... already translated when it was split
    std::string key;     // stable id to compare runs ("chapter:3", "win:royal academy"), never translated
    int64_t frames = 0;  // in-game time of the split since the start of the run
};

// How a split compares, as LiveSplit colours it.
enum class SplitColour {
    None,           // nothing to compare with (no personal best for that split)
    Gold,           // the best segment ever
    AheadGaining,   // ahead of the personal best and faster than its segment
    AheadLosing,    // ahead, but this segment was slower
    BehindGaining,  // behind, but this segment was faster
    BehindLosing,   // behind and slower
};

class SpeedrunTimer {
public:
    // Starts a new run at 0 (the previous one is finished first, see finish()).
    void start();
    // Ends the run: a run that was not assisted and beats the personal best (more splits,
    // or as many in less time) becomes it. Returns true when it did. Stops the timer.
    bool finish();
    // Drops the current run without recording it (like finish(), then nothing runs).
    void reset();
    // One game frame while the run is going (the pause menu does not call it: its time is not counted).
    void tick() {
        if (running_) ++frames_;
    }
    // Adds a split now; returns false when not running or when that milestone was already split in this run.
    bool split(const std::string& name, const std::string& key);
    // Something that changes the game's pace or state was used: rewind, fast forward,
    // savestates, cheats. The run is marked assisted for good and will not be recorded.
    void assist(const std::string& reason);

    bool running() const { return running_; }
    bool started() const { return started_; }
    int64_t frames() const { return frames_; }
    bool assisted() const { return !assist_reasons_.empty(); }
    const std::vector<std::string>& assist_reasons() const { return assist_reasons_; }
    const std::vector<SpeedrunSplit>& splits() const { return run_; }
    const std::vector<SpeedrunSplit>& personal_best() const { return pb_; }
    int attempts() const { return attempts_; }

    // The best time ever between the split before `key` and `key` (0 when none).
    int64_t best_segment(const std::string& key) const;
    // Compares split `index` of the current run with the personal best.
    SplitColour colour(size_t index) const;
    // The split's time minus the personal best's for the same split; false when there is none.
    bool delta(size_t index, int64_t& out) const;
    // Live: the current time minus the personal best's time for the next split, when the
    // personal best has a next split with the run's splits so far all matching. False otherwise.
    bool live_delta(int64_t& out) const;
    // The personal best's next split name ("" when there is none).
    std::string next_split_name() const;

    // The splits file (JSON, LiveSplit-like: segment names and times); a missing file is no error.
    bool load(const std::string& path, std::string& error);
    // Writes the splits file and, next to it, the same personal best as a LiveSplit .lss.
    bool save(const std::string& path, const std::string& game, const std::string& category, std::string& error) const;
    // A LiveSplit .lss file of the personal best (game time), for LiveSplit's "Open Splits".
    std::string to_lss(const std::string& game, const std::string& category) const;
    Json to_json(const std::string& game, const std::string& category) const;
    void from_json(const Json& json);

private:
    bool running_ = false;
    bool started_ = false;  // a run was started since the timer was loaded
    int64_t frames_ = 0;
    std::vector<SpeedrunSplit> run_;
    std::vector<std::string> assist_reasons_;
    std::vector<SpeedrunSplit> pb_;
    std::map<std::string, int64_t> best_segments_;  // key -> frames
    std::map<std::string, std::string> segment_names_;  // key -> name, for the file
    std::vector<bool> gold_;  // per split of the run: it beat the best segment known before it
    int attempts_ = 0;
    bool counted_attempt_ = false;
};

}  // namespace ntr
