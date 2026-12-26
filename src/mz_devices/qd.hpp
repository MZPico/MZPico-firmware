#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include "ff.h"
#include "mz_devices.hpp"
#include "byte_source.hpp"

class QDDirSource;

#define QD_PORTS      4
#define QDISK_FORMAT_SIZE            82958
#define QDISK_IMAGE_MAX_SIZE         (QDISK_FORMAT_SIZE + 84 + 0x1a80)

#define QDISK_DISCONNECTED           0
#define QDISK_CONNECTED              1

#define QDSIO_CHANNEL_A              0
#define QDSIO_CHANNEL_B              1

#define QDSTS_NO_DISC                0
#define QDSTS_IMG_READY              1
#define QDSTS_HEAD_HOME              2
#define QDSTS_IMG_SYNC               4
#define QDSTS_IMG_READONLY           8

constexpr bool QD_EXWAIT = true;
constexpr const char QD_ID[] = "qd";
constexpr uint8_t QD_DEFAULT_BASE_PORT = 0xf4;

typedef enum en_QDSIO_ADDR {
    QDSIO_ADDR_DATA_A = 0,
    QDSIO_ADDR_DATA_B,
    QDSIO_ADDR_CTRL_A,
    QDSIO_ADDR_CTRL_B
} en_QDSIO_ADDR;

typedef enum en_QDSIO_REGADRR {
    QDSIO_REGADDR_0 = 0,
    QDSIO_REGADDR_1,
    QDSIO_REGADDR_2,
    QDSIO_REGADDR_3,
    QDSIO_REGADDR_4,
    QDSIO_REGADDR_5,
    QDSIO_REGADDR_6,
    QDSIO_REGADDR_7
} en_QDSIO_REGADRR;

typedef enum en_QDSIO_WR0CMD {
    QDSIO_WR0CMD_NONE = 0,
    QDSIO_WR0CMD_SDLC_STOP,
    QDSIO_WR0CMD_RESET_INTF,
    QDSIO_WR0CMD_RESET,
    QDSIO_WR0CMD_ENABLE_INT,
    QDSIO_WR0CMD_RESET_OUTBUF_INT,
    QDSIO_WR0CMD_RESET_ERRFL,
    QDSIO_WR0CMD_RETI
} en_QDSIO_WR0CMD;

typedef struct st_QDSIO_CHANNEL {
    char name;
    en_QDSIO_REGADRR REG_addr;
    uint8_t Wreg[8];
    uint8_t Rreg[3];
} st_QDSIO_CHANNEL;

class QDDevice final : public MZDevice {
public:
    explicit QDDevice();
    ~QDDevice();

    int init() override;
    void softReset() override;
    int isInterrupt() override;
    bool needsExwait() const override { return QD_EXWAIT; }
    std::vector<uint8_t> getReadPorts() const override;
    std::vector<uint8_t> getWritePorts() const override;
    int readConfig(dictionary *ini) override;
    int flush() override;
    static std::string getDevType() { return QD_ID; }

    void open();
    void close();

    void setConnected(bool on);
    void setWriteProtected(bool on);
    bool isWriteProtected() const;

    void setDriveContent(const std::string& path);
    const std::string& getStdImagePath() const { return stdPath; }
    const std::string& currentImage() const { return stdPath; }
    const std::string& configImage() const { return cfgPath; }
    bool configWriteProtected() const { return cfgWriteProtected; }
    bool hasDisk() const { return (status & QDSTS_IMG_READY) != 0; }
    // The Settings Drives page: the configuration a Z80 reset or revert()
    // goes back to (nothing is mounted), and what the drive holds
    void setConfig(const std::string& path, bool wp) { cfgPath = path; cfgWriteProtected = wp; }
    // Back to the configured write protection - and disk (content)
    void revert(bool content);
    bool isDirMount() const { return dirsrc != nullptr; }
    bool imageReadOnly() const { return bs && bs->readOnly(); }
    static int readByte(MZDevice* self_, uint8_t port, uint8_t *dt, uint8_t /*high_addr*/);
    static int writeByte(MZDevice* self_, uint8_t port, uint8_t dt, uint8_t /*high_addr*/);

private:
    unsigned connected{QDISK_CONNECTED};
    unsigned status{QDSTS_NO_DISC};
    st_QDSIO_CHANNEL channel[2]{};
    uint16_t out_crc16{0};
    unsigned image_position{0};
    std::string stdPath;
    std::string cfgPath; // ini-configured image; softReset reverts to it
    bool writeProtected{false};
    bool cfgWriteProtected{false}; // as configured; softReset reverts to it
    std::unique_ptr<ByteSource> bs;
    QDDirSource* dirsrc{nullptr}; // non-null when bs is a directory mount

    void driveReset();
    uint8_t readByteFromDrive();
    void writeByteIntoDrive(uint8_t value);
    int testDiskIsWriteable();
};
