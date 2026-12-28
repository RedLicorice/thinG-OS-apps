// See circuit.h.
#include "circuit.h"

#define TICKS 3

int circuit_len(const circuit_t *c)
{
    return c->phase == CI_READY ? CI_READY_S : c->phase == CI_WORK ? c->work_s : c->rest_s;
}

int circuit_left(const circuit_t *c, int64_t now)
{
    return now < c->end ? (int)((c->end - now + 999) / 1000) : 0;
}

void circuit_start(circuit_t *c, int first, int64_t now)
{
    c->phase = CI_READY;
    c->at = first;
    c->done = 0;
    c->tick = TICKS + 1;
    c->end = now + CI_READY_S * 1000;
}

ci_ev_t circuit_step(circuit_t *c, int64_t now)
{
    ci_ev_t ev = CI_EV_NONE;
    while (now >= c->end) {  // (each phase starts at the end of the last one: no drift)
        ev = CI_EV_WORK;
        if (c->phase == CI_WORK) {
            c->done++;
            c->at = c->at % c->stations + 1;
            ev = c->rest_s ? CI_EV_REST : CI_EV_WORK;
        }
        c->phase = ev == CI_EV_REST ? CI_REST : CI_WORK;
        c->end += circuit_len(c) * 1000;
        c->tick = TICKS + 1;
    }
    const int left = circuit_left(c, now);
    if (left < c->tick && ev == CI_EV_NONE) {
        c->tick = left;
        ev = CI_EV_TICK;
    }
    return ev;
}
