// Unit tests for the arithmetic in apps/bench_meter/meter_stats.hpp.
#include "apps/bench_meter/meter_stats.hpp"

#include <cstdio>
#include <cstdlib>

using namespace ui::external_app::bench_meter;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

int main() {
    MeterStats s;
    CHECK(s.empty() && s.avg() == 0);
    s.add(-60);
    CHECK(s.min() == -60 && s.max() == -60 && s.avg() == -60);
    s.add(-71);
    CHECK(s.min() == -71 && s.max() == -60 && s.avg() == -66);  // -65.5 rounds away from zero
    s.reset();
    CHECK(s.empty());

    // Days of samples: must not overflow or drift.
    for (int i = 0; i < 30000000; ++i) s.add(-120);
    CHECK(s.avg() == -120 && s.count() <= 1000000);

    CHECK(bar_pixels(-100, -100, 0, 240) == 0);
    CHECK(bar_pixels(-150, -100, 0, 240) == 0);
    CHECK(bar_pixels(-50, -100, 0, 240) == 120);
    CHECK(bar_pixels(20, -100, 0, 240) == 240);
    puts("meter_stats: ok");
}
