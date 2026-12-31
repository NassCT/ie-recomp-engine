#include "replay_lifecycle.h"

#include <array>
#include <cassert>
#include <iostream>

using namespace ntr::replay_lifecycle;

// Exercise the policy used by the real SDL blocking loop. This is deliberately
// not a test of the emulator's serializer or Android's OS event delivery.
int main() {
    Hold hold;
    hold.begin(false);
    assert(!hold.waiting() && hold.capture_suspend(true) && !hold.capture_suspend(false));
    assert(!hold.resume());

    enum class Request { Begin, Sync, End, None, Save };
    for (Request pending : {Request::Begin, Request::Sync, Request::End, Request::None}) {
        Request request = pending;
        hold.begin(true);
        assert(hold.waiting());
        if (hold.capture_suspend(true)) request = Request::Save;
        assert(!hold.capture_suspend(false) && request == pending);
        // No simulated guest frames while waiting; only the real foreground
        // releases it. Old inputs and duplicate OS notifications are ignored.
        unsigned system_events = 0;
        for (auto event : std::array{Event::Input, Event::System, Event::Input, Event::System,
                                     Event::Input, Event::Foreground}) {
            assert(hold.waiting());
            switch (Hold::route(event)) {
                case Action::Ignore: break;
                case Action::ProcessSystem: ++system_events; break;
                case Action::Resume: assert(hold.resume()); break;
                case Action::Quit: assert(false); break;
            }
            assert(request == pending);
            if (hold.waiting()) assert(!hold.capture_suspend(true));
        }
        assert(system_events == 2 && !hold.waiting() && request == pending);
        assert(!hold.resume());
    }
    hold.begin(true);
    assert(Hold::route(Event::Close) == Action::Quit);
    assert(hold.waiting() && !hold.capture_suspend(true));
    std::cout << "replay background hold and suspend policy ok\n";
}
