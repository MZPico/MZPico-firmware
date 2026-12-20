// MZPico NET relay link: WebSocket client on raw lwIP (core 0). See net_relay.hpp.
#include "net_relay.hpp"

#include <cstring>
#include <cstdio>
#include <cstdlib>

#include "net_json.hpp"

// A full barrier between the cores: the payload is written before the index
// that publishes it, and read after the index that announces it. The RP2040's
// M0+ cores need no more than a compiler barrier today, but __dmb() states it.
#if defined(NET_RELAY_HOST_TEST) || defined(UNICARD_HOST_SIM)
#define NET_BARRIER() __sync_synchronize()
#else
#include "hardware/sync.h"
#define NET_BARRIER() __dmb()
#endif

#ifdef USE_PICO_W
#include "pico/cyw43_arch.h"
#include "pico/time.h"
#include "lwip/tcp.h"
#include "lwip/dns.h"
#include "cloud_fs.hpp"
#endif

// ---------------- SPSC queues ----------------

// Outbound: core 1 pushes (head), core 0 sends and drops (tail); neither ever
// writes the other's index. Each line carries the open it was pushed under
// (its socket's generation), so core 0 sends a line only on that socket,
// drops the lines of a socket gone, and stops at a line of a socket it has
// not started yet. (Core 1 once cleared the queue at an open with tail =
// head: racing core 0's drop, tail passed head and the queue read as full.)
struct OutLine {
    uint32_t gen;                 // g_open_req when it was pushed
    char text[NET_LINE_MAX];
};
struct LineQueue {
    OutLine lines[NET_QUEUE_LEN];
    volatile uint32_t head = 0;   // producer (core 1)
    volatile uint32_t tail = 0;   // consumer (core 0)
    bool push(uint32_t gen, const char* s) {
        uint32_t h = head, t = tail;
        if (h - t >= NET_QUEUE_LEN) return false;
        OutLine& l = lines[h % NET_QUEUE_LEN];
        l.gen = gen;
        strncpy(l.text, s, NET_LINE_MAX - 1);
        l.text[NET_LINE_MAX - 1] = 0;
        NET_BARRIER();
        head = h + 1;
        return true;
    }
    // the oldest line, left in the queue (drop() takes it out once it is sent)
    const OutLine* peek() {
        uint32_t h = head, t = tail;
        if (h == t) return nullptr;
        NET_BARRIER();
        return &lines[t % NET_QUEUE_LEN];
    }
    void drop() {
        NET_BARRIER();
        tail = tail + 1;
    }
};

static_assert((NET_IN_RING & (NET_IN_RING - 1)) == 0, "NET_IN_RING must be a power of two");
static_assert(NET_LINE_MAX - 1 <= 255, "a text record's length is one byte");

// Inbound records: kind, payload length, payload. Byte counters, so a record
// may wrap around the end of the buffer. Core 0 produces (lwIP callbacks and
// net_relay_poll), core 1 consumes (net_relay_pop).
enum : uint8_t { REC_TEXT = NET_IN_TEXT, REC_INPUT = NET_IN_INPUT, REC_MARK = 3 };

struct InRing {
    uint8_t buf[NET_IN_RING];
    volatile uint32_t head = 0;   // producer (core 0)
    volatile uint32_t tail = 0;   // consumer (core 1)
    // Producer: the records that did not fit, with the socket they were for:
    // (generation & 0xffff) << 16 | count, one word so that core 1 never
    // reads a count with another socket's generation. A loss of an old
    // socket's record (core 0 past in_line's gate when core 1 opened or
    // closed) is not the new socket's: once a base taken at the open, it
    // failed the new room's CREATE or JOIN with error 11.
    volatile uint32_t lost = 0;
    bool put(uint8_t kind, const uint8_t* p, uint32_t n, uint32_t gen) {
        uint32_t h = head, t = tail;
        if (NET_IN_RING - (h - t) < n + 2) {
#ifdef NET_RELAY_HOST_TEST
            if (net_relay_test_loss_hook) net_relay_test_loss_hook();
#endif
            uint32_t w = lost, g = gen & 0xffff;
            uint32_t c = (w >> 16) == g ? (w & 0xffff) : 0;
            if (c < 0xffff) c++;
            lost = (g << 16) | c;
            return false;
        }
        buf[h++ % NET_IN_RING] = kind;
        buf[h++ % NET_IN_RING] = (uint8_t)n;
        for (uint32_t i = 0; i < n; i++) buf[h++ % NET_IN_RING] = p[i];
        NET_BARRIER();
        head = h;
        return true;
    }
    // kind (0: empty); the payload into out (at most max bytes are kept)
    uint8_t get(uint8_t* out, uint32_t max, uint32_t* n) {
        uint32_t h = head, t = tail;
        if (h == t) return 0;
        NET_BARRIER();
        uint8_t kind = buf[t++ % NET_IN_RING];
        uint32_t len = buf[t++ % NET_IN_RING];
        for (uint32_t i = 0; i < len; i++, t++) if (i < max) out[i] = buf[t % NET_IN_RING];
        *n = len < max ? len : max;
        NET_BARRIER();
        tail = t;
        return kind;
    }
    void clear() { tail = head; }   // consumer side only
};

static LineQueue g_out;   // core 1 -> relay
static InRing g_in;       // relay -> core 1
#ifdef NET_RELAY_HOST_TEST
void (*net_relay_test_loss_hook)() = nullptr;
#endif

// ---------------- shared request flags ----------------

static char g_host[NET_HOST_MAX] = "api.mzpico.com";
static uint16_t g_port = 80;
// An open's path and the new socket's first line (the create or join), in
// two buffers by the open's parity: core 1 fills the one of open n + 1
// while core 0 may still read open n's. The first line goes with the open,
// not through g_out: the queue may still hold the old socket's lines that
// did not fit, and the request must not wait behind them, nor be refused.
struct OpenReq {
    char path[NET_PATH_MAX];
    char first[NET_LINE_MAX];
};
static OpenReq g_req[2];
static volatile uint32_t g_open_req = 0;    // bumped by core 1 for every open
static volatile uint32_t g_open_ack = 0;    // core 0's copy
static bool g_first_due = false;            // core 0: the current socket's first line not sent yet
// A close: core 1 writes the open it closes (its last), core 0 the open whose
// socket it closed. Each word has one writer: a flag that core 1 set and
// core 0 cleared could lose a close (an open and a close between core 0's
// two looks, or core 0's clear over a newer close) and start a socket for a
// room the player had left.
static volatile uint32_t g_close_req = 0;
static uint32_t g_close_ack = 0;            // core 0 only
static volatile bool g_socket_open = false;

void net_relay_set_config(const char* host, uint16_t port) {
    if (host && host[0]) { strncpy(g_host, host, sizeof(g_host) - 1); g_host[sizeof(g_host) - 1] = 0; }
    if (port) g_port = port;
}

// core 1 only: the open whose mark it waits for; records before that mark
// (the previous socket's last lines) are skipped. After a close nothing is
// read until the next open's mark: a late room or start line of the old
// socket cannot bring its state back.
static uint32_t g_want_mark = 0;
static bool g_in_synced = true;
static bool g_lost_live = false;            // losses count (an open, no close since)

bool net_relay_open(const char* path, const char* first) {
    if (first && strlen(first) > NET_LINE_MAX - 1) return false;
    NET_BARRIER();                          // the last open's g_open_req store before this one's buffer
    uint32_t gen = g_open_req + 1;
    OpenReq& r = g_req[gen & 1];
    strncpy(r.path, path, sizeof(r.path) - 1);
    r.path[sizeof(r.path) - 1] = 0;
    strcpy(r.first, first ? first : "");
    g_in.clear();
    g_want_mark = gen;                      // (also the generation of the lines pushed from now on)
    g_in_synced = false;
    g_lost_live = true;                     // (a close still pending: core 0 closes that socket first)
    NET_BARRIER();
    g_open_req = gen;
    return true;
}

void net_relay_close() {
    g_close_req = g_want_mark;              // first: core 0 stores nothing more of this socket
    NET_BARRIER();
    g_in.clear();                           // consumer side: the producer only reads tail
    g_in_synced = false;
    g_lost_live = false;
}
bool net_relay_push(const char* line) { return g_out.push(g_want_mark, line); }
uint32_t net_relay_lost() {
    if (!g_lost_live) return 0;
    uint32_t w = g_in.lost;
    return (w >> 16) == (g_want_mark & 0xffff) ? (w & 0xffff) : 0;
}

// ---------------- the upgrade request ----------------

static const char REQ_FMT[] =
    "GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
    "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nUser-Agent: %s\r\n\r\n";
constexpr unsigned NET_WS_KEY_LEN = 24;     // 16 bytes, base64

// "MZPico/<firmware version> netq/1" (just "MZPico netq/1" in a build
// without -DVERSION); the relay looks for the netq token (net_relay.hpp)
#ifndef MZPICO_VERSION
#define MZPICO_VERSION ""
#endif
static const char UA_VERSIONED[] = "MZPico/" MZPICO_VERSION " " NET_USER_AGENT_MARK;
static const char UA_PLAIN[] = "MZPico " NET_USER_AGENT_MARK;
static const char* user_agent() { return MZPICO_VERSION[0] ? UA_VERSIONED : UA_PLAIN; }

// The longest request: the format less its four "%s", the longest path,
// host, key and User-Agent (the versioned one is never shorter): 128 + 95 +
// 63 + 24 + 14 + the version's length = 324 + it (the old buffer held 320).
const unsigned NET_REQ_MAX = (sizeof(REQ_FMT) - 1 - 4 * 2) + (NET_PATH_MAX - 1) + (NET_HOST_MAX - 1) +
                             NET_WS_KEY_LEN + (sizeof(UA_VERSIONED) - 1);
static_assert(sizeof(UA_VERSIONED) >= sizeof(UA_PLAIN), "the versioned User-Agent bounds the request");

int net_ws_request(char* buf, unsigned cap, const char* path, const char* host, const char* key) {
    int n = snprintf(buf, cap, REQ_FMT, path, host, key, user_agent());
    return (n < 0 || (unsigned)n >= cap) ? -1 : n;
}

static uint32_t g_rand = 0x2545F491;   // the frames' masks and the handshake key
static uint32_t xr() { g_rand ^= g_rand << 13; g_rand ^= g_rand >> 17; g_rand ^= g_rand << 5; return g_rand; }

unsigned net_ws_frame(uint8_t* out, unsigned cap, uint8_t op, const char* payload, uint16_t n, uint32_t mask) {
    unsigned h = 0, len = (n < 126 ? 6u : 8u) + n;
    if (len > cap) return 0;
    out[h++] = 0x80 | op;
    if (n < 126) out[h++] = 0x80 | n;
    else { out[h++] = 0x80 | 126; out[h++] = n >> 8; out[h++] = n & 0xff; }
    uint8_t m[4] = {(uint8_t)mask, (uint8_t)(mask >> 8), (uint8_t)(mask >> 16), (uint8_t)(mask >> 24)};
    memcpy(out + h, m, 4); h += 4;
    for (uint16_t i = 0; i < n; i++) out[h + i] = (uint8_t)payload[i] ^ m[i & 3];
    return len;
}


// Core 0 takes the open core 1 asked for: the lines of the sockets before
// it are dropped (they did not fit in time; their socket is gone), and the
// new socket's first line is due once it is open.
// The lost word restarts at the new generation (core 0 is its only writer),
// so a word 65536 opens old cannot pass for the new socket's.
[[maybe_unused]] static void out_take_open(uint32_t req) {
    g_open_ack = req;
    g_in.lost = (req & 0xffff) << 16;
    NET_BARRIER();
    g_first_due = g_req[g_open_ack & 1].first[0] != 0;
    const OutLine* l;
    while ((l = g_out.peek()) != nullptr && (int32_t)(l->gen - g_open_ack) < 0) g_out.drop();
}

void net_relay_drain(bool (*send)(const uint8_t* frame, unsigned len)) {
    static uint8_t f[NET_WS_FRAME_MAX];
    if (g_first_due) {
        uint32_t gen = g_open_ack;
        const char* l = g_req[gen & 1].first;
        unsigned n = net_ws_frame(f, sizeof(f), 0x1, l, (uint16_t)strnlen(l, NET_LINE_MAX - 1), xr());
#ifdef NET_RELAY_HOST_TEST
        if (net_relay_test_frame_hook) net_relay_test_frame_hook();
#endif
        NET_BARRIER();
        if (g_open_req != gen) return;           // another open since: this socket is gone (and the copy maybe torn)
        if (n && !send(f, n)) return;            // no room now: first, next time
        g_first_due = false;
    }
    const OutLine* o;
    while ((o = g_out.peek()) != nullptr) {
        int32_t d = (int32_t)(o->gen - g_open_ack);
        if (d > 0) return;                       // a socket not started yet: its lines wait for it
        if (d == 0) {
            unsigned n = net_ws_frame(f, sizeof(f), 0x1, o->text, (uint16_t)strlen(o->text), xr());
            if (n && !send(f, n)) return;        // no room now: this line first, next time
        }
        g_out.drop();                            // (a line of a socket gone: dropped unsent)
    }
}

bool net_relay_pop(NetIn* out) {
    uint8_t p[NET_LINE_MAX];
    uint32_t n;
    for (;;) {
        uint8_t kind = g_in.get(p, sizeof(p), &n);
        if (!kind) return false;
        if (kind == REC_MARK) {
            uint32_t gen = n >= 4 ? (p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24)) : 0;
            if (gen == g_want_mark) g_in_synced = true;
            continue;
        }
        if (!g_in_synced) continue;
        out->kind = kind;
        if (kind == REC_INPUT && n >= 6) {
            out->frame = p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
            out->slot = p[4];
            out->n = p[5] > 4 ? 4 : p[5];
            if (out->n > n - 6) out->n = (uint8_t)(n - 6);
            memcpy(out->data, p + 6, out->n);
            return true;
        }
        if (kind == REC_TEXT) {
            memcpy(out->text, p, n);
            out->text[n < NET_LINE_MAX ? n : NET_LINE_MAX - 1] = 0;
            return true;
        }
    }
}

// ---------------- core 0: what arrives ----------------

// A line from the relay (or the link's own notices). An "input" line becomes
// a binary record (frame, slot, bytes), anything else is kept as text. While
// core 1 waits for a new socket (open requested, not yet started) the old
// socket's lines are moot and not stored, so they cannot fill the ring.
[[maybe_unused]] static void in_line(const char* l) {
    if (g_open_req != g_open_ack || (int32_t)(g_close_req - g_open_ack) >= 0) return;   // (nor of a socket closed)
    uint32_t gen = g_open_ack;
    char op[8], hex[2 * 4 + 1];
    long frame, slot;
    if (json_str(l, "op", op, sizeof(op)) && !strcmp(op, "input") &&
        (frame = json_int(l, "frame", -1)) >= 0 && (slot = json_int(l, "slot", -1)) >= 0 && slot < 255 &&
        json_find(l, "data")) {
        uint8_t r[6 + 4];
        json_str(l, "data", hex, sizeof(hex));
        uint8_t n = (uint8_t)hex_decode(hex, r + 6, 4);
        r[0] = (uint8_t)frame; r[1] = (uint8_t)(frame >> 8); r[2] = (uint8_t)(frame >> 16); r[3] = (uint8_t)(frame >> 24);
        r[4] = (uint8_t)slot; r[5] = n;
        g_in.put(REC_INPUT, r, 6u + n, gen);
        return;
    }
    uint32_t n = (uint32_t)strlen(l);
    if (n > NET_LINE_MAX - 1) n = NET_LINE_MAX - 1;
    g_in.put(REC_TEXT, reinterpret_cast<const uint8_t*>(l), n, gen);
}

// Core 0 starts the socket of open number gen: what follows belongs to it
[[maybe_unused]] static void in_mark(uint32_t gen) {
    uint8_t r[4] = {(uint8_t)gen, (uint8_t)(gen >> 8), (uint8_t)(gen >> 16), (uint8_t)(gen >> 24)};
    g_in.put(REC_MARK, r, 4, gen);
}

// Core 0 takes core 1's requests: a close of its socket (or of a later
// open: its socket is gone either way) first, so that a LEAVE's line goes
// out even when a CREATE or JOIN follows before this poll; then the open,
// whose socket starts unless it was closed already.
[[maybe_unused]] static void link_control(void (*start)(), void (*close_socket)()) {
    uint32_t req = g_open_req;
    NET_BARRIER();
    uint32_t cl = g_close_req;
#ifdef NET_RELAY_HOST_TEST
    if (net_relay_test_poll_hook) net_relay_test_poll_hook();
#endif
    if (g_close_ack != g_open_ack && (int32_t)(cl - g_open_ack) >= 0) {
        close_socket();
        g_first_due = false;
        g_close_ack = g_open_ack;
    }
    if (req != g_open_ack) {
        out_take_open(req);
        if (cl == req) { g_first_due = false; g_close_ack = req; }   // closed before it started
        else start();
    }
}

#ifdef NET_RELAY_HOST_TEST
void (*net_relay_test_frame_hook)() = nullptr;
void (*net_relay_test_poll_hook)() = nullptr;
static bool (*g_test_send)(const uint8_t*, unsigned);
static uint32_t g_test_started, g_test_closed;
static void test_start() { g_test_started++; in_mark(g_open_ack); }
static void test_close() { g_test_closed++; if (g_test_send) net_relay_drain(g_test_send); }
void net_relay_test_poll(bool (*send)(const uint8_t*, unsigned)) {
    g_test_send = send;
    link_control(test_start, test_close);
}
uint32_t net_relay_test_started() { return g_test_started; }
uint32_t net_relay_test_closed() { return g_test_closed; }
void net_relay_test_feed(const char* line) { in_line(line); }
void net_relay_test_mark() { net_relay_test_poll(nullptr); }
uint32_t net_relay_ring_used() { return g_in.head - g_in.tail; }
uint32_t net_relay_ring_head() { return g_in.head; }
#endif
bool net_relay_socket_open() { return g_socket_open; }

#ifndef USE_PICO_W
#ifdef NET_RELAY_HOST_TEST
bool net_relay_linked() { return true; }
#else
bool net_relay_linked() { return false; }
#endif
void net_relay_poll() {}
#else

bool net_relay_linked() { return cloud_wifi_state() == CloudWifiState::CONNECTED && g_host[0] != 0; }

// ---------------- WebSocket client (core 0, lwIP context) ----------------

enum class Ws : uint8_t { IDLE, RESOLVING, CONNECTING, HANDSHAKE, OPEN, CLOSING };

static Ws g_ws = Ws::IDLE;
static struct tcp_pcb* g_pcb = nullptr;
static ip_addr_t g_addr;
// Handshake reply: only the status line and the blank-line terminator matter
// (Cloudflare's reply is ~600 bytes of headers, so it is not buffered)
static char g_hs_line[16];                  // first bytes of the status line
static uint8_t g_hs_len = 0;
static uint32_t g_hs_tail = 0;              // last four bytes received
static uint32_t g_started_ms = 0;           // for the connect/handshake timeout
constexpr uint32_t NET_CONNECT_TIMEOUT_MS = 15000;
static char g_frame[NET_LINE_MAX];        // payload of the frame being read
static uint32_t g_frame_len = 0, g_frame_need = 0;
static uint8_t g_frame_op = 0, g_frame_hdr = 0;   // 0 = expecting a header

static void ws_reset(bool notify) {
    if (g_pcb) {
        tcp_arg(g_pcb, nullptr); tcp_recv(g_pcb, nullptr); tcp_err(g_pcb, nullptr); tcp_sent(g_pcb, nullptr); tcp_poll(g_pcb, nullptr, 0);
        if (tcp_close(g_pcb) != ERR_OK) tcp_abort(g_pcb);
        g_pcb = nullptr;
    }
    bool was_open = g_socket_open;
    g_socket_open = false;
    g_ws = Ws::IDLE;
    g_hs_len = 0; g_hs_tail = 0; g_frame_hdr = 0; g_frame_len = g_frame_need = 0;
    if (notify && was_open) in_line("{\"op\":\"link\",\"linked\":0}");
}

// One frame to the socket in a single tcp_write, or nothing: two writes (the
// header, then the payload) could leave the header alone in the stream when
// the second ran out of room (TCP_SND_QUEUELEN, MEM_SIZE: a Wi-Fi stall with
// a window of lines unacked), and the relay, reading the next line as that
// payload, closed the socket: CONNECTION LOST. tcp_write takes all or nothing.
static bool ws_write(const uint8_t* f, unsigned len) {
    if (!g_pcb) return true;          // (no socket: the line goes, as it always did)
    if (tcp_sndbuf(g_pcb) < len || tcp_sndqueuelen(g_pcb) + 2 > TCP_SND_QUEUELEN) return false;
    err_t e = tcp_write(g_pcb, f, (u16_t)len, TCP_WRITE_FLAG_COPY);
    return e != ERR_MEM;              // (another error: the socket is failing; its err callback says so)
}

static void ws_send_frame(uint8_t op, const char* payload, uint16_t n) {   // a pong or a close
    static uint8_t f[NET_WS_FRAME_MAX];
    unsigned len = net_ws_frame(f, sizeof(f), op, payload, n, xr());
    if (len && g_pcb && ws_write(f, len)) tcp_output(g_pcb);
}

// The queued lines, in order; one that does not fit now waits, with those
// behind it, for the next poll (core 0 polls continuously; the ACKs make room)
static void ws_flush_out() {
    if (g_ws != Ws::OPEN || !g_pcb) return;
    net_relay_drain(ws_write);
    if (g_pcb) tcp_output(g_pcb);
}

// one payload byte at a time: frames are small (< 320 bytes) and rare
static void ws_feed(uint8_t b) {
    if (g_frame_hdr == 0) {           // first header byte
        g_frame_op = b & 0x0f;
        g_frame_hdr = 1;
        return;
    }
    if (g_frame_hdr == 1) {           // length byte (server frames are unmasked)
        uint8_t len = b & 0x7f;
        if (len < 126) { g_frame_need = len; g_frame_hdr = 4; }
        else if (len == 126) { g_frame_hdr = 2; g_frame_need = 0; }
        else { g_frame_hdr = 99; }    // 64-bit length: not for us
        g_frame_len = 0;
        if (g_frame_hdr == 4 && g_frame_need == 0) goto done;
        return;
    }
    if (g_frame_hdr == 2) { g_frame_need = (uint32_t)b << 8; g_frame_hdr = 3; return; }
    if (g_frame_hdr == 3) { g_frame_need |= b; g_frame_hdr = 4; if (g_frame_need == 0) goto done; return; }
    if (g_frame_hdr == 99) return;    // drop until reset
    if (g_frame_len < sizeof(g_frame) - 1) g_frame[g_frame_len] = (char)b;
    g_frame_len++;
    if (g_frame_len < g_frame_need) return;
done:
    {
        uint32_t n = g_frame_len < sizeof(g_frame) - 1 ? g_frame_len : sizeof(g_frame) - 1;
        g_frame[n] = 0;
        switch (g_frame_op) {
            case 0x1: in_line(g_frame); break;                    // text
            case 0x9: ws_send_frame(0xA, g_frame, (uint16_t)n); break; // ping -> pong
            case 0x8: ws_reset(true); break;                        // close
            default: break;
        }
        g_frame_hdr = 0; g_frame_len = g_frame_need = 0;
    }
}

static err_t ws_recv(void* arg, struct tcp_pcb* pcb, struct pbuf* p, err_t err) {
    (void)arg;
    if (!p) { ws_reset(true); return ERR_OK; }
    if (err != ERR_OK) { pbuf_free(p); return err; }
    tcp_recved(pcb, p->tot_len);
    for (struct pbuf* q = p; q; q = q->next) {
        const uint8_t* d = static_cast<const uint8_t*>(q->payload);
        for (uint16_t i = 0; i < q->len; i++) {
            if (g_ws == Ws::HANDSHAKE) {
                if (g_hs_len < sizeof(g_hs_line) - 1) g_hs_line[g_hs_len++] = (char)d[i];
                g_hs_tail = (g_hs_tail << 8) | d[i];
                if (g_hs_tail == 0x0d0a0d0a) {            // "\r\n\r\n": end of the headers
                    if (g_hs_len >= 12 && strncmp(g_hs_line, "HTTP/1.1 101", 12) == 0) {
                        g_ws = Ws::OPEN;
                        g_socket_open = true;
                        ws_flush_out();
                    } else {
                        in_line("{\"op\":\"error\",\"code\":9,\"text\":\"relay refused\"}");
                        ws_reset(false);
                        pbuf_free(p);
                        return ERR_OK;
                    }
                }
            } else if (g_ws == Ws::OPEN) {
                ws_feed(d[i]);
                if (g_ws != Ws::OPEN) { pbuf_free(p); return ERR_OK; }
            }
        }
    }
    pbuf_free(p);
    return ERR_OK;
}

static void ws_err(void* arg, err_t err) {
    (void)arg; (void)err;
    g_pcb = nullptr;                  // lwIP already freed it
    if (g_ws == Ws::OPEN) in_line("{\"op\":\"link\",\"linked\":0}");
    else in_line("{\"op\":\"error\",\"code\":9,\"text\":\"relay unreachable\"}");
    ws_reset(false);
}

static err_t ws_connected(void* arg, struct tcp_pcb* pcb, err_t err) {
    (void)arg;
    if (err != ERR_OK) { ws_err(nullptr, err); return err; }
    // Sec-WebSocket-Key: 16 random bytes, base64 (the server's Accept is not verified)
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t raw[18] = {0};
    for (int i = 0; i < 16; i++) raw[i] = (uint8_t)xr();
    char key[25];
    for (int i = 0, o = 0; i < 16; i += 3) {
        uint32_t v = (raw[i] << 16) | (raw[i + 1] << 8) | raw[i + 2];
        key[o++] = b64[(v >> 18) & 63]; key[o++] = b64[(v >> 12) & 63];
        key[o++] = b64[(v >> 6) & 63]; key[o++] = b64[v & 63];
    }
    key[22] = '='; key[23] = '='; key[24] = 0;
    static char req[NET_REQ_MAX + 1];
    // (another open since: a path being rewritten; this socket is reset at the next poll anyway)
    uint32_t gen = g_open_ack;
    int n = net_ws_request(req, sizeof(req), g_req[gen & 1].path, g_host, key);
    NET_BARRIER();
    if (g_open_req != gen) {          // another open since: the path maybe torn; the next poll starts its socket
        tcp_arg(pcb, nullptr); tcp_recv(pcb, nullptr); tcp_err(pcb, nullptr);
        tcp_abort(pcb);
        g_pcb = nullptr;
        g_ws = Ws::IDLE;
        return ERR_ABRT;
    }
    if (n < 0) {                      // (cannot happen: req holds the longest; never write a cut request)
        tcp_arg(pcb, nullptr); tcp_recv(pcb, nullptr); tcp_err(pcb, nullptr);
        tcp_abort(pcb);
        g_pcb = nullptr;
        g_ws = Ws::IDLE;
        in_line("{\"op\":\"error\",\"code\":9,\"text\":\"request too long\"}");
        return ERR_ABRT;
    }
    g_ws = Ws::HANDSHAKE;
    g_hs_len = 0; g_hs_tail = 0;
    if (tcp_write(pcb, req, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK) { ws_err(nullptr, ERR_MEM); return ERR_OK; }
    tcp_output(pcb);
    return ERR_OK;
}

static void ws_connect_to(const ip_addr_t* addr) {
    g_addr = *addr;
    g_pcb = tcp_new_ip_type(IP_GET_TYPE(addr));
    if (!g_pcb) { in_line("{\"op\":\"error\",\"code\":11,\"text\":\"no pcb\"}"); g_ws = Ws::IDLE; return; }
    tcp_arg(g_pcb, nullptr);
    tcp_recv(g_pcb, ws_recv);
    tcp_err(g_pcb, ws_err);
    tcp_nagle_disable(g_pcb);   // one small frame per game step: never wait for the relay's ACK
    g_ws = Ws::CONNECTING;
    if (tcp_connect(g_pcb, &g_addr, g_port, ws_connected) != ERR_OK) ws_err(nullptr, ERR_CONN);
}

static void ws_dns_found(const char* name, const ip_addr_t* addr, void* arg) {
    (void)name; (void)arg;
    if (g_ws != Ws::RESOLVING) return;
    if (!addr) { in_line("{\"op\":\"error\",\"code\":9,\"text\":\"dns failed\"}"); g_ws = Ws::IDLE; return; }
    ws_connect_to(addr);
}

static void ws_start() {
    ws_reset(false);
    in_mark(g_open_ack);
    ip_addr_t addr;
    g_ws = Ws::RESOLVING;
    g_started_ms = to_ms_since_boot(get_absolute_time());
    cyw43_arch_lwip_begin();
    err_t r = dns_gethostbyname(g_host, &addr, ws_dns_found, nullptr);
    if (r == ERR_OK) ws_connect_to(&addr);
    else if (r != ERR_INPROGRESS) { in_line("{\"op\":\"error\",\"code\":9,\"text\":\"dns error\"}"); g_ws = Ws::IDLE; }
    cyw43_arch_lwip_end();
}

static void ws_close() {
    cyw43_arch_lwip_begin();
    if (g_ws == Ws::OPEN) {
        ws_flush_out();               // a LEAVE's {"op":"leave"} goes out before the close
        ws_send_frame(0x8, "", 0);
    }
    ws_reset(false);
    cyw43_arch_lwip_end();
}

void net_relay_poll() {
    link_control(ws_start, ws_close);
    if ((g_ws == Ws::RESOLVING || g_ws == Ws::CONNECTING || g_ws == Ws::HANDSHAKE) &&
        to_ms_since_boot(get_absolute_time()) - g_started_ms > NET_CONNECT_TIMEOUT_MS) {
        cyw43_arch_lwip_begin();
        ws_reset(false);
        cyw43_arch_lwip_end();
        in_line("{\"op\":\"error\",\"code\":9,\"text\":\"relay timeout\"}");
    }
    if (g_ws == Ws::OPEN && (g_first_due || g_out.head != g_out.tail)) {
        cyw43_arch_lwip_begin();
        ws_flush_out();
        cyw43_arch_lwip_end();
    }
}
#endif // USE_PICO_W
