#pragma once
// THE WORLD of ORB RADAR: where each radio source nearby is (an item tracker, a Bluetooth LE device, a WiFi access
// point, an ORB beacon), from its signal and the walk of the user, with no GPS and no phone. Each source is in a LAYER
// of the app (the app gives each layer its path loss model and its rank); all layers share the walk and the fit. Plain
// C with no OS calls (tests/unit/test_orb_trk.c runs it on the PC).
//
// THE WALK (pedestrian dead reckoning): the app gives the steps of the pedometer (ot_step) and the turns of the board
// about the vertical axis (ot_turn, from the gyro). The user starts at (0, 0) facing +y; x is to the right. The heading
// is in radians, 0 = the facing of the start, + = clockwise (a turn to the right).
//
// THE SIGNAL: each report of a source (ot_heard) goes to the path point where the user is now: a point holds the last
// OT_SAMP signals heard within OT_PT_M of it, and its median is its signal (one packet jumps by 5-10 dB).
//
// THE FIT (ot_fit_next): the log-distance path loss rssi = P0 - 10 n log10(d), n of the layer. For each cell of a grid
// of 0.5 m round the user (+- OT_GRID_M) the best P0 has a closed form (the mean of rssi_i + 10 n log10 d_i, kept in
// the P0 range of the layer); the cost is the sum of the squared rests, the weight of a cell exp(-(cost - best) / 2 s2).
// The radius round the best cell that holds 68 % of all the weight is the doubt of the place (the size of the blob);
// the cells within 1 m of the best one give the place (their weighted mean). A whole fit is too long for one frame, so
// it runs as a job of a few rows of the grid in each frame (ot_fit_next: 12 rows, about 5 ms on the board), on the
// path points of its start. While the path is too straight or too short to tell a side (less than OT_SPAN_M across in
// two directions), or the doubt is large (a mirror place), the source is a RING: its distance only, from its signal
// with the P0 of its layer.
#include <stdbool.h>
#include <stdint.h>

#define OT_MAX     48     // the sources kept at once (all layers)
#define OT_LAYERS  4      // the layers (the app names them)
#define OT_PTS     40     // the path points of each source (the oldest goes)
#define OT_SAMP    7      // the signals of a path point
#define OT_PT_M    0.5f   // a signal this near the last point of the source goes to that point
#define OT_GRID_M  15.0f  // the grid: +- this round the user (m), OT_GN cells of OT_CELL_M on a side
#define OT_CELL_M  0.5f
#define OT_SPAN_M  1.5f   // the walk must span this much across, in two directions, for a place
#define OT_DOUBT_M 2.5f   // a fit with a larger doubt is a ring (a mirror place, a flat cost)
#define OT_STALE   10000  // ms: a source not heard for this long fades
#define OT_DROP    60000  // ms: and goes (a rotating address: the new one is a new source)
#define OT_GN      61     // (2 * OT_GRID_M / OT_CELL_M + 1)
#define OT_NAME    33     // the bytes of a label with its end 0 (a BLE name, a WiFi name: 32 bytes)
#define OT_TYPE    24     // the bytes of the type text with its end 0

// THE PATH LOSS MODEL of a layer, and its rank (a full world drops a source of a lower or the same rank)
typedef struct {
    float p0;            // the signal at 1 m when no fit is known (dBm)
    float p0_lo, p0_hi;  // the range of P0 in the fit
    float n;             // the path loss exponent
    uint8_t rank;
} ot_model_t;
// the default model (each layer after ot_reset): a tag in a bag or a car, indoors
#define OT_MODEL_TAG {-60.0f, -78.0f, -45.0f, 2.2f, 0}

typedef struct {
    float x, y;         // the place of the user (m)
    int8_t r[OT_SAMP];  // the signals (dBm)
    uint8_t n, k;       // the signals kept, the next slot
} ot_pt_t;

typedef struct {
    uint8_t addr[6];  // the key, with the layer: the address of a BLE device, the BSSID of an access point
    uint8_t layer;
    uint8_t kind;        // the kind in the layer (the app: trktag.h TRK_*, the number of an orb, ...)
    bool near, away;     // a tracker says: its owner is near / it is away from its owner
    bool own;            // WIFI: the access point of the board
    char name[OT_NAME];  // the label (the app), "" = none
    char type[OT_TYPE];  // the type (the app), for the details
    int64_t first_ms, last_ms;
    uint32_t packets;
    float rssi;          // the smoothed signal (dBm)
    ot_pt_t pt[OT_PTS];  // the ring of the path points
    uint8_t npt, head;   // the points kept, the index of the newest
    uint16_t fresh;      // the signals since the last fit
    bool dirty;          // a fit is due
    bool fix;            // a place (a dot); else a ring
    float fx, fy;        // the place (m), when fix
    float doubt;         // the doubt of the place (m): the radius of 68 % of the weight of the fit
    float p0;            // the P0 of the fit
    float dist;          // the distance from the user now (m)
} ot_tag_t;

typedef struct {
    bool on;          // a fit runs
    uint8_t addr[6];  // its source
    uint8_t layer;
    ot_model_t m;  // the model of its layer
    int n;         // the path points (their place, their median signal)
    float px[OT_PTS], py[OT_PTS], pm[OT_PTS];
    float cx, cy;  // the middle of the grid: the place of the user at the start
    int row;       // the next row of the grid
    int best;      // the best cell so far, and its P0
    float p0;
} ot_job_t;

typedef struct {
    float x, y, head;  // the user
    float len;         // the length of a step (m)
    ot_model_t m[OT_LAYERS];
    ot_tag_t t[OT_MAX];
    int n;
    int rr;                     // the next source that ot_fit_next looks at first (in turn)
    ot_job_t job;               // the fit that runs
    float cost[OT_GN * OT_GN];  // (the cost of each cell of the grid of the job)
} ot_world_t;

void ot_reset(ot_world_t *w, float step_len);  // a new world: the user at (0, 0), each layer with OT_MODEL_TAG
void ot_turn(ot_world_t *w, float dh);         // the heading turns by dh (rad, + = clockwise)
// The turn about the vertical axis (rad, + = clockwise seen from above) of a change dg of the gyro sums (rad about
// each axis of the board) while gravity points along g (any length, the board frame, toward the ground): the part of
// the turn about gravity, whatever the tilt of the board in the hand. 0 when g is not known.
float ot_yaw(const float dg[3], const float g[3]);
// THE BIAS OF THE YAW: the gyro of a board can drift by more than the system learns (a few degrees a second after a
// cold start). While the board is still (no step, no shake: the caller says) its yaw rate is the bias, learned in
// about 2 s; it is taken away from each turn.
typedef struct {
    float rate;     // the bias (rad/s)
    float still_s;  // the time still so far
} ot_bias_t;
#define OT_BIAS_GATE 0.08f  // rad/s: a faster turn is a real turn, not the bias
// The turn yaw of a frame of dt s without the bias; still: the board did not move (the bias is learned after 0.5 s).
float ot_unbias(ot_bias_t *b, float yaw, float dt, bool still);
void ot_step(ot_world_t *w, int steps);  // steps forward along the heading
// A report of the source addr of the layer at the time t_ms: its index in w->t (the caller then sets its kind, name,
// ...), or -1 when the world is full of sources of a higher rank. A new source in a full world takes the place of the
// one heard the longest ago among those of a lower or the same rank.
int ot_heard(ot_world_t *w, int layer, const uint8_t addr[6], int8_t rssi, int64_t t_ms);
// The index of the source addr of the layer, or -1.
int ot_find(const ot_world_t *w, int layer, const uint8_t addr[6]);
// The sources of the layer go: a layer that is turned off.
void ot_forget(ot_world_t *w, int layer);
// The sources not heard for OT_DROP go; the distances follow the user (each frame: cheap).
void ot_tick(ot_world_t *w, int64_t now_ms);
// The fit of the sources with new signals, in turn: rows more rows of the grid of the job that runs (a new job when
// none runs; at its last row the source gets its place). true when it did some work. The app calls it once in a frame
// with a few rows (12: about 5 ms on the board).
bool ot_fit_next(ot_world_t *w, int rows);
// The whole fit of the source i now (the tests; no job may run).
void ot_fit(ot_world_t *w, int i);
// The distance (m) of a signal with the path loss P0 at 1 m and the exponent n.
float ot_dist(float rssi, float p0, float n);
// THE ORDER of the sources of the layers in mask (bit 1 << layer): nearest first; by_rank: the higher rank first, then
// the nearest. The first cap go into out, then each later one that must show (a tracker away from its owner, the
// source must; -1: none). Returns the count in out (out has OT_MAX places); *rest: the sources of the mask left out.
int ot_order(const ot_world_t *w, unsigned mask, bool by_rank, int cap, int must, int *out, int *rest);
