// FITNESS: counts the repetitions of a bodyweight workout (pull-ups, dips, push-ups, squats) with the board in a pocket,
// and runs the rest timer between the sets. The user pushes GO once: the sets and the rests come from the motion
// (workout.c, reps.c), and the sounds tell what the board sees, so it stays in the pocket.
//
// THE POCKET. The screen goes off after 10 s and a movement does not wake it (app_screen_pocket); update() runs on
// (app_t.background). A leg can touch the screen: while a workout runs, only a hold of 1.2 s opens the buttons.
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
#include "workout.h"

#define PI_F      3.14159265f
#define DIR       "/data/fitness"
#define FILES     5
#define SAMPLE_MS (1000 / REPS_HZ)
#define HOLD_MS   1200
#define OPEN_MS   6000
#define POCKET_MS 10000

enum {
    PG_HOME,
    PG_RUN,
    PG_DONE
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
static int s_said;                                             // the rest sounds that played: 1 = 10 s left, 2 = over
static rec_t s_rec[20 * REPS_HZ];
static int s_rec_n;
static char s_file[40];

static const int RESTS[] = {60, 90, 120, 180, 240};
#define N_RESTS ((int)(sizeof RESTS / sizeof RESTS[0]))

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

static const tune_note_t T_SET[] = {{0, 70, 76, 0, W_TRI, 100}, {90, 70, 76, 0, W_TRI, 100}, {180, 120, 83, 0, W_TRI, 100}};
static const tune_note_t T_END[] = {{0, 160, 79, 0, W_TRI, 100}, {180, 300, 72, 0, W_TRI, 100}};
static const tune_note_t T_SOON[] = {{0, 120, 74, 0, W_TRI, 100}, {200, 120, 74, 0, W_TRI, 100}};
static const tune_note_t T_OVER[] = {{0, 180, 72, 0, W_TRI, 100},   {200, 180, 76, 0, W_TRI, 100},
                                     {400, 180, 79, 0, W_TRI, 100}, {600, 500, 84, 0, W_TRI, 100}};
#define TUNE(t) audio_tune(t, (int)(sizeof t / sizeof t[0]))

static void go(void)
{
    workout_start(&W, s_buf, s_work, imu_steps());
    s_begin = s_next = s_now;
    s_open = s_down = 0;
    s_said = 0;
    rec_start();
    s_page = PG_RUN;
    app_screen_pocket(POCKET_MS);
    TUNE(T_SET);
}

static void stop(void)
{
    workout_end_set(&W, s_now);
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

static int rest_secs(void)
{
    return (int)((s_now - W.rest_at) / 1000);
}

static void run_step(void)
{
    if (s_now - s_next > 400) {
        s_next = s_now;  // (a long stop, for example a write into the flash: no wrong samples in a row)
    }
    while (s_now >= s_next) {
        float a[3];
        sample(a);
        const wo_ev_t ev = workout_feed(&W, a, imu_steps(), s_next);
        rec_put(a, imu_steps(), ev);
        s_next += SAMPLE_MS;
        switch (ev) {
        case WO_EV_SET:
            TUNE(T_SET);
            break;
        case WO_EV_REP:
            sfx_tone(W.count % 5 ? 1300 : 1900, W.count % 5 ? 1300 : 1900, W.count % 5 ? 60 : 140, W_TRI, 220);
            break;
        case WO_EV_END:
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
    static const float L[7][4] = {{0, 0, 1, 0}, {1, 0, 1, 1}, {1, 1, 1, 2}, {0, 2, 1, 2}, {0, 1, 0, 2}, {0, 0, 0, 1}, {0, 1, 1, 1}};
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

static void draw_home(void)
{
    const int c = gfx_w / 2;
    char b[40], t[12];
    dial(0, 0);
    line(c - 142, &MF_N28, "FITNESS", C_TEXT);
    tfd_disc(c, c - 10, 86, C_SET, 256);
    line(c + 2, &MF_N34, "GO", C_BG);
    mmss(t, sizeof t, s_rest);
    snprintf(b, sizeof b, "REST %s", t);
    tfd_rrect(c - 88, c + 100, 176, 52, 26, C_TRACK, 256);
    line(c + 134, &MF_N24, b, C_REST);
    line(c + 180, &MF_N16, audio_muted() ? "THE SOUND IS OFF" : "THEN POCKET IT", audio_muted() ? C_STOP : C_DIM);
}

static void draw_run(void)
{
    const int c = gfx_w / 2;
    char b[48], t[12];
    if (W.state == WO_REST) {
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
            line(c - 24, &MF_N28, "START WHEN", C_TEXT);
            line(c + 14, &MF_N28, "YOU ARE READY", C_TEXT);
            line(c + 58, &MF_N20, "IT COUNTS FROM REP 3", C_DIM);
        }
    }
    if (s_now < s_open) {
        const bool fix = W.state == WO_REST;
        if (fix) {
            tfd_disc(c - 124, c + 112, 34, C_TRACK, 256);
            tfd_disc(c + 124, c + 112, 34, C_TRACK, 256);
            tfd_line(c - 136, c + 112, c - 112, c + 112, 5, C_TEXT, 256);
            tfd_line(c + 112, c + 112, c + 136, c + 112, 5, C_TEXT, 256);
            tfd_line(c + 124, c + 100, c + 124, c + 124, 5, C_TEXT, 256);
        }
        tfd_rrect(c - 74, c + 84, 148, 58, 29, C_STOP, 256);
        line(c + 122, &MF_N24, "FINISH", C_BG);
        return;
    }
    const float hold = s_down ? (float)(s_now - s_down) / HOLD_MS : 0;
    if (hold > 0.2f) {
        tfd_rrect(c - 74, c + 106, 148, 8, 4, C_TRACK, 256);
        tfd_rrect(c - 74, c + 106, 8 + (int)(140 * (hold > 1 ? 1 : hold)), 8, 4, C_TEXT, 256);
    } else {
        line(c + 114, &MF_N16, "HOLD FOR THE BUTTONS", C_DIM);
    }
    mmss(t, sizeof t, (int)((s_now - s_begin) / 1000));
    line(c + 166, &MF_N20, t, C_DIM);
}

static void draw_done(void)
{
    const int c = gfx_w / 2;
    char b[64], t[12];
    dial(1, C_SET);
    line(c - 142, &MF_N24, "DONE", C_SET);
    snprintf(b, sizeof b, "%d", total());
    big(b, c, c - 116, 84, C_TEXT);
    mmss(t, sizeof t, (int)((s_end - s_begin) / 1000));
    snprintf(b, sizeof b, "REPS IN %d SETS, %s", W.sets, t);
    line(c + 8, &MF_N20, b, C_DIM);
    int y = c + 48, k = W.sets > 24 ? W.sets - 24 : 0;  // the sets, eight in a line
    for (; k < W.sets; y += 34) {
        int n = 0;
        for (int i = 0; i < 8 && k < W.sets; i++, k++) {
            n += snprintf(b + n, sizeof b - (size_t)n, "%s%d", i ? "  " : "", W.set[k].reps);
        }
        line(y, &MF_N24, b, C_TEXT);
    }
    line(c + 176, &MF_N16, "TAP TO CLOSE", C_DIM);
}

static void render(int64_t now)
{
    (void)now;
    tfd_screen();
    tfd_noclip();
    gfx_fill(C_BG);
    s_page == PG_HOME ? draw_home() : s_page == PG_RUN ? draw_run() : draw_done();
}

// ---------------------------------------------------------------- the app
static bool near_to(const input_event_t *ev, int x, int y, int rx, int ry)
{
    return abs(ev->x - x) <= rx && abs(ev->y - y) <= ry;
}

static void input(const input_event_t *ev)
{
    const int c = gfx_w / 2;
    if (s_page == PG_RUN) {
        if (ev->kind == IN_DOWN) {
            s_down = s_now ? s_now : 1;
        } else if (ev->kind == IN_UP) {
            s_down = 0;
        } else if (ev->kind == IN_TAP && s_now < s_open) {
            if (near_to(ev, c, c + 113, 74, 34)) {
                stop();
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
    } else if (near_to(ev, c, c - 10, 92, 92)) {
        go();
    } else if (near_to(ev, c, c + 126, 96, 32)) {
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
};
