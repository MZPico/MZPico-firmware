/*
 * GPL notice preserved from original C implementation:
 *   (c) 2009 Michal Hucik <http://www.ordoz.com>
 *   (c) 2012 Bohumil Novacek <http://dzi.n.cz/8bit/>
 * Ported to C++ and integrated with MZDevice by Martin Matyas, 2025.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <cstdint>
#include <cstring>
#include "ff.h"
#include "mz_devices.hpp"
#include "bus.hpp"
#include "common.hpp"
#include "byte_source.hpp"

class FDCDirSource;

constexpr bool FDC_EXWAIT = true;
constexpr uint8_t FDC_DEFAULT_BASE_PORT = 0xd8;
constexpr const char FDC_ID[] = "fdc";

#define FDC_WRITE_PORTS 8
#define FDC_READ_PORTS 4
#define FDC_NUM_DRIVES 4
#define FILENAME_LENGTH 32

class FDCDevice final : public MZDevice {
public:
    explicit FDCDevice();
    ~FDCDevice();
    int init() override;
    void softReset() override;
    int isInterrupt() override;
    // Not RAM_FUNC: read at setup only, and an in-class (COMDAT) function in
    // the RAM_FUNC section next to fdc.cpp's handlers is a section type
    // conflict for GCC 14
    bool needsExwait() const override { return FDC_EXWAIT; }
    std::vector<uint8_t> getReadPorts() const override;
    std::vector<uint8_t> getWritePorts() const override;
    int readConfig(dictionary *ini) override;
    int flush() override;
    static ALWAYS_INLINE std::string getDevType() { return FDC_ID; }
    int setDriveContent(uint8_t drive_id, const char* file_path);
    void ejectDrive(uint8_t drive_id); // leave the drive empty (session state)
    const std::string& currentImage(uint8_t drive_id) const { return cur_image[drive_id < FDC_NUM_DRIVES ? drive_id : 0]; }
    const std::string& configImage(uint8_t drive_id) const { return cfg_image[drive_id < FDC_NUM_DRIVES ? drive_id : 0]; }
    uint8_t configFs(uint8_t drive_id) const { return drive[drive_id < FDC_NUM_DRIVES ? drive_id : 0].cfg_fs; }
    bool configWp(uint8_t drive_id) const { return drive[drive_id < FDC_NUM_DRIVES ? drive_id : 0].cfg_wp; }
    // The Settings Drives page: what a drive holds right now, and a change
    // of its configuration while the device runs. setDriveLive: the write
    // protection acts at once, the folder format at the next directory mount.
    // setDriveConfig only records what a Z80 reset or revertDrive goes back
    // to. Neither mounts: the caller does (setDriveContent / ejectDrive).
    // fs: 0 none, 1 basic, 2 cpm (a directory mount); read_only: the image
    // file cannot be written; protect: the configured write protection
    struct DriveStatus { bool mounted, dir, read_only, protect; uint8_t fs; };
    DriveStatus driveStatus(uint8_t drive_id) const;
    void setDriveLive(uint8_t drive_id, uint8_t fs_cfg, bool wp);
    void setDriveConfig(uint8_t drive_id, const char* image, uint8_t fs_cfg, bool wp);
    // Back to the configured protection and folder format - and disk; without
    // `content` the disk that is in the drive stays (a folder whose format
    // changes is mounted again)
    void revertDrive(uint8_t drive_id, bool content);

private:
    static int ReadThunk(MZDevice* dev, uint8_t port, uint8_t* dt, uint8_t high_addr);
    static int WriteThunk(MZDevice* dev, uint8_t port, uint8_t  dt, uint8_t high_addr);
    int32_t getTrackOffset(uint8_t drive_id, uint8_t track, uint8_t side);
    uint8_t seekToSector(uint8_t drive_id, uint8_t sector);
    uint8_t setTrack();
    int fdcRead(uint8_t port, uint8_t* dt, uint8_t high_addr);
    int fdcWrite(uint8_t port, uint8_t  dt, uint8_t high_addr);
    int writeTrackByte(uint8_t dt);
    int finishTrackWrite();
    int abortTrackWrite();
    uint8_t readTrackByte();

private:
    struct FDDrive {
        std::unique_ptr<ByteSource> bs;
        FDCDirSource* dirsrc{nullptr}; // non-null when bs is a directory mount
        uint8_t TRACK{0};
        uint8_t SECTOR{0};
        uint8_t SIDE{0};
        int32_t track_offset{0};
        uint16_t sector_size{0};
        uint8_t wp{0};     // per-drive write protect
        uint8_t fs_cfg{0}; // dir-mount filesystem: 0 auto, 1 basic, 2 cpm
        uint8_t cfg_wp{0}, cfg_fs{0}; // the two as configured: what a reset reverts to
    };
    // effective protection: ini flag or a read-only image file/medium
    static bool isProtected(const FDDrive& d) { return d.wp || (d.bs && d.bs->readOnly()); }
    uint8_t regSTATUS{0};
    uint8_t regDATA{0};
    uint8_t regTRACK{0};
    uint8_t regSECTOR{0};
    uint8_t SIDE{0};
    uint8_t buffer[0x100]{};
    uint16_t buffer_pos{0};
    uint8_t COMMAND{0};
    uint8_t MOTOR{0};
    uint8_t DENSITY{0};
    uint8_t EINT{0};
    uint16_t DATA_COUNTER{0};
    FDDrive drive[FDC_NUM_DRIVES]{};
    uint8_t MULTIBLOCK_RW{0};
    uint8_t STATUS_SCRIPT{0};
    uint8_t waitForInt{0};
    uint8_t write_track_stage{0};
    uint16_t write_track_counter{0};
    uint8_t rt_phase{0};        // READ TRACK stream synthesis state
    uint8_t rt_sec_idx{0};
    uint16_t rt_remaining{0};
    uint8_t reading_status_counter{0};
    uint8_t error_int{0}; // /INT for a command that terminated immediately
    int fd0disabled{-1};
    // Explorer mounts are session state: softReset() reverts each drive to
    // its ini-configured image (cfg_image), like the old full reboot did
    std::string cfg_image[FDC_NUM_DRIVES];
    std::string cur_image[FDC_NUM_DRIVES];
};

