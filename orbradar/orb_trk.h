#pragma once
// THE TRACKER RADAR of ORB RADAR (the mode TRACKERS): where each item tracker nearby is, from its signal and the walk
// of the user, with no GPS and no phone. Plain C with no OS calls (tests/unit/test_orb_trk.c runs it on the PC).
//
// THE WALK (pedestrian dead reckoning): the app gives the steps of the pedometer (ot_step) and the turns of the board
// about the vertical axis (ot_turn, from the gyro). The user starts at (0, 0) facing +y; x is to the right. The heading
// is in radians, 0 = the facing of the start, + = clockwise (a turn to the right).
//
// THE SIGNAL: each report of a tracker (ot_heard) goes to the path point where the user is now: a point holds the
// last OT_SAMP signals heard within OT_PT_M of it, and its median is its signal (one packet jumps by 5-10 dB).
//
// THE FIT (ot_fit_next): the log-distance path loss rssi = P0 - 10 n log10(d), n = OT_N. For each cell of a grid of
// 0.5 m round the user (+- OT_GRID_M) the best P0 has a closed form (the mean of rssi_i + 10 n log10 d_i, kept in a
// range of real tags); the cost is the sum of the squared rests, the weight of a cell exp(-(cost - best) / 2 s2). The
// radius round the best cell that holds 68 % of all the weight is the doubt of the place (the size of the blob); the
// cells within 1 m of the best one give the place (their weighted mean). A whole fit is too long for one frame, so it
// runs as a job of a few rows of the grid in each frame (ot_fit_next: 12 rows, about 5 ms on the board), on the path
// points of its start. While the path is too straight or too short to tell a side (less than OT_SPAN_M across in two
// directions), or the doubt is large (a mirror place), the tracker is a RING: its distance only, from its signal with
// P0 = OT_P0.
#include <stdbool.h>
#include <stdint.h>

#define OT_MAX     12      // the trackers kept at once (a new one takes the place of the one heard the longest ago)
#define OT_PTS     40      // the path points of each tracker (the oldest goes)
#define OT_SAMP    7       // the signals of a path point
#define OT_PT_M    0.5f    // a signal this near the last point of the tracker goes to that point
#define OT_N       2.2f    // the path loss exponent (indoors, a tag in a bag or a car)
#define OT_P0      -60.0f  // the signal of a tag at 1 m when no fit is known (dBm)
#define OT_P0_LO   -78.0f  // the range of P0 in the fit (a tag under a seat .. a tag in the open)
#define OT_P0_HI   -45.0f
#define OT_GRID_M  15.0f  // the grid: +- this round the user (m), OT_GN cells of OT_CELL_M on a side
#define OT_CELL_M  0.5f
#define OT_SPAN_M  1.5f   // the walk must span this much across, in two directions, for a place
#define OT_DOUBT_M 2.5f   // a fit with a larger doubt is a ring (a mirror place, a flat cost)
#define OT_STALE   10000  // ms: a tracker not heard for this long fades
#define OT_DROP    60000  // ms: and goes (a rotating address: the new one is a new tracker)
#define OT_GN      61  // (2 * OT_GRID_M / OT_CELL_M + 1)

typedef struct {
    float x, y;          // the place of the user (m)
    int8_t r[OT_SAMP];   // the signals (dBm)
    uint8_t n, k;        // the signals kept, the next slot
} ot_pt_t;

typedef struct {
    uint8_t addr[6];
    uint8_t kind;      // trktag.h TRK_*
    bool near, away;   // the tag says: its owner is near / it is away from its owner
    int64_t first_ms, last_ms;
    uint32_t packets;
    float rssi;            // the smoothed signal (dBm)
    ot_pt_t pt[OT_PTS];    // the ring of the path points
    uint8_t npt, head;     // the points kept, the index of the newest
    uint16_t fresh;        // the signals since the last fit
    bool dirty;            // a fit is due
    bool fix;              // a place (a dot); else a ring
    float fx, fy;          // the place (m), when fix
    float doubt;           // the doubt of the place (m): the radius of 68 % of the weight of the fit
    float p0;              // the P0 of the fit
    float dist;            // the distance from the user now (m)
} ot_tag_t;

typedef struct {
    bool on;          // a fit runs
    uint8_t addr[6];  // its tracker
    int n;            // the path points (their place, their median signal)
    float px[OT_PTS], py[OT_PTS], pm[OT_PTS];
    float cx, cy;  // the middle of the grid (the user at the start)
    int row;       // the next row of the grid
    int best;      // the best cell so far, and its P0
    float p0;
} ot_job_t;

typedef struct {
    float x, y, head;  // the user
    float len;         // the length of a step (m)
    ot_tag_t t[OT_MAX];
    int n;
    int rr;  // the next tracker that ot_fit_next looks at first (in turn)
    ot_job_t job;               // the fit that runs
    float cost[OT_GN * OT_GN];  // (the cost of each cell of the grid of the job)
} ot_world_t;

void ot_reset(ot_world_t *w, float step_len);
void ot_turn(ot_world_t *w, float dh);  // the heading turns by dh (rad, + = clockwise)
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
// A report of a tracker (kind != 0) at the time t_ms: its index in w->t, or -1.
int ot_heard(ot_world_t *w, const uint8_t addr[6], uint8_t kind, bool near, bool away, int8_t rssi, int64_t t_ms);
// The trackers not heard for OT_DROP go; the distances follow the user (each frame: cheap).
void ot_tick(ot_world_t *w, int64_t now_ms);
// The fit of the trackers with new signals, in turn: rows more rows of the grid of the job that runs (a new job when
// none runs; at its last row the tracker gets its place). true when it did some work. The app calls it once in a
// frame with a few rows (12: about 5 ms on the board).
bool ot_fit_next(ot_world_t *w, int rows);
// The whole fit of the tracker i now (the tests; no job may run).
void ot_fit(ot_world_t *w, int i);
// The distance (m) of a signal with the path loss of P0 at 1 m.
float ot_dist(float rssi, float p0);

// THE MODE TRACKERS of ORB RADAR (orb_trkui.c, on the board): the scan and its reports, the walk, the drawing.
bool trk_start(void);           // a new radar: the user at (0, 0), the scan on (false: no Bluetooth now)
void trk_stop(void);            // the reports off (the scan stops with ble_scan_stop of the app)
bool trk_update(void);          // each frame: the walk, one fit; true = a tracker away from its owner showed up
void trk_render(int range_i);   // the whole frame; range_i: the range 5, 10 or 20 m
// a dashed ring of n dashes (also the orbs of LIVE)
void orb_dash_ring(float x, float y, float r, int n, uint16_t c, int a);
