// Host test: the real SN76489Device level mapping (Settings Sound page,
// unicard AUDIOSET 0xB0) and its readConfig clamps. Mixes a held tone to
// check volume and pan reach the output.
#include <cstdio>
#include <cstring>
#define private public      // host test: inspect the mixer fields
#define protected public
#include "sn76489.hpp"
#undef private
#undef protected

int i2s_audio_register_source(I2SAudioSource*) { return 0; }
void i2s_audio_unregister_source(I2SAudioSource*) {}
static int checks = 0, fails = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef SN76489Device Probe;
static uint8_t vol(Probe& p) { return p.masterVolume; }
static uint8_t pan(Probe& p, int i) { return p.channelPan[i]; }
static uint16_t p256(Probe& p, int i) { return p.pan256[i]; }

// RMS-free loudness: summed |L| and |R| over n samples of tone 0 at full chip volume
static void loud(Probe& p, long& l, long& r) {
    l = r = 0;
    for (int i = 0; i < 4000; i++) { int16_t a, b; p.renderSample(a, b); l += a < 0 ? -a : a; r += b < 0 ? -b : b; }
}

int main() {
    Probe p;
    p.devID = "psg";
    dictionary d;
    d.ints["psg:volume"] = -5; d.ints["psg:tone0_pan"] = 300; d.ints["psg:tone1_pan"] = -1;
    p.readConfig(&d);
    CHECK(vol(p) == 0, "negative volume clamps to 0 (%d)", vol(p));
    CHECK(pan(p, 0) == 100 && pan(p, 1) == 0, "pans clamp to 0..100 (%d %d)", pan(p, 0), pan(p, 1));
    CHECK(pan(p, 2) == 40 && pan(p, 3) == 60, "defaults kept (%d %d)", pan(p, 2), pan(p, 3));

    CHECK(p.setAudioLevel(0, 60) == 0 && vol(p) == 60, "ctrl 0 = volume");
    CHECK(p.setAudioLevel(1, 25) == 0 && pan(p, 0) == 25 && p256(p, 0) == 64, "ctrl 1 = tone0 pan");
    CHECK(p.setAudioLevel(4, 75) == 0 && pan(p, 3) == 75 && p256(p, 3) == 192, "ctrl 4 = noise pan");
    CHECK(p.setAudioLevel(0, 250) == 0 && vol(p) == 100, "values clamp to 100");
    CHECK(p.setAudioLevel(5, 10) == -1, "ctrl 5 does not exist");

    // a held tone on channel 0 (latch freq, then full volume)
    p.writeData(&p, 0xf2, 0x80 | 0x0e, 0); p.writeData(&p, 0xf2, 0x0f, 0); p.writeData(&p, 0xf2, 0x90, 0);
    p.processWrites();
    long l, r;
    p.setAudioLevel(1, 0); loud(p, l, r);
    CHECK(l > 0 && r == 0, "pan 0 = left only (%ld %ld)", l, r);
    p.setAudioLevel(1, 100); loud(p, l, r);
    CHECK(l == 0 && r > 0, "pan 100 = right only (%ld %ld)", l, r);
    long full = r;
    p.setAudioLevel(0, 50); loud(p, l, r);
    CHECK(r > full / 3 && r < full * 2 / 3, "volume 50 halves the output (%ld of %ld)", r, full);
    p.setAudioLevel(0, 0); loud(p, l, r);
    CHECK(l == 0 && r == 0, "volume 0 = silence (%ld %ld)", l, r);

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
