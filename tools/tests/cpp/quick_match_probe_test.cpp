// The private quick-match probe, with no network, save or game data.
#include <cassert>
#include <iostream>

#include <ntr/quick_match_probe.h>

using namespace ntr::online;

int main() {
    constexpr QuickMatchReadiness ready{true, true, true, true, true, true, true};
    static_assert(ready.ready());
    static_assert(quick_match_test_requested("quick"));
    static_assert(!quick_match_test_requested(""));
    static_assert(!quick_match_test_requested("ranked"));
    static_assert(local_versus_test_requested("host") && local_versus_test_requested("join"));
    static_assert(!local_versus_test_requested("quick") && !local_versus_test_requested("accept"));

    // Every independent prerequisite prevents even one request.
    for (bool QuickMatchReadiness::*flag : {&QuickMatchReadiness::explicit_test, &QuickMatchReadiness::local_dev_server,
            &QuickMatchReadiness::connected, &QuickMatchReadiness::welcomed, &QuickMatchReadiness::player_match,
            &QuickMatchReadiness::team_and_world_ready, &QuickMatchReadiness::idle}) {
        QuickMatchReadiness blocked = ready;
        blocked.*flag = false;
        QuickMatchProbe p;
        assert(!p.try_join(100, blocked, [] { assert(false); return true; }));
        assert(p.attempts() == 0 && !p.confirmed());
    }

    // Two explicit clients. Admission is not a server ACK; the first can be queued,
    // while the second receives an immediate real match without a queued message.
    QuickMatchProbe a, b;
    int a_requests = 0, b_requests = 0;
    assert(!a.confirm_queue(true, 1));
    assert(a.try_join(100, ready, [&] { ++a_requests; return true; }));
    assert(a_requests == 1 && !a.confirmed());
    assert(!a.confirm_queue(false, 1) && !a.confirm_queue(true, 0));
    assert(a.confirm_queue(true, 1) && a.confirmed());
    assert(b.try_join(200, ready, [&] { ++b_requests; return true; }));
    assert(!b.confirmed());
    b.finish(); a.finish();
    assert(!a.confirmed() && !b.confirmed());
    assert(!a.confirm_queue(true, 2) && !b.confirm_queue(true, 2));
    assert(!a.try_join(3000, ready, [&] { ++a_requests; return true; }));
    assert(!b.try_join(3000, ready, [&] { ++b_requests; return true; }));
    assert(a_requests == 1 && b_requests == 1);

    // Local saturation: retry only an unadmitted request, once per interval, never more than five.
    QuickMatchProbe retry;
    int tries = 0;
    auto reject_local = [&] { ++tries; return false; };
    assert(!retry.try_join(0, ready, reject_local));
    assert(tries == 1 && !retry.confirmed());
    assert(!retry.try_join(999, ready, reject_local) && tries == 1);
    assert(!retry.try_join(1000, ready, reject_local) && tries == 2);
    assert(!retry.try_join(900, ready, reject_local) && tries == 2);
    for (uint64_t t = 2000; t <= 4000; t += 1000) assert(!retry.try_join(t, ready, reject_local));
    assert(tries == 5 && retry.settled());
    assert(!retry.try_join(9000, ready, reject_local) && tries == 5);
    assert(!retry.confirm_queue(true, 1));

    // A real disconnect never queues again after admission; a local refusal can still be tried
    // after recovering readiness, because nothing was admitted in the first place.
    QuickMatchProbe loss;
    assert(!loss.try_join(1000, ready, [] { return false; }));
    loss.transport_lost();
    assert(loss.try_join(2000, ready, [] { return true; }));
    assert(loss.confirm_queue(true, 1));
    loss.transport_lost();
    assert(!loss.confirmed() && loss.settled());
    assert(!loss.confirm_queue(true, 1));
    assert(!loss.try_join(10000, ready, [] { assert(false); return true; }));

    // An unrelated genuine match arriving before the local retry also stops the probe.
    QuickMatchProbe other;
    other.finish();
    assert(!other.try_join(10000, ready, [] { assert(false); return true; }));
    std::cout << "five quick-friendly policy scenarios passed\n";
}
