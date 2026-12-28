// See walk.h.
#include "walk.h"

void walk_start(walk_t *w, uint32_t steps, int64_t now)
{
    *w = (walk_t){.first = steps, .now = steps, .sec = now / 1000};
    for (int i = 0; i < WALK_SECS; i++) {
        w->log[i] = steps;
    }
}

void walk_feed(walk_t *w, uint32_t steps, int64_t now)
{
    const int64_t s = now / 1000;
    w->sec = s - w->sec > WALK_SECS ? s - WALK_SECS : w->sec;
    while (w->sec < s) {
        w->log[++w->sec % WALK_SECS] = steps;
    }
    w->now = steps;
}

void walk_set(walk_t *w, bool on, int64_t at)
{
    if (on == w->set) {
        return;
    }
    const int64_t s = at / 1000;
    const uint32_t n =
            s >= w->sec ? w->now : w->log[(s > w->sec - WALK_SECS + 1 ? s : w->sec - WALK_SECS + 1) % WALK_SECS];
    if (on) {
        w->mark = n;
    } else {
        w->sets += n - w->mark;
    }
    w->set = on;
}

int walk_steps(const walk_t *w)
{
    return (int)((w->set ? w->mark : w->now) - w->first - w->sets);
}
