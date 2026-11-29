#pragma once

// Pure detection logic: no Furi dependencies, so it can be unit tested on a host.
#include <stdint.h>
#include <stdbool.h>

#define MA_SIZE 16
#define MAX_DELTA 1500
#define SENS_MIN 100
#define SENS_MAX 1400
#define SENS_STEP 50
#define ADAPT_SHIFT 6
#define HYSTERESIS_PERCENT 80

typedef struct {
    uint32_t samples[MA_SIZE];
    uint32_t sum;
    uint8_t index;
} MovingAverage;

static inline void ma_reset(MovingAverage* ma, uint32_t value) {
    for(int i = 0; i < MA_SIZE; i++) ma->samples[i] = value;
    ma->sum = value * MA_SIZE;
    ma->index = 0;
}

static inline uint32_t ma_update(MovingAverage* ma, uint32_t value) {
    ma->sum = ma->sum - ma->samples[ma->index] + value;
    ma->samples[ma->index] = value;
    ma->index = (ma->index + 1) % MA_SIZE;
    return ma->sum / MA_SIZE;
}

// Signed difference: positive when the value dropped below the baseline.
static inline int32_t signed_delta(uint32_t baseline, uint32_t value) {
    return (int32_t)baseline - (int32_t)value;
}

static inline uint32_t abs_delta(int32_t delta) {
    return (uint32_t)(delta < 0 ? -delta : delta);
}

// Slowly follows the environment, but only while nothing is detected.
static inline uint32_t baseline_adapt(uint32_t baseline, uint32_t value, uint32_t magnitude, uint32_t sensitivity) {
    if(magnitude >= sensitivity / 2) return baseline;
    int32_t diff = (int32_t)value - (int32_t)baseline;
    return (uint32_t)((int32_t)baseline + diff / (1 << ADAPT_SHIFT));
}

// Turns on at `sensitivity`, turns off below 80% of it to avoid flickering.
static inline bool detect_with_hysteresis(bool active, uint32_t magnitude, uint32_t sensitivity) {
    uint32_t off_level = sensitivity * HYSTERESIS_PERCENT / 100;
    return active ? magnitude >= off_level : magnitude >= sensitivity;
}

static inline uint32_t clamp_magnitude(uint32_t magnitude) {
    return magnitude > MAX_DELTA ? MAX_DELTA : magnitude;
}
