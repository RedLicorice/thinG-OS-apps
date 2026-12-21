// ORB RADAR, the mode TRACKERS: the item trackers nearby (AirTag and the Find My network, Tile, SmartTag, the Google
// network) on a radar that turns with the user (heading up), with no GPS and no phone: a check for a tracker hidden on
// a person or in a car. The raw Bluetooth reports come as events (ble_scan_on_adv, on the app task before update());
// the walk comes from the IMU (the pedometer and the gyro); orb_trk.c places each tracker. The look: AMOLED NERO (the
// theme roles: black, thin grey rings, gold for the user, red for a tracker that is away from its owner).
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "tfn/app.h"
#include "tfn/audio.h"
#include "tfn/ble_scan.h"
#include "tfn/gfx.h"
#include "tfn/haptic.h"
#include "tfn/imu.h"
#include "tfn/kfont.h"
#include "tfn/theme.h"
#include "tfdraw/tfdraw.h"
#include "trktag/trktag.h"
#include "orb_trk.h"

#define TAU      6.2831853f
#define STEP_M   0.7f  // the length of a step
#define TRAIL    96    // the path points on the screen
#define TRAIL_M  0.35f
#define FIT_ROWS 12  // the rows of the grid of the fit in each frame (about 5 ms on the board)
#define C_BG     theme_role(THEME_R_BG)
#define C_LINE   theme_role(THEME_R_STROKE)
#define C_TEXT   theme_role(THEME_R_TEXT)
#define C_TEXT2  theme_role(THEME_R_TEXT_2)
#define C_GOLD   theme_role(THEME_R_GOLD)
#define C_AWAY   theme_role(THEME_R_BAD)
#define C_UNSURE theme_role(THEME_R_WARN)

static const float TRK_RANGES[] = {5, 10, 20};

static ot_world_t s_w;  // (PSRAM in a built-in build: main/apps.json "psram")
static float s_trail[TRAIL][2];
static int s_trail_n, s_trail_head;
static float s_g[3];  // the gyro sums of the last frame
static uint32_t s_steps;
static int64_t s_last_ms, s_step_ms;  // the last frame, the last step
static ot_bias_t s_bias;
static uint32_t s_reports;  // the reports of trackers since the start
static bool s_ok;
static bool s_new_away;  // a tracker away from its owner showed up (the update beeps)
static uint16_t *s_bg;
static int s_bg_w, s_bg_h;

// a raw report (the app task, before update)
static void on_adv(const ble_adv_t *a)
{
    const trk_tag_t t = trk_classify(a->data, a->len);
    if (!t.kind) {
        return;
    }
    const int n = s_w.n;
    const int i = ot_heard(&s_w, a->addr, t.kind, t.near, t.away, a->rssi, a->t_ms);
    s_new_away |= s_w.n > n && i >= 0 && s_w.t[i].away;
    s_reports++;
}

bool trk_start(void)
{
    ot_reset(&s_w, STEP_M);
    s_trail_n = s_trail_head = 0;
    s_reports = 0;
    s_new_away = false;
    imu_gyro_sum(s_g);
    s_steps = imu_steps();
    s_last_ms = s_step_ms = esp_timer_get_time() / 1000;
    s_ok = ble_scan_on_adv(on_adv) && ble_scan_start(NULL);  // (the callback first: the scan starts passive)
    if (!s_ok) {
        ble_scan_on_adv(NULL);
    }
    return s_ok;
}

void trk_stop(void)
{
    ble_scan_on_adv(NULL);
    heap_caps_free(s_bg);
    s_bg = NULL;
}

void orb_dash_ring(float x, float y, float r, int n, uint16_t c, int a)
{
    // (short lines, not tfd_arc: an arc reads each pixel of the square round the whole ring, a dash only its own)
    for (int k = 0; k < n; k++) {
        const float a0 = k * TAU / n, a1 = a0 + TAU / (2 * n);
        tfd_line(x + fsin(a0) * r, y - fcos(a0) * r, x + fsin(a1) * r, y - fcos(a1) * r, 2.0f, c, a);
    }
}

static void trail_add(void)
{
    const float *last = s_trail_n ? s_trail[s_trail_head] : NULL;
    if (last && hypotf(last[0] - s_w.x, last[1] - s_w.y) < TRAIL_M) {
        return;
    }
    s_trail_head = s_trail_n ? (s_trail_head + 1) % TRAIL : 0;
    s_trail_n += s_trail_n < TRAIL;
    s_trail[s_trail_head][0] = s_w.x;
    s_trail[s_trail_head][1] = s_w.y;
}

// the walk (each frame) and one fit; true when a new tracker away from its owner showed up
bool trk_update(void)
{
    const int64_t now = esp_timer_get_time() / 1000;
    float g[3], gv[3], dg[3];
    imu_gyro_sum(g);
    imu_gravity_phys(&gv[0], &gv[1], &gv[2]);
    for (int i = 0; i < 3; i++) {
        dg[i] = g[i] - s_g[i];
        s_g[i] = g[i];
    }
    const uint32_t st = imu_steps();
    if (st != s_steps) {
        s_step_ms = now;
    }
    // still: no step for 2 s and no shake (a board on a table, a user who stands); its turn rate is the bias
    const bool still = now - s_step_ms > 2000 && imu_shake() < 0.03f;
    ot_turn(&s_w, ot_unbias(&s_bias, ot_yaw(dg, gv), (float)(now - s_last_ms) / 1000.0f, still));
    s_last_ms = now;
    ot_step(&s_w, (int)(st - s_steps));
    s_steps = st;
    trail_add();
    ot_tick(&s_w, now);
    ot_fit_next(&s_w, FIT_ROWS);
    const bool beep = s_new_away;
    s_new_away = false;
    return beep;
}

// ---------------------------------------------------------------- the drawing
static int cx(void)
{
    return gfx_w / 2;
}
static int cy(void)
{
    return gfx_h / 2;
}
static float radius(void)
{
    return (float)(gfx_w < gfx_h ? gfx_w : gfx_h) / 2 - 4;
}

// the still part: black, the range rings, the ticks of the rim (all round: a turn of the radar does not change them)
static void draw_bg(void)
{
    const float x0 = (float)cx(), y0 = (float)cy(), R = radius();
    tfd_target(s_bg, gfx_w, gfx_h);
    tfd_noclip();
    for (int i = 0; i < gfx_w * gfx_h; i++) {
        s_bg[i] = C_BG;
    }
    for (int i = 1; i <= 3; i++) {
        tfd_ring(x0, y0, R * i / 4, 1.0f, C_LINE, 150);
    }
    for (int i = 0; i < 72; i++) {
        const float a = i * TAU / 72;
        tfd_line(x0 + fsin(a) * (R - 7), y0 - fcos(a) * (R - 7), x0 + fsin(a) * R, y0 - fcos(a) * R, 1.0f, C_LINE,
                 i % 2 ? 90 : 170);
    }
    tfd_ring(x0, y0, R, 1.4f, C_LINE, 200);
    tfd_screen();
}

// a place of the world (m) on the screen: heading up, the user in the middle
static void to_screen(float x, float y, float scale, float *sx, float *sy)
{
    const float dx = x - s_w.x, dy = y - s_w.y;
    const float c = cosf(s_w.head), s = sinf(s_w.head);
    const float rx = dx * c - dy * s, ry = dx * s + dy * c;  // (turned by -head: the heading goes up)
    *sx = cx() + rx * scale;
    *sy = cy() - ry * scale;
}

static uint16_t tag_col(const ot_tag_t *t)
{
    return t->near ? C_TEXT2 : t->away ? C_AWAY : C_UNSURE;
}

static void draw_tag(int i, float scale, float R, int64_t tm)
{
    const ot_tag_t *t = &s_w.t[i];
    const float x0 = (float)cx(), y0 = (float)cy();
    const int64_t age = tm - t->last_ms;
    const float fade = age < OT_STALE ? 1.0f : fmaxf(0.25f, 1.0f - (float)(age - OT_STALE) / (OT_DROP - OT_STALE));
    const uint16_t c = tag_col(t);
    char lbl[32];
    snprintf(lbl, sizeof lbl, "%s %.1fm", trk_name(t->kind), (double)t->dist);
    float lx, ly;
    if (t->fix) {
        to_screen(t->fx, t->fy, scale, &lx, &ly);
        const float dx = lx - x0, dy = ly - y0, d = sqrtf(dx * dx + dy * dy);
        if (d > R - 14) {  // (out of the range: on the rim, in its direction)
            lx = x0 + dx / d * (R - 14);
            ly = y0 + dy / d * (R - 14);
        }
        const float blob = fminf(fmaxf(t->doubt * scale, 8), R * 0.5f);
        tfd_glow(lx, ly, blob, c, (int)(110 * fade));
        tfd_disc(lx, ly, 6, c, (int)(255 * fade));
        tfd_ring(lx, ly, 10, 1.2f, c, (int)(160 * fade));
    } else {
        const float rr = fminf(t->dist * scale, R - 14);
        orb_dash_ring(x0, y0, rr, 36, c, (int)(200 * fade));  // (the distance only)
        const float a = -0.6f + i * 2.4f;  // (a place on its ring for each label, the golden angle apart; the first one
                                           // up left, off the range labels)
        lx = x0 + fsin(a) * rr;
        ly = y0 - fcos(a) * rr;
        tfd_disc(lx, ly, 4, c, (int)(255 * fade));
    }
    const kfont_t *f = theme_kf(&KF_LABEL);
    const int up = ly > y0 + R * 0.6f ? -12 : 22;  // (near the bottom edge: the label above the dot)
    tfd_text_c(f, (int)lx, (int)ly + up, lbl, fade < 1 ? C_TEXT2 : C_TEXT, (int)(R * 0.7f));
}

void trk_render(int range_i)
{
    if (!s_bg || s_bg_w != gfx_w || s_bg_h != gfx_h) {
        heap_caps_free(s_bg);
        s_bg = heap_caps_malloc((size_t)gfx_w * gfx_h * 2, MALLOC_CAP_SPIRAM);
        s_bg_w = gfx_w;
        s_bg_h = gfx_h;
        if (s_bg) {
            draw_bg();
        }
    }
    tfd_screen();
    tfd_noclip();
    if (s_bg) {
        memcpy(g_fb, s_bg, (size_t)gfx_w * gfx_h * 2);
    } else {
        gfx_fill(C_BG);
    }
    const float x0 = (float)cx(), y0 = (float)cy(), R = radius();
    const float range = TRK_RANGES[range_i % 3], scale = R / range;
    const int64_t tm = esp_timer_get_time() / 1000;
    // the facing of the start: a small mark on the rim (it turns as the user turns)
    const float sa = -s_w.head;
    tfd_line(x0 + fsin(sa) * (R - 16), y0 - fcos(sa) * (R - 16), x0 + fsin(sa) * (R - 2), y0 - fcos(sa) * (R - 2),
             2.0f, C_GOLD, 140);
    // the walk: the trail of the user
    for (int k = 0; k < s_trail_n; k++) {
        const float *p = s_trail[(s_trail_head - k + TRAIL) % TRAIL];
        float sx, sy;
        to_screen(p[0], p[1], scale, &sx, &sy);
        if ((sx - x0) * (sx - x0) + (sy - y0) * (sy - y0) < (R - 10) * (R - 10)) {
            tfd_disc(sx, sy, 1.6f, C_GOLD, 150 - k);
        }
    }
    for (int i = 0; i < s_w.n; i++) {
        draw_tag(i, scale, R, tm);
    }
    // the user: a gold arrow up (the heading)
    tfd_line(x0, y0 + 7, x0, y0 - 12, 3.0f, C_GOLD, 255);
    tfd_line(x0 - 7, y0 - 5, x0, y0 - 13, 3.0f, C_GOLD, 255);
    tfd_line(x0 + 7, y0 - 5, x0, y0 - 13, 3.0f, C_GOLD, 255);
    // the texts: the title, the ranges, the state
    char line[48];
    const kfont_t *lf = theme_kf(&KF_LABEL), *nf = theme_kf(&KF_NAME);
    tfd_text_c(nf, (int)x0, (int)(y0 - R * 0.70f), "TRACKERS", C_TEXT, (int)R);
    for (int i = 1; i <= 3; i++) {
        snprintf(line, sizeof line, "%dm", (int)(range * i / 4 + 0.5f));
        const float d = R * i / 4 * 0.7071f;
        tfd_text_l(lf, (int)(x0 + d) + 4, (int)(y0 - d) - 4, line, C_TEXT2, 60);
    }
    int away = 0, rings = 0;
    for (int i = 0; i < s_w.n; i++) {
        away += s_w.t[i].away;
        rings += !s_w.t[i].fix;
    }
    const char *hint = !s_ok ? "BLUETOOTH BUSY" : !s_w.n ? "LISTENING..." : rings ? "WALK A LOOP TO PLACE THEM" : NULL;
    if (s_w.n) {
        snprintf(line, sizeof line, "%d TRACKER%s", s_w.n, s_w.n == 1 ? "" : "S");
        if (away) {
            snprintf(line + strlen(line), sizeof line - strlen(line), "  %d AWAY FROM OWNER", away);
        }
        tfd_text_c(lf, (int)x0, (int)(y0 + R * 0.62f), line, away ? C_AWAY : C_TEXT, (int)(R * 1.3f));
    }
    if (hint) {
        tfd_text_c(lf, (int)x0, (int)(y0 + R * 0.62f) + (s_w.n ? 22 : 0), hint, C_TEXT2, (int)(R * 1.2f));
    }
}
