#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include "ff.h"
// The floppy controller and the Quick Disk as far as unicard.cpp and the
// Settings Drives page (setup_drives_live.cpp) use them. The mount rules
// mirror the devices: a failed mount leaves the drive empty, softReset()
// puts the configured image back. `fail` = a path that does not mount.
inline bool stub_is_dir(const std::string& p) { static FILINFO fi; return !p.empty() && f_stat(p.c_str(), &fi) == FR_OK && (fi.fattrib & AM_DIR); }
struct FDCDevice {
    struct DriveStatus { bool mounted, dir, read_only, protect; uint8_t fs; };
    std::vector<std::string> mounted = std::vector<std::string>(4);
    std::vector<std::string> cfg = std::vector<std::string>(4);
    uint8_t fs_cfg[4] = {0, 0, 0, 0}, fs_now[4] = {0, 0, 0, 0};
    bool wp[4] = {false, false, false, false}, dir[4] = {false, false, false, false};
    int mounts = 0;
    std::string fail;
    int setDriveContent(uint8_t d, const char* p) {
        if (d > 3) return -1;
        const std::string path(p);
        mounts++;
        mounted[d].clear(); dir[d] = false; fs_now[d] = 0;
        if (path == fail) return -1;
        dir[d] = stub_is_dir(path);
        if (dir[d]) fs_now[d] = fs_cfg[d] ? fs_cfg[d] : 1;      // auto finds BASIC
        mounted[d] = path;
        return 1;
    }
    void ejectDrive(uint8_t d) { if (d <= 3) { mounted[d].clear(); dir[d] = false; fs_now[d] = 0; } }
    const std::string& currentImage(uint8_t d) const { return mounted[d]; }
    DriveStatus driveStatus(uint8_t d) const { return DriveStatus{!mounted[d].empty(), dir[d], false, wp[d], fs_now[d]}; }
    void setDriveConfig(uint8_t d, const char* image, uint8_t fs, bool w) { cfg[d] = image; fs_cfg[d] = fs; wp[d] = w; }
    void softReset() {
        for (uint8_t d = 0; d < 4; d++) {
            if (mounted[d] == cfg[d]) continue;
            if (cfg[d].empty()) ejectDrive(d); else setDriveContent(d, cfg[d].c_str());
        }
    }
};
struct QDDevice {
    std::string path, cfg, fail;
    bool wp = false;
    int opens = 0;
    void setDriveContent(const std::string& p) { path = p; opens++; }
    const std::string& currentImage() const { return path; }
    bool hasDisk() const { return !path.empty() && path != fail; }
    void setConfigPath(const std::string& p) { cfg = p; }
    bool isDirMount() const { return hasDisk() && stub_is_dir(path); }
    bool imageReadOnly() const { return false; }
    void setWriteProtected(bool on) { wp = on; if (hasDisk()) opens++; }
    void softReset() { if (path != cfg) { path = cfg; opens++; } }
};
extern FDCDevice* fdc;
extern QDDevice* qd;
