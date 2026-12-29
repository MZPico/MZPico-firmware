#include <cstring>
#include "common.hpp"
#include "embedded_mzf.hpp"
#include "ram_source.hpp"
#include "file_source.hpp"
#include "mzf_sram_file_source.hpp"
#include "mzf_sram_ram_source.hpp"
#include "sramdisk.hpp"

REGISTER_MZ_DEVICE(SRamDisk)

// The card's images are read where they lie in flash: a packed one (#73)
// would need a heap copy that image=@explorer does not need today
static_assert(!emb_menu_packed && !emb_explorer_packed, "SRAM card images must be kept plain");

SRamDisk::SRamDisk()
{
    readMappings[0].fn = SRamDisk::resetPort;
    readMappings[1].fn  = SRamDisk::readPort;
    writeMappings[0].fn = NULL;
    writeMappings[1].fn = NULL;
    writeMappings[2].fn = SRamDisk::writePort;

    // Initialize port mappings with defaults
    auto readPorts = getReadPorts();
    auto writePorts = getWritePorts();
    initializePortMappings(readPorts, writePorts);
    data = NULL;
    readOnly = false;
    firstByte = -1;
    allowBoot = true;
    size = 0;
    bs = nullptr;
}

std::vector<uint8_t> SRamDisk::getReadPorts() const {
    return {SRAM_DEFAULT_BASE_PORT, SRAM_DEFAULT_BASE_PORT + 1};
}

std::vector<uint8_t> SRamDisk::getWritePorts() const {
    return {SRAM_DEFAULT_BASE_PORT, SRAM_DEFAULT_BASE_PORT + 1, SRAM_DEFAULT_BASE_PORT + 2};
}

int SRamDisk::init() {
    firstByte = -1;
    return 0;
}

int SRamDisk::readConfig(dictionary *ini) {
    if (!ini) return -1;

    allowBoot = iniparser_getboolean(ini, (getDevID() + ":allow_boot").c_str(), true);
    readOnly = iniparser_getboolean(ini, (getDevID() + ":read_only").c_str(), true);
    bool in_ram = iniparser_getboolean(ini, (getDevID() + ":in_ram").c_str(), false);
    // "image=" with nothing behind it is the default too: a card without a
    // byte source starts nothing, and with it goes the way to the menu and
    // to Settings (issue #35)
    std::string image = iniparser_getstring(ini, (getDevID() + ":image").c_str(), "");
    if (image.empty()) image = "@menu";
    uint16_t sz = iniparser_getint(ini, (getDevID() + ":size").c_str(), 0);
    if (sz) size = sz;
    return setDriveContent(image, in_ram);
}

// Never inlined: where `src` is a known array GCC 14 (the release build) copies
// from a second one of its own making, 34 KB for the menu and the explorer
__attribute__((noinline, noclone))
int SRamDisk::loadMzf(const uint8_t* src, size_t src_size, bool in_ram) {
    size = std::max<size_t>(size, src_size);

    if (in_ram) {
        uint8_t* buffer = new (std::nothrow) uint8_t[src_size];
        if (!buffer) return E_DEVICE_NO_MEMORY;

        std::memcpy(buffer, src, src_size);
        data = buffer;
        held = static_cast<uint32_t>(src_size) + 8;
    } else {
        data = const_cast<uint8_t*>(src);
        readOnly = true;
    }

    ByteSourceFactory::from_mzf_to_sram_ram(data, size, bs);
    return 0;
}

int SRamDisk::setDriveContent(const std::string& content, bool in_ram) {
    if (content == "@menu") {
        return loadMzf(emb_menu_data, emb_menu_size, in_ram);
    }
    else if (content == "@explorer") {
        return loadMzf(emb_explorer_data, emb_explorer_size, in_ram);
    }
    else {
        readOnly = true;
        ByteSourceFactory::from_mzf_to_sram_file(content.c_str(), 128, bs);
        size = SRAM_DEFAULT_SIZE;
    }

    return 0;
}

int SRamDisk::flush() {
    if (!bs)
        return -1;
    
    return bs->flush();
}

// The handlers do not count on a byte source (issue #35): without one the
// ROM's probe finds no card, and reads give 0xFF - as they do for an image
// file that is not there, whose header check then fails

RAM_FUNC int SRamDisk::writePort(MZDevice* self, uint8_t port, uint8_t dt, uint8_t high_addr) {
    auto* disk = static_cast<SRamDisk*>(self);
    if (!disk->bs) return 0;

    if (disk->readOnly) {
        // Nothing is stored, but the ROM looks for a card by writing 0xA5 to
        // its first byte and reading it back (9Z-504M E7BA): that byte is
        // kept for one read. Written as the start of more (ES: the header
        // follows) it is no probe and is forgotten (issue #49)
        disk->firstByte = disk->allowBoot && disk->bs->tell() == 0 ? dt : -1;
        disk->bs->next();
        return 0;
    }

    if (disk->bs->tell() == 0) {
        if (disk->allowBoot || dt != 0xa5) disk->bs->setByte(dt);
        // don't write anything if attempting to write 0xa5 to the first byte - a hack to prevent sram detection on boot
        return 0;
    }

    disk->bs->setByte(dt);
    return 0;
}

RAM_FUNC int SRamDisk::resetPort(MZDevice* self, uint8_t port, uint8_t* dt, uint8_t high_addr) {
    auto* disk = static_cast<SRamDisk*>(self);
    if (disk->bs) disk->bs->seek(0);
    return 0;
}

RAM_FUNC int SRamDisk::readPort(MZDevice* self, uint8_t port, uint8_t* dt, uint8_t high_addr) {
    auto* disk = static_cast<SRamDisk*>(self);
    if (!disk->bs) { *dt = 0xff; return 0; }

    if (disk->readOnly && disk->allowBoot && disk->bs->tell() == 0 && disk->firstByte != -1) {
        *dt = (uint8_t)disk->firstByte;
        disk->firstByte = -1;
        disk->bs->next();
        return 0;
    }

    if (disk->bs->getByte(*dt) != 0) *dt = 0xff;
    return 0;
}
