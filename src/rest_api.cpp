#ifdef USE_PICO_W

#include "rest_api.hpp"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

#include "pico/stdlib.h"
#include "lwip/tcp.h"
#ifndef REST_TEST_PEER
#include "lwip/ip_addr.h"
#endif
#include "heap_diag.h"
#include "core_stack.h"
#include "web_page.hpp"         // generated: web/index.html, packed (scripts/gen_web_page.py)
#include "receive.hpp"
#include "ff.h"
#include "web_job.hpp"
#include "web_snap.hpp"
#include "web_auth.hpp"
// src/mz_devices/ramdisk.cpp
extern "C" int ramdisk_cow_json(char *buf, size_t len);
extern "C" void ramdisk_cow_request_clear(void);
extern "C" int ramdisk_cow_json_full(char *buf, size_t len);
extern "C" int ramdisk_cow_request(const char *what);
// src/mz_devices.cpp: the last Z80 reset's flush/softReset timing
extern "C" int mz_reset_diag_json(char *buf, size_t len);


// The web server's port. 8080 was the only one up to v0.8.0 and keeps
// answering for one release (docs/design/web-interface.md)
#ifndef REST_API_PORT
#define REST_API_PORT 80
#endif
#ifndef REST_API_PORT_OLD
#define REST_API_PORT_OLD 8080       // -1: none
#endif
#define REST_MAX_CONNS 3                // lwIP has five TCP connections, the cloud and the NET relay need theirs

#define REST_MAX_REQ_SIZE 2048          // the head of a browser's request, cookies of other ports included
#define REST_MAX_CMD_SIZE 128

struct RestConn {
    struct tcp_pcb *pcb;
    char buffer[REST_MAX_REQ_SIZE];
    size_t len;
    size_t header_len;
    size_t content_length;
    bool header_done;
    bool responded;
    uint8_t idle;               // rest_poll calls (2 s) since something came
    // PUT /api/receive: the body goes to receive.hpp, never into `buffer`
    bool body;                  // from here on what comes is that body
    uint32_t left;              // of it
    size_t buf_at;              // what of it came with the head: buffer[buf_at..len)
    struct pbuf *held;          // not taken yet, and so not acknowledged:
    uint16_t held_at;           // the browser waits
    bool drain;                 // refused: read on, or the answer is lost
    uint32_t drain_ms;
    // a body that lies in the flash and goes out as the connection takes it (out_more)
    const uint8_t *out;
    uint32_t out_left;
    bool sink;                  // such a body is or was going out: whatever still comes in is thrown away
};

// Who is connected: at most REST_MAX_CONNS (rest_accept)
static RestConn *g_conns[REST_MAX_CONNS];


// The one file on its way
static struct {
    RestConn *conn;
    enum Phase : uint8_t { ASK, ANSWER, DATA, STORE } phase;
    bool replace, check;
    char name[rx::NAME_LEN + 1];
    uint32_t size, ms;          // the last progress
} g_up;
constexpr uint32_t UP_ASK_MS = 10 * 1000, UP_IDLE_MS = 30 * 1000, UP_DRAIN_MS = 20 * 1000;

static const char PAGE_HTML[] =
#include "rest_page.inc"
;

static struct tcp_pcb *g_listen_pcb = nullptr, *g_listen_old = nullptr;
static uint32_t g_listen_ms;        // the last try to listen (listen_all)
static void listen_all(void);
static bool g_started = false;
static char g_last_cmd[REST_MAX_CMD_SIZE] = {0};
static RestApiCommandHandler g_cmd_handler = nullptr;
// Response body for /api/status and /api/heap. Static, not on the 4 KB
// core 0 stack the lwIP callbacks run on; tcp_write copies it out.
static char g_json_buf[1280];   // /api/ramdisk with learn: ~1 KB

static const char *find_substr(const char *data, size_t len, const char *needle, size_t nlen) {
    if (!data || !needle || nlen == 0 || len < nlen) return nullptr;
    for (size_t i = 0; i + nlen <= len; ++i) {
        if (memcmp(data + i, needle, nlen) == 0) return data + i;
    }
    return nullptr;
}

static size_t url_decode(const char *src, size_t src_len, char *dst, size_t dst_len) {
    size_t di = 0;
    for (size_t si = 0; si < src_len && di + 1 < dst_len; ++si) {
        char c = src[si];
        if (c == '+') {
            dst[di++] = ' ';
        } else if (c == '%' && si + 2 < src_len) {
            char hex[3] = {src[si + 1], src[si + 2], 0};
            char *end = nullptr;
            long v = strtol(hex, &end, 16);
            if (end && *end == '\0') {
                dst[di++] = (char)v;
                si += 2;
            } else {
                dst[di++] = c;
            }
        } else {
            dst[di++] = c;
        }
    }
    dst[di] = '\0';
    return di;
}

static const char *get_header_value(const char *headers, const char *name) {
    size_t name_len = strlen(name);
    const char *line = headers;
    while (line && *line) {
        const char *line_end = strstr(line, "\r\n");
        if (!line_end || line_end == line) break;       // the blank line: what follows is the body, not headers
        if (strncasecmp(line, name, name_len) == 0 && line[name_len] == ':') {
            const char *val = line + name_len + 1;
            while (*val == ' ') val++;
            return val;
        }
        line = line_end + 2;
    }
    return nullptr;
}

// The connection is over, or its request answered
static void job_leave(RestConn *conn);
static void up_leave(RestConn *conn) {
    job_leave(conn);
    if (conn->held) { pbuf_free(conn->held); conn->held = nullptr; }
    if (g_up.conn != conn) return;
    // STORE: all of it is there, it may be finished
    if (g_up.phase == g_up.ANSWER || g_up.phase == g_up.DATA) rx::give_up();
    g_up.conn = nullptr;
}

static void conn_forget(RestConn *conn) {
    for (auto &c : g_conns) if (c == conn) c = nullptr;
}

static void rest_close_conn(RestConn *conn) {
    if (!conn) return;
    up_leave(conn);
    conn_forget(conn);
    if (conn->pcb) {
        tcp_arg(conn->pcb, nullptr);
        tcp_recv(conn->pcb, nullptr);
        tcp_err(conn->pcb, nullptr);
        tcp_sent(conn->pcb, nullptr);
        tcp_poll(conn->pcb, nullptr, 0);
        tcp_close(conn->pcb);
        conn->pcb = nullptr;
    }
    free(conn);
}

static err_t rest_send_response(RestConn *conn, const char *status, const char *content_type, const char *body, u8_t flags = TCP_WRITE_FLAG_COPY) {
    if (!conn || !conn->pcb) return ERR_ARG;
    const char *body_safe = body ? body : "";
    char header[256];
    int body_len = (int)strlen(body_safe);
    int hdr_len = snprintf(header, sizeof(header),
                           "HTTP/1.1 %s\r\n"
                           "Content-Type: %s\r\n"
                           "Content-Length: %d\r\n"
                           "Connection: close\r\n\r\n",
                           status, content_type, body_len);
    if (hdr_len < 0 || hdr_len >= (int)sizeof(header)) return ERR_BUF;
    err_t err = tcp_write(conn->pcb, header, (u16_t)hdr_len, TCP_WRITE_FLAG_COPY);
    if (err != ERR_OK) return err;
    if (body_len > 0) {
        err = tcp_write(conn->pcb, body_safe, (u16_t)body_len, flags);
        if (err != ERR_OK) return err;
    }
    tcp_output(conn->pcb);
    conn->responded = true;
    return ERR_OK;
}

// A body of any length that lies in the flash (the page), sent in pieces: as
// the browser acknowledges, rest_sent brings the next. lwIP copies what it is
// given (LWIP_NETIF_TX_SINGLE_PBUF), from the heap - so only OUT_QUEUE bytes
// are ever waiting per connection, not the 11.7 KB the send buffer allows:
// three long answers at once must not take the cloud's or the NET relay's
// memory. gzip: the bytes are a gzip stream and the browser is told so.
#define OUT_QUEUE (2 * 1460)
static void out_more(RestConn *conn) {
    while (conn->out_left) {
        const u16_t room = tcp_sndbuf(conn->pcb);
        const u16_t waiting = room < TCP_SND_BUF ? (u16_t)(TCP_SND_BUF - room) : 0;
        if (waiting >= OUT_QUEUE) break;
        u16_t n = (u16_t)(OUT_QUEUE - waiting);
        if (n > conn->out_left) n = (u16_t)conn->out_left;
        if (tcp_write(conn->pcb, conn->out, n, TCP_WRITE_FLAG_COPY) != ERR_OK) break;    // no memory now: rest_sent or rest_poll come again
        conn->out += n;
        conn->out_left -= n;
        conn->idle = 0;
    }
    tcp_output(conn->pcb);
    if (!conn->out_left) conn->responded = true;    // rest_poll closes it; what is queued still goes out
}

static err_t rest_sent(void *arg, struct tcp_pcb *tpcb, u16_t len) {
    (void)tpcb; (void)len;
    RestConn *conn = (RestConn *)arg;
    if (conn && conn->out_left) out_more(conn);
    return ERR_OK;
}

static void rest_send_flash(RestConn *conn, const char *content_type, bool gzip, const uint8_t *data, uint32_t len) {
    if (!conn || !conn->pcb) return;
    // (g_json_buf is free here: this is an answer of its own)
    static char head[200];
    const int n = snprintf(head, sizeof(head),
                           "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n%sContent-Length: %lu\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n",
                           content_type, gzip ? "Content-Encoding: gzip\r\n" : "", (unsigned long)len);
    if (tcp_write(conn->pcb, head, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK) { conn->responded = true; return; }
    conn->out = data;
    conn->out_left = len;
    conn->sink = true;
    tcp_sent(conn->pcb, rest_sent);
    out_more(conn);
}

static void rest_handle_command(const char *cmd) {
    if (!cmd) return;
    strncpy(g_last_cmd, cmd, sizeof(g_last_cmd) - 1);
    g_last_cmd[sizeof(g_last_cmd) - 1] = '\0';
    if (g_cmd_handler) {
        g_cmd_handler(g_last_cmd);
    } else {
        printf("REST cmd: %s\n", g_last_cmd);
    }
}

// -------------------- files from a browser (receive.hpp) --------------------

static void up_respond(RestConn *conn, rx::Answer a) {
    static const struct { const char *status, *json; } SAY[] = {
#define SAID(status, result, text) { status, "{\"result\":\"" result "\",\"text\":\"" text "\"}\n" }
        SAID("503 Service Unavailable", "busy", "Another file is on its way, try again"),
        SAID("200 OK", "ok", "Stored"),
        SAID("409 Conflict", "exists", "There is a file of that name"),
        SAID("423 Locked", "in_use", "The file of that name is in use, or cannot be replaced"),
        SAID("507 Insufficient Storage", "full", "There is no room for it"),
        SAID("400 Bad Request", "bad_name", "The card cannot use that name"),
        SAID("400 Bad Request", "too_long", "The name is too long for that folder"),
        SAID("409 Conflict", "unsaved", "Setup has unsaved changes to this file: save or discard them first"),
        SAID("500 Internal Server Error", "failed", "The card could not write it"),
        SAID("503 Service Unavailable", "closed", "Not receiving: press Start on the page Receive in Setup"),
#undef SAID
    };
    static_assert(sizeof(SAY) / sizeof(SAY[0]) == rx::CLOSED + 1, "one per Answer");
    rest_send_response(conn, SAY[a].status, "application/json", SAY[a].json);
}

// Answered, perhaps while the body is still coming: the rest of it is read
// and forgotten then (`drain`), else the caller closes the connection
static void up_over(RestConn *conn) {
    const uint32_t unread = conn->held ? conn->held->tot_len - conn->held_at : 0;
    up_leave(conn);
    if (unread) tcp_recved(conn->pcb, (u16_t)unread);  // closed with something unread, the PC gets a reset instead of the answer
    conn->left -= unread < conn->left ? unread : conn->left;
    if (!conn->left) return;
    conn->drain = true;
    conn->drain_ms = rx_ms();
}
static void up_end(RestConn *conn, rx::Answer a) { up_respond(conn, a); up_over(conn); }

// The value of a query parameter; false: not there, or too long
// (also of a body in the same form, a=b&c=d: kv_value)
static bool kv_value(const char *kv, const char *name, char *out, size_t out_len) {
    const size_t nl = strlen(name);
    for (const char *p = kv; p && *p; p = strchr(p, '&'), p = p ? p + 1 : p) {
        if (strncmp(p, name, nl) || p[nl] != '=') continue;
        p += nl + 1;
        // one more than fits shows that it does not
        return url_decode(p, strcspn(p, "&"), out, out_len) + 1 < out_len;
    }
    return false;
}
static bool query_value(const char *uri, const char *name, char *out, size_t out_len) {
    const char *q = strchr(uri, '?');
    return q && kv_value(q + 1, name, out, out_len);
}

static void up_request(RestConn *conn, const char *uri, const char *headers, bool check) {
    size_t have = conn->len - conn->header_len;
    const uint32_t total = check ? 0 : (uint32_t)conn->content_length;
    if (have > total) { have = total; conn->len = conn->header_len + have; }
    conn->body = true;
    conn->buf_at = conn->header_len;
    conn->left = total - have;

    char code[8] = {0}, num[12] = {0};
    const char *c = get_header_value(headers, "X-Code");
    for (unsigned i = 0; c && i + 1 < sizeof(code) && c[i] > ' '; i++) code[i] = c[i];
    if (!rx::is_open()) { up_end(conn, rx::CLOSED); return; }
    if (!rx::code_ok(code)) {
        rest_send_response(conn, "403 Forbidden", "application/json", "{\"result\":\"code\",\"text\":\"Wrong code: see the screen of the MZ-800\"}\n");
        up_over(conn);
        return;
    }
    if (g_up.conn) { up_end(conn, rx::WAIT); return; }
    // static: rest_parse_and_handle has the URI on the stack already
    static char name[rx::NAME_LEN + 3];
    name[0] = 0;
    if (!query_value(uri, "name", name, sizeof(name)) || strlen(name) > rx::NAME_LEN) { up_end(conn, name[0] ? rx::TOO_LONG : rx::BAD_NAME); return; }
    memcpy(g_up.name, name, sizeof(g_up.name));
    g_up.size = (uint32_t)conn->content_length;
    if (check) g_up.size = query_value(uri, "size", num, sizeof(num)) ? (uint32_t)strtoul(num, nullptr, 10) : 0;
    g_up.replace = query_value(uri, "replace", num, sizeof(num)) && num[0] == '1';
    g_up.check = check;
    g_up.phase = g_up.ASK;
    g_up.ms = rx_ms();
    g_up.conn = conn;
}

static void held_next(RestConn *conn) {
    struct pbuf *const q = conn->held;
    conn->held = q->next;
    if (q->next) pbuf_ref(q->next);
    pbuf_free(q);
}

// Bytes of the body to receive.hpp, as many as it takes. true: all are there
static bool up_feed(RestConn *conn) {
    bool some = false;
    while (conn->buf_at < conn->len) {
        const uint32_t n = rx::put((const uint8_t *)conn->buffer + conn->buf_at, conn->len - conn->buf_at);
        if (!n) return false;
        conn->buf_at += n;
        some = true;
    }
    while (conn->held && conn->left) {
        struct pbuf *q = conn->held;
        uint32_t n = q->len - conn->held_at;
        if (n > conn->left) n = conn->left;
        const uint32_t took = n ? rx::put((const uint8_t *)q->payload + conn->held_at, n) : 0;
        if (took) { some = true; tcp_recved(conn->pcb, (u16_t)took); }
        conn->left -= took;
        conn->held_at += (uint16_t)took;
        if (took < n) break;
        if (conn->held_at < q->len) break;          // the end of the body
        conn->held_at = 0;
        held_next(conn);
    }
    if (some) g_up.ms = rx_ms();
    return !conn->left && conn->buf_at == conn->len;
}

// -------------------- sessions (web_auth.hpp) --------------------

static void to_hex(const uint8_t *b, unsigned n, char *out) {
    static const char H[] = "0123456789abcdef";
    for (unsigned i = 0; i < n; i++) { out[2 * i] = H[b[i] >> 4]; out[2 * i + 1] = H[b[i] & 15]; }
    out[2 * n] = 0;
}

// exactly n bytes as 2n hex digits, nothing behind them
static bool from_hex(const char *s, uint8_t *out, unsigned n) {
    for (unsigned i = 0; i < 2 * n; i++) {
        const char c = s[i];
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0) return false;
        if (i & 1) out[i / 2] |= (uint8_t)v; else out[i / 2] = (uint8_t)(v << 4);
    }
    return s[2 * n] == 0 || s[2 * n] == '\r';
}

// The session's token of a request (X-MZPico-Token); false: none that reads as one
static bool token_of(const char *headers, uint8_t token[wa::TOKEN]) {
    const char *t = get_header_value(headers, "X-MZPico-Token");
    return t && strcspn(t, "\r") == 2 * wa::TOKEN && from_hex(t, token, wa::TOKEN);
}

// The asker's address: nonces and the wait after a failed login go by it
static uint32_t peer_of(RestConn *conn, const char *headers) {
#ifdef REST_TEST_PEER
    // the host tests have one address for everybody: they say who they are
    const char *p = get_header_value(headers, "X-Test-Peer");
    (void)conn;
    return p ? (uint32_t)strtoul(p, nullptr, 10) : 1;
#else
    (void)headers;
    return ip4_addr_get_u32(ip_2_ip4(&conn->pcb->remote_ip));
#endif
}

// The web password's record is what core 1 last stored in the ini: taken
// from the snapshot it publishes with every store - not from the request
// that asked for it, whose connection may be gone, and whose bytes somebody
// else's request must never be able to swap
static uint8_t g_web_seq;
static void sync_record(void) {
    static snap::State st;
    snap::read(st);
    if (st.web_seq == g_web_seq) return;
    g_web_seq = st.web_seq;
    wa::stored(st.web_rec);
    rx::pair_done();            // the code that did it has been on the wire: it sets no second one
}

static void token_answer(RestConn *conn, const uint8_t token[wa::TOKEN]) {
    static char ht[2 * wa::TOKEN + 1];
    to_hex(token, wa::TOKEN, ht);
    snprintf(g_json_buf, sizeof(g_json_buf), "{\"ok\":true,\"token\":\"%s\"}\n", ht);
    rest_send_response(conn, "200 OK", "application/json", g_json_buf);
}

// -------------------- jobs for core 1 (web_job.hpp) --------------------
// One request at a time waits for a job. Its answer comes in slices as the
// MZ-800 polls the card, so it is sent without a length and ends with the
// connection.
static struct {
    RestConn *conn;         // nullptr: none
    uint32_t ms;            // the last progress
    bool head;              // the 200 line went out
    bool own;               // a job of the server's own (no connection): its answer is thrown away
    uint32_t peer;          // who asked for the pairing
    bool pair;              // the job stores the web password: on success the browser gets its session
} g_job;

// The browser's draft of Setup ends when nothing changed it for this long
// (docs/design/web-interface.md, "One editor at a time"): a forgotten tab
// must not keep Setup away from the MZ-800. Reading does not count.
#ifndef WEB_SETUP_IDLE_MS
#define WEB_SETUP_IDLE_MS (10 * 60 * 1000u)
#endif
static uint32_t g_setup_ms;         // the last changing call
static uint8_t g_setup_tok[wa::TOKEN];  // the session that opened Setup
static uint32_t g_setup_look_ms;    // the snapshot is looked at once a second

static const uint32_t JOB_IDLE_MS = 3000;   // no slice for that long: the MZ-800 stopped polling

static void job_leave(RestConn *conn) {
    if (g_job.conn != conn) return;
    wj::drop();
    g_job.conn = nullptr;
}

static void job_fail(RestConn *conn, const char *status, const char *code, const char *text) {
    // no locals of any size here: core 0's stack is nearly full (#46)
    snprintf(g_json_buf, sizeof(g_json_buf), "{\"ok\":false,\"error\":\"%s\",\"text\":\"%s\"}\n", code, text);
    rest_send_response(conn, status, "application/json", g_json_buf);
}

static const char JOB_NOT_NOW[] = "The MZ-800 is running a program: this works while it is in the menu, the explorer or Setup";

static void job_request(RestConn *conn, wj::Op op, const char *arg) {
    if (!wj::mz_polling()) { job_fail(conn, "503 Service Unavailable", "busy", JOB_NOT_NOW); return; }
    if (g_job.conn || g_job.own || !wj::ask(op, arg)) { job_fail(conn, "503 Service Unavailable", "again", "Another request is under way, try again"); return; }
    g_job.conn = conn;
    g_job.ms = rx_ms();
    g_job.head = false;
    g_job.pair = false;
}

static void job_poll(void) {
    RestConn *const conn = g_job.conn;
    if (g_job.own) {                        // the server's own job: only its end matters
        const uint8_t *d; size_t l;
        const wj::Take t = wj::take(&d, &l);
        if (t != wj::T_WAIT) { wj::sent(); if (t != wj::T_DATA) g_job.own = false; }
        else if (rx_ms() - g_job.ms > JOB_IDLE_MS) { wj::drop(); g_job.own = false; }
        return;
    }
    if (!conn) {
        if (wj::busy()) return;             // lets a dropped job be seen as over
        // the browser's draft, left alone for too long: dropped, when the MZ-800 gives the card time
        const uint32_t now = rx_ms();
        if (now - g_setup_look_ms < 1000) return;
        g_setup_look_ms = now;
        sync_record();                      // a store whose request went away before its answer
        wa::tick();
        static snap::State st;
        snap::read(st);
        if (st.draft_owner == 2 && now - g_setup_ms > WEB_SETUP_IDLE_MS && wj::mz_polling() && wj::ask(wj::OP_SETUP_CLOSE, "")) {
            g_job.own = true;
            g_job.ms = now;
        }
        return;
    }
    const uint8_t *data; size_t len;
    const wj::Take t = wj::take(&data, &len);
    if (t == wj::T_WAIT) {
        if (rx_ms() - g_job.ms < JOB_IDLE_MS) return;
        wj::drop();
        g_job.conn = nullptr;
        if (!g_job.head) job_fail(conn, "503 Service Unavailable", "busy", JOB_NOT_NOW);
        rest_close_conn(conn);      // with the head out: cut short, the browser sees a broken answer
        return;
    }
    if (t == wj::T_FAIL) {
        const uint8_t e = wj::error();
        wj::sent();
        g_job.conn = nullptr;
        if (g_job.head) { rest_close_conn(conn); return; }
        static char text[48];
        snprintf(text, sizeof(text), e == wj::E_PATH ? "Not a path of sd:/ or flash:/" : e == wj::E_RESET ? "The MZ-800 was reset" : "The card says %u", (unsigned)e);
        job_fail(conn, e == wj::E_PATH ? "400 Bad Request" : e == FR_NO_PATH || e == FR_NO_FILE ? "404 Not Found" : "500 Internal Server Error",
                 e == wj::E_PATH ? "path" : e == wj::E_RESET ? "reset" : "storage", text);
        rest_close_conn(conn);
        return;
    }
    // the password is stored: it counts from now, and the browser that set it is logged in
    if (g_job.pair) {
        const bool ok = len >= 10 && !memcmp(data, "{\"ok\":true", 10);
        if (ok) {
            uint8_t token[wa::TOKEN];
            sync_record();              // the record core 1 stored (it published it before the job ended)
            wa::open_session(g_job.peer, token);
            wj::sent();
            g_job.conn = nullptr;
            token_answer(conn, token);
            rest_close_conn(conn);
            return;
        }
        g_job.pair = false;         // told why not, as any job's answer
    }
    // a slice: when the connection has room for it (and the head)
    static const char HEAD[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
    if (tcp_sndbuf(conn->pcb) < len + sizeof(HEAD)) return;
    if (!g_job.head) {
        if (tcp_write(conn->pcb, HEAD, sizeof(HEAD) - 1, 0) != ERR_OK) return;
        g_job.head = true;
    }
    if (len && tcp_write(conn->pcb, data, (u16_t)len, TCP_WRITE_FLAG_COPY) != ERR_OK) return;     // out of memory: next time
    tcp_output(conn->pcb);
    wj::sent();
    g_job.ms = rx_ms();
    conn->idle = 0;             // it is not idle: rest_poll's count is for connections nothing happens on
    if (t == wj::T_END) {
        g_job.conn = nullptr;
        rest_close_conn(conn);      // the end of the answer is the end of the connection; what is queued still goes out
    }
}

#ifdef WEB_DEV
// what /api/v1/blob sends: the start of the firmware in the flash (the host test has its own)
const uint8_t *rest_test_blob(void);
static const uint8_t *blob_of(void) { return rest_test_blob(); }
#endif

// A text for between two quotes of a JSON answer: what would end the string
// or is no UTF-8 becomes '?' (a network's name is 32 bytes of anything)
static void json_clean(char *s) {
    for (unsigned char *p = (unsigned char *)s; *p;) {
        unsigned n = *p < 0x80 ? 1 : (*p & 0xE0) == 0xC0 && *p >= 0xC2 ? 2 : (*p & 0xF0) == 0xE0 ? 3 : (*p & 0xF8) == 0xF0 && *p <= 0xF4 ? 4 : 0;
        bool ok = n != 0;
        for (unsigned i = 1; ok && i < n; i++) ok = (p[i] & 0xC0) == 0x80;
        // overlong forms, the surrogates and what lies above U+10FFFF
        if (ok && n == 3) ok = !(p[0] == 0xE0 && p[1] < 0xA0) && !(p[0] == 0xED && p[1] >= 0xA0);
        if (ok && n == 4) ok = !(p[0] == 0xF0 && p[1] < 0x90) && !(p[0] == 0xF4 && p[1] >= 0x90);
        if (!ok || (n == 1 && (*p == '"' || *p == '\\' || *p < 0x20))) { *p++ = '?'; continue; }
        p += n;
    }
}

// what the card is on the network (cloud_fs.cpp)
void rest_local_ip(uint8_t ip[4]);
const char *rest_local_name(void);
void rest_local_ssid(char *out, unsigned n);
int rest_local_rssi(void);              // dBm; 0 = not known

static void status_v1(RestConn *conn) {
    static snap::State st;
    snap::read(st);
    // the mounts text has \r between the lines: | in JSON
    for (char *p = st.mounts; *p; p++) if (*p == '\r') *p = '|'; else if (*p == '"' || *p == '\\' || (unsigned char)*p < 0x20) *p = '?';
    static const char *const OWNER[] = { "none", "mz", "web" };
    // what core 0 knows by itself: answered while a program runs, too
    static char ssid[33];
    rest_local_ssid(ssid, 33);
    json_clean(ssid);
    uint8_t ip[4];
    rest_local_ip(ip);
    core_stack_info_t s0, s1;
    core_stack_info(0, &s0);
    core_stack_info(1, &s1);
    snprintf(g_json_buf, sizeof(g_json_buf),
             "{\"ok\":true,\"mz\":\"%s\",\"job\":%s,\"jobs_done\":%lu,\"draft\":%u,\"setup\":\"%s\",\"mounts\":\"%s\","
             "\"version\":\"%s\",\"board\":\"%s\",\"flash\":\"%uM\",\"uptime\":%lu,"
             "\"wifi\":{\"ssid\":\"%s\",\"ip\":\"%u.%u.%u.%u\",\"name\":\"mzpico.local\",\"rssi\":%d},"
             "\"heap\":%lu,\"stack0\":{\"used\":%u,\"size\":%u,\"overflow\":%s},\"stack1\":{\"used\":%u,\"size\":%u,\"overflow\":%s}}\n",
             wj::mz_polling() ? "ours" : "program", wj::busy() ? "true" : "false",
             (unsigned long)wj::jobs_done(), (unsigned)st.draft_open, OWNER[st.draft_owner < 3 ? st.draft_owner : 0], st.mounts,
             MZPICO_VERSION,
#ifdef BOARD_DELUXE
             "Deluxe",
#else
             "Frugal",
#endif
             (unsigned)(PICO_FLASH_SIZE_BYTES >> 20), (unsigned long)(rx_ms() / 1000),
             ssid, ip[0], ip[1], ip[2], ip[3], rest_local_rssi(),
             (unsigned long)heap_diag_free(), s0.used, s0.size, s0.overflow ? "true" : "false", s1.used, s1.size, s1.overflow ? "true" : "false");
    rest_send_response(conn, "200 OK", "application/json", g_json_buf);
}

void rest_api_poll(void) {
    if (g_started && (!g_listen_pcb || (REST_API_PORT_OLD >= 0 && !g_listen_old)) && rx_ms() - g_listen_ms > 2000) listen_all();
    job_poll();
    rx::core0_poll();
    RestConn *const conn = g_up.conn;
    if (!conn) return;
    const uint32_t waited = rx_ms() - g_up.ms;
    rx::Answer a = rx::WAIT;
    switch (g_up.phase) {
    case g_up.ASK:
        if (!rx::is_open()) a = rx::CLOSED;
        else if (rx::ask(g_up.name, g_up.size, g_up.replace, g_up.check)) { g_up.phase = g_up.ANSWER; return; }
        else if (waited < UP_ASK_MS) return;            // the one before is not over yet
        break;
    case g_up.ANSWER:
        a = rx::answer();
        if (a == rx::WAIT) return;
        if (a != rx::OK || g_up.check) break;
        g_up.phase = g_up.DATA;
        g_up.ms = rx_ms();
        return;
    default:
        a = rx::result();                               // early: the storage failed, or the page was left
        if (a != rx::WAIT) break;
        if (g_up.phase == g_up.STORE) return;
        if (up_feed(conn)) g_up.phase = g_up.STORE;
        else if (waited > UP_IDLE_MS) rest_close_conn(conn);
        return;
    }
    // The card has answered: nothing to give up. CLOSED may also mean that it
    // is only slow, and it must not wait for the rest then
    if (a != rx::CLOSED) g_up.phase = g_up.STORE;
    up_end(conn, a);
    if (!conn->drain) rest_close_conn(conn);
}

// A request turned away before its body was read (it may be a file): the
// answer, and the rest of the body is read and forgotten - closed with it
// unread, the sender gets a reset instead of the answer. `text` is what
// Receive's page shows.
static void refuse(RestConn *conn, const char *headers, const char *status, const char *code, const char *text) {
    snprintf(g_json_buf, sizeof(g_json_buf), "{\"ok\":false,\"error\":\"%s\",\"result\":\"failed\",\"text\":\"%s\"}\n", code, text);
    rest_send_response(conn, status, "application/json", g_json_buf);
    const char *cl = headers ? get_header_value(headers, "Content-Length") : nullptr;
    const uint32_t all = cl ? (uint32_t)strtoul(cl, nullptr, 10) : 0;
    const uint32_t have = (uint32_t)(conn->len - conn->header_len);
    if (all <= have) return;
    conn->left = all - have;
    conn->body = true;          // what comes now is that body: not for the request buffer
    conn->drain = true;
    conn->drain_ms = rx_ms();
}

// The card's address and name as a browser may use them (cloud_fs.cpp; the
// host tests have stand-ins)

// `host`: the value of a Host header (up to its \r): the card's IP address,
// mzpico.local, or the name it gave the router - bare or with .local / .lan -
// with or without a port. Nothing else: see rest_parse_and_handle
static bool host_is_ours(const char *host) {
    size_t n = strcspn(host, "\r:");
    if (!n || n > 63) return false;
    static char ipt[16];
    uint8_t ip[4];
    rest_local_ip(ip);
    snprintf(ipt, sizeof(ipt), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    if ((ip[0] | ip[1] | ip[2] | ip[3]) && strlen(ipt) == n && !memcmp(ipt, host, n)) return true;
    if (n == 12 && !strncasecmp(host, "mzpico.local", 12)) return true;
    const char *name = rest_local_name();
    const size_t l = name ? strlen(name) : 0;
    if (!l || n < l || strncasecmp(host, name, l)) return false;
    return n == l || (n == l + 6 && !strncasecmp(host + l, ".local", 6)) || (n == l + 4 && !strncasecmp(host + l, ".lan", 4));
}

static void rest_parse_and_handle(RestConn *conn) {
    if (g_job.conn == conn) return;     // its request is being answered: more bytes are not another one
    conn->buffer[conn->len] = '\0';
    const char *header_end = strstr(conn->buffer, "\r\n\r\n");
    if (!header_end) return;

    conn->header_done = true;
    conn->header_len = (size_t)(header_end - conn->buffer) + 4;

    // Parse request line
    const char *line_end = strstr(conn->buffer, "\r\n");
    if (!line_end) return;

    // "METHOD target HTTP/1.1": by hand (sscanf costs 900 bytes of this
    // core's nearly full stack, #46, and 9 KB of flash)
    char method[8] = {0};
    static char uri[256];
    {
        const char *b = conn->buffer;
        size_t m = 0, u = 0;
        while (*b != ' ' && b < line_end && m < sizeof(method) - 1) method[m++] = *b++;
        while (*b != ' ' && b < line_end) b++;          // a method longer than any we know
        while (*b == ' ') b++;
        while (*b != ' ' && b < line_end && u < sizeof(uri) - 1) uri[u++] = *b++;
        uri[u] = 0;
        if (!m || !u) {
            rest_send_response(conn, "400 Bad Request", "application/json", "{\"error\":\"bad request\"}");
            return;
        }
        // cut short: another target than the one asked for
        if (*b != ' ' && b < line_end) {
            refuse(conn, line_end + 2, "414 URI Too Long", "path", "The request is too long");
            return;
        }
    }

    const char *headers = line_end + 2;
    // Who may ask (docs/design/web-interface.md, "Security"). The name the
    // browser used must be the card's own: a foreign page that lets its own
    // name point at the card (DNS rebinding) is turned away here.
    {
        const char *host = get_header_value(headers, "Host");
        if (!host || !host_is_ours(host)) {
            refuse(conn, headers, "403 Forbidden", "host", "Open the card by its address");
            return;
        }
        // Every call of the API carries a header no page of another site can
        // send (it would need a preflight, which is never answered: no CORS
        // header anywhere), and an Origin, when there is one, is the card's.
        if (!strncmp(uri, "/api/", 5)) {
            const char *mark = get_header_value(headers, "X-MZPico");
            const char *origin = get_header_value(headers, "Origin");
            const size_t hl = strcspn(host, "\r");
            const bool own = !origin || (!strncasecmp(origin, "http://", 7) && strcspn(origin + 7, "\r") == hl && !strncasecmp(origin + 7, host, hl));
            if (!mark || mark[0] != '1' || mark[1] != '\r' || !own) {
                refuse(conn, headers, "403 Forbidden", "header", "Reload this page (calls need the header X-MZPico: 1)");
                return;
            }
        }
    }

    // A session for everything of the web interface but getting one, and
    // for the old calls that change something. (The old calls that only
    // read - status, heap, ramdisk - stay open to whoever sends the header:
    // they hold no secret, and the tools that watch a card use them.
    // /api/receive has its own key, the code its page shows.)
    {
        const bool post = !strcasecmp(method, "POST");
        const bool v1 = !strncmp(uri, "/api/v1/", 8);
        const bool getting = v1 && post && (!strcmp(uri + 8, "session:hello") || !strcmp(uri + 8, "session:login") || !strcmp(uri + 8, "session:pair"));
        const bool old_change = post && (!strncmp(uri, "/api/command", 12) || !strncmp(uri, "/api/ramdisk/", 13));
        uint8_t token[wa::TOKEN];
        sync_record();          // a password set anew ends the old sessions before this call, not after
        if (((v1 && !getting) || old_change) && !(token_of(headers, token) && wa::session(peer_of(conn, headers), token))) {
            if (wa::is_set()) refuse(conn, headers, "401 Unauthorized", "login", "Log in first");
            else refuse(conn, headers, "401 Unauthorized", "pair", "Set a password first: start Receive in Setup, it shows the code for it");
            return;
        }
    }

    // Determine content length (for POST)
    const char *cl = get_header_value(headers, "Content-Length");
    if (cl) {
        conn->content_length = (size_t)strtoul(cl, nullptr, 10);
    }

    const char *body = conn->buffer + conn->header_len;
    size_t body_len = (conn->len >= conn->header_len) ? (conn->len - conn->header_len) : 0;

    bool is_post = (strcasecmp(method, "POST") == 0);

    const bool is_put = strcasecmp(method, "PUT") == 0;
    if ((is_put || is_post) && strncmp(uri, "/api/receive?", 13) == 0) {
        if (is_put && !cl) rest_send_response(conn, "411 Length Required", "application/json", "{\"result\":\"failed\",\"text\":\"No Content-Length\"}\n");
        else up_request(conn, uri, headers, is_post);
        return;
    }
    // The web interface's page (gzipped in the flash, sent from there), and
    // the page that only sends files: it needs no password, only the code
    if (strcasecmp(method, "GET") == 0 && (!strcmp(uri, "/") || !strncmp(uri, "/?", 2))) {
        rest_send_flash(conn, "text/html; charset=utf-8", true, web_page_gz, web_page_gz_size);
        return;
    }
    if (strcasecmp(method, "GET") == 0 && (!strcmp(uri, "/send") || !strncmp(uri, "/send?", 6))) {
        // not copied: it lies in the flash
        rest_send_response(conn, "200 OK", "text/html; charset=utf-8", PAGE_HTML, 0);
        return;
    }
    if (is_post && body_len < conn->content_length) {
        return; // wait for more data
    }

    // Routing
    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/ping", 9) == 0) {
        rest_send_response(conn, "200 OK", "application/json", "{\"status\":\"ok\"}");
        return;
    }

    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/status", 11) == 0) {
        char *body_json = g_json_buf;
        uint32_t ms = to_ms_since_boot(get_absolute_time());
        int n = snprintf(body_json, sizeof(g_json_buf), "{\"status\":\"ok\",\"uptime_ms\":%lu,\"reset\":", (unsigned long)ms);
        n += mz_reset_diag_json(body_json + n, sizeof(g_json_buf) - (size_t)n - 1);
        n += snprintf(body_json + n, sizeof(g_json_buf) - (size_t)n - 1, ",\"heap\":");
        n += heap_diag_json(body_json + n, sizeof(g_json_buf) - (size_t)n - 1);
        if (n < (int)sizeof(g_json_buf) - 1) { body_json[n] = '}'; body_json[n + 1] = '\0'; }
        rest_send_response(conn, "200 OK", "application/json", body_json);
        return;
    }

    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/heap", 9) == 0) {
        heap_diag_json(g_json_buf, sizeof(g_json_buf));
        rest_send_response(conn, "200 OK", "application/json", g_json_buf);
        return;
    }

    // COW RAM disk: its state, and a pool clear armed for the next Z80 reset
    // (POST only since the web interface: no GET changes anything)
    if (strncmp(uri, "/api/ramdisk/clear", 18) == 0 && is_post) {
        ramdisk_cow_request_clear();
        rest_send_response(conn, "200 OK", "application/json",
                           "{\"clear\":\"armed: the pool clears at the next MZ-800 reset\"}");
        return;
    }
    // learn: relearn (blank image), freeze, unfreeze - at the next MZ-800 reset
    if (is_post &&
        strncmp(uri, "/api/ramdisk/", 13) == 0 &&
        (strcmp(uri + 13, "relearn") == 0 || strcmp(uri + 13, "freeze") == 0 ||
         strcmp(uri + 13, "unfreeze") == 0)) {
        if (ramdisk_cow_request(uri + 13) == 0)
            rest_send_response(conn, "200 OK", "application/json",
                               "{\"learn\":\"armed: applied at the next MZ-800 reset\"}");
        else
            rest_send_response(conn, "409 Conflict", "application/json",
                               "{\"error\":\"no learn RAM disk\"}");
        return;
    }
    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/ramdisk", 12) == 0 && (!uri[12] || uri[12] == '?')) {
        ramdisk_cow_json_full(g_json_buf, sizeof(g_json_buf));
        rest_send_response(conn, "200 OK", "application/json", g_json_buf);
        return;
    }

    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/last", 9) == 0) {
        char body_json[REST_MAX_CMD_SIZE + 32];
        snprintf(body_json, sizeof(body_json), "{\"last\":\"%s\"}", g_last_cmd);
        rest_send_response(conn, "200 OK", "application/json", body_json);
        return;
    }

    if (is_post && strncmp(uri, "/api/command", 12) == 0) {
        char cmd_decoded[REST_MAX_CMD_SIZE];
        cmd_decoded[0] = '\0';

        {
            // POST: handle either raw body or form-encoded cmd=...
        const char *cmd = nullptr;
        size_t cmd_len = body_len;
        if (body_len > 4 && strncmp(body, "cmd=", 4) == 0) {
            cmd = body + 4;
            cmd_len = body_len - 4;
        } else {
            cmd = body;
        }
        url_decode(cmd, cmd_len, cmd_decoded, sizeof(cmd_decoded));
        }

        if (cmd_decoded[0] == '\0') {
            rest_send_response(conn, "400 Bad Request", "application/json", "{\"error\":\"missing cmd\"}");
            return;
        }

        rest_handle_command(cmd_decoded);
        rest_send_response(conn, "200 OK", "application/json", "{\"ok\":true}");
        return;
    }

#ifdef WEB_DEV
    // a body of n bytes straight from the flash (the firmware's own image), to
    // try the sender: 0x10000000 + n must lie inside the image
    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/v1/blob", 12) == 0) {
        char v[12];
        uint32_t n = query_value(uri, "n", v, sizeof(v)) ? (uint32_t)strtoul(v, nullptr, 10) : 30000;
        if (n > 400000) n = 400000;
        rest_send_flash(conn, "application/octet-stream", false, blob_of(), n);
        return;
    }
#endif
    // ---- who is it (web_auth.hpp) ----
    if (is_post && !strcmp(uri, "/api/v1/session:hello")) {
        uint8_t salt[wa::SALT], nonce[wa::NONCE];
        sync_record();
        wa::hello(peer_of(conn, headers), salt, nonce);
        static char hs[2 * wa::SALT + 1], hn[2 * wa::NONCE + 1];
        to_hex(salt, wa::SALT, hs);
        to_hex(nonce, wa::NONCE, hn);
        snprintf(g_json_buf, sizeof(g_json_buf), "{\"ok\":true,\"set\":%s,\"salt\":\"%s\",\"nonce\":\"%s\"}\n", wa::is_set() ? "true" : "false", hs, hn);
        rest_send_response(conn, "200 OK", "application/json", g_json_buf);
        return;
    }
    if (is_post && !strcmp(uri, "/api/v1/session:login")) {
        static char v[2 * wa::HASH + 2], vn[2 * wa::NONCE + 2];
        uint8_t proof[wa::HASH], nonce[wa::NONCE], token[wa::TOKEN];
        if (!kv_value(body, "proof", v, sizeof(v)) || !from_hex(v, proof, wa::HASH) ||
            !kv_value(body, "nonce", vn, sizeof(vn)) || !from_hex(vn, nonce, wa::NONCE)) { job_fail(conn, "400 Bad Request", "proof", "nonce= and proof= are needed"); return; }
        sync_record();
        const wa::Login r = wa::login(peer_of(conn, headers), nonce, proof, token);
        if (r == wa::L_WAIT) { job_fail(conn, "429 Too Many Requests", "wait", "Wait a few seconds and try again"); return; }
        if (r != wa::L_OK) { job_fail(conn, "403 Forbidden", "password", "Wrong password"); return; }
        token_answer(conn, token);
        return;
    }
    if (is_post && !strcmp(uri, "/api/v1/session:logout")) {
        uint8_t token[wa::TOKEN];
        if (token_of(headers, token)) {
            wa::logout(token);
            // a browser's Setup ends with its session (not with another's): the next look drops the draft
            if (!memcmp(token, g_setup_tok, sizeof(token))) g_setup_ms = rx_ms() - WEB_SETUP_IDLE_MS - 1;
        }
        rest_send_response(conn, "200 OK", "application/json", "{\"ok\":true}\n");
        return;
    }
    // The password is set (or set anew) with the code Setup's Receive page
    // shows while it waits: by someone who stands at the MZ-800. What comes
    // is the salt and SHA-256(salt || password), never the password.
    if (is_post && !strcmp(uri, "/api/v1/session:pair")) {
        // everything of this request stays in its own variables until the
        // job has it: a request that fails must leave no trace, and none may
        // touch what another's job is storing
        static char code[8], hs[2 * wa::SALT + 2], hh[2 * wa::HASH + 2], text[wa::REC_TEXT + 1];
        uint8_t rec[wa::REC];
        if (!kv_value(body, "code", code, sizeof(code)) || !kv_value(body, "salt", hs, sizeof(hs)) || !kv_value(body, "hash", hh, sizeof(hh)) ||
            !from_hex(hs, rec, wa::SALT) || !from_hex(hh, rec + wa::SALT, wa::HASH)) { job_fail(conn, "400 Bad Request", "pair", "code=, salt= and hash= are needed"); return; }
        // can the card take it now? Asked BEFORE the code is looked at: "busy"
        // after a right code would tell which code is right, for nothing
        if (g_job.conn || g_job.own || wj::busy()) { rx::pair_heard(code); job_fail(conn, "503 Service Unavailable", "again", "Another request is under way, try again"); return; }
        if (!rx::pair_ok(code)) { job_fail(conn, "403 Forbidden", "code", "Wrong code, or too many tries: start Receive in Setup on the MZ-800 (again), it shows the code"); return; }
        wa::record_text(rec, text);
        job_request(conn, wj::OP_WEB_PASSWORD, text);
        if (g_job.conn == conn) { g_job.pair = true; g_job.peer = peer_of(conn, headers); }
        return;
    }
    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/v1/status", 14) == 0) { status_v1(conn); return; }
    if (is_post && !strcmp(uri, "/api/v1/setup:open")) {
        job_request(conn, wj::OP_SETUP_OPEN, "");
        if (g_job.conn == conn) {
            g_setup_ms = rx_ms();
            if (!token_of(headers, g_setup_tok)) memset(g_setup_tok, 0, sizeof(g_setup_tok));    // whose it is: its logout ends it
        }
        return;
    }
    if (is_post && !strcmp(uri, "/api/v1/setup:close")) { job_request(conn, wj::OP_SETUP_CLOSE, ""); return; }
    if (strcasecmp(method, "GET") == 0 && !strcmp(uri, "/api/v1/setup/pages")) { job_request(conn, wj::OP_SETUP_PAGES, ""); return; }
    // Setup's forms (setup_form.hpp): one FORM command of the card per call,
    // its records back as hex. POST also for the reading ones: the values do
    // not fit a request line. op: 1 rows, 2 field, 3 set, 4 dir, 5 save, 6 discard
    if (is_post && !strcmp(uri, "/api/v1/setup:form")) {
        static char arg[wj::ARG + 8], v[72];
        static const char *const NAME[] = { "op", "n", "page", "sec", "key", "val" };
        // a NUL would end a value early (and pass for a shorter one)
        if (strstr(body, "%00")) { job_fail(conn, "400 Bad Request", "param", "A value has a character that cannot be sent"); return; }
        size_t at = 0;
        unsigned op = 0;
        for (unsigned i = 0; i < 6; i++) {
            if (!kv_value(body, NAME[i], v, sizeof(v))) {
                // not there is empty; there and too long is refused
                const size_t nl = strlen(NAME[i]);
                bool there = false;
                for (const char *p = strstr(body, NAME[i]); p; p = strstr(p + 1, NAME[i])) if ((p == body || p[-1] == '&') && p[nl] == '=') there = true;
                if (there) { job_fail(conn, "400 Bad Request", "param", "A value is too long"); return; }
                v[0] = 0;
            }
            for (const char *c = v; *c; c++) if ((unsigned char)*c < 0x20) { job_fail(conn, "400 Bad Request", "param", "A value has a character that cannot be sent"); return; }
            if (i == 0) op = (unsigned)atoi(v);
            const size_t l = strlen(v);
            if (at + l + 2 > wj::ARG) { job_fail(conn, "400 Bad Request", "param", "The values are too long together"); return; }
            if (i) arg[at++] = 0x1F;
            memcpy(arg + at, v, l);
            at += l;
        }
        arg[at] = 0;
        job_request(conn, wj::OP_FORM, arg);
        // a changing call the card took: the browser's ten minutes begin again,
        // and the unsaved changes are this session's (its logout ends them)
        if ((op == 3 || op == 5 || op == 6) && g_job.conn == conn) {
            g_setup_ms = rx_ms();
            if (!token_of(headers, g_setup_tok)) memset(g_setup_tok, 0, sizeof(g_setup_tok));
        }
        return;
    }
    if (is_post && !strcmp(uri, "/api/v1/setup:fields")) {
        static char page[40];
        if (!kv_value(body, "page", page, sizeof(page)) || !page[0]) { job_fail(conn, "400 Bad Request", "param", "page= is missing or too long"); return; }
        for (const char *c = page; *c; c++) if ((unsigned char)*c < 0x20) { job_fail(conn, "400 Bad Request", "param", "page= has a character that cannot be sent"); return; }
        job_request(conn, wj::OP_FIELDS, page);
        return;
    }
    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/v1/files", 13) == 0) {
        static char path[wj::ARG];
        if (!query_value(uri, "path", path, sizeof(path))) { job_fail(conn, "400 Bad Request", "path", "path= is missing or too long"); return; }
        job_request(conn, wj::OP_LIST, path);
        return;
    }

    rest_send_response(conn, "404 Not Found", "application/json", "{\"error\":\"not found\"}");
}

static err_t rest_recv(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err) {
    RestConn *conn = (RestConn *)arg;
    if (!conn) return ERR_ARG;
    if (err != ERR_OK) {
        if (p) pbuf_free(p);
        rest_close_conn(conn);
        return err;
    }
    // A body from the flash is going out, or went: what the browser still
    // sends is no new request (the old one is still in the buffer and would
    // be answered again, into the middle of the body). It is taken and
    // thrown away - also after the last byte was handed to lwIP: closing
    // while the browser still sends makes lwIP reset the connection, and
    // what of the body is not out yet is lost. rest_poll closes it; the
    // browser's own closing ends it once everything is handed over.
    if (conn->sink) {
        if (p) { tcp_recved(tpcb, p->tot_len); pbuf_free(p); }
        else if (!conn->out_left) rest_close_conn(conn);
        return ERR_OK;
    }
    if (!p) {
        rest_close_conn(conn);
        return ERR_OK;
    }

    // its request is being answered by a job: what else it sends is taken
    // and thrown away (it must not fill the request buffer and end in a 413
    // inside the answer)
    if (g_job.conn == conn) {
        tcp_recved(tpcb, p->tot_len);
        pbuf_free(p);
        return ERR_OK;
    }
    conn->idle = 0;
    u16_t n = 0;                                        // what goes into the buffer
    if (!conn->body) {
        n = p->tot_len;
        if (n > REST_MAX_REQ_SIZE - 1 - conn->len) n = (u16_t)(REST_MAX_REQ_SIZE - 1 - conn->len);
        pbuf_copy_partial(p, conn->buffer + conn->len, n, 0);
        conn->len += n;
        tcp_recved(tpcb, n);
        if (!conn->responded) rest_parse_and_handle(conn);
        if (!conn->body && !conn->responded && n < p->tot_len) {
            tcp_recved(tpcb, p->tot_len - n);
            n = p->tot_len;
            rest_send_response(conn, "413 Payload Too Large", "application/json", "{\"error\":\"too large\"}");
        }
    }
    const u16_t rest = p->tot_len - n;
    if (rest && conn->body && !conn->responded) {       // rest_api_poll() passes it on
        if (conn->held) pbuf_cat(conn->held, p);
        else {
            conn->held = p;
            for (conn->held_at = n; conn->held_at >= conn->held->len; ) { conn->held_at -= conn->held->len; held_next(conn); }
        }
        return ERR_OK;
    }
    pbuf_free(p);
    if (rest) tcp_recved(tpcb, rest);
    if (conn->drain) conn->left -= rest < conn->left ? rest : conn->left;
    if (conn->responded && !(conn->drain && conn->left)) rest_close_conn(conn);
    return ERR_OK;
}

static void rest_err(void *arg, err_t err) {
    (void)err;
    RestConn *conn = (RestConn *)arg;
    if (conn) {
        conn->pcb = nullptr;
        up_leave(conn);
        conn_forget(conn);
        free(conn);
    }
}

static err_t rest_poll(void *arg, struct tcp_pcb *tpcb) {
    RestConn *conn = (RestConn *)arg;
    if (!conn || !tpcb) return ERR_OK;
    // answered; or a browser's connection kept in reserve: there are only five
    if (conn->out_left) out_more(conn);                 // a tcp_write that found no memory is tried again here
    const bool over = conn->drain ? rx_ms() - conn->drain_ms > UP_DRAIN_MS : conn->responded || (conn != g_up.conn && ++conn->idle > 5);
    if (over) rest_close_conn(conn);
    return ERR_OK;
}

static err_t rest_accept(void *arg, struct tcp_pcb *newpcb, err_t err) {
    (void)arg;
    if (err != ERR_OK || !newpcb) return ERR_VAL;

    // A place for it. When all are taken, a connection on which not a byte
    // came yet goes (a browser keeps some open in reserve) - the one that waited
    // longest; when every one is at work, the new one is refused
    RestConn **slot = nullptr;
    for (auto &c : g_conns) if (!c) { slot = &c; break; }
    if (!slot) {
        for (auto &c : g_conns)
            if (!c->len && !c->header_done && !c->body && !c->responded && c != g_up.conn && (!slot || c->idle > (*slot)->idle)) slot = &c;
        if (!slot) { tcp_abort(newpcb); return ERR_ABRT; }
        rest_close_conn(*slot);         // empties the slot
    }

    RestConn *conn = (RestConn *)calloc(1, sizeof(RestConn));
    if (!conn) {
        tcp_abort(newpcb);
        return ERR_ABRT;
    }
    *slot = conn;

    conn->pcb = newpcb;
    tcp_arg(newpcb, conn);
    tcp_recv(newpcb, rest_recv);
    tcp_err(newpcb, rest_err);
    tcp_poll(newpcb, rest_poll, 4);
    return ERR_OK;
}

static struct tcp_pcb *listen_on(int port) {
    struct tcp_pcb *p = tcp_new_ip_type(IPADDR_TYPE_ANY);
    if (!p) return nullptr;
    if (tcp_bind(p, IP_ANY_TYPE, (u16_t)port) != ERR_OK) { tcp_close(p); return nullptr; }
    p = tcp_listen_with_backlog(p, 2);
    if (p) tcp_accept(p, rest_accept);
    return p;
}

// A port that cannot be had now (a connection of the last WiFi session still
// holds it: lwIP keeps a closed one for two minutes) is asked for again from
// rest_api_poll; the server counts as started either way
static void listen_all(void) {
    if (!g_listen_pcb) g_listen_pcb = listen_on(REST_API_PORT);
    if (REST_API_PORT_OLD >= 0 && !g_listen_old) g_listen_old = listen_on(REST_API_PORT_OLD);
    g_listen_ms = rx_ms();
}

int rest_api_init(void) {
    if (g_started) return 0;
    g_started = true;
    listen_all();
    printf("Web server on port %d%s\n", REST_API_PORT, g_listen_pcb ? "" : " (not yet: the port is taken)");
    return 0;
}

void rest_api_shutdown(void) {
    if (!g_started) return;
    // the WiFi goes: no more of that file, and nobody is connected any more
    for (auto &c : g_conns) if (c) rest_close_conn(c);
    if (g_listen_pcb) { tcp_close(g_listen_pcb); g_listen_pcb = nullptr; }
    if (g_listen_old) { tcp_close(g_listen_old); g_listen_old = nullptr; }
    g_started = false;
}

void rest_api_set_command_handler(RestApiCommandHandler handler) {
    g_cmd_handler = handler;
}

const char *rest_api_last_command(void) {
    return g_last_cmd;
}

#endif // USE_PICO_W
