// FITNESS: counts the repetitions of a bodyweight workout (pull-ups, dips, push-ups, squats) with the board in a pocket,
// and runs the rest timer between the sets. The user pushes GO once: the sets and the rests come from the motion
// (workout.c, reps.c), and the sounds tell what the board sees, so it stays in the pocket.
//
// THE POCKET (AUTO). The screen goes off after 10 s and a movement does not wake it (app_screen_pocket); update() runs on
// (app_t.background). A leg can touch the screen: while a workout runs, only a hold of 1.2 s opens the buttons.
//
// MANUAL (a choice on the first page): the user taps each repetition and the end of the set; the rest timer is the same.
//
// CIRCUIT: stations with a time of work and a time to go to the next one, round and round (circuit.c). The screen stays
// on.
//
// STEPS (on or off on the first page): the steps of the workout out of the sets (walk.c).
//
// THE RECORDING. Each workout writes its motion into /data/fitness/w<0..4>.bin (25 samples a second, about 0.7 MB an
// hour, the newest five): tests/test_reps.c counts it again on the PC, to make the counter better.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "tfn/app.h"
#include "tfn/audio.h"
#include "tfn/gfx.h"
#include "tfn/imu.h"
#include "tfn/input.h"
#include "tfn/mfont.h"
#include "tfn/settings.h"
#include "tfn/storage.h"
#include "tfn/sysui.h"
#include "tficon/tficon.h"
#include "circuit.h"
#include "walk.h"
#include "workout.h"

#define PI_F      3.14159265f
#define DIR       "/data/fitness"
#define FILES     5
#define SAMPLE_MS (1000 / REPS_HZ)
#define HOLD_MS   1200
#define OPEN_MS   6000
#define POCKET_MS 10000
#define TAP_ON_MS 180000  // MANUAL: the screen stays on for so long after the last tap of a set

enum {
    PG_HOME,
    PG_RUN,
    PG_DONE,
    PG_SETUP  // the circuit
};
enum {
    MODE_AUTO,
    MODE_MANUAL,
    MODE_CIRCUIT,
    MODES
};
enum {
    REC_MINUS = 4,  // (1..3: wo_ev_t)
    REC_PLUS = 5
};

typedef struct {
    int16_t mg[3];
    uint8_t steps, ev;
} rec_t;

static int s_page;
static workout_t W;
static float s_buf[REPS_MAX][3], s_work[3 * REPS_MAX];
static int64_t s_now, s_next, s_begin, s_end, s_down, s_open;  // ms
static int s_rest;                                             // the rest that the user wants, s
static int s_mode;                                             // MODE_*
static circuit_t C;
static walk_t K;
static bool s_steps;  // the user wants the steps
static int s_first;   // the first station of the circuit
static int s_said;    // the rest sounds that played: 1 = 10 s left, 2 = over
static rec_t s_rec[20 * REPS_HZ];
static int s_rec_n;
static char s_file[40];

static const int RESTS[] = {60, 90, 120, 180, 240};
#define N_RESTS ((int)(sizeof RESTS / sizeof RESTS[0]))

// the rows of the set-up of a circuit
static const struct {
    const char *name, *key;
    int *v, step, min, max, def;
} ROWS[] = {
        {"STATIONS", "fitness_ci_n", &C.stations, 1, 2, 20, 4},
        {"WORK", "fitness_ci_work", &C.work_s, 5, 5, 600, 45},
        {"REST", "fitness_ci_rest", &C.rest_s, 5, 0, 600, 15},
        {"START AT", "fitness_ci_at", &s_first, 1, 1, 20, 1},
};
#define N_ROWS   ((int)(sizeof ROWS / sizeof ROWS[0]))
#define ROW_Y(i) (gfx_w / 2 - 126 + (i) * 64)

static bool manual(void)
{
    return s_mode == MODE_MANUAL;
}

// ---------------------------------------------------------------- the files
static void rec_flush(void)
{
    if (!s_rec_n) {
        return;
    }
    FILE *f = s_file[0] ? fopen(s_file, "ab") : NULL;
    if (f) {
        fwrite(s_rec, sizeof s_rec[0], (size_t)s_rec_n, f);
        fclose(f);
    }
    s_rec_n = 0;
}

static void rec_start(void)
{
    s_rec_n = 0;
    s_file[0] = 0;
    if (!storage_ok()) {
        return;
    }
    mkdir(DIR, 0777);
    const uint32_t n = store_get("fitness_n", 0);
    store_set("fitness_n", n + 1);
    snprintf(s_file, sizeof s_file, DIR "/w%u.bin", (unsigned)(n % FILES));
    const struct {
        char id[4];
        uint32_t hz, at, zero;
    } head = {{'F', 'I', 'T', '1'}, REPS_HZ, (uint32_t)time(NULL), 0};
    if (!storage_write(s_file, &head, sizeof head)) {
        s_file[0] = 0;
    }
}

static void rec_put(const float a[3], uint32_t steps, int ev)
{
    rec_t *r = &s_rec[s_rec_n++];
    for (int i = 0; i < 3; i++) {
        const float v = a[i] * 1000;
        r->mg[i] = (int16_t)(v > 32000 ? 32000 : v < -32000 ? -32000 : v);
    }
    r->steps = (uint8_t)steps;
    r->ev = (uint8_t)ev;
    if (s_rec_n == (int)(sizeof s_rec / sizeof s_rec[0])) {
        rec_flush();
    }
}

static void log_write(void)  // one line for each set: the time of the workout, the set, reps, seconds, the rest before
{
    FILE *f = W.sets && storage_ok() ? fopen(DIR "/log.csv", "ab") : NULL;
    if (!f) {
        return;
    }
    for (int i = 0; i < W.sets; i++) {
        char b[64];
        const int n = snprintf(b, sizeof b, "%lu,%d,%u,%u,%u\n", (unsigned long)time(NULL), i + 1, W.set[i].reps,
                               W.set[i].secs, W.set[i].rest_s);
        fwrite(b, 1, (size_t)n, f);
    }
    fclose(f);
}

// ---------------------------------------------------------------- the workout
// the acceleration with the gravity in the frame of the board: the gravity of the firmware less the movement that it
// takes away (its filter follows a slow movement of the body, the sum has all of it)
static void sample(float a[3])
{
    float lx, ly, lz, gx, gy, gz, px, py;
    imu_linear_logical(&lx, &ly, &lz);
    imu_gravity_phys(&gx, &gy, &gz);
    switch (gfx_orient()) {  // (logical to physical)
    case ORIENT_PORTRAIT_FLIP:
        px = -lx;
        py = -ly;
        break;
    case ORIENT_LAND_A:
        px = -ly;
        py = lx;
        break;
    case ORIENT_LAND_B:
        px = ly;
        py = -lx;
        break;
    default:
        px = lx;
        py = ly;
        break;
    }
    a[0] = gx - px;
    a[1] = gy - py;
    a[2] = gz - lz;
}

static const tune_note_t T_SET[] = {
        {0, 70, 76, 0, W_TRI, 100}, {90, 70, 76, 0, W_TRI, 100}, {180, 120, 83, 0, W_TRI, 100}};
static const tune_note_t T_END[] = {{0, 160, 79, 0, W_TRI, 100}, {180, 300, 72, 0, W_TRI, 100}};
static const tune_note_t T_SOON[] = {{0, 120, 74, 0, W_TRI, 100}, {200, 120, 74, 0, W_TRI, 100}};
static const tune_note_t T_OVER[] = {{0, 180, 72, 0, W_TRI, 100},
                                     {200, 180, 76, 0, W_TRI, 100},
                                     {400, 180, 79, 0, W_TRI, 100},
                                     {600, 500, 84, 0, W_TRI, 100}};
#define TUNE(t) audio_tune(t, (int)(sizeof t / sizeof t[0]))

static void go(void)
{
    workout_start(&W, s_buf, s_work, imu_steps());
    W.manual = manual();
    walk_start(&K, imu_steps(), s_now);
    s_begin = s_next = s_now;
    s_open = s_down = 0;
    s_said = 0;
    if (s_mode == MODE_CIRCUIT) {
        circuit_start(&C, s_first, s_now);
    } else {
        rec_start();
    }
    s_page = PG_RUN;
    app_screen_pocket(s_mode == MODE_AUTO ? POCKET_MS : 0);
    TUNE(T_SET);
}

static void set_end(void)  // the user ends the set that runs
{
    if (W.state == WO_SET) {
        workout_end_set(&W, s_now);
        walk_set(&K, false, W.rest_at);
    }
}

static void stop(void)
{
    set_end();
    rec_flush();
    log_write();
    s_end = s_now;
    s_page = PG_DONE;
    app_screen_pocket(0);
    TUNE(T_END);
}

static void correct(int d)  // the user corrects the last set
{
    if (W.state == WO_REST && W.sets && W.set[W.sets - 1].reps + d > 0) {
        W.set[W.sets - 1].reps = (uint16_t)(W.set[W.sets - 1].reps + d);
        float a[3];
        sample(a);
        rec_put(a, imu_steps(), d < 0 ? REC_MINUS : REC_PLUS);
        sfx_tone(d < 0 ? 600 : 900, d < 0 ? 600 : 900, 40, W_SINE, 90);
    }
}

static void rep_sound(void)  // (each fifth one is higher)
{
    const bool five = W.count % 5 == 0;
    sfx_tone(five ? 1900 : 1300, five ? 1900 : 1300, five ? 140 : 60, W_TRI, 220);
}

// MANUAL: the user taps a repetition (it goes into the recording too: the true count of the movement)
static void tap_rep(int d)
{
    const int had = W.state == WO_SET ? W.count : 0;
    workout_tap(&W, d, s_now);
    if (W.count == had) {
        return;
    }
    walk_set(&K, true, W.set_at);
    float a[3];
    sample(a);
    rec_put(a, imu_steps(), d > 0 ? WO_EV_REP : REC_MINUS);
    d > 0 ? rep_sound() : sfx_tone(600, 600, 40, W_SINE, 90);
}

static void set_done(void)
{
    set_end();
    float a[3];
    sample(a);
    rec_put(a, imu_steps(), WO_EV_END);
    s_said = 0;
    TUNE(T_END);
}

static int rest_secs(void)
{
    return (int)((s_now - W.rest_at) / 1000);
}

static void circuit_run(void)
{
    switch (circuit_step(&C, s_now)) {
    case CI_EV_WORK:
        walk_set(&K, true, s_now);
        TUNE(T_OVER);
        break;
    case CI_EV_REST:
        walk_set(&K, false, s_now);
        TUNE(T_END);
        break;
    case CI_EV_TICK:
        sfx_tone(1000, 1000, 80, W_TRI, 220);
        break;
    default:
        break;
    }
}

static void run_step(void)
{
    walk_feed(&K, imu_steps(), s_now);
    if (s_mode == MODE_CIRCUIT) {
        circuit_run();
        return;
    }
    if (s_now - s_next > 400) {
        s_next = s_now;  // (a long stop, for example a write into the flash: no wrong samples in a row)
    }
    while (s_now >= s_next) {
        float a[3];
        sample(a);
        const wo_ev_t ev = manual() ? WO_EV_NONE : workout_feed(&W, a, imu_steps(), s_next);
        rec_put(a, imu_steps(), ev);
        s_next += SAMPLE_MS;
        switch (ev) {
        case WO_EV_SET:
            walk_set(&K, true, W.set_at);
            TUNE(T_SET);
            break;
        case WO_EV_REP:
            rep_sound();
            break;
        case WO_EV_END:
            walk_set(&K, false, W.rest_at);
            s_said = 0;
            TUNE(T_END);
            break;
        default:
            break;
        }
    }
    if (W.state == WO_REST) {
        const int left = s_rest - rest_secs();
        if (left <= 0 && s_said < 2) {
            s_said = 2;
            TUNE(T_OVER);
        } else if (left <= 10 && s_said < 1) {
            s_said = 1;
            TUNE(T_SOON);
        }
    }
}

// ---------------------------------------------------------------- the drawing
#define C_BG    tfi_hex(0x05070a)
#define C_DIM   tfi_hex(0x7f8b99)
#define C_TEXT  tfi_hex(0xf4f7fb)
#define C_SET   tfi_hex(0x57e389)
#define C_REST  tfi_hex(0xffb340)
#define C_TRACK tfi_hex(0x1d242d)
#define C_STOP  tfi_hex(0xff5d5d)

// a digit of strokes with round ends in the box w x h: the seven lines
static void digit(float x, float y, float w, float h, float t, int d, uint16_t c)
{
    static const uint8_t ON[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    static const float L[7][4] = {{0, 0, 1, 0}, {1, 0, 1, 1}, {1, 1, 1, 2}, {0, 2, 1, 2},
                                  {0, 1, 0, 2}, {0, 0, 0, 1}, {0, 1, 1, 1}};
    for (int i = 0; i < 7; i++) {
        if (ON[d] >> i & 1) {
            tfd_line(x + L[i][0] * w, y + L[i][1] * h / 2, x + L[i][2] * w, y + L[i][3] * h / 2, t, c, 256);
        }
    }
}

// a number or a time (digits and ':') round cx; y: its top, h: its height
static void big(const char *s, float cx, float y, float h, uint16_t c)
{
    const float w = h * 0.5f, gap = h * 0.28f, t = h * 0.13f;
    float all = -gap;
    for (const char *p = s; *p; p++) {
        all += (*p == ':' ? 0 : w) + gap;
    }
    float x = cx - all / 2;
    for (const char *p = s; *p; p++) {
        if (*p == ':') {
            tfd_disc(x, y + h * 0.28f, t * 0.6f, c, 256);
            tfd_disc(x, y + h * 0.72f, t * 0.6f, c, 256);
        } else {
            digit(x, y, w, h, t, *p - '0', c);
        }
        x += (*p == ':' ? 0 : w) + gap;
    }
}

// the ring at the edge: a track, and the part 0..1 of it from the top
static void dial(float part, uint16_t c)
{
    const float cx = gfx_w / 2.0f, R = gfx_w / 2.0f - 16;
    gfx_ring((int)cx, (int)cx, (int)R + 6, (int)R - 6, C_TRACK);
    if (part > 0.002f) {
        tfd_arc(cx, cx, R, 12, -PI_F / 2, -PI_F / 2 + 2 * PI_F * (part > 1 ? 1 : part), c, 256);
    }
}

static void mmss(char *b, size_t n, int s)
{
    s = s < 0 ? 0 : s;
    snprintf(b, n, "%d:%02d", s / 60 > 99 ? 99 : s / 60, s % 60);
}

static void line(int base, const mfont_t *f, const char *s, uint16_t c)
{
    mf_text_c(f, gfx_w / 2, base, s, c, 255, 1);
}

static int total(void)
{
    int n = 0;
    for (int i = 0; i < W.sets; i++) {
        n += W.set[i].reps;
    }
    return n;
}

static void minus(int x, int y)
{
    tfd_disc(x, y, 28, C_TRACK, 256);
    tfd_line(x - 11, y, x + 11, y, 5, C_TEXT, 256);
}

static void plus(int x, int y)
{
    minus(x, y);
    tfd_line(x, y - 11, x, y + 11, 5, C_TEXT, 256);
}

static bool buttons(void)  // the buttons of a workout show: in MANUAL always (no pocket), else after a hold
{
    return manual() || s_now < s_open;
}

static void draw_steps(int base)
{
    char b[24];
    if (s_steps) {
        snprintf(b, sizeof b, "%d STEPS", walk_steps(&K));
        line(base, &MF_N16, b, C_DIM);
    }
}

static void draw_home(void)
{
    const int c = gfx_w / 2;
    char b[40], t[12];
    dial(0, 0);
    line(c - 142, &MF_N28, "FITNESS", C_TEXT);
    tfd_disc(c, c - 10, 86, C_SET, 256);
    line(c + 2, &MF_N34, "GO", C_BG);
    mmss(t, sizeof t, s_rest);
    static const char *const MODE_NAME[MODES] = {"AUTO", "MANUAL", "CIRCUIT"};
    const bool ci = s_mode == MODE_CIRCUIT;
    snprintf(b, sizeof b, ci ? "SET UP" : "REST %s", t);
    tfd_rrect(c - 156, c + 92, 150, 48, 24, C_TRACK, 256);
    mf_text_c(&MF_N20, c - 81, c + 123, MODE_NAME[s_mode], C_SET, 255, 1);
    tfd_rrect(c + 6, c + 92, 150, 48, 24, C_TRACK, 256);
    mf_text_c(&MF_N20, c + 81, c + 123, b, C_REST, 255, 1);
    snprintf(b, sizeof b, "%d STATIONS %d / %d S", C.stations, C.work_s, C.rest_s);
    const char *hint = ci ? b : manual() ? "TAP EACH REP" : "THEN POCKET IT";
    tfd_rrect(c - 72, c + 150, 144, 40, 20, C_TRACK, 256);
    line(c + 176, &MF_N16, s_steps ? "STEPS ON" : "STEPS OFF", s_steps ? C_TEXT : C_DIM);
    line(c - 112, &MF_N16, audio_muted() ? "THE SOUND IS OFF" : hint, audio_muted() ? C_STOP : C_DIM);
}

static void draw_setup(void)
{
    const int c = gfx_w / 2;
    char b[40], t[12];
    for (int i = 0; i < N_ROWS; i++) {
        const int y = ROW_Y(i), v = *ROWS[i].v;
        if (ROWS[i].step == 1) {
            snprintf(t, sizeof t, "%d", v);
        } else {
            mmss(t, sizeof t, v);
        }
        snprintf(b, sizeof b, "%s %s", ROWS[i].name, t);
        line(y + 9, &MF_N24, b, C_TEXT);
        minus(c - 132, y);
        plus(c + 132, y);
    }
    tfd_rrect(c - 60, c + 124, 120, 52, 26, C_SET, 256);
    line(c + 159, &MF_N24, "OK", C_BG);
}

static void draw_circuit(void)
{
    static const char *const NAME[] = {"GET READY", "WORK", "REST"};
    const int c = gfx_w / 2;
    const uint16_t col = C.phase == CI_WORK ? C_SET : C_REST;
    char b[48];
    dial((float)(C.end - s_now) / (1000.0f * (float)circuit_len(&C)), col);
    line(c - 126, &MF_N24, NAME[C.phase], col);
    mmss(b, sizeof b, circuit_left(&C, s_now));
    big(b, c, c - 92, 104, C_TEXT);
    if (C.phase == CI_WORK) {
        snprintf(b, sizeof b, "STATION %d OF %d", C.at, C.stations);
    } else {
        snprintf(b, sizeof b, "GO TO STATION %d", C.at);
    }
    line(c + 62, &MF_N24, b, C_TEXT);
}

static void draw_run(void)
{
    const int c = gfx_w / 2;
    char b[48], t[12];
    draw_steps(c - 160);
    if (s_mode == MODE_CIRCUIT) {
        draw_circuit();
    } else if (W.state == WO_REST) {
        const int s = rest_secs();
        const wo_set_t *l = &W.set[W.sets - 1];
        dial(1 - (float)(s_now - W.rest_at) / (1000.0f * (float)s_rest), s < s_rest ? C_REST : C_SET);
        line(c - 126, &MF_N24, s < s_rest ? "REST" : "GO AGAIN", s < s_rest ? C_REST : C_SET);
        mmss(t, sizeof t, s);
        big(t, c, c - 92, 104, C_TEXT);
        snprintf(b, sizeof b, "SET %d: %d REPS", W.sets, l->reps);
        line(c + 62, &MF_N24, b, C_TEXT);
    } else {
        dial(W.state == WO_SET ? (float)(W.count % 10 ? W.count % 10 : 10) / 10 : 0, C_SET);
        snprintf(b, sizeof b, "SET %d", W.sets + 1);
        line(c - 126, &MF_N24, b, C_SET);
        if (W.state == WO_SET) {
            snprintf(b, sizeof b, "%d", W.count);
            big(b, c, c - 92, 136, C_TEXT);
        } else {
            line(c - 24, &MF_N28, manual() ? "TAP FOR" : "START WHEN", C_TEXT);
            line(c + 14, &MF_N28, manual() ? "EACH REP" : "YOU ARE READY", C_TEXT);
            line(c + 58, &MF_N20, manual() ? "" : "IT COUNTS FROM REP 3", C_DIM);
        }
    }
    if (buttons()) {
        const bool set = W.state == WO_SET;
        if (W.state != WO_WAIT) {
            minus(c - 124, c + 112);
            if (!set) {
                plus(c + 124, c + 112);
            }
        }
        tfd_rrect(c - 74, c + 84, 148, 58, 29, set ? C_REST : C_STOP, 256);
        line(c + 122, &MF_N24, set ? "REST" : "FINISH", C_BG);
        if (manual() && W.state == WO_REST) {
            line(c + 172, &MF_N16, "TAP: NEXT SET", C_DIM);
        }
        return;
    }
    const float hold = s_down ? (float)(s_now - s_down) / HOLD_MS : 0;
    if (hold > 0.2f) {
        tfd_rrect(c - 74, c + 106, 148, 8, 4, C_TRACK, 256);
        tfd_rrect(c - 74, c + 106, 8 + (int)(140 * (hold > 1 ? 1 : hold)), 8, 4, C_TEXT, 256);
    } else {
        line(c + 114, &MF_N16, "HOLD FOR THE BUTTONS", C_DIM);
    }
    if (s_mode == MODE_CIRCUIT) {
        snprintf(b, sizeof b, "ROUND %d", C.done / C.stations + 1);
    } else {
        mmss(b, sizeof b, (int)((s_now - s_begin) / 1000));
    }
    line(c + 166, &MF_N20, b, C_DIM);
}

static void draw_done(void)
{
    const int c = gfx_w / 2;
    char b[64], t[12];
    dial(1, C_SET);
    line(c - 142, &MF_N24, "DONE", C_SET);
    const bool ci = s_mode == MODE_CIRCUIT;
    snprintf(b, sizeof b, "%d", ci ? C.done : total());
    big(b, c, c - 116, 84, C_TEXT);
    mmss(t, sizeof t, (int)((s_end - s_begin) / 1000));
    if (ci) {
        snprintf(b, sizeof b, "STATIONS, %d ROUNDS, %s", C.done / C.stations, t);
    } else {
        snprintf(b, sizeof b, "REPS IN %d SETS, %s", W.sets, t);
    }
    line(c + 8, &MF_N20, b, C_DIM);
    int y = c + 48, k = W.sets > 24 ? W.sets - 24 : 0;  // the sets, eight in a line
    for (; k < W.sets; y += 34) {
        int n = 0;
        for (int i = 0; i < 8 && k < W.sets; i++, k++) {
            n += snprintf(b + n, sizeof b - (size_t)n, "%s%d", i ? "  " : "", W.set[k].reps);
        }
        line(y, &MF_N24, b, C_TEXT);
    }
    draw_steps(c + 150);
    line(c + 176, &MF_N16, "TAP TO CLOSE", C_DIM);
}

static void render(int64_t now)
{
    (void)now;
    tfd_screen();
    tfd_noclip();
    gfx_fill(C_BG);
    s_page == PG_HOME ? draw_home() : s_page == PG_RUN ? draw_run() : s_page == PG_SETUP ? draw_setup() : draw_done();
}

// ---------------------------------------------------------------- the app
static bool near_to(const input_event_t *ev, int x, int y, int rx, int ry)
{
    return abs(ev->x - x) <= rx && abs(ev->y - y) <= ry;
}

static void setup_tap(const input_event_t *ev)
{
    const int c = gfx_w / 2;
    if (near_to(ev, c, c + 150, 70, 32)) {
        for (int i = 0; i < N_ROWS; i++) {
            store_set(ROWS[i].key, (uint32_t)*ROWS[i].v);
        }
        s_page = PG_HOME;
        return;
    }
    for (int i = 0; i < N_ROWS; i++) {
        if (abs(ev->y - ROW_Y(i)) <= 32 && abs(ev->x - c) > 90) {
            const int v = *ROWS[i].v + (ev->x < c ? -ROWS[i].step : ROWS[i].step);
            *ROWS[i].v = v < ROWS[i].min ? ROWS[i].min : v > ROWS[i].max ? ROWS[i].max : v;
            s_first = s_first > C.stations ? C.stations : s_first;
            sfx_tone(900, 900, 30, W_SINE, 90);
        }
    }
}

static void input(const input_event_t *ev)
{
    const int c = gfx_w / 2;
    if (s_page == PG_RUN) {
        const bool low = ev->y > c + 72;  // (the row of the buttons)
        if (ev->kind == IN_DOWN && manual()) {
            if (!low &&
                ev->y > c - 165) {  // (at the finger down: fast. The top edge is the pull of the settings panel)
                tap_rep(1);
            }
        } else if (ev->kind == IN_DOWN) {
            s_down = s_now ? s_now : 1;
        } else if (ev->kind == IN_UP) {
            s_down = 0;
        } else if (ev->kind == IN_TAP && buttons()) {
            if (near_to(ev, c, c + 113, 74, 34)) {
                manual() && W.state == WO_SET ? set_done() : stop();
            } else if (W.state == WO_SET) {
                if (manual() && near_to(ev, c - 124, c + 112, 44, 44)) {
                    tap_rep(-1);
                }
            } else if (near_to(ev, c - 124, c + 112, 44, 44)) {
                correct(-1);
                s_open = s_now + OPEN_MS;
            } else if (near_to(ev, c + 124, c + 112, 44, 44)) {
                correct(1);
                s_open = s_now + OPEN_MS;
            }
        }
        return;
    }
    if (ev->kind != IN_TAP) {
        return;
    }
    if (s_page == PG_DONE) {
        s_page = PG_HOME;
    } else if (s_page == PG_SETUP) {
        setup_tap(ev);
    } else if (near_to(ev, c, c - 10, 92, 92)) {
        go();
    } else if (near_to(ev, c, c + 170, 76, 21)) {
        s_steps = !s_steps;
        store_set("fitness_steps", s_steps);
    } else if (near_to(ev, c - 81, c + 116, 78, 32)) {
        s_mode = (s_mode + 1) % MODES;
        store_set("fitness_mode", (uint32_t)s_mode);
    } else if (near_to(ev, c + 81, c + 116, 78, 32) && s_mode == MODE_CIRCUIT) {
        s_page = PG_SETUP;
    } else if (near_to(ev, c + 81, c + 116, 78, 32)) {
        int k = 0;
        while (k < N_RESTS && RESTS[k] != s_rest) {
            k++;
        }
        s_rest = RESTS[(k + 1) % N_RESTS];
        store_set("fitness_rest", (uint32_t)s_rest);
    }
}

static void update(int64_t now)
{
    s_now = now;
    if (s_page != PG_RUN) {
        return;
    }
    if (s_down && now - s_down >= HOLD_MS) {
        s_down = 0;
        s_open = now + OPEN_MS;
    }
    run_step();
}

static void enter(int64_t now)
{
    s_now = now;
    s_page = PG_HOME;
    s_rest = (int)store_get("fitness_rest", 90);
    s_steps = store_get("fitness_steps", 1);
    s_mode = (int)store_get("fitness_mode", MODE_AUTO) % MODES;
    for (int i = 0; i < N_ROWS; i++) {
        *ROWS[i].v = (int)store_get(ROWS[i].key, (uint32_t)ROWS[i].def);
    }
    s_first = s_first > C.stations ? 1 : s_first;
    sysui_panel_items(NULL);
}

static void leave(void)
{
    if (s_page == PG_RUN) {
        stop();
    }
}

static bool background(void)
{
    return s_page == PG_RUN;
}

static bool keep_on(void)
{
    if (s_page != PG_RUN) {
        return false;
    }
    return s_mode == MODE_CIRCUIT || (manual() && W.state == WO_SET && s_now - W.tap_at < TAP_ON_MS);
}

// the icon: a pull-up bar with a body that goes up and down
static void icon(int x, int y, int s)
{
    tfi_begin(x, y, s);
    tfi_tile(x, y, s, tfi_hex(0xffb340), tfi_hex(0xd1401f));
    const float u = s / 100.0f, cx = x + 50 * u, up = (1 - fcos(tfi_ph(2) * 2 * PI_F)) * 7 * u;
    const float hy = y + 47 * u - up, bar = y + 25 * u;
    const uint16_t w = tfi_hex(0xffffff);
    tfd_line(x + 16 * u, bar, x + 84 * u, bar, 6 * u, tfi_hex(0x5a1c10), 256);
    for (int k = -1; k <= 1; k += 2) {
        tfd_line(cx + k * 20 * u, bar, cx + k * 19 * u, hy + 4 * u, 6 * u, w, 256);
        tfd_line(cx + k * 19 * u, hy + 4 * u, cx + k * 9 * u, hy + 15 * u, 6 * u, w, 256);
        tfd_line(cx + k * 4 * u, hy + 32 * u, cx + k * 6 * u, hy + 47 * u, 7 * u, w, 256);
    }
    tfd_disc(cx, hy, 8 * u, w, 256);
    tfd_line(cx, hy + 17 * u, cx, hy + 31 * u, 17 * u, w, 256);
    tfi_end();
}

const app_t app_fitness = {
        .name = "FITNESS",
        .landscape = true,
        .round_fit = true,
        .round = APP_ROUND_HI,
        .run = true,  // (a pull of the settings panel in the pocket stops nothing)
        .needs = APP_NEEDS_IMU,
        .enter = enter,
        .leave = leave,
        .input = input,
        .update = update,
        .render = render,
        .draw_icon = icon,
        .background = background,
        .keep_on = keep_on,
};
