// The repetition counter of FITNESS: pure C with no call of the system, so the PC runs it on the recorded sets too
// (tests/test_reps.c).
#pragma once

#include <stdbool.h>

#define REPS_HZ  25               // the samples a second (the motion sensor with the screen off gives no more)
#define REPS_MAX (120 * REPS_HZ)  // the longest set, samples

typedef struct {
    int count;        // the repetitions in the window
    int first, last;  // the samples of the first and the last one
    float period;     // samples for one repetition
    float quality;    // 0..1: how much the movement repeats itself (its autocorrelation at one period)
} reps_t;

// Count the repetitions in the n samples at a (the acceleration with the gravity, in g, three axes). work: 3 * n floats.
//
// The way: the smoothed acceleration, integrated, is about the speed of the body: up, then down, so ONE wave for each
// repetition, also with a pause at the top or the bottom (the acceleration itself has two waves then). The axis with the
// most movement gives one signal, so the board can lie in the pocket in any position. Its autocorrelation gives the time
// of one repetition, and each peak that is far enough from a higher one is a repetition.
//
// near: the time of one repetition of the set that runs, samples (0 = not known). No much longer one is
// taken: with repetitions that get faster, two of them look more alike than one. (A shorter one is: the set can start
// with a wrong time.)
reps_t reps_count(const float (*a)[3], int n, float near, float *work);
