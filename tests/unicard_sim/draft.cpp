// Settings' unsaved changes (issue #57, src/mz_devices/unicard_draft.cpp)
// through the port handlers, as the setup program sends them: what is in the
// file, what the pages show, what the card runs with - after a change, a
// save, a discard and a Z80 reset. The Pico W code paths (WIFI_SECRET_SIM).
// malloc is wrapped (run.sh, -Wl,--wrap=malloc): any allocation can fail.
#include "unicard.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "device.hpp"
#include "file.hpp"
#include "ini_check.hpp"
#include "wifi_secret.hpp"
#include DEFAULT_INI_INC   // const char mzpico_default_ini[] (src/fatfs_disk.c)
#include <cstdio>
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
struct St { uint8_t b[4]; bool ok() const { return !(b[0] & 0x80); } bool unsaved() const { return b[2] == 1; } int ff() const { return b[0] & 0x80 && b[2] == uc::errFATFS ? b[3] : -1; } };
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
static bool star(const char* page = "Devices") { auto r = rows(page); return !r.empty() && (r[0][1] & form::PF_UNSAVED); }
static std::string row(const char* page, const char* begins) {
    for (auto& r : rows(page)) if (str(r, 4).find(begins) == 0) return str(r, 4);
    return "(no row)";
}
// SET: the message, "!" before it when refused, "#<code>" for an error
static std::string set(const char* page, uint8_t act, const char* sec, const char* key, const std::string& val = "") {
    const St s = fcmd(form::OP_SET, act, page, sec, key, val);
    if (!s.ok()) return "#" + std::to_string(s.ff());
    Rec r(form::RESULT_SIZE); for (auto& b : r) b = rd();
    return (r[0] ? "!" : "") + str(r, 2);
}
static St setconfig(const char* sec, const char* key, const char* val) { cmd(uc::cmdX_SETCONFIG); wstr(sec); wstr(key); wstr(val); return st4(); }
static St wifiset(const char* ssid, const char* pass) { cmd(uc::cmdX_WIFISET); wstr(ssid); wstr(pass); return st4(); }
static St audioset(uint8_t ctrl, uint8_t v) { cmd(uc::cmdX_AUDIOSET); wstr("psg"); wr(ctrl); wr(v); return st4(); }
static St save(const char* sec = "") { return fcmd(form::OP_SAVE, 0, "", sec); }
static St discard(bool leave = false) { return fcmd(form::OP_DISCARD, leave, ""); }
// GETCONFIG menu, as the boot menu reads it
static std::string menu() {
    std::string l;
    cmd(uc::cmdX_GETCONFIG); wstr("menu");
    while (st() & 0x04) { char rec[80]; for (auto& c : rec) c = (char)rd(); l += std::string(rec) + "=" + std::string(rec + 16) + " "; }
    return l;
}
static std::vector<Rec> inicheck() { cmd(uc::cmdX_INICHECK); return stream(sizeof(IniCheckRecord)); }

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
    stream(form::PAGE_SIZE);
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
    CHECK(set("dev=qd", form::ACT_NEXT, "qd", "enabled") == "Set: save+restart on Config", "a change");
    CHECK(file() == BASE, "the file is untouched");
    CHECK(star(), "unsaved is in the page header");
    CHECK(row("Devices", "Quick").find("off") != std::string::npos, "read back: '%s'", row("Devices", "Quick").c_str());
    CHECK(set("dev=qd", form::ACT_NEXT, "qd", "enabled") == "Set: save+restart on Config" && !star() && file() == BASE, "changed back: nothing unsaved");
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
    CHECK(setconfig("fdc", "image_disk1", "").unsaved() && setconfig("fdc", "image_disk1", "sd:/a.dsk").unsaved(), "removed and added again: it moved to the end of its section");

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
        // ... of a save of the WiFi page, and of WIFISET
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
        setconfig("qd", "enabled", "false");
        refused = 0;
        for (int n = 1; n < 40; n++) {
            g_mallocs = 0; g_fail_at = n;
            const St s = save("cloud");
            g_fail_at = 0;
            if (s.ok()) break;
            refused++;
            CHECK(s.ff() == FR_NOT_ENOUGH_CORE && file() == BASE && star() && rows("=cloud").size() > 1, "save of the WiFi page, malloc %d fails: nothing written, nothing lost", n);
        }
        CHECK(refused >= 6 && has("wifi_ssid=Other") && !has("enabled=false") && star(), "saved in the end (%d refused)", refused);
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
        { const St s = save("cloud"); CHECK(s.ok() && s.unsaved(), "Save? Y: the other change stays unsaved"); }
        CHECK(value("wifi_ssid") == "Other" && value("net_port") == "80" && wifi_secret::decode(value("wifi_password_enc").c_str(), pw) == 0 && !strcmp(pw, "otherpassword") && value("wifi_password").empty(), "only the network and its password are in the file, scrambled");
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
        wifiset("Other", "otherpassword"); CHECK(save("cloud").ok() && value("wifi_ssid") == "Other", "the first network, saved");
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
        CHECK(!save("fdc").ok(), "no other section is saved alone");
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
    CHECK(!inicheck().empty() && str(inicheck()[0], 18) != "read_ports", "another file is the next boot's: that one is checked");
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
    // Settings opened twice (the first one was not left): the old draft goes
    open_with(BASE); setconfig("qd", "enabled", "false");
    fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
    CHECK(!star() && file() == BASE, "a new Settings starts clean");

    // --- 14. the default ini: size of the draft
    open_with(mzpico_default_ini);
    set("dev=qd", form::ACT_NEXT, "qd", "enabled");
    CHECK(star(), "default ini");
    printf("default ini: %zu bytes\n", strlen(mzpico_default_ini));
    delete dev;

    printf("draft: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
