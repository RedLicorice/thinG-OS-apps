// ORB RADAR: a real treasure hunt. Hide up to 7 small Bluetooth LE beacons (the "orbs": an ESP32-C3, a BLE tag or a
// phone app that advertises the name ORB-1 .. ORB-7), then find them with the board. The radar shows each orb that it
// hears as a ring at its distance (from the signal: the direction is not known, walk where the ring gets smaller) and
// beeps faster as the nearest orb comes closer. An orb counts as found when the board is next to it.
// DEMO: 7 orbs in a field of 120 m, with their direction on a sweep radar; tilt the board to walk.
// TRACKERS: the item trackers nearby (AirTag, Tile, SmartTag, the Google network) with their distance and, after a
// short walk, their place, on a radar that turns as the walker turns; a check for a tracker hidden on a person or in
// a car (orb_trkui.c, orb_trk.c).
//
// The settings panel: MODE (LIVE / DEMO / TRACKERS), SOUND, NEW HUNT. A tap on the radar changes the range (15, 30,
// 60 m; TRACKERS: 5, 10, 20 m).
// The beacons: apps/orbradar/README.md.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "tfn/app.h"
#include "tfn/audio.h"
#include "tfn/ble_scan.h"
#include "tfn/gfx.h"
#include "tfn/haptic.h"
#include "tfn/imu.h"
#include "tfn/input.h"
#include "tfn/kfont.h"
#include "tfn/settings.h"
#include "tfn/sysui.h"
#include "tfn/uikit.h"
#include "tfdraw/tfdraw.h"
#include "orb_trk.h"

#define ORBS    7
#define TAU     6.2831853f
#define PREFIX  "ORB-"
#define WORLD   120.0f  // DEMO: the side of the field (m)
#define PICK_M  2.5f    // DEMO: the distance of a pick up (m)
#define WALK_MS 9.0f    // DEMO: the top walk speed (m/s)
#define FOUND_M 0.8f    // LIVE: an orb this near for FOUND_T ms is found
#define FOUND_T 1200
#define LOST_MS 6000    // LIVE: an orb that is not heard for this time is off the radar
#define RSSI_1M -59.0f  // LIVE: the signal of a beacon at 1 m (dBm) and the path loss exponent
#define PATH_N  2.4f

// the colours
#define C_BG    rgb(3, 16, 18)
#define C_GRID  rgb(40, 200, 170)
#define C_TEXT  rgb(120, 240, 210)
#define C_ORB   rgb(255, 160, 40)
#define C_ORB_D rgb(90, 30, 0)
#define C_DIM   rgb(110, 140, 135)

enum {
    M_LIVE,
    M_DEMO,
    M_TRACK,
    M_N
};
static const float RANGES[] = {15, 30, 60};

typedef struct {
    float x, y;      // DEMO: the place in the field (m)
    float rssi;      // LIVE: the smoothed signal (dBm)
    float est;       // the distance now (m): the real one (DEMO) or the estimate (LIVE)
    int64_t seen;    // LIVE: the time of the last packet (ms), 0 = never
    int64_t near_t;  // LIVE: since when the orb is within FOUND_M (0 = not near)
    bool got;
} orb_t;

static orb_t s_orb[ORBS];
static int s_mode, s_range = 1;
static bool s_sound = true;
static bool s_scan_ok;
static float s_px, s_py;  // DEMO: the walker (m)
static int64_t s_now, s_last, s_beep_t, s_toast_t;
static char s_toast[32];
static uint16_t *s_bg;  // the still part of the radar (PSRAM), drawn once
static int s_bg_w, s_bg_h;
static uint32_t s_seed;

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
    return (float)(gfx_w < gfx_h ? gfx_w : gfx_h) / 2 - 6;
}
static float rnd(void)
{
    s_seed = s_seed * 1664525u + 1013904223u;
    return (float)(s_seed >> 8) / 16777216.0f;
}
static int found_count(void)
{
    int n = 0;
    for (int i = 0; i < ORBS; i++) {
        n += s_orb[i].got;
    }
    return n;
}

// ---------------------------------------------------------------- the saves (the found orbs of the LIVE hunt)
static void save_found(void)
{
    uint32_t m = 0;
    for (int i = 0; i < ORBS; i++) {
        m |= (uint32_t)s_orb[i].got << i;
    }
    store_set("orbradar_got", m);
}

// a new hunt: DEMO a new field, LIVE all orbs not found
static void new_hunt(void)
{
    memset(s_orb, 0, sizeof s_orb);
    s_px = s_py = WORLD / 2;
    if (s_mode == M_DEMO) {
        s_seed ^= (uint32_t)esp_timer_get_time();
        for (int i = 0, guard = 0; i < ORBS && guard < 4000; guard++) {
            const float x = 8 + rnd() * (WORLD - 16), y = 8 + rnd() * (WORLD - 16);
            bool ok = hypotf(x - s_px, y - s_py) >= 14;
            for (int j = 0; j < i && ok; j++) {
                ok = hypotf(s_orb[j].x - x, s_orb[j].y - y) >= 14;
            }
            if (ok) {
                s_orb[i].x = x;
                s_orb[i].y = y;
                i++;
            }
        }
        imu_set_level();
    } else {
        save_found();
    }
}

static void found(int i)
{
    s_orb[i].got = true;
    if (found_count() == ORBS) {
        snprintf(s_toast, sizeof s_toast, "ALL %d FOUND!", ORBS);
    } else {
        snprintf(s_toast, sizeof s_toast, "ORB %d FOUND", i + 1);
    }
    s_toast_t = s_now;
    haptic_pulse(60, 200);
    if (s_sound) {
        sfx_tone(660, 1320, 160, W_SINE, 160);
    }
    if (s_mode == M_LIVE) {
        save_found();
    }
}

// ---------------------------------------------------------------- the settings panel
enum {
    PI_MODE,
    PI_SOUND,
    PI_NEW,
};
static const char *const MODE_VALS[] = {"LIVE", "LIVE", "DEMO", "DEMO", "TRACKERS", "TRACKERS"};
static const char *const SOUND_VALS[] = {"ON", "ON", "OFF", "OFF"};
static const pitem_t ITEMS[] = {
        {PI_PICK, PI_MODE, M_N, 0, {"MODE", "MODE"}, MODE_VALS, NULL},
        {PI_PICK, PI_SOUND, 2, 0, {"SOUND", "SOUND"}, SOUND_VALS, NULL},
        {PI_ACT2, PI_NEW, 0, 0, {"NEW HUNT", "NEW HUNT"}, NULL, NULL},
};
static void start_mode(void);
static int item_get(int id)
{
    return id == PI_MODE ? s_mode : id == PI_SOUND ? !s_sound : 0;
}
static void item_set(int id, int v)
{
    if (id == PI_MODE && v != s_mode) {
        s_mode = v;
        store_set("orbradar_mode", (uint32_t)s_mode);
        start_mode();
    } else if (id == PI_SOUND) {
        s_sound = !v;
        store_set("orbradar_snd", s_sound);
    } else if (id == PI_NEW) {
        new_hunt();
    }
}
static void resume(void)
{
    if (s_mode == M_DEMO) {
        imu_set_level();  // (the walk takes the zero of the hand again)
    }
}
static bool item_shown(int id)
{
    return id != PI_NEW || s_mode != M_TRACK;  // (no hunt in TRACKERS)
}
static const pitems_t PANEL = {ITEMS, 3, item_shown, item_get, item_set, NULL, resume};

// ---------------------------------------------------------------- the mode
static void start_mode(void)
{
    memset(s_orb, 0, sizeof s_orb);
    if (s_mode == M_TRACK) {
        s_scan_ok = trk_start();
        return;
    }
    trk_stop();
    if (s_mode == M_LIVE) {
        const uint32_t m = store_get("orbradar_got", 0);
        for (int i = 0; i < ORBS; i++) {
            s_orb[i].got = (m >> i) & 1;
        }
        s_scan_ok = ble_scan_start(PREFIX);
    } else {
        ble_scan_stop();
        s_scan_ok = false;
        new_hunt();
    }
}

static void enter(int64_t now)
{
    s_now = s_last = now;
    s_beep_t = s_toast_t = 0;
    s_toast[0] = 0;
    s_seed = (uint32_t)esp_timer_get_time() | 1;
    s_mode = (int)store_get("orbradar_mode", M_DEMO);
    s_mode = s_mode >= 0 && s_mode < M_N ? s_mode : M_DEMO;
    s_sound = store_get("orbradar_snd", 1) != 0;
    s_range = (int)(store_get("orbradar_rng", 1) % 3);
    s_bg = NULL;
    s_bg_w = s_bg_h = 0;
    start_mode();
    sysui_panel_items(&PANEL);
}

static void leave(void)
{
    ble_scan_stop();  // (first: the end of the raw reports then does not start the scan again in its active mode)
    trk_stop();
    heap_caps_free(s_bg);  // (the system frees it too: no use of it after the close)
    s_bg = NULL;
}

static void input(const input_event_t *ev)
{
    if (ev->kind == IN_TAP) {
        s_range = (s_range + 1) % 3;
        store_set("orbradar_rng", (uint32_t)s_range);
        if (s_sound) {
            sfx_tone(900, 900, 25, W_SINE, 90);
        }
    }
}

// ---------------------------------------------------------------- the logic
static void update_live(void)
{
    ble_seen_t seen[BLE_SCAN_MAX];
    const int n = ble_scan_get(seen, BLE_SCAN_MAX);
    for (int k = 0; k < n; k++) {
        const char *num = seen[k].name + strlen(PREFIX);
        if (strncmp(seen[k].name, PREFIX, strlen(PREFIX)) || num[0] < '1' || num[0] > '0' + ORBS || num[1]) {
            continue;
        }
        orb_t *o = &s_orb[num[0] - '1'];
        if (seen[k].seen_ms == o->seen) {
            continue;  // (no new packet)
        }
        // a smooth signal: the RSSI of one packet jumps by 5-10 dB
        o->rssi = o->seen ? o->rssi * 0.75f + seen[k].rssi * 0.25f : seen[k].rssi;
        o->seen = seen[k].seen_ms;
        o->est = powf(10.0f, (RSSI_1M - o->rssi) / (10.0f * PATH_N));
    }
    const int64_t t = esp_timer_get_time() / 1000;
    for (int i = 0; i < ORBS; i++) {
        orb_t *o = &s_orb[i];
        if (o->got || !o->seen || t - o->seen > LOST_MS) {
            o->near_t = 0;
            continue;
        }
        if (o->est > FOUND_M) {
            o->near_t = 0;
        } else if (!o->near_t) {
            o->near_t = s_now;
        } else if (s_now - o->near_t >= FOUND_T) {
            found(i);
        }
    }
}

static void update_demo(float dt)
{
    float tx, ty;
    imu_tilt_logical(&tx, &ty);
    const float m = hypotf(tx, ty);
    if (m > 0.06f) {
        const float v = fminf((m - 0.06f) * 30.0f, WALK_MS);
        s_px = fminf(fmaxf(s_px + tx / m * v * dt, 0), WORLD);
        s_py = fminf(fmaxf(s_py + ty / m * v * dt, 0), WORLD);
    }
    for (int i = 0; i < ORBS; i++) {
        orb_t *o = &s_orb[i];
        o->est = hypotf(o->x - s_px, o->y - s_py);
        if (!o->got && o->est <= PICK_M) {
            found(i);
        }
    }
}

// the nearest orb on the radar: its index, or -1
static int nearest(void)
{
    const int64_t t = esp_timer_get_time() / 1000;
    int best = -1;
    for (int i = 0; i < ORBS; i++) {
        const orb_t *o = &s_orb[i];
        const bool on = s_mode == M_DEMO || (o->seen && t - o->seen <= LOST_MS);
        if (!o->got && on && (best < 0 || o->est < s_orb[best].est)) {
            best = i;
        }
    }
    return best;
}

static void update(int64_t now)
{
    const float dt = fminf((float)(now - s_last) / 1000.0f, 0.05f);
    s_last = s_now = now;
    if (s_mode == M_TRACK) {
        if (trk_update() && s_sound) {  // (a short alert for a new tracker that is away from its owner)
            haptic_pulse(80, 200);
            sfx_tone(1400, 900, 140, W_SINE, 150);
        }
        return;
    }
    if (s_mode == M_LIVE) {
        update_live();
    } else {
        update_demo(dt);
    }
    // the beep: faster as the nearest orb comes closer
    const int b = nearest();
    if (s_sound && b >= 0) {
        const float range = RANGES[s_range];
        const float gap = 120 + fminf(s_orb[b].est / range, 1.0f) * 1480;
        if (now - s_beep_t > (int64_t)gap) {
            s_beep_t = now;
            sfx_tone(1040, 1040, 60, W_SINE, 110);
        }
    }
}

// ---------------------------------------------------------------- the drawing
// the still part: the field, the grid, the range rings, the ticks of the rim
static void draw_bg(void)
{
    const float x0 = (float)cx(), y0 = (float)cy(), R = radius();
    tfd_target(s_bg, gfx_w, gfx_h);
    tfd_noclip();
    for (int i = 0; i < gfx_w * gfx_h; i++) {
        s_bg[i] = rgb(0, 0, 0);
    }
    tfd_disc(x0, y0, R, C_BG, 256);
    for (int i = 10; i >= 1; i--) {  // (a soft light in the middle)
        tfd_disc(x0, y0, R * i / 10.0f, rgb(10, 60, 55), 10);
    }
    const float step = R / 6;
    for (int i = -5; i <= 5; i++) {  // the grid: each line is a chord of the circle
        const float d = i * step, h = sqrtf(R * R - d * d);
        tfd_line(x0 + d, y0 - h, x0 + d, y0 + h, 1.0f, C_GRID, 26);
        tfd_line(x0 - h, y0 + d, x0 + h, y0 + d, 1.0f, C_GRID, 26);
    }
    for (int i = 1; i <= 4; i++) {
        tfd_ring(x0, y0, R * i / 4, 1.4f, C_GRID, 110);
    }
    tfd_line(x0 - R, y0, x0 + R, y0, 1.2f, C_GRID, 90);
    tfd_line(x0, y0 - R, x0, y0 + R, 1.2f, C_GRID, 90);
    for (int i = 0; i < 72; i++) {
        const float a = i * TAU / 72, l = i % 6 ? 5 : 11;
        tfd_line(x0 + fsin(a) * (R - l), y0 - fcos(a) * (R - l), x0 + fsin(a) * R, y0 - fcos(a) * R, 1.4f, C_GRID, 170);
    }
    tfd_ring(x0, y0, R, 2.0f, C_GRID, 200);
    tfd_screen();
}

static void blip(float x, float y, int n, int a, float r)
{
    tfd_glow(x, y, r * 2.4f, C_ORB, a / 3);
    tfd_disc(x, y, r, C_ORB, a);
    tfd_disc(x - r * 0.3f, y - r * 0.3f, r * 0.4f, rgb(255, 225, 150), a / 2);
    if (r >= 9) {
        char t[4];
        snprintf(t, sizeof t, "%d", n);
        tfd_text_c(&KF_LABEL, (int)x, (int)(y + KF_LABEL.asc * 0.4f), t, C_ORB_D, (int)(r * 2));
    }
}

static void render(int64_t now)
{
    if (s_mode == M_TRACK) {
        trk_render(s_range);
        return;
    }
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
    const float x0 = (float)cx(), y0 = (float)cy(), R = radius(), range = RANGES[s_range];
    const float t = (float)now / 1000.0f;
    char line[40];

    if (s_mode == M_DEMO) {
        // the sweep: a bright line and its fading trail
        const float sw = fmodf(t / 2.6f, 1.0f) * TAU;
        for (int i = 18; i >= 0; i--) {
            const float a = sw - i * 0.06f;
            tfd_line(x0, y0, x0 + fsin(a) * R, y0 - fcos(a) * R, i ? 4.0f : 2.0f, C_GRID, i ? (18 - i) * 5 : 240);
        }
        for (int i = 0; i < ORBS; i++) {
            const orb_t *o = &s_orb[i];
            if (o->got) {
                continue;
            }
            float rr = o->est / range * R;
            const bool edge = rr > R - 12;
            rr = edge ? R - 12 : rr;
            const float ang = atan2f(o->x - s_px, -(o->y - s_py));  // (0 = up, clockwise)
            const float x = x0 + fsin(ang) * rr, y = y0 - fcos(ang) * rr;
            const float lag = fmodf(sw - ang + 2 * TAU, TAU) / TAU;  // (0 just after the sweep)
            const int a = (int)((edge ? 0.55f : 1.0f) * (60 + 196 * (1 - lag) * (1 - lag)));
            blip(x, y, i + 1, a, edge ? 6 : 10);
        }
    } else {
        // the pulse: a ring that goes out from the middle; each orb is a dashed ring at its distance
        const float ph = fmodf(t / 1.8f, 1.0f);
        tfd_ring(x0, y0, R * ph, 2.0f, C_GRID, (int)(160 * (1 - ph)));
        const int64_t tm = esp_timer_get_time() / 1000;
        for (int i = 0; i < ORBS; i++) {
            const orb_t *o = &s_orb[i];
            if (o->got || !o->seen || tm - o->seen > LOST_MS) {
                continue;
            }
            const float rr = fminf(o->est / range * R, R - 12);
            const int a = (int)(150 + 90 * fsin(t * 4 + i));
            orb_dash_ring(x0, y0, rr, 24, C_ORB, a);
            const float ang = i * TAU / ORBS;  // (no direction: a fixed place on the ring for each orb)
            blip(x0 + fsin(ang) * rr, y0 - fcos(ang) * rr, i + 1, 255, 9);
        }
    }
    // the walker in the middle
    tfd_disc(x0, y0, 4, rgb(255, 255, 255), 255);
    tfd_ring(x0, y0, 9, 1.0f, rgb(255, 255, 255), 130);

    // the texts
    for (int i = 1; i <= 3; i++) {  // (on the up-right diagonal: clear of the texts in the middle)
        snprintf(line, sizeof line, "%dm", (int)(range * i / 4));
        const float d = R * i / 4 * 0.7071f;
        tfd_text_l(&KF_LABEL, (int)(x0 + d) + 4, (int)(y0 - d) - 4, line, C_TEXT, 60);
    }
    tfd_text_c(&KF_LABEL, (int)x0, (int)(y0 - R + 30), "N", C_TEXT, 30);
    tfd_text_c(&KF_NAME, (int)x0, (int)(y0 - R * 0.70f), "ORB RADAR", C_TEXT, (int)R);
    tfd_text_c(&KF_LABEL, (int)x0, (int)(y0 - R * 0.70f) + 22, s_mode == M_LIVE ? "LIVE" : "DEMO  -  TILT TO WALK",
               C_DIM, (int)R);
    const int b = nearest();
    const char *msg = NULL;
    if (s_toast[0] && now - s_toast_t < 1800) {
        msg = s_toast;
    } else if (found_count() == ORBS) {
        msg = "ALL ORBS FOUND";
    } else if (s_mode == M_LIVE && !s_scan_ok) {
        msg = "BLUETOOTH BUSY";
    } else if (b < 0) {
        msg = "SEARCHING...";
    }
    if (msg) {
        tfd_text_c(&KF_NAME, (int)x0, (int)(y0 + R * 0.62f), msg, msg == s_toast ? C_ORB : C_DIM, (int)(R * 1.4f));
    } else {
        snprintf(line, sizeof line, "ORB %d   %s%.1f m", b + 1, s_mode == M_LIVE ? "~" : "", (double)s_orb[b].est);
        tfd_text_c(&KF_NAME, (int)x0, (int)(y0 + R * 0.62f), line, C_ORB, (int)(R * 1.4f));
    }
    // the found orbs: 7 dots
    for (int i = 0; i < ORBS; i++) {
        const float x = x0 + (i - 3) * 20.0f, y = y0 + R * 0.80f;
        if (s_orb[i].got) {
            tfd_disc(x, y, 6, C_ORB, 255);
        } else {
            tfd_ring(x, y, 6, 1.4f, C_DIM, 200);
        }
    }
}

static bool keep_on(void)
{
    return true;  // (a hunt: the screen stays on)
}

// the menu icon: a radar with a sweep and two orbs
static void icon(int x, int y, int s)
{
    gfx_fill_rect(x, y, s, s, rgb(3, 16, 18));
    const int c = s / 2;
    gfx_ring(x + c, y + c, s * 45 / 100, s * 42 / 100, rgb(40, 200, 170));
    gfx_ring(x + c, y + c, s * 28 / 100, s * 26 / 100, rgb(30, 140, 120));
    const float a = icon_time() * 2.4f;
    for (int i = 0; i < s * 42 / 100; i++) {
        gfx_fill_rect(x + c + (int)(fsin(a) * i), y + c - (int)(fcos(a) * i), 2, 2, rgb(120, 240, 210));
    }
    gfx_fill_circle(x + c + s / 5, y + c - s / 6, s / 14, rgb(255, 160, 40));
    gfx_fill_circle(x + c - s / 4, y + c + s / 8, s / 18, rgb(255, 160, 40));
    gfx_fill_circle(x + c, y + c, s / 30 + 1, rgb(255, 255, 255));
}

const app_t app_orbradar = {
        .name = "ORB RADAR",
        .landscape = true,
        .round_fit = true,
        .round = APP_ROUND_HI,  // (the round panel: the radar fills the circle)
        .enter = enter,
        .leave = leave,
        .input = input,
        .update = update,
        .render = render,
        .draw_icon = icon,
        .keep_on = keep_on,
};
