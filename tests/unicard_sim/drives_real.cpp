// The Settings Drives page against the REAL floppy controller and Quick
// Disk (src/mz_devices/fdc.cpp, qd.cpp and their byte sources over the
// POSIX FatFS stub): what a SET leaves in the drive, and that a Z80 reset
// (softReset) keeps it. sim.cpp, section 12k, runs the same page through
// unicard.cpp with stand-in devices; here the ini write is done by hand.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#define private public                    // the byte source behind a drive
#include "device.hpp"
#undef private
#include "setup_page_drives.hpp"

void ffstub_init(const char* sd, const char* flash);
FDCDevice* fdc = nullptr; QDDevice* qd = nullptr;

static int checks, fails;
static void check(bool ok, int line, const char* fmt, ...) {
    checks++;
    if (ok) return;
    fails++;
    va_list ap;
    va_start(ap, fmt);
    printf("FAIL drives_real.cpp:%d: ", line);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
#define CHECK(c, ...) check((c), __LINE__, __VA_ARGS__)

// the ini: the keys of [fdc] and [qd]
static std::map<std::string, std::string> keys[2];
static const char* fdc_sec = "[fdc]\r\n";   // as the file spells it
static std::string ini() {
    std::string o = fdc_sec;
    for (auto& k : keys[0]) o += k.first + "=" + k.second + "\r\n";
    o += "[qd]\r\n";
    for (auto& k : keys[1]) o += k.first + "=" + k.second + "\r\n";
    return o;
}

// FORM SET as unicard.cpp runs it: the plan, the write, the running device
static bool g_draft = false;             // Settings has a draft open (unicard_draft.cpp)
static bool g_waits = false;             // ... and the ini was loaded as a whole
static form::Plan set(const char* page, uint8_t act, const char* key, const char* value = "") {
    form::Plan p;
    { const std::string t = ini(); form::Ctx c{t.c_str(), nullptr, "test"};
      if (!form::plan(c, page, act, "", key, value, p)) { p.code = 0xEE; return p; } }
    if (p.write) {
        auto& m = keys[p.wsec == "qd" ? 1 : 0];
        if (p.wval.empty()) m.erase(p.wkey); else m[p.wkey] = p.wval;
    }
    { const std::string t = ini(); form::Ctx c{t.c_str(), nullptr, "test"};
      if (drives::is_page(page)) drives::applied(c, page, p, g_draft, g_waits); }
    return p;
}

struct Page { bool ok; form::Header h; std::vector<form::Field> rows; };
static void sink(const form::Field& f, void* user) { static_cast<Page*>(user)->rows.push_back(f); }
static Page page(const char* name) {
    Page p;
    const std::string t = ini();
    form::Ctx c{t.c_str(), nullptr, "test"};
    p.ok = form::build(c, name, p.h, sink, &p);
    return p;
}
static std::string text(const char* pg, size_t i) { const Page p = page(pg); return i < p.rows.size() ? p.rows[i].text : "(no row)"; }
static void writefile(const std::string& p, const std::string& c) { std::ofstream f(p, std::ios::binary); f << c; }

int main() {
    const std::string root = "/tmp/drives_real_root", fl = "/tmp/drives_real_flash";
    system(("rm -rf " + root + " " + fl + " && mkdir -p " + root + "/bas " + root + "/cpm " + root + "/qdir " + fl).c_str());
    writefile(root + "/a.dsk", std::string(0x200, '\0'));
    writefile(root + "/b.dsk", std::string(0x200, '\0'));
    writefile(root + "/q.mzq", std::string(1000, '\xff'));
    writefile(root + "/bas/prog.mzf", std::string(128 + 16, '\x01'));
    writefile(root + "/cpm/readme.txt", "text\r\n");
    writefile(root + "/qdir/prog.mzf", std::string(128 + 16, '\x01'));
    ffstub_init(root.c_str(), fl.c_str());
    static FDCDevice f; static QDDevice q;
    fdc = &f; qd = &q;
    CHECK(drives::live != nullptr, "the live hooks are installed");

    // ----- a draft: made at once, taken back by a discard and by a reset
    {
        g_draft = true;
        const auto saved_keys = [&]() {
            keys[0] = {{"image_disk1", "sd:/a.dsk"}, {"image_disk2", "sd:/bas"}}; keys[1] = {{"image", "sd:/q.mzq"}};
        };
        saved_keys();
        f.setDriveConfig(0, "sd:/a.dsk", 0, false); f.setDriveContent(0, "sd:/a.dsk");
        f.setDriveConfig(1, "sd:/bas", 0, false); f.setDriveContent(1, "sd:/bas");
        q.setConfig("sd:/q.mzq", false); q.setDriveContent("sd:/q.mzq");
        for (int reset = 0; reset < 2; reset++) {
            const char* how = reset ? "reset" : "discard";
            const auto back = [&]() {
                if (reset) { drives::forget(); f.softReset(); q.softReset(); } else drives::discarded();
                saved_keys();
            };
            const auto as_saved = [&]() {
                return f.currentImage(0) == "sd:/a.dsk" && f.driveStatus(0).mounted && !f.driveStatus(0).protect &&
                       f.currentImage(1) == "sd:/bas" && f.driveStatus(1).dir && f.driveStatus(1).fs == 1 &&
                       q.currentImage() == "sd:/q.mzq" && q.hasDisk() && !q.isDirMount() && !q.isWriteProtected();
            };
            f.setDriveContent(2, "sd:/b.dsk");            // F3 in the explorer
            set("drv=1fdc", form::ACT_DEFAULT, "image_disk1");
            set("drv=2fdc", form::ACT_SET, "image_disk2", "sd:/a.dsk");
            set("drv=1fdc", form::ACT_SET, "image_disk1", "sd:/bas");
            CHECK(f.driveStatus(0).dir && f.currentImage(1) == "sd:/a.dsk" && f.driveStatus(1).mounted, "%s: two drives trade a folder and an image", how);
            back();
            CHECK(as_saved(), "%s: each has its own again ('%s' '%s')", how, f.currentImage(0).c_str(), f.currentImage(1).c_str());
            CHECK(f.driveStatus(2).mounted == !reset, "%s: the F3 mount %s", how, reset ? "goes, as ever" : "survives");
            set("drv=2fdc", form::ACT_NEXT, "fs_disk2"); set("drv=2fdc", form::ACT_NEXT, "fs_disk2");
            CHECK(f.driveStatus(1).fs == 2, "%s: the folder as CP/M", how);
            back();
            CHECK(as_saved(), "%s: and as BASIC (fs %d)", how, f.driveStatus(1).fs);
            set("drv=1fdc", form::ACT_NEXT, "write_protected1"); set("drv=0qd", form::ACT_NEXT, "write_protected");
            CHECK(f.driveStatus(0).protect && q.isWriteProtected() && q.hasDisk(), "%s: protected", how);
            back();
            CHECK(as_saved(), "%s: writable", how);
            set("drv=0qd", form::ACT_SET, "image", "sd:/qdir"); set("drv=0qd", form::ACT_NEXT, "write_protected");
            CHECK(q.isDirMount() && q.isWriteProtected(), "%s: a folder in the Quick Disk", how);
            back();
            CHECK(as_saved(), "%s: the Quick Disk's image", how);
            // only the protection of a drive F3 changed: the disk stays
            f.setDriveContent(0, "sd:/b.dsk"); q.setDriveContent("sd:/qdir");
            set("drv=1fdc", form::ACT_NEXT, "write_protected1"); set("drv=0qd", form::ACT_NEXT, "write_protected");
            back();
            if (reset) CHECK(as_saved(), "reset: the saved disks");
            else CHECK(f.currentImage(0) == "sd:/b.dsk" && !f.driveStatus(0).protect && q.isDirMount() && !q.isWriteProtected(), "discard: the F3 disks stay, unprotected");
            f.setDriveContent(0, "sd:/a.dsk"); q.setDriveContent("sd:/q.mzq");
        }
        // a reset in the middle of a save, with the folder's format changed and
        // not saved: the unfinished directory is dropped, not written out
        {
            const auto there = [&]() { return std::ifstream(root + "/bas/prog.mzf").good(); };
            set("drv=2fdc", form::ACT_NEXT, "fs_disk2");                 // auto -> BASIC, the same disk
            CHECK(f.driveStatus(1).fs == 1 && there(), "a folder as BASIC");
            const std::vector<uint8_t> none(128, 0xff);                  // its entry in the directory, wiped (inverted), not flushed yet
            uint32_t w = 0;
            f.drive[1].bs->seek(0x200); f.drive[1].bs->set(none.data(), 128, w);
            CHECK(w == 128 && there(), "written by the MZ-800, still in the card's memory");
            drives::forget(); f.softReset(); saved_keys();
            CHECK(there() && f.driveStatus(1).dir, "reset: the folder's file is still there");
            writefile(root + "/bas/prog.mzf", std::string(128 + 16, '\x01'));
        }
        // Setup switched the controller off, it runs until the restart: what is saved counts for its resets
        {
            drives::saved("[fdc]\r\nenabled=false\r\nimage_disk1=sd:/b.dsk\r\nimage_disk2=sd:/bas\r\n[qd]\r\nimage=sd:/q.mzq\r\n", false); f.softReset();
            CHECK(f.currentImage(0) == "sd:/b.dsk", "a controller switched off keeps its saved disks up to date ('%s')", f.currentImage(0).c_str());
            drives::saved(ini().c_str(), false); f.softReset();
        }
        // saved: from now on that is what a reset gives
        set("drv=1fdc", form::ACT_SET, "image_disk1", "sd:/b.dsk"); set("drv=2fdc", form::ACT_NEXT, "fs_disk2"); set("drv=2fdc", form::ACT_NEXT, "fs_disk2"); set("drv=0qd", form::ACT_NEXT, "write_protected");
        drives::saved(ini().c_str(), false);
        f.setDriveContent(0, "sd:/a.dsk"); f.softReset(); q.softReset();
        CHECK(f.currentImage(0) == "sd:/b.dsk" && f.driveStatus(1).fs == 2 && q.isWriteProtected(), "saved: a reset gives the new configuration");
        // settings loaded as a whole wait for the restart: only a drive the page
        // itself changed is kept
        set("drv=3fdc", form::ACT_SET, "image_disk3", "sd:/a.dsk"); set("drv=1fdc", form::ACT_NEXT, "write_protected1");
        const std::string was = f.configImage(0);
        drives::saved("[fdc]\r\nimage_disk1=sd:/none.dsk\r\nwrite_protected1=true\r\nimage_disk2=sd:/none.dsk\r\nimage_disk3=sd:/a.dsk\r\n[qd]\r\n", true);
        f.softReset(); q.softReset();
        CHECK(f.currentImage(0) == was && f.driveStatus(0).protect && f.driveStatus(1).dir && f.currentImage(2) == "sd:/a.dsk" && q.hasDisk(), "loaded and saved: a reset keeps what runs ('%s' '%s')", f.currentImage(0).c_str(), f.currentImage(1).c_str());
        f.setDriveConfig(2, "", 0, false); f.ejectDrive(2);
        drives::discarded();
        CHECK(f.currentImage(0) == "sd:/b.dsk" && f.driveStatus(1).fs == 2 && q.isWriteProtected(), "and there is nothing left to take back");
        // field by field: what the user did counts as it was done, not as the
        // settings loaded over it say. Drive 1: a disk; 2 (a folder): protected;
        // 4: a file that is not there; the Quick Disk: a disk
        for (int after = 0; after < 2; after++) {              // loaded after the changes, or before them
            const char* how = after ? "changed after loading" : "loaded over it";
            f.setDriveConfig(0, "sd:/a.dsk", 0, false); f.setDriveConfig(1, "sd:/bas", 0, false); f.setDriveConfig(2, "", 0, false); f.setDriveConfig(3, "", 0, false);
            q.setConfig("sd:/q.mzq", true); f.softReset(); q.softReset();
            const auto load = [&]() {
                keys[0] = {{"image_disk1", "sd:/none.dsk"}, {"fs_disk1", "cpm"}, {"write_protected1", "true"}, {"image_disk2", "sd:/a.dsk"}, {"fs_disk2", "cpm"}, {"write_protected2", "false"}, {"write_protected3", "true"}, {"write_protected4", "true"}};
                keys[1] = {{"image", "sd:/none.mzq"}, {"write_protected", "false"}};
            };
            saved_keys(); keys[1]["write_protected"] = "true";
            g_waits = after;
            if (after) load();
            set("drv=1fdc", form::ACT_SET, "image_disk1", "sd:/b.dsk");
            set("drv=2fdc", form::ACT_NEXT, "write_protected2");
            set("drv=4fdc", form::ACT_SET, "image_disk4", "sd:/later.dsk");
            set("drv=0qd", form::ACT_SET, "image", "sd:/qdir");
            CHECK(f.currentImage(0) == "sd:/b.dsk" && !f.driveStatus(0).protect && f.driveStatus(1).protect && f.driveStatus(1).fs == 1 && !f.driveStatus(3).protect && q.isDirMount() && q.isWriteProtected(), "%s: only what was changed acts", how);
            if (!after) load();
            drives::saved(ini().c_str(), true);
            for (int i = 0; i < 2; i++) {
                f.softReset(); q.softReset();
                CHECK(f.currentImage(0) == "sd:/b.dsk" && !f.driveStatus(0).protect && f.configFs(0) == 0, "%s, reset: the disk that was picked, its protection and format as before ('%s' %d %d)", how, f.currentImage(0).c_str(), f.driveStatus(0).protect, f.configFs(0));
                CHECK(f.currentImage(1) == "sd:/bas" && f.driveStatus(1).protect && f.driveStatus(1).fs == 1, "%s, reset: the folder stays BASIC, protected", how);
                CHECK(!f.driveStatus(2).protect && f.configImage(3) == "sd:/later.dsk" && !f.driveStatus(3).protect, "%s, reset: a drive nobody touched; a disk that did not open is still asked for ('%s')", how, f.configImage(3).c_str());
                CHECK(q.isDirMount() && q.currentImage() == "sd:/qdir" && q.isWriteProtected(), "%s, reset: the Quick Disk's folder, still protected", how);
            }
            // the format alone; and a device that the loaded settings do not have
            g_waits = true; set("drv=2fdc", form::ACT_DEFAULT, "fs_disk2"); set("drv=2fdc", form::ACT_NEXT, "fs_disk2"); set("drv=2fdc", form::ACT_NEXT, "fs_disk2");
            set("drv=0qd", form::ACT_NEXT, "write_protected"); set("drv=0qd", form::ACT_NEXT, "write_protected"); set("drv=0qd", form::ACT_SET, "image", "sd:/q.mzq");
            drives::saved("[fdc]\r\n", true); f.softReset(); q.softReset();
            CHECK(f.driveStatus(1).fs == 2 && f.currentImage(1) == "sd:/bas" && f.driveStatus(1).protect, "%s: the format alone (%d)", how, f.driveStatus(1).fs);
            CHECK(q.currentImage() == "sd:/q.mzq" && !q.isWriteProtected(), "%s: a device the loaded settings leave out runs on with what was picked ('%s')", how, q.currentImage().c_str());
            g_waits = false;
        }
        // the loaded settings spell the section [FDC]: still the same drive
        {
            f.setDriveConfig(0, "sd:/a.dsk", 0, false); f.softReset(); saved_keys();
            set("drv=1fdc", form::ACT_NEXT, "write_protected1");
            fdc_sec = "[FDC]\r\n"; saved_keys(); g_waits = true;
            set("drv=1FDC", form::ACT_SET, "image_disk1", "sd:/b.dsk");
            CHECK(f.currentImage(0) == "sd:/b.dsk" && f.driveStatus(0).protect, "[FDC]: a disk picked, the protection set before stays");
            drives::saved(ini().c_str(), true); f.softReset();
            CHECK(f.currentImage(0) == "sd:/b.dsk" && f.driveStatus(0).protect, "[FDC], reset: the same");
            fdc_sec = "[fdc]\r\n"; g_waits = false;
        }
        // a FORM SET without a draft while saved settings wait for the restart
        {
            g_draft = false; g_waits = true;
            f.setDriveConfig(0, "sd:/a.dsk", 0, false); f.setDriveConfig(1, "sd:/bas", 0, false); q.setConfig("sd:/q.mzq", false); f.softReset(); q.softReset();
            keys[0] = {{"image_disk1", "sd:/none.dsk"}, {"image_disk2", "sd:/none.dsk"}, {"fs_disk2", "cpm"}, {"write_protected2", "true"}}; keys[1] = {{"image", "sd:/none.mzq"}, {"write_protected", "true"}};
            set("drv=1fdc", form::ACT_NEXT, "write_protected1"); set("drv=2fdc", form::ACT_SET, "image_disk2", "sd:/bas"); set("drv=0qd", form::ACT_SET, "image", "sd:/qdir");
            for (int i = 0; i < 2; i++) {
                CHECK(f.currentImage(0) == "sd:/a.dsk" && f.driveStatus(0).protect, "no draft: protected, the waiting disk is not in it ('%s')", f.currentImage(0).c_str());
                CHECK(f.driveStatus(1).dir && f.driveStatus(1).fs == 1 && !f.driveStatus(1).protect && q.isDirMount() && !q.isWriteProtected(), "no draft: a disk picked, not with the waiting format and protection");
                f.softReset(); q.softReset();
            }
            set("drv=0qd", form::ACT_NEXT, "write_protected"); set("drv=0qd", form::ACT_NEXT, "write_protected"); q.softReset();
            CHECK(q.currentImage() == "sd:/qdir" && q.isWriteProtected(), "no draft: the Quick Disk's protection alone ('%s')", q.currentImage().c_str());
            g_draft = true; g_waits = false;
        }
        for (int d = 0; d < 4; d++) { f.setDriveConfig(d, "", 0, false); f.setDriveLive(d, 0, false); f.ejectDrive(d); }
        q.setConfig("", false); q.revert(true);
        keys[0].clear(); keys[1].clear();
        g_draft = false;
    }

    // as boot leaves it: drive 1 holds the ini's image
    keys[0]["image_disk1"] = "sd:/a.dsk";
    f.setDriveConfig(0, "sd:/a.dsk", 0, false);
    CHECK(f.setDriveContent(0, "sd:/a.dsk") > 0 && f.driveStatus(0).mounted && !f.driveStatus(0).dir, "boot: an image in drive 1");
    CHECK(text("Drives", 0) == "Floppy 1   a.dsk" && text("Drives", 1) == "Floppy 2   empty" && text("Drives", 4) == "Quick Disk empty", "Drives rows: '%s'", text("Drives", 0).c_str());

    // a folder for drive 2
    { form::Plan p = set("drv=2fdc", form::ACT_SET, "image_disk2", "sd:/bas");
      const auto st = f.driveStatus(1);
      CHECK(p.code == 0 && !strcmp(p.msg, "It is in the drive now") && st.mounted && st.dir && st.fs == 1 && f.currentImage(1) == "sd:/bas", "a BASIC folder mounts ('%s', fs %d)", p.msg, st.fs);
      CHECK(text("Drives", 1) == "Floppy 2   bas/" && text("drv=2fdc", 1) == "Folder format auto: BASIC", "and shows: '%s' '%s'", text("Drives", 1).c_str(), text("drv=2fdc", 1).c_str());
      f.softReset();
      CHECK(f.driveStatus(1).mounted && f.driveStatus(1).dir && f.currentImage(1) == "sd:/bas" && f.currentImage(0) == "sd:/a.dsk", "a Z80 reset keeps the folder"); }
    // the folder format: mounted again as CP/M, kept over a reset, back to auto
    { form::Plan p = set("drv=2fdc", form::ACT_NEXT, "fs_disk2");
      CHECK(p.code == 0 && keys[0]["fs_disk2"] == "basic" && f.driveStatus(1).fs == 1 && !strcmp(p.msg, "Shown as BASIC now"), "format basic ('%s')", p.msg);
      p = set("drv=2fdc", form::ACT_NEXT, "fs_disk2");
      CHECK(p.code == 0 && keys[0]["fs_disk2"] == "cpm" && f.driveStatus(1).fs == 2 && f.driveStatus(1).dir && !strcmp(p.msg, "Shown as CP/M now"), "format cpm: the folder is a CP/M disk now ('%s')", p.msg);
      f.softReset();
      CHECK(f.driveStatus(1).fs == 2 && f.currentImage(1) == "sd:/bas", "a reset keeps the format");
      // a reset that has to mount again uses the new format too
      f.ejectDrive(1); f.softReset();
      CHECK(f.driveStatus(1).dir && f.driveStatus(1).fs == 2, "a remount by the reset is CP/M as well");
      p = set("drv=2fdc", form::ACT_NEXT, "fs_disk2");
      CHECK(p.code == 0 && !keys[0].count("fs_disk2") && f.driveStatus(1).fs == 1, "format auto: BASIC again"); }
    // one folder in one drive: the page refuses; the controller would too
    { form::Plan p = set("drv=3fdc", form::ACT_SET, "image_disk3", "sd:/bas/");
      CHECK(p.code == 1 && !strcmp(p.msg, "Already in Floppy 2") && !keys[0].count("image_disk3") && !f.driveStatus(2).mounted, "a folder twice is refused ('%s')", p.msg);
      CHECK(f.setDriveContent(2, "sd:/bas/") < 0 && f.currentImage(2).empty() && !f.driveStatus(2).mounted, "the controller's own guard leaves the drive empty and says so"); }
    // an explorer (F3) mount is session state; a pick on the page is not
    { f.setDriveContent(0, "sd:/b.dsk");
      const Page d = page("Drives");
      CHECK(d.rows.size() == 5 && !strcmp(d.rows[0].text, "Floppy 1   b.dsk") && !strcmp(d.rows[0].line2, "Until reset. ini: a.dsk"), "a session mount is shown as one ('%s')", d.rows[0].line2);
      f.softReset();
      CHECK(f.currentImage(0) == "sd:/a.dsk", "the reset reverts a session mount (as before)");
      f.setDriveContent(0, "sd:/b.dsk");
      form::Plan p = set("drv=1fdc", form::ACT_SET, "image_disk1", "sd:/b.dsk");
      CHECK(p.code == 0 && keys[0]["image_disk1"] == "sd:/b.dsk" && f.currentImage(0) == "sd:/b.dsk", "picked on the page");
      f.softReset();
      CHECK(f.currentImage(0) == "sd:/b.dsk" && f.driveStatus(0).mounted && !strcmp(page("Drives").rows[0].line2, "CR: disk, format, protect"), "the reset keeps what the page set"); }
    // write protection
    { form::Plan p = set("drv=1fdc", form::ACT_NEXT, "write_protected1");
      CHECK(p.code == 0 && f.driveStatus(0).protect && !f.driveStatus(1).protect && f.driveStatus(0).mounted && !strcmp(p.msg, "Protected now"), "protected at once ('%s')", p.msg);
      CHECK(text("Drives", 0) == "Floppy 1   b.dsk        prot", "and shown: '%s'", text("Drives", 0).c_str());
      f.softReset();
      CHECK(f.driveStatus(0).protect, "a reset keeps the protection");
      p = set("drv=1fdc", form::ACT_NEXT, "write_protected1");
      CHECK(p.code == 0 && !f.driveStatus(0).protect && !keys[0].count("write_protected1"), "writable again"); }
    // empty
    { form::Plan p = set("drv=1fdc", form::ACT_DEFAULT, "image_disk1");
      CHECK(p.code == 0 && !f.driveStatus(0).mounted && f.currentImage(0).empty() && !strcmp(p.msg, "The drive is empty now"), "DEL empties the drive ('%s')", p.msg);
      f.softReset();
      CHECK(!f.driveStatus(0).mounted && f.driveStatus(1).mounted, "and a reset leaves it empty"); }

    // the Quick Disk
    { form::Plan p = set("drv=0qd", form::ACT_SET, "image", "sd:/q.mzq");
      CHECK(p.code == 0 && q.hasDisk() && !q.isDirMount() && q.currentImage() == "sd:/q.mzq" && !strcmp(p.msg, "It is in the drive now"), "QD: an image ('%s')", p.msg);
      q.softReset();
      CHECK(q.hasDisk() && q.currentImage() == "sd:/q.mzq", "QD: a reset keeps it");
      q.setDriveContent("sd:/qdir");
      CHECK(q.hasDisk() && q.isDirMount() && !strcmp(page("Drives").rows[4].line2, "Until reset. ini: q.mzq"), "QD: a session mount of a folder");
      q.softReset();
      CHECK(q.currentImage() == "sd:/q.mzq" && !q.isDirMount(), "QD: reverted by the reset (as before)");
      p = set("drv=0qd", form::ACT_NEXT, "write_protected");
      CHECK(p.code == 0 && q.isWriteProtected() && q.hasDisk() && !strcmp(p.msg, "Protected now"), "QD: protected, the disk still in ('%s')", p.msg);
      p = set("drv=0qd", form::ACT_SET, "image", "sd:/qdir");
      CHECK(p.code == 0 && q.hasDisk() && q.isDirMount() && q.isWriteProtected() && text("Drives", 4) == "Quick Disk qdir/        prot", "QD: a folder ('%s')", text("Drives", 4).c_str());
      q.softReset();
      CHECK(q.hasDisk() && q.isDirMount() && q.currentImage() == "sd:/qdir", "QD: the folder survives the reset");
      // the same image again (the FatFS file-lock trap: open() lets go first)
      p = set("drv=0qd", form::ACT_SET, "image", "sd:/q.mzq");
      q.setDriveContent("sd:/q.mzq");
      CHECK(q.hasDisk(), "QD: the image in the drive mounts again");
      p = set("drv=0qd", form::ACT_SET, "image", "sd:/none.mzq");
      CHECK(p.code == 0 && !q.hasDisk() && !strcmp(p.msg, "Set, but it did not open") && text("Drives", 4) == "Quick Disk empty", "QD: a file that is not there ('%s')", p.msg);
      p = set("drv=0qd", form::ACT_DEFAULT, "image");
      CHECK(p.code == 0 && !q.hasDisk() && q.currentImage().empty() && !strcmp(p.msg, "The drive is empty now"), "QD: DEL");
      q.softReset();
      CHECK(!q.hasDisk(), "QD: empty after a reset"); }

    printf("drives (real fdc/qd): %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
