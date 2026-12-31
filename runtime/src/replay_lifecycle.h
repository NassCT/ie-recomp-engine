#pragma once

namespace ntr::replay_lifecycle {

// A goal replay is using a temporary, historical game state. Android's normal
// suspend slot must never be captured from it or replace its pending begin/end
// request. Keep the replay's simulation stopped until a real foreground event.
enum class Event { Foreground, System, Close, Input };
enum class Action { Resume, ProcessSystem, Quit, Ignore };

struct Hold {
    bool waiting() const { return waiting_; }
    void begin(bool replay_active) { waiting_ = replay_active; }
    bool capture_suspend(bool enabled) const { return enabled && !waiting_; }
    bool resume() {
        const bool held = waiting_;
        waiting_ = false;
        return held;
    }
    // While held, do not advance the replay or dispatch controls. System
    // messages (focus, audio, hotplug) and shutdown still have to be serviced.
    static Action route(Event event) {
        switch (event) {
            case Event::Foreground: return Action::Resume;
            case Event::System: return Action::ProcessSystem;
            case Event::Close: return Action::Quit;
            case Event::Input: return Action::Ignore;
        }
        return Action::Ignore;
    }
private:
    bool waiting_ = false;
};

} // namespace ntr::replay_lifecycle
