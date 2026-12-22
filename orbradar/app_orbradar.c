// ORB RADAR: the radio sources around the user on one radar that turns as the user turns (heading up), with no GPS
// and no phone. Three LAYERS, each with its colour and its icon, each on or off: TRACKERS (AirTag, Tile, SmartTag, the
// Google network: a check for a tracker hidden on a person or in a car), BLE (all other Bluetooth LE devices) and
// WIFI (the 2.4 GHz access points). Each source is a ring at its distance (from its signal) until a short walk places
// it (orb_trk.c).
//
// THE SCREEN: three pages, RADAR, LIST and LAYERS (a swipe to the side; the page dots under the title). A tap on a
// source (a blip on the radar, a row of the list) shows its details at the bottom; a tap on the empty radar changes
// the range (5, 10, 20, 40 m); a tap on a card of LAYERS turns the layer on or off. The settings panel: the page, the
// layers, SOUND. The limits: apps/orbradar/README.md.
#include <stdlib.h>
#include "tfn/app.h"
#include "tfn/audio.h"
#include "tfn/gfx.h"
#include "tfn/haptic.h"
#include "tfn/input.h"
#include "tfn/settings.h"
#include "tfn/sysui.h"
#include "tfn/uikit.h"
#include "orb_rad.h"

#define SWIPE_PX 50  // a swipe to the side this long changes the page

static bool s_sound = true;
// the touch: where it went down, and what it became (a swipe to the side, a scroll of the list)
enum {
    G_NONE,
    G_SWIPE,
    G_SCROLL
};
static int s_tx, s_ty, s_gest;
static float s_list0;

// ---------------------------------------------------------------- the state and its saves
static void set_layers(unsigned m)
{
    rad_layers(m & L_ALL);
    store_set("orbradar_layers", orb_ui.layers);
}

static void set_page(int p)
{
    orb_ui.page = p < 0 ? 0 : p >= P_N ? P_N - 1 : p;
    store_set("orbradar_page", (uint32_t)orb_ui.page);
}

// ---------------------------------------------------------------- the settings panel
enum {
    PI_PAGE,
    PI_TRK,  // (PI_TRK + L_*: the layers)
    PI_BLE,
    PI_WIFI,
    PI_SOUND,
};
static const char *const PAGE_VALS[] = {"RADAR", "RADAR", "LIST", "LIST", "LAYERS", "LAYERS"};
static const char *const ONOFF_VALS[] = {"OFF", "OFF", "ON", "ON"};
static const pitem_t ITEMS[] = {
        {PI_PICK, PI_PAGE, P_N, 0, {"PAGE", "PAGE"}, PAGE_VALS, NULL},
        {PI_PICK, PI_TRK, 2, 1, {"TRACKERS", "TRACKERS"}, ONOFF_VALS, NULL},
        {PI_PICK, PI_BLE, 2, 1, {"BLE", "BLE"}, ONOFF_VALS, NULL},
        {PI_PICK, PI_WIFI, 2, 1, {"WI-FI", "WI-FI"}, ONOFF_VALS, NULL},
        {PI_PICK, PI_SOUND, 2, 1, {"SOUND", "SOUND"}, ONOFF_VALS, NULL},
};
static int item_get(int id)
{
    if (id >= PI_TRK && id <= PI_WIFI) {
        return orb_ui.layers >> (id - PI_TRK) & 1;
    }
    return id == PI_PAGE ? orb_ui.page : id == PI_SOUND ? s_sound : 0;
}
static void item_set(int id, int v)
{
    if (id >= PI_TRK && id <= PI_WIFI) {
        const unsigned bit = 1u << (id - PI_TRK);
        set_layers(v ? orb_ui.layers | bit : orb_ui.layers & ~bit);
    } else if (id == PI_PAGE) {
        set_page(v);
    } else if (id == PI_SOUND) {
        s_sound = v;
        store_set("orbradar_snd", s_sound);
    }
}
static const pitems_t PANEL = {ITEMS, sizeof ITEMS / sizeof ITEMS[0], NULL, item_get, item_set, NULL, NULL};

// ---------------------------------------------------------------- the app
static void enter(int64_t now)
{
    (void)now;
    s_gest = G_NONE;
    orb_ui = (orb_ui_t){0};
    // (new keys: the old "orbradar_mode" of LIVE / DEMO / TRACKERS is not read; all layers on at the first open)
    orb_ui.layers = store_get("orbradar_layers", L_ALL) & L_ALL;
    orb_ui.page = (int)(store_get("orbradar_page", P_RADAR) % P_N);
    orb_ui.range = (int)(store_get("orbradar_range", 1) % RANGES_N);
    s_sound = store_get("orbradar_snd", 1) != 0;
    rad_start();
    sysui_panel_items(&PANEL);
}

static void leave(void)
{
    rad_stop();
    draw_free();
}

static void tap(int x, int y)
{
    const int l = draw_hit_layer(x, y);
    if (l >= 0) {
        set_layers(orb_ui.layers ^ 1u << l);
        haptic_pulse(30, 120);
        return;
    }
    const int i = draw_hit_item(x, y);
    const int sel = rad_sel();
    if (i >= 0) {
        rad_choose(i == sel ? -1 : i);  // (a second tap: none)
    } else if (sel >= 0 && orb_ui.page == P_RADAR) {
        rad_choose(-1);
    } else if (orb_ui.page == P_RADAR) {
        orb_ui.range = (orb_ui.range + 1) % RANGES_N;
        store_set("orbradar_range", (uint32_t)orb_ui.range);
    } else {
        return;
    }
    if (s_sound) {
        sfx_tone(900, 900, 25, W_SINE, 90);
    }
}

static void input(const input_event_t *ev)
{
    const int dx = ev->x - s_tx, dy = ev->y - s_ty;
    if (ev->kind == IN_DOWN) {
        s_tx = ev->x;
        s_ty = ev->y;
        s_gest = G_NONE;
        s_list0 = orb_ui.list_y;
    } else if (ev->kind == IN_MOVE) {
        if (s_gest == G_NONE && abs(dx) > 22 && abs(dx) > 2 * abs(dy)) {
            s_gest = G_SWIPE;
            input_tap_cancel();
        } else if (s_gest == G_NONE && orb_ui.page == P_LIST && abs(dy) > 12) {
            s_gest = G_SCROLL;
            input_tap_cancel();
        }
        if (s_gest == G_SCROLL) {
            orb_ui.list_y = s_list0 - (float)dy;  // (draw_frame keeps it in its range)
        }
    } else if (ev->kind == IN_UP && s_gest == G_SWIPE && abs(dx) >= SWIPE_PX) {
        set_page(orb_ui.page + (dx < 0 ? 1 : -1));
        if (s_sound) {
            sfx_tone(700, 1000, 40, W_SINE, 90);
        }
    } else if (ev->kind == IN_TAP) {
        tap(ev->x, ev->y);
    }
}

static void update(int64_t now)
{
    (void)now;
    if (rad_update() & RAD_EV_AWAY) {  // (a short alert for a new tracker that is away from its owner)
        haptic_pulse(80, 200);
        if (s_sound) {
            sfx_tone(1400, 900, 140, W_SINE, 150);
        }
    }
}

static void render(int64_t now)
{
    (void)now;
    draw_frame();
}

static bool keep_on(void)
{
    return true;  // (a search: the screen stays on)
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
        .name = "WIRELESS RADAR",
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
