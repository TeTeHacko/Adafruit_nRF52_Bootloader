// Host test of src/rollback/rollback.c: the trial start and its watchdog. The rest
// (record, restore, power cuts) is tested in TeTeHacko/MeshCore, test/test_fwrollback.
//   make -C test/rollback
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "nrf.h"
#include "../../src/rollback/FwRollback.h"
#include "../../src/rollback/rollback.h"

wdt_t wdt;
gpio_t p0;
power_t power;
static bool app_valid = true;
static sigjmp_buf out;
enum { RETURNED, RESET, SPINS };

void NVIC_SystemReset(void) { siglongjmp(out, RESET); }
static void on_alarm(int s) { (void) s; siglongjmp(out, SPINS); }
void led_state(uint32_t s) { (void) s; }
bool bootloader_app_is_valid(void) { return app_valid; }
void nrfx_nvmc_page_erase(uint32_t a) { memset((void*) (uintptr_t) a, 0xFF, 4096); }
void nrfx_nvmc_words_write(uint32_t a, void const* s, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) ((uint32_t*) (uintptr_t) a)[i] &= ((uint32_t const*) s)[i];
}

static fwr_record* rec(void) { return (fwr_record*) (uintptr_t) (FWR_SETTINGS + FWR_RECORD_OFF); }

static int run(void (*f)(void)) {
  int r = sigsetjmp(out, 1);
  if (r) return r;
  ualarm(50000, 0);
  f();
  ualarm(0, 0);
  return RETURNED;
}

static void setup(bool with_record) {
  uint8_t* s = (uint8_t*) (uintptr_t) FWR_SETTINGS;
  uint8_t sha[32] = {1};
  memset(s, 0xFF, 4096);
  s[0] = 1;
  s[1] = 0;
  if (with_record) fwr_fill(s, 8192, 0x1234, sha, sha, "v2");
  memset(&wdt, 0, sizeof(wdt));
  power.RESETREAS = 4;
  app_valid = true;
}

#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

int main(void) {
  CHECK(mmap((void*) 0x27000, 0x100000 - 0x27000, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == (void*) 0x27000);
  signal(SIGALRM, on_alarm);

  // no record: nothing happens, no watchdog
  setup(false);
  CHECK(run(rollback_before_app) == RETURNED && run(rollback_restore_if_due) == RETURNED);
  CHECK(wdt.TASKS_START == 0 && power.RESETREAS == 4);

  // first start of a new image: noted, 180 s, channels 0 and 7
  setup(true);
  CHECK(run(rollback_restore_if_due) == RETURNED && rec()->started == FWR_UNSET);
  CHECK(run(rollback_before_app) == RETURNED);
  CHECK(rec()->started == 0 && rec()->result == FWR_UNSET);
  CHECK(wdt.TASKS_START == 1 && wdt.CRV == 180 * 32768 - 1 && wdt.RREN == 0x81 && wdt.CONFIG == 1);
  CHECK(power.RESETREAS == 0xFFFFFFFF);

  // the application's own 30 s watchdog still runs: wait for it, start nothing, note nothing
  setup(true);
  wdt.RUNSTATUS = 1;
  wdt.CRV = 30 * 32768;
  wdt.RREN = 1;
  CHECK(run(rollback_before_app) == SPINS);
  CHECK(rec()->started == FWR_UNSET && wdt.TASKS_START == 0 && wdt.RR[0] == 0);

  // the one of an earlier trial runs: it will do, from a full 180 s
  setup(true);
  wdt.RUNSTATUS = 1;
  wdt.CRV = FWR_WDT_CRV;
  wdt.RREN = FWR_WDT_RREN;
  CHECK(run(rollback_before_app) == RETURNED);
  CHECK(rec()->started == 0 && wdt.TASKS_START == 0 && wdt.RR[0] && wdt.RR[7]);

  // started, never confirmed, and the restore was skipped for a DFU session: reset
  setup(true);
  rec()->started = 0;
  CHECK(run(rollback_before_app) == RESET);

  // the chip does not answer: noted, the new image goes on, the next start is a plain one
  CHECK(run(rollback_restore_if_due) == RETURNED);
  CHECK(rec()->result == FWR_NO_BACKUP && rec()->reason == 4);
  CHECK(run(rollback_before_app) == RETURNED && wdt.TASKS_START == 0);

  // confirmed
  setup(true);
  rec()->started = rec()->confirmed = 0;
  CHECK(run(rollback_restore_if_due) == RETURNED && run(rollback_before_app) == RETURNED);
  CHECK(rec()->result == FWR_UNSET && wdt.TASKS_START == 0);

  puts("rollback: OK");
  return 0;
}
