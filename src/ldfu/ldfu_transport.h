/*
 * LDFU - radio DFU transport for the SDK11 DFU core.
 * MIT License, see LICENSE.
 */
#ifndef LDFU_TRANSPORT_H
#define LDFU_TRANSPORT_H

#include <stdbool.h>
#include <stdint.h>
#include "ldfu_params.h"

// Chooses frequency and session token before ldfu_transport_update_start():
// the hand-over block left by the application (cleared here), otherwise the
// token record in flash when there is no valid application.
void     ldfu_params_take(void);

// True when the application left a valid hand-over block (`start ldfu ota`).
// Does not clear it.
bool     ldfu_params_present(void);

// 1.0.0rc.9+: takes the newest `start ldfu ota` request from flash (request
// slots, ldfu_params.h) into the hand-over block and marks every written slot
// taken. True when there was a valid request. Call before the SoftDevice is
// enabled (NVMC writes).
bool     ldfu_request_take(void);

// idle_ms: how long to wait for a START, 0 = LDFU_IDLE_TIMEOUT_MS
uint32_t ldfu_transport_update_start(uint32_t idle_ms);
uint32_t ldfu_transport_close(void);

// Polled from the bootloader main loop (wait_for_events).
void     ldfu_transport_task(void);

// True while the bootloader runs radio DFU (instead of USB DFU).
bool     is_radio_dfu(void);

// Writes the bootloader settings page (replaces erase + write in
// bootloader_settings_save). Keeps the token record while the settings do not
// mark a valid application, drops it once they do.
void     ldfu_settings_write(void const *settings);

// The token record that has to survive a save of these settings: true, copied to
// *rec. For the BLE path, which writes the page through the SoftDevice.
bool     ldfu_record_keep(void const *settings, ldfu_record_t *rec);

// An interrupted radio DFU left its token record.
bool     ldfu_record_present(void);

// Reloads every watchdog channel; for long flash operations.
void     ldfu_wdt_feed(void);

#endif
