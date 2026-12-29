#pragma once
// The MCP protocol of PING (https://modelcontextprotocol.io, Streamable HTTP): a request of an agent in, the answer or
// the work to do out. No board code: the watcher (ping_watch.c) uses it, and tests/unit/test_ping_mcp.c runs it on a PC.
//
// Two kinds of clients: the ones of the newest revision (no session: each request tells its version and its client
// in "_meta" and in the headers) and the older ones (initialize, then the calls). The board keeps no session for both.
#include <stdbool.h>

#define PING_WHO   24   // the name of the client, in bytes with the 0 (as all the sizes here)
#define PING_TITLE 48   // a short title
#define PING_TEXT  400  // the message or the question
#define PING_CHARS 200  // ... in characters: what a small round screen can show
#define PING_OPTS  6
#define PING_OPT   72  // one option
#define PING_OPT_C 24  // ... in characters
#define PING_ID    96  // the id of a JSON-RPC request, as its JSON text

typedef struct {
    const char *verb, *body;
    int len;
    const char *agent, *version, *method, *name;  // the headers (tfn/web.h tfn_web_req_t)
} mcp_in_t;

typedef struct {
    char id[PING_ID];
    bool modern;  // a client of the newest revision
    char who[PING_WHO], title[PING_TITLE], text[PING_TEXT];
    bool urgent;
    int n, secs;  // (an ask) the options, the time limit
    char opt[PING_OPTS][PING_OPT];
} mcp_call_t;

typedef enum {
    MCP_ANSWER,  // the answer is ready: status and out ("" = no body)
    MCP_NOTIFY,  // the tool notify: do it, then mcp_result()
    MCP_ASK,     // the tool ask: the same
    MCP_CANCEL   // the client does not need the answer of its request c->id any more (c->text: why, can be empty)
} mcp_do_t;

mcp_do_t mcp_read(const mcp_in_t *in, mcp_call_t *c, int *status, char *out, int max);
// the result of a tool: one text; error = the tool could not do it
void mcp_result(const mcp_call_t *c, const char *text, bool error, char *out, int max);
// UTF-8 to the letters of the fonts of the board (ASCII, Hebrew and some signs): an accent goes (à: a), an emoji goes
void ping_fold(const char *s, char *out, int max);
