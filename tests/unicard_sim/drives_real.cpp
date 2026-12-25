// The Settings Drives page against the REAL floppy controller and Quick
// Disk (src/mz_devices/fdc.cpp, qd.cpp and their byte sources over the
// POSIX FatFS stub): what a SET leaves in the drive, and that a Z80 reset
// (softReset) keeps it. sim.cpp, section 12j, runs the same page through
// unicard.cpp with stand-in devices; here the ini write is done by hand.
#include "device.hpp"
#include "setup_page_drives.hpp"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fstream>
#include <map>
#include <string>
#include <vector>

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
static std::string ini() {
    std::string o = "[fdc]\r\n";
    for (auto& k : keys[0]) o += k.first + "=" + k.second + "\r\n";
    o += "[qd]\r\n";
    for (auto& k : keys[1]) o += k.first + "=" + k.second + "\r\n";
    return o;
}

// FORM SET as unicard.cpp runs it: the plan, the write, the running device
static form::Plan set(const char* page, uint8_t act, const char* key, const char* value = "") {
    form::Plan p;
    { const std::string t = ini(); form::Ctx c{t.c_str(), nullptr, "test"};
      if (!form::plan(c, page, act, "", key, value, p)) { p.code = 0xEE; return p; } }
    if (p.write) {
        auto& m = keys[p.wsec == "qd" ? 1 : 0];
        if (p.wval.empty()) m.erase(p.wkey); else m[p.wkey] = p.wval;
    }
    { const std::string t = ini(); form::Ctx c{t.c_str(), nullptr, "test"};
      if (drives::is_page(page)) drives::applied(c, page, p); }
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

    // as boot leaves it: drive 1 holds the ini's image
    keys[0]["image_disk1"] = "sd:/a.dsk";
    f.setDriveConfig(0, "sd:/a.dsk", 0, false);
    CHECK(f.setDriveContent(0, "sd:/a.dsk") > 0 && f.driveStatus(0).mounted && !f.driveStatus(0).dir, "boot: an image in drive 1");
    CHECK(text("Drives", 0) == "Floppy 1   a.dsk" && text("Drives", 1) == "Floppy 2   empty" && text("Drives", 4) == "Quick Disk empty", "Drives rows: '%s'", text("Drives", 0).c_str());

    // a folder for drive 2
    { form::Plan p = set("drv=2fdc", form::ACT_SET, "image_disk2", "sd:/bas");
      const auto st = f.driveStatus(1);
      CHECK(p.code == 0 && !strcmp(p.msg, "Saved. It is in the drive") && st.mounted && st.dir && st.fs == 1 && f.currentImage(1) == "sd:/bas", "a BASIC folder mounts ('%s', fs %d)", p.msg, st.fs);
      CHECK(text("Drives", 1) == "Floppy 2   bas/" && text("drv=2fdc", 1) == "Folder format auto: BASIC", "and shows: '%s' '%s'", text("Drives", 1).c_str(), text("drv=2fdc", 1).c_str());
      f.softReset();
      CHECK(f.driveStatus(1).mounted && f.driveStatus(1).dir && f.currentImage(1) == "sd:/bas" && f.currentImage(0) == "sd:/a.dsk", "a Z80 reset keeps the folder"); }
    // the folder format: mounted again as CP/M, kept over a reset, back to auto
    { form::Plan p = set("drv=2fdc", form::ACT_NEXT, "fs_disk2");
      CHECK(p.code == 0 && keys[0]["fs_disk2"] == "basic" && f.driveStatus(1).fs == 1 && !strcmp(p.msg, "Saved. Shown as BASIC now"), "format basic ('%s')", p.msg);
      p = set("drv=2fdc", form::ACT_NEXT, "fs_disk2");
      CHECK(p.code == 0 && keys[0]["fs_disk2"] == "cpm" && f.driveStatus(1).fs == 2 && f.driveStatus(1).dir && !strcmp(p.msg, "Saved. Shown as CP/M now"), "format cpm: the folder is a CP/M disk now ('%s')", p.msg);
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
      CHECK(p.code == 0 && f.driveStatus(0).protect && !f.driveStatus(1).protect && f.driveStatus(0).mounted && !strcmp(p.msg, "Saved. Protected now"), "protected at once ('%s')", p.msg);
      CHECK(text("Drives", 0) == "Floppy 1   b.dsk        prot", "and shown: '%s'", text("Drives", 0).c_str());
      f.softReset();
      CHECK(f.driveStatus(0).protect, "a reset keeps the protection");
      p = set("drv=1fdc", form::ACT_NEXT, "write_protected1");
      CHECK(p.code == 0 && !f.driveStatus(0).protect && !keys[0].count("write_protected1"), "writable again"); }
    // empty
    { form::Plan p = set("drv=1fdc", form::ACT_DEFAULT, "image_disk1");
      CHECK(p.code == 0 && !f.driveStatus(0).mounted && f.currentImage(0).empty() && !strcmp(p.msg, "Saved. The drive is empty"), "DEL empties the drive ('%s')", p.msg);
      f.softReset();
      CHECK(!f.driveStatus(0).mounted && f.driveStatus(1).mounted, "and a reset leaves it empty"); }

    // the Quick Disk
    { form::Plan p = set("drv=0qd", form::ACT_SET, "image", "sd:/q.mzq");
      CHECK(p.code == 0 && q.hasDisk() && !q.isDirMount() && q.currentImage() == "sd:/q.mzq" && !strcmp(p.msg, "Saved. It is in the drive"), "QD: an image ('%s')", p.msg);
      q.softReset();
      CHECK(q.hasDisk() && q.currentImage() == "sd:/q.mzq", "QD: a reset keeps it");
      q.setDriveContent("sd:/qdir");
      CHECK(q.hasDisk() && q.isDirMount() && !strcmp(page("Drives").rows[4].line2, "Until reset. ini: q.mzq"), "QD: a session mount of a folder");
      q.softReset();
      CHECK(q.currentImage() == "sd:/q.mzq" && !q.isDirMount(), "QD: reverted by the reset (as before)");
      p = set("drv=0qd", form::ACT_NEXT, "write_protected");
      CHECK(p.code == 0 && q.isWriteProtected() && q.hasDisk() && !strcmp(p.msg, "Saved. Protected now"), "QD: protected, the disk still in ('%s')", p.msg);
      p = set("drv=0qd", form::ACT_SET, "image", "sd:/qdir");
      CHECK(p.code == 0 && q.hasDisk() && q.isDirMount() && q.isWriteProtected() && text("Drives", 4) == "Quick Disk qdir/        prot", "QD: a folder ('%s')", text("Drives", 4).c_str());
      q.softReset();
      CHECK(q.hasDisk() && q.isDirMount() && q.currentImage() == "sd:/qdir", "QD: the folder survives the reset");
      // the same image again (the FatFS file-lock trap: open() lets go first)
      p = set("drv=0qd", form::ACT_SET, "image", "sd:/q.mzq");
      q.setDriveContent("sd:/q.mzq");
      CHECK(q.hasDisk(), "QD: the image in the drive mounts again");
      p = set("drv=0qd", form::ACT_SET, "image", "sd:/none.mzq");
      CHECK(p.code == 0 && !q.hasDisk() && !strcmp(p.msg, "Saved, but it did not open") && text("Drives", 4) == "Quick Disk empty", "QD: a file that is not there ('%s')", p.msg);
      p = set("drv=0qd", form::ACT_DEFAULT, "image");
      CHECK(p.code == 0 && !q.hasDisk() && q.currentImage().empty() && !strcmp(p.msg, "Saved. The drive is empty"), "QD: DEL");
      q.softReset();
      CHECK(!q.hasDisk(), "QD: empty after a reset"); }

    printf("drives (real fdc/qd): %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
