// The circuit of FITNESS: stations with a time of work at each one and a time to go to the next. Pure C with no call of
// the system (tests/test_reps.c).
#pragma once

#include <stdint.h>

#define CI_READY_S 5  // the time before the first station

typedef enum {
    CI_READY,
    CI_WORK,
    CI_REST,  // on the way to the station `at`
} ci_phase_t;

typedef enum {
    CI_EV_NONE,
    CI_EV_WORK,
    CI_EV_REST,
    CI_EV_TICK,  // 3, 2, 1 s left
} ci_ev_t;

typedef struct {
    int stations, work_s, rest_s;
    ci_phase_t phase;
    int at;       // the station, 1 .. stations
    int done;     // the stations that are over
    int tick;     // the last second that gave a tick
    int64_t end;  // ms: the end of the phase
} circuit_t;

// stations, work_s and rest_s are set; it goes round and round, from the station first
void circuit_start(circuit_t *c, int first, int64_t now_ms);
ci_ev_t circuit_step(circuit_t *c, int64_t now_ms);
// the seconds left in the phase (the first one shows whole), and the length of the phase
int circuit_left(const circuit_t *c, int64_t now_ms);
int circuit_len(const circuit_t *c);
