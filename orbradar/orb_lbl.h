#pragma once
// THE LABELS OF THE RADAR of ORB RADAR: where the label of a blip goes so that no text covers another text, a blip,
// the user or the texts of the screen. A greedy placement: the labels that must show first (the chosen source, a
// tracker away from its owner), then the others in their order; each label tries the right of its blip, the left,
// above, below, the 4 corners, then the 4 sides farther out; a label with no free place inside the circle is not
// drawn (a label that must show takes the first place inside the circle). Plain C with no OS calls (tests/unit/test_orb_lbl.c).
#include <stdbool.h>

#define OL_MAX   48  // the boxes that a set holds (the obstacles and the labels placed)
#define OL_GAP   4   // px between a blip and its label
#define OL_TRIES 12  // the places that a label tries

typedef struct {
    float x0, y0, x1, y1;  // x0 <= x < x1, y0 <= y < y1
} ol_box_t;

typedef struct {
    ol_box_t b[OL_MAX];
    int n;
    float cx, cy, r;  // the circle that holds the labels
} ol_set_t;

void ol_init(ol_set_t *s, float cx, float cy, float r);
// an obstacle (a blip, the user, a text of the screen); false when the set is full
bool ol_busy(ol_set_t *s, ol_box_t b);
// The place of a label of w x h px next to the blip of radius rd at (x, y): true and its box in *out (the box joins
// the set). must: when no place is free, the first one inside the circle.
bool ol_place(ol_set_t *s, float x, float y, float rd, float w, float h, bool must, ol_box_t *out);
