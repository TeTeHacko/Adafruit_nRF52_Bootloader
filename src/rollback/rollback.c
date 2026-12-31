// Return to the previous application after a failed self-update (APP_ROLLBACK).
// The decisions and the copying are in FwRollback.h, shared with the application and
// tested there on a simulated flash (TeTeHacko/MeshCore, test/test_fwrollback). This is
// what they need from the hardware.
//
// FwRollback.h and FwExtFlash.h are byte-identical copies from src/helpers of that
// repository: change them there. A new record layout needs a new FWR_LAYOUT.

#include "nrf.h"
#include "nrfx_nvmc.h"
#include "boards.h"
#include "bootloader.h"

#include "tinycrypt/constants.h"
#include "tinycrypt/sha256.h"

#include "FwExtFlash.h"
#include "rollback.h"

#ifndef APP_WRITES_SETTINGS
#error "APP_ROLLBACK needs APP_WRITES_SETTINGS: the application records its update in the settings page"
#endif
#ifndef NRF52840_XXAA
#error "APP_ROLLBACK: addresses and pins are those of the nRF52840 boards with a P25Q16H on P0.20-P0.25"
#endif

// Read by the application at FWR_CAPS_ADDR.
__attribute__((used, section(".bootloaderCaps"))) const fwr_caps bootloader_caps = {
  .magic = FWR_CAPS_MAGIC,
  .api   = FWR_CAPS_API,
  .caps  = FWR_CAP_ROLLBACK | FWR_CAP_BLE_DFU
#ifdef SIGNED_FW
           | FWR_CAP_LOCKED
#endif
#ifdef LDFU
           | FWR_CAP_LDFU
#endif
  ,
  .reserved = 0xFFFFFFFFUL,
};

static struct tc_sha256_state_struct _sha;
static uint8_t _page[FWR_PAGE] __attribute__((aligned(4)));

const uint8_t* fwr_int(uint32_t addr) {
  return (const uint8_t*) addr;
}

void fwr_int_erase(uint32_t addr) {
  nrfx_nvmc_page_erase(addr);
}

void fwr_int_write(uint32_t addr, const uint8_t* src, uint32_t len) {
  nrfx_nvmc_words_write(addr, (const uint32_t*) (const void*) src, len / 4);
}

// A watchdog of the previous application survives a soft reset.
void fwr_feed(void) {
  if (NRF_WDT->RUNSTATUS) {
    for (uint8_t i = 0; i < 8; i++) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
  }
}

void fwr_sha_begin(void) {
  tc_sha256_init(&_sha);
}

void fwr_sha_update(const uint8_t* p, uint32_t len) {
  tc_sha256_update(&_sha, p, len);
}

void fwr_sha_end(uint8_t out[32]) {
  tc_sha256_final(out, &_sha);
}

void rollback_restore_if_due(void) {
  const uint8_t* settings = fwr_int(FWR_SETTINGS);
  if (!fwr_open(settings)) return; // spares every other start the CRC over the application
  if (fwr_decide(settings, bootloader_app_is_valid()) != FWR_RESTORE) return;

  led_state(STATE_WRITING_STARTED);
  fwr_restore(_page, NRF_POWER->RESETREAS);
  led_state(STATE_WRITING_FINISHED);
}

void rollback_before_app(void) {
  switch (fwr_decide(fwr_int(FWR_SETTINGS), true)) {
    case FWR_RESTORE:
      // skipped for a DFU session that changed nothing: now it is due
      NVIC_SystemReset();
      break;

    case FWR_TRIAL:
      // The updated application's own watchdog may still run, and a running one cannot be
      // changed. Let it bite: that reset stops it, and the next start comes here without.
      if (NRF_WDT->RUNSTATUS && (NRF_WDT->CRV != FWR_WDT_CRV || NRF_WDT->RREN != FWR_WDT_RREN)) {
        while (1) {}
      }

      fwr_mark(offsetof(fwr_record, started), 0);
      NRF_POWER->RESETREAS = 0xFFFFFFFFUL; // what ends the trial must not mix with what led here

      if (!NRF_WDT->RUNSTATUS) {
        NRF_WDT->CONFIG = WDT_CONFIG_SLEEP_Run << WDT_CONFIG_SLEEP_Pos;
        NRF_WDT->CRV = FWR_WDT_CRV;
        NRF_WDT->RREN = FWR_WDT_RREN;
        NRF_WDT->TASKS_START = 1;
      }
      fwr_feed();
      break;

    default:
      break;
  }
}
