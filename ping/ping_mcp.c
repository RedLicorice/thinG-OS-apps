// The MCP protocol of PING (see ping_mcp.h).
#include "ping_mcp.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "tfnet/tfnet.h"

#define MODERN "2026-07-28"
#define META   "io.modelcontextprotocol/"
#define INFO   "{\"name\":\"ping\",\"title\":\"PING\",\"version\":\"1.0\"}"
#define GUIDE                                                                                                          \
    "PING is a small device on the desk of the user. Use notify when a long task ends or when something needs a "      \
    "look. "                                                                                                           \
    "For a question, use the question tool of your client, not ask, when you have one: the user must see each "        \
    "question "                                                                                                        \
    "in the chat, and that tool can show it here too. Do not use PING for small steps."

// the errors of JSON-RPC and of MCP
enum {
    E_PARSE = -32700,
    E_REQUEST = -32600,
    E_METHOD = -32601,
    E_PARAMS = -32602,
    E_HEADER = -32020,
    E_VERSION = -32022
};

static const char *const OLD[] = {"2025-11-25", "2025-06-18", "2025-03-26"};
#define N_OLD ((int)(sizeof OLD / sizeof OLD[0]))

static const char TOOLS[] =
        "\"tools\":["
        "{\"name\":\"notify\",\"title\":\"Notify the user\","
        "\"description\":\"Shows a short message on the device on the desk of the user and wakes its screen. It "
        "returns "
        "at once and does not wait for the user. Plain text, 200 characters at most.\","
        "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
        "\"text\":{\"type\":\"string\",\"maxLength\":200,\"description\":\"The message\"},"
        "\"title\":{\"type\":\"string\",\"maxLength\":40,\"description\":\"What it is about, for example the project. "
        "Default: the name of the agent\"},"
        "\"urgent\":{\"type\":\"boolean\",\"default\":false,\"description\":\"It does not wait for the end of "
        "DO NOT DISTURB. Only for what cannot wait\"}},"
        "\"required\":[\"text\"],\"additionalProperties\":false},"
        "\"annotations\":{\"readOnlyHint\":false,\"destructiveHint\":false,\"openWorldHint\":false}},"
        "{\"name\":\"ask\",\"title\":\"Ask the user\","
        "\"description\":\"Shows a question with 2 to 6 options on the device on the desk of the user and waits for "
        "the "
        "choice. Returns the chosen option, or tells that there was no answer in time (the user can be away: then no "
        "answer is not a yes). The chat does not show it: use the question tool of your client when you have one.\","
        "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
        "\"question\":{\"type\":\"string\",\"maxLength\":200,\"description\":\"A short question that makes sense "
        "without the chat\"},"
        "\"options\":{\"type\":\"array\",\"items\":{\"type\":\"string\",\"maxLength\":24},\"minItems\":2,\"maxItems\":"
        "6,"
        "\"description\":\"The answers to choose from. Default: YES, NO\"},"
        "\"title\":{\"type\":\"string\",\"maxLength\":40,\"description\":\"What it is about, for example the "
        "project\"},"
        "\"timeout_s\":{\"type\":\"integer\",\"minimum\":10,\"maximum\":3600,\"default\":120,\"description\":\"How "
        "long "
        "to wait for the answer, in seconds\"},"
        "\"urgent\":{\"type\":\"boolean\",\"default\":false,\"description\":\"With its sound also in DO "
        "NOT DISTURB, and also over a game. Only for what cannot wait\"}},"
        "\"required\":[\"question\"],\"additionalProperties\":false},"
        "\"annotations\":{\"readOnlyHint\":false,\"destructiveHint\":false,\"openWorldHint\":false}}]";

// ---------------------------------------------------------------- the text out
typedef struct {
    char *p;
    int n, max;
} out_t;

static void put_end(out_t *o, int k)  // k characters more, or the text is full
{
    o->n = k < o->max - o->n ? o->n + k : o->max - 1;
}
// (a macro: the ABI of the apps has snprintf and no vsnprintf)
#define put(o, ...) put_end(o, snprintf((o)->p + (o)->n, (size_t)((o)->max - (o)->n), __VA_ARGS__))

static void put_str(out_t *o, const char *s)  // a JSON string
{
    put(o, "\"");
    for (; *s; s++) {
        const unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            put(o, "\\%c", c);
        } else if (c == '\n') {
            put(o, "\\n");
        } else if (c < 32) {
            put(o, " ");
        } else {
            put(o, "%c", c);
        }
    }
    put(o, "\"");
}

static mcp_do_t error(const mcp_call_t *c, int *status, int http, out_t *o, int code, const char *text)
{
    *status = http;
    put(o, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":%d,\"message\":", c->id[0] ? c->id : "null", code);
    put_str(o, text);
    put(o, "}}");
    return MCP_ANSWER;
}

static void result_open(const mcp_call_t *c, out_t *o)
{
    put(o, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{", c->id);
    if (c->modern) {
        put(o, "\"resultType\":\"complete\",\"_meta\":{\"" META "serverInfo\":" INFO "},");
    }
}

void mcp_result(const mcp_call_t *c, const char *text, bool bad, char *buf, int max)
{
    out_t o = {buf, 0, max};
    buf[0] = 0;
    result_open(c, &o);
    put(&o, "\"content\":[{\"type\":\"text\",\"text\":");
    put_str(&o, text);
    put(&o, "}],\"isError\":%s}}", bad ? "true" : "false");
}

// ---------------------------------------------------------------- the text in

static int chars(const char *s)  // the characters of UTF-8
{
    int n = 0;
    for (; *s; s++) {
        n += ((unsigned char)*s & 0xC0) != 0x80;
    }
    return n;
}

static bool blank(const char *s)
{
    while (*s == ' ' || *s == '\n' || *s == '\t') {
        s++;
    }
    return !*s;
}

// a text of the arguments: 1 = it is there, 0 = not there, -1 = no text, empty, or more than n characters
static int arg_text(tn_js_t args, const char *key, char *out, int max, int n)
{
    const tn_js_t v = tn_js_key(args, key);
    out[0] = 0;
    if (!tn_js_ok(v)) {
        return 0;
    }
    // (a character of UTF-8 has 4 bytes at most, so a text with n characters can still be too long for out)
    if (*v.p != '"' || !tn_js_text(v, out, max) || blank(out) || chars(out) > n || (int)strlen(out) >= max - 4) {
        return -1;
    }
    return 1;
}

static bool arg_true(tn_js_t args, const char *key)
{
    const tn_js_t v = tn_js_key(args, key);
    return tn_js_ok(v) && *v.p == 't';
}

// the name of the client for the screen: from the request, else the program of the User-Agent
static void who(const mcp_in_t *in, tn_js_t meta, mcp_call_t *c)
{
    static const char *const NICE[][2] = {
            {"claude-code", "Claude Code"}, {"opencode", "OpenCode"},     {"codex", "Codex"},
            {"cursor", "Cursor"},           {"gemini-cli", "Gemini CLI"}, {"claude-ai", "Claude"}};
    const tn_js_t info = tn_js_key(meta, META "clientInfo");
    char raw[64] = "";
    if (!tn_js_str(tn_js_key(info, "title"), raw, sizeof raw) || !raw[0]) {
        tn_js_str(tn_js_key(info, "name"), raw, sizeof raw);
    }
    if (!raw[0]) {
        snprintf(raw, sizeof raw, "%s", in->agent);
        for (char *p = raw; *p; p++) {
            if (*p == '/' || *p == ' ' || *p == '(') {
                *p = 0;
                break;
            }
        }
    }
    ping_fold(raw, c->who, sizeof c->who);
    for (size_t i = 0; i < sizeof NICE / sizeof NICE[0]; i++) {
        if (!strncasecmp(raw, NICE[i][0], strlen(NICE[i][0]))) {
            snprintf(c->who, sizeof c->who, "%s", NICE[i][1]);
        }
    }
    if (blank(c->who)) {
        snprintf(c->who, sizeof c->who, "AGENT");
    }
}

// The header must be there and say the same as the body (a MODERN client)
static const char *headers_bad(const mcp_in_t *in, const char *version, const char *method, const char *name)
{
    if (strcmp(in->version, version)) {
        return "Header mismatch: MCP-Protocol-Version";
    }
    if (strcmp(in->method, method)) {
        return "Header mismatch: Mcp-Method";
    }
    return name && strcmp(in->name, name) ? "Header mismatch: Mcp-Name" : NULL;
}

// ---------------------------------------------------------------- the tools

// (a wrong argument is the result of the tool with isError, not an error of the protocol: a model reads it and
// calls again with a better one)
static mcp_do_t wrong(const mcp_call_t *c, int *status, out_t *o, const char *text)
{
    *status = 200;
    mcp_result(c, text, true, o->p, o->max);
    return MCP_ANSWER;
}

static mcp_do_t call_tool(mcp_call_t *c, const char *name, tn_js_t args, int *status, out_t *o)
{
    const bool ask = !strcmp(name, "ask");
    if (!ask && strcmp(name, "notify")) {
        return error(c, status, c->modern ? 400 : 200, o, E_PARAMS, "Unknown tool");
    }
    if (arg_text(args, ask ? "question" : "text", c->text, sizeof c->text, PING_CHARS) != 1) {
        return wrong(c, status, o,
                     ask ? "question is missing or too long (200 characters at most)"
                         : "text is missing or too long (200 characters at most)");
    }
    if (arg_text(args, "title", c->title, sizeof c->title, 40) < 0) {
        return wrong(c, status, o, "title is too long (40 characters at most)");
    }
    c->urgent = arg_true(args, "urgent");
    if (!ask) {
        return MCP_NOTIFY;
    }
    const tn_js_t opts = tn_js_key(args, "options");
    if (tn_js_ok(opts)) {
        c->n = *opts.p == '[' ? tn_js_len(opts) : 0;
        if (c->n < 2 || c->n > PING_OPTS) {
            return wrong(c, status, o, "options must have 2 to 6 texts");
        }
        for (int i = 0; i < c->n; i++) {
            const tn_js_t v = tn_js_at(opts, i);
            if (!tn_js_ok(v) || *v.p != '"' || !tn_js_str(v, c->opt[i], PING_OPT) || blank(c->opt[i]) ||
                chars(c->opt[i]) > PING_OPT_C || strlen(c->opt[i]) >= PING_OPT - 4) {
                return wrong(c, status, o, "each option must be a text of 1 to 24 characters");
            }
        }
    } else {
        c->n = 2;
        strcpy(c->opt[0], "YES");
        strcpy(c->opt[1], "NO");
    }
    const double s = tn_js_num(tn_js_key(args, "timeout_s"), 120);
    c->secs = s < 10 ? 10 : s > 3600 ? 3600 : (int)s;
    return MCP_ASK;
}

mcp_do_t mcp_read(const mcp_in_t *in, mcp_call_t *c, int *status, char *buf, int max)
{
    out_t o = {buf, 0, max};
    memset(c, 0, sizeof *c);
    buf[0] = 0;
    if (strcmp(in->verb, "POST")) {  // (no stream of the server, no session to end)
        *status = 405;
        return MCP_ANSWER;
    }
    const tn_js_t root = tn_js_root(in->body, in->len);
    char method[48];
    if (!root.p || *root.p != '{') {
        return error(c, status, 400, &o, E_PARSE, "The body is not one JSON object");
    }
    const tn_js_t id = tn_js_key(root, "id");
    if (tn_js_ok(id)) {
        const int n = (int)(id.e - id.p);
        if (n >= PING_ID || *id.p == '{' || *id.p == '[') {
            return error(c, status, 400, &o, E_REQUEST, "The id is not valid");
        }
        snprintf(c->id, sizeof c->id, "%.*s", n, id.p);
    }
    if (!tn_js_str(tn_js_key(root, "method"), method, sizeof method)) {
        return error(c, status, 400, &o, E_REQUEST, "No method");
    }
    const tn_js_t params = tn_js_key(root, "params");
    if (!c->id[0]) {  // (a notification: nothing to answer)
        *status = 202;
        // (only an id that is a text, for example a UUID: a number is a count of each client, and two clients have the
        // same ones. Such a request still ends when its client closes the connection)
        const tn_js_t of = tn_js_key(params, "requestId");
        const int n = tn_js_ok(of) && *of.p == '"' ? (int)(of.e - of.p) : 0;
        if (strcmp(method, "notifications/cancelled") || n < 3 || n >= PING_ID) {
            return MCP_ANSWER;
        }
        snprintf(c->id, sizeof c->id, "%.*s", n, of.p);
        arg_text(params, "reason", c->text, sizeof c->text, PING_CHARS);
        return MCP_CANCEL;
    }
    const tn_js_t meta = tn_js_key(params, "_meta");
    char version[24] = "", name[32] = "";
    tn_js_str(tn_js_key(meta, META "protocolVersion"), version, sizeof version);
    const bool has_name = tn_js_str(tn_js_key(params, "name"), name, sizeof name);
    // a version that is no known old one: the rules of the new revision
    bool old = !version[0] && (!in->version[0] || !strcmp(method, "initialize"));
    for (int i = 0; i < N_OLD; i++) {
        old |= !version[0] && !strcmp(in->version, OLD[i]);
    }
    *status = 200;
    if (!old) {
        c->modern = true;
        if (!version[0]) {
            return error(c, status, 400, &o, E_PARAMS, "_meta has no " META "protocolVersion");
        }
        const char *bad = headers_bad(in, version, method, !strcmp(method, "tools/call") ? name : NULL);
        if (bad) {
            return error(c, status, 400, &o, E_HEADER, bad);
        }
        if (strcmp(version, MODERN)) {
            *status = 400;
            put(&o,
                "{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":%d,\"message\":\"Unsupported protocol version\","
                "\"data\":{\"supported\":[\"" MODERN "\"],\"requested\":",
                c->id, E_VERSION);
            put_str(&o, version);
            put(&o, "}}}");
            return MCP_ANSWER;
        }
    }
    who(in, meta, c);
    if (!strcmp(method, "tools/call") && has_name) {
        return call_tool(c, name, tn_js_key(params, "arguments"), status, &o);
    }
    if (!strcmp(method, "tools/list")) {
        result_open(c, &o);
        put(&o, "%s%s}}", c->modern ? "\"ttlMs\":3600000,\"cacheScope\":\"public\"," : "", TOOLS);
    } else if (c->modern && !strcmp(method, "server/discover")) {
        result_open(c, &o);
        put(&o, "\"supportedVersions\":[\"" MODERN "\"],\"capabilities\":{\"tools\":{}},\"instructions\":\"" GUIDE
                "\",\"ttlMs\":3600000,\"cacheScope\":\"public\"}}");
    } else if (!c->modern && !strcmp(method, "initialize")) {
        char want[24] = "";
        const char *v = OLD[0];
        tn_js_str(tn_js_key(params, "protocolVersion"), want, sizeof want);
        for (int i = 0; i < N_OLD; i++) {
            v = strcmp(want, OLD[i]) ? v : OLD[i];
        }
        result_open(c, &o);
        put(&o,
            "\"protocolVersion\":\"%s\",\"capabilities\":{\"tools\":{}},\"serverInfo\":" INFO
            ",\"instructions\":\"" GUIDE "\"}}",
            v);
    } else if (!c->modern && !strcmp(method, "ping")) {
        result_open(c, &o);
        put(&o, "}}");
    } else {
        return error(c, status, c->modern ? 404 : 200, &o, E_METHOD, "Method not found");
    }
    return MCP_ANSWER;
}

// ---------------------------------------------------------------- the letters of the board

void ping_fold(const char *s, char *out, int max)
{
    // U+00C0..U+017F: the letter with no accent
    static const char LATIN[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"
                                "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
                                "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
    static const struct {
        uint16_t cp;
        const char *to;
    } SIGN[] = {{0xA0, " "},    {0xAB, "\""},  {0xBB, "\""},   {0xB0, "o"},    {0xB7, "-"},     {0xD7, "x"},
                {0x2010, "-"},  {0x2011, "-"}, {0x2018, "'"},  {0x2022, "-"},  {0x20AC, "EUR"}, {0x2190, "<-"},
                {0x2192, "->"}, {0x2212, "-"}, {0x2260, "!="}, {0x2264, "<="}, {0x2265, ">="}};
    char *o = out, *const end = out + max - 5;
    while (*s && o < end) {
        const unsigned char c = (unsigned char)*s;
        if (c < 0x80) {
            *o++ = c == '\t' ? ' ' : (char)c;
            s++;
            continue;
        }
        const int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        uint32_t cp = c & (0x7Fu >> n);
        int k = 1;
        for (; k < n && ((unsigned char)s[k] & 0xC0) == 0x80; k++) {
            cp = cp << 6 | ((unsigned char)s[k] & 0x3F);
        }
        const char *to = "?";
        char one[2] = "";
        bool keep = (cp >= 0x5D0 && cp <= 0x5EA) || cp == 0x2013 || cp == 0x2014 || cp == 0x2019 || cp == 0x201C ||
                    cp == 0x201D || cp == 0x2026 || cp == 0x266A;
        for (size_t i = 0; i < sizeof SIGN / sizeof SIGN[0]; i++) {
            if (SIGN[i].cp == cp) {
                to = SIGN[i].to;
                cp = 0;
            }
        }
        if (cp >= 0xC0 && cp <= 0x17F && cp - 0xC0 < sizeof LATIN - 1) {
            one[0] = LATIN[cp - 0xC0];
            to = one;
        } else if (cp >= 0x2190 || (cp >= 0x300 && cp < 0x370) || cp == 0x200B || cp == 0x200D) {
            to = "";  // (an emoji and its parts, an accent on its own)
        }
        if (k < n) {
            to = "?";
            keep = false;
        }
        if (keep) {
            memcpy(o, s, (size_t)n);
            o += n;
        } else {
            for (; *to; to++) {
                *o++ = *to;
            }
        }
        s += k;
    }
    *o = 0;
}
