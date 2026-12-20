// See run.sh. Core 0 is played by net_relay_test_feed / net_relay_test_mark,
// the Z80 by UnicardNet::exec.
#include "unicard_net.hpp"
#include "net_relay.hpp"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <string>

using namespace ucnet;

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static UnicardNet net;
static uint8_t out[64];
static int outLen;

static void status(uint8_t s[8]) {
    int r = net.exec(cmdSTATUS, nullptr, out, &outLen);
    CHECK(r == 0 && outLen == 8, "STATUS r=%d len=%d", r, outLen);
    if (s) memcpy(s, out, 8);
}

static void feed_input(int frame, int slot, int data, bool spaces) {
    char l[NET_LINE_MAX];
    if (spaces) snprintf(l, sizeof(l), "{\"op\": \"input\", \"frame\": %d, \"slot\": %d, \"data\": \"%02x\"}", frame, slot, data);
    else snprintf(l, sizeof(l), "{\"op\":\"input\",\"frame\":%d,\"slot\":%d,\"data\":\"%02x\"}", frame, slot, data);
    net_relay_test_feed(l);
}

// a lobby row as the relay sends it: msg from the relay with 31 data bytes
static void feed_msg() {
    net_relay_test_feed("{\"op\":\"msg\",\"from\":255,\"data\":\"0180424f4d4245524e4554204c4f4242592020202020202020202020202020\"}");
}

// NETSTATUS until the ring is empty (pump() works PUMP_BUDGET a call): the calls it took
static int drain(uint8_t s[8]) {
    int calls = 0;
    NetIn probe;
    do { status(s); calls++; } while (calls < 100 && net_relay_ring_used() > 0);
    (void)probe;
    return calls;
}

static void create() {
    uint8_t p[23] = {1, 0, 1, 0, 4, 1, 0};
    int r = net.exec(cmdCREATE, p, out, &outLen);
    CHECK(r == -1, "CREATE pending (r=%d)", r);
    // the previous socket's last line, after the open and before core 0 starts the new one
    net_relay_test_feed("{\"op\":\"room\",\"code\":\"OLDX\",\"slot\":2}");
    net_relay_test_mark();
    net_relay_test_feed("{\"op\":\"room\",\"code\":\"ABCD\",\"slot\":0}");
    r = net.asyncPoll(out, &outLen);
    CHECK(r == 1 && outLen == 6 && !memcmp(out, "ABCD\r", 5) && out[5] == 0, "CREATE done with ABCD (r=%d)", r);
}


// ---- the cross-core races: core 0's halves called in the orders that broke ----

static std::string g_wire;                        // what the fake socket got, one line each
static int g_room;                                // frames it takes before it is full
static void (*g_in_send)();                       // core 1, run once inside the next send
static bool fake_send(const uint8_t* fr, unsigned len) {
    if (g_in_send) { void (*f)() = g_in_send; g_in_send = nullptr; f(); }
    if (g_room <= 0) return false;
    g_room--;
    unsigned pay = fr[1] & 0x7f, h = 6;
    if (pay == 126) { pay = (fr[2] << 8) | fr[3]; h = 8; }
    (void)len;
    for (unsigned i = 0; i < pay; i++) g_wire += (char)(fr[h + i] ^ fr[h - 4 + (i & 3)]);
    g_wire += '\n';
    return true;
}
static const char CREATE_LINE[] = "{\"op\":\"create\",\"game\":1,\"build\":1,\"slots\":4,\"bytes\":1,\"settings\":\"\"}\n";
static void cmd_create() {
    uint8_t p[23] = {1, 0, 1, 0, 4, 1, 0};
    int r = net.exec(cmdCREATE, p, out, &outLen);
    CHECK(r == -1, "CREATE pending (r=%d)", r);
}
// a room, its socket started and open, started (a match)
static void in_a_match() {
    net.reset();
    cmd_create();
    net_relay_test_mark();
    g_room = 100; g_wire.clear();
    net_relay_drain(fake_send);                   // (the create)
    net_relay_test_feed("{\"op\":\"room\",\"code\":\"ABCD\",\"slot\":0}");
    net.asyncPoll(out, &outLen);
    net_relay_test_feed("{\"op\":\"start\",\"seed\":1,\"frame\":0,\"mask\":15}");
    status(nullptr);
    g_wire.clear();
}
static void room_reply_done(const char* what) {
    net_relay_test_feed("{\"op\":\"room\",\"code\":\"WXYZ\",\"slot\":1}");
    int r = net.asyncPoll(out, &outLen);
    CHECK(r == 1 && outLen == 6 && !memcmp(out, "WXYZ\r", 5), "%s: CREATE done, not failed nor pending (r=%d)", what, r);
}
// the ring full but for less than one input record (9 bytes)
static void fill_ring() {
    int f = 100;
    while (NET_IN_RING - net_relay_ring_used() >= 9 + 9) feed_input(f / 4, f % 4, 0, false), f++;
    feed_input(f / 4, f % 4, 0, false);
    CHECK(NET_IN_RING - net_relay_ring_used() < 9 && net_relay_lost() == 0, "ring full, nothing lost yet (%u free)",
          NET_IN_RING - net_relay_ring_used());
}

static void races() {
    // 1a. core 0 peeks the old socket's line and sends it; core 1's CREATE
    // opens before core 0 drops the line. The create must reach the new socket.
    in_a_match();
    for (int i = 0; i < 3; i++) net_relay_push(("{\"op\":\"input\",\"frame\":" + std::to_string(i) + "}").c_str());
    g_in_send = cmd_create;
    net_relay_drain(fake_send);
    std::string before = g_wire;
    g_wire.clear();
    net_relay_test_mark();
    net_relay_drain(fake_send);
    CHECK(g_wire == CREATE_LINE, "CREATE between core 0's send and drop: the create on the new socket\n"
          "old socket got:\n%snew socket got:\n%s", before.c_str(), g_wire.c_str());
    CHECK(before.find("create") == std::string::npos, "... and not on the old one");
    room_reply_done("CREATE between send and drop");

    // 1b. the same with an open alone (CodeRabbit's order): the queue must
    // not read as full afterwards (tail past head)
    in_a_match();
    net_relay_push("{\"op\":\"ready\",\"ready\":1}");
    g_in_send = [] { net_relay_open("/t"); };
    net_relay_drain(fake_send);
    net_relay_test_mark();
    bool pushed = net_relay_push("{\"op\":\"x\"}");
    g_wire.clear();
    net_relay_drain(fake_send);
    CHECK(pushed && g_wire == "{\"op\":\"x\"}\n", "open between send and drop: the next push queued and sent (pushed %d, sent '%s')",
          pushed, g_wire.c_str());
    int held = 0;
    while (held <= NET_QUEUE_LEN && net_relay_push("{}")) held++;
    CHECK(held == NET_QUEUE_LEN, "... and the queue holds %d lines, no more (%d)", NET_QUEUE_LEN, held);

    // 1c. core 1's CREATE while core 0 still serves the old socket, open:
    // the create waits for the new socket (it went out on the old one)
    in_a_match();
    cmd_create();
    net_relay_drain(fake_send);
    CHECK(g_wire.empty(), "a CREATE before core 0 starts its socket: nothing on the old socket (got '%s')", g_wire.c_str());
    net_relay_test_mark();
    net_relay_drain(fake_send);
    CHECK(g_wire == CREATE_LINE, "... the create on the new one (got '%s')", g_wire.c_str());
    room_reply_done("CREATE before core 0 starts its socket");

    // 1d. the old socket stalled with its queue full (SEND says error 11), then
    // LEAVE and CREATE: the old lines are dropped, the create goes first, the
    // lines after it wait for room and go in order
    in_a_match();
    g_room = 0;
    while (net_relay_push("{\"op\":\"old\"}")) {}
    net_relay_drain(fake_send);
    net.exec(cmdLEAVE, nullptr, out, &outLen);
    cmd_create();
    net_relay_test_mark();
    net_relay_drain(fake_send);                   // no room yet
    net_relay_push("{\"op\":\"a\"}");
    net_relay_push("{\"op\":\"b\"}");
    g_room = 2;
    net_relay_drain(fake_send);
    g_room = 100;
    net_relay_drain(fake_send);
    CHECK(g_wire == std::string(CREATE_LINE) + "{\"op\":\"a\"}\n{\"op\":\"b\"}\n",
          "a stalled queue, LEAVE, CREATE: the create, then the new lines in order, none of the old (got:\n%s)", g_wire.c_str());

    // 2a. core 0 past in_line's gate for the old socket finds no room; core 1's
    // CREATE opens before core 0 counts the loss. It is not the new socket's.
    in_a_match();
    fill_ring();
    net_relay_test_loss_hook = cmd_create;
    feed_input(999, 0, 0, false);
    net_relay_test_loss_hook = nullptr;
    CHECK(net_relay_lost() == 0, "the old socket's loss after the open: not the new socket's (%u)", net_relay_lost());
    net_relay_test_mark();
    room_reply_done("an old socket's loss after the open");

    // 2b. the same across a LEAVE's close: nothing counted after the close
    in_a_match();
    fill_ring();
    net_relay_test_loss_hook = [] { net.exec(cmdLEAVE, nullptr, out, &outLen); };
    feed_input(999, 0, 0, false);
    net_relay_test_loss_hook = nullptr;
    CHECK(net_relay_lost() == 0, "the old socket's loss after the close: not counted (%u)", net_relay_lost());

    // 3a. two opens before core 0 takes either: the last one's first line,
    // only it, and its lines after it
    in_a_match();
    net_relay_open("/a", "{\"op\":\"join\",\"code\":\"AAAA\"}");
    net_relay_push("{\"op\":\"of-a\"}");
    net_relay_open("/b", "{\"op\":\"join\",\"code\":\"BBBB\"}");
    net_relay_push("{\"op\":\"of-b\"}");
    net_relay_drain(fake_send);
    net_relay_test_mark();
    net_relay_drain(fake_send);
    CHECK(g_wire == "{\"op\":\"join\",\"code\":\"BBBB\"}\n{\"op\":\"of-b\"}\n", "two opens before core 0 takes either: the last's (got:\n%s)",
          g_wire.c_str());

    // 3b. core 0 has built the first line's frame; core 1 opens twice (the
    // second refills that buffer): the frame is not sent (the re-check)
    in_a_match();
    net_relay_open("/a", "{\"op\":\"join\",\"code\":\"AAAA\"}");
    net_relay_test_mark();
    net_relay_test_frame_hook = [] {
        net_relay_open("/b", "{\"op\":\"join\",\"code\":\"BBBB\"}");
        net_relay_open("/c", "{\"op\":\"join\",\"code\":\"CCCC\"}");
    };
    net_relay_drain(fake_send);
    net_relay_test_frame_hook = nullptr;
    CHECK(g_wire.empty(), "two opens while core 0 frames the first line: nothing sent on its socket (got '%s')", g_wire.c_str());
    net_relay_test_mark();
    net_relay_drain(fake_send);
    CHECK(g_wire == "{\"op\":\"join\",\"code\":\"CCCC\"}\n", "... the last open's first line on its socket (got '%s')", g_wire.c_str());

    // 3c. core 0 has read the requests (no close); core 1 then creates and
    // leaves. The left room's socket must never start, nor its room line count.
    in_a_match();
    net_relay_test_poll_hook = [] { cmd_create(); net.exec(cmdLEAVE, nullptr, out, &outLen); };
    uint32_t started0 = net_relay_test_started();
    net_relay_test_poll(nullptr);
    net_relay_test_poll_hook = nullptr;
    net_relay_test_poll(nullptr);
    net_relay_test_poll(nullptr);
    net_relay_test_feed("{\"op\":\"room\",\"code\":\"GHST\",\"slot\":0}");
    uint8_t st[8];
    status(st);
    CHECK(net_relay_test_started() == started0 && st[0] != stINROOM,
          "CREATE and LEAVE after core 0 read the requests: no socket started (%u), no room (state %d)",
          net_relay_test_started() - started0, st[0]);

    // 3d. a LEAVE that core 0 has read, then CREATE and LEAVE before it takes
    // it (core 0's clear of the flag lost the second close)
    in_a_match();
    net.exec(cmdLEAVE, nullptr, out, &outLen);
    net_relay_test_poll_hook = [] { cmd_create(); net_relay_close(); };   // (a second LEAVE: the room is left already)
    started0 = net_relay_test_started();
    net_relay_test_poll(nullptr);
    net_relay_test_poll_hook = nullptr;
    net_relay_test_poll(nullptr);
    net_relay_test_poll(nullptr);
    net_relay_test_feed("{\"op\":\"room\",\"code\":\"GHST\",\"slot\":0}");
    status(st);
    CHECK(net_relay_test_started() == started0 && st[0] != stINROOM,
          "LEAVE read by core 0, then CREATE and LEAVE: no socket started (%u), no room (state %d)",
          net_relay_test_started() - started0, st[0]);

    // 3e. LEAVE then CREATE before one poll of core 0: the leave still goes
    // out on the old socket, the create on the new one
    in_a_match();
    net.exec(cmdLEAVE, nullptr, out, &outLen);
    cmd_create();
    net_relay_test_poll(fake_send);
    std::string old_sock = g_wire;
    g_wire.clear();
    net_relay_drain(fake_send);
    CHECK(old_sock == "{\"op\":\"leave\"}\n" && g_wire == CREATE_LINE,
          "LEAVE and CREATE in one poll: the leave on the old socket (got '%s'), the create on the new (got '%s')",
          old_sock.c_str(), g_wire.c_str());

    // 3f. a loss, then 65536 opens without one: the lost word's 16-bit
    // generation comes round, the old loss must not
    in_a_match();
    fill_ring();
    feed_input(999, 0, 0, false);
    for (int i = 0; i < 65536; i++) { net_relay_open("/w"); net_relay_test_mark(); }
    CHECK(net_relay_lost() == 0, "a loss 65536 opens ago is not this socket's (%u)", net_relay_lost());

    // 2d. a loss while CREATE is pending (no room yet): error 11, and its
    // socket closed (else the relay may still make the room: a ghost)
    net.reset();
    cmd_create();
    net_relay_test_mark();
    fill_ring();
    feed_input(999, 0, 0, false);
    {
        uint32_t closed0 = net_relay_test_closed();
        int r = net.asyncPoll(out, &outLen);
        net_relay_test_poll(nullptr);
        CHECK(r == errFULL && net_relay_test_closed() == closed0 + 1,
              "a loss before the room: CREATE fails with 11 (r=%d), its socket closed (%u)", r, net_relay_test_closed() - closed0);
        net_relay_test_feed("{\"op\":\"room\",\"code\":\"GHST\",\"slot\":0}");
        uint8_t st[8];
        status(st);
        CHECK(st[0] != stINROOM, "... and the relay's late room line is not read (state %d)", st[0]);
    }

    // 2c. a loss of the current socket still counts
    in_a_match();
    fill_ring();
    feed_input(999, 0, 0, false);
    CHECK(net_relay_lost() == 1, "the current socket's loss counts (%u)", net_relay_lost());
    net.reset();
}

int main() {
    uint8_t s[8];
    net.reset();
    create();
    status(s);
    CHECK(s[0] == stINROOM && s[1] == 0 && s[7] == 0, "in room, slot 0 (state %d error %d)", s[0], s[7]);

    // --- match start of 4 machines at delay 8: 4 x 17 input lines, lobby rows
    // and members lines between, all while the Z80 draws the stage
    net_relay_test_feed("{\"op\":\"members\",\"count\":4,\"ready\":15}");
    net_relay_test_feed("{\"op\": \"start\", \"seed\": 7, \"frame\": 0, \"mask\": 15}");
    for (int i = 0; i < 8; i++) feed_msg();
    for (int f = 0; f <= 16; f++)
        for (int slot = 0; slot < 4; slot++) feed_input(f, slot, (f * 16 + slot) & 0xff, slot & 1);
    for (int i = 0; i < 8; i++) feed_msg();
    CHECK(net_relay_lost() == 0, "nothing lost (%u)", net_relay_lost());

    status(s);
    CHECK(s[5] < 17, "one command does PUMP_BUDGET's work, not all (%d frames complete)", s[5]);
    int calls = drain(s) + 1;
    CHECK(calls == 3, "68 input records and 18 lines: 3 commands (%d)", calls);   // 18 x 6 + 68 = 176 units, 64 a call
    CHECK(s[0] == stRUNNING && s[7] == 0, "running (state %d error %d)", s[0], s[7]);
    CHECK(s[5] == 17, "17 frames complete (%d)", s[5]);
    CHECK(s[6] == MSG_QUEUE, "msg queue full of lobby rows (%d)", s[6]);
    for (int f = 0; f <= 16; f++) {
        uint8_t p[2] = {(uint8_t)f, 0};
        int r = net.exec(cmdPOLL, p, out, &outLen);
        bool ok = r == 0 && outLen == 6 && out[0] == 16 && out[1] == 0;
        for (int slot = 0; slot < 4; slot++) ok = ok && out[2 + slot] == ((f * 16 + slot) & 0xff);
        CHECK(ok, "POLL frame %d: avail %d, %02x %02x %02x %02x", f, out[0], out[2], out[3], out[4], out[5]);
    }

    // --- an input line for a frame not complete yet waits in the window
    feed_input(17, 1, 0x55, false);
    status(s);
    CHECK(s[5] == 17, "frame 17 not complete with one slot (%d)", s[5]);

    // --- overflow: the Z80 stops polling for good; the relay keeps sending
    for (int i = 0; i < 600; i++) feed_input(18 + i / 4, i % 4, 0, false);
    CHECK(net_relay_lost() > 0, "ring overflowed (%u lost)", net_relay_lost());
    status(s);
    CHECK(s[0] == stDROPPED && s[7] == errFULL, "overflow reported: DROPPED, error 11 (state %d error %d)", s[0], s[7]);
    CHECK(net_relay_ring_used() == 0 && net_relay_lost() == 0, "closed: the ring emptied, the count afresh");
    net_relay_test_feed("{\"op\":\"start\",\"seed\":9,\"frame\":0,\"mask\":15}");   // the old socket, late
    status(s);
    CHECK(s[0] == stDROPPED, "stays DROPPED; a late line of the closed socket is not read (state %d)", s[0]);

    // --- a DESYNC is not turned into DROPPED by a loss; READY gets no error 11
    create();
    net_relay_test_feed("{\"op\":\"start\",\"seed\":1,\"frame\":0,\"mask\":15}");
    net_relay_test_feed("{\"op\":\"desync\",\"frame\":3}");
    status(s);
    CHECK(s[0] == stDESYNC, "desync (state %d)", s[0]);
    for (int i = 0; i < 600; i++) feed_input(i / 4, i % 4, 0, false);
    status(s);
    CHECK(s[0] == stDESYNC, "a loss after DESYNC leaves DESYNC (state %d)", s[0]);
    net.exec(cmdLEAVE, nullptr, out, &outLen);
    status(s);
    uint8_t err0 = s[7];
    for (int i = 0; i < 600; i++) feed_input(i / 4, i % 4, 0, false);   // what the left socket still sends
    status(s);
    CHECK(s[0] != stDROPPED && s[7] == err0, "after LEAVE: no DROPPED, no new error from the old socket (state %d error %d)", s[0], s[7]);

    // --- a new room: the old losses are not reported again, the ring is empty
    create();
    status(s);
    CHECK(s[0] == stINROOM, "new room (state %d)", s[0]);

    // --- capacity: how many input records fit with no Z80 command at all
    net_relay_test_feed("{\"op\":\"start\",\"seed\":1,\"frame\":0,\"mask\":15}");
    uint32_t lost0 = net_relay_lost();
    int fit = 0;
    while (net_relay_lost() == lost0 && fit < 10000) { feed_input(fit / 4, fit % 4, 1, false); fit++; }
    fit--;
    printf("inbound ring: %d input records fit (NET_IN_RING %d)\n", fit, NET_IN_RING);
    CHECK(fit >= 4 * 17 * 3, "room for 3 match starts of 4 machines at delay 8 (%d)", fit);

    // --- records across the ring's end, read back byte for byte: inputs of 1..4 bytes and text lines
    // of every length, many times round the 4 KB ring
    {
        net_relay_open("/t");
        net_relay_test_mark();
        NetIn in;
        bool ok = true;
        int wraps = 0, total = 0;
        for (int round = 0; round < 80 && ok; round++) {
            int n = 0;
            for (int i = 0; i < 12; i++, n++) {
                int frame = round * 1000 + i, bytes = 1 + (i % 4);
                char hex[9] = {0}, l[NET_LINE_MAX];
                for (int b = 0; b < bytes; b++) snprintf(hex + 2 * b, 3, "%02x", (frame * 7 + b * 31) & 0xff);
                snprintf(l, sizeof(l), "{\"op\":\"input\",\"frame\":%d,\"slot\":%d,\"data\":\"%s\"}", frame, i % 4, hex);
                net_relay_test_feed(l);
                std::string t = "{\"op\":\"msg\",\"from\":1,\"data\":\"" + std::string((round * 12 + i) % 150, 'a') + "\"}";
                net_relay_test_feed(t.c_str());
            }
            for (int i = 0; i < 12; i++) {
                int frame = round * 1000 + i, bytes = 1 + (i % 4);
                ok = ok && net_relay_pop(&in) && in.kind == NET_IN_INPUT && in.frame == (uint32_t)frame &&
                     in.slot == i % 4 && in.n == bytes;
                for (int b = 0; ok && b < bytes; b++) ok = in.data[b] == ((frame * 7 + b * 31) & 0xff);
                std::string t = "{\"op\":\"msg\",\"from\":1,\"data\":\"" + std::string((round * 12 + i) % 150, 'a') + "\"}";
                ok = ok && net_relay_pop(&in) && in.kind == NET_IN_TEXT && t == in.text;
                if (!ok) printf("     round %d record %d\n", round, i);
                total += 2;
            }
            wraps = net_relay_ring_head() / NET_IN_RING;
            (void)n;
        }
        CHECK(ok && !net_relay_pop(&in), "%d records read back as written (inputs of 1..4 bytes, text 30..180)", total);
        CHECK(wraps >= 3, "... across the ring's end %d times", wraps);
        CHECK(net_relay_lost() == 0, "... none lost");
        net_relay_close();
    }

    // --- multi-byte inputs through the device: 3 bytes a slot
    {
        net.reset();
        uint8_t p[23] = {1, 0, 1, 0, 2, 3, 0};
        net.exec(cmdCREATE, p, out, &outLen);
        net_relay_test_mark();
        net_relay_test_feed("{\"op\":\"room\",\"code\":\"BYTE\",\"slot\":0,\"slots\":2,\"bytes\":3}");
        net.asyncPoll(out, &outLen);
        net_relay_test_feed("{\"op\":\"start\",\"seed\":1,\"frame\":0,\"mask\":3}");
        net_relay_test_feed("{\"op\":\"input\",\"frame\":0,\"slot\":1,\"data\":\"a1b2c3\"}");
        uint8_t sp[6] = {0, 0, 0x11, 0x22, 0x33, 0};
        int r = net.exec(cmdSEND, sp, out, &outLen);
        uint8_t pp[2] = {0, 0};
        int r2 = net.exec(cmdPOLL, pp, out, &outLen);
        CHECK(r == 0 && r2 == 0 && outLen == 2 + 2 * 3 && out[0] == 0 && out[1] == 0 &&
              !memcmp(out + 2, "\x11\x22\x33\xa1\xb2\xc3", 6),
              "3 bytes a slot: frame 0 = 11 22 33 | a1 b2 c3 (len %d: %02x %02x %02x %02x %02x %02x)",
              outLen, out[2], out[3], out[4], out[5], out[6], out[7]);
        net.reset();
    }

    // --- the upgrade request: the longest fits NET_REQ_MAX; a short buffer is refused, never cut
    {
        static char big[1024];
        std::string path = "/" + std::string(NET_PATH_MAX - 2, 'p'), host(NET_HOST_MAX - 1, 'h');
        const char* key = "AAAAAAAAAAAAAAAAAAAAAA==";
        int n = net_ws_request(big, sizeof(big), path.c_str(), host.c_str(), key);
        CHECK(n > 0 && (unsigned)n <= NET_REQ_MAX, "the longest request: %d bytes, NET_REQ_MAX %u", n, NET_REQ_MAX);
        static char exact[2048];
        int m = net_ws_request(exact, NET_REQ_MAX + 1, path.c_str(), host.c_str(), key);
        CHECK(m == n, "... fits a buffer of NET_REQ_MAX + 1");
        CHECK(net_ws_request(exact, (unsigned)n, path.c_str(), host.c_str(), key) == -1,
              "one byte short: -1, not a cut request");
        CHECK(net_ws_request(exact, 320, path.c_str(), host.c_str(), key) == -1, "the old 320-byte buffer: refused");
        CHECK(strstr(big, "User-Agent: MZPico") && strstr(big, " netq/1\r\n"), "the User-Agent carries netq/1");
    }

    // --- the handler's work: one NET command's pump, before (all of a full ring) and with the cap
    {
        using clk = std::chrono::steady_clock;
        auto per = [](bool text, int n, bool capped) {
            double best = 1e9;
            for (int rep = 0; rep < 50; rep++) {
                net.reset();
                uint8_t p[23] = {1, 0, 1, 0, 4, 1, 0};
                net.exec(cmdCREATE, p, out, &outLen);
                net_relay_test_mark();
                net_relay_test_feed("{\"op\":\"room\",\"code\":\"TIME\",\"slot\":0}");
                net.asyncPoll(out, &outLen);
                net_relay_test_feed("{\"op\":\"start\",\"seed\":1,\"frame\":0,\"mask\":15}");
                status(nullptr);
                for (int i = 0; i < n; i++) {
                    if (text) net_relay_test_feed("{\"op\": \"msg\", \"from\": 255, \"data\": \"0180424f4d4245524e4554204c4f4242592020202020202020202020202020\"}");
                    else feed_input(i / 4, i % 4, 1, true);
                }
                auto t0 = clk::now();
                if (capped) status(nullptr);
                else while (net_relay_ring_used() > 0) status(nullptr);
                double us = std::chrono::duration<double, std::micro>(clk::now() - t0).count();
                if (us < best) best = us;
            }
            return best;
        };
        double in_all = per(false, 450, false), in_cap = per(false, 450, true);
        double tx_all = per(true, 38, false), tx_cap = per(true, 38, true), tx_old = per(true, 10, false);
        printf("pump, host: 450 inputs %.1f us -> %.1f us a command capped; 38 text lines %.1f us -> %.1f us; "
               "the old worst (10 text lines) %.1f us\n", in_all, in_cap, tx_all, tx_cap, tx_old);
        CHECK(tx_cap < 1.5 * tx_old && in_cap < tx_old, "capped: about the old worst case (10 text lines) at most");
        net.reset();
    }

    // --- the outbound lines: each a whole WebSocket frame or nothing, in
    // order; a socket without room keeps the line for the next drain (two
    // writes, the header then the payload, once left a header alone in the
    // stream when the second did not fit: the relay closed the socket)
    {
        uint8_t f[NET_WS_FRAME_MAX];
        unsigned n = net_ws_frame(f, sizeof(f), 0x1, "abcd", 4, 0x04030201u);
        CHECK(n == 10 && f[0] == 0x81 && f[1] == 0x84 && f[2] == 1 && f[5] == 4 && f[6] == ('a' ^ 1) && f[9] == ('d' ^ 4),
              "a short frame: FIN text, masked, 4 bytes (n %u)", n);
        std::string big(150, 'x');
        n = net_ws_frame(f, sizeof(f), 0x1, big.c_str(), 150, 0);
        CHECK(n == 158 && f[1] == 0xfe && f[2] == 0 && f[3] == 150 && f[8] == 'x', "a 150-byte line: the 16-bit length (n %u)", n);
        CHECK(net_ws_frame(f, 20, 0x1, big.c_str(), 150, 0) == 0, "no room in out: nothing written");

        static std::string wire;
        static int room;                          // frames the fake socket takes before it is full
        static bool whole;
        whole = true;
        auto sock = [](const uint8_t* fr, unsigned len) -> bool {
            if (room <= 0) return false;
            room--;
            unsigned pay = fr[1] & 0x7f, h = 6;
            if (pay == 126) { pay = (fr[2] << 8) | fr[3]; h = 8; }
            if (h + pay != len) whole = false;
            for (unsigned i = 0; i < pay; i++) wire += (char)(fr[h + i] ^ fr[h - 4 + (i & 3)]);
            wire += '\n';
            return true;
        };
        net_relay_open("/t");                     // (an empty queue)
        net_relay_test_mark();                    // core 0 starts the socket: its lines may go
        wire.clear();
        room = 0;
        for (int i = 0; i < 6; i++) CHECK(net_relay_push(("{\"op\":\"input\",\"frame\":" + std::to_string(i) + "}").c_str()), "push %d", i);
        net_relay_drain(sock);
        CHECK(wire.empty(), "a full socket: nothing sent, nothing lost");
        room = 2;
        net_relay_drain(sock);
        room = 100;
        CHECK(net_relay_push("{\"op\":\"hash\"}"), "push after a partial drain");
        net_relay_drain(sock);
        std::string want;
        for (int i = 0; i < 6; i++) want += "{\"op\":\"input\",\"frame\":" + std::to_string(i) + "}\n";
        want += "{\"op\":\"hash\"}\n";
        CHECK(wire == want && whole, "every line once, in order, each a whole frame:\n%s", wire.c_str());
        for (int i = 0; i < NET_QUEUE_LEN; i++) net_relay_push("{}");
        CHECK(!net_relay_push("{}"), "the queue full while the socket has no room: SEND says so (error 11)");
        net_relay_close();
        net_relay_open("/t");
    }

    // --- the cores' races (CodeRabbit on #13), played step by step: core 1's
    // calls made from inside core 0's send (between its peek and its drop)
    // or as core 0 finds no room for a record (past in_line's gate)
    races();

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
