// ORB RADAR, the radios, the walk and the world (see orb_rad.h). Each source comes as an event, never by a poll: the
// raw Bluetooth reports (ble_scan_on_adv, on the app task before update()) and the end of each WiFi scan
// (wifi_scan_aps, on the app task; the next scan is asked from its callback). A Bluetooth report goes to the layer of
// its source: a tracker (trktag.h) to TRACKERS, any other device to BLE. The walk comes from the IMU (the pedometer
// and the gyro), each frame; orb_trk.c places each source.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_timer.h"
#include "tfn/ble_scan.h"
#include "tfn/imu.h"
#include "tfn/wifi.h"
#include "trktag/trktag.h"
#include "orb_ble.h"
#include "orb_rad.h"

#define STEP_M      0.7f  // the length of a step
#define TRAIL       96    // the path points on the screen
#define TRAIL_M     0.35f
#define FIT_ROWS    6     // the rows of the grid of the fit in each frame (about 2.5 ms on the board)
#define WIFI_GAP_MS 1000  // the pause between two WiFi scans (the connection of the board gets its air time)
#define WIFI_WAIT   3000  // ms: the next try after a scan that could not run

const float ORB_RANGES[RANGES_N] = {5, 10, 20, 40};
// the path loss of each layer, and its rank (a full world keeps the higher ones)
static const ot_model_t MODEL[L_N] = {
        [L_TRK] = {-60.0f, -78.0f, -45.0f, 2.2f, 2},   // a tag in a bag or a car
        [L_BLE] = {-62.0f, -82.0f, -45.0f, 2.2f, 0},   // a phone, a watch, earbuds
        [L_WIFI] = {-40.0f, -60.0f, -25.0f, 2.7f, 1},  // an access point (more power, through the walls)
};

orb_ui_t orb_ui;
ot_world_t orb_w;
static float s_trail[TRAIL][2];
static int s_trail_n, s_trail_head;
static float s_g[3];  // the gyro sums of the last frame
static uint32_t s_steps;
static int64_t s_last_ms, s_step_ms;  // the last frame, the last step
static ot_bias_t s_bias;
static bool s_ble_on, s_wifi_on;  // the radios that run
static int s_events;              // RAD_EV_* since the last update

// ---------------------------------------------------------------- the reports
static void heard_tracker(const ble_adv_t *a, trk_tag_t k)
{
    const int n = orb_w.n;
    const int i = ot_heard(&orb_w, L_TRK, a->addr, a->rssi, a->t_ms);
    if (i < 0) {
        return;
    }
    ot_tag_t *t = &orb_w.t[i];
    t->kind = k.kind;
    t->near = k.near;
    t->away = k.away;
    snprintf(t->type, sizeof t->type, "%s", trk_name(k.kind));
    if (orb_w.n > n && t->away) {
        s_events |= RAD_EV_AWAY;
    }
}

static void heard_ble(const ble_adv_t *a)
{
    const int i = ot_heard(&orb_w, L_BLE, a->addr, a->rssi, a->t_ms);
    if (i < 0) {
        return;
    }
    ob_info_t o;
    ob_parse(a->data, a->len, &o);
    ot_tag_t *t = &orb_w.t[i];
    if (o.name[0]) {  // (a device can send its name in some packets only: the last one stays)
        snprintf(t->name, sizeof t->name, "%s", o.name);
    }
    if (o.type[0]) {
        snprintf(t->type, sizeof t->type, "%s", o.type);
    }
}

// a raw Bluetooth report (the app task, before update)
static void on_adv(const ble_adv_t *a)
{
    const unsigned on = orb_ui.layers;
    const trk_tag_t k = trk_classify(a->data, a->len);
    if (k.kind && on & 1u << L_TRK) {
        heard_tracker(a, k);
    } else if (!k.kind && on & 1u << L_BLE) {
        heard_ble(a);
    }
}

// the end of a WiFi scan (the app task): each access point at the place of the user now, then the next scan
static void on_aps(const wifi_ap_seen_t *ap, int n)
{
    if (!s_wifi_on) {
        return;
    }
    orb_ui.wifi_wait = n < 0;
    const int64_t now = esp_timer_get_time() / 1000;
    for (int k = 0; k < n; k++) {
        const int i = ot_heard(&orb_w, L_WIFI, ap[k].bssid, ap[k].rssi, now);
        if (i < 0) {
            continue;
        }
        ot_tag_t *t = &orb_w.t[i];
        t->own = ap[k].mine;
        snprintf(t->name, sizeof t->name, "%s", ap[k].ssid[0] ? ap[k].ssid : "(hidden)");
        ob_wifi_type(ap[k].ch, ap[k].auth, t->type, sizeof t->type);
    }
    wifi_scan_aps(on_aps, n < 0 ? WIFI_WAIT : WIFI_GAP_MS);
}

// ---------------------------------------------------------------- the radios
static void radios(void)
{
    const unsigned on = orb_ui.layers;
    const bool ble = on & (1u << L_TRK | 1u << L_BLE), wifi = on & 1u << L_WIFI;
    if (ble && !s_ble_on) {
        s_ble_on = orb_ui.ble_ok = ble_scan_on_adv(on_adv) && ble_scan_start(NULL);  // (the callback first: passive)
        if (!s_ble_on) {
            ble_scan_on_adv(NULL);
        }
    } else if (!ble && s_ble_on) {
        ble_scan_stop();  // (first: the end of the raw reports then does not start the scan again in its active mode)
        ble_scan_on_adv(NULL);
        s_ble_on = false;
    }
    if (wifi != s_wifi_on) {
        s_wifi_on = wifi;
        orb_ui.wifi_wait = false;
        wifi_scan_aps(wifi ? on_aps : NULL, 0);
    }
}

void rad_start(void)
{
    ot_reset(&orb_w, STEP_M);
    memcpy(orb_w.m, MODEL, sizeof MODEL);
    s_trail_n = s_trail_head = 0;
    s_events = 0;
    imu_gyro_sum(s_g);
    s_steps = imu_steps();
    s_last_ms = s_step_ms = esp_timer_get_time() / 1000;
    s_ble_on = s_wifi_on = false;
    orb_ui.ble_ok = true;
    radios();
}

void rad_stop(void)
{
    orb_ui.layers = 0;
    radios();
}

void rad_layers(unsigned layers)
{
    for (int l = 0; l < L_N; l++) {
        if (orb_ui.layers >> l & 1 && !(layers >> l & 1)) {
            ot_forget(&orb_w, l);
        }
    }
    orb_ui.layers = layers;
    radios();
}

// ---------------------------------------------------------------- the walk
static void trail_add(void)
{
    const float *last = s_trail_n ? s_trail[s_trail_head] : NULL;
    if (last && hypotf(last[0] - orb_w.x, last[1] - orb_w.y) < TRAIL_M) {
        return;
    }
    s_trail_head = s_trail_n ? (s_trail_head + 1) % TRAIL : 0;
    s_trail_n += s_trail_n < TRAIL;
    s_trail[s_trail_head][0] = orb_w.x;
    s_trail[s_trail_head][1] = orb_w.y;
}

int rad_trail_n(void)
{
    return s_trail_n;
}

void rad_trail(int k, float *x, float *y)
{
    const float *p = s_trail[(s_trail_head - k + TRAIL) % TRAIL];
    *x = p[0];
    *y = p[1];
}

static void walk(int64_t now)
{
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
    ot_turn(&orb_w, ot_unbias(&s_bias, ot_yaw(dg, gv), (float)(now - s_last_ms) / 1000.0f, still));
    s_last_ms = now;
    ot_step(&orb_w, (int)(st - s_steps));
    s_steps = st;
    trail_add();
}

int rad_update(void)
{
    const int64_t now = esp_timer_get_time() / 1000;
    walk(now);
    ot_tick(&orb_w, now);
    ot_fit_next(&orb_w, FIT_ROWS);
    const int ev = s_events;
    s_events = 0;
    return ev;
}

// ---------------------------------------------------------------- the chosen source and the counts
int rad_sel(void)
{
    const int i = orb_ui.has_sel ? ot_find(&orb_w, orb_ui.sel_layer, orb_ui.sel_addr) : -1;
    orb_ui.has_sel = i >= 0;
    return i;
}

void rad_choose(int i)
{
    orb_ui.has_sel = i >= 0 && i < orb_w.n;
    if (orb_ui.has_sel) {
        orb_ui.sel_layer = orb_w.t[i].layer;
        memcpy(orb_ui.sel_addr, orb_w.t[i].addr, 6);
    }
}

int rad_count(int layer)
{
    int n = 0;
    for (int i = 0; i < orb_w.n; i++) {
        n += orb_w.t[i].layer == layer;
    }
    return n;
}
