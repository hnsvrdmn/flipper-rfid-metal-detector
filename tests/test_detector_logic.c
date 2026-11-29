// Host-side unit tests for detector_logic.h
// Build: gcc -Wall -Wextra -o test_detector tests/test_detector_logic.c && ./test_detector
#include <assert.h>
#include <stdio.h>
#include "../src/detector_logic.h"

int main(void) {
    MovingAverage ma;
    ma_reset(&ma, 1000);
    assert(ma_update(&ma, 1000) == 1000);
    for(int i = 0; i < MA_SIZE; i++) ma_update(&ma, 2000);
    assert(ma_update(&ma, 2000) == 2000);

    // Large values must not overflow
    ma_reset(&ma, 65000);
    assert(ma_update(&ma, 65000) == 65000);

    assert(signed_delta(1500, 1000) == 500);
    assert(signed_delta(1500, 2000) == -500);
    assert(abs_delta(-500) == 500);
    assert(clamp_magnitude(5000) == MAX_DELTA);

    // Hysteresis: on at 750, stays on down to 600
    assert(!detect_with_hysteresis(false, 700, 750));
    assert(detect_with_hysteresis(false, 750, 750));
    assert(detect_with_hysteresis(true, 650, 750));
    assert(!detect_with_hysteresis(true, 590, 750));

    // Baseline follows slow drift but ignores strong deviations
    assert(baseline_adapt(1500, 1564, 64, 750) == 1501);
    assert(baseline_adapt(1500, 500, 1000, 750) == 1500);

    puts("OK");
    return 0;
}
