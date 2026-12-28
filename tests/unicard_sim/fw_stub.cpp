// The firmware update (page "Update") without the hardware: what was armed, and
// where the file lies on a card that has no FAT here (tests/fw_update has one)
#include "fw_lba.hpp"
#include "fw_update.hpp"
fwup_job* g_fw_armed = nullptr;
const char* g_fw_result = "";
bool g_fw_ready = true;
bool fw_update_arm(fwup_job* j) { g_fw_armed = g_fw_ready ? j : nullptr; return g_fw_ready; }
void fw_update_disarm(void) { g_fw_armed = nullptr; }
const char* fw_update_result(void) { return g_fw_result; }
uint32_t g_fw_ms = 0;
uint32_t fw_update_ms(void) { return g_fw_ms += 5; }
uint32_t g_rx_ms = 0;
uint32_t rx_ms(void) { return g_rx_ms; }
uint32_t rx_random(void) { return 90042; }
uint32_t lba_chunk(FIL&, uint32_t max) { return max; }
uint32_t lba_of(FIL&, uint32_t block) { return 5000 + block; }
