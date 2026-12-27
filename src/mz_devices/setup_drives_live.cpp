// The running floppy and Quick Disk devices for the Settings Drives page
// (setup_page_drives.hpp): what a drive holds, and a change of its ini
// configuration made at once. Runs where FDDMOUNT runs: on core 1, inside
// the unicard data-port handler, under EXWAIT - the Z80 is in the Settings
// program, so no floppy or Quick Disk transfer is under way.
#include "setup_page_drives.hpp"
#include "device.hpp"
#include "mz_devices.hpp"
#include "ff.h"
#include <strings.h>

namespace {

// A device of an [fdc*] / [qd*] section is an FDCDevice / a QDDevice: boot
// picks the class by the section name without its digits (device_main1)
#ifndef UNICARD_HOST_SIM
FDCDevice* fdc_of(const char* sec) { return static_cast<FDCDevice*>(MZDeviceManager::findRunning(sec)); }
QDDevice* qd_of(const char* sec) { return static_cast<QDDevice*>(MZDeviceManager::findRunning(sec)); }
#else
// the host harnesses have one stub of each
FDCDevice* fdc_of(const char* sec) { return strcasecmp(sec, "fdc") ? nullptr : fdc; }
QDDevice* qd_of(const char* sec) { return strcasecmp(sec, "qd") ? nullptr : qd; }
#endif

bool is_dir(const char* path) {
    static FILINFO fno;                       // with LFN ~280 bytes: not on the core-1 stack
    std::string p(path);
    while (p.size() > 1 && p.back() == '/' && p[p.size() - 2] != ':') p.pop_back();
    return f_stat(p.c_str(), &fno) == FR_OK && (fno.fattrib & AM_DIR);
}

bool state(const char* sec, bool is_qd, unsigned drive, drives::State& st) {
    st.mounted = st.dir = st.read_only = false;   // in place: no second State on the stack
    st.fs = 0;
    st.image.clear();
    st.config.clear();
    if (is_qd) {
        const QDDevice* q = qd_of(sec);
        if (!q) return false;
        st.mounted = q->hasDisk();            // currentImage() also names a disk that did not mount
        st.dir = q->isDirMount();
        st.read_only = q->imageReadOnly();
        if (st.mounted) st.image = q->currentImage();
        st.config = q->configImage();
        st.config_fs = 0;
        st.config_wp = q->configWriteProtected();
        return true;
    }
    const FDCDevice* f = fdc_of(sec);
    if (!f || drive > 3) return false;
    const FDCDevice::DriveStatus ds = f->driveStatus(static_cast<uint8_t>(drive));
    st.mounted = ds.mounted;
    st.dir = ds.dir;
    st.read_only = ds.read_only;
    st.fs = ds.fs;
    if (ds.mounted) st.image = f->currentImage(static_cast<uint8_t>(drive));
    st.config = f->configImage(static_cast<uint8_t>(drive));
    st.config_fs = f->configFs(static_cast<uint8_t>(drive));
    st.config_wp = f->configWp(static_cast<uint8_t>(drive));
    return true;
}

int mount_result(bool ok, const char* path) {
    if (ok) return drives::R_OK;
    // a folder that exists fails only for RAM (the mount's model of it)
    return is_dir(path) ? drives::R_NO_RAM : drives::R_NO_FILE;
}

int apply(const char* sec, bool is_qd, unsigned drive, const drives::Want& w) {
    if (is_qd) {
        QDDevice* q = qd_of(sec);
        if (!q) return drives::R_OK;
        if (!w.draft) q->setConfig(w.image, w.wp);                // what a Z80 reset reverts to
        if (w.what == drives::CH_WP) q->setWriteProtected(w.wp);  // opens the disk again with the new protection
        if (w.what != drives::CH_IMAGE) return drives::R_OK;
        q->setDriveContent(w.image);                              // "" = no disk; open() lets go of the old image first
        return mount_result(!w.image[0] || q->hasDisk(), w.image);
    }
    FDCDevice* f = fdc_of(sec);
    if (!f || drive > 3) return drives::R_OK;
    const uint8_t d = static_cast<uint8_t>(drive);
    // the format of the next folder mount, the protection, which the
    // controller reads at every command, and (saved) the reset-revert image
    f->setDriveLive(d, w.fs_cfg, w.wp);
    if (!w.draft) f->setDriveConfig(d, w.image, w.fs_cfg, w.wp);
    if (w.what == drives::CH_WP) return drives::R_OK;
    if (w.what == drives::CH_FS) {
        // a folder in the drive is shown in the new format: mounted again
        // (the folder that is in it, which an explorer mount may have changed)
        if (!f->driveStatus(d).dir) return drives::R_OK;
        static std::string cur;                                  // static: the mount runs below this frame
        cur = f->currentImage(d);                                // a copy: the mount rewrites it
        return mount_result(f->setDriveContent(d, cur.c_str()) >= 0, cur.c_str());
    }
    if (!w.image[0]) { f->ejectDrive(d); return drives::R_OK; }
    return mount_result(f->setDriveContent(d, w.image) >= 0, w.image);
}

void keep(const char* sec, bool is_qd, unsigned drive, const drives::Want& w) {
    if (is_qd) { if (QDDevice* q = qd_of(sec)) q->setConfig(w.image, w.wp); return; }
    if (FDCDevice* f = fdc_of(sec)) f->setDriveConfig(static_cast<uint8_t>(drive), w.image, w.fs_cfg, w.wp);
}

void eject(const char* sec, bool is_qd, unsigned drive) {
    if (is_qd) { if (QDDevice* q = qd_of(sec)) q->setDriveContent(""); return; }
    if (FDCDevice* f = fdc_of(sec)) f->ejectDrive(static_cast<uint8_t>(drive));
}

void revert(const char* sec, bool is_qd, unsigned drive, bool content) {
    if (is_qd) { if (QDDevice* q = qd_of(sec)) q->revert(content); return; }
    if (FDCDevice* f = fdc_of(sec)) f->revertDrive(static_cast<uint8_t>(drive), content);
}

const drives::Live impl = { state, apply, keep, eject, revert };
struct Install { Install() { drives::live = &impl; } } install;

}  // namespace
