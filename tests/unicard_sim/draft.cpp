// Settings' unsaved changes (issue #57, src/mz_devices/unicard_draft.cpp)
// through the port handlers, as the setup program sends them: what is in the
// file, what the pages show, what the card runs with - after a change, a
// save, a discard and a Z80 reset. The Pico W code paths (WIFI_SECRET_SIM).
// malloc is wrapped (run.sh, -Wl,--wrap=malloc): any allocation can fail.
#include "unicard.hpp"
#include "web_job.hpp"
#include "web_auth.hpp"
#include "web_snap.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "device.hpp"
#include "file.hpp"
#include "ini_check.hpp"
#include "wifi_secret.hpp"
#include "card_info.hpp"
#include "fw_session.hpp"
#include "fw_update.hpp"
#include "fw_fetch.hpp"
#include "receive.hpp"
#include "cloud_fs.hpp"
#include "default_ini.h"   // mzpico_default_ini[] (src/fatfs_disk.c)
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>
#undef F_LOCK

FDCDevice* fdc = nullptr; QDDevice* qd = nullptr;
DEV_ENTRY devices[MAX_DEVICES]; uint8_t device_count = 0;
std::vector<std::pair<std::string, SectionConfig>> picoConfig;
std::string picoConfigPath;
void ini_check_env(IniCheckEnv& e) { e = IniCheckEnv(); e.deluxe = e.wifi = true; e.heap_total = 187 * 1024; }

static int g_fail_at = 0, g_mallocs = 0;        // the n-th malloc from now fails
extern "C" void* __real_malloc(size_t n);
extern "C" void* __wrap_malloc(size_t n) { return ++g_mallocs == g_fail_at ? nullptr : __real_malloc(n); }

static UnicardDevice* dev;
static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static std::string seen;                        // every byte the Z80 read
static void cmd(uint8_t c) { dev->getWriteMappings()[0].fn(dev, 0x50, c, 0); }
static void wr(uint8_t b) { dev->getWriteMappings()[1].fn(dev, 0x51, b, 0); }
static uint8_t rd() { uint8_t v = 0xEE; dev->getReadMappings()[1].fn(dev, 0x51, &v, 0); seen += (char)v; return v; }
static uint8_t st() { uint8_t v = 0xEE; dev->getReadMappings()[0].fn(dev, 0x50, &v, 0); return v; }
static void wstr(const std::string& s) { for (char c : s) wr((uint8_t)c); wr(0x0D); }
struct St { uint8_t b[4]; bool ok() const { return !(b[0] & 0x80); } uint16_t pages() const { return ok() ? b[2] | b[3] << 8 : 0; } bool unsaved() const { return pages() != 0; } int ff() const { return b[0] & 0x80 && b[2] == uc::errFATFS ? b[3] : -1; } };
static St st4() { St s; for (auto& b : s.b) b = st(); return s; }
static St fcmd(uint8_t op, uint8_t n, const char* page, const char* sec = "", const char* key = "", const std::string& val = "") {
    cmd(uc::cmdX_FORM); wr(op); wr(n); wstr(page); wstr(sec); wstr(key); wstr(val);
    return st4();
}
typedef std::vector<uint8_t> Rec;
static std::vector<Rec> stream(int size) {
    std::vector<Rec> recs;
    for (int guard = 0; guard < 300; guard++) {
        cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
        Rec r(size); for (auto& b : r) b = rd(); recs.push_back(r);
    }
    return recs;
}
static std::string str(const Rec& r, int off) { return r.empty() ? "(error)" : std::string((const char*)r.data() + off); }
static std::vector<Rec> rows(const char* page) { fcmd(form::OP_ROWS, 0, page); return stream(form::ROW_SIZE); }
// The pages with a star, from a ROWS header
static std::vector<std::string> g_labels;
static std::string names(uint16_t m) { std::string s; for (unsigned i = 0; i < 16; i++) if (m & (1u << i)) s += (s.empty() ? "" : " ") + (i < g_labels.size() ? g_labels[i] : "?"); return s; }
static std::string stars(const char* page = "Devices") { auto r = rows(page); return r.empty() ? "(error)" : names(r[0][3] | (r[0][1] & 0xF0) << 4); }
static bool star(const char* page = "Devices") { return stars(page) != ""; }
static std::string row(const char* page, const char* begins) {
    for (auto& r : rows(page)) if (str(r, 4).find(begins) == 0) return str(r, 4);
    return "(no row)";
}
// SET: the message, "!" before it when refused, "#<code>" for an error
static std::string readfile(const std::string& f) { std::ifstream i(f, std::ios::binary); return { std::istreambuf_iterator<char>(i), {} }; }
static uint8_t g_last_row;
static std::string set(const char* page, uint8_t act, const char* sec, const char* key, const std::string& val = "") {
    const St s = fcmd(form::OP_SET, act, page, sec, key, val);
    if (!s.ok()) return "#" + std::to_string(s.ff());
    Rec r(form::RESULT_SIZE); for (auto& b : r) b = rd();
    g_last_row = r[1];
    return (r[0] ? "!" : "") + str(r, 2);
}
static St setconfig(const char* sec, const char* key, const char* val) { cmd(uc::cmdX_SETCONFIG); wstr(sec); wstr(key); wstr(val); return st4(); }
static St wifiset(const char* ssid, const char* pass) { cmd(uc::cmdX_WIFISET); wstr(ssid); wstr(pass); return st4(); }
static St audioset(uint8_t ctrl, uint8_t v) { cmd(uc::cmdX_AUDIOSET); wstr("psg"); wr(ctrl); wr(v); return st4(); }
static St save() { return fcmd(form::OP_SAVE, 0, ""); }
static St discard(bool leave = false) { return fcmd(form::OP_DISCARD, leave, ""); }
// GETCONFIG menu, as the boot menu reads it
static std::string menu() {
    std::string l;
    cmd(uc::cmdX_GETCONFIG); wstr("menu");
    while (st() & 0x04) { char rec[80]; for (auto& c : rec) c = (char)rd(); l += std::string(rec) + "=" + std::string(rec + 16) + " "; }
    return l;
}
static std::vector<Rec> inicheck() { cmd(uc::cmdX_INICHECK); return stream(sizeof(IniCheckRecord)); }

extern int ffstub_fail_at, ffstub_step; extern bool ffstub_dead;   // ff_posix.cpp: the n-th FatFS call fails
static const std::string root = "/tmp/unicard_draft_sd", fl = "/tmp/unicard_draft_flash";
static const std::string INI = root + "/mzpico.ini";
static void writefile(const std::string& p, const std::string& c) { std::ofstream f(p, std::ios::binary); f << c; }
static std::string file() { std::ifstream f(INI, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }
static bool has(const std::string& t) { return file().find(t) != std::string::npos; }

struct Psg : MZDevice {
    uint8_t v[5] = {20, 20, 80, 40, 60};
    int init() override { return 0; } int isInterrupt() override { return 0; } bool needsExwait() const override { return false; }
    std::vector<uint8_t> getReadPorts() const override { return {}; } std::vector<uint8_t> getWritePorts() const override { return {}; }
    int readConfig(dictionary*) override { return 0; } int flush() override { return 0; }
    int setAudioLevel(uint8_t c, uint8_t x) override { if (c > 4) return -1; v[c] = x; return 0; }
    int audioLevel(uint8_t c) const override { return c > 4 ? -1 : v[c]; }
    Psg() { devID = "psg"; }
} psg;

// Settings starts with this file, the card booted with it
static void open_with(const std::string& ini) {
    dev->softReset();
    writefile(INI, ini);
    picoConfig = {{"menu", {{"key_b", "Basic|@basic"}, {"key_e", "Explorer|@explorer"}}}};
    fcmd(form::OP_PAGES, 0, "");
    g_labels.clear();
    for (auto& r : stream(form::PAGE_SIZE)) g_labels.push_back(str(r, 1));
}

int main() {
    system(("rm -rf " + root + " " + fl + " && mkdir -p " + root + "/dir " + root + "/dir2 " + fl).c_str());
    for (const char* n : {"/a.dsk", "/b.dsk", "/c.dsk", "/q.mzq"}) writefile(root + n, "x");
    ffstub_init(root.c_str(), fl.c_str());
    strcpy(devices[0].name, "sd"); strcpy(devices[1].name, "flash"); device_count = 2;
    static FDCDevice f; static QDDevice q; fdc = &f; qd = &q;
    MZDeviceManager::candidate = &psg;
    dev = new UnicardDevice(); dev->init(); dev->readConfig(nullptr);
    picoConfigPath = "sd:/mzpico.ini";
    const std::string BASE =
        "; mine\r\n[menu]\r\nkey_b=Basic|@basic\r\nkey_e=Explorer|@explorer\r\n\r\n[sramdisk]\r\n[pico_mgr]\r\n"
        "[fdc]\r\nimage_disk1=sd:/a.dsk\r\nimage_disk2=sd:/dir\r\n\r\n[qd]\r\n[psg]\r\nvolume = 20 ; quiet\r\n[clock]\r\ntimezone=UTC0\r\n[cloud]\r\nwifi_ssid=Home\r\nnet_port=80\r\n";

    // --- 1. a change is in memory only; the pages show it; saved in one write
    open_with(BASE);
    CHECK(!star(), "nothing changed yet");
    CHECK(set("dev=qd", form::ACT_NEXT, "qd", "enabled") == "Set: save+restart on Exit", "a change");
    CHECK(file() == BASE, "the file is untouched");
    CHECK(star(), "unsaved is in the page header");
    CHECK(row("Devices", "Quick").find("off") != std::string::npos, "read back: '%s'", row("Devices", "Quick").c_str());
    CHECK(set("dev=qd", form::ACT_NEXT, "qd", "enabled") == "Set: save+restart on Exit" && !star() && file() == BASE, "changed back: nothing unsaved");
    set("dev=qd", form::ACT_NEXT, "qd", "enabled");
    set("=fdc", form::ACT_NEXT, "fdc", "write_protected");
    { const St s = save(); CHECK(s.ok() && !s.unsaved() && s.b[1] == uc::cmdX_FORM, "saved (%02x %02x %02x %02x)", s.b[0], s.b[1], s.b[2], s.b[3]); }
    CHECK(has("[qd]\r\nenabled=false\r\n") && has("write_protected=true\r\n") && has("; mine\r\n") && !star(), "both changes are in the file");
    CHECK(access((INI + ".tmp").c_str(), F_OK) != 0, "no temporary file left");
    { const std::string s = file(); CHECK(save().ok() && file() == s, "nothing to save: fine"); }

    // --- 2. discarded; the draft stays open until Settings is left
    open_with(BASE);
    set("dev=qd", form::ACT_NEXT, "qd", "enabled");
    { const St s = discard(); CHECK(s.ok() && !s.unsaved(), "discarded"); }
    CHECK(!star() && file() == BASE && row("Devices", "Quick").find("off") == std::string::npos, "back to the file");
    CHECK(setconfig("qd", "enabled", "false").unsaved() && file() == BASE, "still a draft after a discard");
    CHECK(discard(true).ok() && file() == BASE, "left");
    { const St s = setconfig("menu", "key_1", "Game|sd:/g.mzf"); CHECK(s.ok() && !s.unsaved() && has("key_1=Game|sd:/g.mzf\r\n"), "outside Settings SETCONFIG writes at once"); }
    CHECK(menu().find("key_1=Game") != std::string::npos, "and the menu has it");
    CHECK(!save().ok() && !discard().ok(), "no draft: nothing to save or discard");
    { const std::string s = file(); fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE); discard(true); CHECK(file() == s, "opened and left: the file is as it was"); }

    // --- 3. what "changed back" means: the settings, not the bytes
    open_with(BASE);
    CHECK(setconfig("psg", "volume", "35").unsaved(), "a level");
    CHECK(!setconfig("psg", "volume", "20").unsaved() && !star(), "back to 20 (the file has blanks and a comment on that line)");
    CHECK(save().ok() && has("volume = 20 ; quiet"), "its line is still the user's");
    { std::string lf; for (char c : BASE) if (c != '\r') lf += c; open_with(lf); CHECK(setconfig("psg", "volume", "35").unsaved() && !setconfig("psg", "volume", "20").unsaved(), "a file with LF line ends"); }
    open_with(BASE);
    CHECK(setconfig("fdc", "image_disk1", "").unsaved() && !setconfig("fdc", "image_disk1", "sd:/a.dsk").unsaved(), "removed and added again");

    // --- 4. the boot menu: moves, a new key, an entry - after the save only
    open_with(BASE);
    const std::string M0 = "key_b=Basic|@basic key_e=Explorer|@explorer ";
    CHECK(set("menu=key_e", form::ACT_NEXT, "", "Move up")[0] == 'N' && star() && file() == BASE, "moved in the draft");
    CHECK(menu() == M0, "GETCONFIG serves the saved menu: '%s'", menu().c_str());
    CHECK(set("menu=key_e", form::ACT_NEXT, "", "Move down")[0] == 'N' && !star(), "moved back: nothing unsaved");
    set("menu=key_e", form::ACT_NEXT, "", "Move up");
    CHECK(set("menu=key_b", form::ACT_SET, "", "Key", "x") == "Set: it is on key X now", "a new key");
    CHECK(set("menu=key_x", form::ACT_SET, "", "Name", "My \"Basic\"") == "The menu shows it once saved", "a new name");
    CHECK(menu() == M0 && file() == BASE, "nothing outside the draft yet");
    CHECK(save().ok() && menu() == "key_e=Explorer|@explorer key_x=My \"Basic\"|@basic ", "saved: the menu follows: '%s'", menu().c_str());
    CHECK(has("[menu]\r\nkey_e=Explorer|@explorer\r\nkey_x=\"My \\\"Basic\\\"|@basic\"\r\n"), "and the file: '%.120s'", file().c_str());
    set("Menu", form::ACT_DEFAULT, "", "menu=key_x");
    discard(true);
    CHECK(menu().find("key_x") != std::string::npos, "discarded: the menu keeps it");

    // --- 5. a whole section
    open_with(BASE);
    CHECK(setconfig("psg", "*", "").unsaved() && file() == BASE && row("ini", "psg") == "(no row)", "a section removed in the draft");
    discard();
    CHECK(row("ini", "psg") != "(no row)", "and back");
    setconfig("psg", "*", ""); save();
    CHECK(!has("[psg]") && has("[clock]"), "and saved");

    // --- 6. several keys in one change: all or nothing, whatever allocation fails
    {
        open_with(BASE);
        CHECK(set("RAMdisk", form::ACT_NEXT, "pico_rd", "enabled").find("Set") == 0 && star(), "a RAM disk: section, image and size");
        CHECK(set("RAMdisk", form::ACT_NEXT, "pico_rd", "storage").find("Set") == 0, "its storage: several keys");
        CHECK(file() == BASE, "in memory");
        save();
        CHECK(has("[pico_rd]"), "saved: '%s'", file().c_str());
        for (int dirty = 0; dirty < 2; dirty++) {
            const std::string b = file();
            int refused = 0, done = 0;
            for (int n = 1; n < 60 && !done; n++) {
                discard();
                if (dirty) setconfig("clock", "ntp_server", "off");
                const auto before = rows("=pico_rd");
                const auto clock = rows("=clock");
                g_mallocs = 0; g_fail_at = n;
                const std::string m = set("RAMdisk", form::ACT_NEXT, "pico_rd", "storage");
                const bool hit = g_mallocs >= n;
                g_fail_at = 0;
                const bool same = rows("=pico_rd") == before && rows("=clock") == clock;
                if (m[0] == '#') { refused++; CHECK(m == "#17" && same, "malloc %d fails: refused, the draft as it was (%s)", n, m.c_str()); CHECK(star() == (dirty == 1), "malloc %d: unsaved as before", n); }
                else CHECK(!same, "malloc %d: made as a whole (%s)", n, m.c_str());
                CHECK(file() == b, "malloc %d: the file is untouched", n);
                if (!hit) done = 1;
            }
            CHECK(refused >= 3 && done, "every allocation of the change failed once (%d refused)", refused);
        }
        discard();
        // ... of WIFISET
        open_with(BASE);
        const int joins = g_sim_wifi_joins;
        int refused = 0;
        for (int n = 1; n < 40; n++) {
            g_mallocs = 0; g_fail_at = n;
            const St s = wifiset("Other", "otherpassword");
            const bool hit = g_mallocs >= n;
            g_fail_at = 0;
            if (!hit) break;
            if (!s.ok()) { refused++; CHECK(s.ff() == FR_NOT_ENOUGH_CORE && !star() && g_sim_wifi_joins == joins, "WIFISET, malloc %d fails: no change, no join", n); }
            else break;
        }
        CHECK(refused >= 4, "WIFISET refused %d times", refused);
    }

    // --- 7. sound: heard at once, taken back
    open_with(BASE);
    psg.v[0] = 20; psg.v[2] = 80;
    audioset(0, 25); audioset(0, 30);
    CHECK(psg.v[0] == 30 && file() == BASE, "heard");
    CHECK(setconfig("psg", "volume", "30").unsaved(), "leaving the slider");
    audioset(2, 10);
    discard();
    CHECK(psg.v[0] == 20 && psg.v[2] == 80, "discarded: the levels before (%d %d)", psg.v[0], psg.v[2]);
    audioset(0, 50); setconfig("psg", "volume", "50"); save();
    audioset(0, 60); discard();
    CHECK(psg.v[0] == 50 && has("volume=50"), "after a save the saved level counts (%d)", psg.v[0]);
    audioset(0, 70);                                       // still on the slider: not even in the draft
    dev->softReset();
    CHECK(psg.v[0] == 50, "a reset takes it back (%d)", psg.v[0]);
    audioset(0, 33); dev->softReset();
    CHECK(psg.v[0] == 33, "no draft: AUDIOSET is final");

    // --- 8. the time zone
    g_sim_tz = "UTC0"; g_sim_tz_tried = false;
    open_with(BASE);
    CHECK(setconfig("clock", "timezone", "JST-9").unsaved() && g_sim_tz == "JST-9" && file() == BASE, "applies at once");
    discard(); CHECK(g_sim_tz == "UTC0", "discarded");
    setconfig("clock", "timezone", "JST-9"); save(); discard(true);
    CHECK(g_sim_tz == "JST-9" && has("timezone=JST-9"), "saved");
    open_with(BASE); g_sim_tz = "UTC0"; setconfig("clock", "timezone", "MSK-3"); dev->softReset();
    CHECK(g_sim_tz == "UTC0", "reset");

    // --- 9. drives: mounted at once; the saved ones come back
    auto boot_drives = [&]() {
        for (int d = 0; d < 4; d++) { f.setDriveConfig(d, "", 0, false); f.setDriveLive(d, 0, false); f.ejectDrive(d); }
        f.setDriveConfig(0, "sd:/a.dsk", 0, false); f.setDriveContent(0, "sd:/a.dsk");
        f.setDriveConfig(1, "sd:/dir", 0, false); f.setDriveContent(1, "sd:/dir");
        q.setConfig("", false); q.setDriveContent(""); q.wp = false;
    };
    boot_drives(); open_with(BASE);
    f.setDriveContent(2, "sd:/c.dsk");                     // F3 in the explorer
    CHECK(set("drv=1fdc", form::ACT_SET, "", "image_disk1", "sd:/b.dsk") == "It is in the drive now", "a disk");
    CHECK(f.mounted[0] == "sd:/b.dsk" && f.cfg[0] == "sd:/a.dsk" && file() == BASE, "in the drive; a reset would still give the saved one");
    CHECK(set("drv=2fdc", form::ACT_NEXT, "", "fs_disk2") == "Shown as BASIC now" && f.fs_cfg[1] == 1 && f.cfg_fs[1] == 0, "a folder's format");
    CHECK(set("drv=3fdc", form::ACT_NEXT, "", "write_protected3") == "Protected now" && f.wp[2], "protection of the disk F3 put there");
    CHECK(set("drv=0qd", form::ACT_SET, "", "image", "sd:/q.mzq") == "It is in the drive now", "the Quick Disk");
    { const int m = f.mounts; discard(); (void)m; }
    CHECK(f.mounted[0] == "sd:/a.dsk" && f.mounted[1] == "sd:/dir" && f.fs_cfg[1] == 0 && !f.wp[2] && !q.hasDisk(), "discarded: the saved drives ('%s')", f.mounted[0].c_str());
    CHECK(f.mounted[2] == "sd:/c.dsk", "the F3 mount survives ('%s')", f.mounted[2].c_str());
    CHECK(!star(), "nothing unsaved");
    { const int m = f.mounts; discard(true); CHECK(f.mounts == m, "leaving mounts nothing"); }
    // two drives trade their disks, and back
    boot_drives(); open_with(BASE);
    set("drv=1fdc", form::ACT_DEFAULT, "", "image_disk1");
    set("drv=2fdc", form::ACT_SET, "", "image_disk2", "sd:/a.dsk");
    set("drv=1fdc", form::ACT_SET, "", "image_disk1", "sd:/dir");
    CHECK(f.mounted[0] == "sd:/dir" && f.mounted[1] == "sd:/a.dsk", "traded");
    discard();
    CHECK(f.mounted[0] == "sd:/a.dsk" && f.mounted[1] == "sd:/dir", "and back");
    // saved: a reset keeps it; a later discard returns to it
    set("drv=1fdc", form::ACT_SET, "", "image_disk1", "sd:/b.dsk"); set("drv=1fdc", form::ACT_NEXT, "", "write_protected1");
    save();
    CHECK(f.cfg[0] == "sd:/b.dsk" && f.cfg_wp[0] && f.cfg[1] == "sd:/dir", "saved: it is what a reset gives");
    set("drv=1fdc", form::ACT_DEFAULT, "", "image_disk1");
    dev->softReset(); f.softReset(); q.softReset();
    CHECK(f.mounted[0] == "sd:/b.dsk" && f.wp[0], "reset with an unsaved change: the saved disk");
    // a disk that does not open
    boot_drives(); open_with(BASE); f.fail = "sd:/none.dsk";
    CHECK(set("drv=1fdc", form::ACT_SET, "", "image_disk1", "sd:/none.dsk") == "Set, but it did not open", "said");
    discard(); CHECK(f.mounted[0] == "sd:/a.dsk", "and taken back");
    discard(true); boot_drives();

    // --- 10. WiFi: joined at once; its own save; back to the saved network
    {
        char enc[wifi_secret::ENC_LEN + 1], pw[64];
        const auto value = [&](const char* key) { std::string v; form::ini_value(file().c_str(), "cloud", key, v); return v; };
        wifi_secret::encode("homepassword", enc);
        const std::string home = BASE + "wifi_password_enc=" + enc + "\r\n";
        g_sim_wifi_ssid = "Home"; g_sim_wifi_pass = "homepassword";
        open_with(home); seen.clear();
        setconfig("cloud", "net_port", "8080");
        { const St s = wifiset("Other", "otherpassword"); CHECK(s.ok() && s.unsaved() && g_sim_wifi_ssid == "Other" && file() == home, "joined, not saved"); }
        auto cl = rows("=cloud");
        CHECK(seen.find("otherpassword") == std::string::npos && seen.find("homepassword") == std::string::npos, "the password is sent to nobody");
        CHECK(stars() == "WiFi", "its page: '%s'", stars().c_str());
        { const St s = save(); CHECK(s.ok() && !s.unsaved(), "saved with the rest"); }
        CHECK(value("wifi_ssid") == "Other" && value("net_port") == "8080" && wifi_secret::decode(value("wifi_password_enc").c_str(), pw) == 0 && !strcmp(pw, "otherpassword") && value("wifi_password").empty(), "the password is in the file, scrambled");
        const int joins = g_sim_wifi_joins;
        discard();
        CHECK(g_sim_wifi_joins == joins && g_sim_wifi_ssid == "Other" && !star(), "a discard then leaves the network alone");
        wifiset("Third", "thirdpassword"); wifiset("Fourth", "");
        CHECK(g_sim_wifi_ssid == "Fourth" && star("=cloud"), "tried two more");
        discard();
        CHECK(g_sim_wifi_ssid == "Other" && g_sim_wifi_pass == "otherpassword", "back to the saved one ('%s')", g_sim_wifi_ssid.c_str());
        wifiset("Third", "thirdpassword"); dev->softReset();
        CHECK(g_sim_wifi_ssid == "Other" && g_sim_wifi_pass == "otherpassword" && value("wifi_ssid") == "Other", "reset: the same");
        // a plain password of the file is the saved one too
        open_with(home); writefile(INI, BASE + "wifi_password=plainpassword\r\n");
        wifiset("Third", "thirdpassword"); discard();
        CHECK(g_sim_wifi_ssid == "Home" && g_sim_wifi_pass == "plainpassword", "a plain one ('%s')", g_sim_wifi_pass.c_str());
        // nothing saved before: back to no network
        open_with("[menu]\r\nkey_b=Basic|@basic\r\n");
        wifiset("Other", "otherpassword"); discard();
        CHECK(g_sim_wifi_ssid.empty() && g_sim_wifi_pass.empty() && !star(), "nothing was saved: no network");
        wifiset("Other", "otherpassword"); CHECK(save().ok() && value("wifi_ssid") == "Other", "the first network, saved");
        // a saved password this card cannot read
        open_with(home); wifi_secret::sim_board_id[1] ^= 1; wifi_secret::set_unreadable(true);
        wifiset("Home", "typed again!"); CHECK(!wifi_secret::unreadable(), "typed again: the card uses it");
        discard(); CHECK(wifi_secret::unreadable() && g_sim_wifi_pass.empty(), "discarded: unreadable again, no join with garbage");
        wifiset("Home", "typed again!"); save(); CHECK(!wifi_secret::unreadable(), "saved: readable");
        discard(true); CHECK(!wifi_secret::unreadable(), "for good");
        wifi_secret::set_unreadable(true); open_with(home);
        set("=cloud", form::ACT_SET, "cloud", "wifi_password", "typed in Options");
        CHECK(wifi_secret::unreadable() && file() == home, "typed in Options: not before the save");
        save(); CHECK(!wifi_secret::unreadable(), "then it is"); wifi_secret::sim_board_id[1] ^= 1;
        // core 0 is still busy with the last change
        open_with(home); g_sim_wifi_busy = 1;
        { const St s = wifiset("Other", "otherpassword"); CHECK(!s.ok() && s.b[2] == uc::errBUSY && !star(), "busy: nothing changed"); }
        g_sim_wifi_busy = 0;
        // the conversion of a plain password when Settings opens is written at once
        open_with(BASE + "wifi_password=plainpassword\r\n");
        CHECK(!has("wifi_password=") && has("wifi_password_enc=v1:") && !star(), "converted in the file, nothing unsaved");
    }

    // --- 11. INICHECK looks at the draft
    open_with(BASE);
    CHECK(inicheck().empty(), "the file is fine");
    set("=fdc", form::ACT_SET, "fdc", "read_ports", "0xD8");
    { auto r = inicheck(); CHECK(r.size() == 1 && r[0][0] == 2 && str(r[0], 18) == "read_ports", "the draft is not (%zu)", r.size()); }
    CHECK(file() == BASE && star(), "a check changes nothing");
    writefile(fl + "/mzpico.ini", BASE); picoConfigPath = "flash:/mzpico.ini";   // the card runs from flash, an sd ini wins at the next boot
    set("=fdc", form::ACT_SET, "fdc", "read_ports", "0xD8");
    writefile(INI, "[menu]\r\n");
    { const auto r = inicheck(); CHECK(r.size() == 2 && str(r[0], 2) == "pico_mgr" && str(r[1], 2) == "sramdisk", "another file is the next boot's: that one is checked (%zu '%s' '%s')", r.size(), r.empty() ? "" : str(r[0], 2).c_str(), r.empty() ? "" : str(r[0], 18).c_str()); }
    picoConfigPath = "sd:/mzpico.ini";

    // --- 12. a save that fails, then works
    open_with(BASE);
    audioset(0, 90); setconfig("psg", "volume", "90"); set("dev=qd", form::ACT_NEXT, "qd", "enabled");
    system(("mkdir " + INI + ".tmp").c_str());             // the temporary file cannot be made
    { const St s = save(); CHECK(!s.ok() && s.ff() > 0 && file() == BASE && star(), "failed: file and draft as they were (%d)", s.ff()); }
    CHECK(psg.v[0] == 90 && row("Devices", "Quick").find("off") != std::string::npos, "the changes too");
    system(("rmdir " + INI + ".tmp").c_str());
    CHECK(save().ok() && has("volume=90") && has("enabled=false"), "tried again: saved");
    discard(); CHECK(psg.v[0] == 90, "and final");

    // --- 13. a reset with a draft, and an ini that would become too large
    open_with(BASE);
    setconfig("qd", "enabled", "false"); dev->softReset();
    CHECK(file() == BASE, "reset: nothing written");
    CHECK(!discard().ok(), "and no draft is open");
    open_with(BASE + std::string(16384 - BASE.size() - 10, ';') + "\r\n");
    { const St s = setconfig("qd", "enabled", "false"); CHECK(!s.ok() && s.ff() == FR_DENIED && !star(), "no room for one more key: refused"); }
    // a file near the limit, written at once (the explorer): it must stay readable
    discard(1);
    { const std::string big = BASE + std::string(16384 - BASE.size() - 10, ';') + "\r\n"; writefile(INI, big);
      const St s = setconfig("menu", "key_z", "Zed|@basic"); CHECK(!s.ok() && s.ff() == FR_DENIED && file() == big, "without a draft: refused, the file as it was"); }
    // many blank lines with LF only: they become CR LF
    { const std::string lf = "[psg]\n" + std::string(100, '\n') + "volume=10\n[pico_mgr]\n"; open_with(lf);
      CHECK(setconfig("psg", "volume", "35").ok() && star() && save().ok() && has("volume=35") && !has("volume=10"), "a section with 100 blank LF lines can be changed"); discard(); }
    // a refused write outside Setup is not served by GETCONFIG either
    open_with(BASE + std::string(16384 - BASE.size() - 10, ';') + "\r\n"); discard(true);
    { const std::string m = menu(); CHECK(!setconfig("menu", "key_z", "New|@basic").ok() && menu() == m, "refused by the file, not in the menu: '%s'", menu().c_str()); }
    // the protocol's RESET command drops a draft, the drives included
    boot_drives(); open_with(BASE);
    set("drv=1fdc", form::ACT_SET, "", "image_disk1", "sd:/b.dsk");
    cmd(uc::cmdRESET);
    CHECK(f.mounted[0] == "sd:/a.dsk" && !discard().ok(), "RESET command: the saved disk is back ('%s')", f.mounted[0].c_str());
    // an edit of a key that is there twice, an empty number deleted: saved
    open_with("[psg]\r\nvolume=35\r\nvolume=20\r\ntone0_pan=\r\n[fdc]\r\n");
    CHECK(setconfig("psg", "volume", "35").unsaved() && setconfig("psg", "tone0_pan", "").unsaved() && save().ok() && file() == "[psg]\r\nvolume=35\r\n[fdc]\r\n", "both written: '%s'", file().c_str());
    // Settings opened twice (the first one was not left): the old draft goes
    open_with(BASE); setconfig("qd", "enabled", "false");
    fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
    CHECK(!star() && file() == BASE, "a new Settings starts clean");

    // --- 14. the stars follow every kind of change
    {
        open_with(BASE);
        CHECK(g_labels.size() == 12 && g_labels[11] == "Exit" && g_labels[1] == "WiFi", "the page list of a Deluxe W");
        set("dev=qd", form::ACT_NEXT, "qd", "enabled"); CHECK(stars() == "Devices", "'%s'", stars().c_str());
        CHECK(names(setconfig("psg", "volume", "35").pages()) == "Sound Devices", "SETCONFIG tells the same (a page above the eighth)");
        set("menu=key_e", form::ACT_NEXT, "", "Move up"); CHECK(stars("card") == "Sound Menu Devices", "any page's header: '%s'", stars("card").c_str());
        set("RAMdisk", form::ACT_NEXT, "pico_rd", "enabled"); CHECK(stars() == "Sound RAMdisk Menu Devices", "'%s'", stars().c_str());
        CHECK(names(setconfig("clock", "timezone", "JST-9").pages()) == "Sound RAMdisk Clock Menu Devices", "Clock");
        CHECK(names(wifiset("Other", "").pages()) == "WiFi Sound RAMdisk Clock Menu Devices", "WIFISET");
        set("drv=1fdc", form::ACT_DEFAULT, "", "image_disk1"); CHECK(stars() == "WiFi Sound Drives RAMdisk Clock Menu Devices", "all of them: '%s'", stars().c_str());
        CHECK(set("dev=fdc", form::ACT_SET, "fdc", "base_port", "0x50")[0] == '!' && stars() == "WiFi Sound Drives RAMdisk Clock Menu Devices", "a refused change alters nothing");
        CHECK(names(setconfig("psg", "volume", "20").pages()) == "WiFi Drives RAMdisk Clock Menu Devices", "set back: its star goes, the others stay");
        { cmd(uc::cmdREVD); const St t = st4(); CHECK(t.b[2] == 4 && t.b[3] == 0, "other commands do not carry it"); for (int i = 0; i < 4; i++) rd(); }
        CHECK(names(save().pages()) == "" && stars() == "", "saved: none");
        setconfig("qd", "*", ""); CHECK(stars() == "Devices", "a section removed: '%s'", stars().c_str());
        CHECK(names(discard().pages()) == "" && stars() == "", "discarded: none");
        // All settings, from the Devices page: any section, any key
        CHECK(row("Devices", "All settings") == "All settings (expert)..." && row("ini", "clock") != "(no row)", "its row and its page");
        set("=clock", form::ACT_SET, "clock", "my_key", "1"); CHECK(stars("=clock") == "Clock", "an unknown key too: '%s'", stars().c_str());
        CHECK(set("types", form::ACT_SET, "", "psg").find("!") != 0 && stars() == "Clock Devices", "a section added: '%s'", stars().c_str());
    }

    // --- 15. the Config page (issue #59)
    {
        const std::string SDI = root + "/mzpico.ini", SDB = root + "/mzpico.bak", FLI = fl + "/mzpico.ini", FLB = fl + "/mzpico.bak";
        const auto rdf = [](const std::string& p) { std::ifstream i(p, std::ios::binary); return i ? std::string((std::istreambuf_iterator<char>(i)), std::istreambuf_iterator<char>()) : std::string("(none)"); };
        const auto rm = [](const std::string& p) { unlink(p.c_str()); };
        const std::string N = "(none)";
        // Setup opened with these four files ("(none)" = not there) and the ini of that volume in use
        const auto with = [&](bool sd, const std::string& si, const std::string& sb, const std::string& fi, const std::string& fb) {
            dev->softReset();
            const std::pair<std::string, std::string> all[] = {{SDI, si}, {SDB, sb}, {FLI, fi}, {FLB, fb}, {SDI + ".tmp", N}, {FLI + ".tmp", N}, {SDI + ".old", N}, {FLI + ".old", N}};
            for (auto& e : all) if (e.second == N) rm(e.first); else writefile(e.first, e.second);
            picoConfigPath = sd ? "sd:/mzpico.ini" : "flash:/mzpico.ini";
            fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
        };
        const auto field = [&](int i) { const St s = fcmd(form::OP_FIELD, (uint8_t)i, "Config"); Rec r(form::FIELD_SIZE); if (!s.ok()) return Rec(); for (auto& b : r) b = rd(); return r; };
        const auto conf = [&]() { std::string s; for (auto& r : rows("Config")) s += str(r, 4) + "|"; return s; };
        const auto act = [&](const char* key) { return set("Config", form::ACT_SET, "", key); };
        const std::string A = BASE, B = "[menu]\r\nkey_z=Old|@basic\r\n[sramdisk]\r\n[pico_mgr]\r\n[fdc]\r\nimage_disk1=sd:/c.dsk\r\n[psg]\r\nvolume=77\r\n[clock]\r\ntimezone=JST-9\r\n[cloud]\r\nwifi_ssid=Cafe\r\n";

        // the rows
        with(true, A, N, N, N);
        CHECK(conf() == "|Settings stored on      sd:/|Load previous settings|Load default settings|Check for problems|", "the page: '%s'", conf().c_str());
        { auto r = field(1); CHECK((r[1] & form::F_LOCK) && str(r, 72) == "No mzpico.bak on sd:/", "no backup: locked ('%s')", str(r, 72).c_str()); }
        CHECK(act("previous") == "#4" && !star(), "and refused");
        for (int i = 0; i < 4; i++) { auto r = field(i); CHECK(str(r, 4).size() <= 28 && str(r, 136).size() <= 28 && str(r, 165).size() <= 28 && str(r, 72).size() <= 28, "row %d fits", i); }

        // the place alone is a change, of Config
        CHECK(act("place") == "Set: Save writes to flash:/" && stars() == "Config" && conf().find("on   flash:/|") != std::string::npos, "to flash:/: '%s' '%s'", stars().c_str(), conf().c_str());
        CHECK(str(field(0), 136) == "Until you save: sd:/" && rdf(FLI) == N, "nothing written yet");
        CHECK(act("place") == "They stay on sd:/" && stars() == "", "and back");
        act("place"); { const St s = setconfig("qd", "enabled", "false"); CHECK(names(s.pages()) == "Config Devices", "with a setting: '%s'", names(s.pages()).c_str()); }
        CHECK(names(setconfig("qd", "enabled", "").pages()) == "Config", "the setting back: the place is left");
        discard(); CHECK(stars() == "" && conf().find("sd:/|") != std::string::npos, "discarded");
        act("place"); dev->softReset(); CHECK(!discard().ok(), "a reset closes it");
        with(true, A, N, N, N); CHECK(stars() == "" && conf().find("on      sd:/|") != std::string::npos, "and drops the place");

        // saved there: sd:/ -> flash:/
        act("place"); setconfig("menu", "key_n", "New|@basic");
        { const St s = save(); CHECK(s.ok() && !s.unsaved(), "saved to flash:/"); }
        CHECK(rdf(SDI) == N && rdf(SDB) == A && rdf(FLI).find("key_n=New") != std::string::npos && picoConfigPath == "flash:/mzpico.ini", "the ini on sd:/ is its .bak now, the card uses flash:/");
        CHECK(menu().find("key_n") != std::string::npos && conf().find("flash:/|") != std::string::npos && stars() == "", "the menu and the page follow");
        setconfig("qd", "enabled", "false"); save(); CHECK(rdf(FLI).find("enabled=false") != std::string::npos && rdf(SDI) == N, "the next Save goes there too");
        discard(true); setconfig("menu", "key_o", "Out|@basic"); CHECK(rdf(FLI).find("key_o") != std::string::npos && rdf(FLB).find("key_o") == std::string::npos, "and the explorer's entry");
        // flash:/ -> sd:/ leaves the one on flash:/
        with(false, N, B, A, N);
        CHECK(act("place") == "Set: Save writes to sd:/", "to sd:/"); save();
        CHECK(rdf(SDI) == A && rdf(FLI) == A && rdf(SDB) == B && rdf(FLB) == N && picoConfigPath == "sd:/mzpico.ini", "both have it, the .bak there stays");
        // an ini on sd:/ that boot refused: flash:/ is in use, the broken one becomes the .bak
        with(false, "not an ini\r\n", N, A, N);
        CHECK(conf().find("on   flash:/|") != std::string::npos, "flash:/ is shown"); act("place"); save();
        CHECK(rdf(SDI) == A && rdf(SDB) == "not an ini\r\n", "replaced");
        // no SD card
        with(false, N, N, A, N); strcpy(devices[0].name, "flash"); device_count = 1;
        { auto r = field(0); CHECK((r[1] & form::F_LOCK) && str(r, 72) == "No SD card" && act("place") == "!No SD card" && !star(), "no card: locked"); }
        strcpy(devices[0].name, "sd"); device_count = 2;

        // every step of a save fails once; then the card dies at it. A complete
        // ini is there every time and saving again works
        const struct { const char* name; bool sd, move; } ways[] = {{"on flash:/", false, false}, {"on sd:/", true, false}, {"sd:/ to flash:/", true, true}, {"flash:/ to sd:/", false, true}};
        for (const auto& w : ways) for (int dead = 0; dead < 2; dead++) {
            int broke = 0, n = 1;
            for (; n < 60; n++) {
                // the other volume has files of its own; a used flash:/ has none on sd:/ (that would be the one in use)
                with(w.sd, w.sd ? A : N, B, w.sd ? B : A, B);
                if (w.move) act("place");
                setconfig("menu", "key_n", "New|@basic");
                const std::string NEW = [&] { std::string t = A; return t.insert(t.find("\r\n[sramdisk]"), "key_n=New|@basic\r\n"); }();
                ffstub_step = 0; ffstub_fail_at = n; ffstub_dead = dead;
                const St s = save();
                const bool hit = ffstub_step >= n;
                ffstub_fail_at = 0;
                const std::string si = rdf(SDI), sb = rdf(SDB), fi = rdf(FLI), fb = rdf(FLB), boot = si != N ? si : fi;
                const auto whole = [&](const std::string& t) { return t == A || t == NEW; };
                const std::string& ui = w.sd ? si : fi; const std::string& ub = w.sd ? sb : fb;
                CHECK(whole(ui) || (ui == N && whole(ub)), "%s, step %d%s: a complete ini under one of its names", w.name, n, dead ? " and dead" : "");
                if (s.ok()) CHECK(boot == NEW && !star(), "%s, step %d: said saved, and is", w.name, n);
                else {
                    broke++;
                    CHECK(star(), "%s, step %d: still unsaved", w.name, n);
                    if (!dead) CHECK(boot == A && picoConfigPath == (w.sd ? "sd:/mzpico.ini" : "flash:/mzpico.ini"), "%s, step %d: the card still starts with the old one", w.name, n);
                    CHECK(save().ok() && !star(), "%s, step %d%s: saving again works", w.name, n, dead ? " and dead" : "");
                    const std::string si2 = rdf(SDI), fi2 = rdf(FLI);
                    CHECK((si2 != N ? si2 : fi2) == NEW && (w.move && w.sd ? rdf(SDB) : w.move ? fi2 : w.sd ? rdf(SDB) : rdf(FLB)) == A, "%s, step %d%s: new and old where they belong", w.name, n, dead ? " and dead" : "");
                    if (w.move && w.sd) CHECK(rdf(FLB) == B, "%s, step %d%s: the .bak on flash:/ is what flash:/ had", w.name, n, dead ? " and dead" : "");
                }
                CHECK(rdf(SDI + ".tmp") == N && rdf(FLI + ".tmp") == N, "%s, step %d: no .tmp left at the end", w.name, n);
                if (!hit) break;
            }
            CHECK(broke >= (w.move && w.sd ? 9 : 5) && n < 60, "%s: %d of %d steps broke the save", w.name, broke, n);
        }
        ffstub_dead = false;
        { with(true, A, N, N, N); act("place"); int fault = 0; for (int n = 1; n < 30 && !fault; n++) { ffstub_step = 0; ffstub_fail_at = n; const St s = save(); ffstub_fail_at = 0; if (s.ff() == 22) fault = n; else if (s.ok()) { with(true, A, N, N, N); act("place"); } }
          CHECK(fault && rdf(SDI) == A && rdf(FLI) == A && picoConfigPath == "sd:/mzpico.ini" && stars() == "Config", "the ini on sd:/ cannot be renamed: not saved, said so (step %d)", fault); }

        // the explorer's writes keep the previous settings, and leave nothing behind
        with(true, A, B, N, N); discard(true); setconfig("menu", "key_n", "New|@basic");
        CHECK(rdf(SDB) == B && rdf(SDI + ".old") == N && rdf(SDI).find("key_n") != std::string::npos, "SETCONFIG leaves mzpico.bak");
        for (int dead = 0; dead < 2; dead++) for (int n = 1; n < 30; n++) {
            with(true, A, B, N, N); discard(true);
            ffstub_dead = dead; ffstub_step = 0; ffstub_fail_at = n; const St s = setconfig("menu", "key_n", "New|@basic"); const bool hit = ffstub_step >= n; ffstub_fail_at = 0;
            CHECK(rdf(SDB) == B && (s.ok() ? rdf(SDI).find("key_n") != std::string::npos : rdf(SDI) == A || (dead && rdf(SDI + ".old") == A)), "SETCONFIG, step %d fails: ok %d, .bak '%.20s', ini '%.40s'", n, s.ok(), rdf(SDB).c_str(), rdf(SDI).c_str());
            if (!hit) break;
        }
        ffstub_dead = false;

        // previous settings, back and forth
        with(true, A, B, N, N);
        CHECK(str(field(1), 72).empty() && str(field(1), 136) == "From sd:/mzpico.bak", "there is one, nothing to ask");
        CHECK(act("previous") == "Loaded: save+restart on Exit" && rdf(SDI) == A, "loaded, not written");
        CHECK(stars() == "WiFi Sound Drives Clock Menu Devices", "the pages it changes: '%s'", stars().c_str());
        CHECK(str(field(1), 72) == "Replace your changes? Y/N" && str(field(2), 72) == "Replace your changes? Y/N", "loading again would replace them: asked");
        save(); CHECK(rdf(SDI) == B && rdf(SDB) == A && stars() == "", "saved: traded places");
        act("previous"); save(); CHECK(rdf(SDI) == A && rdf(SDB) == B, "and once more");
        with(true, A, A, N, N); CHECK(act("previous") == "The same as saved already" && stars() == "", "the same text: nothing unsaved");
        with(true, A, B, N, N); act("place"); act("previous"); CHECK(names(save().pages()) == "" && rdf(FLI) == B && rdf(SDB) == A && rdf(SDI) == N, "with the place: both in one Save");
        act("place"); CHECK(str(field(1), 72).find("No mzpico.bak on flash:/") == 0, "the volume in use counts, not the next one");
        for (int n = 1; n < 40; n++) {          // no memory: refused as a whole
            with(true, A, B, N, N); setconfig("qd", "enabled", "false");
            g_mallocs = 0; g_fail_at = n; const std::string m = act(n & 1 ? "previous" : "default"); const bool hit = g_mallocs >= n; g_fail_at = 0;
            CHECK(m == "Loaded: save+restart on Exit" || (m == "#17" && stars() == "Devices"), "malloc %d: '%s' '%s'", n, m.c_str(), stars().c_str());
            if (!hit && n > 2) break;
        }

        // default settings, the WiFi network kept
        {
            char enc[wifi_secret::ENC_LEN + 1]; wifi_secret::encode("homepassword", enc);
            const auto val = [&](const std::string& t, const char* key) { std::string v; form::ini_value(t.c_str(), "cloud", key, v); return v; };
            const std::string home = A + "wifi_password_enc=" + enc + "\r\n";
            with(true, home, N, N, N); seen.clear();
            CHECK(act("default") == "Loaded: save+restart on Exit" && stars() == "Drives RAMdisk Clock Devices", "loaded: '%s'", stars().c_str());
            save();
            CHECK(rdf(SDI).find(mzpico_default_ini) == 0 && val(rdf(SDI), "wifi_ssid") == "Home" && val(rdf(SDI), "wifi_password_enc") == enc && val(rdf(SDI), "net_port").empty(), "the built-in text, the network, nothing else");
            CHECK(rdf(SDB) == home && seen.find("homepassword") == std::string::npos && seen.find(std::string(enc).substr(3, 20)) == std::string::npos, "the old one is the previous one; the password was sent to nobody");
            act("default"); CHECK(stars() == "", "again: the same");
            with(true, home, N, N, N); wifiset("Other", "otherpassword"); act("default"); save();
            CHECK(val(rdf(SDI), "wifi_ssid") == "Other", "an unsaved network is the current one");
            with(true, "[menu]\r\nkey_b=Basic|@basic\r\n", N, N, N); act("default"); save(); CHECK(rdf(SDI) == mzpico_default_ini, "no network: the text as it is");
            // plain passwords: of a backup, scrambled; the same password as now is no change
            with(true, home, A + "wifi_password=homepassword\r\n", N, N); CHECK(act("previous") == "The same as saved already", "the same password in plain: no change ('%s')", stars().c_str());
            with(true, home, A + "wifi_password=anotherone\r\n", N, N); act("previous"); CHECK(stars() == "WiFi", "another"); save();
            CHECK(val(rdf(SDI), "wifi_password").empty() && wifi_secret::decode(val(rdf(SDI), "wifi_password_enc").c_str(), enc) == 0 && std::string(enc) == "anotherone", "scrambled");
        }

        // what was loaded waits for the restart; what was changed before can be taken back
        boot_drives(); psg.v[0] = 20; g_sim_tz = "UTC0"; g_sim_tz_tried = false; g_sim_wifi_ssid = "Home"; g_sim_wifi_pass = "";
        const auto running = [&](const char* d1, int vol, const char* tz) { return f.mounted[0] == d1 && psg.v[0] == vol && g_sim_tz == tz && g_sim_wifi_ssid == "Home"; };
        with(true, A, B, N, N);
        act("previous"); CHECK(running("sd:/a.dsk", 20, "UTC0"), "loaded: nothing in the card changes");
        { const auto r = rows("drv=1fdc"); fcmd(form::OP_FIELD, 0, "drv=1fdc"); Rec q1(form::FIELD_SIZE); for (auto& b : q1) b = rd(); CHECK(str(q1, 165) == "After a restart: c.dsk" && str(r[1], 4).find("a.dsk") != std::string::npos, "Drives says so: '%s'", str(q1, 165).c_str()); }
        discard(); CHECK(running("sd:/a.dsk", 20, "UTC0") && stars() == "", "discarded: neither");
        audioset(0, 50); setconfig("psg", "volume", "50"); setconfig("clock", "timezone", "MSK-3"); set("drv=1fdc", form::ACT_SET, "", "image_disk1", "sd:/b.dsk");
        act("previous"); CHECK(running("sd:/b.dsk", 50, "MSK-3"), "loaded over live changes: they go on");
        discard(); CHECK(running("sd:/a.dsk", 20, "UTC0"), "and are taken back ('%s' %d %s)", f.mounted[0].c_str(), psg.v[0], g_sim_tz.c_str());
        act("previous"); audioset(0, 60); setconfig("psg", "volume", "60"); set("drv=2fdc", form::ACT_SET, "", "image_disk2", "sd:/b.dsk");
        CHECK(psg.v[0] == 60 && f.mounted[1] == "sd:/b.dsk" && f.cfg[1] == "sd:/dir", "changed after loading: at once, as ever");
        save(); CHECK(f.cfg[1] == "sd:/b.dsk" && f.cfg[0] == "sd:/a.dsk" && f.mounted[0] == "sd:/a.dsk", "saved: a reset keeps the drive that was picked, and gives the loaded disk to nobody yet");
        dev->softReset(); f.softReset(); CHECK(running("sd:/a.dsk", 60, "UTC0") && f.mounted[1] == "sd:/b.dsk", "a reset: the same");
        with(true, rdf(SDI), N, N, N); setconfig("qd", "enabled", "false"); save(); CHECK(f.cfg[0] == "sd:/a.dsk", "nor at a later Save before the restart");
        // ... in a drive that is changed then, only the changed field: B has no protection key for drive 1
        with(true, rdf(SDI) + "[fdc]\r\nwrite_protected1=true\r\nfs_disk1=cpm\r\n", N, N, N); set("drv=1fdc", form::ACT_SET, "", "image_disk1", "sd:/dir2"); CHECK(f.mounted[0] == "sd:/dir2" && !f.wp[0] && f.fs_now[0] == 1, "a disk picked before the restart: not with the protection and format that wait");
        save(); CHECK(f.cfg[0] == "sd:/dir2" && !f.cfg_wp[0] && f.cfg_fs[0] == 0, "nor after its save");
        // WiFi: the card is on Home, the file says Cafe. The way back is Home
        CHECK(g_sim_wifi_ssid == "Home" && rdf(SDI).find("wifi_ssid=Cafe") != std::string::npos, "loaded, saved: still on the network from before");
        g_sim_wifi_pass = "homepassword"; wifiset("Third", "thirdpassword"); discard();
        CHECK(g_sim_wifi_ssid == "Home" && g_sim_wifi_pass == "homepassword" && rdf(SDI).find("wifi_ssid=Cafe") != std::string::npos, "discarded: the network from before the try, not the one that waits ('%s')", g_sim_wifi_ssid.c_str());
        wifiset("Third", "thirdpassword"); dev->softReset(); CHECK(g_sim_wifi_ssid == "Home" && g_sim_wifi_pass == "homepassword", "reset: the same ('%s')", g_sim_wifi_ssid.c_str());
        { const std::string t = rdf(SDI); wifiset("Cafe", ""); CHECK(!star() && rdf(SDI) == t, "the network that waits, joined by hand: nothing unsaved"); discard(true); CHECK(g_sim_wifi_ssid == "Cafe", "and it stays ('%s')", g_sim_wifi_ssid.c_str()); }
        with(true, rdf(SDI), N, N, N); wifiset("Fourth", "fourthpassword"); save(); wifiset("Fifth", "fifthpassword"); discard();
        CHECK(g_sim_wifi_ssid == "Fourth" && g_sim_wifi_pass == "fourthpassword", "saved in between: that one ('%s')", g_sim_wifi_ssid.c_str());
        delete dev; dev = new UnicardDevice(); dev->init(); dev->readConfig(nullptr); boot_drives();   // the restart

        // the network was joined, then settings with another one loaded over it and saved; a password this card cannot read
        with(true, A, B, N, N); wifiset("Mine", "minepassword"); act("previous"); save(); wifiset("Third", "thirdpassword"); discard();
        CHECK(g_sim_wifi_ssid == "Mine" && g_sim_wifi_pass == "minepassword", "the one that was joined ('%s')", g_sim_wifi_ssid.c_str());
        wifiset("Mine", "minepassword"); wifiset("Cafe", "withpassword"); CHECK(stars() == "WiFi", "a password typed again is a change ('%s')", stars().c_str()); save(); wifiset("Cafe", "withpassword"); CHECK(stars() == "WiFi", "also the same one ('%s')", stars().c_str());
        delete dev; dev = new UnicardDevice(); dev->init(); dev->readConfig(nullptr);
        with(true, A, B, N, N); g_sim_wifi_ssid = "Home"; g_sim_wifi_pass = ""; wifi_secret::set_unreadable(true); act("previous"); save();
        CHECK(wifi_secret::unreadable(), "the card's own password is still not readable"); wifiset("Third", "thirdpassword"); CHECK(!wifi_secret::unreadable(), "tried another");
        discard(); CHECK(wifi_secret::unreadable() && g_sim_wifi_ssid == "Home", "and back"); wifi_secret::set_unreadable(false);
        delete dev; dev = new UnicardDevice(); dev->init(); dev->readConfig(nullptr);

        // INICHECK judges what the save will leave
        const std::string bad = "[menu]\r\n[sramdisk]\r\n[pico_mgr]\r\n[fdc]\r\nread_ports=1\r\n", good = "[menu]\r\n[sramdisk]\r\n[pico_mgr]\r\n";
        with(true, good, N, bad, N); CHECK(inicheck().empty(), "sd:/ is read"); act("place"); CHECK(inicheck().empty(), "to flash:/: the good text replaces the bad one there");
        setconfig("fdc", "read_ports", "1"); { auto r = inicheck(); CHECK(r.size() == 1 && str(r[0], 18) == "read_ports", "a problem of the unsaved text, not of the file on sd:/ (%zu)", r.size()); }
        with(false, "not an ini\r\n", N, good, N); { auto r = inicheck(); CHECK(r.size() == 1 && r[0][1] == 1, "sd:/ is refused"); } act("place"); CHECK(inicheck().empty(), "to sd:/: it will be replaced");
        CHECK(rdf(SDI) == "not an ini\r\n", "nothing written by a check");
        // only the place changed, and the file to move cannot be read: the error, not a verdict on the other one
        with(true, good, N, good, N); act("place"); rm(SDI);
        { cmd(uc::cmdX_INICHECK); const St c = st4(); CHECK(c.ff() == FR_NO_FILE && save().ff() == FR_NO_FILE && rdf(FLI) == good, "the file to move is gone: check and Save say so (%d)", c.ff()); }
        for (int n = 1; n < 6; n++) {
            with(true, good, N, bad, N); act("place"); ffstub_step = 0; ffstub_fail_at = n; cmd(uc::cmdX_INICHECK); const St c = st4(); const bool hit = ffstub_step >= n; ffstub_fail_at = 0;
            if (c.ok()) while (st() & 0x04) for (unsigned b = 0; b < sizeof(IniCheckRecord); b++) rd();
            else CHECK(c.ff() == FR_DISK_ERR && inicheck().empty(), "read error %d: said, and the next check works (%d)", n, c.ff());
            if (n < 3) CHECK(!c.ok(), "the file cannot be read (call %d): an error", n);
            if (!hit) break;
        }

        CHECK(set("Config", form::ACT_SET, "", "check")[0] == '#', "the check is the Z80's");
        dev->softReset(); rm(SDB); rm(FLB); rm(FLI); picoConfigPath = "sd:/mzpico.ini";
        cmd(0x94); CHECK(st4().b[2] == uc::errNOT_IMPLEMENTED, "INIDEFAULT is gone");
    }

    // --- 16. the default ini: size of the draft
    open_with(mzpico_default_ini);
    set("dev=qd", form::ACT_NEXT, "qd", "enabled");
    CHECK(star(), "default ini");
    printf("default ini: %zu bytes\n", strlen(mzpico_default_ini));
    // --- 16. the page "Update" (issue #62): a firmware file, checked and armed
    {
        extern fwup_job* g_fw_armed; extern const char* g_fw_result; extern bool g_fw_ready;
        std::string img(400 * 256, '\x5a'), u;
        auto p32 = [](std::string& s, size_t o, uint32_t v) { for (int i = 0; i < 4; i++) s[o + i] = (char)(v >> 8 * i); };
        p32(img, 256, 0x20042000); p32(img, 260, 0x10000201);
        uint32_t c = ~0u;                          // the second stage's checksum
        for (int k = 0; k < 252; k++) { c ^= (uint32_t)(uint8_t)img[k] << 24; for (int i = 0; i < 8; i++) c = c >> 31 ? c << 1 ^ 0x04C11DB7 : c << 1; }
        p32(img, 252, c);
        FwMark m = fw_mark; strcpy(m.version, "v1.2.3");
        memcpy(&img[200 * 256], &m, sizeof(m));
        for (uint32_t i = 0; i < 400; i++) {
            std::string b(512, 0);
            const uint32_t h[8] = { 0x0A324655, 0x9E5D5157, 0x2000, 0x10000000 + i * 256, 256, i, 400, 0xE48BFF56 };
            for (int k = 0; k < 8; k++) p32(b, k * 4, h[k]);
            memcpy(&b[32], &img[i * 256], 256); p32(b, 508, 0x0AB16F30);
            u += b;
        }
        writefile(root + "/fw.uf2", u); writefile(root + "/cut.uf2", u.substr(0, 512 * 399));
        auto pick = [&](const char* f) {           // as Setup: the same SET until it is finished
            std::string r = set("Update", form::ACT_SET, "", "file", f);
            for (int i = 0; i < 50 && r.find("!Checking") == 0; i++) r = set("Update", form::ACT_SET, "", "file", "+");
            return r;
        };
        auto lines = [&]() { std::string l; auto r = rows("Update"); for (size_t i = 1; i < r.size(); i++) l += str(r[i], 4) + "|"; return l; };
        open_with(BASE);
        CHECK(lines() == "File      pick...|Running   " + std::string("dev") + "|", "nothing picked: %s", lines().c_str());
        CHECK(set("Update", form::ACT_SET, "", "file", "+") == "#-1" && set("Update", form::ACT_SET, "", "install") == "#-1", "nothing to go on with or to install");
        CHECK(set("Update", form::ACT_SET, "", "file", "sd:/fw.uf2").find("!Checking the file: ") == 0, "the first answer: not finished");
        CHECK(set("Update", form::ACT_SET, "", "install") == "#-1" && !g_fw_armed, "not while it is checked");
        CHECK(pick("sd:/cut.uf2") == "!The file is damaged" && lines().find("Install") == std::string::npos, "a cut file");
        CHECK(pick("sd:/a.dsk") == "!Not a UF2 file", "another file");
        CHECK(pick("sd:/fw.uf2") == "The file is complete", "a good one: %s", pick("sd:/fw.uf2").c_str());
        CHECK(lines().find("File      fw.uf2|") == 0 && lines().find("|New       v1.2.3|Signature none|Install|") != std::string::npos, "%s", lines().c_str());
        CHECK(!g_fw_armed, "picking arms nothing");
        const int before = g_restarts;
        CHECK(set("Update", form::ACT_SET, "", "install") == "" && g_fw_armed && g_fw_armed->blocks == 400 && g_fw_armed->extents == 1 && g_fw_armed->ext[0].lba == 5000, "armed");
        CHECK(g_restarts == before, "the restart is the Z80's to ask for");
        cmd(uc::cmdX_RESTART); st4();
        CHECK(g_restarts == before + 1 && g_fw_armed, "... and then runs it");
        dev->softReset();
        CHECK(!g_fw_armed && !fwup::session.job(), "a Z80 reset forgets it");
        open_with(BASE);
        pick("sd:/fw.uf2");
        setconfig("qd", "enabled", "false");
        CHECK(lines().find("Install") != std::string::npos && set("Update", form::ACT_SET, "", "install") == "!Save or discard first: Exit" && !g_fw_armed, "not with unsaved changes");
        discard();
        CHECK(set("Update", form::ACT_SET, "", "install") == "" && g_fw_armed, "after the discard");
        CHECK(!rows("Update").empty() && !g_fw_armed, "another request in place of the restart: disarmed");
        CHECK(set("Update", form::ACT_SET, "", "file", "") == "" && !g_fw_armed && !fwup::session.job(), "no file: nothing armed");
        g_fw_ready = false; pick("sd:/fw.uf2");
        CHECK(set("Update", form::ACT_SET, "", "install") == "!The SD card is not ready" && !g_fw_armed, "no SD card");
        g_fw_ready = true;
        discard(true);
        CHECK(!fwup::session.job(), "Setup left: the memory is free");
        open_with(BASE);
        for (int k = 1; k < 4; k++) { g_mallocs = 0; g_fail_at = k; const std::string r = set("Update", form::ACT_SET, "", "file", "sd:/fw.uf2"); g_fail_at = 0; CHECK(r[0] == '!' || r[0] == '#', "allocation %d: %s", k, r.c_str()); }
        // how the last one ended is on the Card page
        CHECK(row("card", "Update") == "(no row)", "no update yet");
        g_fw_result = "installed"; CHECK(row("card", "Update") == "Update   installed", "%s", row("card", "Update").c_str()); g_fw_result = "";
        device_count = 1; strcpy(devices[0].name, "flash");
        CHECK(lines().find("File") == 0 && rows("Update")[1][1] & form::F_LOCK, "no SD card: nothing to pick");
        strcpy(devices[0].name, "sd"); device_count = 2;
        discard(true);

        // --- 17. ... over the air (issue #63): the latest version, its file, the signature
        static std::string file, latest, url; static bool hold; static int asked;
        static CloudRawSink* sink; static CloudCompleteFn done; static void* ctx;
        static auto answer = []() {
            if (!sink) return;
            unsigned from, len;
            std::string b = "no\n";
            if (url == "/firmware/latest?board=frugal_2m") b = latest;
            else if (sscanf(url.c_str(), "/firmware/file?board=frugal_2m&version=v1.2.3&from=%u&len=%u", &from, &len) == 2) b = file.substr(from, len);
            memcpy(sink->buffer, b.data(), std::min<size_t>(b.size(), sink->capacity)); sink->length = (uint32_t)b.size();
            sink = nullptr;
            done(ctx, 0, "");
        };
        g_sim_server = [](const char* u, CloudRawSink* s, CloudCompleteFn d, void* c) { if (sink) return false; url = u; sink = s; done = d; ctx = c; asked++; if (!hold) answer(); return true; };
        auto run = [&](const char* key) {          // as Setup: the same SET until it is finished
            std::string r = set("Update", form::ACT_SET, "", key), all = r;
            for (int i = 0; i < 100 && (r.find("!Asking") == 0 || r.find("!Downloading") == 0 || r.find("!Checking") == 0); i++) { r = set("Update", form::ACT_SET, "", key, "+"); if (all.find(r) == std::string::npos) all += "|" + r; }
            return all;
        };
        auto ends = [](const std::string& s, const char* e) { const size_t n = strlen(e); return s.size() >= n && !s.compare(s.size() - n, n, e); };
        auto sign = [&](const char* key) {
            const std::string d = getenv("FW_KEYS"), f = d + "/draft.uf2";
            writefile(f, u);
            const std::string keys = d + (strcmp(key, "other") ? "/keys.inc" : "/other.inc");
            CHECK(system(("python3 " + std::string(getenv("FW_SIGN")) + " sign --keys " + keys + " --key " + d + "/" + key + ".pem " + f + " >/dev/null").c_str()) == 0, "fw_sign.py");
            return readfile(f);
        };
        const std::string there = root + "/mzpico-update.uf2", tmp = root + "/mzpico-update.tmp";
        auto exists = [](const std::string& f) { return access(f.c_str(), F_OK) == 0; };
        // where the cursor goes: the row's text
        auto at = [&]() { const uint8_t r = g_last_row; auto l = rows("Update"); return r + 1u < l.size() ? str(l[r + 1], 4) : std::string("?"); };

        open_with(BASE);
        CHECK(lines().find("Latest") == std::string::npos, "a board without WiFi");
        g_sim_wifi_state = CloudWifiState::DISCONNECTED;
        CHECK(lines() == "File      pick...|Running   dev|Latest    look for it...|", "%s", lines().c_str());
        CHECK(asked == 0, "asked without being told to");
        CHECK(run("latest") == "WiFi is not connected", "%s", run("latest").c_str());
        g_sim_wifi_state = CloudWifiState::CONNECTED;
        CHECK(set("Update", form::ACT_SET, "", "latest", "+") == "#-1" && set("Update", form::ACT_SET, "", "download", "+") == "#-1", "nothing to go on with");
        CHECK(run("download") == "No newer version", "%s", run("download").c_str());
        file = sign("test"); latest = "v1.2.3 " + std::to_string(file.size()) + "\n";
        CHECK(run("latest") == "!Asking the server|There is a newer version" && at() == "Download", "%s, %s", run("latest").c_str(), at().c_str());
        CHECK(lines().find("|Latest    v1.2.3|Download|") != std::string::npos, "%s", lines().c_str());
        CHECK(!exists(there), "looking downloads nothing");
        std::string r = run("download");
        CHECK(r.find("!Downloading: 0%|!Downloading: 8%") == 0 && r.find("|!Checking the file: ") != std::string::npos && ends(r, "|!Checking the signature|The file is complete") && at() == "Install", "%s, %s", r.c_str(), at().c_str());
        CHECK(lines() == "File      mzpico-update.uf2|Running   dev|Latest    v1.2.3|New       v1.2.3|Signature good|Install|", "%s", lines().c_str());
        CHECK(exists(there) && !exists(tmp) && readfile(there) == file && !g_fw_armed, "the file");
        CHECK(set("Update", form::ACT_SET, "", "install") == "" && g_fw_armed, "it can be installed");
        CHECK(set("Update", form::ACT_SET, "", "file", "") == "" && !g_fw_armed && lines().find("|Download|") != std::string::npos, "offered again: %s", lines().c_str());
        // the same file picked by hand
        CHECK(pick("sd:/mzpico-update.uf2") == "The file is complete" && lines().find("Signature good|") != std::string::npos, "%s", lines().c_str());
        // no good signature: refused and gone, while such a file on the SD card is up to the user
        for (const char* k : { "none", "other" }) {
            file = strcmp(k, "none") ? sign(k) : u; unlink(there.c_str());
            r = run("download");
            CHECK(ends(r, "|Refused: no good signature") && at() == "Download" && !exists(there) && !exists(tmp), "%s: %s, %s", k, r.c_str(), at().c_str());
            CHECK(set("Update", form::ACT_SET, "", "install") == "#-1" && lines().find("Install") == std::string::npos, "%s: Install", k);
        }
        writefile(root + "/bad.uf2", file);
        CHECK(pick("sd:/bad.uf2") == "The signature is NOT VALID" && lines().find("|Signature NOT VALID|Install|") != std::string::npos, "%s", lines().c_str());
        file = sign("spare");
        CHECK(ends(run("download"), "|The file is complete"), "the spare key");
        // ESC: while it asks, downloads, checks
        hold = true;
        CHECK(set("Update", form::ACT_SET, "", "latest") == "!Asking the server" && set("Update", form::ACT_SET, "", "latest", "") == "Stopped", "stopped asking");
        CHECK(run("latest") == "Still busy, try again", "%s", run("latest").c_str());
        hold = false; answer();
        CHECK(ends(run("latest"), "There is a newer version"), "again");
        CHECK(set("Update", form::ACT_SET, "", "download") == "!Downloading: 0%" && exists(tmp) && set("Update", form::ACT_SET, "", "download", "") == "Stopped" && !exists(tmp) && !fwup::fetch.busy(), "stopped downloading");
        unlink(there.c_str()); r = set("Update", form::ACT_SET, "", "download");
        for (int i = 0; i < 50 && r.find("!Checking") != 0; i++) r = set("Update", form::ACT_SET, "", "download", "+");
        CHECK(r.find("!Checking") == 0 && set("Update", form::ACT_SET, "", "download", "") == "Stopped" && fwup::session.state() == fwup::IDLE && !exists(tmp) && !exists(there), "stopped checking: %s", r.c_str());
        // a Z80 reset in the middle, with core 0 still writing
        hold = true;
        set("Update", form::ACT_SET, "", "download");
        dev->softReset();
        CHECK(!fwup::fetch.busy(), "reset");
        hold = false; answer();
        open_with(BASE);
        CHECK(!fwup::Fetch::held(), "the memory of the stopped download is not freed");
        CHECK(ends(run("download"), "|The file is complete") && !exists(tmp), "after the reset");
        // memory: every allocation of it fails once
        for (int k = 1; k < 12; k++) { set("Update", form::ACT_SET, "", "file", ""); g_mallocs = 0; g_fail_at = k; r = run("download"); g_fail_at = 0;
            CHECK(ends(r, "Not enough memory") || ends(r, "The file is complete") || r[0] == '#', "allocation %d: %s", k, r.c_str()); }
        // no SD card
        device_count = 1; strcpy(devices[0].name, "flash");
        set("Update", form::ACT_SET, "", "file", ""); latest = "v1.2.3 204800\n"; run("latest");
        { auto l = rows("Update"); CHECK(str(l.back(), 4) == "Download" && l.back()[1] & form::F_LOCK, "no SD card: %s", lines().c_str()); }
        strcpy(devices[0].name, "sd"); device_count = 2;
        g_sim_server = nullptr; g_sim_wifi_state = CloudWifiState::NOT_SUPPORTED;
        discard(true);
    }
    // --- the page "Receive" (issue #66): the MZ-800's side; tests/receive has the PC's
    {
        extern uint32_t g_rx_ms;
        const auto lines = [&]() { std::string s; for (auto& r : rows("Receive")) s += str(r, 4) + "|"; return s; };
        const auto sets = [&](const char* key, const char* v = "") { return set("Receive", form::ACT_SET, "", key, v); };
        // core 0: what rest_api.cpp does with one file
        const auto send = [&](const char* name, const std::string& b, bool replace) {
            rx::core0_poll();
            if (!rx::ask(name, (uint32_t)b.size(), replace, false)) return -1;
            sets("start", "+");
            if (rx::answer() != rx::OK) return (int)rx::answer();
            for (size_t at = 0; at < b.size(); ) { at += rx::put((const uint8_t*)b.data() + at, (uint32_t)(b.size() - at)); sets("start", "+"); }
            for (int i = 0; i < 9 && rx::result() == rx::WAIT; i++) sets("start", "+");
            return (int)rx::result();
        };
        system(("mkdir -p " + root + "/games " + root + "/dir").c_str());
        open_with(BASE);
        CHECK(names(0xFFFF).find("Receive") != std::string::npos, "in the list");
        CHECK(lines() == "Files from a PC, over WiFi|WiFi is not connected|Connect on the WiFi page|Into  sd:/|Start|" || lines().find("WiFi is not connected|Connect on the WiFi page|Into  sd:/|Start|") != std::string::npos, "%s", lines().c_str());
        CHECK(sets("start").find("WiFi is not connected") != std::string::npos && !rx::running(), "%s", sets("start").c_str());
        const uint8_t ip[4] = { 192, 168, 100, 123 }; memcpy(g_sim_ip, ip, 4);
        CHECK(lines().find("http://192.168.100.123|or http://mzpico.local|Into  sd:/|Start|") != std::string::npos, "%s", lines().c_str());
        // the folder: picked in its list, with F1, typed
        CHECK(sets("into", "sd:/games/<this folder>") == "" && lines().find("|Into  sd:/games|") != std::string::npos, "%s", lines().c_str());
        CHECK(sets("into", "flash:/<this folder>") == "" && lines().find("|Into  flash:/|") != std::string::npos, "%s", lines().c_str());
        CHECK(sets("into", "sd:/games/") == "" && lines().find("|Into  sd:/games|") != std::string::npos, "%s", lines().c_str());
        CHECK(sets("into", "sd:/nothere").find("There is no such folder") != std::string::npos && sets("into", "cloud:/").find("On sd:/ or flash:/ only") != std::string::npos && lines().find("|Into  sd:/games|") != std::string::npos, "refused");
        fcmd(form::OP_DIR, 0, "sd:/", "6"); { auto w = stream(pick::REC_SIZE); std::string s; for (size_t i = 1; i < w.size(); i++) s += str(w[i], 7) + "|";
            CHECK(!w.empty() && w[0][1] & pick::H_DIRS && s.find("games|") != std::string::npos && s.find("<this folder>|") != std::string::npos && s.find("ini") == std::string::npos, "%s", s.c_str()); }
        // on, two files, ESC
        CHECK(sets("start", "+") == "#-1", "nothing runs");
        CHECK(sets("start") == "!Code 0042: waiting" && sets("start", "+") == "!Code 0042: waiting", "%s", sets("start", "+").c_str());
        CHECK(sets("start", "x") == "#-1", "a value of no meaning");
        const std::string big(70000, 'q');
        CHECK(send("one.mzf", big, false) == rx::OK && readfile(root + "/games/one.mzf") == big, "one.mzf");
        CHECK(send("one.mzf", "new", false) == rx::EXISTS && send("one.mzf", "new", true) == rx::OK && readfile(root + "/games/one.mzf") == "new", "replaced");
        CHECK(sets("start", "+") == "!Code 0042: 2 files here", "%s", sets("start", "+").c_str());
        CHECK(sets("start", "") == "2 files received" && !rx::running(), "ended");
        CHECK(rx::holding(), "core 0 has not seen the end yet: the buffer is still held");
        rx::core0_poll();
        // ...and goes back with the next thing the MZ-800 asks, not with the next Receive or reset
        CHECK(rx::holding(), "nothing asked yet");
        cmd(uc::cmdX_IDLE);
        CHECK(!rx::holding(), "the next command gives the ended Receive's 16 KB back");
        // the folder a drive shows as a disk: new files, but none replaced
        sets("into", "sd:/dir"); fdc->setDriveContent(1, "sd:/dir"); fdc->dir[1] = true;
        sets("start"); writefile(root + "/dir/old.mzf", "old");
        CHECK(send("old.mzf", "new", true) == rx::IN_USE && readfile(root + "/dir/old.mzf") == "old" && send("fresh.mzf", "new", false) == rx::OK, "a folder shown as a disk");
        sets("start", ""); rx::core0_poll(); fdc->ejectDrive(1); fdc->dir[1] = false;
        // the ini, with and without unsaved changes
        sets("into", ""); CHECK(lines().find("|Into  sd:/|") != std::string::npos, "DEL: the default");
        setconfig("qd", "enabled", "false");
        sets("start"); CHECK(send("mzpico.ini", "x", true) == rx::UNSAVED && file() == BASE, "unsaved changes"); sets("start", ""); rx::core0_poll();
        discard();
        sets("start"); CHECK(send("mzpico.ini", "[menu]\r\n", true) == rx::OK && file() == "[menu]\r\n", "the ini"); sets("start", ""); rx::core0_poll();
        // a Z80 reset and leaving Setup end it
        sets("start"); rx::core0_poll(); dev->softReset(); CHECK(!rx::running(), "reset"); rx::core0_poll();
        open_with(BASE); sets("start"); rx::core0_poll(); CHECK(rx::is_open(), "open"); discard(true); CHECK(!rx::running(), "left"); rx::core0_poll();
        // memory: every allocation of it fails once
        open_with(BASE);
        for (int k = 1; k < 6; k++) { g_mallocs = 0; g_fail_at = k; const std::string r = sets("start"); g_fail_at = 0;
            CHECK(r.find("Not enough memory") != std::string::npos || r == "!Code 0042: waiting", "allocation %d: %s", k, r.c_str()); if (rx::running()) sets("start", ""); rx::core0_poll(); }
        memset(g_sim_ip, 0, 4);
        discard(true);
    }
    // ---- one editor at a time: the draft has an owner (unicard_web.cpp) ----
    {
        open_with(BASE); discard(true);                 // Setup was left: the draft is nobody's
        const std::string before = file();
        CHECK(dev->webSetupOpen() == UnicardDevice::WO_OK, "a browser opens Setup");
        CHECK(dev->webSetupOpen() == UnicardDevice::WO_OK, "and again: it is its own");
        St s = fcmd(form::OP_PAGES, 0, "");
        CHECK(!s.ok() && s.b[2] == uc::errWEB, "the MZ-800's Setup is told so (PAGES: %02x %02x)", s.b[0], s.b[2]);
        s = fcmd(form::OP_ROWS, 0, "card");
        CHECK(!s.ok() && s.b[2] == uc::errWEB, "and its pages too");
        s = setconfig("psg", "volume", "77");
        CHECK(!s.ok() && s.b[2] == uc::errWEB && file() == before, "SETCONFIG (the explorer's add to boot menu) is refused, the file untouched");
        s = audioset(0, 50);
        CHECK(!s.ok() && s.b[2] == uc::errWEB, "AUDIOSET is refused");
        s = wifiset("Other", "pw");
        CHECK(!s.ok() && s.b[2] == uc::errWEB, "WIFISET is refused");
        s = save();
        CHECK(!s.ok() && s.b[2] == uc::errWEB, "SAVE from the MZ-800 is refused");
        s = discard(true);
        CHECK(!s.ok() && s.b[2] == uc::errWEB && dev->draftOwner() == 2, "DISCARD from the MZ-800 does not take the browser's draft (owner %u)", dev->draftOwner());
        cmd(uc::cmdX_RESTART); s = st4();
        CHECK(!s.ok() && s.b[2] == uc::errWEB && dev->draftOwner() == 2, "RESTART from the MZ-800 is refused: it would throw the browser's changes away");
        cmd(uc::cmdX_INI); wr(0); wstr(""); s = st4();     // the whole command: mode 0, the sections as a stream
        CHECK((s.b[0] & 0x84) == 0x04, "reading the ini stays free: INI streams its records (%02x %02x)", s.b[0], s.b[2]);
        cmd(uc::cmdX_IDLE); s = st4(); rd(); rd();
        CHECK(s.ok(), "IDLE is answered");
        dev->webSetupClose();
        s = fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
        CHECK(s.ok(), "the browser left: the MZ-800's Setup opens");
        CHECK(dev->webSetupOpen() == UnicardDevice::WO_MZ, "and now the browser is told");
        dev->webSetupClose();
        CHECK(setconfig("psg", "volume", "35").unsaved() && file() == before, "closing from the browser did not take the MZ-800's draft: its change is unsaved");
        discard(true);
        CHECK(dev->webSetupOpen() == UnicardDevice::WO_OK, "Setup left on the MZ-800: the browser may");
        dev->softReset();
        CHECK(dev->draftOwner() == 0, "a Z80 reset ends the browser's draft");
        s = fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
        CHECK(s.ok() && dev->draftOwner() == 1, "and the MZ-800's Setup opens");
        discard(true);
        CHECK(dev->draftOwner() == 0, "left: nobody's");
        // another program's RESET command (0x00) ends it too
        CHECK(dev->webSetupOpen() == UnicardDevice::WO_OK && dev->draftOwner() == 2, "the browser again");
        cmd(uc::cmdRESET);
        CHECK(dev->draftOwner() == 0, "the Unicard RESET command ends the browser's draft");

        // ---- Setup's forms for the browser (unicard_web.cpp): the FORM command's own records ----
        {
            static char out[wj::BUF];
            const auto hex = [](const uint8_t* p, size_t n) { std::string h; char b[3]; for (size_t i = 0; i < n; i++) { snprintf(b, 3, "%02x", p[i]); h += b; } return h; };
            const auto part = [](const std::string& j, const char* name) { const std::string k = std::string("\"") + name + "\":\""; const size_t a = j.find(k); if (a == std::string::npos) return std::string("(none)"); const size_t e = j.find('"', a + k.size()); return j.substr(a + k.size(), e - a - k.size()); };
            const auto num = [](const std::string& j, const char* name) { const std::string k = std::string("\"") + name + "\":"; const size_t a = j.find(k); return a == std::string::npos ? -1 : atoi(j.c_str() + a + k.size()); };
            const auto wform = [&](const std::string& arg) { std::string a = arg; for (auto& c : a) if (c == '|') c = 0x1F; const size_t n = dev->webFormIdle(a.c_str(), out, sizeof(out)); return std::string(out, n); };
            const auto wfields = [&](const char* page) { std::string j; unsigned row = 0; bool end = false; int pieces = 0; while (!end && pieces++ < 20) { const size_t n = dev->webFieldsIdle(page, &row, out, sizeof(out), &end); CHECK(n < sizeof(out), "a piece fits its buffer (%u)", (unsigned)n); j.append(out, n); } return j; };
            // what the MZ-800 gets, page by page: the header and every row's FIELD
            s = fcmd(form::OP_PAGES, 0, "");
            std::vector<std::string> pages;
            for (auto& r : stream(form::PAGE_SIZE)) { if (r[0] == form::K_FORM) pages.push_back(str(r, 1)); else if (r[0] == form::K_CARD) pages.push_back("card"); else if (r[0] == form::K_SOUND) pages.push_back("sound"); }
            pages.push_back("=psg"); pages.push_back("dev=fdc"); pages.push_back("ini"); pages.push_back("types");
            std::vector<std::string> want_head, want_fields, want_rows;
            for (auto& pg : pages) {
                auto r = rows(pg.c_str());
                want_head.push_back(r.empty() ? "" : hex(r[0].data(), r[0].size()));
                { std::string all; for (auto& x : r) all += hex(x.data(), x.size()); want_rows.push_back(all); }
                std::string f;
                for (size_t i = 1; i < r.size(); i++) {
                    CHECK(fcmd(form::OP_FIELD, (uint8_t)(i - 1), pg.c_str()).ok(), "FIELD %u of %s", (unsigned)i - 1, pg.c_str());
                    uint8_t b[form::FIELD_SIZE]; for (auto& x : b) x = rd();
                    f += hex(b, sizeof(b));
                }
                want_fields.push_back(f);
            }
            discard(true);
            CHECK(pages.size() >= 9, "the pages of this board (%u)", (unsigned)pages.size());
            // nobody's Setup: reading works, changing does not
            CHECK(part(wfields("Drives"), "fields") == want_fields[std::find(pages.begin(), pages.end(), "Drives") - pages.begin()], "read with Setup closed");
            // a change needs no opening: it takes Setup for the browser, and Setup is given back when nothing is unsaved
            { std::string j0 = wform("3|0|=psg|psg|volume|33");
              CHECK(j0.find("\"ok\":true") != std::string::npos && num(j0, "unsaved") != 0 && dev->draftOwner() == 2, "the first change takes Setup for the browser: %s", j0.c_str());
              CHECK(!fcmd(form::OP_PAGES, 0, "").ok(), "the MZ-800's Setup is told while that is unsaved");
              j0 = wform("6|0||||");
              CHECK(num(j0, "unsaved") == 0 && dev->draftOwner() == 0, "discarded: Setup is nobody's again");
              j0 = wform("3|3|=psg|psg|nosuchkey|");
              CHECK(j0.find("\"ok\":true") != std::string::npos && dev->draftOwner() == 0, "a question that writes nothing keeps Setup from nobody: %s", j0.c_str());
              s = fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
              CHECK(s.ok(), "and the MZ-800's Setup opens");
              discard(true); }
            // the browser's
            const std::string file0 = file();
            CHECK(dev->webSetupOpen() == UnicardDevice::WO_OK, "the browser opens Setup");
            for (size_t i = 0; i < pages.size(); i++) {
                const std::string j = wfields(pages[i].c_str());
                CHECK(j.find("\"ok\":true") != std::string::npos && j.back() == '\n' && j[j.size() - 2] == '}', "%s: whole JSON (%.50s)", pages[i].c_str(), j.c_str());
                CHECK(part(j, "head") == want_rows[i] && want_rows[i].substr(0, 2 * form::ROW_SIZE) == want_head[i], "%s: the head is the ROWS command's whole answer", pages[i].c_str());
                CHECK(part(j, "fields") == want_fields[i], "%s: every FIELD is the FIELD command's (%u of %u hex digits)", pages[i].c_str(), (unsigned)part(j, "fields").size(), (unsigned)want_fields[i].size());
                CHECK(num(j, "rows") * 2 * (int)form::FIELD_SIZE == (int)want_fields[i].size() && num(j, "unsaved") == 0 && num(j, "owner") == 2, "%s: rows, unsaved, owner", pages[i].c_str());
                // one row, and the rows, as single commands
                const std::string one = wform("2|0|" + pages[i] + "|||");
                if (!want_fields[i].empty()) CHECK(part(one, "data") == want_fields[i].substr(0, 2 * form::FIELD_SIZE), "%s: FIELD 0 alone", pages[i].c_str());
                CHECK(part(wform("1|0|" + pages[i] + "|||"), "data").substr(0, 2 * form::ROW_SIZE) == want_head[i] && num(wform("1|0|" + pages[i] + "|||"), "rec") == (int)form::ROW_SIZE, "%s: ROWS alone", pages[i].c_str());
            }
            CHECK(file() == file0 && dev->draftOwner() == 2, "opening every page changed nothing in the file");
            CHECK(num(wform("1|0|Devices|||"), "unsaved") == 0, "and nothing in the draft");
            cmd(uc::cmdX_IDLE); s = st4(); rd(); rd();
            CHECK(s.ok() && s.b[1] == uc::cmdX_IDLE, "the device's command state is the Z80's again after the jobs");
            // a change: in the draft, then in the file
            std::string j = wform("3|0|=psg|psg|volume|33");
            CHECK(j.find("\"ok\":true") != std::string::npos && num(j, "unsaved") != 0 && part(j, "data").size() == 2 * form::RESULT_SIZE && part(j, "data").substr(0, 2) == "00", "SET from the browser: %s", j.c_str());
            CHECK(file() == file0, "unsaved: the file is as it was");
            CHECK(part(wfields("=psg"), "fields") != want_fields[std::find(pages.begin(), pages.end(), "=psg") - pages.begin()], "the page shows the new value");
            // the same through the whole way: core 0 asks, the Z80's IDLE carries it
            { const uint8_t* d = nullptr; size_t n = 0;
              CHECK(wj::ask(wj::OP_FIELDS, "ini"), "core 0 asks for a page's rows");
              std::string got; int idles = 0;
              for (;;) { cmd(uc::cmdX_IDLE); s = st4(); rd(); rd(); idles++; CHECK(s.ok() && s.b[1] == uc::cmdX_IDLE && s.b[2] == 2, "IDLE's own answer around a slice");
                         const wj::Take t = wj::take(&d, &n); if (t == wj::T_WAIT) break; got.append((const char*)d, n); wj::sent(); if (t != wj::T_DATA || idles > 20) break; }
              CHECK(part(got, "fields") == want_fields[std::find(pages.begin(), pages.end(), "ini") - pages.begin()] && got.back() == '\n', "the rows of a page, carried by IDLE in %d slices", idles); }
            // a list the Z80 is reading is not ended by a job
            cmd(uc::cmdREADDIR); wstr("sd:/"); s = st4();
            CHECK(part(wform("1|0|Drives|||"), "error") == "file" && part(wfields("Drives"), "error") == "file", "no form job while the Z80 reads a list");
            cmd(uc::cmdSTSR); CHECK(st() & 0x04, "and the list goes on");
            cmd(uc::cmdCLOSE); st4();
            // Save checks first, as the MZ-800's Setup does: a port list of the wrong length is a card that halts
            wform("3|0|=psg|psg|read_ports|0x10,0x11,0x12");
            j = wform("5|0||||");
            CHECK(part(j, "error") == "check" && num(j, "errors") >= 1 && file() == file0, "Save is held back by the check: %s", j.c_str());
            j = wform("5|1||||");
            CHECK(j.find("\"ok\":true") != std::string::npos && file().find("read_ports") != std::string::npos && dev->draftOwner() == 0, "saved all the same: %s", j.c_str());
            wform("3|2|=psg|psg|read_ports|");
            j = wform("5|0||||");
            CHECK(file().find("read_ports") == std::string::npos, "and taken out again");
            CHECK(j.find("\"ok\":true") != std::string::npos && num(j, "unsaved") == 0 && file() != file0 && file().find("volume") != std::string::npos && file().find("33") != std::string::npos, "SAVE from the browser: %s", j.c_str());
            wform("3|0|=psg|psg|volume|44");
            j = wform("6|1||||");
            CHECK(j.find("\"ok\":true") != std::string::npos && num(j, "unsaved") == 0 && dev->draftOwner() == 0 && file().find("44") == std::string::npos, "DISCARD drops the change and gives Setup back: %s", j.c_str());
            wform("3|2|=psg|psg|volume|"); wform("5|0||||");
            { const auto count = [](const std::string& t) { size_t n = 0; for (size_t i = t.find("33"); i != std::string::npos; i = t.find("33", i + 1)) n++; return n; };
              CHECK(count(file()) == count(file0), "back to the default and saved: the value is out of the file"); }
            // what is refused
            CHECK(part(wform("0|0||||"), "error") == "param" && dev->draftOwner() == 0, "PAGES is the MZ-800's way in, not the browser's");
            CHECK(part(wform("3|0|Receive||start|"), "error") == "page" && part(wform("3|0|Update||file|x"), "error") == "page", "Receive and Update act on the MZ-800 only");
            CHECK(dev->draftOwner() == 0, "a refusal takes Setup from nobody");
            CHECK(part(wform("5|0||||"), "error") == "closed" && part(wform("6|0||||"), "error") == "closed" && dev->draftOwner() == 0, "Save and Discard with nothing unsaved say so");
            CHECK(part(wform(std::string("3|0|=psg|psg|") + std::string(40, 'k') + "|v"), "error") == "param" && dev->draftOwner() == 0, "too long: refused, Setup nobody's (owner %u)", dev->draftOwner());
            CHECK(part(wform("3|0|nosuchpage||x|"), "error") == "card" && num(wform("3|0|nosuchpage||x|"), "code") == uc::errBAD_PARAM, "a page that is not there: the card's own error");
            CHECK(part(wform("3|0|=psg"), "error") == "param", "parameters missing");
            wform("3|0|=psg|psg|volume|55");
            cmd(uc::cmdFDDMOUNT); wr(0); wstr("sd:/x.dsk"); s = st4();
            CHECK(!s.ok() && s.b[2] == uc::errWEB, "a mount from the explorer is refused while the browser has unsaved changes (%02x %02x)", s.b[0], s.b[2]);
            wform("6|0||||");
            cmd(uc::cmdFDDMOUNT); wr(0); wstr("sd:/x.dsk"); s = st4();
            CHECK(s.ok() || s.b[2] != uc::errWEB, "and not after they are discarded (%02x %02x)", s.b[0], s.b[2]);
            dev->webSetupClose();
            s = fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
            CHECK(part(wform("3|0|=psg|psg|volume|33"), "error") == "mz" && part(wfields("card"), "fields").size() > 0, "Setup on the MZ-800: the browser reads and is told who edits");
            discard(true);
        }

        // ---- the whole way: core 0 asks, the Z80's IDLE runs the job in this device ----
        { const uint8_t* d = nullptr; size_t n = 0;
          CHECK(wj::ask(wj::OP_SETUP_OPEN, ""), "core 0 asks for Setup");
          CHECK(wj::take(&d, &n) == wj::T_WAIT && dev->draftOwner() == 0, "nothing happens before the MZ-800 asks");
          cmd(uc::cmdX_IDLE); s = st4(); const uint8_t wifi = rd(), flags = rd();
          CHECK(s.ok() && s.b[1] == uc::cmdX_IDLE && s.b[2] == 2 && flags == 0, "IDLE's own answer follows the job (%02x %02x %02x, wifi %u)", s.b[0], s.b[1], s.b[2], wifi);
          CHECK(wj::take(&d, &n) == wj::T_END && std::string((const char*)d, n) == "{\"ok\":true}\n" && dev->draftOwner() == 2, "the job opened Setup for the browser");
          wj::sent();
          CHECK(!fcmd(form::OP_PAGES, 0, "").ok(), "and the MZ-800 is refused");
          CHECK(wj::ask(wj::OP_SETUP_PAGES, ""), "the page list");
          cmd(uc::cmdX_IDLE); st4(); rd(); rd();
          CHECK(wj::take(&d, &n) == wj::T_END && std::string((const char*)d, n).find("{\"k\":0,\"n\":\"Card\"}") != std::string::npos && std::string((const char*)d, n).find("\"n\":\"Exit\"}]}") != std::string::npos, "comes as JSON: %.60s", n ? (const char*)d : "");
          wj::sent();
          CHECK(wj::ask(wj::OP_SETUP_CLOSE, ""), "closing");
          cmd(uc::cmdX_IDLE); st4(); rd(); rd();
          CHECK(wj::take(&d, &n) == wj::T_END && dev->draftOwner() == 0, "the job closed it");
          wj::sent();
          // a file open on the Z80 when the job runs: told so, and IDLE's answer is still its own
          cmd(uc::cmdOPEN); wr(FA_READ); wstr("sd:/a.dsk"); st4();
          CHECK(wj::ask(wj::OP_SETUP_OPEN, ""), "asked with a file open");
          cmd(uc::cmdX_IDLE); s = st4(); rd(); rd();
          CHECK(s.ok() && wj::take(&d, &n) == wj::T_END && std::string((const char*)d, n).find("\"error\":\"file\"") != std::string::npos && dev->draftOwner() == 0, "refused: a file is open");
          wj::sent();
          cmd(uc::cmdCLOSE); }

        // ---- a plain WiFi password is scrambled when a browser opens Setup, as when the MZ-800 does ----
        dev->softReset();
        writefile(INI, BASE + "wifi_password=plainpassword\r\n");
        CHECK(dev->webSetupOpen() == UnicardDevice::WO_OK && !has("wifi_password=plainpassword") && has("wifi_password_enc="), "the plain password went scrambled into the file");
        dev->webSetupClose();
        writefile(INI, before);
        // the Z80 holds a file: its FIL is what the ini is read with
        cmd(uc::cmdOPEN); wr(FA_READ); wstr("sd:/a.dsk"); s = st4();
        CHECK(s.ok() && dev->webSetupOpen() == UnicardDevice::WO_FILE, "a file open on the MZ-800: not now");
        cmd(uc::cmdCLOSE);
        CHECK(dev->webSetupOpen() == UnicardDevice::WO_OK, "closed: now");
        dev->webSetupClose();
        CHECK(file() == before, "none of it touched the file");
    }
    // ---- the web password's record (web_auth.hpp): in the file at once, whoever holds a draft ----
    {
        static const char REC[] = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";      // 54: forty zero bytes
        static const char REC2[] = "c2FsdHNhbHQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";     // "saltsalt", then zeros
        dev->softReset();
        writefile(INI, BASE);
        // no draft: straight into the file
        CHECK(dev->webPasswordStore(REC) == UnicardDevice::WS_OK && has("web_password_enc=v1:"), "stored: %s", file().c_str());
        { char text[64]; std::string v = file(); v = v.substr(v.find("web_password_enc=") + 17); v = v.substr(0, v.find('\r'));
          CHECK(wifi_secret::decode(v.c_str(), text) == 0 && !strcmp(text, REC), "scrambled as the WiFi password is: this card reads it back");
          wa::boot(v.c_str()); uint8_t salt[wa::SALT], nonce[wa::NONCE]; wa::hello(1, salt, nonce);
          CHECK(wa::is_set() && !memcmp(salt, "\0\0\0\0\0\0\0\0", 8), "and the next boot has the password"); }
        // Setup open on the MZ-800 with an unsaved change: the file gets the record now, nothing new is unsaved,
        // and Save keeps it
        fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
        setconfig("psg", "volume", "44");
        const std::string unsaved = stars();
        { static snap::State before, after; snap::read(before);
          CHECK(dev->webPasswordStore(REC2) == UnicardDevice::WS_OK, "stored with a draft open");
          snap::read(after);
          CHECK(after.web_seq == (uint8_t)(before.web_seq + 1) && !strcmp(after.web_rec, REC2), "core 0 gets the stored record with the snapshot (%u -> %u, %s)", before.web_seq, after.web_seq, after.web_rec); }
        { char text[64]; std::string v = file(); v = v.substr(v.find("web_password_enc=") + 17); v = v.substr(0, v.find('\r'));
          CHECK(wifi_secret::decode(v.c_str(), text) == 0 && !strcmp(text, REC2) && !has("volume=44") && !has("volume = 44"), "in the file at once, the draft's change is not"); }
        CHECK(stars() == unsaved, "nothing more is unsaved (%s / %s)", stars().c_str(), unsaved.c_str());
        CHECK(row("=cloud", "web_pass") == "(no row)" && row("=cloud", "wifi_ssid") != "(no row)", "the record is not a row of All settings: %s", row("=cloud", "web_pass").c_str());
        save();
        { char text[64]; std::string v = file(); const size_t at = v.find("web_password_enc=");
          v = at == std::string::npos ? "" : v.substr(at + 17); v = v.substr(0, v.find('\r'));
          CHECK(wifi_secret::decode(v.c_str(), text) == 0 && !strcmp(text, REC2) && (has("volume=44") || has("volume = 44")), "Save keeps the record and writes the change"); }
        // discarded changes do not take it away either
        setconfig("psg", "volume", "55");
        CHECK(dev->webPasswordStore(REC) == UnicardDevice::WS_OK, "stored again");
        discard(true);
        { char text[64]; std::string v = file(); v = v.substr(v.find("web_password_enc=") + 17); v = v.substr(0, v.find('\r'));
          CHECK(wifi_secret::decode(v.c_str(), text) == 0 && !strcmp(text, REC), "Discard does not touch it"); }
        // a file open on the Z80
        cmd(uc::cmdOPEN); wr(FA_READ); wstr("sd:/a.dsk"); st4();
        CHECK(dev->webPasswordStore(REC2) == UnicardDevice::WS_FILE, "a file open on the MZ-800: not now");
        cmd(uc::cmdCLOSE);
        // the whole way: core 0 asks, and the job runs in Receive's poll (the page that shows the code)
        { const uint8_t* d = nullptr; size_t n = 0;
          const auto sets = [&](const char* key, const char* v = "") { return set("Receive", form::ACT_SET, "", key, v); };
          fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
          memcpy(g_sim_ip, "\xC0\xA8\x64\x7B", 4);
          sets("start");
          CHECK(rx::running() && wj::ask(wj::OP_WEB_PASSWORD, REC2), "Receive waits, core 0 asks");
          sets("start", "+");
          CHECK(wj::take(&d, &n) == wj::T_END && std::string((const char*)d, n) == "{\"ok\":true}\n", "the job ran in Receive's poll");
          wj::sent();
          char text[64]; std::string v = file(); v = v.substr(v.find("web_password_enc=") + 17); v = v.substr(0, v.find('\r'));
          CHECK(wifi_secret::decode(v.c_str(), text) == 0 && !strcmp(text, REC2), "and the record is in the file");
          // Setup's forms are not run from Receive's poll: that is the FORM command at work
          CHECK(wj::ask(wj::OP_FORM, "1\x1F" "0\x1F" "Drives\x1F\x1F\x1F"), "core 0 asks for a page while Receive waits");
          const std::string said = sets("start", "+");
          CHECK(wj::take(&d, &n) == wj::T_END && std::string((const char*)d, n).find("\"error\":\"mz\"") != std::string::npos, "refused: %.80s", d ? std::string((const char*)d, n).c_str() : "");
          wj::sent();
          CHECK(said.find("Code ") != std::string::npos && rx::running(), "and Receive's own answer is whole: '%s'", said.c_str());
          CHECK(wj::ask(wj::OP_FIELDS, "Drives"), "the rows of a page likewise");
          sets("start", "+");
          CHECK(wj::take(&d, &n) == wj::T_END && std::string((const char*)d, n).find("\"error\":\"mz\"") != std::string::npos, "refused");
          wj::sent();
          sets("start", ""); rx::core0_poll(); memset(g_sim_ip, 0, 4);
          discard(true); }
        writefile(INI, BASE);
    }
    delete dev;

    printf("draft: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
