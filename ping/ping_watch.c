// The background part of PING (tfn/watch.h): the MCP server at http://<board>/x/ping. It runs while another app is open
// and with the screen off, and only when a request comes (tfn/web.h). The protocol is in ping_mcp.c.
#include <stdio.h>
#include <string.h>
#include "esp_timer.h"
#include "tfn/notify.h"
#include "tfn/watch.h"
#include "tfn/web.h"
#include "ping_box.h"

#define CLOSED_MS 10000  // the notice of a question that is answered or taken back goes after this time

static box_t *s_box;
static mcp_call_t s_call;
static char s_out[4096];

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void log_add(uint32_t id, int kind, const mcp_call_t *c, uint32_t notice)
{
    box_log_t *l = &s_box->log[s_box->n % BOX_LOG];
    memset(l, 0, sizeof *l);
    l->id = id;
    l->kind = kind;
    l->notice = notice;
    snprintf(l->call, sizeof l->call, "%s", c->id);
    l->at = now_ms();
    l->urgent = c->urgent;
    snprintf(l->who, sizeof l->who, "%s", c->who);
    ping_fold(c->text, l->text, sizeof l->text);
    box_set(&s_box->n, s_box->n + 1);
    box_set(&s_box->rev, s_box->rev + 1);
}

static void log_end(uint32_t id, int kind, const char *answer)
{
    for (int i = 0; i < BOX_LOG; i++) {
        box_log_t *l = &s_box->log[i];
        if (l->kind == LOG_WAITS && l->id == id) {
            ping_fold(answer, l->answer, sizeof l->answer);
            l->kind = kind;
            box_set(&s_box->rev, s_box->rev + 1);
        }
    }
}

static void answer(uint32_t id, const mcp_call_t *c, const char *text, bool error)
{
    mcp_result(c, text, error, s_out, sizeof s_out);
    tfn_web_answer(id, 200, "application/json", s_out);
}

// the notice of a message; 0 = the board refused it
static uint32_t alert(const mcp_call_t *c, uint32_t flags)
{
    char title[PING_WHO + PING_TITLE + 4], text[PING_TEXT], top[PING_TITLE];
    ping_fold(c->title, top, sizeof top);
    snprintf(title, sizeof title, "%s%s%s", c->who, top[0] ? ": " : "", top);
    ping_fold(c->text, text, sizeof text);
    // (each one has a sound. calm: in DO NOT DISTURB a message stays dark and a question opens with no sound)
    return tfn_notify_alert(title, text, flags & TFN_NOTIFY_OPEN ? "ask" : "",
                            flags | TFN_NOTIFY_WAKE | TFN_NOTIFY_SOUND | (c->urgent ? 0 : TFN_NOTIFY_CALM));
}

#define REFUSED                                                                                                        \
    "The board refused the notice: its user turned the notices of PING off, or there were 30 in the last hour. Go on " \
    "without it."

static void ask(uint32_t id, const mcp_call_t *c)
{
    box_q_t *q = NULL;
    for (int i = 0; i < BOX_Q && !q; i++) {
        q = box_get(&s_box->q[i].state) == Q_FREE ? &s_box->q[i] : NULL;
    }
    if (!q) {
        answer(id, c, "Other questions wait for the user already. Try again later.", true);
        return;
    }
    const uint32_t notice = alert(c, TFN_NOTIFY_OPEN);
    if (!notice) {
        answer(id, c, REFUSED, true);
        return;
    }
    q->id = id;
    q->notice = notice;
    q->from = now_ms();
    q->until = q->from + c->secs * 1000LL;
    q->c = *c;
    q->why[0] = 0;
    if (!tfn_web_hold(id, (uint32_t)c->secs * 1000)) {
        tfn_notify_end(notice, 0);
        return;
    }
    log_add(id, LOG_WAITS, c, notice);
    box_set(&q->state, Q_OPEN);  // (last: the app reads it now)
}

// The client does not need the answer any more, for example because the user answered in the chat
static void cancel(const mcp_call_t *c)
{
    for (int i = 0; i < BOX_Q; i++) {
        box_q_t *q = &s_box->q[i];
        if (box_get(&q->state) != Q_FREE && !strcmp(q->c.id, c->id)) {
            ping_fold(c->text[0] ? c->text : "The agent took it back", q->why, sizeof q->why);
            tfn_web_wake(q->id);  // (held() ends it)
        }
    }
    // (a message: its notice goes, for example "answer in the chat" after the answer)
    for (int i = 0; i < BOX_LOG; i++) {
        const box_log_t *l = &s_box->log[i];
        if (l->kind == LOG_NOTIFY && !strcmp(l->call, c->id)) {
            tfn_notify_end(l->notice, 0);
        }
    }
}

// a question that waits: a choice is there, its time is over, its client took it back or went away
static void held(const tfn_web_req_t *r)
{
    box_q_t *q = NULL;
    for (int i = 0; i < BOX_Q; i++) {
        if (s_box->q[i].id == r->id && box_get(&s_box->q[i].state) != Q_FREE) {
            q = &s_box->q[i];
        }
    }
    const int pick = q ? box_picked(q) : -1;
    if (!q || (r->event == TFN_WEB_WAKE && pick < 0 && !q->why[0])) {
        return;
    }
    char text[PING_OPT + 96];
    // (a choice at the last moment counts too)
    const char *opt = pick >= 0 && pick < q->c.n ? q->c.opt[pick] : NULL;
    if (opt) {
        snprintf(text, sizeof text, "The user chose: %s", opt);
    } else if (q->why[0]) {
        snprintf(text, sizeof text, "Cancelled");
    } else {
        snprintf(text, sizeof text, "No answer in %d seconds. The user can be away: this is not a yes and not a no.",
                 q->c.secs);
    }
    if (opt || q->why[0] || r->event == TFN_WEB_GONE) {
        tfn_notify_end(q->notice, CLOSED_MS);  // (a question with no answer in its time stays in the list)
    }
    log_end(r->id, opt ? LOG_ANSWER : LOG_NONE, opt ? opt : q->why);
    if (r->event != TFN_WEB_GONE) {
        answer(r->id, &q->c, text, false);
    }
    box_set(&q->state, Q_FREE);
}

static void request(const tfn_web_req_t *r)
{
    if (r->event != TFN_WEB_REQUEST) {
        held(r);
        return;
    }
    const mcp_in_t in = {.verb = r->verb,
                         .body = r->body,
                         .len = r->len,
                         .agent = r->agent,
                         .version = r->version,
                         .method = r->method,
                         .name = r->name};
    int status = 200;
    uint32_t notice;
    switch (mcp_read(&in, &s_call, &status, s_out, sizeof s_out)) {
    case MCP_NOTIFY:
        notice = alert(&s_call, 0);
        if (notice) {
            log_add(r->id, LOG_NOTIFY, &s_call, notice);
            answer(r->id, &s_call, "The message is on the board of the user.", false);
        } else {
            answer(r->id, &s_call, REFUSED, true);
        }
        break;
    case MCP_ASK:
        ask(r->id, &s_call);
        break;
    case MCP_CANCEL:
        cancel(&s_call);
        tfn_web_answer(r->id, status, NULL, NULL);
        break;
    default:
        tfn_web_answer(r->id, status, "application/json", s_out[0] ? s_out : NULL);
        break;
    }
}

static void init(void)
{
    s_box = tfn_shared(sizeof *s_box);
    if (s_box) {
        // (a new start of the watcher, for example after its service was stopped: the old requests are gone)
        for (int i = 0; i < BOX_Q; i++) {
            box_set(&s_box->q[i].state, Q_FREE);
        }
        tfn_web_serve("mcp", request);
    }
}

// (a watcher must have a check: nothing to look at here)
static void check(void)
{
}

const watch_t watch_ping = {60, init, check};
