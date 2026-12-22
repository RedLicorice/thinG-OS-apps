// The labels of the radar of ORB RADAR (see orb_lbl.h).
#include "orb_lbl.h"

void ol_init(ol_set_t *s, float cx, float cy, float r)
{
    s->n = 0;
    s->cx = cx;
    s->cy = cy;
    s->r = r;
}

bool ol_busy(ol_set_t *s, ol_box_t b)
{
    if (s->n == OL_MAX) {
        return false;
    }
    s->b[s->n++] = b;
    return true;
}

static bool overlap(const ol_box_t *a, const ol_box_t *b)
{
    return a->x0 < b->x1 && b->x0 < a->x1 && a->y0 < b->y1 && b->y0 < a->y1;
}

// the 4 corners of the box are inside the circle
static bool inside(const ol_set_t *s, const ol_box_t *b)
{
    const float xs[2] = {b->x0, b->x1}, ys[2] = {b->y0, b->y1};
    for (int i = 0; i < 4; i++) {
        const float dx = xs[i & 1] - s->cx, dy = ys[i >> 1] - s->cy;
        if (dx * dx + dy * dy > s->r * s->r) {
            return false;
        }
    }
    return true;
}

static bool free_box(const ol_set_t *s, const ol_box_t *b)
{
    for (int k = 0; k < s->n; k++) {
        if (overlap(b, &s->b[k])) {
            return false;
        }
    }
    return true;
}

bool ol_place(ol_set_t *s, float x, float y, float rd, float w, float h, bool must, ol_box_t *out)
{
    // (right, left, above, below; then the 4 corners; then the 4 sides again, one more gap away)
    const float d = rd + OL_GAP, e = d + 2 * OL_GAP + h;
    const ol_box_t c[OL_TRIES] = {
            {x + d, y - h / 2, x + d + w, y + h / 2},  {x - d - w, y - h / 2, x - d, y + h / 2},
            {x - w / 2, y - d - h, x + w / 2, y - d},  {x - w / 2, y + d, x + w / 2, y + d + h},
            {x + d, y - d - h, x + d + w, y - d},      {x - d - w, y - d - h, x - d, y - d},
            {x + d, y + d, x + d + w, y + d + h},      {x - d - w, y + d, x - d, y + d + h},
            {x + e, y - h / 2, x + e + w, y + h / 2},  {x - e - w, y - h / 2, x - e, y + h / 2},
            {x - w / 2, y - e - h, x + w / 2, y - e},  {x - w / 2, y + e, x + w / 2, y + e + h},
    };
    int first_in = -1;
    for (int k = 0; k < OL_TRIES; k++) {
        if (!inside(s, &c[k])) {
            continue;
        }
        first_in = first_in < 0 ? k : first_in;
        if (free_box(s, &c[k])) {
            *out = c[k];
            ol_busy(s, c[k]);  // (a full set: the label still shows, the next ones may cover it)
            return true;
        }
    }
    if (!must || first_in < 0) {
        return false;
    }
    *out = c[first_in];
    ol_busy(s, c[first_in]);
    return true;
}
