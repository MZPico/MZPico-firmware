// The Settings "Drives" page: see setup_page_drives.hpp. Like setup_form.cpp
// it works on the ini text, so the host harnesses run it unchanged; the
// running devices are behind `live`.
#include "setup_page_drives.hpp"
#include "setup_picker.hpp"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <vector>

namespace drives {

using namespace form;

const Live* live = nullptr;

static constexpr unsigned PAGE_W = 28;        // the page panel, in characters
static constexpr unsigned LABEL_W = 11;       // "Quick Disk" and a gap
static constexpr unsigned NAME_W = 12;        // an 8.3 name
static constexpr unsigned SUB_W = 14;         // "Write protect" and a gap
static const char PAGE[] = "Drives";          // the page's name is its label in the page list
static const char SUB[] = "drv=";             // + drive digit + section: one drive
static const char RESTART[] = "Saved: restart on Config";

// -------------------- the [fdc*] and [qd*] sections of the ini --------------------

struct KV { std::string k, v; };
struct Sec {
    std::string name;
    bool qd;                    // a Quick Disk (else a floppy controller)
    bool off;                   // enabled=false
    std::vector<KV> kv;         // the last definition of each key, as iniparser keeps
    const std::string* get(const char* key) const {
        for (const KV& e : kv) if (!strcasecmp(e.k.c_str(), key)) return &e.v;
        return nullptr;
    }
};

static void scan(const char* ini, std::vector<Sec>& out) {
    std::string a, v;
    int at = -1;
    if (!ini) return;
    for (const char* p = ini; *p; ) {
        const char* nl = strchr(p, '\n');
        const char* e = nl ? nl : p + strlen(p);
        const int t = ini_line(p, e, a, v);
        if (t == 1) {
            at = -1;
            const std::string type = section_type(a);
            if (type == "fdc" || type == "qd") {
                for (size_t i = 0; i < out.size(); i++)
                    if (!strcasecmp(out[i].name.c_str(), a.c_str())) { at = (int)i; break; }   // a repeated section
                if (at < 0) { out.push_back({a, type == "qd", false, {}}); at = (int)out.size() - 1; }
            }
        } else if (t == 2 && at >= 0) {
            Sec& s = out[at];
            if (!strcasecmp(a.c_str(), "enabled")) {
                // as iniparser_getboolean(..., true) reads it at boot
                const char c0 = v.empty() ? 0 : v[0];
                s.off = c0 == 'n' || c0 == 'N' || c0 == '0' || c0 == 'f' || c0 == 'F';
            }
            size_t i = 0;
            for (; i < s.kv.size(); i++) if (!strcasecmp(s.kv[i].k.c_str(), a.c_str())) break;
            if (i < s.kv.size()) s.kv[i].v = v; else s.kv.push_back({a, v});
        }
        if (!nl) break;
        p = nl + 1;
    }
}

// iniparser_getboolean: only the first character counts
static bool bool_of(const std::string* v, bool dflt) {
    const char c = v && !v->empty() ? (*v)[0] : 0;
    if (c == 'y' || c == 'Y' || c == '1' || c == 't' || c == 'T') return true;
    if (c == 'n' || c == 'N' || c == '0' || c == 'f' || c == 'F') return false;
    return dflt;
}

// -------------------- one drive --------------------

struct Drive {
    const Sec* sec = nullptr;
    unsigned n = 0;             // 1-4 a floppy drive, 0 the Quick Disk
    char label[12];             // "Floppy 1", "Quick Disk", "fdc2 #1"
    char k_image[16], k_fs[16], k_wp[20];
    std::string image;          // the ini's
    bool image_set = false, cut = false;
    uint8_t fs_cfg = 0;         // 0 auto, 1 basic, 2 cpm
    bool fs_set = false;
    bool wp = false, wp_set = false, wp_all = false;
    bool running = false;       // the device runs: st is what it holds
    State st;
    std::string shown;          // what the row shows: the drive's content, else the ini's
    bool shown_dir = false;
    bool differs = false;       // the running drive holds something else than the ini says
};

// The drive a call works on, and the other drive taken() compares it with:
// static (one context, core 1) - a Drive is ~200 bytes, and the mount that
// follows a SET runs deep below these functions on a 2 KB stack
static Drive g_drive, g_other;

// A path without the slashes a directory may end with ("sd:/" stays)
static std::string norm(std::string p) {
    while (p.size() > 1 && p.back() == '/' && p[p.size() - 2] != ':') p.pop_back();
    return p;
}

static bool same_path(const std::string& a, const std::string& b) {
    return !strcasecmp(norm(a).c_str(), norm(b).c_str());       // FAT names: no case
}

static void describe(const Sec& s, unsigned n, Drive& d) {
    // in place: `d = Drive()` would build a second Drive on the stack
    d.sec = &s;
    d.n = n;
    d.image.clear();
    d.image_set = d.cut = d.fs_set = d.wp = d.wp_set = d.wp_all = d.running = d.shown_dir = d.differs = false;
    d.fs_cfg = 0;
    d.shown.clear();
    if (s.qd) {
        if (!strcasecmp(s.name.c_str(), "qd")) strcpy(d.label, "Quick Disk");
        else snprintf(d.label, sizeof(d.label), "%.10s", s.name.c_str());
        strcpy(d.k_image, "image");
        d.k_fs[0] = 0;
        strcpy(d.k_wp, "write_protected");
    } else {
        if (!strcasecmp(s.name.c_str(), "fdc")) snprintf(d.label, sizeof(d.label), "Floppy %u", n);
        else snprintf(d.label, sizeof(d.label), "%.7s #%u", s.name.c_str(), n);
        snprintf(d.k_image, sizeof(d.k_image), "image_disk%u", n);
        snprintf(d.k_fs, sizeof(d.k_fs), "fs_disk%u", n);
        snprintf(d.k_wp, sizeof(d.k_wp), "write_protected%u", n);
    }
    if (const std::string* v = s.get(d.k_image)) {
        d.image = *v;
        d.image_set = !v->empty();
        d.cut = v->size() > pick::PATH_LEN;       // too long for the editor
    }
    if (!s.qd) {
        if (const std::string* v = s.get(d.k_fs)) {
            // as FDCDevice::readConfig reads it
            const char c0 = v->empty() ? 0 : (*v)[0];
            d.fs_cfg = (c0 == 'b' || c0 == 'B') ? 1 : (c0 == 'c' || c0 == 'C') ? 2 : 0;
            d.fs_set = true;
        }
        d.wp_all = bool_of(s.get("write_protected"), false);
    }
    const std::string* w = s.get(d.k_wp);
    d.wp_set = w != nullptr;
    d.wp = bool_of(w, d.wp_all);
    d.running = !s.off && live && live->state(s.name.c_str(), s.qd, s.qd ? 0 : n - 1, d.st);
    if (d.running) {
        d.shown = d.st.mounted ? d.st.image : "";
        d.shown_dir = d.st.mounted && d.st.dir;
        d.differs = !same_path(d.shown, d.image);
    } else {
        d.shown = d.image;
        d.shown_dir = !d.image.empty() && d.image.back() == '/';
    }
}

// "x.dsk" of "sd:/games/x.dsk", "games/" of a folder, "sd:/" of a volume
static std::string name_of(const std::string& path, bool dir) {
    const std::string p = norm(path);
    const size_t s = p.rfind('/');
    std::string n = (s == std::string::npos || s + 1 == p.size()) ? p : p.substr(s + 1);
    if (dir && !n.empty() && n.back() != '/') n += '/';
    return n;
}

static void put(char* d, const char* s, size_t n) {   // d holds n + 1
    strncpy(d, s, n);
    d[n] = 0;
}

static void two_col(char* o, const char* a, unsigned w, const char* t) {
    unsigned i = 0;
    while (*a && i + 1 < w) o[i++] = *a++;
    while (i < w) o[i++] = ' ';
    strncpy(o + w, t, PAGE_W - w);
    o[PAGE_W] = 0;
}

// The whole path for the line under the list; a long one keeps its end
static void path_line(const Drive& d, char* o) {      // o[29]
    if (d.shown.empty()) { strcpy(o, "Nothing in the drive"); return; }
    if (d.shown.size() <= 26) snprintf(o, 29, "= %s", d.shown.c_str());
    else snprintf(o, 29, "= ..%s", d.shown.c_str() + d.shown.size() - 24);
}

// Something the user should know about the drive before the usual hint
static bool note_line(const Drive& d, char* o) {      // o[29]
    if (!d.running) { strcpy(o, "Not running: after a restart"); return true; }
    if (d.differs) {
        if (d.image.empty()) strcpy(o, "Until reset. ini: empty");
        // the configured disk is not in the drive: it did not mount (no
        // file, no RAM for a folder) or the explorer took it out - a reset
        // does not end that state, it tries the disk again
        else if (d.shown.empty()) snprintf(o, 29, "Reset tries: %.15s", name_of(d.image, false).c_str());
        else snprintf(o, 29, "Until reset. ini: %.10s", name_of(d.image, false).c_str());
        return true;
    }
    return false;
}

static Field g_field;       // the row being composed (one context: core 1)

static Field& blank(uint8_t widget) {
    memset(&g_field, 0, sizeof(g_field));
    g_field.widget = widget;
    return g_field;
}

// -------------------- "Drives": a row per drive --------------------

// "Floppy drives: off" - the way to the device's switch on the Devices page
static void off_row(const char* sec, bool qd, Sink sink, void* user) {
    const size_t tl = qd ? 2 : 3;
    char name[24];
    snprintf(name, sizeof(name), "%s%s%.4s", qd ? "Quick Disk" : "Floppy drives", sec[tl] ? " " : "", sec + tl);
    Field& f = blank(W_LINK);
    snprintf(f.text, sizeof(f.text), "%s: off", name);
    f.flags = F_DIM;
    put(f.sec, sec, 31);
    snprintf(f.key, sizeof(f.key), "dev=%.27s", sec);
    strcpy(f.line1, "Switched off or not set up");
    strcpy(f.line2, "CR: its switch (Devices)");
    sink(f, user);
}

static void drive_row(const Sec& s, unsigned n, Sink sink, void* user) {
    Drive& d = g_drive;
    describe(s, n, d);
    char val[24];
    if (d.shown.empty()) strcpy(val, "empty");
    else {
        const std::string nm = name_of(d.shown, d.shown_dir);
        if (d.wp || (d.running && d.st.read_only)) snprintf(val, sizeof(val), "%-*.*s prot", (int)NAME_W, (int)NAME_W, nm.c_str());
        else snprintf(val, sizeof(val), "%.17s", nm.c_str());
    }
    Field& f = blank(W_LINK);
    two_col(f.text, d.label, LABEL_W, val);
    if (d.shown.empty()) f.flags = F_DIM;
    put(f.sec, s.name.c_str(), 31);
    snprintf(f.key, sizeof(f.key), "%s%u%.26s", SUB, n, s.name.c_str());
    path_line(d, f.line1);
    if (!note_line(d, f.line2)) strcpy(f.line2, s.qd ? "CR: disk, write protect" : "CR: disk, format, protect");
    sink(f, user);
}

static void build_drives(const Ctx& c, Header& h, Sink sink, void* user) {
    h.flags = PF_LIST;
    strcpy(h.title, "Drive      Disk or folder");
    if (!sink) return;
    std::vector<Sec> secs;
    scan(c.ini, secs);
    // the floppy controllers, then the Quick Disks, each in the file's order
    for (int qd = 0; qd < 2; qd++) {
        bool any = false;
        for (const Sec& s : secs) {
            if (s.qd != (qd == 1)) continue;
            any = true;
            if (s.off) { off_row(s.name.c_str(), s.qd, sink, user); continue; }
            if (s.qd) drive_row(s, 0, sink, user);
            else for (unsigned n = 1; n <= 4; n++) drive_row(s, n, sink, user);
        }
        if (!any) off_row(qd ? "qd" : "fdc", qd == 1, sink, user);    // no section: off for the user
    }
}

// -------------------- "drv=<n><section>": one drive --------------------

// The drive a page names; nullptr: not a drive of a controller that is on
static const Sec* drive_of(const std::vector<Sec>& secs, const char* page, unsigned& n) {
    if (strncmp(page, SUB, 4) || page[4] < '0' || page[4] > '4' || !page[5]) return nullptr;
    n = (unsigned)(page[4] - '0');
    for (const Sec& s : secs)
        if (!strcasecmp(s.name.c_str(), page + 5)) return (s.off || s.qd != (n == 0)) ? nullptr : &s;
    return nullptr;
}

static const char* fs_name(uint8_t fs) { return fs == 1 ? "BASIC" : fs == 2 ? "CP/M" : "auto"; }

static bool build_drive(const Ctx& c, const char* page, Header& h, Sink sink, void* user) {
    std::vector<Sec> secs;
    scan(c.ini, secs);
    unsigned n;
    const Sec* s = drive_of(secs, page, n);
    if (!s) return false;
    Drive& d = g_drive;
    describe(*s, n, d);
    h.flags = PF_LIST;
    snprintf(h.title, sizeof(h.title), "%s [%.12s]", s->qd ? "Quick Disk" : d.label, s->name.c_str());
    if (!sink) return true;
    const uint8_t live_flag = d.running ? F_LIVE : 0;
    char note[29];
    const bool noted = note_line(d, note);

    Field* f = &blank(W_FILE);
    two_col(f->text, "Disk", SUB_W, d.shown.empty() ? "empty" : name_of(d.shown, d.shown_dir).c_str());
    f->flags = F_EMPTY | live_flag | ((d.image_set || !d.shown.empty()) ? F_SET : F_DIM) | (d.cut ? F_LOCK : 0);
    f->aux[0] = s->qd ? pick::A_MZQ_DIR : pick::A_DSK_DIR;
    put(f->sec, s->name.c_str(), 31);
    strcpy(f->key, d.k_image);
    // the picker starts at this value and reports only a different one: when
    // the drive holds something else than the ini, any pick is a change
    put(f->edit, d.cut ? "Too long: edit it on a PC" : d.differs ? "" : d.image.c_str(), 63);
    path_line(d, f->line1);
    strcpy(f->line2, noted ? note : "CR: pick it   DEL: empty");
    sink(*f, user);

    if (!s->qd) {
        char val[16];
        if (d.fs_cfg == 0 && d.running && d.st.dir && d.st.fs) snprintf(val, sizeof(val), "auto: %s", fs_name(d.st.fs));
        else strcpy(val, fs_name(d.fs_cfg));
        f = &blank(W_CHOICE);
        two_col(f->text, "Folder format", SUB_W, val);
        f->flags = live_flag | (d.fs_set ? F_SET : F_DIM);
        put(f->sec, s->name.c_str(), 31);
        strcpy(f->key, d.k_fs);
        strcpy(f->edit, d.fs_cfg == 1 ? "basic" : d.fs_cfg == 2 ? "cpm" : "auto");
        if (!d.shown.empty() && d.running && !d.st.dir) strcpy(f->line1, "Only matters for a folder");
        strcpy(f->line2, "A folder as BASIC or CP/M");
        sink(*f, user);
    }

    f = &blank(W_TOGGLE);
    two_col(f->text, "Write protect", SUB_W, d.wp ? "yes" : "no");
    f->num = d.wp;
    f->flags = live_flag | (d.wp_set ? F_SET : 0);
    put(f->sec, s->name.c_str(), 31);
    strcpy(f->key, d.k_wp);
    if (d.running && d.st.read_only) strcpy(f->line1, "The file is read-only");
    else if (!d.wp_set && d.wp_all) strcpy(f->line1, "All drives are protected");
    strcpy(f->line2, d.running ? "Applies at once" : "Applies after a restart");
    sink(*f, user);
    return true;
}

// -------------------- the hooks of setup_form.cpp --------------------

bool is_page(const char* page) {
    return !strcmp(page, PAGE) || !strncmp(page, SUB, 4);
}

bool build(const Ctx& c, const char* page, Header& h, Sink sink, void* user) {
    if (!strcmp(page, PAGE)) { build_drives(c, h, sink, user); return true; }
    return build_drive(c, page, h, sink, user);
}

static void refuse(Plan& p, const char* msg) {
    p.code = 1;
    put(p.msg, msg, 28);
}

// One image or folder in one drive: a folder in two drives would commit two
// models of it onto the same files (FDCDevice::setDriveContent refuses it
// within a controller), an image in two drives is one file opened twice
static bool taken(const std::vector<Sec>& secs, const Drive& me, const std::string& path, char* who) {
    for (const Sec& s : secs) {
        if (s.off) continue;
        for (unsigned n = s.qd ? 0 : 1; n <= (s.qd ? 0u : 4u); n++) {
            if (&s == me.sec && n == me.n) continue;
            Drive& o = g_other;
            describe(s, n, o);
            if ((!o.image.empty() && same_path(o.image, path)) || (o.running && o.st.mounted && same_path(o.st.image, path))) {
                strcpy(who, o.label);
                return true;
            }
        }
    }
    return false;
}

bool plan(const Ctx& c, const char* page, uint8_t act, const char* key, const char* value, Plan& p) {
    std::vector<Sec> secs;
    scan(c.ini, secs);
    unsigned n;
    const Sec* s = drive_of(secs, page, n);
    if (!s) return false;
    Drive& d = g_drive;
    describe(*s, n, d);
    std::string v;
    const char* wkey;
    if (!strcasecmp(key, d.k_image)) {
        if (act != ACT_SET && act != ACT_DEFAULT) return false;
        wkey = d.k_image;
        if (d.cut) { refuse(p, "Too long: edit it on a PC"); return true; }
        if (act == ACT_SET) v = value;
        if (v.size() > pick::PATH_LEN) { refuse(p, "The path is too long"); return true; }
        char who[12];
        if (!v.empty() && taken(secs, d, v, who)) {
            p.code = 1;
            snprintf(p.msg, sizeof(p.msg), "Already in %s", who);
            return true;
        }
    } else if (d.k_fs[0] && !strcasecmp(key, d.k_fs)) {
        if (act != ACT_NEXT && act != ACT_DEFAULT) return false;
        wkey = d.k_fs;
        if (act == ACT_NEXT) v = d.fs_cfg == 0 ? "basic" : d.fs_cfg == 1 ? "cpm" : "";   // auto = the key omitted
    } else if (!strcasecmp(key, d.k_wp)) {
        if (act != ACT_NEXT && act != ACT_DEFAULT) return false;
        wkey = d.k_wp;
        // back to what holds without the key (a floppy: the all-drives
        // write_protected): the key goes
        const bool to = !d.wp;
        if (act == ACT_NEXT && to != d.wp_all) v = to ? "true" : "false";
    } else return false;
    p.write = true;
    p.wsec = s->name;
    p.wkey = wkey;
    p.wval = v;
    strcpy(p.msg, RESTART);
    p.find_page = page;
    p.find_key = wkey;
    return true;
}

void applied(const Ctx& c, const char* page, Plan& p) {
    if (!live || p.code || !p.write) return;
    std::vector<Sec> secs;
    scan(c.ini, secs);
    unsigned n;
    const Sec* s = drive_of(secs, page, n);
    if (!s) return;
    Drive& d = g_drive;
    describe(*s, n, d);
    if (!d.running) return;                   // the device starts with the next restart: RESTART stands
    const What what = !strcasecmp(p.wkey.c_str(), d.k_image) ? CH_IMAGE : !strcasecmp(p.wkey.c_str(), d.k_wp) ? CH_WP : CH_FS;
    const Want w{d.image.c_str(), d.fs_cfg, d.wp, what};
    const unsigned unit = s->qd ? 0 : n - 1;
    const int r = live->apply(s->name.c_str(), s->qd, unit, w);
    static State now;
    live->state(s->name.c_str(), s->qd, unit, now);
    if (what == CH_IMAGE) {
        strcpy(p.msg, r == R_NO_RAM ? "Saved, no RAM to mount it" : r != R_OK ? "Saved, but it did not open"
                    : d.image.empty() ? "Saved. The drive is empty" : "Saved. It is in the drive");
    } else if (what == CH_WP) {
        strcpy(p.msg, d.wp ? "Saved. Protected now" : now.read_only ? "Saved. The file is read-only" : "Saved. Writable now");
    } else {
        if (r != R_OK) strcpy(p.msg, "Saved, no RAM to mount it");
        else if (now.dir && now.fs) snprintf(p.msg, sizeof(p.msg), "Saved. Shown as %s now", fs_name(now.fs));
        else strcpy(p.msg, "Saved. Used for a folder");
    }
}

}  // namespace drives
