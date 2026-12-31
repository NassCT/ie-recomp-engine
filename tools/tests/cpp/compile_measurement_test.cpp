#include "compile_measurement.h"
#include <cassert>
#include <cstdint>
#include <iostream>

int main() {
    phone::CompileMeasurement m;
    m.total = 3;
    m.source_bytes_total = 17;
    assert(m.completed == 0 && m.source_bytes_done == 0 && m.reused == 0);
    assert(m.complete(6, false));
    assert(m.complete(5, true));
    assert(m.completed == 2 && m.source_bytes_done == 11 && m.reused == 1);
    // A corrupted/failed unit must not mutate the measurement.
    assert(!m.complete(7, false));
    assert(m.completed == 2 && m.source_bytes_done == 11 && m.reused == 1);
    assert(m.complete(6, false));
    assert(m.completed == 3 && m.source_bytes_done == 17 && m.reused == 1);
    assert(!m.complete(0, true));
    // A link retry has its own new denominator and zero accepted objects.
    phone::CompileMeasurement retry;
    retry.total = m.total;
    retry.source_bytes_total = m.source_bytes_total;
    assert(retry.completed == 0 && retry.reused == 0 && retry.source_bytes_done == 0);
    std::cout << "measured units OK\n";
}
