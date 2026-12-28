// See workout.h.
#include "workout.h"

#include <math.h>
#include <string.h>

#define LOOK      (20 * REPS_HZ)  // the samples in which a set must show itself
#define EVERY     (REPS_HZ * 2 / 5)
#define START_N   3               // so many repetitions make a set
#define START_Q   0.50f           // and so regular
#define END_MIN   (5 * REPS_HZ)   // a set is over after this time with no repetition, or after END_PER periods
#define END_PER   2.2f
#define WALK_N    4               // so many steps in 3 s, with jolts: a walk
#define WALK_CUT  (3 * REPS_HZ)   // a walk is seen after this time: these samples are not of the set
#define JOLT_WALK 0.05f           // g
#define JOLT_HARD 0.16f           // g: jolts of this size are no repetitions (a run, the hand in the pocket)

void workout_start(workout_t *w, float (*buf)[3], float *work, uint32_t steps)
{
    memset(w, 0, sizeof *w);
    w->buf = buf;
    w->work = work;
    w->smooth = 1;
    for (int i = 0; i < 3 * REPS_HZ; i++) {
        w->steps[i] = steps;
    }
}

static void drop(workout_t *w, int k)  // the first k samples go
{
    k = k < 0 ? 0 : k > w->n ? w->n : k;
    memmove(w->buf, w->buf + k, (size_t)(w->n - k) * sizeof *w->buf);
    w->n -= k;
}

static void finish(workout_t *w, int n, int64_t now)
{
    const reps_t r = reps_count(w->buf, n, w->work);
    // (the count over the whole set is the better one, but not when it took two repetitions for one)
    const bool good = r.count >= START_N && r.count * 5 >= w->count * 4;
    const int count = good ? r.count : w->count, last = good ? r.last : n;
    const int64_t end = now - (int64_t)(w->n - last) * 1000 / REPS_HZ;
    if (w->sets < WO_SETS) {
        w->set[w->sets++] = (wo_set_t){
                .reps = (uint16_t)count,
                .secs = (uint16_t)((end - w->set_at) / 1000),
                .rest_s = (uint16_t)(w->rest_at ? (w->set_at - w->rest_at) / 1000 : 0),
        };
    }
    w->count = count;
    w->rest_at = end;
    w->state = WO_REST;
    w->n = 0;
}

void workout_end_set(workout_t *w, int64_t now)
{
    if (w->state == WO_SET) {
        finish(w, w->n, now);
    }
}

wo_ev_t workout_feed(workout_t *w, const float a[3], uint32_t steps, int64_t now)
{
    // the jolts: what the smoothing takes away, as a mean over about 1 s. Only the size of the acceleration: a pocket on
    // a leg that swings (a squat) turns it, and that is no jolt
    const float g = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    w->smooth += (g - w->smooth) * 0.25f;
    w->jolt += (fabsf(g - w->smooth) - w->jolt) / REPS_HZ;
    const uint32_t old = w->steps[w->steps_i];
    w->steps[w->steps_i] = steps;
    w->steps_i = (w->steps_i + 1) % (3 * REPS_HZ);
    w->walking = (steps - old >= WALK_N && w->jolt > JOLT_WALK) || w->jolt > JOLT_HARD;

    if (w->n < REPS_MAX) {
        memcpy(w->buf[w->n++], a, sizeof *w->buf);
    }
    if (++w->tick < EVERY) {
        return WO_EV_NONE;
    }
    w->tick = 0;

    if (w->state == WO_SET) {
        if (w->walking) {
            finish(w, w->n > WALK_CUT + 6 * REPS_HZ ? w->n - WALK_CUT : w->n, now);
            return WO_EV_END;
        }
        const reps_t r = reps_count(w->buf, w->n, w->work);
        const float idle = END_PER * r.period > END_MIN ? END_PER * r.period : END_MIN;
        if ((float)(w->n - r.last) > idle || w->n >= REPS_MAX) {
            finish(w, w->n, now);
            return WO_EV_END;
        }
        if (r.count > w->count) {
            w->count = r.count;
            return WO_EV_REP;
        }
        return WO_EV_NONE;
    }

    if (w->walking) {
        w->n = 0;
        return WO_EV_NONE;
    }
    if (w->n > LOOK) {
        drop(w, w->n - LOOK);
    }
    const reps_t r = reps_count(w->buf, w->n, w->work);
    if (r.count < START_N || r.quality < START_Q || (float)(w->n - r.last) > 1.6f * r.period) {
        return WO_EV_NONE;
    }
    const float step = (float)(r.last - r.first) / (float)(r.count - 1);
    if (step < 0.75f * r.period || step > 1.3f * r.period) {
        return WO_EV_NONE;
    }
    drop(w, r.first - (int)r.period);
    w->state = WO_SET;
    w->count = r.count;
    w->set_at = now - (int64_t)w->n * 1000 / REPS_HZ;
    return WO_EV_SET;
}
