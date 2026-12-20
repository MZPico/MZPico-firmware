// MZPico NET relay link (core 0): one WebSocket to the multiplayer relay per
// room, JSON lines both ways. Protocol: MZPico/BomberNet docs/net-protocol.md
// (the relay is a Cloudflare Durable Object behind ws://api.mzpico.com/net;
// the room is named in the URL, the first message is the create/join).
//
// Core split: core 1 (the Unicard device) only touches an outbound line
// queue, the inbound record ring and a few flags; everything lwIP happens on
// core 0 inside cyw43_arch_poll(). No locks: word-sized stores are atomic on
// the RP2040, and both queues are single-producer / single-consumer, indexed
// by monotonic counters.
//
// Inbound (relay -> core 1) is a byte ring of records, filled by core 0 as
// frames arrive. Core 1 empties it only when the Z80 issues a NET command
// (polling from core 1's bus loop would delay its /WAIT deadline), so it
// must hold everything that arrives while the MZ-800 is busy elsewhere (a
// stage being drawn): core 0 stores an "input" line as a 9-byte binary
// record instead of its ~60 characters, and every other line as its text.
// A record that does not fit is counted (net_relay_lost), never dropped
// silently: the device then reports the match DROPPED with error 11.
#pragma once
#include <cstdint>

constexpr int NET_LINE_MAX = 200;      // longest JSON line either way (create with 16 settings bytes ~ 120)
constexpr int NET_HOST_MAX = 64;       // the relay's host name, NUL included (mzpico.ini [cloud] net_relay)
constexpr int NET_PATH_MAX = 96;       // the WebSocket path with its query, NUL included
constexpr int NET_QUEUE_LEN = 10;      // outbound lines (core 0 sends them at its next poll)
// Inbound ring in bytes (a power of two). An input record takes 2 + 6 + bytes
// per slot (9 for BomberNet), a text record 2 + its length (a lobby row ~100).
// 4 KB holds about 450 input records: a match start of 4 machines at delay 8
// sends 4 x (2 x 8 + 1) = 68 input lines while the MZ-800 draws the stage,
// besides members and msg lines. The old queue was ten 200-byte line slots
// (2000 bytes), so this costs 2 KB of RAM more.
constexpr int NET_IN_RING = 4096;

// The WebSocket handshake's User-Agent. "netq/1" tells the relay that this
// card stores what arrives without waiting for the Z80 (the ring above), so
// the relay need not pace its input lines; without it (firmware up to
// v0.6.0 sent a bare "MZPico", whose card kept 10 lines and dropped more),
// the relay paces. A new version of the link's guarantees bumps the number.
#define NET_USER_AGENT_MARK "netq/1"

// One inbound item for core 1
enum : uint8_t { NET_IN_TEXT = 1, NET_IN_INPUT = 2 };
struct NetIn {
    uint8_t kind;                // NET_IN_TEXT or NET_IN_INPUT
    uint8_t slot, n;             // INPUT: the slot and the number of data bytes (0..4)
    uint8_t data[4];             // INPUT: the slot's input bytes
    uint32_t frame;              // INPUT: the frame
    char text[NET_LINE_MAX];     // TEXT: the JSON line, NUL-terminated
};

// ---- core 1 side ----
// Ask core 0 to open a socket to <relay host>/<path> and, once the WebSocket
// handshake completes, send first (the create or join; nullptr: none), then
// the lines pushed after this call. Any open socket is closed; its lines
// still queued are dropped. false: first is longer than NET_LINE_MAX - 1
// (nothing is opened).
bool net_relay_open(const char* path, const char* first = nullptr);
void net_relay_close();
bool net_relay_push(const char* line);       // core 1 -> relay, for the socket of the last open (false: queue full)
bool net_relay_pop(NetIn* out);              // relay -> core 1 (false: none)
uint32_t net_relay_lost();                   // inbound records of the last open's socket that did not fit (0 after a close)
bool net_relay_linked();                     // WiFi up and relay host configured
bool net_relay_socket_open();                // WebSocket established for the current room

// ---- configuration / core 0 side ----
void net_relay_set_config(const char* host, uint16_t port);   // from mzpico.ini [cloud] net_relay / net_port
void net_relay_poll();                       // call from the core-0 loop while WiFi is connected

// The WebSocket upgrade request into buf (cap bytes): its length, or -1 if
// it does not fit (NET_REQ_MAX + 1 always does). For the host tests too.
int net_ws_request(char* buf, unsigned cap, const char* path, const char* host, const char* key);
extern const unsigned NET_REQ_MAX;

// One client WebSocket frame (FIN, opcode op, masked with mask) of n payload
// bytes into out (cap bytes): its length, 0 if it does not fit. A frame goes
// to the socket in one piece or not at all (net_relay_drain).
constexpr unsigned NET_WS_FRAME_MAX = 8 + NET_LINE_MAX;
unsigned net_ws_frame(uint8_t* out, unsigned cap, uint8_t op, const char* payload, uint16_t n, uint32_t mask);
// Core 0: the socket's first line (net_relay_open), then the queued lines,
// oldest first, each as one frame handed to send. send returns false when
// the socket has no room for the whole frame now: that line stays queued,
// the rest behind it, for the next call. Lines of an older socket are
// dropped, those of a socket not started yet wait for it.
void net_relay_drain(bool (*send)(const uint8_t* frame, unsigned len));

#ifdef NET_RELAY_HOST_TEST
void net_relay_test_feed(const char* line);  // host tests: a text frame as core 0 receives it
void net_relay_test_mark();                  // host tests: core 0 starting the socket of the last open
extern void (*net_relay_test_loss_hook)();   // host tests: called as core 0 finds no room for a record
extern void (*net_relay_test_frame_hook)();  // host tests: called as core 0 has built the first line's frame
extern void (*net_relay_test_poll_hook)();   // host tests: called as core 0 has read the open and close requests
// host tests: core 0's poll of the requests (the close sends the socket's lines to send, if any)
void net_relay_test_poll(bool (*send)(const uint8_t* frame, unsigned len));
uint32_t net_relay_test_started();           // host tests: sockets started, all told
uint32_t net_relay_test_closed();            // host tests: sockets closed, all told
uint32_t net_relay_ring_used();              // host tests: bytes in the inbound ring
uint32_t net_relay_ring_head();              // host tests: bytes written to it, all told
#endif
