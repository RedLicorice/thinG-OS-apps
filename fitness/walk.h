// The steps of a workout: the change of the step counter of the board, less the steps that it saw in the sets (it takes a
// squat for one or two steps). Pure C with no call of the system (tests/test_reps.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define WALK_SECS 64  // a set is found late: its start is at most so long ago, s

typedef struct {
    uint32_t log[WALK_SECS];  // the counter at each second
    int64_t sec;              // the last second in log
    uint32_t first, now;      // the counter at the start of the workout, and now
    uint32_t mark, sets;      // the counter at the start of the set that runs; the steps of all sets before
    bool set;
} walk_t;

void walk_start(walk_t *w, uint32_t steps, int64_t now_ms);
void walk_feed(walk_t *w, uint32_t steps, int64_t now_ms);
// a set (or the work of a station) started, or ended, at at_ms: in the last WALK_SECS
void walk_set(walk_t *w, bool on, int64_t at_ms);
int walk_steps(const walk_t *w);
