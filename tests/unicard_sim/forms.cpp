// The Settings forms (src/setup_form.cpp) per board class: run.sh builds
// this once per class, since the forms are compiled for one board. Checks
// the Devices page of the default ini and the port rules; the write path
// (SET through the real unicard.cpp) is in sim.cpp, section 12h.
#include "setup_form.hpp"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

static const char DEFAULT_INI[] =
#include "forms_default_ini.inc"

#ifdef BOARD_DELUXE
static const bool DELUXE = true;
#else
static const bool DELUXE = false;
#endif
#ifdef USE_PICO_W
static const bool WIFI = true;
#else
static const bool WIFI = false;
#endif

static int checks, fails;
static void check(bool ok, const char* fmt, ...) {
    checks++;
    if (ok) return;
    fails++;
    va_list ap;
    va_start(ap, fmt);
    printf("FAIL [%s] ", FORMS_BOARD);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
#define CHECK(c, ...) check((c), __VA_ARGS__)

struct Page { bool ok; form::Header h; std::vector<form::Field> rows; };
static void sink(const form::Field& f, void* user) { static_cast<Page*>(user)->rows.push_back(f); }
static Page page(const std::string& ini, const char* name) {
    Page p;
    form::Ctx c{ini.c_str(), nullptr, "test"};
    p.ok = form::build(c, name, p.h, sink, &p);
    return p;
}
static const form::Field* row(const Page& p, const char* sec) {
    for (const auto& f : p.rows) if (!strcmp(f.sec, sec)) return &f;
    return nullptr;
}
static std::string text(const Page& p, const char* sec) {
    const form::Field* f = row(p, sec);
    return f ? f->text : "(no row)";
}
struct Res { bool ok; form::Plan p; };
static Res set(const std::string& ini, const char* pg, uint8_t act, const char* key, const char* value = "") {
    Res r;
    form::Ctx c{ini.c_str(), nullptr, "test"};
    r.ok = form::plan(c, pg, act, "", key, value, r.p);
    return r;
}
static bool refused(const Res& r, const char* msg) { return r.ok && r.p.code == 1 && !r.p.write && !strcmp(r.p.msg, msg); }
static bool written(const Res& r, const char* sec, const char* key, const char* val, const char* msg = "Set: save+restart on Exit") {
    return r.ok && r.p.code == 0 && r.p.write && r.p.wsec == sec && r.p.wkey == key && r.p.wval == val && !strcmp(r.p.msg, msg);
}
static void show(const Page& p, const char* name) {
    printf("--- %s: %s ---\n%s\n", FORMS_BOARD, name, p.h.title);
    for (const auto& f : p.rows) printf("%-28s|%c%c  %s\n", f.text, (f.flags & form::F_DIM) ? 'd' : ' ', (f.flags & form::F_LOCK) ? 'L' : ' ', f.line1);
}

int main(int argc, char** argv) {
    const bool verbose = argc > 1 && !strcmp(argv[1], "-v");
    const std::string def = DEFAULT_INI;

    // ---- the page list
    {
        uint8_t recs[16 * form::PAGE_SIZE];
        const unsigned n = form::pages(recs, 16);
        std::string l;
        for (unsigned i = 0; i < n; i++) l += std::string(reinterpret_cast<char*>(recs + i * form::PAGE_SIZE + 1)) + "/" + std::to_string(recs[i * form::PAGE_SIZE]) + " ";
        const std::string want = std::string("Card/0 ") + (WIFI ? "WiFi/1 " : "") + (DELUXE ? "Sound/2 " : "") + "Drives/6 RAMdisk/6 Clock/5 Menu/6 Config/6 " + "Devices/6 " + (WIFI ? "Receive/6 " : "") + "Update/6 Exit/7 ";
        CHECK(l == want, "pages: '%s'", l.c_str());
    }

    // ---- Devices, default ini: the file's sections in its order, then the types it lacks
    {
        const Page d = page(def, "Devices");
        if (verbose) show(d, "Devices (default ini)");
        CHECK(d.ok && (d.h.flags & form::PF_LIST) && !strcmp(d.h.title, "Device             On  Port"), "Devices header '%s'", d.h.title);
        std::string order;
        for (const auto& f : d.rows) if (f.sec[0]) order += std::string(f.sec) + " ";
        CHECK(order == "sramdisk pico_rd pico_mgr fdc qd psg ctc ramdisk ", "Devices order '%s'", order.c_str());
        CHECK(text(d, "sramdisk") == "SRAM card (boot)   on  0xF8", "sramdisk row '%s'", text(d, "sramdisk").c_str());
        CHECK(text(d, "pico_rd") == "MZPico RAM disk    on  0x45", "pico_rd row '%s'", text(d, "pico_rd").c_str());
        CHECK(text(d, "pico_mgr") == "Menu and explorer  on  0x50", "pico_mgr row '%s'", text(d, "pico_mgr").c_str());
        CHECK(text(d, "fdc") == "Floppy drives      on  0xD8", "fdc row '%s'", text(d, "fdc").c_str());
        CHECK(text(d, "qd") == "Quick Disk         on  0xF4", "qd row '%s'", text(d, "qd").c_str());
        CHECK(text(d, "psg") == (DELUXE ? "SN76489 sound      on  0xF2" : "SN76489 sound      (Deluxe)"), "psg row '%s'", text(d, "psg").c_str());
        CHECK(text(d, "ctc") == (DELUXE ? "8253 beeper        on  fixed" : "8253 beeper        (Deluxe)"), "ctc row '%s'", text(d, "ctc").c_str());
        // [ramdisk] is commented out in the default ini: off, and one CR away
        CHECK(text(d, "ramdisk") == (DELUXE ? "Paged RAM disk     off 0xE9" : "Paged RAM disk     (Deluxe)"), "ramdisk row '%s'", text(d, "ramdisk").c_str());
        const form::Field* f = row(d, "fdc");
        CHECK(f && f->widget == form::W_LINK && !strcmp(f->key, "dev=fdc") && !(f->flags & (form::F_DIM | form::F_LOCK)) && !strcmp(f->line1, "fdc: ports D8-DF")
              && !strcmp(f->line2, "CR: on/off and its port"), "fdc row details '%s'", f ? f->line1 : "");
        f = row(d, "pico_rd");
        CHECK(f && !strcmp(f->line1, "pico_rd: ports 45-4B"), "pico_rd ports '%s'", f ? f->line1 : "");
        f = row(d, "sramdisk");
        CHECK(f && (f->flags & form::F_PROT) && !strcmp(f->line1, "sramdisk: ports F8-FA"), "sramdisk ports '%s'", f ? f->line1 : "");
        f = row(d, "psg");
        if (DELUXE) CHECK(f && !strcmp(f->line1, "psg: port F2"), "psg port '%s'", f ? f->line1 : "");
        else CHECK(f && (f->flags & form::F_LOCK) && (f->flags & form::F_DIM) && !strcmp(f->edit, "Needs the Deluxe board") && !strcmp(f->line1, "Needs the Deluxe board"), "psg locked on Frugal");
        f = row(d, "ctc");
        if (DELUXE) CHECK(f && !strcmp(f->line1, "ctc: ports CE D0-D7 E1 E3-E6"), "ctc ports '%s'", f ? f->line1 : "");
        f = row(d, "ramdisk");
        if (DELUXE) CHECK(f && (f->flags & form::F_DIM) && !(f->flags & form::F_LOCK) && !strcmp(f->line1, "ramdisk: ports E9-EB F8"), "ramdisk ports '%s'", f ? f->line1 : "");
        // a type of another board has no page and takes no change
        CHECK(page(def, "dev=psg").ok == DELUXE, "dev=psg exists on Deluxe only");
        CHECK(set(def, "dev=psg", form::ACT_NEXT, "enabled").ok == DELUXE, "dev=psg SET on Deluxe only");
        CHECK(!page(def, "dev=cloud").ok && !page(def, "dev=nosuch").ok && !page(def, "dev=").ok, "dev= of something that is no device");
    }

    // ---- one device
    {
        const Page d = page(def, "dev=fdc");
        if (verbose) show(d, "dev=fdc");
        CHECK(d.ok && !strcmp(d.h.title, "[fdc] Floppy drives") && d.rows.size() == 3, "dev=fdc: 3 rows (%zu)", d.rows.size());
        if (d.rows.size() == 3) {
            CHECK(d.rows[0].widget == form::W_TOGGLE && !strcmp(d.rows[0].text, "Switched on        yes") && d.rows[0].num == 1 && !(d.rows[0].flags & (form::F_DIM | form::F_SET)) && !strcmp(d.rows[0].key, "enabled")
                  && !strcmp(d.rows[0].line2, "Applies after a restart"), "dev=fdc switch '%s'", d.rows[0].text);
            CHECK(d.rows[1].widget == form::W_PORT && !strcmp(d.rows[1].text, "Base port          0xD8") && !strcmp(d.rows[1].edit, "0xD8") && !strcmp(d.rows[1].line1, "Ports D8-DF")
                  && !(d.rows[1].flags & form::F_LOCK), "dev=fdc port '%s' '%s'", d.rows[1].text, d.rows[1].line1);
            CHECK(d.rows[2].widget == form::W_LINK && !strcmp(d.rows[2].key, "=fdc"), "dev=fdc link '%s'", d.rows[2].key);
        }
        const Page m = page("[fdc]\r\nenabled=false\r\nbase_port=0xb0\r\n[fdc2]\r\nread_ports=1,2,3,4\r\nwrite_ports=1,2,3,4,5,6,7,8\r\n", "dev=fdc");
        CHECK(m.rows.size() == 3 && !strcmp(m.rows[0].text, "Switched on        no") && (m.rows[0].flags & form::F_SET) && !strcmp(m.rows[1].text, "Base port          0xB0")
              && (m.rows[1].flags & form::F_SET) && !strcmp(m.rows[1].line1, "Ports B0-B7"), "dev=fdc off and moved");
        const Page l = page("[fdc]\r\n[fdc2]\r\nread_ports=1,2,3,4\r\nwrite_ports=1,2,3,4,5,6,7,8\r\n", "dev=fdc2");
        CHECK(l.rows.size() == 3 && !strcmp(l.h.title, "[fdc2] Floppy drives") && !strcmp(l.rows[1].text, "Base port          list") && (l.rows[1].flags & form::F_LOCK)
              && !strcmp(l.rows[1].edit, "Port lists: see All settings") && !strcmp(l.rows[1].line1, "Ports 01-08"), "dev=fdc2 with port lists '%s'", l.rows.size() == 3 ? l.rows[1].line1 : "");
        const Page two = page("[fdc]\r\n[fdc2]\r\nbase_port=0xB8\r\n[foo]\r\n[cloud]\r\n", "Devices");
        CHECK(text(two, "fdc2") == "Floppy drives 2    on  0xB8" && !row(two, "foo") && !row(two, "cloud"), "Devices: a second fdc '%s'", text(two, "fdc2").c_str());
        // a device the ini does not have: off, CR on the switch adds it, the port waits
        const Page q = page("[pico_mgr]\r\n", "dev=qd");
        CHECK(q.ok && q.rows.size() == 2 && !strcmp(q.rows[0].text, "Switched on        no") && !strcmp(q.rows[0].line1, "Not in the ini: CR adds it")
              && (q.rows[1].flags & form::F_LOCK) && !strcmp(q.rows[1].edit, "Switch it on first"), "dev=qd, not in the file (%zu rows)", q.rows.size());
        CHECK(written(set("[pico_mgr]\r\n", "dev=qd", form::ACT_NEXT, "enabled"), "qd", "enabled", "true"), "an absent device is added with enabled=true");
        CHECK(refused(set("[pico_mgr]\r\n", "dev=qd", form::ACT_SET, "base_port", "0xA0"), "Switch it on first"), "an absent device has no port yet");
    }

    // ---- the switch
    {
        CHECK(written(set(def, "dev=fdc", form::ACT_NEXT, "enabled"), "fdc", "enabled", "false"), "fdc off");
        CHECK(written(set("[fdc]\r\nenabled=false\r\n", "dev=fdc", form::ACT_NEXT, "enabled"), "fdc", "enabled", ""), "fdc on again: the key goes");
        CHECK(written(set("[fdc]\r\nenabled=false\r\n", "dev=fdc", form::ACT_DEFAULT, "enabled"), "fdc", "enabled", ""), "DEL on the switch: on");
        CHECK(refused(set(def, "dev=pico_mgr", form::ACT_NEXT, "enabled"), "Needed for the menu"), "pico_mgr stays on");
        CHECK(refused(set(def, "dev=sramdisk", form::ACT_NEXT, "enabled"), "Needed for the menu"), "sramdisk stays on");
        CHECK(!set(def, "dev=fdc", form::ACT_SET, "enabled", "x").ok && !set(def, "dev=fdc", form::ACT_NEXT, "image_disk1").ok, "dev= takes its two keys only");
        // switching on is checked against the running devices
        const std::string clash = "[fdc]\r\n[fdc2]\r\nenabled=false\r\n[pico_mgr]\r\n";
        CHECK(refused(set(clash, "dev=fdc2", form::ACT_NEXT, "enabled"), "Port D8 is used by fdc"), "a second fdc on the first one's ports: '%s'", set(clash, "dev=fdc2", form::ACT_NEXT, "enabled").p.msg);
        CHECK(written(set("[fdc]\r\nenabled=false\r\n[fdc2]\r\nenabled=false\r\n", "dev=fdc2", form::ACT_NEXT, "enabled"), "fdc2", "enabled", ""), "no clash with a device that is off");
        CHECK(written(set("[fdc]\r\n[fdc2]\r\nenabled=false\r\nbase_port=0xB8\r\n", "dev=fdc2", form::ACT_NEXT, "enabled"), "fdc2", "enabled", ""), "a second fdc on its own ports");
        // writes count too: fdc2 at DC reads DC-DF (free) but is written at DC-E3
        CHECK(refused(set("[fdc]\r\n[fdc2]\r\nenabled=false\r\nbase_port=0xDC\r\n", "dev=fdc2", form::ACT_NEXT, "enabled"), "Port DC is used by fdc"), "write ports collide");
        // explicit lists are what boot uses
        CHECK(refused(set("[qd]\r\nread_ports=0x50,2,3,4\r\nwrite_ports=1,2,3,4\r\nenabled=false\r\n[pico_mgr]\r\n", "dev=qd", form::ACT_NEXT, "enabled"), "Port 50 is used by pico_mgr"), "a port list collides");
        if (DELUXE) {
            // the shared reset strobe: sramdisk and ramdisk both listen for the read of F8
            CHECK(written(set(def, "dev=ramdisk", form::ACT_NEXT, "enabled"), "ramdisk", "enabled", "true"), "ramdisk next to sramdisk: F8 is shared by design");
            const std::string two = "[sramdisk]\r\n[ramdisk]\r\n[ramdisk2]\r\nenabled=false\r\nbase_port=0xA0\r\n";
            CHECK(refused(set(two, "dev=ramdisk2", form::ACT_NEXT, "enabled"), "Port F8 has two devices"), "a third listener on F8: '%s'", set(two, "dev=ramdisk2", form::ACT_NEXT, "enabled").p.msg);
            CHECK(written(set("[ramdisk]\r\n[ramdisk2]\r\nenabled=false\r\nbase_port=0xA0\r\n", "dev=ramdisk2", form::ACT_NEXT, "enabled"), "ramdisk2", "enabled", ""), "two ramdisks without sramdisk share F8");
            // a device this board does not run holds no port: psg off the list on Frugal only matters there
            CHECK(refused(set("[psg]\r\n[qd]\r\nenabled=false\r\nbase_port=0xF2\r\n", "dev=qd", form::ACT_NEXT, "enabled"), "Port F2 is used by psg"), "psg holds F2 on Deluxe");
            CHECK(refused(set(def, "dev=ctc", form::ACT_SET, "base_port", "0x10"), "Fixed: MZ-800 system ports"), "ctc has no base port");
        } else {
            CHECK(written(set("[psg]\r\n[qd]\r\nenabled=false\r\nbase_port=0xF2\r\n", "dev=qd", form::ACT_NEXT, "enabled"), "qd", "enabled", ""), "psg holds nothing on Frugal");
        }
    }

    // ---- the base port
    {
        CHECK(written(set(def, "dev=fdc", form::ACT_SET, "base_port", "0xb8"), "fdc", "base_port", "0xB8"), "fdc to B8 (written as 0xB8)");
        CHECK(written(set(def, "dev=fdc", form::ACT_SET, "base_port", "184"), "fdc", "base_port", "0xB8"), "decimal is taken");
        CHECK(written(set("[fdc]\r\nbase_port=0xB8\r\n", "dev=fdc", form::ACT_SET, "base_port", "0xD8"), "fdc", "base_port", ""), "back on the default: the key goes");
        CHECK(written(set("[fdc]\r\nbase_port=0xB8\r\n", "dev=fdc", form::ACT_DEFAULT, "base_port"), "fdc", "base_port", ""), "DEL: the default port");
        CHECK(refused(set(def, "dev=fdc", form::ACT_SET, "base_port", "D8"), "Range 0x00-0xFF") && refused(set(def, "dev=fdc", form::ACT_SET, "base_port", "0x100"), "Range 0x00-0xFF"), "not a port");
        CHECK(refused(set(def, "dev=fdc", form::ACT_SET, "base_port", "0xFA"), "Too high: it has 8 ports"), "ports past FF");
        CHECK(written(set("[fdc]\r\n", "dev=fdc", form::ACT_SET, "base_port", "0xF8"), "fdc", "base_port", "0xF8"), "F8-FF is the last place for 8 ports");
        CHECK(refused(set(def, "dev=fdc", form::ACT_SET, "base_port", "0x4E"), "Port 50 is used by pico_mgr"), "fdc onto pico_mgr: '%s'", set(def, "dev=fdc", form::ACT_SET, "base_port", "0x4E").p.msg);
        CHECK(refused(set(def, "dev=pico_mgr", form::ACT_SET, "base_port", "0x45"), "Port 45 is used by pico_rd"), "pico_mgr onto pico_rd");
        CHECK(written(set(def, "dev=pico_mgr", form::ACT_SET, "base_port", "0x40"), "pico_mgr", "base_port", "0x40"), "pico_mgr to 0x40 (the Unicard recipe)");
        CHECK(refused(set(def, "dev=sramdisk", form::ACT_SET, "base_port", "0xA0"), "The ROM boots it only at F8"), "sramdisk stays at F8");
        CHECK(written(set("[sramdisk]\r\nbase_port=0xA0\r\n", "dev=sramdisk", form::ACT_DEFAULT, "base_port"), "sramdisk", "base_port", ""), "sramdisk back to F8");
        // DEL onto a taken default is refused as well
        CHECK(refused(set("[fdc]\r\nbase_port=0xB8\r\n[fdc2]\r\n", "dev=fdc", form::ACT_DEFAULT, "base_port"), "Port D8 is used by fdc2"), "the default port is taken");
        // a switched-off device may be moved anywhere: it is said, not refused
        const std::string off = "[fdc]\r\n[fdc2]\r\nenabled=false\r\nbase_port=0xB8\r\n";
        CHECK(written(set(off, "dev=fdc2", form::ACT_SET, "base_port", "0xDA"), "fdc2", "base_port", "0xDA", "Set, but fdc uses DA"), "moving a device that is off: '%s'", set(off, "dev=fdc2", form::ACT_SET, "base_port", "0xDA").p.msg);
        CHECK(refused(set("[fdc]\r\n[fdc2]\r\nread_ports=1,2,3,4\r\nwrite_ports=1,2,3,4,5,6,7,8\r\n", "dev=fdc2", form::ACT_SET, "base_port", "0xB8"), "Port lists: see All settings"), "port lists lock the base port");
        if (DELUXE) {
            // ramdisk keeps its strobe on F8 wherever it goes; its other ports must be free
            CHECK(written(set("[sramdisk]\r\n[ramdisk]\r\n", "dev=ramdisk", form::ACT_SET, "base_port", "0xA0"), "ramdisk", "base_port", "0xA0"), "ramdisk moved");
            CHECK(refused(set("[sramdisk]\r\n[ramdisk]\r\n", "dev=ramdisk", form::ACT_SET, "base_port", "0xF7"), "Port F8 is used by sramdisk"), "ramdisk written at F8: '%s'", set("[sramdisk]\r\n[ramdisk]\r\n", "dev=ramdisk", form::ACT_SET, "base_port", "0xF7").p.msg);
            CHECK(refused(set("[ctc]\r\n[ramdisk]\r\n", "dev=ramdisk", form::ACT_SET, "base_port", "0xE1"), "Port E1 is used by ctc"), "ramdisk onto the bank ports ctc listens on");
            const Page r = page("[ramdisk]\r\nbase_port=0xA0\r\n", "dev=ramdisk");
            CHECK(r.rows.size() == 3 && !strcmp(r.rows[1].line1, "Ports A0-A2 F8"), "ramdisk ports '%s'", r.rows.size() == 3 ? r.rows[1].line1 : "");
        }
    }

    // ---- "All settings" takes the same changes and says what the Devices page refuses
    {
        const std::string ini = "[fdc]\r\n[fdc2]\r\nenabled=false\r\n[qd]\r\n[pico_mgr]\r\n";
        CHECK(written(set(ini, "=fdc2", form::ACT_NEXT, "enabled"), "fdc2", "enabled", "", "Set, but fdc uses D8"), "All settings: switched on with a warning: '%s'", set(ini, "=fdc2", form::ACT_NEXT, "enabled").p.msg);
        CHECK(written(set(ini, "=qd", form::ACT_SET, "base_port", "0x50"), "qd", "base_port", "0x50", "Set, but pico_mgr uses 50"), "All settings: moved with a warning: '%s'", set(ini, "=qd", form::ACT_SET, "base_port", "0x50").p.msg);
        CHECK(written(set(ini, "=qd", form::ACT_SET, "base_port", "0x60"), "qd", "base_port", "0x60"), "All settings: a free port, no warning");
        CHECK(written(set(ini, "=fdc2", form::ACT_SET, "base_port", "0x50"), "fdc2", "base_port", "0x50"), "All settings: a device that is off, no warning");
        CHECK(written(set(ini, "=qd", form::ACT_NEXT, "enabled"), "qd", "enabled", "false"), "All settings: switching off");
        CHECK(written(set(ini, "=fdc", form::ACT_NEXT, "write_protected"), "fdc", "write_protected", "true"), "All settings: other keys as before");
    }

    // ---- the WiFi page's advanced rows
    {
        const Page n = page(def, "net");
        CHECK(n.ok == WIFI, "net: a Pico W page");
        if (WIFI) {
            if (verbose) show(n, "net");
            CHECK(n.rows.size() == 2 && (n.h.flags & form::PF_LIST) && !strcmp(n.h.title, "NET games relay (advanced):"), "net: two rows (%zu)", n.rows.size());
            if (n.rows.size() == 2) {
                CHECK(!strcmp(n.rows[0].text, "Relay host  api.mzpico.com") && n.rows[0].widget == form::W_TEXT && (n.rows[0].flags & form::F_DIM) && !strcmp(n.rows[0].sec, "cloud")
                      && !strcmp(n.rows[0].key, "net_relay") && !strcmp(n.rows[0].edit, "api.mzpico.com"), "net host '%s'", n.rows[0].text);
                CHECK(!strcmp(n.rows[1].text, "Relay port  80") && n.rows[1].widget == form::W_NUMBER && !strcmp(n.rows[1].key, "net_port"), "net port '%s'", n.rows[1].text);
            }
            const Page s = page("[cloud]\r\nnet_relay=relay.example.org\r\nnet_port=8080\r\n", "net");
            CHECK(s.rows.size() == 2 && !strcmp(s.rows[0].text, "Relay host  relay.example.or") && (s.rows[0].flags & form::F_SET) && !strcmp(s.rows[0].line1, "= relay.example.org")
                  && !strcmp(s.rows[1].text, "Relay port  8080"), "net: set values");
            CHECK(written(set(def, "net", form::ACT_SET, "net_relay", "my.host"), "cloud", "net_relay", "my.host"), "net: the host is written to [cloud]");
            CHECK(written(set(def, "net", form::ACT_SET, "net_port", "8080"), "cloud", "net_port", "8080"), "net: the port");
            CHECK(refused(set(def, "net", form::ACT_SET, "net_port", "70000"), "Range 1-65535"), "net: port range");
            CHECK(written(set("[cloud]\r\nnet_port=8080\r\n", "net", form::ACT_DEFAULT, "net_port"), "cloud", "net_port", ""), "net: DEL, the default");
            CHECK(!set(def, "net", form::ACT_SET, "wifi_ssid", "x").ok && !set(def, "net", form::ACT_PROBE, "other").ok, "net: its two keys only");
        } else {
            CHECK(!set(def, "net", form::ACT_SET, "net_port", "8080").ok, "net: no SET without WiFi");
        }
    }

    // ---- Drives (issue #28), default ini: the same on every board. No device
    // runs in this test, so the rows are the ini's and a change is only planned
    // (the running drives: sim.cpp, section 12k)
    {
        const Page d = page(def, "Drives");
        if (verbose) show(d, "Drives (default ini)");
        CHECK(d.ok && (d.h.flags & form::PF_LIST) && d.rows.size() == 5, "Drives: %zu rows", d.rows.size());
        std::string keys;
        for (const auto& f : d.rows) keys += std::string(f.key) + " ";
        CHECK(keys == "drv=1fdc drv=2fdc drv=3fdc drv=4fdc drv=0qd ", "Drives links '%s'", keys.c_str());
        if (d.rows.size() == 5) {
            CHECK(!strcmp(d.rows[0].text, "Floppy 1   empty") && (d.rows[0].flags & form::F_DIM) && d.rows[0].widget == form::W_LINK, "Drives row 1 '%s'", d.rows[0].text);
            CHECK(!strcmp(d.rows[4].text, "Quick Disk empty") && !strcmp(d.rows[4].line2, "Not running: after a restart"), "Drives QD row '%s'", d.rows[4].text);
        }
        const Page f = page(def, "drv=1fdc"), q = page(def, "drv=0qd");
        if (verbose) { show(f, "drv=1fdc"); show(q, "drv=0qd"); }
        CHECK(f.ok && f.rows.size() == 3 && f.rows[0].widget == form::W_FILE && f.rows[0].aux[0] == 1 && f.rows[1].widget == form::W_CHOICE && f.rows[2].widget == form::W_TOGGLE, "drv=1fdc rows");
        CHECK(q.ok && q.rows.size() == 2 && q.rows[0].widget == form::W_FILE && q.rows[0].aux[0] == 2 && q.rows[1].widget == form::W_TOGGLE, "drv=0qd rows");
        CHECK(written(set(def, "drv=1fdc", form::ACT_SET, "image_disk1", "sd:/a.dsk"), "fdc", "image_disk1", "sd:/a.dsk"), "Drives: an image is planned");
        CHECK(written(set(def, "drv=3fdc", form::ACT_NEXT, "fs_disk3"), "fdc", "fs_disk3", "basic"), "Drives: the folder format");
        CHECK(written(set(def, "drv=0qd", form::ACT_NEXT, "write_protected"), "qd", "write_protected", "true"), "Drives: the QD's protection");
        CHECK(!page(def, "drv=1ramdisk").ok && !page(def, "drv=").ok, "drv=: drives only");
        for (const auto& r : d.rows) CHECK(strlen(r.text) <= 28 && strlen(r.line1) <= 28 && strlen(r.line2) <= 28, "Drives row fits '%s'", r.text);
    }

    // ---- Menu (issue #29), default ini: the same on every board
    {
        const Page m = page(def, "Menu");
        if (verbose) show(m, "Menu (default ini)");
        CHECK(m.ok && m.rows.size() == 4 && !strcmp(m.h.title, "Key and name          Starts"), "Menu: 2 entries, add, power-on (%zu)", m.rows.size());
        if (m.rows.size() == 4) {
            CHECK(!strcmp(m.rows[0].text, "B Basic               @basic") && !strcmp(m.rows[1].text, "E Explorer         @explorer") && !strcmp(m.rows[0].key, "menu=key_b"), "Menu entries '%s' '%s'", m.rows[0].text, m.rows[1].text);
            CHECK(!strcmp(m.rows[2].text, " Add an entry...    2 of 13") && m.rows[2].widget == form::W_FILE && m.rows[2].aux[0] == 4, "Menu add row '%s'", m.rows[2].text);
            CHECK(!strcmp(m.rows[3].text, "At power-on  Boot menu") && m.rows[3].aux[0] == 3 && !strcmp(m.rows[3].sec, "sramdisk") && !(m.rows[3].flags & form::F_LOCK), "Menu power-on row '%s'", m.rows[3].text);
        }
        const Page e = page(def, "menu=key_e");
        if (verbose) show(e, "menu=key_e");
        CHECK(e.ok && e.rows.size() == 5 && !strcmp(e.rows[0].text, "Key     E") && !strcmp(e.rows[1].text, "Name    Explorer") && !strcmp(e.rows[2].text, "Starts  @explorer"), "menu=key_e rows");
        CHECK(e.ok && e.rows.size() == 5 && !strcmp(e.h.title, "Menu entry E        2nd of 2") && e.rows[3].widget == form::W_CHOICE && !strcmp(e.rows[3].key, "Move up") && !(e.rows[3].flags & form::F_LOCK) && !strcmp(e.rows[3].line1, "Goes above: Basic")
              && !strcmp(e.rows[4].key, "Move down") && (e.rows[4].flags & form::F_LOCK) && !strcmp(e.rows[4].edit, "It is the last already"), "menu=key_e: the order rows '%s'", e.h.title);
        Res r = set(def, "Menu", form::ACT_SET, "+", "sd:/games/game.mzf");
        CHECK(written(r, "menu", "key_g", "game|sd:/games/game.mzf", "Added on key G") && !strcmp(r.p.name, "menu=key_g") && r.p.row == 2, "Menu add: '%s' %s=%s", r.p.msg, r.p.wkey.c_str(), r.p.wval.c_str());
        r = set(def, "menu=key_b", form::ACT_SET, "Key", "x");
        CHECK(r.ok && !r.p.code && !r.p.write && r.p.move == 2 && r.p.wsec == "menu" && r.p.wkey == "key_b" && r.p.wval == "key_x" && !strcmp(r.p.msg, "Set: it is on key X now"), "Menu key change: its line is renamed in place");
        r = set(def, "menu=key_e", form::ACT_NEXT, "Move up", "");
        CHECK(r.ok && !r.p.code && !r.p.write && r.p.move == 1 && r.p.wsec == "menu" && r.p.wkey == "key_e" && r.p.wval == "key_b" && !strcmp(r.p.msg, "Now 1st of 2") && r.p.row == 3, "Menu move up: a swap with the entry above ('%s')", r.p.msg);
        r = set(def, "menu=key_e", form::ACT_NEXT, "Move down", "");
        CHECK(r.ok && r.p.code == 1 && !r.p.move && !strcmp(r.p.msg, "It is the last already"), "Menu move down at the end: refused ('%s')", r.p.msg);
        CHECK(written(set(def, "Menu", form::ACT_SET, "power", "flash:/boot.mzf"), "sramdisk", "image", "flash:/boot.mzf", "No boot menu after restart!"), "Menu power-on: [sramdisk] image");
    }

    // ---- the stars: which page of the list a change belongs to (setup_changes.cpp)
    {
        uint8_t list[16 * form::PAGE_SIZE];
        const unsigned n = form::pages(list, 16);
        const auto label = [&](unsigned i) { return std::string((const char*)list + i * form::PAGE_SIZE + 1); };
        std::string all;
        for (unsigned i = 0; i < n; i++) all += label(i) + " ";
        const bool deluxe = all.find("Sound ") != std::string::npos, w = all.find("WiFi ") != std::string::npos;
        CHECK(all == std::string("Card ") + (w ? "WiFi " : "") + (deluxe ? "Sound " : "") + "Drives RAMdisk Clock Menu Config Devices " + (w ? "Receive " : "") + "Update Exit ", "the page list: '%s'", all.c_str());
        CHECK(n <= form::MAX_PAGES && list[(n - 1) * form::PAGE_SIZE] == form::K_EXIT, "Exit is the last of %u pages", n);
        const auto stars = [&](const std::string& ini, const std::string& file) {
            const uint16_t m = form::changed_pages(ini.c_str(), file.c_str());
            std::string s;
            for (unsigned i = 0; i < 16; i++) if (m & (1u << i)) s += (s.empty() ? "" : " ") + (i < n ? label(i) : "?");
            return s;
        };
        const std::string WIFI = w ? "WiFi" : "Devices", SOUND = deluxe ? "Sound" : "Devices";
        const std::string base = "[menu]\r\nkey_b=Basic|@basic\r\nkey_e=Explorer|@explorer\r\n[sramdisk]\r\n[pico_rd]\r\nimage=flash:/a.img\r\nsize=65536\r\n[pico_mgr]\r\n[fdc]\r\nimage_disk1=sd:/a.dsk\r\n[qd]\r\n[psg]\r\nvolume=30\r\n[ctc]\r\n[clock]\r\n[cloud]\r\nwifi_ssid=Home\r\n[ramdisk]\r\n[fdc2]\r\n[sramdisk2]\r\n[pico_rd2]\r\n[explorer]\r\nx=1\r\n";
        // a line put behind a section's header
        const auto with = [&](const std::string& sec, const std::string& line) {
            std::string s = base;
            const std::string h = "[" + sec + "]\r\n";
            return s.insert(s.find(h) + h.size(), line + "\r\n");
        };
        CHECK(stars(base, base) == "" && stars(with("fdc", ""), base) == "" && stars(with("fdc", "; note"), base) == "", "no change, no star");
        const struct { const char *sec, *line; std::string page; } K[] = {
            {"cloud", "wifi_password_enc=v1:x", WIFI}, {"cloud", "wifi_password=x", WIFI}, {"cloud", "net_relay=x", WIFI}, {"cloud", "net_port=81", WIFI}, {"cloud", "other=1", WIFI},
            {"psg", "tone0_pan=1", SOUND}, {"psg", "noise_pan=1", SOUND}, {"ctc", "volume=1", SOUND}, {"ctc", "pan=1", SOUND},
            {"fdc", "image_disk4=sd:/x.dsk", "Drives"}, {"fdc", "fs_disk1=cpm", "Drives"}, {"fdc", "write_protected2=true", "Drives"}, {"fdc2", "image_disk1=sd:/x.dsk", "Drives"},
            {"qd", "image=sd:/x.mzq", "Drives"}, {"qd", "write_protected=true", "Drives"}, {"fdc", "write_protected=true", "Devices"},
            {"pico_rd", "enabled=false", "RAMdisk"}, {"pico_rd", "read_only=true", "RAMdisk"}, {"pico_rd", "mode=cow", "RAMdisk"}, {"ramdisk", "cow_pool=9", "RAMdisk"}, {"ramdisk", "learn=false", "RAMdisk"},
            {"ramdisk", "image=sd:/x", "RAMdisk"}, {"ramdisk", "base_port=0xB0", "Devices"}, {"ramdisk", "learn_cap=9", "Devices"}, {"pico_rd2", "enabled=false", "Devices"}, {"pico_rd2", "image=sd:/x", "Devices"},
            {"clock", "timezone=UTC0", "Clock"}, {"clock", "ntp_server=off", "Clock"}, {"menu", "key_1=x|@basic", "Menu"}, {"sramdisk", "image=@explorer", "Menu"}, {"sramdisk2", "image=@explorer", "Devices"},
            {"sramdisk", "in_ram=true", "Devices"}, {"sramdisk", "allow_boot=false", "Devices"}, {"sramdisk", "read_only=no", "Devices"}, {"sramdisk", "size=9", "Devices"},
            {"qd", "enabled=false", "Devices"}, {"psg", "enabled=false", "Devices"}, {"fdc2", "base_port=0xB8", "Devices"},
            {"fdc", "read_ports=1", "Devices"}, {"fdc", "typo=1", "Devices"}, {"explorer", "y=1", "Devices"},
        };
        for (const auto& k : K) {
            CHECK(stars(with(k.sec, k.line), base) == k.page, "[%s] %s: '%s', expected '%s'", k.sec, k.line, stars(with(k.sec, k.line), base).c_str(), k.page.c_str());
            CHECK(stars(base, with(k.sec, k.line)) == k.page, "[%s] %s removed", k.sec, k.line);
        }
        // sections: the line is the device's switch
        CHECK(stars(base + "[psg2]\r\n", base) == "Devices" && stars(base + "[ramdisk]\r\n", base) == "RAMdisk" && stars(base + "[foo]\r\n", base) == "Devices", "a section added");
        CHECK(stars(base, base + "[psg2]\r\nvolume=5\r\n") == (deluxe ? "Sound Devices" : "Devices"), "a section removed: '%s'", stars(base, base + "[psg2]\r\nvolume=5\r\n").c_str());
        CHECK(stars("[fdc]\r\n[qd]\r\n", "[qd]\r\n[fdc]\r\n") == "Devices" && stars("[fdc]\r\n[ramdisk]\r\n", "[ramdisk]\r\n[fdc]\r\n") == "Devices" && stars("[clock]\r\n[fdc]\r\n", "[fdc]\r\n[clock]\r\n") == "", "the order the devices start in");
        // the menu's order counts, the order of other keys does not
        CHECK(stars("[menu]\r\nkey_a=1\r\nkey_b=2\r\n", "[menu]\r\nkey_b=2\r\nkey_a=1\r\n") == "Menu", "a menu entry moved");
        CHECK(stars("[fdc]\r\nimage_disk1=a\r\nenabled=no\r\n", "[fdc]\r\nenabled=no\r\nimage_disk1=a\r\n") == "", "a key set again at the end of its section");
        CHECK(stars("[fdc]\r\nimage_disk1=a\r\nimage_disk2=b\r\n", "[fdc]\r\nimage_disk1=b\r\nimage_disk2=a\r\n") == "Drives", "two values traded");
        // a default spelled out, or a value in another spelling, is no change
        for (const char* k : {"qd|enabled=true", "qd|enabled=Yes", "qd|enabled=off", "sramdisk|image=@menu", "sramdisk|read_only=1", "ctc|volume=20", "psg|tone1_pan=0x50", "fdc|base_port=0xd8", "ramdisk|base_port=0xE9", "fdc|fs_disk1=auto", "fdc|image_disk2=", "cloud|net_port=80", "clock|timezone=CET-1CEST,M3.5.0,M10.5.0/3"}) {
            const char* bar = strchr(k, '|');
            const std::string sec(k, bar - k);
            CHECK(stars(with(sec, bar + 1), base) == "", "%s says what holds anyway: '%s'", k, stars(with(sec, bar + 1), base).c_str());
        }
        CHECK(stars("[fdc]\r\nwrite_protected=true\r\nwrite_protected1=false\r\n", "[fdc]\r\nwrite_protected=true\r\n") == "Drives", "no default without a fixed one");
        CHECK(stars("[pico_rd]\r\nimage=flash:/a.img\r\nsize=65536\r\n", "[pico_rd]\r\nimage=flash:/a.img\r\n") == "RAMdisk", "a disk's size is not its default when the image has another");
        CHECK(stars("[fdc]\r\nenabled=no\r\n", "[fdc]\r\nenabled=False\r\n") == "" && stars("[cloud]\r\nwifi_ssid=\"ab\"\r\n", "[cloud]\r\nwifi_ssid = ab ; x\r\n") == "", "spelling");
        // an empty number is read as 0, not as the default; elsewhere empty is the default
        CHECK(stars("[psg]\r\nvolume=\r\n", "[psg]\r\n") == SOUND && stars("[psg]\r\nvolume=\r\n", "[psg]\r\nvolume=0\r\n") == "" && stars("[cloud]\r\nnet_port=\r\n", "[cloud]\r\n") == WIFI, "an empty number");
        CHECK(stars("[cloud]\r\nnet_relay=\r\n", "[cloud]\r\n") == "" && stars("[fdc]\r\nbase_port=\r\nenabled=\r\nfs_disk1=\r\n[sramdisk]\r\nimage=\r\n[clock]\r\ntimezone=\r\n", "[fdc]\r\n[sramdisk]\r\n[clock]\r\n") == "", "other empty values");
        // a key that is there twice: the last value, as iniparser reads it
        CHECK(stars("[psg]\r\nvolume=35\r\n", "[psg]\r\nvolume=35\r\nvolume=20\r\n") == SOUND, "35 is not 35 then 20");
        CHECK(stars("[psg]\r\nvolume=20\r\n", "[psg]\r\nvolume=35\r\nVOLUME=20\r\n") == "" && stars("[qd]\r\nimage=b\r\n", "[qd]\r\nimage=a\r\n[psg]\r\n[qd]\r\nimage=b\r\n") == "Devices", "the last value alone is the same");
        CHECK(stars("[menu]\r\nkey_a=2\r\nkey_b=1\r\n", "[menu]\r\nkey_a=1\r\nkey_b=1\r\nkey_a=2\r\n") == "" && stars("[menu]\r\nkey_b=1\r\nkey_a=2\r\n", "[menu]\r\nkey_a=1\r\nkey_b=1\r\nkey_a=2\r\n") == "Menu", "in [menu] in the first one's place");
        CHECK(form::changed_pages("", nullptr) != 0, "a file that cannot be read: unsaved");
    }
    // the last row of Devices opens the every-key editor
    {
        const Page d = page(def, "Devices");
        const form::Field& r = d.rows.back();
        CHECK(!strcmp(r.text, "All settings (expert)...") && r.widget == form::W_LINK && !strcmp(r.key, "ini") && !(r.flags & form::F_SET), "Devices: '%s'", r.text);
        const Page i = page(def, "ini");
        CHECK(i.ok && i.rows.size() > 5 && i.rows.back().widget == form::W_ADD, "its page");
        std::string many;
        for (int k = 0; k < 40; k++) many += "[qd" + std::to_string(k) + "x]\r\n[psg" + std::to_string(k) + "]\r\n";
        const Page m = page(many, "Devices");
        CHECK(m.rows.size() == form::MAX_ROWS && !strcmp(m.rows.back().key, "ini"), "still there after many devices (%zu)", m.rows.size());
    }

    printf("forms [%s]: %d checks, %d failures\n", FORMS_BOARD, checks, fails);
    return fails ? 1 : 0;
}
