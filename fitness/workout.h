// The workout of FITNESS: it takes the samples of the motion sensor and finds the sets and the rests by itself. Pure C
// with no call of the system (tests/test_reps.c runs it on the PC).
#pragma once

#include <stdint.h>
#include "reps.h"

#define WO_SETS 60  // the sets of a workout

typedef enum {
    WO_WAIT,  // before the first set
    WO_SET,
    WO_REST,
} wo_state_t;

typedef enum {
    WO_EV_NONE,
    WO_EV_SET,  // a set started (count: its repetitions so far)
    WO_EV_REP,  // one more repetition
    WO_EV_END,  // the set ended: the rest runs since its last repetition
} wo_ev_t;

typedef struct {
    uint16_t reps;
    uint16_t secs;    // the time of the set
    uint16_t rest_s;  // the rest before it (0: the first set)
} wo_set_t;

typedef struct {
    wo_state_t state;
    int count;        // the repetitions of the set that runs
    int64_t rest_at;  // ms: the start of the rest (the last repetition)
    int64_t set_at;   // ms: the start of the set
    wo_set_t set[WO_SETS];
    int sets;
    bool walking;
    bool manual;     // the user taps the repetitions (workout_tap): no samples
    int64_t tap_at;  // ms: the last tap
    // the samples since the start of the set, or the last seconds while no set runs
    float (*buf)[3];  // REPS_MAX
    float *work;      // 3 * REPS_MAX
    int n, tick;
    int last;      // the sample of the last repetition of the set that runs
    float period;  // the time of one repetition then, samples
    float jolt;    // the size of the steps and jolts, g
    float smooth;
    uint32_t steps[3 * REPS_HZ];  // the step counter in the last 3 s
    int steps_i;
} workout_t;

// buf: REPS_MAX samples, work: 3 * REPS_MAX floats
void workout_start(workout_t *w, float (*buf)[3], float *work, uint32_t steps);
// one sample (REPS_HZ a second): the acceleration with the gravity (g), the step counter of the board
wo_ev_t workout_feed(workout_t *w, const float a[3], uint32_t steps, int64_t now_ms);
// MANUAL: one more repetition (d = 1; it starts a set), or one less
void workout_tap(workout_t *w, int d, int64_t now_ms);
// ends an open set, at its last repetition
void workout_end_set(workout_t *w, int64_t now_ms);
