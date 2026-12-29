// PING: the agents of a computer (Claude Code, OpenCode, any MCP client) get the attention of the user. The MCP server
// runs in the watcher (ping_watch.c), also while another app is open and with the screen off; this file is the screen:
//
// - THE QUESTION: an agent asks and waits. Two options are two buttons (a tap answers). More options are a list: the
//   knob or a tap picks one, a tap on the picked one answers. After a turn of the knob a tap anywhere answers. The ring
//   at the edge is the time that is left. An answer closes the app when the question opened it.
// - THE CARDS (no question waits): the last messages, the newest first, and the card CONNECT with the address and the
//   key of the board. The knob or a swipe to the side goes from card to card.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "tfn/app.h"
#include "tfn/audio.h"
#include "tfn/gfx.h"
#include "tfn/input.h"
#include "tfn/theme.h"
#include "tfn/uikit.h"
#include "tfn/watch.h"
#include "tfn/web.h"
#include "tficon/tficon.h"
#include "ping_box.h"

#define S(v)     ((v) * gfx_w / 466)
#define PI_F     3.14159265f
#define DEAF_MS  600     // a new question: a touch that was for the app before it answers nothing
#define SENT_MS  1600    // the end of a question stays on the screen
#define SURE_MS  4000    // the second tap of NEW KEY
#define AWAKE_MS 120000  // a question keeps the screen on for so long
#define SWIPE_PX 40
#define LINES    9

static box_t *s_box;
static int64_t s_now;
static int s_tx, s_ty;

// ---------------------------------------------------------------- the text of a round screen

typedef struct {
    const kfont_t *f;
    int n, y;  // the lines, the baseline of the first one
    char line[LINES][96];
} para_t;

static float half_at(int y)  // half of the width of the circle at y, with a margin
{
    const float r = gfx_w / 2.0f - S(26), d = (float)y - gfx_h / 2.0f;
    return r * r > d * d ? sqrtf(r * r - d * d) : 0;
}

static int width_of(int top, int bot)  // the width that a line from top to bot can have
{
    const float a = half_at(top), b = half_at(bot);
    return (int)(2 * (a < b ? a : b));
}

// the text into n lines round the middle cy; false = it does not fit
static bool wrap(para_t *p, const char *s, int n, int cy)
{
    const int lh = p->f->line, top = cy - n * lh / 2;
    p->y = top + p->f->asc;
    p->n = 0;
    while (*s) {
        if (p->n == n) {
            return false;
        }
        char *l = p->line[p->n];
        const int w = width_of(top + p->n * lh, top + (p->n + 1) * lh);
        int len = 0, end = 0;  // (end: the last place where the line can break)
        const char *next = s;
        while (*s && *s != '\n') {
            int k = 1;
            while (((unsigned char)s[k] & 0xC0) == 0x80) {
                k++;
            }
            if (len + k >= (int)sizeof p->line[0]) {
                break;
            }
            memcpy(l + len, s, (size_t)k);
            l[len + k] = 0;
            if (*s != ' ' && ui_text_w(p->f, l) > w) {
                break;
            }
            if (*s == ' ') {
                end = len;
                next = s + 1;
            }
            len += k;
            s += k;
        }
        if (!*s || *s == '\n') {
            end = len;
            s += *s == '\n';
        } else if (end) {
            s = next;
        } else {
            end = len;  // (one word that is longer than the line)
            if (!len) {
                return false;
            }
        }
        l[end] = 0;
        p->n++;
    }
    return true;
}

// the largest face whose lines are all between y0 and y1
static void fit(para_t *p, const char *s, int y0, int y1)
{
    const kfont_t *const F[] = {theme_kf(&KF_BIG), theme_kf(&KF_TEXT), theme_kf(&KF_NAME), theme_kf(&KF_LABEL)};
    for (int i = 0; i < 4; i++) {
        p->f = F[i];
        for (int n = 1; n <= LINES && n * F[i]->line <= y1 - y0; n++) {
            if (wrap(p, s, n, (y0 + y1) / 2)) {
                return;
            }
        }
    }
    // (too long: what fits stays, wrap() has its first lines)
}

static void para(const para_t *p, uint16_t c)
{
    for (int i = 0; i < p->n; i++) {
        ui_text_c(p->f, gfx_w / 2, p->y + i * p->f->line, p->line[i], c);
    }
}

// one line round cx in w px: the largest of the faces from first on, cut at its end if it is still too long
static void line_in(int cx, int base, int w, int first, const char *s, uint16_t c)
{
    const kfont_t *const F[] = {theme_kf(&KF_BIG), theme_kf(&KF_TEXT), theme_kf(&KF_NAME), theme_kf(&KF_LABEL)};
    const kfont_t *f = ui_text_fit(F + first, 4 - first, s, w);
    char b[96];
    snprintf(b, sizeof b, "%s", s);
    int n = (int)strlen(b);
    while (n > 3 && ui_text_w(f, b) > w) {
        while (n > 0 && ((unsigned char)b[n - 1] & 0xC0) == 0x80) {
            n--;
        }
        n--;
        snprintf(b + n, sizeof b - (size_t)n, "...");
    }
    ui_text_c(f, cx, base, b, c);
}

static void label(int base, const char *s, uint16_t c)
{
    line_in(gfx_w / 2, base, width_of(base - S(18), base), 3, s, c);
}

typedef struct {
    int x, y, w, h;
} rect_t;
static bool hit(const rect_t *r, int x, int y)
{
    return r->w && ui_hit(x, y, r->x, r->y, r->w, r->h, S(8));
}

static void button(const rect_t *r, const char *s, bool on)
{
    theme_glass_box(r->x, r->y, r->w, r->h, r->h / 2, on ? THEME_GLASS_GOLD : THEME_GLASS_KEY);
    char t[PING_OPT];
    ping_fold(s, t, sizeof t);
    const int mid = r->y + r->h / 2;
    line_in(r->x + r->w / 2, mid + S(8), r->w - S(28), 1, t, theme_role(on ? THEME_R_WHITE : THEME_R_TEXT));
}

// ---------------------------------------------------------------- the question

static struct {
    box_q_t q;  // a copy (id 0 = no question)
    box_q_t *at;
    para_t text;
    char top[PING_WHO + PING_TITLE + 4];
    int sel;  // the picked option, -1 = none
    bool turned;
    bool opened;  // the question opened the app
    int64_t deaf, done;
    char end[2][64];  // what the end shows
    bool good;
} Q;

static void q_layout(void)
{
    char t[PING_TEXT], title[PING_TITLE];
    ping_fold(Q.q.c.text, t, sizeof t);
    ping_fold(Q.q.c.title, title, sizeof title);
    snprintf(Q.top, sizeof Q.top, "%s%s%s", Q.q.c.who, title[0] ? ": " : "", title);
    fit(&Q.text, t, S(88), Q.q.c.n == 2 ? S(268) : S(222));
}

// the oldest question that waits, into Q
static void q_next(void)
{
    box_q_t *best = NULL;
    for (int i = 0; i < BOX_Q; i++) {
        box_q_t *q = &s_box->q[i];
        if (box_get(&q->state) == Q_OPEN && box_picked(q) < 0 && (!best || q->from < best->from)) {
            best = q;
        }
    }
    if (!best) {
        return;
    }
    Q.q = *best;
    if (box_get(&best->state) != Q_OPEN || best->id != Q.q.id) {  // (it ended while we copied it)
        Q.q.id = 0;
        return;
    }
    Q.at = best;
    Q.sel = Q.q.c.n == 2 ? -1 : 0;
    Q.turned = false;
    Q.deaf = s_now + DEAF_MS;
    Q.done = 0;
    q_layout();
}

static void q_end(bool good, const char *big, const char *small)
{
    char t[PING_OPT];
    ping_fold(big, t, sizeof t);
    snprintf(Q.end[0], sizeof Q.end[0], "%s", t);
    snprintf(Q.end[1], sizeof Q.end[1], "%s", small);
    Q.good = good;
    Q.done = s_now + SENT_MS;
}

static void q_answer(int i)
{
    if (box_get(&Q.at->state) != Q_OPEN || Q.at->id != Q.q.id) {
        return;  // (q_update() shows its end)
    }
    box_set(&Q.at->pick, box_pick(Q.q.id, i));
    tfn_web_wake(Q.q.id);
    char to[48];
    snprintf(to, sizeof to, "Sent to %s", Q.q.c.who);
    q_end(true, Q.q.c.opt[i], to);
    sfx_tone(880, 1320, 90, W_TRI, 160);
}

static void q_turn(int d)
{
    const int n = Q.q.c.n, was = Q.sel;
    Q.sel = was < 0 ? (d > 0 ? n - 1 : 0) : was + d < 0 ? 0 : was + d >= n ? n - 1 : was + d;
    Q.turned = true;
    if (Q.sel != was) {
        sfx_tone(700, 700, 12, W_SINE, 60);
    }
}

// the place of option i on the screen; w = 0: it is not there now
static rect_t q_rect(int i)
{
    if (Q.q.c.n == 2) {
        const int w = S(154), gap = S(14);
        return (rect_t){gfx_w / 2 + (i ? gap / 2 : -gap / 2 - w), S(282), w, S(68)};
    }
    const int d = i - Q.sel;
    if (d < -1 || d > 1) {
        return (rect_t){0};
    }
    const int w = d ? S(230) : S(310), h = d ? S(40) : S(60);
    return (rect_t){(gfx_w - w) / 2, S(300) + d * S(54) - h / 2, w, h};
}

static void q_update(void)
{
    if (Q.done) {
        if (s_now >= Q.done) {
            Q.q.id = 0;
            Q.done = 0;
            q_next();
            if (!Q.q.id && Q.opened) {
                app_open(&app_menu);
            }
        }
        return;
    }
    if (box_get(&Q.at->state) != Q_OPEN || Q.at->id != Q.q.id) {
        const bool late = s_now >= Q.q.until - 500;
        q_end(false, late ? "TIME IS OVER" : "NOT NEEDED NOW",
              late                                 ? "The agent goes on without you"
              : Q.at->id == Q.q.id && Q.at->why[0] ? Q.at->why
                                                   : "The agent left");
    }
}

static void q_tap(int x, int y)
{
    if (Q.done || s_now < Q.deaf) {
        return;
    }
    for (int i = 0; i < Q.q.c.n; i++) {
        const rect_t r = q_rect(i);
        if (!hit(&r, x, y)) {
            continue;
        }
        if (Q.q.c.n == 2 || i == Q.sel) {
            q_answer(i);
        } else {
            q_turn(i - Q.sel);
            Q.turned = false;  // (a finger picks: only a tap on the option answers)
        }
        return;
    }
    if (Q.turned) {
        q_answer(Q.sel);
    }
}

static void q_render(void)
{
    const int cx = gfx_w / 2;
    if (Q.done) {
        const uint16_t c = theme_role(Q.good ? THEME_R_OK : THEME_R_TEXT_2);
        ui_ring(cx, cx, gfx_w / 2 - S(12), S(6), c, 255);
        line_in(cx, cx, S(360), 0, Q.end[0], theme_role(THEME_R_TEXT));
        label(cx + S(44), Q.end[1], theme_role(THEME_R_TEXT_2));
        return;
    }
    const int64_t left = Q.q.until > s_now ? Q.q.until - s_now : 0;
    const float part = (float)left / (float)(Q.q.until - Q.q.from);
    const uint16_t hot = theme_role(Q.q.c.urgent ? THEME_R_BAD : left < 15000 ? THEME_R_WARN : THEME_R_GOLD);
    const float r = gfx_w / 2.0f - S(12);
    ui_ring(cx, cx, (int)r, S(6), theme_role(THEME_R_TRACK), 255);
    if (part > 0.003f) {
        tfd_arc(cx, cx, r, S(7), -PI_F / 2, -PI_F / 2 + 2 * PI_F * (part > 1 ? 1 : part), hot, 256);
    }
    label(S(70), Q.top, hot);
    para(&Q.text, theme_role(THEME_R_TEXT));
    for (int i = 0; i < Q.q.c.n; i++) {
        const rect_t b = q_rect(i);
        if (!b.w) {
            continue;
        }
        if (Q.q.c.n == 2 || i == Q.sel) {
            button(&b, Q.q.c.opt[i], i == Q.sel);
        } else {
            char t[PING_OPT];
            ping_fold(Q.q.c.opt[i], t, sizeof t);
            line_in(cx, b.y + b.h / 2 + S(7), b.w, 2, t, theme_role(THEME_R_TEXT_2));
        }
    }
    char t[32];
    const int s = (int)((left + 999) / 1000);
    if (Q.q.c.n == 2) {
        snprintf(t, sizeof t, "%d:%02d", s / 60, s % 60);
        label(S(396), t, theme_role(THEME_R_TEXT_2));
    } else {
        snprintf(t, sizeof t, "%d / %d", Q.sel + 1, Q.q.c.n);
        label(S(416), t, theme_role(THEME_R_TEXT_2));
    }
}

// ---------------------------------------------------------------- the cards

static struct {
    int n, at;  // the messages; the card: 0 = CONNECT, 1 = the newest message, ...
    uint32_t rev;
    box_log_t m;
    para_t text;
    char url[64], key[24];
    bool show;  // the key shows
    int64_t sure;
    rect_t b;
} C;

static void card_set(int at)
{
    C.n = (int)(box_get(&s_box->n) < BOX_LOG ? box_get(&s_box->n) : BOX_LOG);
    C.at = at < 0 ? 0 : at > C.n ? C.n : at;
    C.rev = box_get(&s_box->rev);
    C.show = false;
    C.sure = 0;
    C.key[0] = 0;
    if (C.at) {
        C.m = s_box->log[(box_get(&s_box->n) - (uint32_t)C.at) % BOX_LOG];
        fit(&C.text, C.m.text, S(110), C.m.kind == LOG_NOTIFY ? S(350) : S(290));
    } else {
        tfn_web_url(C.url, sizeof C.url);
    }
}

static void card_go(int d)
{
    const int was = C.at;
    card_set(C.at + d);
    if (C.at != was) {
        sfx_tone(700, 700, 12, W_SINE, 60);
    }
}

static const char *state(void)  // why no agent can come, or NULL
{
    const int s = watch_service_state();
    return s == WATCH_SVC_USER_OFF ? "STOPPED IN SETUP"
           : s != WATCH_SVC_RUNS   ? "NOT RUNNING"
           : !C.url[0]             ? "NO WI-FI"
                                   : NULL;
}

static void card_tap(int x, int y)
{
    if (C.at || !hit(&C.b, x, y)) {
        return;
    }
    if (!C.show) {
        C.show = tfn_web_key(C.key, sizeof C.key) > 0;
    } else if (s_now >= C.sure) {
        C.sure = s_now + SURE_MS;  // (NEW KEY: the agents with the old key cannot call any more, so a second tap)
    } else {
        C.sure = 0;
        tfn_web_key_new();
        tfn_web_key(C.key, sizeof C.key);
    }
    sfx_tone(900, 900, 25, W_SINE, 90);
}

static void ago(char *b, size_t n, int64_t ms)
{
    const int m = (int)(ms / 60000);
    m < 1 ? snprintf(b, n, "now") : m < 60 ? snprintf(b, n, "%d min ago", m) : snprintf(b, n, "%d h ago", m / 60);
}

static void connect_render(void)
{
    const uint16_t text = theme_role(THEME_R_TEXT), dim = theme_role(THEME_R_TEXT_2);
    const int cx = gfx_w / 2;
    const char *bad = state();
    line_in(cx, S(84), S(200), 0, "PING", theme_role(THEME_R_GOLD));
    label(S(114), bad ? bad : "READY FOR YOUR AGENTS", theme_role(bad ? THEME_R_WARN : THEME_R_OK));
    if (!C.show) {
        static para_t p;
        if (!p.f || p.f != theme_kf(&KF_LABEL)) {  // (once; again after a change of the theme)
            p.f = theme_kf(&KF_LABEL);
            for (int n = 2; n <= LINES && !wrap(&p,
                                                "Open the page of this board on your computer: APPS, then "
                                                "CONNECT AGENTS. Or show the key here.",
                                                n, S(200));
                 n++) {
            }
        }
        para(&p, dim);
    } else {
        char k[2][12];
        snprintf(k[0], sizeof k[0], "%.9s", C.key);
        snprintf(k[1], sizeof k[1], "%s", C.key + 10);
        line_in(cx, S(172), S(360), 2, C.url, dim);
        line_in(cx, S(226), S(360), 0, k[0], text);
        line_in(cx, S(266), S(360), 0, k[1], text);
    }
    C.b = (rect_t){cx - S(110), S(300), S(220), S(64)};
    button(&C.b, !C.show ? "SHOW KEY" : s_now < C.sure ? "TAP AGAIN" : "NEW KEY", s_now < C.sure);
}

static void message_render(void)
{
    char t[64], when[24];
    ago(when, sizeof when, s_now - C.m.at);
    snprintf(t, sizeof t, "%s, %s", C.m.who, when);
    label(S(84), t, theme_role(C.m.urgent ? THEME_R_BAD : THEME_R_GOLD));
    para(&C.text, theme_role(THEME_R_TEXT));
    if (C.m.kind != LOG_NOTIFY) {
        const bool yes = C.m.kind == LOG_ANSWER;
        line_in(gfx_w / 2, S(340), S(280), 1,
                yes                     ? C.m.answer
                : C.m.kind == LOG_WAITS ? "WAITS"
                : C.m.answer[0]         ? C.m.answer
                                        : "NO ANSWER",
                theme_role(yes ? THEME_R_OK : THEME_R_TEXT_2));
    }
}

static void card_render(void)
{
    C.at ? message_render() : connect_render();
    for (int i = 0; i <= C.n && C.n; i++) {
        ui_circle(gfx_w / 2 + (2 * i - C.n) * S(9), S(420), S(4), theme_role(i == C.at ? THEME_R_GOLD : THEME_R_TRACK),
                  255);
    }
}

// ---------------------------------------------------------------- the app

static void enter(int64_t now)
{
    s_now = now;
    s_box = tfn_shared(sizeof *s_box);
    memset(&Q, 0, sizeof Q);
    memset(&C, 0, sizeof C);
    if (!s_box) {
        return;
    }
    q_next();
    Q.opened = Q.q.id && !strcmp(app_launch_arg(), "ask");
    card_set(1);
}

static void input(const input_event_t *ev)
{
    if (!s_box) {
        return;
    }
    if (ev->kind == IN_DOWN) {
        s_tx = ev->x;
        s_ty = ev->y;
    } else if (ev->kind == IN_TAP) {
        Q.q.id ? q_tap(ev->x, ev->y) : card_tap(ev->x, ev->y);
    } else if (ev->kind == IN_UP && !Q.q.id) {
        const int dx = ev->x - s_tx, dy = ev->y - s_ty;
        if (dx * dx > SWIPE_PX * SWIPE_PX && dx * dx > 2 * dy * dy) {
            card_go(dx < 0 ? 1 : -1);
        }
    }
}

static void update(int64_t now)
{
    s_now = now;
    if (!s_box) {
        return;
    }
    const int d = input_wheel(), push = input_wheel_presses();
    if (!Q.q.id) {
        q_next();
    }
    if (Q.q.id) {
        q_update();
        if (Q.q.id && !Q.done && now >= Q.deaf) {
            if (d) {
                q_turn(d);
            }
            if (push && Q.sel >= 0) {
                q_answer(Q.sel);
            }
        }
        return;
    }
    if (d) {
        card_go(d);
    }
    if (box_get(&s_box->rev) != C.rev) {
        card_set(C.at || !C.show ? 1 : 0);  // (a new message shows, but not while the user reads the key)
    }
}

static void render(int64_t now)
{
    (void)now;
    tfd_screen();
    gfx_fill(theme_role(THEME_R_BG));
    if (!s_box) {
        label(gfx_h / 2, "NO MEMORY", theme_role(THEME_R_BAD));
    } else if (Q.q.id) {
        q_render();
    } else {
        card_render();
    }
}

static bool awake(void)
{
    // (a question can wait for an hour: after some time the screen goes off as always, and the question is there again
    // when the user wakes the board)
    return Q.q.id && s_now - Q.q.from < AWAKE_MS;
}

// the icon: a bell of a desk with its sound
static void icon(int x, int y, int size)
{
    tfi_begin(x, y, size);
    const tfi_box_t b = tfi_tile(x, y, size, tfi_hex(0x2c7a6b), tfi_hex(0x123b3a));
    const float u = b.w / 100.0f, cx = b.x + b.w / 2.0f, cy = b.y + b.h * 0.62f, ph = tfi_ph(2.0f);
    const uint16_t gold = tfi_hex(0xffd166), dark = tfi_hex(0xc98f1b);
    for (int i = 0; i < 2; i++) {
        const float p = ph + i * 0.5f - (ph + i * 0.5f >= 1 ? 1 : 0);
        const int a = tfi_qa((int)(230 * (1 - p)), 8);
        tfd_arc(cx, cy, (34 + 16 * p) * u, 4 * u, -PI_F * 0.78f, -PI_F * 0.22f, tfi_hex(0xd9fff4), a);
    }
    for (int k = 0; k < 24; k++) {  // (the dome: half a disc of lines)
        const float a = PI_F * (k + 0.5f) / 24, c = fcos(a), s = fsin(a);
        tfd_line(cx - c * 24 * u, cy - s * 24 * u, cx + c * 24 * u, cy - s * 24 * u, 4 * u, gold, 256);
    }
    tfd_line(cx - 28 * u, cy + 5 * u, cx + 28 * u, cy + 5 * u, 8 * u, dark, 256);
    tfd_disc(cx, cy - 27 * u, 4.5f * u, dark, 256);
    tfi_end();
}

const app_t app_ping = {
        .name = "PING",
        .landscape = true,
        .round_fit = true,
        .round = APP_ROUND_HI,
        .wheel = true,
        .enter = enter,
        .input = input,
        .update = update,
        .render = render,
        .awake = awake,
        .draw_icon = icon,
};
