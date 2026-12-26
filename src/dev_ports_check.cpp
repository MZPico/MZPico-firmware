// Ties the port table in dev_ports.cpp to the device headers: a device that
// moves or gains a port fails the build here instead of making the Settings
// Devices page and the ini check (INICHECK) lie. Nothing but static_asserts (firmware build only).
#include "dev_ports.hpp"

#include "sramdisk.hpp"
#include "fdc.hpp"
#include "qd.hpp"
#include "ramdisk.hpp"
#include "pico_rd.hpp"
#include "unicard.hpp"
#include "sn76489.hpp"
#ifdef BOARD_DELUXE
#include "ctc.hpp"
#endif

static_assert(SRAM_DEFAULT_BASE_PORT == 0xF8, "dev_ports.cpp DEV[]: sramdisk");
static_assert(FDC_DEFAULT_BASE_PORT == 0xD8 && FDC_READ_PORTS == 4 && FDC_WRITE_PORTS == 8, "dev_ports.cpp DEV[]: fdc");
static_assert(QD_DEFAULT_BASE_PORT == 0xF4 && QD_PORTS == 4, "dev_ports.cpp DEV[]: qd");
static_assert(RAMDISK_DEFAULT_BASE_PORT == 0xE9, "dev_ports.cpp DEV[]: ramdisk");
static_assert(PICO_RD_DEFAULT_BASE_PORT == 0x45 && PICO_RD_READ_PORT_COUNT == 5 && PICO_RD_WRITE_PORT_COUNT == 7,
              "dev_ports.cpp DEV[]: pico_rd");
static_assert(UNICARD_DEFAULT_BASE_PORT == 0x50, "dev_ports.cpp DEV[]: pico_mgr");
static_assert(SN76489_PORT == 0xF2, "dev_ports.cpp DEV[]: psg");
#ifdef BOARD_DELUXE
static_assert(CTC_PORT_BASE == 0xD0, "dev_ports.cpp DEV[]: ctc");
#endif
static_assert(MAX_DEVICES_PER_PORT == 2, "setup_form.cpp clash(), ini_check.cpp listen(): two listeners a port");
