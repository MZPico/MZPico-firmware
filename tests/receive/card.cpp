// The card for test.py: src/rest_api.cpp and src/receive.cpp with two threads
// for its two cores, and FatFS on a volume in memory. Core 1 also takes the
// commands of the test from stdin, one per line; each has one line as answer.
#include "core_stack.h"
#include "receive.hpp"
#include "rest_api.hpp"
#include "lwip/tcp.h"
#include "ff.h"
#include "diskio.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <poll.h>
#include <string>
#include "web_job.hpp"
#include "web_snap.hpp"
#include <thread>
#include <unistd.h>
#include <vector>
using std::string;

static std::vector<uint8_t> disk(4 << 20);         // sd: and, on its own, flash:
static std::vector<uint8_t> disk2(1 << 20);
static std::vector<uint8_t>& of(BYTE d) { return d ? disk : disk2; }     // FF_VOLUME_STRS: flash is 0
static int bad_after = -1;                          // disk writes until they fail
extern "C" {
DSTATUS disk_status(BYTE) { return 0; }
DSTATUS disk_initialize(BYTE) { return 0; }
DRESULT disk_read(BYTE d, BYTE* b, LBA_t s, UINT n) { memcpy(b, &of(d)[s * 512], n * 512); return RES_OK; }
DRESULT disk_write(BYTE d, const BYTE* b, LBA_t s, UINT n) { if (bad_after == 0) return RES_ERROR; if (bad_after > 0) bad_after--; memcpy(&of(d)[s * 512], b, n * 512); return RES_OK; }
DRESULT disk_ioctl(BYTE d, BYTE c, void* p) {
    if (c == GET_SECTOR_COUNT) *(LBA_t*)p = of(d).size() / 512;
    if (c == GET_SECTOR_SIZE) *(WORD*)p = 512;
    if (c == GET_BLOCK_SIZE) *(DWORD*)p = 1;
    return RES_OK;
}
DWORD get_fattime(void) { return (DWORD)(2026 - 1980) << 25 | 12 << 21 | 28 << 16; }
}
extern "C" {
int ramdisk_cow_json(char*, size_t) { return 0; } void ramdisk_cow_request_clear(void) {} int ramdisk_cow_json_full(char*, size_t) { return 0; }
int ramdisk_cow_request(const char*) { return 0; } int mz_reset_diag_json(char* b, size_t n) { return snprintf(b, n, "{}"); }
int heap_diag_json(char* b, size_t n) { return snprintf(b, n, "{}"); }
uint32_t heap_diag_free(void) { return 123456; }
void core_stack_info(unsigned core, core_stack_info_t* o) { o->size = 4096; o->used = (uint16_t)(1000 + core); o->overflow = false; }
}

// the Unicard device's part in the web's jobs (mz_devices/unicard_web.cpp): a draft with an owner
static std::atomic<int> w_owner{0}; static std::atomic<bool> w_file{false};
static std::atomic<int> w_seq{0}; static std::string w_mounts, w_rec;        // core 1 (the main thread) only
static void w_publish() {
    snap::State st{}; st.draft_owner = (uint8_t)w_owner.load(); st.draft_open = st.draft_owner != 0;
    snprintf(st.mounts, sizeof(st.mounts), "%s", w_mounts.c_str());
    st.web_seq = (uint8_t)w_seq.load(); snprintf(st.web_rec, sizeof(st.web_rec), "%s", w_rec.c_str());
    snap::publish(st);
}
namespace wjdev {
uint8_t setup_open() { if (w_owner == 2) return 0; if (w_owner == 1) return 1; if (w_file) return 2; w_owner = 2; w_publish(); return 0; }
static void f_drop();
void setup_close() { if (w_owner == 2) { w_owner = 0; f_drop(); w_publish(); } }
static std::atomic<int> w_store{0}, w_delay{0}; static std::string w_stored;
uint8_t web_password(const char* t) { if (w_store) return (uint8_t)w_store.load(); if (w_delay) usleep(w_delay); w_stored = t; w_rec = t; w_seq++; w_publish(); return 0; }
// Setup's forms as the browser's jobs see them: a page of four rows that a
// test can change - records in the card's layout (setup_form.hpp), as hex
std::string w_last_fields;                  // the page the last fields job asked for
std::string w_last_form;                    // the last form job's argument, | for the separator
static bool f_on = false; static unsigned f_unsaved = 0, f_more = 0; static std::string f_name = "x";
static std::string f_hex(const std::vector<uint8_t>& v) { std::string h; char b[3]; for (uint8_t x : v) { snprintf(b, 3, "%02x", x); h += b; } return h; }
static void f_put(std::vector<uint8_t>& v, size_t at, const std::string& t) { memcpy(v.data() + at, t.c_str(), t.size() + 1); }
static void f_drop() { f_on = false; f_unsaved = 0; f_name = "x"; }      // the draft goes: what was unsaved with it
static std::string f_page = "A test page";
static std::string f_rows() {
    std::vector<uint8_t> v(33 * 6, 0);
    v[0] = 1; v[1] = 1; v[2] = 5; v[3] = (uint8_t)f_unsaved; f_put(v, 4, f_page);
    const char* text[5] = { f_on ? "Sound                     on" : "Sound                    off", nullptr, "Check the settings", "Receive a thing", "More settings              >" };
    const std::string name = "Name   " + f_name;
    text[1] = name.c_str();
    const uint8_t widget[5] = { 1, 5, 8, 8, 9 };
    for (int i = 0; i < 5; i++) { v[33 * (i + 1)] = widget[i]; f_put(v, 33 * (i + 1) + 4, text[i]); }
    return f_hex(v);
}
static std::string f_field(unsigned i) {
    std::vector<uint8_t> v(194, 0);
    const uint8_t widget[5] = { 1, 5, 8, 8, 9 };
    const char* key[5] = { "enabled", "name", "bad", "more", "sub" };
    v[0] = widget[i]; v[1] = i == 1 ? 4 : 0;
    f_put(v, 8, "psg"); f_put(v, 40, key[i]);
    if (i == 1) f_put(v, 72, f_name);
    if (i == 2) f_put(v, 72, "Really check? Y/N");
    f_put(v, 136, i == 0 ? "The sound chip" : ""); f_put(v, 165, i == 0 ? "Applies after a restart" : "");
    return f_hex(v);
}
size_t form(const char* arg, char* out, size_t size) {
    std::string a = arg; for (auto& c : a) if (c == 0x1F) c = '|';
    w_last_form = a;
    std::vector<std::string> p; { size_t at = 0; for (;;) { const size_t e = a.find('|', at); p.push_back(a.substr(at, e == std::string::npos ? e : e - at)); if (e == std::string::npos) break; at = e + 1; } }
    p.resize(6);
    const int op = atoi(p[0].c_str()), n = atoi(p[1].c_str());
    std::string data; unsigned rec = 0;
    // as the card: a change takes Setup for the browser, and it is given back when nothing is unsaved
    const bool changes = op == 3 || op == 5 || op == 6;
    if (changes && w_owner == 1) return (size_t)snprintf(out, size, "{\"ok\":false,\"error\":\"mz\",\"code\":0,\"ff\":0,\"text\":\"Setup is open on the MZ-800\"}\n");
    if (changes && op != 3 && w_owner == 0) return (size_t)snprintf(out, size, "{\"ok\":false,\"error\":\"closed\",\"code\":0,\"ff\":0,\"text\":\"There is nothing unsaved\"}\n");
    if (changes) w_owner = 2;
    struct Give { bool on; ~Give() { if (on) { if (!f_unsaved) w_owner = 0; w_publish(); } } } give{changes};
    if (p[2] == "nosuch") return (size_t)snprintf(out, size, "{\"ok\":false,\"error\":\"card\",\"code\":5,\"ff\":0,\"text\":\"\"}\n");
    if (op == 1) { data = f_rows(); rec = 33; }
    else if (op == 2) data = f_field((unsigned)n % 5);
    else if (op == 3) {
        std::vector<uint8_t> v(63, 0); v[1] = 0xFF;
        if (p[4] == "bad") { v[0] = 1; f_put(v, 2, "No, not that"); }
        else if (p[4] == "more") { if (p[5] != "+") f_more = 0; if (++f_more < 3) { v[0] = 2; f_put(v, 2, "Working on it"); } else f_put(v, 2, "It is done"); }
        else if (p[4] == "enabled") { if (n == 1) f_on = !f_on; else if (n == 2) f_on = false; f_unsaved = 1; v[1] = 0; }
        else if (p[4] == "name") { f_name = n == 2 ? "x" : p[5]; f_unsaved = 1; v[1] = 1; }
        else { f_name = p[4] + "=" + p[5]; f_unsaved = 1; }
        data = f_hex(v);
    } else if (op == 5) {
        // the check before a save: a name "wrong" is found, unless n says "all the same"
        if (f_name == "wrong" && n != 1) return (size_t)snprintf(out, size, "{\"ok\":false,\"error\":\"check\",\"errors\":1,\"found\":2,\"text\":\"The name is wrong here\"}\n");
        f_unsaved = 0;
    }
    else if (op == 6) { f_unsaved = 0; f_on = false; f_name = "x"; }
    return (size_t)snprintf(out, size, "{\"ok\":true,\"rec\":%u,\"unsaved\":%u,\"data\":\"%s\"}\n", rec, f_unsaved, data.c_str());
}
// a row a piece: the head with the first, the end with the last
size_t fields(const char* page, unsigned* row, char* out, size_t size, bool* end) {
    size_t n = 0;
    f_page = strcmp(page, "card") ? std::string("Page ") + page : "A test page";
    *end = true;
    if (!strcmp(page, "nosuch")) return (size_t)snprintf(out, size, "{\"ok\":false,\"error\":\"card\",\"code\":5,\"ff\":0,\"text\":\"\"}\n");
    if (*row == 0) n = (size_t)snprintf(out, size, "{\"ok\":true,\"rows\":5,\"unsaved\":%u,\"owner\":%d,\"head\":\"%s\",\"fields\":\"", f_unsaved, (int)w_owner.load(), f_rows().c_str());
    w_last_fields = page;
    n += (size_t)snprintf(out + n, size - n, "%s", f_field(*row).c_str());
    *end = ++*row == 5;
    if (*end) n += (size_t)snprintf(out + n, size - n, "\"}\n");
    return n;
}
size_t setup_pages(char* out, size_t size) { return (size_t)snprintf(out, size, "{\"k\":0,\"n\":\"Card\"},{\"k\":6,\"n\":\"ini\"},{\"k\":7,\"n\":\"Exit\"}"); }
}
// web_auth.cpp reads a stored record at boot only: none here
namespace wifi_secret { int decode(const char*, char*) { return -1; } }
// what a browser may call the card (cloud_fs.cpp on the card)
void rest_local_ip(uint8_t ip[4]) { ip[0] = 127; ip[1] = 0; ip[2] = 0; ip[3] = 1; }
const char *rest_local_name(void) { return "PicoW"; }
void rest_local_ssid(char *out, unsigned n) { snprintf(out, n, "home \"net\" \xc5\xa1\xe9\xe2\x82"); }      // a quote, a letter of two bytes, a Latin-1 byte, a cut sequence
int rest_local_rssi(void) { return -61; }
static uint8_t g_blob[400000];
const uint8_t *rest_test_blob(void) { for (size_t i = 0; i < sizeof(g_blob); i++) g_blob[i] = (uint8_t)(i * 31 + (i >> 8) * 7 + (i >> 16)); return g_blob; }
static std::atomic<uint32_t> skipped{0};
static const auto t0 = std::chrono::steady_clock::now();
uint32_t rx_ms(void) { return skipped + (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(); }
static std::atomic<uint32_t> g_rnd{0};
uint32_t rx_random(void) { return 1234567 + 10000u * (g_rnd++ * 2654435761u % 400000u); }   // always ...4567 (the code), never twice the same

static std::atomic<bool> quit{false}, net_held{false}, net_down{false};
static std::atomic<int> pbufs{0}, pcbs{0};
static void core0() {
    rest_api_init();
    printf("port %d\n", lwip_port); fflush(stdout);
    while (!quit) {
        if (!net_held) lwip_poll();
        if (net_down.exchange(false)) { rest_api_shutdown(); lwip_poll(); }
        rest_api_poll();
        pbufs = lwip_pbufs; pcbs = lwip_pcbs;
        std::this_thread::yield();
    }
    rest_api_shutdown();
    while (lwip_left()) lwip_poll();
}

static string sum(const char* path) {               // size and CRC-32
    FIL f; if (f_open(&f, path, FA_READ) != FR_OK) return "-";
    uint32_t h = ~0u; uint8_t b[4096]; UINT n; unsigned long len = f_size(&f);
    while (f_read(&f, b, sizeof(b), &n) == FR_OK && n) for (UINT i = 0; i < n; i++) { h ^= b[i]; for (int k = 0; k < 8; k++) h = h >> 1 ^ (h & 1 ? 0xEDB88320u : 0); }
    f_close(&f); char o[40]; snprintf(o, sizeof(o), "%lu %08x", len, ~h); return o;
}
static string ls(const char* path) {
    DIR d; FILINFO i; string s; if (f_opendir(&d, path) != FR_OK) return "-";
    while (f_readdir(&d, &i) == FR_OK && i.fname[0]) s += string(i.fname) + "|";
    f_closedir(&d); return s;
}

int main() {
    static FATFS fs, fs2; static BYTE work[4096]; static FIL lock;
    MKFS_PARM o{}; o.fmt = FM_ANY | FM_SFD;
    if (f_mkfs("sd:", &o, work, sizeof(work)) || f_mkfs("flash:", &o, work, sizeof(work)) || f_mount(&fs, "sd:", 1) || f_mount(&fs2, "flash:", 1)) { printf("no volume\n"); return 2; }
    std::thread t(core0);
    string line; bool asking = true; int slow = 0;
    bool idling = false; int idle_us = 0; string mounts;
    while (!quit) {
        // as the Z80 does, one SET after the other; without the page only commands
        if (asking && rx::running()) { wj::core1_idle(); rx::poll(); usleep(slow ? slow : 200); } else usleep(200);
        // the MZ-800 in the menu: one IDLE command after the other (tests/web_job)
        if (idling) { wj::core1_idle(); w_mounts = mounts; w_publish(); if (idle_us) usleep(idle_us); }
        pollfd p{0, POLLIN, 0};
        char c;
        while (!quit && ::poll(&p, 1, 0) > 0) {
            if (read(0, &c, 1) != 1) { quit = true; break; }
            if (c != '\n') { line += c; continue; }
            std::vector<string> a; for (char *s = strtok(&line[0], "\t"); s; s = strtok(nullptr, "\t")) a.push_back(s);
            a.resize(4);
            string r = "ok"; char tx[29];
            if (a[0] == "start") { if (!rx::start(a[1].c_str(), a[2] == "-" ? "" : a[2].c_str(), a[3] == "1")) r = rx::why(); }
            else if (a[0] == "stop") rx::stop(a[1] != "reset");
            else if (a[0] == "text") { rx::text(tx); r = string(rx::running() ? "on " : "off ") + tx; }
            else if (a[0] == "free") { DWORD n; FATFS* v; f_getfree("sd:", &n, &v); r = std::to_string(n * v->csize / 2) + " KB"; }
            else if (a[0] == "files") r = std::to_string(rx::received());
            else if (a[0] == "sum") r = sum(a[1].c_str());
            else if (a[0] == "ls") r = ls(a[1].c_str());
            else if (a[0] == "mkdir") f_mkdir(a[1].c_str());
            else if (a[0] == "rm") f_unlink(a[1].c_str());
            else if (a[0] == "lock") f_open(&lock, a[1].c_str(), FA_READ);
            else if (a[0] == "unlock") f_close(&lock);
            else if (a[0] == "asking") asking = a[1] == "1";
            else if (a[0] == "slow") slow = atoi(a[1].c_str());
            else if (a[0] == "skip") skipped += atoi(a[1].c_str());
            else if (a[0] == "bad") bad_after = atoi(a[1].c_str());
            else if (a[0] == "hold") net_held = a[1] == "1";
            else if (a[0] == "down") net_down = true;
            else if (a[0] == "net") r = std::to_string(pbufs) + " " + std::to_string(pcbs);
            else if (a[0] == "idle") { idling = a[1] == "1"; idle_us = a[2].empty() ? 0 : atoi(a[2].c_str()); }
            else if (a[0] == "reset") wj::core1_reset();
            else if (a[0] == "mounts") mounts = a[1];
            else if (a[0] == "wdelay") wjdev::w_delay = atoi(a[1].c_str());    // the store takes this long (microseconds)
            else if (a[0] == "wstore") wjdev::w_store = atoi(a[1].c_str());     // the password job answers this (1 a file is open, 2 failed)
            else if (a[0] == "wstored") r = wjdev::w_stored;
            else if (a[0] == "lastform") r = wjdev::w_last_form;
            else if (a[0] == "lastfields") r = wjdev::w_last_fields;
            else if (a[0] == "owner") w_owner = atoi(a[1].c_str());      // 1: Setup opened on the MZ-800, 0: left
            else if (a[0] == "zfile") w_file = a[1] == "1";
            else if (a[0] == "touch") { FIL f; for (int i = 0; i < atoi(a[2].c_str()); i++) { char n[300]; snprintf(n, sizeof(n), a[1].c_str(), i); if (f_open(&f, n, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) { UINT w; f_write(&f, n, i % 50, &w); f_close(&f); } else r = "full"; } }
            else r = "?";
            printf("%s\n", r.c_str()); fflush(stdout);
            line.clear();
        }
    }
    t.join();
    rx::stop(true);
    if (lwip_errors) { printf("%d errors\n", lwip_errors); return 1; }
    return 0;
}
