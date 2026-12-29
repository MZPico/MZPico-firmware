// What the MZ-800 ROM sees of the SRAM card for each [sramdisk] setting:
// the 9Z-504M's own sequences replayed against the real sramdisk.cpp.
// The Settings rows (src/setup_page_sram.cpp, issue #43) word their help
// and warnings after these facts.
//
//   E7BA  the presence probe: read the first byte, write 0xA5 over it, read
//         it back, restore it. Carry = no card. It guards the boot at start
//         (E8F2) AND the monitor's EB / ES commands (EAE5).
//   E6DA  the load: 8 header bytes whose bit count is the 9th, the body,
//         its bit count against the header's.
//   E745  ES, the save: 8 header bytes, their bit count, the body.
#include "sramdisk.hpp"
#include "embedded_mzf.hpp"
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

struct Bus {
    SRamDisk d;
    explicit Bus(const std::map<std::string, std::string>& kv) {
        dictionary ini;
        for (const auto& e : kv) ini.strs["unicard:" + e.first] = e.second;   // the stub base class's devID
        ok = d.readConfig(&ini) == 0;
        d.init();
    }
    bool ok;
    void reset() { uint8_t v = 0; SRamDisk::resetPort(&d, 0xF8, &v, 0); }                // IN (F8)
    uint8_t rd() { uint8_t v = 0xFF; SRamDisk::readPort(&d, 0xF9, &v, 0); return v; }     // IN (F9)
    void wr(uint8_t v) { SRamDisk::writePort(&d, 0xFA, v, 0); }                           // OUT (FA)

    // E7BA: true = the ROM found a card
    bool probe() {
        reset(); const uint8_t first = rd();
        reset(); wr(0xA5);
        reset(); if (rd() != 0xA5) return false;
        reset(); wr(first);
        return true;
    }
    static unsigned bits(const uint8_t* p, size_t n) { unsigned c = 0; for (size_t i = 0; i < n; i++) c += __builtin_popcount(p[i]); return c; }
    // E6DA: 0 = loaded (body in out), 1 = header checksum, 2 = body checksum
    int load(std::vector<uint8_t>& out) {
        uint8_t h[9];
        reset(); for (auto& b : h) b = rd();
        if ((bits(h, 8) & 0xFF) != h[8]) return 1;
        reset(); for (auto& b : h) b = rd();
        const unsigned size = h[0] | (h[1] << 8);
        out.resize(size);
        for (auto& b : out) b = rd();
        return (bits(out.data(), size) & 0xFFFF) == (unsigned)(h[6] | (h[7] << 8)) ? 0 : 2;
    }
    // E745: the program `body`, loaded and started at 0x1200
    void save(const std::vector<uint8_t>& body) {
        const unsigned crc = bits(body.data(), body.size());
        uint8_t h[9] = { (uint8_t)body.size(), (uint8_t)(body.size() >> 8), 0x00, 0x12, 0x00, 0x12, (uint8_t)crc, (uint8_t)(crc >> 8), 0 };
        h[8] = (uint8_t)bits(h, 8);
        reset(); for (auto b : h) wr(b);
        for (auto b : body) wr(b);
    }
};

int main() {
    const size_t body = emb_menu_size - 128;
    std::vector<uint8_t> got;

    // the default card: found, the menu loads; the probe changes nothing
    { Bus b({});
      CHECK(b.ok && b.probe(), "default: the ROM finds the card");
      CHECK(b.load(got) == 0 && got.size() == body && !memcmp(got.data(), emb_menu_data + 128, body), "default: the menu loads");
      CHECK(b.probe() && b.load(got) == 0, "default: and again (EB)");
      // a write does not get in, and the menu loads right after it: EB after
      // ES, without a reset in between (issue #49). A body of 0xA5 bytes
      // starts the header with the probe's own 0xA5
      for (size_t n : { (size_t)100, (size_t)0xA5, (size_t)1 }) {
          CHECK(b.probe(), "ES finds the card");
          b.save(std::vector<uint8_t>(n, 0x55));
          CHECK(b.load(got) == 0 && got.size() == body, "read only: loads after a %zu-byte save", n);
          CHECK(b.probe() && b.load(got) == 0 && got.size() == body && !memcmp(got.data(), emb_menu_data + 128, body), "read only: EB after a %zu-byte ES", n);
      }
      // a single byte written without the probe's read is seen once at most
      b.reset(); b.wr(0x77); b.reset(); b.rd();
      b.reset(); CHECK(b.rd() == (body & 0xFF), "read only: the image's own first byte again");
      CHECK(b.load(got) == 0, "read only: whole");
      b.d.softReset();
      CHECK(b.probe() && b.load(got) == 0 && got.size() == body && !memcmp(got.data(), emb_menu_data + 128, body), "default: read only"); }

    // allow_boot=false: no card for the ROM - at start and for EB / ES alike
    { Bus b({{"allow_boot", "false"}});
      CHECK(b.ok && !b.probe(), "allow_boot=false: the probe fails");
      CHECK(!b.probe(), "allow_boot=false: every time");
      // the card is still there for a program that does not ask first
      CHECK(b.load(got) == 0 && got.size() == body, "allow_boot=false: the data is served all the same"); }
    { Bus b({{"allow_boot", "false"}, {"in_ram", "true"}, {"read_only", "false"}});
      CHECK(b.ok && !b.probe() && !b.probe(), "allow_boot=false, writable: the probe fails");
      CHECK(b.load(got) == 0 && got.size() == body, "allow_boot=false, writable: the image is whole"); }

    // read_only=false without in_ram: served from flash, read only whatever the ini says
    { Bus b({{"read_only", "false"}});
      CHECK(b.ok && b.probe(), "read_only=false alone: found");
      b.save(std::vector<uint8_t>(100, 0x55));
      b.d.softReset();
      CHECK(b.load(got) == 0 && got.size() == body && !memcmp(got.data(), emb_menu_data + 128, body), "read_only=false alone: still the menu"); }

    // in_ram=true: a copy, read only until read_only=false
    { Bus b({{"in_ram", "true"}});
      CHECK(b.ok && b.d.heapHeld() == emb_menu_size + 8, "in_ram: holds the image's length (%u)", (unsigned)b.d.heapHeld());
      CHECK(b.probe(), "in_ram: found");
      b.save(std::vector<uint8_t>(100, 0x55));
      b.d.softReset();
      CHECK(b.load(got) == 0 && got.size() == body && !memcmp(got.data(), emb_menu_data + 128, body), "in_ram alone: read only"); }
    { Bus b({});
      CHECK(b.d.heapHeld() == 0, "from flash: holds nothing"); }

    // in_ram=true, read_only=false: the probe restores its byte, a saved program is what boots next
    { Bus b({{"in_ram", "true"}, {"read_only", "false"}});
      CHECK(b.ok && b.probe(), "writable: found");
      CHECK(b.load(got) == 0 && got.size() == body && !memcmp(got.data(), emb_menu_data + 128, body), "writable: the probe left the menu whole");
      std::vector<uint8_t> prog(100);
      for (size_t i = 0; i < prog.size(); i++) prog[i] = (uint8_t)(i * 7 + 1);
      b.save(prog);
      b.d.softReset();                       // the MZ-800's reset: the content stays
      CHECK(b.probe() && b.load(got) == 0 && got == prog, "writable: the saved program boots after a reset");
      // the room is the image's body: a program of exactly that length still fits
      std::vector<uint8_t> full(body);
      for (size_t i = 0; i < full.size(); i++) full[i] = (uint8_t)(i ^ 0x3C);
      b.save(full);
      CHECK(b.probe() && b.load(got) == 0 && got == full, "writable: a program as long as the image's body");
      // one byte longer wraps onto the header
      std::vector<uint8_t> over(body + 1, 0x11);
      b.save(over);
      CHECK(b.load(got) != 0 || got != over, "writable: a longer program does not survive"); }

    // size: no difference with an image - the card is as long as the image
    { Bus b({{"in_ram", "true"}, {"read_only", "false"}, {"size", "32768"}});
      CHECK(b.ok && b.d.heapHeld() == emb_menu_size + 8, "size=32768: the copy is still the image's length (%u)", (unsigned)b.d.heapHeld());
      b.reset();
      std::vector<uint8_t> lap(9 + body);
      for (auto& v : lap) v = b.rd();
      bool wraps = true;
      for (size_t i = 0; i < 9; i++) wraps = wraps && b.rd() == lap[i];
      CHECK(wraps, "size=32768: the card wraps after 9 + the image's body"); }

    // image= with nothing behind it (issue #35): the default image, whatever else is set
    { Bus b({{"image", ""}});
      CHECK(b.ok && b.probe() && b.load(got) == 0 && got.size() == body && !memcmp(got.data(), emb_menu_data + 128, body), "image= empty: the menu boots"); }
    { Bus b({{"image", ""}, {"in_ram", "true"}, {"read_only", "false"}, {"size", "4096"}});
      CHECK(b.ok && b.d.heapHeld() == emb_menu_size + 8 && b.probe() && b.load(got) == 0 && got.size() == body, "image= empty, in RAM: the menu boots"); }
    // the handlers without a byte source at all (a card that was never configured)
    { SRamDisk d; uint8_t v = 0;
      SRamDisk::resetPort(&d, 0xF8, &v, 0); SRamDisk::writePort(&d, 0xFA, 0xA5, 0); SRamDisk::resetPort(&d, 0xF8, &v, 0); SRamDisk::readPort(&d, 0xF9, &v, 0);
      CHECK(v == 0xFF, "no byte source: no card for the probe, no crash");
      d.softReset(); CHECK(d.flush() == -1, "no byte source: reset and flush"); }
    // an image file that is not there: reads are 0xFF, the header check refuses it
    { Bus b({{"image", "sd:/none.mzf"}});
      bool ff = b.ok; b.reset(); for (int i = 0; i < 20; i++) ff = ff && b.rd() == 0xFF;
      CHECK(ff && b.load(got) == 1, "image file missing: nothing is loaded"); }

    // @explorer is the other built-in image
    { Bus b({{"image", "@explorer"}, {"in_ram", "true"}});
      CHECK(b.ok && b.d.heapHeld() == emb_explorer_size + 8, "@explorer in RAM (%u)", (unsigned)b.d.heapHeld()); }

    printf("sram_probe: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
