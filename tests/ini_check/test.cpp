// Host test of src/ini_check.cpp (see run.sh)
#include "ini_check.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include DEFAULT_INI_INC   // const char mzpico_default_ini[] = ...

static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// The card: path -> size, or -1 for a folder
static std::map<std::string, long> g_files;
static bool g_sd = true;

static int stat_cb(void*, const char* path, uint32_t* size) {
    const std::string p = path;
    if (p.rfind("sd:", 0) == 0 && !g_sd) return INI_STAT_NO_VOLUME;
    auto it = g_files.find(p);
    if (it != g_files.end()) {
        if (it->second < 0) return INI_STAT_DIR;
        *size = (uint32_t)it->second;
        return INI_STAT_FILE;
    }
    const size_t slash = p.rfind('/');
    const std::string dir = p.substr(0, slash);
    if (dir.back() == ':' || g_files.count(dir)) return INI_STAT_MISSING;
    return INI_STAT_NO_DIR;
}

// The figures of the real builds (v0.8.0-inicheck1, GCC 13.2): the heap
// from the ELFs' end / __StackLimit symbols, the class sizes from their
// debug info
static IniCheckEnv env_of(bool deluxe, bool wifi, uint32_t heap) {
    IniCheckEnv e;
    e.deluxe = deluxe;
    e.wifi = wifi;
    e.heap_total = heap;
    e.heap_fixed = deluxe ? 16392 : 0;
    const uint16_t sizes[INIDEV_COUNT] = { 308, 848, 392, 316, 324, 4512, 412, 6800 };
    memcpy(e.obj_size, sizes, sizeof(sizes));
    e.file_source_size = 664;
    e.menu_size = 12042;
    e.explorer_size = 23029;
    e.stat = stat_cb;
    return e;
}

struct Result {
    int n = 0, bad_line = 0;
    bool too_long = false;
    std::vector<IniCheckRecord> rec;
    const IniCheckRecord* find(uint8_t code, const char* section = nullptr, const char* key = nullptr) const {
        for (auto& r : rec)
            if (r.code == code && (!section || !strcmp(r.section, section)) && (!key || !strcmp(r.key, key))) return &r;
        return nullptr;
    }
    void dump() const {
        for (auto& r : rec)
            printf("    %c %2d [%s] %s: %s / %s\n", r.severity == INICHK_ERROR ? 'E' : 'W', r.code, r.section, r.key, r.line1, r.line2);
    }
};

static bool g_verbose = false;

static Result run(const std::string& ini, const IniCheckEnv& env, int max = INI_CHECK_MAX_RECORDS) {
    Result r;
    std::vector<char> text(ini.begin(), ini.end());
    text.push_back(0);
    r.rec.resize(max);
    r.n = ini_check(text.data(), ini.size(), env, r.rec.data(), max, &r.bad_line, &r.too_long);
    r.rec.resize(r.n > 0 ? r.n : 0);
    for (auto& x : r.rec) {
        CHECK(x.section[15] == 0 && x.key[19] == 0 && x.line1[28] == 0 && x.line2[28] == 0, "record strings are terminated");
        CHECK(x.line1[0] && x.line2[0], "record %d has both lines", x.code);
        CHECK(x.severity == INICHK_WARNING || x.severity == INICHK_ERROR, "severity");
    }
    if (g_verbose) { printf("--- %d record(s)\n", r.n); r.dump(); }
    return r;
}

// One problem of the given code and severity, and nothing else
static void expect_one(const char* what, const Result& r, uint8_t code, uint8_t sev, const char* section, const char* key) {
    const IniCheckRecord* x = r.find(code, section, key);
    CHECK(r.n == 1 && x && x->severity == sev, "%s: expected one record code %d sev %d [%s] %s, got %d", what, code, sev, section, key, r.n);
    if (!(r.n == 1 && x && x->severity == sev)) r.dump();
}

// The devices every test ini needs to be otherwise clean
static const std::string BASE = "[sramdisk]\n[pico_mgr]\n";

int main(int argc, char**) {
    g_verbose = argc > 1;
    const IniCheckEnv deluxe = env_of(true, false, 196696);
    const IniCheckEnv deluxe_w = env_of(true, true, 176144);
    const IniCheckEnv frugal = env_of(false, false, 196936);
    const IniCheckEnv frugal_w = env_of(false, true, 176368);
    const IniCheckEnv frugal_16m = env_of(false, false, 132976);
    g_files["flash:/pico_rd.img"] = 65536;

    // ---- ports parser: what device.cpp has always done
    {
        uint8_t p[32]; int bad, over;
        CHECK(dev_parse_ports("0xD8, 0xD9,218 ,0xdb", p, 32, &bad, &over) == 4 && p[0] == 0xD8 && p[2] == 218 && p[3] == 0xDB && !bad && !over, "port list");
        CHECK(dev_parse_ports("", p, 32) == 0 && dev_parse_ports(nullptr, p, 32) == 0, "empty list");
        CHECK(dev_parse_ports("0x50,,0x51,", p, 32, &bad, &over) == 2 && !bad, "empty entries are skipped");
        CHECK(dev_parse_ports("0x50,300,0x51", p, 32, &bad, &over) == 2 && over == 1 && p[1] == 0x51, "above 0xFF is dropped");
        CHECK(dev_parse_ports("0x50,abc", p, 32, &bad, &over) == 2 && bad == 1 && p[1] == 0, "junk counts as port 0");
        CHECK(dev_parse_ports("0x5G", p, 32, &bad, &over) == 1 && bad == 1 && p[0] == 5, "half a number");
        CHECK(dev_parse_ports("1,2,3,4", p, 2) == 4 && p[1] == 2, "count beyond max is still reported");
        bool junk;
        CHECK(ini_parse_size("65536") == 65536 && ini_parse_size("512K") == 512 * 1024 && ini_parse_size("1M") == 1 << 20 &&
              ini_parse_size("0x20000") == 0x20000 && ini_parse_size("64 k") == 65536 && ini_parse_size("") == 0, "sizes");
        CHECK(ini_parse_size("1M", &junk) && !junk, "1M is a size");
        CHECK(ini_parse_size("512 KB", &junk) && !junk, "512 KB is a size");
        ini_parse_size("big", &junk); CHECK(junk, "big is not a size");
        ini_parse_size("64Q", &junk); CHECK(junk, "64Q is not a size");
    }

    // ---- the checker's port table (what the device classes declare)
    {
        const DevPortInfo& fdc = dev_port_info(INIDEV_FDC);
        CHECK(fdc.nread == 4 && fdc.nwrite == 8 && fdc.rd[0] == 0xD8 && fdc.wr[7] == 0xDF, "fdc ports");
        const DevPortInfo& ctc = dev_port_info(INIDEV_CTC);
        CHECK(ctc.nread == 0 && ctc.nwrite == 14 && ctc.wr[13] == 0xCE && ctc.base_rule == 2, "ctc ports");
        // IniDevType is the table's order (IniCheckEnv::obj_size is indexed by it)
        static const char* const names[INIDEV_COUNT] = { "sramdisk", "fdc", "qd", "ramdisk", "pico_rd", "pico_mgr", "psg", "ctc" };
        CHECK(dev_port_count() == INIDEV_COUNT, "the table has every type");
        for (int t = 0; t < INIDEV_COUNT; t++)
            CHECK(!strcmp(dev_port_info(t).name, names[t]) && dev_port_find(names[t]) == &dev_port_info(t), "table order: %s", names[t]);
    }

    // ---- one clash rule: for every pair of device types and a second
    // device moved over the first one's ports, the checker reports the pair
    // exactly when dev_ports_collide (the Settings Devices page's refusal)
    // says they collide
    {
        int pairs = 0, collisions = 0;
        for (int a = 0; a < INIDEV_COUNT; a++)
            for (int b = 0; b < INIDEV_COUNT; b++) {
                const DevPortInfo& ta = dev_port_info(a);
                const DevPortInfo& tb = dev_port_info(b);
                // b at its defaults, on a's first port, a few ports off it, and far away
                const int first = ta.nwrite ? ta.wr[0] : ta.rd[0];
                for (int off : { -1000, 0, -3, 2, 7, 0x80 }) {
                    char bp[8] = "";
                    if (off != -1000) snprintf(bp, sizeof(bp), "0x%02X", (first + off) & 0xFF);
                    if (tb.base_rule == 2 && *bp) continue;       // fixed ports: base_port is a warning of its own
                    const std::string sa = ta.name, sb = std::string(tb.name) + "2";
                    std::string ini = "[" + sa + "]\n[" + sb + "]\n";
                    if (*bp) ini += std::string("base_port=") + bp + "\n";
                    if (a != INIDEV_PICO_MGR && b != INIDEV_PICO_MGR) ini += "[pico_mgr9]\nbase_port=0x10\n";
                    if (a != INIDEV_SRAMDISK && b != INIDEV_SRAMDISK) ini += "[sramdisk9]\nread_ports=0x20,0x21\nwrite_ports=0x20,0x21,0x22\n";
                    DevPorts pa, pb;
                    dev_resolve_ports(ta, "", "", "", pa);
                    dev_resolve_ports(tb, "", "", bp, pb);
                    const int port = dev_ports_collide(tb, pb, ta, pa);
                    CHECK((port >= 0) == (dev_ports_collide(ta, pa, tb, pb) >= 0), "collide is symmetric (%s, %s %s)", sa.c_str(), sb.c_str(), bp);
                    IniCheckEnv e = deluxe;
                    e.heap_total = 0;                             // ports only
                    const Result r = run(ini, e);
                    const IniCheckRecord* x = r.find(INICHK_PORT_SHARED, sb.c_str());
                    CHECK((port >= 0) == (x != nullptr) && !r.find(INICHK_PORT_FULL), "checker and dev_ports_collide agree: [%s] then [%s] %s (collide %d, record %d)",
                          sa.c_str(), sb.c_str(), bp, port, x != nullptr);
                    if ((port >= 0) != (x != nullptr)) r.dump();
                    if (x && port >= 0) {
                        // the record names the port of its direction: reads first, as the page's message
                        const int rd = dev_ports_collide(tb, pb, ta, pa, DEV_DIR_READ);
                        char want[8];
                        snprintf(want, sizeof(want), "Port %02X", rd >= 0 ? rd : dev_ports_collide(tb, pb, ta, pa, DEV_DIR_WRITE));
                        CHECK(!strncmp(x->line1, want, 7), "the same port is named: '%s' vs %s", x->line1, want);
                    }
                    pairs++;
                    collisions += port >= 0;
                }
            }
        CHECK(pairs > 300 && collisions > 60, "the pair sweep ran (%d pairs, %d collisions)", pairs, collisions);
    }

    // ---- the default ini is clean on every board
    for (const IniCheckEnv* e : { &deluxe, &deluxe_w, &frugal, &frugal_w, &frugal_16m }) {
        Result r = run(mzpico_default_ini, *e);
        CHECK(r.n == 0, "default ini: %d record(s) (deluxe %d, wifi %d)", r.n, e->deluxe, e->wifi);
        if (r.n) r.dump();
    }
    CHECK(run(BASE, deluxe).n == 0, "the minimal ini is clean");
    CHECK(run(BASE + "[menu]\nkey_1=Game|sd:/x.mzf\nwhatever\x20=1\n[explorer]\nfoo=bar\n[cloud]\nwifi_ssid=x\n[clock]\ntimezone=UTC\n", frugal).n == 0,
          "menu, explorer, cloud, clock are not devices");

    // ---- syntax: iniparser refuses the whole file
    { Result r = run("[sramdisk]\n[pico_mgr]\nthis is not a key\n", deluxe); CHECK(r.n == INI_CHECK_SYNTAX && r.bad_line == 3 && !r.too_long, "line without = (line %d)", r.bad_line); }
    { Result r = run("[pico_mgr]\r\n\r\n; c\r\n=value\r\n", deluxe); CHECK(r.n == INI_CHECK_SYNTAX && r.bad_line == 4, "line starting with = (line %d)", r.bad_line); }
    { Result r = run("[pico_mgr\n", deluxe); CHECK(r.n == INI_CHECK_SYNTAX && r.bad_line == 1, "unclosed section"); }
    { Result r = run(BASE + "[menu]\nkey_1=" + std::string(1100, 'x') + "\n", deluxe); CHECK(r.n == INI_CHECK_SYNTAX && r.too_long && r.bad_line == 4, "line too long"); }
    CHECK(run(BASE + "# c\n ; c\n\n   \nkey = \nk2=;x\n[menu]\nkey_q = \"a = b ; c\" \n", deluxe).n >= 0, "comments, blanks, empty values, quotes");
    CHECK(run(BASE + "[fdc]\nimage_disk1=sd:/a\\\n.dsk\n", deluxe).n == 0, "a continued line");
    CHECK(run(BASE + "x", deluxe).n == 0, "iniparser skips a one-character last line");
    CHECK(run("", deluxe).n == 2, "an empty file: no pico_mgr, no boot");

    // ---- errors
    expect_one("no pico_mgr", run("[sramdisk]\n[fdc]\n", deluxe), INICHK_NO_MGR, INICHK_ERROR, "pico_mgr", "");
    expect_one("pico_mgr off", run("[sramdisk]\n[pico_mgr]\nenabled=false\n", deluxe), INICHK_NO_MGR, INICHK_ERROR, "pico_mgr", "enabled");
    expect_one("read_ports count", run(BASE + "[fdc]\nread_ports=0xD8,0xD9\nwrite_ports=0xD8,0xD9,0xDA,0xDB,0xDC,0xDD,0xDE,0xDF\n", deluxe),
               INICHK_PORT_COUNT, INICHK_ERROR, "fdc", "read_ports");
    expect_one("write_ports missing", run(BASE + "[qd]\nread_ports=0xF4,0xF5,0xF6,0xF7\n", deluxe), INICHK_PORT_COUNT, INICHK_ERROR, "qd", "write_ports");
    expect_one("port count of a switched-off device", run(BASE + "[qd]\nenabled=false\nwrite_ports=1,2,3\n", deluxe),
               INICHK_PORT_COUNT, INICHK_ERROR, "qd", "read_ports");
    {   // an entry above 0xFF is dropped, which breaks the count
        Result r = run(BASE + "[psg]\nwrite_ports=0x1F2\n", deluxe);
        CHECK(r.n == 1 && r.find(INICHK_PORT_VALUE, "psg", "write_ports"), "psg port above FF falls back to the default (%d)", r.n);
        r = run(BASE + "[qd]\nread_ports=0xF4,0xF5,0xF6,0x1F7\nwrite_ports=0xF4,0xF5,0xF6,0xF7\n", deluxe);
        CHECK(r.n == 2 && r.rec[0].code == INICHK_PORT_COUNT && r.rec[0].severity == INICHK_ERROR && r.find(INICHK_PORT_VALUE), "dropped entry: count error first");
    }
    CHECK(run(BASE + "[fdc]\nread_ports=0x10,0x11,0x12,0x13\nwrite_ports=0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17\n", deluxe).n == 0, "correct explicit lists");
    CHECK(run(BASE + "[psg]\nwrite_ports=0xF3\n[ctc]\n", deluxe).n == 0, "a write-only device needs no read_ports");
    expect_one("sramdisk without an image", run("[sramdisk]\nimage=\n[pico_mgr]\n", deluxe), INICHK_NO_IMAGE, INICHK_WARNING, "sramdisk", "image");   // boots the menu: no "no boot" record (#35)
    {   // the menu's own ports: an error, whoever takes them
        Result r = run(BASE + "[pico_mgr2]\nenabled=false\n[qd]\nenabled=0\nbase_port=0x50\n", deluxe);
        CHECK(r.n == 0, "a switched-off twin listens nowhere (%d)", r.n);
        r = run("[sramdisk]\n[pico_rd]\nimage=flash:/pico_rd.img\nbase_port=0x4F\n[pico_mgr]\n", deluxe);
        const IniCheckRecord* x = r.find(INICHK_PORT_SHARED, "pico_mgr");
        CHECK(x && x->severity == INICHK_ERROR && r.rec[0].severity == INICHK_ERROR, "pico_mgr behind another device is an error");
    }

    // ---- warnings: sections
    expect_one("unknown type", run(BASE + "[floppy]\nimage=x\n", deluxe), INICHK_UNKNOWN_TYPE, INICHK_WARNING, "floppy", "");
    {
        Result r = run(BASE + "[fdc_b]\n", deluxe);
        expect_one("type with a suffix", r, INICHK_UNKNOWN_TYPE, INICHK_WARNING, "fdc_b", "");
        CHECK(r.n == 1 && !strcmp(r.rec[0].line2, "did you mean [fdc2]?"), "hint: %s", r.n ? r.rec[0].line2 : "");
    }
    CHECK(run(BASE + "[FDC2]\n[fdc]\n", deluxe).find(INICHK_PORT_SHARED, "fdc"), "section names are lower-cased; fdc2 and fdc collide");
    expect_one("ramdisk on frugal", run(BASE + "[ramdisk]\n", frugal), INICHK_BOARD, INICHK_WARNING, "ramdisk", "");
    expect_one("configured psg on frugal", run(BASE + "[psg]\nvolume=30\n", frugal), INICHK_BOARD, INICHK_WARNING, "psg", "");
    CHECK(run(BASE + "[psg]\n[ctc]\n", frugal).n == 0, "bare sound sections on frugal are the default ini's");
    CHECK(run(BASE + "[ramdisk]\nread_ports=1\n", frugal).find(INICHK_PORT_COUNT) == nullptr, "an unsupported device's ports are never read");

    // ---- warnings: ports
    expect_one("base_port junk", run(BASE + "[qd]\nbase_port=fx\n", deluxe), INICHK_PORT_VALUE, INICHK_WARNING, "qd", "base_port");
    expect_one("base_port above FF", run(BASE + "[qd]\nbase_port=0x1E0\n", deluxe), INICHK_PORT_VALUE, INICHK_WARNING, "qd", "base_port");
    expect_one("base_port wraps", run(BASE + "[fdc]\nbase_port=0xFC\n", deluxe), INICHK_PORT_VALUE, INICHK_WARNING, "fdc", "base_port");
    expect_one("ctc base_port", run(BASE + "[ctc]\nbase_port=0xD0\n", deluxe), INICHK_PORT_VALUE, INICHK_WARNING, "ctc", "base_port");
    CHECK(run(BASE + "[pico_rd]\nimage=flash:/pico_rd.img\nbase_port = 0x60 \n[qd]\nbase_port=228\n", deluxe).n == 0, "valid base ports");
    CHECK(run(BASE + "[ramdisk]\n", deluxe).n == 0, "sramdisk and ramdisk share the 0xF8 reset strobe by design");
    CHECK(run("[ramdisk]\n[sramdisk]\n[pico_mgr]\n", deluxe).n == 0, "... in either order");
    {
        Result r = run(BASE + "[fdc]\n[fdc2]\n", deluxe);
        CHECK(r.n == 2 && r.find(INICHK_PORT_SHARED, "fdc2") && !strcmp(r.rec[0].line1, "Port D8: fdc answers"), "twin fdc: reads and writes shared, one record each");
        r = run(BASE + "[qd]\n[qd2]\n[qd3]\n", deluxe);
        const IniCheckRecord* x = r.find(INICHK_PORT_FULL, "qd3");
        CHECK(x && !strcmp(x->line1, "Port F4 full: not wired") && !strcmp(x->line2, "has qd, qd2"), "third device on a port");
        int full = 0; for (auto& q : r.rec) full += q.code == INICHK_PORT_FULL;
        CHECK(full == 1, "one record for the dropped device (%d)", full);
        r = run(BASE + "[pico_rd]\nimage=flash:/pico_rd.img\n[qd]\nbase_port=0x4A\n", deluxe);
        CHECK(r.n == 1 && r.find(INICHK_PORT_SHARED, "qd") && !strcmp(r.rec[0].line1, "Port 4A: writes also go"), "write-only overlap");
        r = run(BASE + "[sramdisk2]\nimage=@explorer\n", deluxe);
        CHECK(r.find(INICHK_PORT_SHARED, "sramdisk2"), "two SRAM cards: the data port is not a strobe");
    }

    {   // a device boot skips leaves its ports to the next one (disableDevice)
        Result r = run(BASE + "[ramdisk]\nmode=cow\n[qd]\nbase_port=0xE8\n", deluxe);
        CHECK(r.n == 1 && r.find(INICHK_COW, "ramdisk"), "a skipped cow disk holds no ports (%d)", r.n);
        r = run(BASE + "[pico_rd]\nsize=1M\n[pico_rd2]\nimage=flash:/pico_rd.img\nsize=64K\n", deluxe);
        CHECK(r.n == 1 && r.find(INICHK_RAM, "pico_rd"), "nor does one that does not fit (%d)", r.n);
        r = run(BASE + "[qd]\n[pico_rd]\nsize=1M\nbase_port=0xF0\n[qd2]\n", deluxe);
        CHECK(!r.find(INICHK_PORT_FULL) && r.find(INICHK_PORT_SHARED, "qd2"), "nor does it count as one of the two listeners");
    }

    // ---- warnings: values and keys
    expect_one("unknown key", run(BASE + "[fdc]\nimage_disc1=sd:/a.dsk\n", deluxe), INICHK_UNKNOWN_KEY, INICHK_WARNING, "fdc", "image_disc1");
    expect_one("bad bool", run(BASE + "[fdc]\nwrite_protected=off\n", deluxe), INICHK_VALUE, INICHK_WARNING, "fdc", "write_protected");
    expect_one("bad enabled", run(BASE + "[fdc]\nenabled=off\n", deluxe), INICHK_VALUE, INICHK_WARNING, "fdc", "enabled");
    expect_one("bad number", run(BASE + "[psg]\nvolume=loud\n", deluxe), INICHK_VALUE, INICHK_WARNING, "psg", "volume");
    expect_one("out of range", run(BASE + "[ctc]\npan=140\n", deluxe), INICHK_VALUE, INICHK_WARNING, "ctc", "pan");
    expect_one("bad choice", run(BASE + "[fdc]\nfs_disk1=dos\n", deluxe), INICHK_VALUE, INICHK_WARNING, "fdc", "fs_disk1");
    expect_one("bad size", run(BASE + "[pico_rd]\nsize=large\n", deluxe), INICHK_VALUE, INICHK_WARNING, "pico_rd", "size");
    CHECK(run(BASE + "[fdc]\nwrite_protected=Yes\nfs_disk2=CPM\n[psg]\nvolume = 0x10\n[pico_rd]\nimage=flash:/pico_rd.img\nsize=64K\nmode=file\n", deluxe).n == 0, "valid values");
    CHECK(run(BASE + "[psg]\nvolume=loud\nvolume=30\n", deluxe).n == 0, "the last definition is the one boot uses");

    // ---- warnings: images
    g_files["sd:/games"] = -1;
    g_files["sd:/games/a.mzf"] = 3000;
    g_files["sd:/disks"] = -1;
    g_files["sd:/disks/cpm.dsk"] = 400000;
    g_files["sd:/disks/qd.mzq"] = 82958;
    g_files["flash:/rd.img"] = 1 << 20;
    g_files["flash:/empty.img"] = 0;
    CHECK(run("[sramdisk]\nimage=sd:/games/a.mzf\n[pico_mgr]\n[fdc]\nimage_disk1=sd:/disks/cpm.dsk\nimage_disk2=sd:/games\nimage_disk3=sd:/disks/new.dsk\n[qd]\nimage=sd:/disks/qd.mzq\n", deluxe).n == 0,
          "existing images, a folder, and a floppy image to be created");
    expect_one("sramdisk image missing", run("[sramdisk]\nimage=sd:/games/b.mzf\n[pico_mgr]\n", deluxe), INICHK_PATH, INICHK_WARNING, "sramdisk", "image");
    expect_one("sramdisk @basic", run("[sramdisk]\nimage=@basic\n[pico_mgr]\n", deluxe), INICHK_PATH, INICHK_WARNING, "sramdisk", "image");
    expect_one("qd image missing", run(BASE + "[qd]\nimage=sd:/disks/none.mzq\n", deluxe), INICHK_PATH, INICHK_WARNING, "qd", "image");
    expect_one("fdc folder missing", run(BASE + "[fdc]\nimage_disk2=sd:/nowhere/a.dsk\n", deluxe), INICHK_PATH, INICHK_WARNING, "fdc", "image_disk2");
    expect_one("fdc same folder twice", run(BASE + "[fdc]\nimage_disk1=sd:/games\nimage_disk3=sd:/games/\n", deluxe), INICHK_PATH, INICHK_WARNING, "fdc", "image_disk3");
    expect_one("image on cloud:/", run(BASE + "[qd]\nimage=cloud:/x.mzq\n", deluxe_w), INICHK_PATH, INICHK_WARNING, "qd", "image");
    expect_one("pico_rd: empty image, no size", run(BASE + "[pico_rd]\nimage=flash:/empty.img\n", deluxe), INICHK_PATH, INICHK_WARNING, "pico_rd", "image");
    expect_one("pico_rd: new image, no size", run(BASE + "[pico_rd]\nimage=flash:/new.img\n", deluxe), INICHK_PATH, INICHK_WARNING, "pico_rd", "image");
    CHECK(run(BASE + "[pico_rd]\nimage=flash:/new.img\nsize=65536\n[ramdisk]\nimage=sd:/disks/new.img\n", deluxe).n == 0, "RAM disk images are created at boot");
    CHECK(run(BASE + "[qd]\nimage=games/x.mzq\n[fdc]\nimage_disk1=a.dsk\n", deluxe).n == 0, "relative paths are not judged");
    g_sd = false;
    {
        Result r = run(BASE + "[qd]\nimage=sd:/disks/qd.mzq\n", deluxe);
        expect_one("no SD card", r, INICHK_PATH, INICHK_WARNING, "qd", "image");
        CHECK(r.n == 1 && !strcmp(r.rec[0].line1, "sd:/ is not available"), "text: %s", r.n ? r.rec[0].line1 : "");
    }
    g_sd = true;

    // ---- warnings: mode=cow
    CHECK(run(BASE + "[ramdisk]\nimage=flash:/rd.img\nmode=cow\n", deluxe).n == 0, "a cow disk");
    expect_one("cow without image", run(BASE + "[ramdisk]\nmode=cow\n", deluxe), INICHK_COW, INICHK_WARNING, "ramdisk", "image");
    expect_one("cow on sd", run(BASE + "[ramdisk]\nmode=COW\nimage=sd:/disks/rd.img\n", deluxe), INICHK_COW, INICHK_WARNING, "ramdisk", "image");
    expect_one("two cow disks", run(BASE + "[ramdisk]\nimage=flash:/rd.img\nmode=cow\n[pico_rd]\nimage=flash:/rd2.img\nmode=cow\n", deluxe),
               INICHK_COW, INICHK_WARNING, "pico_rd", "mode");
    expect_one("cow learn=false, no image", run(BASE + "[pico_rd]\nimage=flash:/none.img\nmode=cow\nlearn=false\n", deluxe), INICHK_COW, INICHK_WARNING, "pico_rd", "image");
    CHECK(run(BASE + "[pico_rd]\nimage=flash:/none.img\nmode=cow\n", deluxe).n == 0, "a learn image is created");

    // ---- warnings: boot
    expect_one("no sramdisk", run("[pico_mgr]\n", deluxe), INICHK_NO_BOOT, INICHK_WARNING, "sramdisk", "");
    expect_one("allow_boot off", run("[sramdisk]\nallow_boot=false\n[pico_mgr]\n", deluxe), INICHK_NO_BOOT, INICHK_WARNING, "sramdisk", "");

    // ---- RAM: the heap each device finds at boot, in ini order
    CHECK(run(BASE + "[pico_rd]\nimage=flash:/pico_rd.img\n[fdc]\n[qd]\n[psg]\n[ctc]\n[ramdisk]\nsize=131072\n", deluxe).n == 0, "128 KB ramdisk + the default set fits deluxe 2M");
    CHECK(run(BASE + "[pico_rd]\n[ramdisk]\n[fdc]\n[psg]\n[ctc]\n", deluxe_w).n == 0, "two 64 KB RAM disks fit deluxe 2M W");
    {
        Result r = run(BASE + "[pico_rd]\n[fdc]\n[qd]\n[psg]\n[ctc]\n[ramdisk]\nsize=131072\n", deluxe_w);
        expect_one("128 KB ramdisk after a RAM pico_rd on deluxe W", r, INICHK_RAM, INICHK_WARNING, "ramdisk", "");
        CHECK(r.n == 1 && strstr(r.rec[0].line2, "will be skipped"), "clearly too big: %s", r.n ? r.rec[0].line2 : "");
        // the device that does not fit is skipped: the next one still finds the room
        r = run(BASE + "[ramdisk]\nsize=1M\n[pico_rd]\n[fdc]\n", deluxe_w);
        expect_one("the casualty only", r, INICHK_RAM, INICHK_WARNING, "ramdisk", "");
        r = run(BASE + "[pico_rd]\n[pico_rd2]\nbase_port=0x60\n[fdc]\n[qd]\n", frugal_16m);
        expect_one("two 64 KB RAM disks on the 16M build", r, INICHK_RAM, INICHK_WARNING, "pico_rd2", "");
        CHECK(r.n == 1 && strstr(r.rec[0].line2, "may be skipped"), "marginal: %s / %s", r.n ? r.rec[0].line1 : "", r.n ? r.rec[0].line2 : "");
        r = run(BASE + "[pico_rd]\nsize=1M\n[qd]\n", frugal);
        expect_one("1 MB in RAM", r, INICHK_RAM, INICHK_WARNING, "pico_rd", "");
        CHECK(r.n == 1 && !strcmp(r.rec[0].line1, "Needs 1025 KB, 185 KB free"), "text: %s", r.n ? r.rec[0].line1 : "");
        r = run(BASE + "[ramdisk]\nimage=flash:/rd.img\nmode=cow\ncow_pool=200\n", deluxe_w);
        expect_one("cow pool too big", r, INICHK_RAM, INICHK_WARNING, "ramdisk", "");
        CHECK(run(BASE + "[ramdisk]\nimage=flash:/rd.img\nmode=cow\n[fdc]\nimage_disk1=sd:/games\n", deluxe_w).n == 0, "1 MB cow disk with the default pool fits deluxe W");
        CHECK(run("[sramdisk]\nin_ram=true\nimage=@explorer\n[pico_mgr]\n[pico_rd]\n", deluxe).n == 0, "sramdisk in RAM");
        IniCheckEnv unknown = deluxe_w; unknown.heap_total = 0;
        CHECK(run(BASE + "[pico_rd]\nsize=1M\n", unknown).n == 0, "no heap figure: no RAM verdict");
    }

    // ---- a long list keeps its errors
    {
        std::string ini = "[sramdisk]\n[fdc]\n";
        for (int i = 0; i < 30; i++) ini += "typo" + std::to_string(i) + "=1\n";
        Result r = run(ini, deluxe);
        CHECK(r.n == INI_CHECK_MAX_RECORDS, "list is capped (%d)", r.n);
        CHECK(r.rec[0].code == INICHK_NO_MGR && r.rec[0].severity == INICHK_ERROR, "the error found last comes first");
        CHECK(r.rec[r.n - 1].code == INICHK_MORE && !strcmp(r.rec[r.n - 1].line1, "16 more problems"), "the cut is told: %s", r.rec[r.n - 1].line1);
        r = run(ini, deluxe, 4);
        CHECK(r.n == 4 && r.rec[0].code == INICHK_NO_MGR && r.rec[3].code == INICHK_MORE, "a short list too");
    }

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
