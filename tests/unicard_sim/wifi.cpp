// The scrambled WiFi password through the real unicard.cpp (run.sh builds
// this with -DWIFI_SECRET_SIM: the code Pico W builds have, on the host).
// What the Z80 can see and do: WIFISET, the conversion when Settings opens,
// Options (FORM), INI mode 3, GETCONFIG, WIFISTATUS - and what the card
// joins with at boot for each combination of the two keys.
#include "unicard.hpp"
#include "wifi_secret.hpp"
#include "cloud_fs.hpp"
#include "device.hpp"
#include "file.hpp"
#include "config.hpp"
#include "setup_form.hpp"
#include "ini_check.hpp"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <fstream>

FDCDevice* fdc = nullptr; QDDevice* qd = nullptr;
DEV_ENTRY devices[MAX_DEVICES]; uint8_t device_count = 0;
std::vector<std::pair<std::string, SectionConfig>> picoConfig;
std::string picoConfigPath;

void ini_check_env(IniCheckEnv& e) { e = IniCheckEnv(); e.deluxe = true; e.menu_size = 12042; e.explorer_size = 23029; e.file_source_size = 664; }

static UnicardDevice* dev;
static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void cmd(uint8_t c) { dev->getWriteMappings()[0].fn(dev, 0x50, c, 0); }
static void wr(uint8_t b) { dev->getWriteMappings()[1].fn(dev, 0x51, b, 0); }
static uint8_t rd() { uint8_t v = 0xEE; dev->getReadMappings()[1].fn(dev, 0x51, &v, 0); return v; }
static uint8_t st() { uint8_t v = 0xEE; dev->getReadMappings()[0].fn(dev, 0x50, &v, 0); return v; }
static void st4(uint8_t s[4]) { for (int i = 0; i < 4; i++) s[i] = st(); }
static void wstr(const char* s) { while (*s) wr((uint8_t)*s++); wr(0x0D); }

static const std::string root = "/tmp/unicard_wifi_root", fl = "/tmp/unicard_wifi_flash";
static const std::string INI = root + "/mzpico.ini";
static void writefile(const std::string& p, const std::string& c) { std::ofstream f(p, std::ios::binary); f << c; }
static std::string slurp() { std::ifstream f(INI, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }

// Everything the Z80 read from the data port since the last reset of the log
static std::string seen;
static uint8_t rdl() { const uint8_t v = rd(); seen += (char)v; return v; }

// The ini as the card has it after a boot. device.cpp keeps only [menu] and
// [explorer] in memory (picoConfig); [cloud] gets there when one of its keys
// is written (setConfigKey) - in_memory: as if that had happened before
static SectionConfig g_cloud;            // [cloud] as boot reads it: the last definition wins
static void boot_ini(const std::string& text, bool in_memory = false) {
    writefile(INI, text);
    picoConfig.clear();
    SectionConfig& cloud = g_cloud;
    cloud.clear();
    std::string a, v;
    bool in_cloud = false, any = false;
    for (const char* p = text.c_str(); *p; ) {
        const char* nl = strchr(p, '\n');
        const char* e = nl ? nl : p + strlen(p);
        const int t = form::ini_line(p, e, a, v);
        if (t == 1) { in_cloud = form::lower(a) == "cloud"; any |= in_cloud; }
        else if (t == 2 && in_cloud) {
            size_t i = 0;
            for (; i < cloud.size(); i++) if (cloud[i].first == form::lower(a)) break;
            if (i < cloud.size()) cloud[i].second = v; else cloud.emplace_back(form::lower(a), v);
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (any && in_memory) picoConfig.emplace_back("cloud", cloud);
}
// The next boot: [cloud] of the file as it is now
static std::string at_boot(const char* key) {
    const auto mem = picoConfig;
    boot_ini(slurp());
    picoConfig = mem;
    for (auto& kv : g_cloud) if (kv.first == key) return kv.second;
    return "";
}
static std::string cfg(const char* key) {
    for (auto& s : picoConfig) if (s.first == "cloud") for (auto& kv : s.second) if (kv.first == key) return kv.second;
    return "";
}
// The value of a [cloud] key in the file ("" = no such line)
static std::string in_file(const char* key) {
    const std::string s = slurp(), k = std::string("\n") + key + "=";
    const size_t at = s.find(k);
    if (at == std::string::npos) return "";
    const size_t b = at + k.size(), e = s.find("\r\n", b);
    return s.substr(b, e - b);
}
#ifdef MZPICO_WIFI_SECRET
// What the card joins with at boot: device.cpp hands both keys to
// wifi_secret::boot() and passes the plain one on; core 0 resolves the
// scrambled one before the first join (cloud_fs.cpp)
struct Join { std::string pass; bool unreadable; };
static Join boot_join() {
    char pass[64];
    wifi_secret::set_unreadable(false);
    const std::string plain = at_boot("wifi_password"), enc = at_boot("wifi_password_enc");
    wifi_secret::boot(plain.c_str(), enc.c_str());
    snprintf(pass, sizeof(pass), "%s", plain.c_str());
    wifi_secret::boot_resolve(pass, sizeof(pass));
    return {pass, wifi_secret::unreadable()};
}

#endif

static void fcmd(uint8_t op, uint8_t n, const char* page, const char* sec = "", const char* key = "", const char* val = "") {
    cmd(uc::cmdX_FORM); wr(op); wr(n); wstr(page); wstr(sec); wstr(key); wstr(val);
}
static std::vector<std::vector<uint8_t>> stream(int size) {
    std::vector<std::vector<uint8_t>> recs;
    for (int guard = 0; guard < 200; guard++) {
        cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
        std::vector<uint8_t> r(size); for (int i = 0; i < size; i++) r[i] = rdl(); recs.push_back(r);
    }
    return recs;
}
static std::vector<uint8_t> out(int n) {
    std::vector<uint8_t> r(n); uint8_t s[4]; st4(s);
    if (s[0] & 0x80) { r.clear(); return r; }
    for (int i = 0; i < n; i++) r[i] = rdl();
    return r;
}
static std::string str(const std::vector<uint8_t>& r, int off) { return std::string((const char*)r.data() + off); }
// Settings is opened; unless it stays open (a draft: draft.cpp), what follows
// writes the file at once
static void settings_open(bool stay = false) {
    fcmd(form::OP_PAGES, 0, ""); stream(form::PAGE_SIZE);
    if (!stay) { fcmd(form::OP_DISCARD, 1, ""); uint8_t s[4]; st4(s); }
}
static std::vector<uint8_t> wifistatus() {
    cmd(uc::cmdX_WIFISTATUS);
    uint8_t s[4]; st4(s);
    std::vector<uint8_t> r(s[2]);
    for (auto& b : r) b = rdl();
    return r;
}
// The row of a key on the Options page of [cloud]: its text, and its FIELD record
static int cloud_row(const char* key, std::string& text, std::vector<uint8_t>& field) {
    fcmd(form::OP_ROWS, 0, "=cloud");
    auto rows = stream(form::ROW_SIZE);
    for (size_t i = 1; i < rows.size(); i++) {
        fcmd(form::OP_FIELD, (uint8_t)(i - 1), "=cloud");
        auto f = out(form::FIELD_SIZE);
        if (f.size() && str(f, 40) == key) { text = str(rows[i], 4); field = f; return (int)i - 1; }
    }
    return -1;
}

// The checks before "Restart the card" (INICHECK 0xB3): both keys are known to
// it, and whatever is wrong around them, a record holds neither value
static void ini_check_records() {
    const std::string ENC = "v1:Y_AMqLcJa_cqpp7QWFXadOL_wv77kesiOnaYGPfOs9mvFXz23X-NTiOanosBPCaX2vk3eYy0irCgdxVpMFBirQBC_5M0fhXbNzYrvciTzTuWvUF-ppCtbVUzVmQ";
    const std::string head = "[sramdisk]\r\n[pico_mgr]\r\n";
    const auto records = [&](const std::string& ini) {
        writefile(INI, ini);
        seen.clear();
        cmd(uc::cmdX_INICHECK);
        return stream(sizeof(IniCheckRecord));
    };
    for (const std::string& kv : { "wifi_password_enc=" + ENC, std::string("wifi_password=PlainSecretPass"), "wifi_password=PlainSecretPass\r\nwifi_password_enc=" + ENC })
        CHECK(records(head + "[cloud]\r\nwifi_ssid=Home\r\n" + kv + "\r\n").empty(), "INICHECK: no problem in '%.24s...'", kv.c_str());
    // a line the parser refuses, keys in a section that does not have them, a mistyped section
    const std::string bad[] = {
        head + "[cloud]\r\nwifi_password PlainSecretPass\r\n",
        head + "[cloud]\r\nwifi_password_enc " + ENC + "\r\n",
        "[sramdisk]\r\n[pico_mgr]\r\nwifi_password=PlainSecretPass\r\nwifi_password_enc=" + ENC + "\r\n",
        head + "[cloud2]\r\nwifi_password=PlainSecretPass\r\nwifi_password_enc=" + ENC + "\r\n",
        head + "[fdc]\r\nbase_port=PlainSecretPass\r\nimage_disk1=" + ENC + "\r\nenabled=PlainSecretPass\r\n",
    };
    for (const std::string& ini : bad) {
        const auto r = records(ini);
        CHECK(!r.empty(), "INICHECK: something is said about '%.60s...'", ini.c_str() + 26);
        CHECK(seen.find("SecretPass") == std::string::npos && seen.find(ENC.substr(3, 8)) == std::string::npos, "INICHECK: no record holds a password or a scrambled value");
    }
}

int main() {
    system(("rm -rf " + root + " " + fl + " && mkdir -p " + root + " " + fl).c_str());
    ffstub_init(root.c_str(), fl.c_str());
    strcpy(devices[0].name, "sd"); strcpy(devices[1].name, "flash"); device_count = 2;
    FDCDevice fdcdev; QDDevice qddev; fdc = &fdcdev; qd = &qddev;
    dev = new UnicardDevice();
    dev->init();
    dev->readConfig(nullptr);
    picoConfigPath = "sd:/mzpico.ini";
#ifndef MZPICO_WIFI_SECRET
    // ===== a board without WiFi (this file built without WIFI_SECRET_SIM):
    // no scrambling, no conversion - but an ini with a password in it shows
    // the same "********" and sends the Z80 nothing of it =====
    {
        const std::string ENC = "v1:Y_AMqLcJa_cqpp7QWFXadOL_wv77kesiOnaYGPfOs9mvFXz23X-NTiOanosBPCaX2vk3eYy0irCgdxVpMFBirQBC_5M0fhXbNzYrvciTzTuWvUF-ppCtbVUzVmQ";
        const std::string both = "[cloud]\r\nwifi_ssid=Home\r\nwifi_password=PlainSecretPass\r\nwifi_password_enc=" + ENC + "\r\nnet_port=81\r\n";
        const std::string plain_only = "[cloud]\r\nwifi_ssid=Home\r\nwifi_password=PlainSecretPass\r\nnet_port=81\r\n";
        const std::string enc_only = "[cloud]\r\nwifi_ssid=Home\r\nwifi_password_enc=" + ENC + "\r\nnet_port=81\r\n";
        const std::string* inis[3] = { &both, &plain_only, &enc_only };
        for (int pass = 0; pass < 3; pass++) {
            boot_ini(*inis[pass], true);
            seen.clear();
            settings_open();
            CHECK(slurp() == *inis[pass], "no WiFi: opening Settings converts nothing");
            fcmd(form::OP_ROWS, 0, "=cloud");
            auto rows = stream(form::ROW_SIZE);
            std::string keys;
            for (size_t i = 1; i < rows.size(); i++) {
                fcmd(form::OP_FIELD, (uint8_t)(i - 1), "=cloud");
                auto f = out(form::FIELD_SIZE);
                if (f.size()) keys += str(f, 40) + " ";
            }
            CHECK(keys == "wifi_ssid wifi_password net_relay net_port  ", "no WiFi, Options [cloud]: one password row: '%s'", keys.c_str());
            std::string text; std::vector<uint8_t> f;
            const int r = cloud_row("wifi_password", text, f);
            CHECK(r == 1 && text == "wifi_password      ********" && (f[1] & form::F_SET) && str(f, 72).empty() && str(f, 136) == "= ********", "no WiFi: the row is masked, its edit text empty: '%s'", text.c_str());
            for (const char* pg : {"ini", "ini0", "Devices", "card", "sound", "types"}) { fcmd(form::OP_ROWS, 0, pg); stream(form::ROW_SIZE); }
            cmd(uc::cmdX_INI); wr(3); wstr("cloud");
            auto ini3 = stream(112);
            std::string kv;
            for (auto& rec : ini3) kv += str(rec, 0) + "=" + str(rec, 32) + " ";
            CHECK(kv.find("=********") != std::string::npos && kv.find("wifi_ssid=Home") == 0, "no WiFi, INI mode 3: '%s'", kv.c_str());
            cmd(uc::cmdX_INI); wr(2); wstr(""); stream(112);
            cmd(uc::cmdX_GETCONFIG); wstr("cloud");
            std::string gc;
            for (int guard = 0; guard < 20 && (st() & 0x04); guard++) { std::vector<uint8_t> rec(80); for (auto& b : rec) b = rdl(); gc += str(rec, 0) + "=" + str(rec, 16) + " "; }
            CHECK(gc.find("=********") != std::string::npos && gc.find("wifi_ssid=Home") == 0, "no WiFi, GETCONFIG: '%s'", gc.c_str());
            wifistatus();
            CHECK(seen.find("SecretPass") == std::string::npos && seen.find(ENC.substr(3, 12)) == std::string::npos, "no WiFi: neither the password nor the scrambled value in anything the Z80 read");
            CHECK(seen.find("Home") != std::string::npos && seen.find("********") != std::string::npos, "(the log does hold what was sent)");
            // typing on the row: this board has no WiFi to use it
            fcmd(form::OP_SET, form::ACT_SET, "=cloud", "cloud", "wifi_password", "typed anyway");
            auto res = out(form::RESULT_SIZE);
            CHECK(res.size() && res[0] == 1 && str(res, 2) == "WiFi needs a Pico W" && slurp() == *inis[pass], "no WiFi: typing a password is refused, the file untouched");
            // DEL: the password goes, whichever key held it
            fcmd(form::OP_SET, form::ACT_DEFAULT, "=cloud", "cloud", "wifi_password");
            res = out(form::RESULT_SIZE);
            CHECK(res.size() && res[0] == 0 && slurp() == "[cloud]\r\nwifi_ssid=Home\r\nnet_port=81\r\n", "no WiFi: DEL removes the stored password: '%s'", slurp().c_str());
            CHECK(cloud_row("wifi_password", text, f) == 1 && text == "wifi_password      -", "no WiFi: the row is unset: '%s'", text.c_str());
        }
        // SETCONFIG of the plain key stays what it was: stored as given
        boot_ini("[cloud]\r\nwifi_ssid=Home\r\n");
        cmd(uc::cmdX_SETCONFIG); wstr("cloud"); wstr("wifi_password"); wstr("via setconfig");
        { uint8_t s[4]; st4(s); CHECK(s[0] == 0 && in_file("wifi_password") == "via setconfig", "no WiFi: SETCONFIG writes the plain key as before"); }
        auto w = wifistatus();
        CHECK(w.size() == 6, "no WiFi: WIFISTATUS has no flags byte (%zu bytes)", w.size());
    }
    ini_check_records();
    printf("wifi (no WiFi board): %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
#else
    const char* PW = "S3cret;pass#word";      // would need quoting as a plain value
    char pw[64];

    // --- 1. WIFISET: the password goes in scrambled, a plain line goes away
    boot_ini("; my card\r\n[menu]\r\nkey_b=Basic|@basic\r\n[cloud]\r\nwifi_ssid=Old\r\nwifi_password=oldpassword\r\nnet_port=80\r\n");
    cmd(uc::cmdX_WIFISET); wstr("Home"); wstr(PW);
    { uint8_t s[4]; st4(s); CHECK(s[0] == 0 && s[1] == 0x9C, "WIFISET ok (%02x %02x %02x %02x)", s[0], s[1], s[2], s[3]); }
    CHECK(g_sim_wifi_ssid == "Home" && g_sim_wifi_pass == PW, "WIFISET joins with what was typed");
    {
        const std::string s = slurp(), enc = in_file("wifi_password_enc");
        CHECK(s.find("wifi_password=") == std::string::npos && s.find("oldpassword") == std::string::npos && s.find(PW) == std::string::npos, "no plain password left in the file: '%s'", s.c_str());
        CHECK(enc.size() == wifi_secret::ENC_LEN && wifi_secret::decode(enc.c_str(), pw) == 0 && !strcmp(pw, PW), "wifi_password_enc holds it: '%s'", enc.c_str());
        CHECK(s.find("; my card\r\n[menu]\r\nkey_b=Basic|@basic\r\n[cloud]\r\nwifi_ssid=Home\r\n") == 0 && s.find("net_port=80\r\n") != std::string::npos, "the rest of the file is as it was: '%s'", s.c_str());
        CHECK(cfg("wifi_password").empty() && cfg("wifi_password_enc") == enc, "the config in memory follows");
        Join j = boot_join();
        CHECK(j.pass == PW && !j.unreadable, "next boot joins with it ('%s')", j.pass.c_str());
        // saved again: another value, the same password
        cmd(uc::cmdX_WIFISET); wstr("Home"); wstr(PW); { uint8_t s4[4]; st4(s4); }
        const std::string enc2 = in_file("wifi_password_enc");
        CHECK(enc2 != enc && wifi_secret::decode(enc2.c_str(), pw) == 0 && !strcmp(pw, PW), "a second save differs");
    }
    // an open network: no password key of either kind
    cmd(uc::cmdX_WIFISET); wstr("Cafe"); wr(0x0D);
    { uint8_t s[4]; st4(s); CHECK(s[0] == 0, "WIFISET open network"); }
    CHECK(slurp().find("wifi_password") == std::string::npos && slurp().find("wifi_ssid=Cafe\r\n") != std::string::npos && g_sim_wifi_pass.empty(), "open network: both keys gone: '%s'", slurp().c_str());
    { Join j = boot_join(); CHECK(j.pass.empty() && !j.unreadable, "open network at boot: no password, nothing to report"); }
    // the limits WIFISET had stay
    cmd(uc::cmdX_WIFISET); wstr("Home"); wstr("short");
    { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errBAD_PARAM, "WIFISET refuses a 5-character password"); }
    cmd(uc::cmdX_WIFISET); wstr("Home"); wstr(std::string(63, 'x').c_str());
    { uint8_t s[4]; st4(s); const std::string enc = in_file("wifi_password_enc");
      CHECK(s[0] == 0 && wifi_secret::decode(enc.c_str(), pw) == 0 && std::string(pw) == std::string(63, 'x'), "63 characters round-trip through the file"); }

    // --- 2. boot: which key the join uses
    boot_ini("[cloud]\r\nwifi_ssid=Home\r\nwifi_password=plainpassword\r\n");
    { Join j = boot_join(); CHECK(j.pass == "plainpassword" && !j.unreadable, "plain only: used as before"); }
    {
        char enc[wifi_secret::ENC_LEN + 1];
        wifi_secret::encode("scrambledpassword", enc);
        boot_ini(std::string("[cloud]\r\nwifi_ssid=Home\r\nwifi_password_enc=") + enc + "\r\nwifi_password=editedonapc\r\n");
        Join j = boot_join();
        CHECK(j.pass == "editedonapc" && !j.unreadable, "both keys: the plain one wins ('%s')", j.pass.c_str());
        boot_ini(std::string("[cloud]\r\nwifi_ssid=Home\r\nwifi_password_enc=") + enc + "\r\n");
        j = boot_join();
        CHECK(j.pass == "scrambledpassword" && !j.unreadable, "scrambled only");
    }

    // --- 3. Settings opened: a plain password is converted, once
    boot_ini("[cloud]\r\nwifi_ssid=Home\r\nwifi_password=\"pl;ain pass\"\r\n[clock]\r\ntimezone=UTC0\r\n");
    cmd(uc::cmdX_GETCONFIG); wstr("menu"); { uint8_t s[4]; st4(s); }       // what the menu does: nothing happens
    cmd(uc::cmdX_LISTVOL); { uint8_t s[4]; st4(s); }                         // the explorer
    CHECK(slurp().find("wifi_password=\"pl;ain pass\"") != std::string::npos, "menu and explorer commands convert nothing");
    seen.clear();
    settings_open();
    {
        const std::string s = slurp(), enc = in_file("wifi_password_enc");
        CHECK(s.find("wifi_password=") == std::string::npos && s.find("pl;ain") == std::string::npos, "Settings open: the plain line is gone: '%s'", s.c_str());
        CHECK(wifi_secret::decode(enc.c_str(), pw) == 0 && !strcmp(pw, "pl;ain pass"), "and the scrambled one holds the password (unquoted)");
        CHECK(s.find("[clock]\r\ntimezone=UTC0\r\n") != std::string::npos && s.find("wifi_ssid=Home\r\n") != std::string::npos, "nothing else changed");
        CHECK(seen.find("Card") != std::string::npos, "the page list still arrives");
        Join j = boot_join(); CHECK(j.pass == "pl;ain pass", "next boot joins with it");
        settings_open();
        CHECK(slurp() == s, "opened again: nothing is rewritten");
    }
    // both keys: the plain one is what gets scrambled, the stale value goes
    {
        char enc[wifi_secret::ENC_LEN + 1];
        wifi_secret::encode("stale password", enc);
        boot_ini(std::string("[cloud]\r\nwifi_password_enc=") + enc + "\r\nwifi_ssid=Home\r\nwifi_password=newer plain\r\n");
        settings_open();
        const std::string e2 = in_file("wifi_password_enc");
        CHECK(e2 != enc && wifi_secret::decode(e2.c_str(), pw) == 0 && !strcmp(pw, "newer plain") && slurp().find("wifi_password=") == std::string::npos, "both keys at Settings open: the plain one is kept, scrambled: '%s'", slurp().c_str());
    }
    // no password (open network), and no [cloud] at all: untouched
    boot_ini("[cloud]\r\nwifi_ssid=Cafe\r\n");
    settings_open();
    CHECK(slurp() == "[cloud]\r\nwifi_ssid=Cafe\r\n", "open network: left alone");
    boot_ini("[cloud]\r\nwifi_ssid=Cafe\r\nwifi_password=\r\n");
    settings_open();
    CHECK(slurp() == "[cloud]\r\nwifi_ssid=Cafe\r\nwifi_password=\r\n", "an empty password line: left alone");
    boot_ini("[menu]\r\nkey_b=Basic|@basic\r\n");
    settings_open();
    CHECK(slurp() == "[menu]\r\nkey_b=Basic|@basic\r\n", "no [cloud]: left alone");
    // the file was replaced since boot (Config page: defaults / restore): the file decides
    boot_ini("[cloud]\r\nwifi_ssid=Home\r\nwifi_password=frombootmemory\r\n", true);
    writefile(INI, "[menu]\r\nkey_b=Basic|@basic\r\n");
    settings_open();
    CHECK(slurp() == "[menu]\r\nkey_b=Basic|@basic\r\n", "a replaced file gets no password from memory: '%s'", slurp().c_str());
    // a card that cannot be written: silent, the plain line keeps working
    boot_ini("[cloud]\r\nwifi_ssid=Home\r\nwifi_password=plainpassword\r\n");
    picoConfigPath = "sd:/nosuchdir/mzpico.ini";
    seen.clear();
    settings_open();
    CHECK(seen.find("Card") != std::string::npos, "conversion failed: Settings still opens");
    picoConfigPath = "sd:/mzpico.ini";
    { Join j = boot_join(); CHECK(j.pass == "plainpassword", "and the plain password still works"); }

    // --- 4. SD card moved to another MZPico
    {
        char enc[wifi_secret::ENC_LEN + 1];
        wifi_secret::encode("first card's password", enc);
        boot_ini(std::string("[cloud]\r\nwifi_ssid=Home\r\nwifi_password_enc=") + enc + "\r\n");
        auto w = wifistatus();
        CHECK(w.size() == 7 && w[6] == 0, "WIFISTATUS: state, ip, empty ssid, flags 0 (%zu bytes)", w.size());
        wifi_secret::sim_board_id[3] ^= 0x10;            // the other card
        Join j = boot_join();
        CHECK(j.pass.empty() && j.unreadable, "another card: no password for the join, reported");
        w = wifistatus();
        CHECK(w.size() == 7 && w[6] == 1, "WIFISTATUS flags bit 0: the stored password is unreadable");
        settings_open();
        CHECK(in_file("wifi_password_enc") == enc, "Settings open does not touch the foreign value");
        std::string text; std::vector<uint8_t> f;
        CHECK(cloud_row("wifi_password", text, f) >= 0 && text == "wifi_password      ********", "Options shows it as set: '%s'", text.c_str());
        // the user enters the password again on the WiFi page
        cmd(uc::cmdX_WIFISET); wstr("Home"); wstr("typed again here"); { uint8_t s[4]; st4(s); CHECK(s[0] == 0, "WIFISET on the other card"); }
        w = wifistatus();
        CHECK(w.size() == 7 && w[6] == 0, "the flag is gone");
        j = boot_join();
        CHECK(j.pass == "typed again here" && !j.unreadable, "and this card now reads its own value");
        wifi_secret::sim_board_id[3] ^= 0x10;
        j = boot_join();
        CHECK(j.pass.empty() && j.unreadable, "moved back: the first card cannot read the second's value");
        wifi_secret::set_unreadable(false);
        // a value that is not a v1 value at all
        boot_ini("[cloud]\r\nwifi_ssid=Home\r\nwifi_password_enc=v1:damaged\r\n");
        j = boot_join();
        CHECK(j.pass.empty() && j.unreadable, "a damaged value: no password, reported");
        wifi_secret::set_unreadable(false);
    }

    // --- 5. what the Z80 is sent: never the password, in any form
    {
        char enc[wifi_secret::ENC_LEN + 1];
        wifi_secret::encode("TopSecretPass", enc);
        const std::string both = std::string("[cloud]\r\nwifi_ssid=Home\r\nwifi_password=PlainSecretPass\r\nwifi_password_enc=") + enc + "\r\nnet_port=81\r\n";
        const std::string enc_only = std::string("[cloud]\r\nwifi_ssid=Home\r\nwifi_password_enc=") + enc + "\r\nnet_port=81\r\n";
        for (int pass = 0; pass < 2; pass++) {
            boot_ini(pass ? enc_only : both, true);
            seen.clear();
            // Options: every row of [cloud] and every FIELD record
            fcmd(form::OP_ROWS, 0, "=cloud");
            auto rows = stream(form::ROW_SIZE);
            std::string keys;
            for (size_t i = 1; i < rows.size(); i++) {
                fcmd(form::OP_FIELD, (uint8_t)(i - 1), "=cloud");
                auto f = out(form::FIELD_SIZE);
                if (f.size()) keys += str(f, 40) + " ";
            }
            CHECK(keys == "wifi_ssid wifi_password net_relay net_port  ", "Options [cloud]: one password row, no wifi_password_enc row: '%s'", keys.c_str());
            std::string text; std::vector<uint8_t> f;
            const int r = cloud_row("wifi_password", text, f);
            CHECK(r == 1 && text == "wifi_password      ********" && (f[1] & form::F_SET) && !(f[1] & form::F_LOCK) && f[0] == form::W_TEXT, "the row: masked, set, editable: '%s'", text.c_str());
            CHECK(str(f, 72).empty() && str(f, 136) == "= ********", "FIELD: empty edit text, masked value line ('%s' / '%s')", str(f, 72).c_str(), str(f, 136).c_str());
            // the other form pages
            for (const char* pg : {"ini", "ini0", "Devices", "card", "sound", "types"}) { fcmd(form::OP_ROWS, 0, pg); stream(form::ROW_SIZE); }
            // INI 0x9F mode 3 (the Clock page still uses it) and mode 2
            cmd(uc::cmdX_INI); wr(3); wstr("cloud");
            auto ini3 = stream(112);
            std::string kv;
            for (auto& rec : ini3) kv += str(rec, 0) + "=" + str(rec, 32) + " ";
            CHECK(kv == (pass ? "wifi_ssid=Home wifi_password_enc=******** net_port=81 " : "wifi_ssid=Home wifi_password=******** wifi_password_enc=******** net_port=81 "), "INI mode 3: '%s'", kv.c_str());
            cmd(uc::cmdX_INI); wr(2); wstr(""); stream(112);
            // GETCONFIG (the menu's command)
            cmd(uc::cmdX_GETCONFIG); wstr("cloud");
            std::string gc;
            for (int guard = 0; guard < 20 && (st() & 0x04); guard++) { std::vector<uint8_t> rec(80); for (auto& b : rec) b = rdl(); gc += str(rec, 0) + "=" + str(rec, 16) + " "; }
            CHECK(gc == (pass ? "wifi_ssid=Home wifi_password_e=******** net_port=81 " : "wifi_ssid=Home wifi_password=******** wifi_password_e=******** net_port=81 "), "GETCONFIG: '%s'", gc.c_str());
            wifistatus();
            CHECK(seen.find("SecretPass") == std::string::npos && seen.find("TopSecret") == std::string::npos, "the password is in nothing the Z80 read");
            CHECK(seen.find(std::string(enc).substr(3, 12)) == std::string::npos, "nor is the scrambled value");
            CHECK(seen.find("Home") != std::string::npos && seen.find("********") != std::string::npos, "(the log does hold what was sent)");
        }
    }

    // --- 6. Options: typing a new password on the wifi_password row
    {
        char enc[wifi_secret::ENC_LEN + 1];
        wifi_secret::encode("before the edit", enc);
        boot_ini(std::string("[cloud]\r\nwifi_ssid=Home\r\nwifi_password_enc=") + enc + "\r\n");
        seen.clear();
        fcmd(form::OP_SET, form::ACT_SET, "=cloud", "cloud", "wifi_password", "typed in Options");
        auto r = out(form::RESULT_SIZE);
        CHECK(r.size() && r[0] == 0 && r[1] == 1 && str(r, 2) == "Set: save+restart on Config", "Options SET: saved, the row stays selected (%d '%s')", r.size() ? r[1] : -1, r.size() ? str(r, 2).c_str() : "");
        const std::string e2 = in_file("wifi_password_enc");
        CHECK(slurp().find("wifi_password=") == std::string::npos && e2 != enc && wifi_secret::decode(e2.c_str(), pw) == 0 && !strcmp(pw, "typed in Options"), "stored scrambled, not plain: '%s'", slurp().c_str());
        CHECK(seen.find("typed in Options") == std::string::npos, "the answer does not echo it");
        // too short / too long for WPA
        fcmd(form::OP_SET, form::ACT_SET, "=cloud", "cloud", "wifi_password", "short");
        r = out(form::RESULT_SIZE);
        CHECK(r.size() && r[0] == 1 && str(r, 2) == "Password: 8-63 characters" && in_file("wifi_password_enc") == e2, "a 5-character password is refused");
        fcmd(form::OP_SET, form::ACT_SET, "=cloud", "cloud", "wifi_password", std::string(64, 'y').c_str());
        r = out(form::RESULT_SIZE);
        CHECK(r.size() && r[0] == 1 && in_file("wifi_password_enc") == e2, "64 characters are refused");
        fcmd(form::OP_SET, form::ACT_SET, "=cloud", "cloud", "wifi_password", std::string(63, 'z').c_str());
        r = out(form::RESULT_SIZE);
        CHECK(r.size() && r[0] == 0 && wifi_secret::decode(in_file("wifi_password_enc").c_str(), pw) == 0 && std::string(pw) == std::string(63, 'z'), "63 characters are stored");
        // "Add a key": the scrambled key is the password row, not a new raw key
        fcmd(form::OP_SET, form::ACT_PROBE, "=cloud", "cloud", "wifi_password_enc");
        r = out(form::RESULT_SIZE);
        CHECK(r.size() && r[0] == 1 && r[1] == 1 && str(r, 2) == "Already here: edit it", "probe wifi_password_enc: the password row");
        // DEL on the row: the stored password goes, whichever key held it
        fcmd(form::OP_SET, form::ACT_DEFAULT, "=cloud", "cloud", "wifi_password");
        r = out(form::RESULT_SIZE);
        CHECK(r.size() && r[0] == 0 && slurp() == "[cloud]\r\nwifi_ssid=Home\r\n", "DEL removes the stored password: '%s'", slurp().c_str());
        std::string text; std::vector<uint8_t> f;
        CHECK(cloud_row("wifi_password", text, f) == 1 && text == "wifi_password      -" && (f[1] & form::F_DIM), "the row is unset again: '%s'", text.c_str());
        boot_ini("[cloud]\r\nwifi_ssid=Home\r\nwifi_password=plainone\r\n");
        fcmd(form::OP_SET, form::ACT_DEFAULT, "=cloud", "cloud", "wifi_password");
        r = out(form::RESULT_SIZE);
        CHECK(r.size() && r[0] == 0 && slurp() == "[cloud]\r\nwifi_ssid=Home\r\n", "DEL removes a plain one too: '%s'", slurp().c_str());
        // SETCONFIG of the plain key (any client) stores it scrambled as well
        cmd(uc::cmdX_SETCONFIG); wstr("cloud"); wstr("wifi_password"); wstr("via setconfig");
        { uint8_t s[4]; st4(s); CHECK(s[0] == 0, "SETCONFIG wifi_password"); }
        CHECK(slurp().find("wifi_password=") == std::string::npos && wifi_secret::decode(in_file("wifi_password_enc").c_str(), pw) == 0 && !strcmp(pw, "via setconfig"), "SETCONFIG stores it scrambled");
        // other keys are written as ever
        cmd(uc::cmdX_SETCONFIG); wstr("cloud"); wstr("net_port"); wstr("8080");
        { uint8_t s[4]; st4(s); CHECK(s[0] == 0 && in_file("net_port") == "8080", "SETCONFIG of another key is unchanged"); }
    }

    // --- 7. the other pages work on the ini the conversion rewrote: open
    // Settings with a plain password, then move, rename and switch things
    {
        boot_ini("[menu]\r\nkey_b=Basic|@basic\r\nkey_e=Explorer|@explorer\r\n\r\n[sramdisk]\r\n[pico_mgr]\r\n[cloud]\r\nwifi_ssid=Home\r\nwifi_password=PlainSecretPass\r\n[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=64K\r\n");
        picoConfig.emplace_back("menu", SectionConfig{{"key_b", "Basic|@basic"}, {"key_e", "Explorer|@explorer"}});
        seen.clear();
        settings_open(true);
        const std::string enc = in_file("wifi_password_enc");
        CHECK(!enc.empty() && in_file("wifi_password").empty(), "combined: converted at the opening");
        struct { uint8_t act; const char *page, *sec, *key, *val; } const sets[] = {
            { form::ACT_NEXT, "menu=key_e", "", "Move up", "" }, { form::ACT_SET, "menu=key_b", "", "Key", "x" },
            { form::ACT_NEXT, "RAMdisk", "pico_rd", "storage", "" }, { form::ACT_NEXT, "dev=sramdisk", "", "in_ram", "" },
            { form::ACT_NEXT, "RAMdisk", "pico_rd", "enabled", "" }, { form::ACT_SET, "=cloud", "cloud", "net_port", "8080" } };
        for (const auto& s : sets) {
            fcmd(form::OP_SET, s.act, s.page, s.sec, s.key, s.val);
            const auto r = out(form::RESULT_SIZE);
            CHECK(r.size() && r[0] == 0, "combined: %s %s: '%s'", s.page, s.key, r.size() ? str(r, 2).c_str() : "(error)");
            CHECK(in_file("wifi_password_enc") == enc && in_file("wifi_password").empty() && in_file("net_port").empty(), "combined: %s %s leaves the file alone", s.page, s.key);
            for (const char* pg : {"Drives", "RAMdisk", "Menu", "dev=sramdisk", "Devices"}) { fcmd(form::OP_ROWS, 0, pg); CHECK(stream(form::ROW_SIZE).size() > 1, "combined: page %s", pg); }
        }
        fcmd(form::OP_SAVE, 0, ""); { uint8_t s4[4]; st4(s4); CHECK(s4[0] == 0 && s4[2] == 0, "combined: saved"); }
        CHECK(in_file("wifi_password_enc") == enc && in_file("wifi_password").empty() && in_file("net_port") == "8080", "combined: the password is kept");
        fcmd(form::OP_DISCARD, 1, "");
        CHECK(slurp().find("[menu]\r\nkey_e=Explorer|@explorer\r\nkey_x=Basic|@basic\r\n") == 0, "combined: the menu's order: '%.80s'", slurp().c_str());
        CHECK(wifi_secret::decode(enc.c_str(), pw) == 0 && !strcmp(pw, "PlainSecretPass") && seen.find("SecretPass") == std::string::npos && seen.find(enc.substr(3, 12)) == std::string::npos, "combined: the password survives and was never sent");
    }
    ini_check_records();

    printf("wifi: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
#endif
}
