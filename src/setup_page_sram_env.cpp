// What the SRAM card's Settings rows (setup_page_sram.hpp) ask the card:
// how long the built-in images are and what the running card holds in RAM.
// The unicard host harness sets sr_sim_ram_held and has its own (small)
// images in stubs/embedded_mzf.hpp.
#include "setup_page_sram.hpp"

#include <string.h>
#include <embedded_mzf.hpp>     // by the include path, not this directory: the harness has its own

#ifndef UNICARD_HOST_SIM
#include "mz_devices.hpp"
#include "sramdisk.hpp"
#endif

namespace srpage {

// As SRamDisk::setDriveContent tells them apart: the exact names
uint32_t sr_image_bytes(const char* image) {
    if (!strcmp(image, "@menu")) return sizeof(mzf_menu);
    if (!strcmp(image, "@explorer")) return sizeof(mzf_explorer);
    return 0;
}

#ifdef UNICARD_HOST_SIM
uint32_t sr_sim_ram_held = 0;          // the test's card

uint32_t sr_ram_held(const char*) { return sr_sim_ram_held; }
#else
uint32_t sr_ram_held(const char* sec) {
    MZDevice* dev = MZDeviceManager::findRunning(sec);
    return dev ? static_cast<SRamDisk*>(dev)->heapHeld() : 0;
}
#endif

}  // namespace srpage
