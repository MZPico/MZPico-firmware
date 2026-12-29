#ifdef USE_PICO_W

#include "rest_api.hpp"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

#include "pico/stdlib.h"
#include "lwip/tcp.h"
#include "heap_diag.h"
#include "receive.hpp"
#ifdef WEB_SPIKE
#include "web_spike.hpp"
#endif
// src/mz_devices/ramdisk.cpp
extern "C" int ramdisk_cow_json(char *buf, size_t len);
extern "C" void ramdisk_cow_request_clear(void);
extern "C" int ramdisk_cow_json_full(char *buf, size_t len);
extern "C" int ramdisk_cow_request(const char *what);
// src/mz_devices.cpp: the last Z80 reset's flush/softReset timing
extern "C" int mz_reset_diag_json(char *buf, size_t len);


#ifndef REST_API_PORT
#define REST_API_PORT 8080
#endif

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
};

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

static struct tcp_pcb *g_listen_pcb = nullptr;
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
        if (!line_end) break;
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
static void up_leave(RestConn *conn) {
    if (conn->held) { pbuf_free(conn->held); conn->held = nullptr; }
    if (g_up.conn != conn) return;
    // STORE: all of it is there, it may be finished
    if (g_up.phase == g_up.ANSWER || g_up.phase == g_up.DATA) rx::give_up();
    g_up.conn = nullptr;
}

static void rest_close_conn(RestConn *conn) {
    if (!conn) return;
    up_leave(conn);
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
static bool query_value(const char *uri, const char *name, char *out, size_t out_len) {
    const size_t nl = strlen(name);
    for (const char *p = strchr(uri, '?'); p; p = strchr(p, '&')) {
        p++;
        if (strncmp(p, name, nl) || p[nl] != '=') continue;
        p += nl + 1;
        // one more than fits shows that it does not
        return url_decode(p, strcspn(p, "&"), out, out_len) + 1 < out_len;
    }
    return false;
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

void rest_api_poll(void) {
    #ifdef WEB_SPIKE
    spike::core0_poll();
    #endif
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

static void rest_parse_and_handle(RestConn *conn) {
    conn->buffer[conn->len] = '\0';
    const char *header_end = strstr(conn->buffer, "\r\n\r\n");
    if (!header_end) return;

    conn->header_done = true;
    conn->header_len = (size_t)(header_end - conn->buffer) + 4;

    // Parse request line
    const char *line_end = strstr(conn->buffer, "\r\n");
    if (!line_end) return;

    char method[8] = {0};
    char uri[256] = {0};
    if (sscanf(conn->buffer, "%7s %255s", method, uri) != 2) {
        rest_send_response(conn, "400 Bad Request", "application/json", "{\"error\":\"bad request\"}");
        return;
    }

    // Determine content length (for POST)
    const char *headers = line_end + 2;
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
    if (strcasecmp(method, "GET") == 0 && (!strcmp(uri, "/") || !strncmp(uri, "/?", 2))) {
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
    if (strncmp(uri, "/api/ramdisk/clear", 18) == 0 &&
        (strcasecmp(method, "POST") == 0 || strcasecmp(method, "GET") == 0)) {
        ramdisk_cow_request_clear();
        rest_send_response(conn, "200 OK", "application/json",
                           "{\"clear\":\"armed: the pool clears at the next MZ-800 reset\"}");
        return;
    }
    // learn: relearn (blank image), freeze, unfreeze - at the next MZ-800 reset
    if ((strcasecmp(method, "POST") == 0 || strcasecmp(method, "GET") == 0) &&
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
    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/ramdisk", 12) == 0) {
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

    if ((strcasecmp(method, "GET") == 0 || is_post) && strncmp(uri, "/api/command", 12) == 0) {
        char cmd_decoded[REST_MAX_CMD_SIZE];
        cmd_decoded[0] = '\0';

        if (strcasecmp(method, "GET") == 0) {
            const char *q = strchr(uri, '?');
            if (q) {
                const char *cmd = strstr(q + 1, "cmd=");
                if (cmd) {
                    cmd += 4;
                    const char *end = strchr(cmd, '&');
                    size_t cmd_len = end ? (size_t)(end - cmd) : strlen(cmd);
                    url_decode(cmd, cmd_len, cmd_decoded, sizeof(cmd_decoded));
                }
            }
        } else {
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

    #ifdef WEB_SPIKE
    // DIAGNOSTIC BUILD ONLY (#87): web_spike.hpp
    if (strcasecmp(method, "GET") == 0 && strncmp(uri, "/api/spike", 10) == 0) {
        char v[16];
        if (query_value(uri, "way", v, sizeof(v))) {
            const spike::Way way = v[0] == 'b' ? spike::W_B : v[0] == 'c' ? spike::W_C : v[0] == 'd' ? spike::W_D : spike::W_NONE;
            spike::Op op = spike::OP_SPIN;
            uint32_t us = 1000, n = 1, gap = 100;
            if (query_value(uri, "op", v, sizeof(v)) && v[0] == 'l') op = spike::OP_LIST;
            if (query_value(uri, "us", v, sizeof(v))) us = (uint32_t)strtoul(v, nullptr, 10);
            if (query_value(uri, "n", v, sizeof(v))) n = (uint32_t)strtoul(v, nullptr, 10);
            if (query_value(uri, "gap", v, sizeof(v))) gap = (uint32_t)strtoul(v, nullptr, 10);
            spike::request(way, op, us, n, gap);
        }
        spike::json(g_json_buf, sizeof(g_json_buf));
        rest_send_response(conn, "200 OK", "application/json", g_json_buf);
        return;
    }
    #endif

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
    if (!p) {
        rest_close_conn(conn);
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
        free(conn);
    }
}

static err_t rest_poll(void *arg, struct tcp_pcb *tpcb) {
    RestConn *conn = (RestConn *)arg;
    if (!conn || !tpcb) return ERR_OK;
    // answered; or a browser's connection kept in reserve: there are only five
    const bool over = conn->drain ? rx_ms() - conn->drain_ms > UP_DRAIN_MS : conn->responded || (conn != g_up.conn && ++conn->idle > 5);
    if (over) rest_close_conn(conn);
    return ERR_OK;
}

static err_t rest_accept(void *arg, struct tcp_pcb *newpcb, err_t err) {
    (void)arg;
    if (err != ERR_OK || !newpcb) return ERR_VAL;

    RestConn *conn = (RestConn *)calloc(1, sizeof(RestConn));
    if (!conn) {
        tcp_abort(newpcb);
        return ERR_MEM;
    }

    conn->pcb = newpcb;
    tcp_arg(newpcb, conn);
    tcp_recv(newpcb, rest_recv);
    tcp_err(newpcb, rest_err);
    tcp_poll(newpcb, rest_poll, 4);
    return ERR_OK;
}

int rest_api_init(void) {
    if (g_started) return 0;

    g_listen_pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
    if (!g_listen_pcb) return -1;

    err_t err = tcp_bind(g_listen_pcb, IP_ANY_TYPE, REST_API_PORT);
    if (err != ERR_OK) {
        tcp_close(g_listen_pcb);
        g_listen_pcb = nullptr;
        return -2;
    }

    g_listen_pcb = tcp_listen_with_backlog(g_listen_pcb, 2);
    if (!g_listen_pcb) return -3;

    tcp_accept(g_listen_pcb, rest_accept);
    g_started = true;
    printf("REST API listening on port %d\n", REST_API_PORT);
    return 0;
}

void rest_api_shutdown(void) {
    if (!g_started) return;
    if (g_up.conn) rest_close_conn(g_up.conn);          // the WiFi goes: no more of that file
    if (g_listen_pcb) {
        tcp_close(g_listen_pcb);
        g_listen_pcb = nullptr;
    }
    g_started = false;
}

void rest_api_set_command_handler(RestApiCommandHandler handler) {
    g_cmd_handler = handler;
}

const char *rest_api_last_command(void) {
    return g_last_cmd;
}

#endif // USE_PICO_W
