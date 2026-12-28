// See reps.h.
#include "reps.h"

#include <math.h>
#include <string.h>

#define SMOOTH   (REPS_HZ * 32 / 100)  // the half width of the smoothing: steps and jolts go away
#define DRIFT    (REPS_HZ * 3)         // the half width of the mean that goes away (the gravity, the drift)
#define LAG_MIN  (REPS_HZ * 9 / 10)    // the fastest repetition: 0.9 s
#define LAG_MAX  (REPS_HZ * 7)         // the slowest one: 7 s
#define PEAK_MIN 0.45f                 // a peak below this part of the usual peak is no repetition
#define LONGER   1.5f                  // a set that runs: a longer period is two repetitions taken for one
#define GAP      70                    // the shortest time between two repetitions, % of the period
#define MOVE_MIN 0.012f                // g x s: a smaller speed is the body that stands or breathes (0.12 m/s)

// d[i] = the mean of s in i - half .. i + half (cut at the ends)
static void box(const float *s, float *d, int n, int half)
{
    float sum = 0;
    int lo = 0, hi = 0;  // the sum has lo .. hi - 1
    for (int i = 0; i < n; i++) {
        const int h = i + half + 1 < n ? i + half + 1 : n, l = i - half > 0 ? i - half : 0;
        while (hi < h) {
            sum += s[hi++];
        }
        while (lo < l) {
            sum -= s[lo++];
        }
        d[i] = sum / (float)(h - l);
    }
}

// one axis: smooth, no mean, integrated, no drift -> v
static void speed(const float (*a)[3], int axis, int n, float *v, float *t)
{
    float mean = 0;
    for (int i = 0; i < n; i++) {
        mean += a[i][axis];
    }
    mean /= (float)n;
    for (int i = 0; i < n; i++) {
        t[i] = a[i][axis] - mean;
    }
    box(t, v, n, SMOOTH);
    box(v, t, n, DRIFT);
    float sum = 0;
    for (int i = 0; i < n; i++) {
        sum += (v[i] - t[i]) / REPS_HZ;
        v[i] = sum;
    }
    box(v, t, n, DRIFT);
    for (int i = 0; i < n; i++) {
        v[i] -= t[i];
    }
}

// the autocorrelation of s at the lag, -1..1
static float corr(const float *s, int n, int lag)
{
    float xy = 0, xx = 1e-9f, yy = 1e-9f;
    for (int i = 0; i + lag < n; i += 3) {  // (the signal is smooth: each third sample is enough)
        xy += s[i] * s[i + lag];
        xx += s[i] * s[i];
        yy += s[i + lag] * s[i + lag];
    }
    return xy / sqrtf(xx * yy);
}

// the peaks of s, each the highest one within gap samples; their number, and the first and the last in *r
static int peaks(const float *s, int n, int gap, float min, float *mean, reps_t *r)
{
    int k = 0;
    *mean = 0;
    for (int i = 1; i + 1 < n; i++) {
        if (s[i] < min || s[i] < s[i - 1] || s[i] <= s[i + 1]) {
            continue;
        }
        bool top = true;
        for (int j = i - gap > 0 ? i - gap : 0; top && j < n && j <= i + gap; j++) {
            top = s[j] < s[i] || (s[j] == s[i] && j >= i);
        }
        if (top) {
            if (!k++) {
                r->first = i;
            }
            r->last = i;
            *mean += s[i];
        }
    }
    *mean /= k ? (float)k : 1;
    return k;
}

// the peaks that are not much lower than the usual one
static int usual(const float *s, int n, int gap, float rms, reps_t *r)
{
    float mean;
    peaks(s, n, gap, 0.6f * rms, &mean, r);
    return peaks(s, n, gap, PEAK_MIN * mean, &mean, r);
}

reps_t reps_count(const float (*a)[3], int n, float near, float *work)
{
    reps_t r = {0};
    if (n < 3 * LAG_MIN) {
        return r;
    }
    // the speed of each axis; the scratch of an axis is the place of the next one, the last one uses a line below
    float *v[3] = {work, work + n, work + 2 * n};
    static float tmp[REPS_MAX];
    if (n > REPS_MAX) {
        a += n - REPS_MAX;
        n = REPS_MAX;
    }
    for (int k = 0; k < 3; k++) {
        speed(a, k, n, v[k], tmp);
    }

    // the axis with the most movement: the first eigenvector of the covariance (power iteration)
    float c[3][3] = {{0}};
    for (int i = 0; i < 3; i++) {
        for (int j = i; j < 3; j++) {
            for (int q = 0; q < n; q++) {
                c[i][j] += v[i][q] * v[j][q];
            }
            c[j][i] = c[i][j];
        }
    }
    int big = c[1][1] > c[0][0] ? 1 : 0;
    big = c[2][2] > c[big][big] ? 2 : big;
    float e[3] = {c[big][0], c[big][1], c[big][2]};
    for (int it = 0; it < 12; it++) {
        float m[3], len = 1e-12f;
        for (int i = 0; i < 3; i++) {
            m[i] = c[i][0] * e[0] + c[i][1] * e[1] + c[i][2] * e[2];
            len += m[i] * m[i];
        }
        len = sqrtf(len);
        for (int i = 0; i < 3; i++) {
            e[i] = m[i] / len;
        }
    }
    float *s = v[0], pow = 0;
    for (int i = 0; i < n; i++) {
        s[i] = e[0] * v[0][i] + e[1] * v[1][i] + e[2] * v[2][i];
        pow += s[i] * s[i];
    }
    const float rms = sqrtf(pow / (float)n);
    if (rms < MOVE_MIN) {
        return r;
    }

    // the time of one repetition: the first top of the autocorrelation that is nearly as high as the highest one
    float *ac = v[1], best = 0;
    int max = n * 2 / 3 < LAG_MAX ? n * 2 / 3 : LAG_MAX;
    if (near > 0 && near * LONGER < max) {
        max = (int)(near * LONGER);
    }
    for (int l = LAG_MIN - 1; l <= max; l++) {
        ac[l] = corr(s, n, l);
    }
    for (int l = LAG_MIN; l < max; l++) {
        if (ac[l] >= ac[l - 1] && ac[l] > ac[l + 1] && ac[l] > best) {
            best = ac[l];
        }
    }
    int lag = 0;
    for (int l = LAG_MIN; l < max && !lag; l++) {
        if (ac[l] >= ac[l - 1] && ac[l] > ac[l + 1] && ac[l] >= 0.85f * best) {
            lag = l;
        }
    }
    if (!lag || best <= 0) {
        return r;
    }
    r.period = (float)lag;
    r.quality = ac[lag];

    // the peaks, both ways round (the axis has no sign). A set can hide its first or its last peak at the
    // edge on one of them: the way with more peaks is right.
    const int gap = lag * GAP / 100;
    reps_t up = r, dn = r;
    up.count = usual(s, n, gap, rms, &up);
    for (int i = 0; i < n; i++) {
        s[i] = -s[i];
    }
    dn.count = usual(s, n, gap, rms, &dn);
    return dn.count > up.count ? dn : up;
}
