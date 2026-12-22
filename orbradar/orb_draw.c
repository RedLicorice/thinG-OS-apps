// ORB RADAR, the drawing (see orb_rad.h): the three pages (RADAR: the map round the user, heading up; LIST: every
// source, the nearest first; LAYERS: the switches of the layers), the title with the page dots, the details of the
// chosen source. The look of ORB RADAR: a teal radar (a grid of chords, range rings, a soft light in the middle, the
// ticks of the rim), a sweep, orange blips that glow; each layer has its colour and its icon (TRACKERS a tag, BLE
// the Bluetooth rune, WIFI the arcs) on its blips, its rows and its switch. All in the circle.
//
// THE COST of a frame (about 25 fps): the frame is in PSRAM, and each pixel that a drawing reads costs. The still
// part is a picture, copied only in the circle; the long lines (the sweep, the rings of the distance) are runs of
// anti-aliased points, not tfd_line (a line reads each pixel of its box: a ray of the sweep would cost 3 ms); the big
// glow only for the trackers and the chosen source.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "tfn/gfx.h"
#include "tfn/kfont.h"
#include "tfn/uikit.h"
#include "tfdraw/tfdraw.h"
#include "orb_ble.h"
#include "orb_lbl.h"
#include "orb_rad.h"

#define TAU     6.2831853f
#define CAP     10  // the sources drawn on the radar at most (a tracker away from its owner and the chosen one: always)
#define LABELS  5   // the first sources of the order get a label on the radar
#define RINGS   4   // and the first ones a ring of their distance (or the glow of their doubt)
#define ROW_H   46  // LIST: the height of a row
#define CARD_H  58  // LAYERS: the height of a card, and the step between two
#define SWEEP_S 2.6f  // the time of a turn of the sweep (s)
#define SWEEP_N 9     // the rays of the trail of the sweep

// the colours of ORB RADAR
#define C_BG    rgb(3, 16, 18)
#define C_GRID  rgb(40, 200, 170)
#define C_TEXT  rgb(120, 240, 210)
#define C_DIM   rgb(110, 140, 135)
#define C_ORB   rgb(255, 160, 40)
#define C_HI    rgb(255, 225, 150)
#define C_ROW   rgb(8, 42, 42)
#define C_AWAY  rgb(255, 80, 60)
#define C_WHITE rgb(255, 255, 255)

static struct {
    float x, y;
    int i;
} s_hit[OT_MAX];  // RADAR: the blips of the last frame
static int s_nhit;
static int s_list[OT_MAX], s_nlist;  // LIST: the rows of the last frame

static float x0c(void)
{
    return (float)(gfx_w / 2);
}
static float y0c(void)
{
    return (float)(gfx_h / 2);
}
static float radius(void)
{
    return (float)(gfx_w < gfx_h ? gfx_w : gfx_h) / 2 - 6;
}
// the base line of the first line of the status at the bottom (the details of the chosen source)
static float status_y(void)
{
    return y0c() + radius() * 0.62f;
}
// LIST: the band of the rows (y), between the title and the status (the status keeps its place: no row text in it)
static float list_top(void)
{
    return y0c() - radius() * 0.70f + 48;
}
static float list_bot(void)
{
    return status_y() - KF_NAME.asc - 6;
}

uint16_t draw_lcol(int layer)
{
    // (rgb() is a function: no table)
    return layer == L_BLE ? rgb(80, 170, 255) : layer == L_WIFI ? rgb(220, 120, 255) : C_ORB;
}

// ---------------------------------------------------------------- cheap anti-aliased points
// one point at (x, y), spread over the 4 pixels round it
static void splat(float x, float y, uint16_t c, int a)
{
    const int ix = tfd_fl(x - 0.5f), iy = tfd_fl(y - 0.5f);
    const float fx = x - 0.5f - ix, fy = y - 0.5f - iy;
    tfd_px(ix, iy, c, (int)(a * (1 - fx) * (1 - fy)));
    tfd_px(ix + 1, iy, c, (int)(a * fx * (1 - fy)));
    tfd_px(ix, iy + 1, c, (int)(a * (1 - fx) * fy));
    tfd_px(ix + 1, iy + 1, c, (int)(a * fx * fy));
}

// a line (x0, y0) .. (x1, y1): one step along its major axis, the two pixels round the line share the light (Xiaolin
// Wu); wide: one more pixel on each side, at the light of the far one
static void wline(float x0, float y0, float x1, float y1, bool wide, uint16_t c, int a)
{
    const float dx = x1 - x0, dy = y1 - y0;
    const bool xmaj = fabsf(dx) >= fabsf(dy);
    const float big = xmaj ? fabsf(dx) : fabsf(dy);
    if (big < 0.5f) {
        splat(x0, y0, c, a);
        return;
    }
    const float sx = dx / big, sy = dy / big;  // (a step of 1 px along the major axis)
    float x = x0, y = y0;
    for (int k = 0; k <= (int)big; k++, x += sx, y += sy) {
        const float m = xmaj ? y - 0.5f : x - 0.5f;  // (the minor coordinate)
        const int i = tfd_fl(m), j = xmaj ? tfd_fl(x) : tfd_fl(y);
        const int a1 = (int)(a * (m - i)), a0 = a - a1;
        if (xmaj) {
            tfd_px(j, i, c, a0);
            tfd_px(j, i + 1, c, a1);
            if (wide) {
                tfd_px(j, i - 1, c, a1);
                tfd_px(j, i + 2, c, a0);
            }
        } else {
            tfd_px(i, j, c, a0);
            tfd_px(i + 1, j, c, a1);
            if (wide) {
                tfd_px(i - 1, j, c, a1);
                tfd_px(i + 2, j, c, a0);
            }
        }
    }
}

// a ray from the middle at the angle an (0 = up, clockwise), r0 .. r1 from it
static void ray(float an, float r0, float r1, bool wide, uint16_t c, int a)
{
    const float x0 = x0c(), y0 = y0c(), s = fsin(an), co = fcos(an);
    wline(x0 + s * r0, y0 - co * r0, x0 + s * r1, y0 - co * r1, wide, c, a);
}

// an arc of the radius r round (x, y) from the angle a0 to a1 (0 = up, clockwise): a point each px
static void arc(float x, float y, float r, float a0, float a1, uint16_t c, int a)
{
    const float st = 1.0f / fmaxf(r, 1), cs = cosf(st), sn = sinf(st);
    float ux = fsin(a0), uy = -fcos(a0);
    for (float an = a0; an <= a1; an += st) {
        splat(x + ux * r, y + uy * r, c, a);
        const float t = ux * cs - uy * sn;
        uy = ux * sn + uy * cs;
        ux = t;
    }
}

// a dashed ring of n dashes round the middle (a point each 1.2 px; the turn of each step by a rotation, no sine)
static void dash_ring(float r, int n, uint16_t c, int a)
{
    const float x0 = x0c(), y0 = y0c(), st = 1.2f / fmaxf(r, 1), cs = cosf(st), sn = sinf(st);
    const int pts = (int)(TAU / (2 * n) / st);
    for (int k = 0; k < n; k++) {
        float ux = fsin(k * TAU / n), uy = -fcos(k * TAU / n);
        for (int p = 0; p < pts; p++) {
            splat(x0 + ux * r, y0 + uy * r, c, a);
            const float t = ux * cs - uy * sn;
            uy = ux * sn + uy * cs;
            ux = t;
        }
    }
}

// ---------------------------------------------------------------- the icons (s: the half size; under: the colour
// below the icon, for its holes)
static void icon_tag(float x, float y, float s, uint16_t c, uint16_t under, int a)
{
    // a round tag (an AirTag) with its key ring
    tfd_ring(x + s * 0.62f, y - s * 0.62f, s * 0.38f, fmaxf(1.0f, s * 0.16f), c, a);
    tfd_disc(x - s * 0.08f, y + s * 0.08f, s * 0.82f, c, a);
    tfd_ring(x - s * 0.08f, y + s * 0.08f, s * 0.45f, fmaxf(1.0f, s * 0.14f), under, a);
}
static void icon_rune(float x, float y, float s, uint16_t c, uint16_t under, int a)
{
    // the Bluetooth rune: a staff and two closed arrow heads to the right
    (void)under;
    // (Wu lines: a tfd_line reads each pixel of its box; 1 px wide, 2 px from a half size of 8)
    const bool w = s >= 8;
    const float h = s * 0.95f, k = s * 0.48f, xs = x - s * 0.1f;
    wline(xs, y - h, xs, y + h, w, c, a);
    wline(xs, y - h, x + k, y - h / 2, w, c, a);
    wline(x + k, y - h / 2, x - k, y + h / 2, w, c, a);
    wline(xs, y + h, x + k, y + h / 2, w, c, a);
    wline(x + k, y + h / 2, x - k, y - h / 2, w, c, a);
}
static void icon_wifi(float x, float y, float s, uint16_t c, uint16_t under, int a)
{
    // the WiFi fan: a dot and three arcs up
    (void)under;
    // (arcs of points: a tfd_arc reads each pixel of its box; a second arc 0.8 px out from a half size of 8)
    const float by = y + s * 0.75f;
    tfd_disc(x, by - s * 0.05f, fmaxf(1.2f, s * 0.17f), c, a);
    for (int k = 1; k <= 3; k++) {
        arc(x, by, s * 0.47f * k, -0.79f, 0.79f, c, a);
        if (s >= 8) {
            arc(x, by, s * 0.47f * k + 0.8f, -0.79f, 0.79f, c, a);
        }
    }
}

void draw_licon(int layer, float x, float y, float s, uint16_t c, uint16_t under, int a)
{
    static void (*const ICON[L_N])(float, float, float, uint16_t, uint16_t,
                                   int) = {[L_TRK] = icon_tag, [L_BLE] = icon_rune, [L_WIFI] = icon_wifi};
    ICON[layer % L_N](x, y, s, c, under, a);
}

// the glow of tfd_glow (the light a q^2, q = 1 - d^2 / r^2, that adds) with no division in a pixel: q falls by
// (2 dx + 1) / r^2 from one pixel to the next; only where it gives some light (a q^2 >= 1)
static void halo(float cx, float cy, float r, uint16_t c, int a)
{
    if (a <= 0) {
        return;
    }
    const float ir2 = 1.0f / (r * r), qmin = 1.0f / sqrtf((float)a), rr = r * sqrtf(1 - qmin);
    for (int y = (int)(cy - rr); y <= (int)(cy + rr); y++) {
        const float dy = y + 0.5f - cy, h2 = rr * rr - dy * dy;
        if (h2 <= 0) {
            continue;
        }
        const float hw = sqrtf(h2);
        const int xa = (int)(cx - hw), xb = (int)(cx + hw);
        float dx = xa + 0.5f - cx, q = 1 - (dx * dx + dy * dy) * ir2;
        for (int x = xa; x <= xb; x++, dx += 1) {
            if (q > 0) {
                tfd_pxadd(x, y, c, (int)(a * q * q));
            }
            q -= (2 * dx + 1) * ir2;
        }
    }
}

// a blip of ORB RADAR with the icon of its layer: a glow (big: the glow of the original blips, for the trackers and
// the chosen source; else a small one: a glow costs about 0.4 ms), a disc, a light spot, the icon in the dark
static void blip(int layer, float x, float y, float r, uint16_t c, int a, bool big)
{
    halo(x, y, r * (big ? 2.1f : 1.4f), c, a / 3);
    tfd_disc(x, y, r, c, a);
    tfd_disc(x - r * 0.3f, y - r * 0.3f, r * 0.4f, C_HI, a / 3);
    if (r >= 8) {
        draw_licon(layer, x, y, r * 0.6f, C_BG, c, a);
    }
}

// ---------------------------------------------------------------- the texts of a source
static void label(const ot_tag_t *t, char *out, int n)
{
    if (t->layer == L_TRK) {
        snprintf(out, (size_t)n, "%s", t->type);
    } else if (t->layer == L_WIFI) {
        snprintf(out, (size_t)n, "%s", t->name);
    } else {
        ob_label(t->name, t->type, t->addr, out, n);
    }
}

// the state of a source (the second line of a row, of the details)
static const char *state(const ot_tag_t *t)
{
    if (t->layer == L_TRK) {
        return t->away ? "AWAY FROM OWNER" : t->near ? "OWNER NEAR" : "TRACKER";
    }
    if (t->layer == L_WIFI) {
        return t->own ? "CONNECTED" : t->type;
    }
    return t->name[0] && t->type[0] ? t->type : "BLE DEVICE";
}

static uint16_t col(const ot_tag_t *t)
{
    return t->away ? C_AWAY : t->layer == L_TRK && t->near ? C_DIM : draw_lcol(t->layer);
}

static float fade(const ot_tag_t *t, int64_t now)
{
    const int64_t age = now - t->last_ms;
    return age < OT_STALE ? 1.0f : fmaxf(0.25f, 1.0f - (float)(age - OT_STALE) / (OT_DROP - OT_STALE));
}

// ---------------------------------------------------------------- the still part
// the field, the grid, the range rings, the ticks of the rim: drawn once into a picture (PSRAM)
static uint16_t *s_bg;
static int s_bg_w, s_bg_h;
static int s_full;  // the frames that copy all of the picture (not only the circle)

static void draw_bg(void)
{
    const float x0 = x0c(), y0 = y0c(), R = radius();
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

void draw_free(void)
{
    heap_caps_free(s_bg);  // (the system frees it too: no use of it after the close)
    s_bg = NULL;
}

// the picture into the frame. On a round panel only the circle of the panel: it does not show the rest (a copy of the
// whole frame costs 18 ms, of the circle 14 ms: the frame is in PSRAM). The first two frames, one in each buffer of
// the screen, copy all.
static void still(void)
{
    if (!s_bg || s_bg_w != gfx_w || s_bg_h != gfx_h) {
        heap_caps_free(s_bg);
        s_bg = heap_caps_malloc((size_t)gfx_w * gfx_h * 2, MALLOC_CAP_SPIRAM);
        s_bg_w = gfx_w;
        s_bg_h = gfx_h;
        s_full = 2;
        if (s_bg) {
            draw_bg();
        }
    }
    if (!s_bg) {
        gfx_fill(C_BG);
        return;
    }
    if (s_full > 0 || !gfx_round()) {
        s_full -= s_full > 0;
        memcpy(g_fb, s_bg, (size_t)gfx_w * gfx_h * 2);
        return;
    }
    const float y0 = y0c(), R = gfx_w / 2 + 1;  // (the circle of the panel: gfx_in_circle)
    for (int y = 0; y < gfx_h; y++) {
        const float d = fabsf(y + 0.5f - y0);
        if (d < R) {
            const int hw = (int)sqrtf(R * R - d * d) + 2, xa = tfd_max(0, (int)x0c() - hw);
            const int xb = tfd_min(gfx_w, (int)x0c() + hw);
            memcpy(g_fb + y * gfx_w + xa, s_bg + y * gfx_w + xa, (size_t)(xb - xa) * 2);
        }
    }
}

// ---------------------------------------------------------------- the radar
// a place of the world (m) on the screen: heading up, the user in the middle
static void to_screen(float x, float y, float scale, float *sx, float *sy)
{
    const float dx = x - orb_w.x, dy = y - orb_w.y;
    const float c = cosf(orb_w.head), s = sinf(orb_w.head);
    const float rx = dx * c - dy * s, ry = dx * s + dy * c;  // (turned by -head: the heading goes up)
    *sx = x0c() + rx * scale;
    *sy = y0c() - ry * scale;
}

// the place of a source on the screen (a ring: a fixed angle from its address, so that it does not jump); true = in
// the range
static bool place(const ot_tag_t *t, float scale, float R, float *x, float *y)
{
    const float x0 = x0c(), y0 = y0c();
    if (t->fix) {
        to_screen(t->fx, t->fy, scale, x, y);
        const float dx = *x - x0, dy = *y - y0, d = sqrtf(dx * dx + dy * dy);
        if (d > R - 14) {  // (out of the range: on the rim, in its direction)
            *x = x0 + dx / d * (R - 14);
            *y = y0 + dy / d * (R - 14);
            return false;
        }
        return true;
    }
    const float rr = fminf(t->dist * scale, R - 14);
    const float a = (float)((t->addr[0] * 37 + t->addr[1] * 11 + t->addr[2]) % 360) * TAU / 360;
    *x = x0 + fsin(a) * rr;
    *y = y0 - fcos(a) * rr;
    return t->dist * scale < R - 14;
}

// the label of a blip (text and distance, cut to fit) at the box b (orb_lbl.c placed it)
static void radar_label(const char *txt, const ol_box_t *b)
{
    tfd_text_l(&KF_LABEL, (int)b->x0, (int)b->y1 - 4, txt, C_TEXT, (int)(b->x1 - b->x0) + 1);
}

static void label_text(const ot_tag_t *t, float R, char *out, int n, float *w)
{
    char l[OT_NAME + 12], cut[OT_NAME + 12], nm[OT_NAME];
    label(t, nm, sizeof nm);
    snprintf(l, sizeof l, "%s %.1fm", nm, (double)t->dist);
    snprintf(out, (size_t)n, "%s", tfd_fit(&KF_LABEL, l, (int)(R * 0.6f), cut, sizeof cut));
    *w = (float)ui_text_w(&KF_LABEL, out);
}

// the obstacles of the labels: the user, the title, the status, the ranges, each blip (with its ring when it is the
// chosen source or a tracker away from its owner)
static void label_obstacles(ol_set_t *ls, float R, const int *ord, const float *bx, const float *by, const float *br,
                            int n, int sel)
{
    const float x0 = x0c(), y0 = y0c();
    ol_init(ls, x0, y0, R - 6);
    ol_busy(ls, (ol_box_t){x0 - 16, y0 - 16, x0 + 16, y0 + 16});
    ol_busy(ls, (ol_box_t){x0 - 80, y0 - R * 0.70f - 18, x0 + 80, y0 - R * 0.70f + 38});
    ol_busy(ls, (ol_box_t){x0 - R * 0.75f, y0 + R * 0.62f - 18, x0 + R * 0.75f, y0 + R * 0.62f + 42});
    for (int i = 1; i <= 3; i++) {
        const float d = R * i / 4 * 0.7071f;
        ol_busy(ls, (ol_box_t){x0 + d + 2, y0 - d - 19, x0 + d + 40, y0 - d});
    }
    for (int k = 0; k < n; k++) {
        const float r = br[k] + (ord[k] == sel || orb_w.t[ord[k]].away ? 10 : 0);
        ol_busy(ls, (ol_box_t){bx[k] - r, by[k] - r, bx[k] + r, by[k] + r});
    }
}

// the places of the blips in the order: a blip that is only a ring (its distance, no direction) moves along its ring
// off the blips before it (a step of 24 px, at most 12 tries)
static void blip_places(const int *ord, int n, float scale, float R, float *bx, float *by, float *br, bool *in)
{
    const float x0 = x0c(), y0 = y0c();
    for (int k = 0; k < n; k++) {
        const ot_tag_t *t = &orb_w.t[ord[k]];
        in[k] = place(t, scale, R, &bx[k], &by[k]);
        br[k] = in[k] ? 10 : 7;
        const float rr = hypotf(bx[k] - x0, by[k] - y0), a0 = atan2f(bx[k] - x0, y0 - by[k]);
        for (int j = 1; !t->fix && rr > 4 && j <= 12; j++) {
            bool clear = true;
            for (int i = 0; i < k && clear; i++) {
                const float m = br[i] + br[k] + 2;
                clear = (bx[i] - bx[k]) * (bx[i] - bx[k]) + (by[i] - by[k]) * (by[i] - by[k]) >= m * m;
            }
            if (clear) {
                break;
            }
            const float an = a0 + (j & 1 ? 1 : -1) * ((j + 1) / 2) * 24 / rr;  // (+1, -1, +2, -2 ... steps)
            bx[k] = x0 + fsin(an) * rr;
            by[k] = y0 - fcos(an) * rr;
        }
    }
}

// the brightness of a blip at the angle ang: full just after the sweep passed (sw: the angle of the sweep)
static float lit(float sw, float ang)
{
    const float lag = fmodf(sw - ang + 2 * TAU, TAU) / TAU;
    return 0.55f + 0.45f * (1 - lag) * (1 - lag);
}

static void radar_items(float scale, float R, float sw, int64_t now, int sel, int *rest)
{
    int ord[OT_MAX];
    float bx[OT_MAX], by[OT_MAX], br[OT_MAX];
    bool in[OT_MAX];
    const int n = ot_order(&orb_w, orb_ui.layers, true, CAP, sel, ord, rest);
    const float x0 = x0c(), y0 = y0c(), t_s = (float)now / 1000.0f;
    blip_places(ord, n, scale, R, bx, by, br, in);
    for (int k = n - 1; k >= 0; k--) {  // the rings of the distance and the doubt: the first ones of the order only
        const ot_tag_t *t = &orb_w.t[ord[k]];
        if (k >= RINGS && ord[k] != sel && !t->away) {
            continue;
        }
        const int a = (int)(fade(t, now) * (t->layer == L_BLE ? 90 : 130 + 70 * fsin(t_s * 4 + k)));
        if (t->fix && in[k]) {
            halo(bx[k], by[k], fminf(fmaxf(t->doubt * scale, 12), 34), col(t), a / 3);
        } else if (!t->fix && in[k]) {  // (out of the range: only its blip on the rim)
            dash_ring(t->dist * scale, 24, col(t), a);
        }
    }
    s_nhit = 0;
    for (int k = n - 1; k >= 0; k--) {  // the blips (the first ones of the order on top)
        const ot_tag_t *t = &orb_w.t[ord[k]];
        const float x = bx[k], y = by[k];
        const int a = (int)(255 * fade(t, now) * lit(sw, atan2f(x - x0, y0 - y)) * (in[k] ? 1.0f : 0.6f));
        blip(t->layer, x, y, br[k], col(t), a, t->layer == L_TRK || ord[k] == sel);
        if (t->away) {
            tfd_ring(x, y, 14 + 3 * fsin(t_s * 6), 1.6f, C_AWAY, 220);
        }
        if (t->own) {
            tfd_ring(x, y, 13, 1.4f, C_WHITE, 200);
        }
        if (ord[k] == sel) {
            tfd_ring(x, y, 18 + 2 * fsin(t_s * 5), 2.0f, C_WHITE, 255);
        }
        s_hit[s_nhit].x = x;
        s_hit[s_nhit].y = y;
        s_hit[s_nhit++].i = ord[k];
    }
    // the labels: first the ones that must show (the chosen source, a tracker away from its owner), then the first
    // LABELS ones of the order; a label with no free place is not drawn (its blip stays)
    static ol_set_t ls;  // (about 800 bytes: not on the stack of the app task)
    label_obstacles(&ls, R, ord, bx, by, br, n, sel);
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k < n; k++) {
            const ot_tag_t *t = &orb_w.t[ord[k]];
            const bool must = ord[k] == sel || t->away;
            if (pass == 0 ? !must : must || k >= LABELS) {
                continue;
            }
            char txt[OT_NAME + 12];
            float w;
            ol_box_t b;
            label_text(t, R, txt, sizeof txt, &w);
            if (ol_place(&ls, bx[k], by[k], br[k] + (must ? 8 : 0), w + 2, 18, must, &b)) {
                radar_label(txt, &b);
            }
        }
    }
}

static void radar(int64_t now, int sel, int *rest)
{
    const float x0 = x0c(), y0 = y0c(), R = radius();
    const float range = ORB_RANGES[orb_ui.range % RANGES_N], scale = R / range;
    // the sweep: a bright ray and its fading trail
    const float sw = fmodf((float)now / 1000.0f / SWEEP_S, 1.0f) * TAU;
    for (int i = SWEEP_N; i >= 0; i--) {
        ray(sw - i * 1.08f / SWEEP_N, 12, R - 2, !i, C_GRID, i ? (SWEEP_N - i) * 90 / SWEEP_N : 240);
    }
    // the facing of the start: a small mark on the rim (it turns as the user turns)
    const float fa = -orb_w.head;
    tfd_line(x0 + fsin(fa) * (R - 18), y0 - fcos(fa) * (R - 18), x0 + fsin(fa) * (R - 3), y0 - fcos(fa) * (R - 3), 2.5f,
             C_ORB, 200);
    for (int k = 0; k < rad_trail_n(); k++) {  // the walk: the trail of the user
        float px, py, sx, sy;
        rad_trail(k, &px, &py);
        to_screen(px, py, scale, &sx, &sy);
        if ((sx - x0) * (sx - x0) + (sy - y0) * (sy - y0) < (R - 10) * (R - 10)) {
            splat(sx, sy, C_WHITE, 170 - k);
            splat(sx + 0.8f, sy + 0.5f, C_WHITE, 170 - k);
        }
    }
    radar_items(scale, R, sw, now, sel, rest);
    // the user in the middle: a white arrow up (the heading) in its ring
    tfd_line(x0, y0 + 6, x0, y0 - 9, 2.4f, C_WHITE, 255);
    tfd_line(x0 - 5, y0 - 3, x0, y0 - 10, 2.4f, C_WHITE, 255);
    tfd_line(x0 + 5, y0 - 3, x0, y0 - 10, 2.4f, C_WHITE, 255);
    tfd_ring(x0, y0, 13, 1.0f, C_WHITE, 130);
    char line[16];
    for (int i = 1; i <= 3; i++) {  // (the ranges on the up-right diagonal: clear of the texts in the middle)
        snprintf(line, sizeof line, "%dm", (int)(range * i / 4 + 0.5f));
        const float d = R * i / 4 * 0.7071f;
        tfd_text_l(&KF_LABEL, (int)(x0 + d) + 4, (int)(y0 - d) - 4, line, C_TEXT, 60);
    }
}

// ---------------------------------------------------------------- the list
// the half width of the circle over the rows ya .. yb (at its edge farthest from the middle), less a margin
static float half_w(float ya, float yb, float R)
{
    const float d = fmaxf(fabsf(ya - y0c()), fabsf(yb - y0c()));
    return d < R ? sqrtf(R * R - d * d) - 16 : 0;
}

// a line of text at the base line y is all in the band of the list
static bool in_band(float y)
{
    return y - KF_LABEL.asc >= list_top() && y + 4 <= list_bot();
}

static void row(const ot_tag_t *t, float yc, bool chosen, int64_t now)
{
    const float x0 = x0c(), R = radius(), hw = half_w(yc - 20, yc + 20, R);
    if (hw < 60) {
        return;
    }
    if (chosen) {  // (an orange edge)
        tfd_rrect((int)(x0 - hw) - 2, (int)(yc - 22), (int)(2 * hw) + 4, 44, 22, C_ORB, 230);
    }
    tfd_rrect((int)(x0 - hw), (int)(yc - 20), (int)(2 * hw), 40, 20, C_ROW, 235);
    const float fd = fade(t, now);
    blip(t->layer, x0 - hw + 22, yc, 12, col(t), (int)(255 * fd), false);
    char b[OT_NAME], r[24];
    label(t, b, sizeof b);
    const int xl = (int)(x0 - hw + 42), wl = (int)(2 * hw - 42 - 80), xr = (int)(x0 + hw - 16);
    // (a line of text only when all of it is in the band of the list: the clip of tfdraw does not hold the texts)
    if (in_band(yc - 3)) {
        tfd_text_l(&KF_LABEL, xl, (int)yc - 3, b, t->away ? C_AWAY : C_TEXT, wl);
        snprintf(r, sizeof r, "%s%.1f m", t->fix ? "" : "~", (double)t->dist);
        tfd_text_r(&KF_LABEL, xr, (int)yc - 3, r, C_ORB, 78);
    }
    if (in_band(yc + 14)) {
        tfd_text_l(&KF_LABEL, xl, (int)yc + 14, state(t), t->own ? C_ORB : C_DIM, wl);
        snprintf(r, sizeof r, "%d dBm", (int)lrintf(t->rssi));
        tfd_text_r(&KF_LABEL, xr, (int)yc + 14, r, C_DIM, 78);
    }
}

static void list(int64_t now, int sel)
{
    const float x0 = x0c(), y0 = y0c(), R = radius(), top = list_top(), bot = list_bot();
    int rest;
    s_nlist = ot_order(&orb_w, orb_ui.layers, false, OT_MAX, -1, s_list, &rest);
    const float mx = draw_list_max();
    orb_ui.list_y = fminf(fmaxf(orb_ui.list_y, 0), mx);
    tfd_clip(0, (int)top, gfx_w, (int)bot);
    for (int k = 0; k < s_nlist; k++) {
        const float yc = top + ROW_H / 2 + k * ROW_H - orb_ui.list_y;
        if (yc > top - ROW_H && yc < bot + ROW_H) {
            row(&orb_w.t[s_list[k]], yc, s_list[k] == sel, now);
        }
    }
    tfd_noclip();
    if (mx > 0) {  // (a thin scroll bar on the right, along the rim)
        const float span = mx + (bot - top), a0 = -0.42f + 0.84f * orb_ui.list_y / span;
        tfd_arc(x0, y0, R - 9, 3.0f, a0, a0 + 0.84f * (bot - top) / span, C_TEXT, 170);
    }
}

float draw_list_max(void)
{
    return fmaxf(0, (float)s_nlist * ROW_H - (list_bot() - list_top()));
}

// ---------------------------------------------------------------- the layers
static float card_y(int layer)
{
    return y0c() - CARD_H + 10 + layer * CARD_H;
}

static void layers(void)
{
    static const char *const NAME[L_N] = {"TRACKERS", "BLUETOOTH LE", "WI-FI 2.4 GHZ"};
    const float x0 = x0c(), R = radius();
    char b[24];
    for (int l = 0; l < L_N; l++) {
        const float yc = card_y(l), hw = half_w(yc - 24, yc + 24, R);
        const bool on = orb_ui.layers >> l & 1;
        tfd_rrect((int)(x0 - hw), (int)(yc - 24), (int)(2 * hw), 48, 24, C_ROW, 235);
        blip(l, x0 - hw + 28, yc, 16, draw_lcol(l), on ? 255 : 70, false);
        tfd_text_l(&KF_NAME, (int)(x0 - hw + 54), (int)yc - 2, NAME[l], on ? C_TEXT : C_DIM, (int)(2 * hw - 130));
        snprintf(b, sizeof b, on ? "%d HEARD" : "OFF", rad_count(l));
        tfd_text_l(&KF_LABEL, (int)(x0 - hw + 54), (int)yc + 16, b, C_DIM, (int)(2 * hw - 130));
        // the switch: a pill, its knob right when on
        const int sx = (int)(x0 + hw - 66), sy = (int)yc - 13;
        tfd_rrect(sx, sy, 50, 26, 13, on ? C_GRID : rgb(30, 60, 60), 255);
        tfd_disc(on ? sx + 37 : sx + 13, yc, 10, on ? C_WHITE : C_DIM, 255);
    }
}

int draw_hit_layer(int x, int y)
{
    if (orb_ui.page != P_LAYERS) {
        return -1;
    }
    for (int l = 0; l < L_N; l++) {
        if (fabsf(y - card_y(l)) <= CARD_H / 2 && fabsf(x - x0c()) <= radius() - 10) {
            return l;
        }
    }
    return -1;
}

// ---------------------------------------------------------------- the title, the status
// the title, the name of the page and the page dots
static void title(void)
{
    static const char *const NAME[P_N] = {"RADAR", "LIST", "LAYERS"};
    const float x0 = x0c(), y0 = y0c(), R = radius(), y = y0 - R * 0.70f;
    tfd_text_c(&KF_NAME, (int)x0, (int)y, "WIRELESS RADAR", C_TEXT, (int)R);
    tfd_text_c(&KF_LABEL, (int)x0, (int)y + 20, NAME[orb_ui.page % P_N], C_DIM, (int)R);
    for (int p = 0; p < P_N; p++) {  // (the page dots)
        const float x = x0 + (p - (P_N - 1) / 2.0f) * 14;
        if (p == orb_ui.page) {
            tfd_disc(x, y + 32, 3.5f, C_TEXT, 255);
        } else {
            tfd_ring(x, y + 32, 3.5f, 1.2f, C_DIM, 220);
        }
    }
}

// the hint of the radar when nothing is chosen
static const char *hint(void)
{
    const bool ble = orb_ui.layers & (1u << L_TRK | 1u << L_BLE);
    int rings = 0;
    for (int i = 0; i < orb_w.n; i++) {
        rings += orb_ui.layers >> orb_w.t[i].layer & 1 && !orb_w.t[i].fix;
    }
    return !orb_ui.layers            ? "ALL LAYERS ARE OFF"
           : ble && !orb_ui.ble_ok   ? "BLUETOOTH BUSY"
           : orb_ui.wifi_wait        ? "WI-FI OFF OR BUSY"
           : orb_ui.page == P_LIST   ? "TAP ONE TO SEE IT ON THE RADAR"
           : orb_ui.page == P_LAYERS ? "TAP A LAYER TO SHOW OR HIDE IT"
           : rings                   ? "WALK A LOOP TO PLACE THEM"
                                     : NULL;
}

static int nearest_tracker(void)
{
    int b = -1;
    for (int i = 0; i < orb_w.n; i++) {
        if (orb_w.t[i].layer == L_TRK && (b < 0 || orb_w.t[i].dist < orb_w.t[b].dist)) {
            b = i;
        }
    }
    return b;
}

// the lines at the bottom: the chosen source (with its address), else on the radar the nearest tracker; then the hint
static void status(int sel, int rest)
{
    const float x0 = x0c(), y0 = y0c(), R = radius();
    const int y = (int)status_y(), w = (int)(R * 1.4f);
    char b[64], l[OT_NAME];
    const int show = sel >= 0 ? sel : orb_ui.page == P_RADAR ? nearest_tracker() : -1;
    if (orb_ui.page != P_LAYERS && show >= 0) {
        const ot_tag_t *t = &orb_w.t[show];
        label(t, l, sizeof l);
        snprintf(b, sizeof b, "%s   %s%.1f m", l, t->fix ? "" : "~", (double)t->dist);
        tfd_text_c(&KF_NAME, (int)x0, y, b, col(t), w);
        snprintf(b, sizeof b, "%s  %d dBm", state(t), (int)lrintf(t->rssi));
        tfd_text_c(&KF_LABEL, (int)x0, y + 20, b, C_TEXT, w);
        if (show == sel) {
            ob_addr(t->addr, t->layer != L_WIFI, l);
            snprintf(b, sizeof b, "%s  %s", l, t->fix ? "PLACED" : "DISTANCE ONLY");
            tfd_text_c(&KF_LABEL, (int)x0, y + 37, b, C_DIM, (int)(R * 1.1f));
            return;
        }
    } else if (orb_ui.page == P_RADAR) {
        tfd_text_c(&KF_NAME, (int)x0, y, orb_w.n ? "NO TRACKER NEAR" : "SEARCHING...", C_DIM, w);
    }
    const char *h = hint();
    if (rest > 0 && orb_ui.page == P_RADAR && !h) {
        snprintf(b, sizeof b, "+%d MORE IN THE LIST", rest);
        h = b;
    }
    if (h) {
        tfd_text_c(&KF_LABEL, (int)x0, y + (orb_ui.page == P_RADAR ? 37 : 20), h, C_DIM, (int)(R * 1.1f));
    }
}

int draw_hit_item(int x, int y)
{
    if (orb_ui.page == P_LIST) {
        if (y < list_top() || y > list_bot()) {
            return -1;
        }
        const int k = (int)((y - list_top() + orb_ui.list_y) / ROW_H);
        return k >= 0 && k < s_nlist ? s_list[k] : -1;
    }
    if (orb_ui.page != P_RADAR) {
        return -1;
    }
    int best = -1;
    float bd = 26 * 26;  // (a finger: within 26 px of a blip)
    for (int k = 0; k < s_nhit; k++) {
        const float d = (s_hit[k].x - x) * (s_hit[k].x - x) + (s_hit[k].y - y) * (s_hit[k].y - y);
        if (d < bd) {
            bd = d;
            best = s_hit[k].i;
        }
    }
    return best;
}

void draw_frame(void)
{
    const int64_t now = esp_timer_get_time() / 1000;
    tfd_screen();
    tfd_noclip();
    still();
    const int sel = rad_sel();
    int rest = 0;
    if (orb_ui.page == P_LIST) {
        list(now, sel);
    } else if (orb_ui.page == P_LAYERS) {
        layers();
    } else {
        radar(now, sel, &rest);
    }
    title();
    status(sel, rest);
}
