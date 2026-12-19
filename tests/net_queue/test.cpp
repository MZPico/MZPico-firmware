// See run.sh. Core 0 is played by net_relay_test_feed / net_relay_test_mark,
// the Z80 by UnicardNet::exec.
#include "unicard_net.hpp"
#include "net_relay.hpp"
#include <cstdio>
#include <cstring>

using namespace ucnet;

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static UnicardNet net;
static uint8_t out[64];
static int outLen;

static void status(uint8_t s[8]) {
    int r = net.exec(cmdSTATUS, nullptr, out, &outLen);
    CHECK(r == 0 && outLen == 8, "STATUS r=%d len=%d", r, outLen);
    memcpy(s, out, 8);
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
    status(s);
    CHECK(s[0] == stDROPPED, "stays DROPPED (state %d)", s[0]);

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

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
