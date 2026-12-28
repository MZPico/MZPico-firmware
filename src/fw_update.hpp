#pragma once
// Installing a checked firmware file (issue #62), started by Setup's page
// "Update": arm() keeps the job, the RESTART command that follows ends in
// card_restart_now(), and that calls run() in place of the plain restart. So
// listen_loop knows nothing of it.
#include "fw_install.h"

// false: the SD card is not ready for it
bool fw_update_arm(fwup_job* job);
void fw_update_disarm(void);
// Core 1, everything flushed, the Z80 not touching the card. Returns only if
// nothing was armed or core 0 did not stop; else the card reboots - into the
// new firmware, into the old one if nothing was changed, or into USB mode
void fw_update_run(void);
// How the last one ended, for Setup's Card page; "" = none since power-on or
// since a later restart
const char* fw_update_result(void);
void fw_update_forget(void);               // a plain restart
uint32_t fw_update_ms(void);               // a clock, for the download (fw_fetch.cpp)
