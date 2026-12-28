// The counter of FITNESS on the PC: made-up workouts, or a recording of the board.
//   cc -O2 -o /tmp/test_reps tests/test_reps.c reps.c workout.c -lm && /tmp/test_reps [recording.bin]
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../workout.h"

#define TAU 6.2831853f

static float s_buf[REPS_MAX][3], s_work[3 * REPS_MAX];
static workout_t W;
static float s_t;       // s
static float s_step_t;  // the walk
static uint32_t s_steps;
static int s_bad;

static float rnd(void)
{
    return (float)rand() / (float)RAND_MAX * 2 - 1;
}

// one sample: up = the acceleration of the body upwards (g), tilt = the angle of the pocket (rad), noise (g)
static void put(float up, float tilt, float noise)
{
    // the board lies at some angle in the pocket
    const float g = 1 + up, y = g * cosf(tilt), z = g * sinf(tilt), c = 0.6f, s = 0.8f;
    const float a[3] = {y * s * 0.7f + z * 0.71f + noise * rnd(), y * c + noise * rnd(),
                        y * s * 0.71f - z * 0.7f + noise * rnd()};
    const wo_ev_t e = workout_feed(&W, a, s_steps, (int64_t)(s_t * 1000) + 1);
    if (e == WO_EV_SET || e == WO_EV_END) {
        printf("   %6.1f s %s %d\n", s_t, e == WO_EV_SET ? "set, " : "end, ", W.count);
    }
    s_t += 1.0f / REPS_HZ;
}

static void still(float secs, float tilt)
{
    for (int i = 0; i < secs * REPS_HZ; i++) {
        put(0.004f * sinf(s_t * TAU / 4), tilt, 0.012f);
    }
}

static void walk(float secs)
{
    for (int i = 0; i < secs * REPS_HZ; i++) {
        put(0.3f * sinf(s_t * TAU * 1.8f), 0.35f * sinf(s_t * TAU * 0.9f), 0.05f);
        s_step_t += 1.8f / REPS_HZ;
        if (s_step_t >= 1) {
            s_step_t -= 1;
            s_steps++;
        }
    }
}

// n repetitions: the body goes m metres up and down with the pocket turning by tilt, each way move s, a pause at both ends
static void set(const char *name, int n, float m, float tilt, float base, float move, float top, float bottom)
{
    printf("%s: %d\n", name, n);
    const int had = W.sets;
    for (int k = 0; k < n; k++) {
        const float tired = 1 + 0.5f * (float)k / (float)n, mv = move * tired * (1 + 0.1f * rnd());
        const float part[4] = {mv, top * tired, mv, bottom * tired};
        for (int p = 0; p < 4; p++) {
            s_steps += p == 0 || (p == 2 && k % 2);  // (the step counter of the board takes a squat for steps)
            for (float t = 0; t < part[p]; t += 1.0f / REPS_HZ) {
                // the way: m/2 (1 - cos(pi t / mv)): its acceleration
                const float up = m / 2 * (TAU / 2 / mv) * (TAU / 2 / mv) * cosf(TAU / 2 * t / mv) / 9.81f;
                const float x = (1 - cosf(TAU / 2 * t / mv)) / 2;
                const float at = p == 0 ? x : p == 1 ? 1 : p == 2 ? 1 - x : 0;
                put(p == 0 ? up : p == 2 ? -up : 0, base + tilt * at, 0.02f);
            }
        }
    }
    still(8, base);
    walk(20);
    still(10, 0);
    const int got = W.sets > had ? W.set[had].reps : 0;
    const bool ok = W.sets == had + 1 && abs(got - n) <= 1;
    printf("   -> %d sets, %d of %d %s\n", W.sets - had, got, n, ok ? "ok" : "BAD");
    s_bad += !ok;
}

int main(int argc, char **argv)
{
    srand(getenv("SEED") ? (unsigned)atoi(getenv("SEED")) : 1);
    workout_start(&W, s_buf, s_work, 0);
    if (argc > 1) {  // {int16 x, y, z (mg), uint8 steps, uint8 event} REPS_HZ a second, after a header of 16 bytes
        FILE *f = fopen(argv[1], "rb");
        int16_t v[4];
        uint8_t st = 0;
        if (!f || fseek(f, 16, SEEK_SET)) {
            return 1;
        }
        while (fread(v, sizeof v, 1, f) == 1) {
            const uint8_t *b = (const uint8_t *)&v[3];
            s_steps += (uint8_t)(b[0] - st);
            st = b[0];
            const float a[3] = {v[0] / 1000.0f, v[1] / 1000.0f, v[2] / 1000.0f};
            const wo_ev_t e = workout_feed(&W, a, s_steps, (int64_t)(s_t * 1000) + 1);
            if (e) {
                printf("%7.1f s %s %d\n", s_t, e == WO_EV_SET ? "SET" : e == WO_EV_REP ? "rep" : "END", W.count);
            }
            s_t += 1.0f / REPS_HZ;
        }
        fclose(f);
        return 0;
    }
    walk(30);
    still(6, 0);
    if (W.sets || W.state != WO_WAIT) {
        printf("a walk made a set: BAD\n");
        s_bad++;
    }
    //                           m     tilt   base  move  top   bottom
    set("pull-ups", 8, 0.45f, 0.15f, 0, 0.9f, 0.3f, 0.6f);
    set("pull-ups, slow", 5, 0.45f, 0.10f, 0, 1.6f, 0.5f, 1.2f);
    set("dips", 12, 0.30f, 0.20f, 0.1f, 0.8f, 0.3f, 0.1f);
    set("push-ups", 20, 0.20f, 0.12f, 1.4f, 0.7f, 0.2f, 0.1f);
    set("push-ups, slow", 10, 0.18f, 0.10f, 1.4f, 1.3f, 0.3f, 0.3f);
    set("squats", 15, 0.40f, 1.3f, 0, 0.9f, 0.1f, 0.3f);
    set("leg raises", 10, 0.03f, 1.4f, 0, 1.0f, 0.2f, 0.4f);
    set("muscle-ups", 4, 0.90f, 0.3f, 0, 1.2f, 1.0f, 1.0f);
    printf("%d sets; %s\n", W.sets, s_bad ? "FAILED" : "REPS TESTS OK");
    return s_bad != 0;
}
