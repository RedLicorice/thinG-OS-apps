#pragma once
// ORB RADAR on the board: the shared state of the radar (orb_rad.c: the radios, the walk and the world; orb_draw.c:
// the drawing; app_orbradar.c: the app, the touch and the settings). One world (orb_trk.h) holds the sources of all
// LAYERS; the user turns each layer on and off, and only the radios of the layers that are on run.
#include <stdbool.h>
#include <stdint.h>
#include "orb_trk.h"

// the layers (the bit 1 << L_* of orb_ui.layers), in the order of the page LAYERS
enum {
    L_TRK,   // item trackers (AirTag, Tile, SmartTag, the Google network): trktag.h
    L_BLE,   // all other Bluetooth LE devices (phones, watches, earbuds, beacons, computers)
    L_WIFI,  // the 2.4 GHz WiFi access points (the scans of tfn/wifi.h wifi_scan_aps)
    L_N
};
#define L_ALL ((1u << L_N) - 1)

// the pages (a swipe to the side; the page dots under the title)
enum {
    P_RADAR,   // the map round the user, heading up
    P_LIST,    // every source, the nearest first
    P_LAYERS,  // the switches of the layers
    P_N
};

// the ranges of the radar (m)
#define RANGES_N 4
extern const float ORB_RANGES[RANGES_N];

typedef struct {
    unsigned layers;      // the layers on (bit 1 << L_*)
    int page;             // P_*
    int range;            // the index in ORB_RANGES
    bool ble_ok;          // the Bluetooth scan runs (false: no Bluetooth now)
    bool wifi_wait;       // no WiFi scan was possible at the last try (the WiFi is off or connects)
    bool has_sel;         // a source is chosen: its layer and its address
    uint8_t sel_layer;
    uint8_t sel_addr[6];
    float list_y;         // LIST: the scroll (px, 0 = the top)
} orb_ui_t;

extern orb_ui_t orb_ui;
extern ot_world_t orb_w;  // (PSRAM in a built-in build: main/apps.json "psram")

// the events of rad_update
#define RAD_EV_AWAY 1  // a new tracker that is away from its owner

void rad_start(void);              // a new world: the user at (0, 0); the radios of orb_ui.layers
void rad_stop(void);               // all radios off, the callbacks gone
void rad_layers(unsigned layers);  // the layers change: the radios follow, the sources of a layer turned off go
int rad_update(void);              // each frame: the walk, one fit; RAD_EV_* bits
int rad_sel(void);                 // the index of the chosen source in orb_w.t, or -1 (also: it went)
void rad_choose(int i);            // choose the source i (-1: none)
int rad_count(int layer);          // the sources of a layer now
void rad_trail(int k, float *x, float *y);  // the point k of the trail (0 = the newest, k < rad_trail_n())
int rad_trail_n(void);

// orb_draw.c
uint16_t draw_lcol(int layer);  // the colour of a layer
// the icon of a layer at (x, y): s = its half size, under = the colour below it (for its holes)
void draw_licon(int layer, float x, float y, float s, uint16_t c, uint16_t under, int a);
void draw_frame(void);             // the whole frame: the page, the title, the status
void draw_free(void);              // the buffer of the still part goes (the app closes)
int draw_hit_layer(int x, int y);  // LAYERS: the layer of the card at (x, y), or -1
int draw_hit_item(int x, int y);   // the source at (x, y) on the page now (an index in orb_w.t), or -1
float draw_list_max(void);        // LIST: the largest scroll (px)
