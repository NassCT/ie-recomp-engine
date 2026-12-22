// Speedrun timer with splits (ntr/speedrun.h).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <system_error>

#include <ntr/common.h>
#include <ntr/json.h>
#include <ntr/speedrun.h>

namespace ntr {

namespace fs = std::filesystem;

namespace {

int64_t to_ms(int64_t frames) { return int64_t(std::llround(double(frames) * 1000.0 / kDsFramesPerSecond)); }

// LiveSplit's TimeSpan text: "00:12:34.5670000".
std::string lss_time(int64_t frames) {
    const int64_t ms = to_ms(frames);
    char text[40];
    std::snprintf(text, sizeof text, "%02lld:%02lld:%02lld.%03lld0000", (long long)(ms / 3600000),
                  (long long)(ms / 60000 % 60), (long long)(ms / 1000 % 60), (long long)(ms % 1000));
    return text;
}

std::string xml_escape(const std::string& text) {
    std::string out;
    for (char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c);
        }
    }
    return out;
}

Json splits_json(const std::vector<SpeedrunSplit>& splits) {
    Json list = Json::array();
    for (const SpeedrunSplit& s : splits) {
        Json item = Json::object();
        item.set("name", s.name);
        item.set("key", s.key);
        item.set("time", speedrun_format(s.frames));
        item.set("frames", double(s.frames));
        list.push(std::move(item));
    }
    return list;
}

std::vector<SpeedrunSplit> splits_from(const Json& list) {
    std::vector<SpeedrunSplit> out;
    for (const Json& item : list.items()) {
        SpeedrunSplit s;
        s.name = item.get("name").as_string();
        s.key = item.get("key").as_string();
        s.frames = int64_t(item.get("frames").as_number(-1));
        if (s.key.empty() || s.frames < 0) continue;
        if (s.name.empty()) s.name = s.key;
        out.push_back(std::move(s));
    }
    return out;
}

// True when `run` beats `pb`: further (more splits), or as far in less time.
bool better(const std::vector<SpeedrunSplit>& run, const std::vector<SpeedrunSplit>& pb) {
    if (run.empty()) return false;
    if (run.size() != pb.size()) return run.size() > pb.size();
    return run.back().frames < pb.back().frames;
}

}  // namespace

std::string speedrun_format(int64_t frames, bool sign) {
    const bool negative = frames < 0;
    const int64_t ms = to_ms(negative ? -frames : frames);
    const long long h = ms / 3600000, m = ms / 60000 % 60, s = ms / 1000 % 60, rest = ms % 1000;
    char text[48];
    const char* prefix = negative ? "-" : (sign ? "+" : "");
    if (h > 0) std::snprintf(text, sizeof text, "%s%lld:%02lld:%02lld.%03lld", prefix, h, m, s, rest);
    else std::snprintf(text, sizeof text, "%s%lld:%02lld.%03lld", prefix, m, s, rest);
    return text;
}

void SpeedrunTimer::start() {
    if (running_) finish();
    running_ = true;
    started_ = true;
    frames_ = 0;
    run_.clear();
    gold_.clear();
    assist_reasons_.clear();
    counted_attempt_ = false;
}

bool SpeedrunTimer::finish() {
    if (!running_) return false;
    running_ = false;
    if (assisted() || !better(run_, pb_)) return false;
    pb_ = run_;
    return true;
}

void SpeedrunTimer::reset() {
    finish();
    frames_ = 0;
    run_.clear();
    gold_.clear();
    assist_reasons_.clear();
    started_ = false;
}

bool SpeedrunTimer::split(const std::string& name, const std::string& key) {
    if (!running_) return false;
    for (const SpeedrunSplit& s : run_) {
        if (s.key == key) return false;
    }
    if (!counted_attempt_) {  // an attempt counts once it reaches its first split
        ++attempts_;
        counted_attempt_ = true;
    }
    const int64_t segment = frames_ - (run_.empty() ? 0 : run_.back().frames);
    run_.push_back({name, key, frames_});
    segment_names_[key] = name;
    bool gold = false;
    if (!assisted()) {  // an assisted run's segments prove nothing
        auto it = best_segments_.find(key);
        gold = it != best_segments_.end() && segment < it->second;
        if (it == best_segments_.end() || segment < it->second) best_segments_[key] = segment;
    }
    gold_.push_back(gold);
    return true;
}

void SpeedrunTimer::assist(const std::string& reason) {
    if (!running_ || reason.empty()) return;
    if (std::find(assist_reasons_.begin(), assist_reasons_.end(), reason) == assist_reasons_.end())
        assist_reasons_.push_back(reason);
}

int64_t SpeedrunTimer::best_segment(const std::string& key) const {
    auto it = best_segments_.find(key);
    return it == best_segments_.end() ? 0 : it->second;
}

bool SpeedrunTimer::delta(size_t index, int64_t& out) const {
    if (index >= run_.size() || index >= pb_.size() || pb_[index].key != run_[index].key) return false;
    out = run_[index].frames - pb_[index].frames;
    return true;
}

SplitColour SpeedrunTimer::colour(size_t index) const {
    if (index >= run_.size()) return SplitColour::None;
    if (index < gold_.size() && gold_[index] && !assisted()) return SplitColour::Gold;
    int64_t d = 0;
    if (!delta(index, d)) return SplitColour::None;
    int64_t before = 0;
    const bool has_before = index > 0 && delta(index - 1, before);
    const bool gaining = has_before ? d < before : d < 0;
    if (d < 0) return gaining ? SplitColour::AheadGaining : SplitColour::AheadLosing;
    return gaining ? SplitColour::BehindGaining : SplitColour::BehindLosing;
}

bool SpeedrunTimer::live_delta(int64_t& out) const {
    const size_t next = run_.size();
    if (!running_ || next >= pb_.size()) return false;
    for (size_t i = 0; i < next; ++i) {
        if (pb_[i].key != run_[i].key) return false;
    }
    out = frames_ - pb_[next].frames;
    return true;
}

std::string SpeedrunTimer::next_split_name() const {
    const size_t next = run_.size();
    return next < pb_.size() ? pb_[next].name : "";
}

Json SpeedrunTimer::to_json(const std::string& game, const std::string& category) const {
    Json doc = Json::object();
    doc.set("format", "ie-recomp-splits");
    doc.set("version", 1);
    doc.set("game", game);
    doc.set("category", category);
    doc.set("timing", "game time (DS frames, 59.8261 a second)");
    doc.set("attempts", attempts_);
    // LiveSplit's "segments": the personal best's split times, with the best segment of each.
    Json segments = Json::array();
    for (const SpeedrunSplit& s : pb_) {
        Json item = Json::object();
        item.set("name", s.name);
        item.set("key", s.key);
        item.set("time", speedrun_format(s.frames));
        item.set("frames", double(s.frames));
        const int64_t best = best_segment(s.key);
        item.set("best_segment", best ? Json(speedrun_format(best)) : Json());
        item.set("best_segment_frames", best ? Json(double(best)) : Json());
        segments.push(std::move(item));
    }
    doc.set("segments", std::move(segments));
    Json bests = Json::array();
    for (const auto& [key, frames] : best_segments_) {
        Json item = Json::object();
        auto name = segment_names_.find(key);
        item.set("name", name == segment_names_.end() ? key : name->second);
        item.set("key", key);
        item.set("time", speedrun_format(frames));
        item.set("frames", double(frames));
        bests.push(std::move(item));
    }
    doc.set("best_segments", std::move(bests));
    if (started_) {
        Json last = Json::object();
        last.set("time", speedrun_format(frames_));
        last.set("frames", double(frames_));
        last.set("assisted", assisted());
        Json reasons = Json::array();
        for (const std::string& r : assist_reasons_) reasons.push(r);
        last.set("assisted_by", std::move(reasons));
        last.set("splits", splits_json(run_));
        doc.set("last_run", std::move(last));
    }
    return doc;
}

void SpeedrunTimer::from_json(const Json& doc) {
    attempts_ = int(doc.get("attempts").as_number(0));
    pb_ = splits_from(doc.get("segments"));
    best_segments_.clear();
    segment_names_.clear();
    for (const Json& item : doc.get("best_segments").items()) {
        const std::string key = item.get("key").as_string();
        const int64_t frames = int64_t(item.get("frames").as_number(0));
        if (key.empty() || frames <= 0) continue;
        best_segments_[key] = frames;
        segment_names_[key] = item.get("name").as_string().empty() ? key : item.get("name").as_string();
    }
    for (const SpeedrunSplit& s : pb_) segment_names_.emplace(s.key, s.name);
}

bool SpeedrunTimer::load(const std::string& path, std::string& error) {
    FILE* file = open_file(fs_path(path), "rb");
    if (!file) return true;  // no file yet: nothing recorded
    std::string text;
    char chunk[4096];
    size_t got;
    while ((got = std::fread(chunk, 1, sizeof chunk, file)) > 0) text.append(chunk, got);
    std::fclose(file);
    Json doc;
    if (!json_parse(text, doc, error)) {
        error = path + ": " + error;
        return false;
    }
    from_json(doc);
    return true;
}

namespace {

// The whole file to a temporary name, then renamed over the old one.
bool write_whole(const fs::path& path, const std::string& text, std::string& error) {
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    fs::path temp = path;
    temp += ".tmp";
    FILE* file = open_file(temp, "wb");
    if (!file) {
        error = "cannot write " + utf8_string(temp);
        return false;
    }
    const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    if (std::fclose(file) != 0 || !written) {
        error = "cannot write " + utf8_string(temp);
        fs::remove(temp, ec);
        return false;
    }
    fs::rename(temp, path, ec);
    if (ec) {
        error = "cannot replace " + utf8_string(path) + ": " + ec.message();
        fs::remove(temp, ec);
        return false;
    }
    return true;
}

}  // namespace

bool SpeedrunTimer::save(const std::string& path, const std::string& game, const std::string& category,
                         std::string& error) const {
    const fs::path json_path = fs_path(path);
    if (!write_whole(json_path, json_write(to_json(game, category)), error)) return false;
    fs::path lss_path = json_path;
    lss_path.replace_extension(".lss");
    return write_whole(lss_path, to_lss(game, category), error);
}

std::string SpeedrunTimer::to_lss(const std::string& game, const std::string& category) const {
    std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Run version=\"1.7.0\">\n";
    x += "  <GameIcon />\n  <GameName>" + xml_escape(game) + "</GameName>\n";
    x += "  <CategoryName>" + xml_escape(category) + "</CategoryName>\n";
    x += "  <Metadata>\n    <Run id=\"\" />\n    <Platform usesEmulator=\"False\">Nintendo DS</Platform>\n"
         "    <Region />\n    <Variables />\n  </Metadata>\n";
    x += "  <Offset>00:00:00</Offset>\n  <AttemptCount>" + std::to_string(attempts_) + "</AttemptCount>\n";
    x += "  <AttemptHistory />\n  <Segments>\n";
    for (const SpeedrunSplit& s : pb_) {
        x += "    <Segment>\n      <Name>" + xml_escape(s.name) + "</Name>\n      <Icon />\n";
        x += "      <SplitTimes>\n        <SplitTime name=\"Personal Best\">\n          <GameTime>" + lss_time(s.frames) +
             "</GameTime>\n        </SplitTime>\n      </SplitTimes>\n";
        const int64_t best = best_segment(s.key);
        if (best) x += "      <BestSegmentTime>\n        <GameTime>" + lss_time(best) + "</GameTime>\n      </BestSegmentTime>\n";
        else x += "      <BestSegmentTime />\n";
        x += "      <SegmentHistory />\n    </Segment>\n";
    }
    x += "  </Segments>\n  <AutoSplitterSettings />\n</Run>\n";
    return x;
}

}  // namespace ntr
