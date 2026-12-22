// The world of ORB RADAR: the walk, the path points, the fit and the order of the sources (see orb_trk.h).
#include "orb_trk.h"
#include <math.h>
#include <string.h>

#define FIT_DIRTY_N 8      // the signals that make a new fit due (a new path point makes it due too)
#define DOUBT_BIN_M 0.25f  // the rings of the weight of the fit round its best cell
#define DOUBT_BINS  120

void ot_reset(ot_world_t *w, float step_len)
{
    memset(w, 0, sizeof *w);
    w->len = step_len;
    for (int l = 0; l < OT_LAYERS; l++) {
        w->m[l] = (ot_model_t)OT_MODEL_TAG;
    }
}

void ot_turn(ot_world_t *w, float dh)
{
    float h = w->head + dh;
    while (h > 3.1415927f) {  // (kept in -pi .. pi)
        h -= 6.2831853f;
    }
    while (h < -3.1415927f) {
        h += 6.2831853f;
    }
    w->head = h;
}

float ot_yaw(const float dg[3], const float g[3])
{
    const float n = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
    return n > 0.3f ? (dg[0] * g[0] + dg[1] * g[1] + dg[2] * g[2]) / n : 0.0f;
}

float ot_unbias(ot_bias_t *b, float yaw, float dt, bool still)
{
    if (dt <= 0) {
        return yaw;
    }
    const float r = yaw / dt;
    if (still && fabsf(r - b->rate) < OT_BIAS_GATE) {
        b->still_s += dt;
        if (b->still_s >= 0.5f) {
            b->rate += (r - b->rate) * fminf(dt / 2.0f, 1.0f);
        }
    } else {
        b->still_s = 0;
    }
    return yaw - b->rate * dt;
}

void ot_step(ot_world_t *w, int steps)
{
    for (int i = 0; i < steps; i++) {
        w->x += w->len * sinf(w->head);
        w->y += w->len * cosf(w->head);
    }
}

float ot_dist(float rssi, float p0, float n)
{
    const float d = powf(10.0f, (p0 - rssi) / (10.0f * n));
    return d < 0.2f ? 0.2f : d > 99.0f ? 99.0f : d;
}

static float median(const ot_pt_t *p)
{
    int8_t v[OT_SAMP];
    memcpy(v, p->r, p->n);
    for (int i = 1; i < p->n; i++) {  // (an insertion sort of at most 7)
        const int8_t x = v[i];
        int j = i - 1;
        for (; j >= 0 && v[j] > x; j--) {
            v[j + 1] = v[j];
        }
        v[j + 1] = x;
    }
    return p->n & 1 ? v[p->n / 2] : 0.5f * (v[p->n / 2 - 1] + v[p->n / 2]);
}

int ot_find(const ot_world_t *w, int layer, const uint8_t addr[6])
{
    for (int i = 0; i < w->n; i++) {
        if (w->t[i].layer == layer && !memcmp(w->t[i].addr, addr, 6)) {
            return i;
        }
    }
    return -1;
}

// the place of a new source: a free one, else the one heard the longest ago of a lower or the same rank (-1: none)
static int slot(ot_world_t *w, int layer)
{
    if (w->n < OT_MAX) {
        return w->n++;
    }
    int i = -1;
    for (int k = 0; k < w->n; k++) {
        if (w->m[w->t[k].layer].rank <= w->m[layer].rank && (i < 0 || w->t[k].last_ms < w->t[i].last_ms)) {
            i = k;
        }
    }
    return i;
}

int ot_heard(ot_world_t *w, int layer, const uint8_t addr[6], int8_t rssi, int64_t t_ms)
{
    if (layer < 0 || layer >= OT_LAYERS) {
        return -1;
    }
    int i = ot_find(w, layer, addr);
    if (i < 0) {
        i = slot(w, layer);
        if (i < 0) {
            return -1;
        }
        memset(&w->t[i], 0, sizeof w->t[i]);
        memcpy(w->t[i].addr, addr, 6);
        w->t[i].layer = (uint8_t)layer;
        w->t[i].first_ms = t_ms;
        w->t[i].rssi = rssi;
        w->t[i].p0 = w->m[layer].p0;
    }
    ot_tag_t *t = &w->t[i];
    t->last_ms = t_ms;
    t->packets++;
    t->rssi += 0.25f * ((float)rssi - t->rssi);
    ot_pt_t *p = t->npt ? &t->pt[t->head] : NULL;
    if (!p || hypotf(p->x - w->x, p->y - w->y) >= OT_PT_M) {  // a new path point
        t->head = t->npt ? (uint8_t)((t->head + 1) % OT_PTS) : 0;
        t->npt += t->npt < OT_PTS;
        p = &t->pt[t->head];
        memset(p, 0, sizeof *p);
        p->x = w->x;
        p->y = w->y;
        t->dirty |= t->npt >= 4;
    }
    p->r[p->k] = rssi;
    p->k = (uint8_t)((p->k + 1) % OT_SAMP);
    p->n += p->n < OT_SAMP;
    if (++t->fresh >= FIT_DIRTY_N) {
        t->dirty = true;
    }
    return i;
}

// keep only the sources that keep(w, i, arg) says
static void keep_if(ot_world_t *w, bool (*keep)(const ot_tag_t *t, int64_t arg), int64_t arg)
{
    int k = 0;
    for (int i = 0; i < w->n; i++) {
        if (keep(&w->t[i], arg)) {
            if (k != i) {
                w->t[k] = w->t[i];
            }
            k++;
        }
    }
    w->n = k;
    w->rr = w->n ? w->rr % w->n : 0;
}
static bool heard_lately(const ot_tag_t *t, int64_t now_ms)
{
    return now_ms - t->last_ms <= OT_DROP;
}
static bool other_layer(const ot_tag_t *t, int64_t layer)
{
    return t->layer != layer;
}

void ot_forget(ot_world_t *w, int layer)
{
    keep_if(w, other_layer, layer);
}

void ot_tick(ot_world_t *w, int64_t now_ms)
{
    keep_if(w, heard_lately, now_ms);
    for (int i = 0; i < w->n; i++) {
        ot_tag_t *t = &w->t[i];
        const ot_model_t *m = &w->m[t->layer];
        t->dist = t->fix ? hypotf(t->fx - w->x, t->fy - w->y) : ot_dist(t->rssi, m->p0, m->n);
    }
}

// log2(x) for x > 0, within 1e-4 (the cost of the grid: a log for each cell and point; the exact one is too slow)
static inline float fast_log2(float x)
{
    union {
        float f;
        uint32_t u;
    } v = {x};
    const float e = (float)(int)((v.u >> 23) & 255) - 127.0f;
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;  // (the mantissa in [1, 2))
    const float m = v.f;
    return e + (-1.7417939f + (2.8212026f + (-1.4699568f + (0.44717955f - 0.056570851f * m) * m) * m) * m);
}

// the walk spans OT_SPAN_M across in two directions (the extent along the two main axes of the points)
static bool spans(const float *px, const float *py, int n)
{
    float mx = 0, my = 0;
    for (int i = 0; i < n; i++) {
        mx += px[i];
        my += py[i];
    }
    mx /= n;
    my /= n;
    float cxx = 0, cyy = 0, cxy = 0;
    for (int i = 0; i < n; i++) {
        cxx += (px[i] - mx) * (px[i] - mx);
        cyy += (py[i] - my) * (py[i] - my);
        cxy += (px[i] - mx) * (py[i] - my);
    }
    const float a = 0.5f * atan2f(2 * cxy, cxx - cyy), c = cosf(a), s = sinf(a);
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    for (int i = 0; i < n; i++) {
        const float u[2] = {px[i] * c + py[i] * s, -px[i] * s + py[i] * c};
        for (int j = 0; j < 2; j++) {
            lo[j] = fminf(lo[j], u[j]);
            hi[j] = fmaxf(hi[j], u[j]);
        }
    }
    return hi[0] - lo[0] >= OT_SPAN_M && hi[1] - lo[1] >= OT_SPAN_M;
}

// One row gy of the grid of the job into w->cost (the hot loop of the fit: no library call in it; fminf and fmaxf are
// calls of the firmware for an app), and the best cell so far.
static void grid_row(ot_world_t *w, int gy)
{
    ot_job_t *j = &w->job;
    const float k = 5.0f * j->m.n * 0.30103f;  // (10 n log10(d) = 5 n log10(d^2) = k log2(d^2))
    const float lo = j->m.p0_lo, hi = j->m.p0_hi;
    const float y = j->cy + (gy - OT_GN / 2) * OT_CELL_M;
    float dy2[OT_PTS];
    for (int i = 0; i < j->n; i++) {
        dy2[i] = (j->py[i] - y) * (j->py[i] - y);
    }
    for (int gx = 0; gx < OT_GN; gx++) {
        const float x = j->cx + (gx - OT_GN / 2) * OT_CELL_M;
        float s = 0, s2 = 0;
        for (int i = 0; i < j->n; i++) {
            float d2 = (j->px[i] - x) * (j->px[i] - x) + dy2[i];
            d2 = d2 < 0.25f ? 0.25f : d2;
            const float v = j->pm[i] + k * fast_log2(d2);
            s += v;
            s2 += v * v;
        }
        float p = s / j->n;
        p = p < lo ? lo : p > hi ? hi : p;
        const int c = gy * OT_GN + gx;
        w->cost[c] = s2 - 2 * p * s + j->n * p * p;
        if (c == 0 || w->cost[c] < w->cost[j->best]) {
            j->best = c;
            j->p0 = p;
        }
    }
}

// the end of a job: the doubt and the place from the costs of the grid, to the source (when it is still there)
static void job_end(ot_world_t *w)
{
    ot_job_t *j = &w->job;
    j->on = false;
    const int i = ot_find(w, j->layer, j->addr);
    if (i < 0) {
        return;  // (the source went while its fit ran)
    }
    ot_tag_t *t = &w->t[i];
    const float c0 = w->cost[j->best];
    // the noise of a point from the rest of the best fit (at least 2 dB: the model is not exact either); the weight
    // of a cell exp(-(cost - best) / 2 s2)
    const float s2 = fmaxf(c0 / (float)(j->n > 4 ? j->n - 3 : 1), 4.0f);
    const float bx = (j->best % OT_GN - OT_GN / 2) * OT_CELL_M, by = (j->best / OT_GN - OT_GN / 2) * OT_CELL_M;
    float ring[DOUBT_BINS] = {0};  // the weight at each distance from the best cell
    float sw = 0, lw = 0, lx = 0, ly = 0;
    for (int c = 0; c < OT_GN * OT_GN; c++) {
        const float q = (w->cost[c] - c0) / (2 * s2);
        if (q > 12) {
            continue;  // (a weight under 1e-5)
        }
        const float wt = expf(-q);
        const float dx = (c % OT_GN - OT_GN / 2) * OT_CELL_M - bx, dy = (c / OT_GN - OT_GN / 2) * OT_CELL_M - by;
        const float d = sqrtf(dx * dx + dy * dy);
        const int k = (int)(d / DOUBT_BIN_M);
        ring[k < DOUBT_BINS ? k : DOUBT_BINS - 1] += wt;
        sw += wt;
        if (d <= 1.01f) {  // (the place: the weighted mean of the cells within 1 m of the best one)
            lw += wt;
            lx += wt * dx;
            ly += wt * dy;
        }
    }
    // the doubt: the radius round the best cell that holds 68 % of the weight (two places far apart, a mirror: large)
    int k = 0;
    for (float acc = ring[0]; acc < 0.68f * sw && k < DOUBT_BINS - 1;) {
        acc += ring[++k];
    }
    t->doubt = fmaxf((k + 1) * DOUBT_BIN_M, OT_CELL_M);
    t->fix = t->doubt <= OT_DOUBT_M;
    t->fx = j->cx + bx + lx / lw;
    t->fy = j->cy + by + ly / lw;
    t->p0 = j->p0;
}

// a new job for the source i: its path points now, round the user now; false = no fit (too few points, a straight
// walk: the source is a ring)
static bool job_start(ot_world_t *w, int i)
{
    ot_tag_t *t = &w->t[i];
    ot_job_t *j = &w->job;
    j->n = 0;
    for (int k = 0; k < t->npt; k++) {
        const ot_pt_t *p = &t->pt[k];
        if (p->n) {
            j->px[j->n] = p->x;
            j->py[j->n] = p->y;
            j->pm[j->n] = median(p);
            j->n++;
        }
    }
    t->dirty = false;
    t->fresh = 0;
    if (j->n < 4 || !spans(j->px, j->py, j->n)) {
        t->fix = false;
        return false;
    }
    memcpy(j->addr, t->addr, 6);
    j->layer = t->layer;
    j->m = w->m[t->layer];
    j->cx = w->x;
    j->cy = w->y;
    j->row = 0;
    j->best = 0;
    j->p0 = j->m.p0;
    j->on = true;
    return true;
}

bool ot_fit_next(ot_world_t *w, int rows)
{
    if (!w->job.on) {
        int i = -1;
        for (int k = 0; k < w->n && i < 0; k++) {
            i = w->t[(w->rr + k) % w->n].dirty ? (w->rr + k) % w->n : -1;
        }
        if (i < 0) {
            return false;
        }
        w->rr = (i + 1) % w->n;
        if (!job_start(w, i)) {
            return true;
        }
    }
    for (int r = 0; r < rows && w->job.row < OT_GN; r++) {
        grid_row(w, w->job.row++);
    }
    if (w->job.row == OT_GN) {
        job_end(w);
    }
    return true;
}

void ot_fit(ot_world_t *w, int i)
{
    if (job_start(w, i)) {
        ot_fit_next(w, OT_GN);
    }
}

// the source a comes before b in the order
static bool before(const ot_world_t *w, const ot_tag_t *a, const ot_tag_t *b, bool by_rank)
{
    const int ra = w->m[a->layer].rank, rb = w->m[b->layer].rank;
    return by_rank && ra != rb ? ra > rb : a->dist < b->dist;
}

int ot_order(const ot_world_t *w, unsigned mask, bool by_rank, int cap, int must, int *out, int *rest)
{
    int all[OT_MAX], n = 0;
    for (int i = 0; i < w->n; i++) {
        if (!(mask >> w->t[i].layer & 1)) {
            continue;
        }
        int k = n++;  // (an insertion sort: at most OT_MAX)
        for (; k > 0 && before(w, &w->t[i], &w->t[all[k - 1]], by_rank); k--) {
            all[k] = all[k - 1];
        }
        all[k] = i;
    }
    int m = 0;
    for (int k = 0; k < n; k++) {
        if (k < cap || all[k] == must || w->t[all[k]].away) {
            out[m++] = all[k];
        }
    }
    *rest = n - m;
    return m;
}
