// The hardware side of the firmware update: see fw_update.hpp and
// fw_install.h. What runs once the flash is being erased is marked FWUP_RAM:
// it may use registers, RAM and the boot ROM, nothing else - the SDK's flash
// functions are in RAM too, its other ones mostly are not.
#include "fw_update.hpp"
#include "common.hpp"
#include "device.hpp"
#include "hw_config.h"
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/dma.h"
#include "hardware/flash.h"
#include "hardware/structs/psm.h"
#include "hardware/structs/spi.h"
#include "hardware/structs/timer.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"

#define FWUP_RAM RAM_FUNC __attribute__((optimize("no-tree-loop-distribute-patterns", "no-jump-tables")))

// card_info.cpp has 1 and 2; cleared at power-on, kept over a restart
#define UPDATE_RESULT watchdog_hw->scratch[3]
static const uint32_t RESULT_MAGIC = 0x46575500;     // "FWU", the result

static fwup_job* armed = nullptr;
static spi_hw_t* sd_spi;
static uint32_t sd_scale;                            // block number -> command argument

bool fw_update_arm(fwup_job* job) {
    armed = nullptr;
    sd_card_t* sd = sd_get_by_num(0);
    if (!job || !sd || sd->type != SD_IF_SPI || sd->state.card_type == SDCARD_NONE) return false;
    sd_spi = spi_get_hw(sd->spi_if_p->spi->hw_inst);
    sd_scale = sd->state.card_type == SDCARD_V2HC ? 1 : 512;
    armed = job;
    return true;
}

void fw_update_disarm(void) { armed = nullptr; }
void fw_update_forget(void) { UPDATE_RESULT = 0; }

const char* fw_update_result(void) {
    const uint32_t v = UPDATE_RESULT;
    if ((v & 0xFFFFFF00) != RESULT_MAGIC) return "";
    switch (v & 0xFF) {
    case FWUP_DONE:    return "installed";
    case FWUP_BUSY:    return "not done: card busy";
    case FWUP_READ:    return "not done: SD error";
    case FWUP_CHANGED: return "not done: file";
    default:           return "";
    }
}

// ---- the SD card, by hand: SPI mode, set up by the driver, always selected ----

FWUP_RAM static uint8_t sd_byte(uint8_t out) {
    while (!(sd_spi->sr & SPI_SSPSR_TNF_BITS)) {}
    sd_spi->dr = out;
    while (!(sd_spi->sr & SPI_SSPSR_RNE_BITS)) {}
    return (uint8_t)sd_spi->dr;
}

// Clocks until the card sends a byte that is not (or, eq: is) v
FWUP_RAM static bool sd_wait(uint8_t v, bool eq, uint32_t us, uint8_t* got) {
    const uint32_t t0 = timer_hw->timerawl;
    do {
        *got = sd_byte(0xFF);
        if ((*got == v) == eq) return true;
    } while (timer_hw->timerawl - t0 < us);
    return false;
}

FWUP_RAM static bool sd_try(uint32_t arg, uint8_t* b) {
    uint8_t c[5], r = 0, crc = 0;
    if (!sd_wait(0xFF, true, 500000, &r)) return false;          // busy
    c[0] = 0x40 | 17;                                            // READ_SINGLE_BLOCK
    c[1] = (uint8_t)(arg >> 24); c[2] = (uint8_t)(arg >> 16); c[3] = (uint8_t)(arg >> 8); c[4] = (uint8_t)arg;
    for (int i = 0; i < 5; i++) {
        for (int k = 7; k >= 0; k--) {
            const uint8_t in = (uint8_t)(((c[i] >> k) ^ (crc >> 6)) & 1);
            crc = (uint8_t)((crc << 1) & 0x7F);
            if (in) crc ^= 0x09;
        }
        sd_byte(c[i]);
    }
    sd_byte((uint8_t)(crc << 1 | 1));
    for (int i = 0; i < 16; i++) {
        r = sd_byte(0xFF);
        if (!(r & 0x80)) break;
    }
    if (r != 0) return false;
    if (!sd_wait(0xFF, false, 500000, &r) || r != 0xFE) return false;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 514; i++) {
        const uint8_t v = sd_byte(0xFF);
        if (i < 512) b[i] = v;
        // CRC-16/XMODEM; over the data and its checksum it comes out as 0
        sum = ((sum >> 8) | (sum << 8)) & 0xFFFF;
        sum ^= v;
        sum ^= (sum & 0xFF) >> 4;
        sum ^= (sum << 12) & 0xFFFF;
        sum ^= (sum & 0xFF) << 5;
    }
    return sum == 0;
}

extern "C" FWUP_RAM bool fwup_hw_read(uint32_t lba, uint8_t* b) {
    for (int tries = 0; tries < 10; tries++) {
        if (sd_try(lba * sd_scale, b)) return true;
        for (int i = 0; i < 600; i++) sd_byte(0xFF);             // the rest of a block that was cut short
        const uint32_t t0 = timer_hw->timerawl;
        while (timer_hw->timerawl - t0 < 20000) {}
    }
    return false;
}

extern "C" FWUP_RAM void fwup_hw_erase(uint32_t off, uint32_t len) { flash_range_erase(off, len); }
extern "C" FWUP_RAM void fwup_hw_program(uint32_t off, const uint8_t* p, uint32_t len) { flash_range_program(off, p, len); }
extern "C" FWUP_RAM const uint8_t* fwup_hw_flash(void) { return (const uint8_t*)XIP_BASE; }

// No way back: the caller's code may be gone when the installer is done
FWUP_RAM static void __attribute__((noreturn)) install_and_reboot(fwup_job* j) {
    // nothing may cut it short: the installation takes longer than a watchdog
    hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
    // sound and the memory snoop: no DMA from here on. The channels first lose
    // their enable bit, or an aborted one starts the one it is chained to
    for (uint32_t i = 0; i < NUM_DMA_CHANNELS; i++) hw_clear_bits(&dma_hw->ch[i].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
    dma_hw->abort = (1u << NUM_DMA_CHANNELS) - 1;
    while (dma_hw->abort) {}
    while (sd_spi->sr & SPI_SSPSR_BSY_BITS) {}
    while (sd_spi->sr & SPI_SSPSR_RNE_BITS) (void)sd_spi->dr;

    UPDATE_RESULT = RESULT_MAGIC | (uint32_t)fwup_install(j);

    // watchdog_reboot(0, 0, 0), which is in flash
    hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
    watchdog_hw->scratch[4] = 0;
    psm_hw->wdsel = PSM_WDSEL_BITS & ~(PSM_WDSEL_ROSC_BITS | PSM_WDSEL_XOSC_BITS);
    watchdog_hw->ctrl = WATCHDOG_CTRL_TRIGGER_BITS;
    for (;;) {}
}

void fw_update_run(void) {
    fwup_job* const j = armed;
    armed = nullptr;
    if (!j) return;
    // core 0 waits in RAM with its interrupts off until the reboot
    if (!multicore_lockout_start_timeout_us(2000000)) {
        UPDATE_RESULT = RESULT_MAGIC | FWUP_BUSY;
        return;
    }
    // RESET was pressed meanwhile: core 0 was in the escape hatch, with its
    // watchdog running (device.cpp reset_handler). A plain reboot then
    if (shutting_down) {
        UPDATE_RESULT = RESULT_MAGIC | FWUP_BUSY;
        return;
    }
    (void)save_and_disable_interrupts();
    install_and_reboot(j);
}

uint32_t fw_update_ms(void) { return to_ms_since_boot(get_absolute_time()); }
