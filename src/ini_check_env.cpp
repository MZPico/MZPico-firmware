// What ini_check.cpp needs to know about this build: board, heap and the
// sizes of the device classes. The static_asserts tie the checker's own
// port table to the device headers - a device that gains a port fails the
// build here instead of making INICHECK lie.
#include "ini_check.hpp"

#include "common.hpp"
#include "embedded_mzf.hpp"
#include "file_source.hpp"
#include "sramdisk.hpp"
#include "fdc.hpp"
#include "qd.hpp"
#include "ramdisk.hpp"
#include "pico_rd.hpp"
#include "unicard.hpp"
#include "sn76489.hpp"
#ifdef BOARD_DELUXE
#include "ctc.hpp"
#include "mem_snoop.hpp"
#endif

extern "C" {
extern char end;            // heap start (linker script)
extern char __StackLimit;   // _sbrk's limit (heap_diag.c)
}

static_assert(SRAM_DEFAULT_BASE_PORT == 0xF8, "ini_check.cpp DEV[]: sramdisk");
static_assert(FDC_DEFAULT_BASE_PORT == 0xD8 && FDC_READ_PORTS == 4 && FDC_WRITE_PORTS == 8, "ini_check.cpp DEV[]: fdc");
static_assert(QD_DEFAULT_BASE_PORT == 0xF4 && QD_PORTS == 4, "ini_check.cpp DEV[]: qd");
static_assert(RAMDISK_DEFAULT_BASE_PORT == 0xE9, "ini_check.cpp DEV[]: ramdisk");
static_assert(PICO_RD_DEFAULT_BASE_PORT == 0x45 && PICO_RD_READ_PORT_COUNT == 5 && PICO_RD_WRITE_PORT_COUNT == 7,
              "ini_check.cpp DEV[]: pico_rd");
static_assert(UNICARD_DEFAULT_BASE_PORT == 0x50, "ini_check.cpp DEV[]: pico_mgr");
static_assert(SN76489_PORT == 0xF2, "ini_check.cpp DEV[]: psg");
#ifdef BOARD_DELUXE
static_assert(CTC_PORT_BASE == 0xD0, "ini_check.cpp DEV[]: ctc");
#endif
static_assert(MAX_DEVICES_PER_PORT == 2, "ini_check.cpp listen(): two listeners a port");
static_assert(sizeof(FDCDevice) < 65536 && sizeof(UnicardDevice) < 65536, "IniCheckEnv::obj_size is 16 bits");

void ini_check_env(IniCheckEnv& e) {
#ifdef BOARD_DELUXE
    e.deluxe = true;
    // mem_snoop_alloc: the two DMA rings, the first heap block
    e.heap_fixed = 2 * MEM_SNOOP_RING_WORDS * 4 + 8;
    e.obj_size[INIDEV_CTC] = sizeof(CTCDevice);
#endif
#ifdef USE_PICO_W
    e.wifi = true;
#endif
    e.heap_total = static_cast<uint32_t>(&__StackLimit - &end);
    e.obj_size[INIDEV_SRAMDISK] = sizeof(SRamDisk);
    e.obj_size[INIDEV_FDC] = sizeof(FDCDevice);
    e.obj_size[INIDEV_QD] = sizeof(QDDevice);
    e.obj_size[INIDEV_RAMDISK] = sizeof(RamDisk);
    e.obj_size[INIDEV_PICO_RD] = sizeof(PicoRD);
    e.obj_size[INIDEV_PICO_MGR] = sizeof(UnicardDevice);
    e.obj_size[INIDEV_PSG] = sizeof(SN76489Device);
    e.file_source_size = sizeof(FileSource);
    e.menu_size = sizeof(mzf_menu);
    e.explorer_size = sizeof(mzf_explorer);
}
