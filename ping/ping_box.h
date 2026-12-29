#pragma once
// The shared memory of PING (tfn/web.h tfn_shared): the watcher (ping_watch.c) writes the questions and the messages,
// the app (app_ping.c) shows them and writes the choice of the user.
#include "ping_mcp.h"
#include <stdint.h>

#define BOX_Q   3  // the questions that can wait (one web request of TFN_WEB_MAX stays free for a notify)
#define BOX_LOG 8  // the last messages

// the state of a question: only the watcher writes it
enum {
    Q_FREE,
    Q_OPEN
};
typedef struct {
    uint32_t id;  // the web request that waits
    uint32_t state;
    uint32_t pick;        // only the app writes it: the choice of the user (box_pick), 0 = none
    int64_t from, until;  // ms of esp_timer
    mcp_call_t c;
    uint32_t notice;       // its notice in the list of the board
    char why[PING_TITLE];  // the client took it back: why (before the state goes to Q_FREE)
} box_q_t;

enum {
    LOG_NOTIFY,
    LOG_WAITS,  // a question that waits
    LOG_ANSWER,
    LOG_NONE  // a question with no answer here (answer: why, can be empty)
};
typedef struct {
    uint32_t id;  // the web request of a question
    int kind;
    int64_t at;  // ms of esp_timer
    char who[PING_WHO], text[PING_TEXT], answer[PING_OPT];
    bool urgent;
    uint32_t notice;     // its notice in the list of the board
    char call[PING_ID];  // the id of the request of the client
} box_log_t;

typedef struct {
    box_q_t q[BOX_Q];
    box_log_t log[BOX_LOG];
    uint32_t n;    // the messages since the start (the last one is at (n - 1) % BOX_LOG)
    uint32_t rev;  // it goes up after each change of a message
} box_t;

static inline uint32_t box_get(const uint32_t *p)
{
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}
static inline void box_set(uint32_t *p, uint32_t v)
{
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
}
// A choice and its question in one number: a late choice of an old question is no choice of the next one in its place.
// (Each side writes its own number, so no compare-exchange, which the ABI of the apps does not have.)
static inline uint32_t box_pick(uint32_t id, int option)
{
    return id << 3 | (uint32_t)(option + 1);
}
static inline int box_picked(const box_q_t *q)  // the option, or -1
{
    const uint32_t v = box_get(&q->pick);
    return v >> 3 == (q->id << 3) >> 3 ? (int)(v & 7) - 1 : -1;
}
