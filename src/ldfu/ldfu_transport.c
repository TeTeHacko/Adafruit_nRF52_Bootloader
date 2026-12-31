/*
 * LDFU - radio DFU transport for the SDK11 DFU core.
 * MIT License, see LICENSE.
 *
 * Repeater side of the LDFU protocol, version 2 (repository LDFU, docs/PROTOCOL.md):
 * beacons with a nonce, START proven with HMAC-SHA256(token, nonce, ...) and
 * carrying the SHA-256 of the image (1.1.0+), windowed DATA with a cumulative
 * acknowledgement (base + bitmap of buffered chunks), erase reported as
 * BUSY_ERASE, SHA-256 of the whole image before activation, resume of a
 * suspended session within one bootloader run, token record in flash,
 * `start ldfu ota` request in flash (1.0.0rc.9+).
 *
 * From the LDFU bootloader 1.1.0 (https://github.com/mesh-cz/ldfu-bootloader,
 * src/ldfu/ldfu_transport.c, Copyright (c) 2026 MeshCore CZ). Changed for a
 * bootloader that has BLE and USB DFU, too:
 * - START mode 0x02 (update of the bootloader itself) is left out and not
 *   offered in the beacons: this one is updated over BLE or USB;
 * - a build with SIGNED_FW takes the signed init packet, and only that;
 * - the settings page keeps the record of the application rollback;
 * - without a START the session ends after the window its caller gives it;
 * - SHA-256 is tinycrypt's, which the rest of the bootloader uses.
 *
 * Frame header (8 bytes, little endian): type, session, target u32, seq u16.
 */
#include "ldfu_transport.h"
#include "ldfu_config.h"
#include "ldfu_params.h"
#include "ldfu_radio.h"
#include "ldfu_radio_port.h"
#include "ldfu_sha256.h"

#include <stddef.h>
#include <string.h>
#include "boards.h"
#include "app_timer.h"
#include "dfu.h"
#include "dfu_types.h"
#include "dfu_init.h"
#include "bootloader.h"
#include "bootloader_types.h"
#include "flash_nrf5x.h"
#include "nrf_error.h"
#include "nrf_wdt.h"
#include "nrfx_nvmc.h"

enum
{
  LDFU_BEACON      = 0x01,
  LDFU_START       = 0x10,
  LDFU_DATA        = 0x12,
  LDFU_DATA_ACKREQ = 0x13,
  LDFU_FINISH      = 0x14,
  LDFU_ABORT       = 0x15,
  LDFU_POLL        = 0x16,
  LDFU_ACK         = 0x20,
};

enum
{
  ST_OK = 0, ST_BUSY_ERASE, ST_BAD_TOKEN, ST_BAD_STATE, ST_BAD_PARAM, ST_TOO_LARGE,
  ST_DFU_ERROR, ST_INCOMPLETE, ST_BAD_CRC, ST_INVALID_IMAGE,
};

enum
{
  S_IDLE,        // no session: beacon
  S_ERASING,     // START accepted, the erase follows the BUSY_ERASE answer
  S_ACTIVE,      // receiving chunks
  S_SUSPENDED,   // updater silent for LDFU_SESSION_TIMEOUT_MS: beacon, resumable
  S_FAILED,      // DFU core error: answer s_fail_status until ABORT, START or timeout
};

#define BEACON_LEN  31u    // v2: the nonce at 23
#define ACK_LEN     24u    // v2: the nonce at 16
#define START_FIXED 44u    // START v2 up to the init packet
#define RECORD      ((ldfu_record_t const *)(BOOTLOADER_SETTINGS_ADDRESS + LDFU_RECORD_OFFSET))

// Beacon flags (byte 7)
#define BF_TOKEN       0x01u
#define BF_APP_VALID   0x02u
#define BF_SUSPENDED   0x04u
// 0x08 and 0x10 offer START mode 0x02 (bootloader update), which this one has not

// Entry parameters
static bool     s_radio_dfu;
static uint32_t s_idle_ms = LDFU_IDLE_TIMEOUT_MS;
static bool     s_token_required;
static uint8_t  s_token[LDFU_TOKEN_LEN];
static uint32_t s_freq_hz = LDFU_DEFAULT_FREQ_HZ;
static uint32_t s_target_id;
static bool     s_app_valid;

// Session
static uint8_t  s_state;
static uint8_t  s_fail_status;
static uint8_t  s_session_id;
static uint8_t  s_nonce[LDFU_NONCE_LEN];        // beaconed; a START must be proven with it
static uint8_t  s_start_nonce[LDFU_NONCE_LEN];  // the nonce that opened the current session
static uint8_t  s_sha[LDFU_SHA256_LEN];          // SHA-256 of the image (START)
static uint32_t s_size;
static uint32_t s_crc;
static uint32_t s_chunks;
static uint32_t s_base;      // chunks stored in order
static uint32_t s_bitmap;    // bit i: chunk s_base + 1 + i is buffered
static uint32_t s_init[LDFU_INIT_MAX / 4];
static uint8_t  s_init_len;

static uint32_t s_slots[LDFU_WINDOW][LDFU_CHUNK_LEN / 4];
static uint32_t s_frame_w[(LDFU_MAX_FRAME + 3) / 4];   // word aligned: the chunk at offset 8 goes to the DFU core as is
#define s_frame ((uint8_t *) s_frame_w)

static uint32_t s_last_rx;
static uint32_t s_next_beacon;
static int8_t   s_last_rssi;
static uint16_t s_beacon_seq;
static uint32_t s_rng;

// Own millisecond time base. A running app_timer also keeps RTC1 active
// (APP_TIMER_KEEPS_RTC_ACTIVE is 0 in sdk_config.h).
#define TICK_MS 50u
APP_TIMER_DEF(s_tick_timer);
static volatile uint32_t s_ms;

static void tick_handler(void *ctx)
{
  (void) ctx;
  s_ms += TICK_MS;
}

// The tick goes through the scheduler queue (SCHED_QUEUE_SIZE 30), which
// nobody empties while the main loop is blocked. Before a long blocking step
// (the erase, the CRC32 of the image) the tick stops, or the queue overflows
// after about 1.5 s and APP_ERROR_CHECK resets the chip. s_ms stands still
// meanwhile, which only delays the timeouts.
static void tick_pause(void)
{
  app_timer_stop(s_tick_timer);
}

static void tick_resume(void)
{
  app_timer_start(s_tick_timer, APP_TIMER_TICKS(TICK_MS), NULL);
}

static uint32_t since(uint32_t t)
{
  return s_ms - t;
}

static uint32_t rd32(uint8_t const *p)
{
  return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t) v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void wr16(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t) v; p[1] = (uint8_t)(v >> 8);
}

// A fresh nonce from the hardware RNG: a START recorded from the air is
// never valid again, also not after a reset.
static void new_nonce(void)
{
  ldfu_port_random(s_nonce, LDFU_NONCE_LEN);
}

static uint32_t rnd(void)
{
  s_rng ^= s_rng << 13;
  s_rng ^= s_rng >> 17;
  s_rng ^= s_rng << 5;
  return s_rng;
}

void ldfu_wdt_feed(void)
{
  if (nrf_wdt_started(NRF_WDT))
  {
    for (uint8_t i = 0; i < 8; i++) nrf_wdt_reload_request_set(NRF_WDT, i);
  }
}

// CRC32 (IEEE 802.3), bitwise: small code, about 0.5 s for 800 KB.
static uint32_t crc32(void const *data, uint32_t len)
{
  uint8_t const *p = data;
  uint32_t crc = 0xFFFFFFFFu;
  while (len--)
  {
    crc ^= *p++;
    for (uint8_t b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    if (((uint32_t) p & 0xFFFu) == 0) ldfu_wdt_feed();
  }
  return ~crc;
}

bool is_radio_dfu(void)
{
  return s_radio_dfu;
}

//--------------------------------------------------------------------+
// Token record in the bootloader settings page (specification 7.2)
//--------------------------------------------------------------------+
static bool record_get(ldfu_record_t *out)
{
  ldfu_record_t const *r = RECORD;
  if (r->magic != LDFU_RECORD_MAGIC || r->crc != crc32(r, offsetof(ldfu_record_t, crc))) return false;
  *out = *r;
  return true;
}

// Drops everything else in the page. The record of the application rollback
// (0x400) belongs to the application that a DFU is about to replace.
static void settings_page_write(void const *settings, ldfu_record_t const *rec)
{
  nrfx_nvmc_page_erase(BOOTLOADER_SETTINGS_ADDRESS);
  nrfx_nvmc_words_write(BOOTLOADER_SETTINGS_ADDRESS, settings, sizeof(bootloader_settings_t) / 4);
  if (rec) nrfx_nvmc_words_write(BOOTLOADER_SETTINGS_ADDRESS + LDFU_RECORD_OFFSET, rec, sizeof(*rec) / 4);
}

bool ldfu_record_keep(void const *settings, ldfu_record_t *rec)
{
  return ((bootloader_settings_t const *) settings)->bank_0 != BANK_VALID_APP && record_get(rec);
}

bool ldfu_record_present(void)
{
  ldfu_record_t rec;
  return record_get(&rec);
}

void ldfu_settings_write(void const *settings)
{
  ldfu_record_t rec;
  settings_page_write(settings, ldfu_record_keep(settings, &rec) ? &rec : NULL);
}

// Writes the page again as it is (settings, rollback record, token record),
// without the request slots. The first word (bank_0 and its CRC) goes last: a
// page cut half way is one without a valid application, never a wrong one.
static void settings_page_compact(void)
{
  uint32_t *const page = (uint32_t *) s_slots;   // no session yet: the chunk buffers are free
  _Static_assert(sizeof(s_slots) >= LDFU_REQUEST_OFFSET, "the page is rebuilt in the chunk buffers");
  memcpy(page, (void const *) BOOTLOADER_SETTINGS_ADDRESS, LDFU_REQUEST_OFFSET);
  nrfx_nvmc_page_erase(BOOTLOADER_SETTINGS_ADDRESS);
  nrfx_nvmc_words_write(BOOTLOADER_SETTINGS_ADDRESS + 4, page + 1, LDFU_REQUEST_OFFSET / 4 - 1);
  nrfx_nvmc_word_write(BOOTLOADER_SETTINGS_ADDRESS, page[0]);
}

static void record_store(void)
{
  ldfu_record_t rec = { .magic = LDFU_RECORD_MAGIC, .freq_hz = s_freq_hz, .image_crc = s_crc };
  memcpy(rec.token, s_token, LDFU_TOKEN_LEN);
  rec.crc = crc32(&rec, offsetof(ldfu_record_t, crc));

  ldfu_record_t cur;
  if (record_get(&cur) && memcmp(&cur, &rec, sizeof(rec)) == 0) return;

  // RAM copy of the settings: the page is erased before they are written back.
  __attribute__((aligned(4))) static bootloader_settings_t current;
  memcpy(&current, (void const *) BOOTLOADER_SETTINGS_ADDRESS, sizeof(current));
  settings_page_write(&current, &rec);
}

bool ldfu_params_present(void)
{
  ldfu_params_t const *p = (ldfu_params_t const *) LDFU_PARAMS_ADDR;
  return p->magic == LDFU_PARAMS_MAGIC && p->check == ldfu_params_check(p);
}

static bool slot_free(uint32_t const *w)
{
  for (uint32_t i = 0; i < LDFU_REQUEST_SLOT / 4; i++)
    if (w[i] != 0xFFFFFFFFu) return false;
  return true;
}

bool ldfu_request_take(void)
{
  bool found = false;
  bool any_free = false;
  ldfu_request_t req;

  for (uint32_t i = 0; i < LDFU_REQUEST_SLOTS; i++)
  {
    uint32_t const addr = BOOTLOADER_SETTINGS_ADDRESS + LDFU_REQUEST_OFFSET + i * LDFU_REQUEST_SLOT;
    ldfu_request_t const *r = (ldfu_request_t const *) addr;

    if (slot_free((uint32_t const *) addr))
    {
      any_free = true;
      continue;
    }
    if (r->magic == LDFU_REQUEST_MAGIC && r->crc == crc32(r, offsetof(ldfu_request_t, crc)))
    {
      req = *r;      // the newest valid request wins
      found = true;
    }
    // Taken: magic 0 (its second write; a slot whose magic is still 0xFFFFFFFF
    // is a torn write without magic, never valid)
    if (r->magic != 0 && r->magic != 0xFFFFFFFFu) nrfx_nvmc_word_write(addr, 0);
  }
  while (!nrfx_nvmc_write_done_check()) { }

  // No free slot left for the next request: rewrite the page without them.
  if (!any_free) settings_page_compact();

  if (found)
  {
    ldfu_params_t *p = (ldfu_params_t *) LDFU_PARAMS_ADDR;
    p->magic = LDFU_PARAMS_MAGIC;
    p->freq_hz = req.freq_hz;
    memcpy(p->token, req.token, LDFU_TOKEN_LEN);
    p->check = ldfu_params_check(p);
  }
  return found;
}

void ldfu_params_take(void)
{
  ldfu_params_t *p = (ldfu_params_t *) LDFU_PARAMS_ADDR;
  ldfu_record_t rec;

  if (ldfu_params_present())
  {
    // `start ldfu ota [freq]` from the application
    if (ldfu_radio_freq_valid(p->freq_hz)) s_freq_hz = p->freq_hz;
    memcpy(s_token, p->token, LDFU_TOKEN_LEN);
    s_token_required = true;
  }
  else if (!bootloader_app_is_valid() && record_get(&rec))
  {
    // An update was interrupted (reset, power loss): same token, same frequency.
    if (ldfu_radio_freq_valid(rec.freq_hz)) s_freq_hz = rec.freq_hz;
    memcpy(s_token, rec.token, LDFU_TOKEN_LEN);
    s_token_required = true;
  }
  memset(p, 0, sizeof(*p));
}

//--------------------------------------------------------------------+
// Frames
//--------------------------------------------------------------------+
static void send_frame(uint8_t type, uint16_t seq, uint8_t const *payload, uint8_t len)
{
  uint8_t f[LDFU_HDR_LEN + BEACON_LEN];
  f[0] = type;
  f[1] = (type == LDFU_BEACON) ? 0 : s_session_id;
  wr32(&f[2], s_target_id);
  wr16(&f[6], seq);
  memcpy(&f[LDFU_HDR_LEN], payload, len);
  ldfu_radio_send(f, LDFU_HDR_LEN + len, 100);
  ldfu_radio_rx_start();
}

static void send_ack(uint8_t status, uint16_t seq, int8_t rssi, uint32_t hold_ms)
{
  uint8_t p[ACK_LEN];
  p[0] = status;
  p[1] = s_session_id;
  wr16(&p[2], s_base);
  wr32(&p[4], s_bitmap);
  wr32(&p[8], hold_ms);
  p[12] = (uint8_t) rssi;
  p[13] = 0;
  wr16(&p[14], seq);
  memcpy(&p[16], s_nonce, LDFU_NONCE_LEN);   // the next START is proven with it
  ldfu_port_delay_ms(LDFU_TURNAROUND_MS);
  send_frame(LDFU_ACK, seq, p, sizeof(p));
}

static void send_beacon(void)
{
  bool const suspended = (s_state == S_SUSPENDED);
  uint8_t p[BEACON_LEN];
  memset(p, 0, sizeof(p));
  p[0] = LDFU_PROTOCOL_VERSION;
  wr16(&p[1], LDFU_BOARD_ID);
  wr32(&p[3], MK_BOOTLOADER_VERSION);
  p[7] = (s_token_required ? BF_TOKEN : 0) | (s_app_valid ? BF_APP_VALID : 0) | (suspended ? BF_SUSPENDED : 0);
  p[8] = LDFU_CHUNK_LEN;
  p[9] = LDFU_WINDOW;
  if (suspended)
  {
    wr32(&p[10], s_crc);
    wr32(&p[14], s_size);
    wr16(&p[18], s_base);
  }
  p[22] = (uint8_t) s_last_rssi;
  memcpy(&p[23], s_nonce, LDFU_NONCE_LEN);
  send_frame(LDFU_BEACON, s_beacon_seq++, p, sizeof(p));

  uint32_t const interval = (s_ms < LDFU_BEACON_FAST_PERIOD_MS) ? LDFU_BEACON_INTERVAL_MS : LDFU_BEACON_SLOW_MS;
  s_next_beacon = s_ms + interval + rnd() % (LDFU_BEACON_JITTER_MS + 1);
}

//--------------------------------------------------------------------+
// Session
//--------------------------------------------------------------------+
static uint8_t fail(uint8_t status)
{
  s_state = S_FAILED;
  s_fail_status = status;
  return status;
}

static void session_end(void)
{
  s_state  = S_IDLE;
  s_size   = 0;
  s_crc    = 0;
  s_base   = 0;
  s_bitmap = 0;
}

static uint32_t chunk_len(uint32_t k)
{
  uint32_t const left = s_size - k * LDFU_CHUNK_LEN;
  return left < LDFU_CHUNK_LEN ? left : LDFU_CHUNK_LEN;
}

// START proof (protocol v2): HMAC-SHA256 with the session token as key over
// nonce, repeater id and the START payload up to the MAC; its first 16 bytes.
// Without a required token every proof is accepted.
static bool mac_ok(uint8_t const *nonce, uint8_t const *pl, uint32_t signed_len)
{
  if (!s_token_required) return true;
  uint8_t msg[LDFU_NONCE_LEN + 4u + START_FIXED + LDFU_INIT_MAX];
  uint8_t h[LDFU_SHA256_LEN];
  memcpy(msg, nonce, LDFU_NONCE_LEN);
  wr32(&msg[LDFU_NONCE_LEN], s_target_id);
  memcpy(&msg[LDFU_NONCE_LEN + 4u], pl, signed_len);
  ldfu_hmac_sha256(s_token, LDFU_TOKEN_LEN, msg, LDFU_NONCE_LEN + 4u + signed_len, h);
  uint8_t d = 0;
  for (uint32_t i = 0; i < LDFU_MAC_LEN; i++) d |= h[i] ^ pl[signed_len + i];
  return d == 0;
}

static uint8_t on_start(uint8_t const *pl, uint32_t len, uint32_t *hold_ms)
{
  if (len < START_FIXED + LDFU_MAC_LEN || pl[0] != LDFU_PROTOCOL_VERSION) return ST_BAD_PARAM;

  uint8_t const  flags = pl[1];
  uint8_t const  mode  = pl[2];
  uint32_t const size  = rd32(&pl[3]);
  uint32_t const crc   = rd32(&pl[7]);
  uint8_t const *sha   = &pl[11];
  uint8_t const  n     = pl[43];
  if (n > LDFU_INIT_MAX || len != START_FIXED + n + LDFU_MAC_LEN) return ST_BAD_PARAM;

  // Resume, or a repeated START whose answer was lost: keep what is stored.
  bool const keep = (s_state == S_ACTIVE || s_state == S_SUSPENDED) && size == s_size &&
                    crc == s_crc && memcmp(sha, s_sha, LDFU_SHA256_LEN) == 0 &&
                    ((flags & 0x01) || (s_base == 0 && s_bitmap == 0));

  // Proven with the nonce of the last beacon or ACK: that nonce is used up.
  // A repeated START (its answer was lost) still carries the nonce that opened
  // the session; it only keeps that session.
  if (mac_ok(s_nonce, pl, START_FIXED + n))
  {
    memcpy(s_start_nonce, s_nonce, LDFU_NONCE_LEN);
    new_nonce();
  }
  else if (!(keep && mac_ok(s_start_nonce, pl, START_FIXED + n)))
  {
    return ST_BAD_TOKEN;
  }

  if (mode != DFU_UPDATE_APP || size == 0 || (size & 3)) return ST_BAD_PARAM;
  if (size > DFU_IMAGE_MAX_SIZE_FULL) return ST_TOO_LARGE;

  if (keep)
  {
    s_state = S_ACTIVE;
    return ST_OK;
  }

  // Init packet: dfu_init_packet_t up to softdevice[], then the extended data:
  // the CRC16 of the image, or with SIGNED_FW its length, SHA-256 and the
  // signature. The DFU core copies that into a fixed buffer without a check, so
  // bound it here (padding included).
  memset(s_init, 0, sizeof(s_init));
  memcpy(s_init, &pl[START_FIXED], n);
  uint8_t const *ip     = (uint8_t const *) s_init;
  uint32_t const hdr    = 10u + 2u * ((uint32_t) ip[8] | ((uint32_t) ip[9] << 8));
  uint32_t const padded = (n + 3u) & ~3u;
#ifdef SIGNED_FW
  if (n != hdr + LDFU_INIT_EXT || (n & 3u)) return ST_BAD_PARAM;
#else
  if (n < hdr + 2u || padded > hdr + LDFU_INIT_EXT) return ST_BAD_PARAM;
#endif
  if (dfu_init_prevalidate((uint8_t *) s_init, padded, DFU_UPDATE_APP) != NRF_SUCCESS) return ST_BAD_PARAM;
  s_init_len = (uint8_t) padded;

  s_size       = size;
  s_crc        = crc;
  s_chunks     = (size + LDFU_CHUNK_LEN - 1) / LDFU_CHUNK_LEN;
  s_base       = 0;
  s_bitmap     = 0;
  memcpy(s_sha, sha, LDFU_SHA256_LEN);
  s_session_id = (uint8_t)(rnd() % 255u + 1u);
  s_state      = S_ERASING;

  *hold_ms = ((size + CODE_PAGE_SIZE - 1) / CODE_PAGE_SIZE) * LDFU_ERASE_MS_PER_PAGE + 300u;
  return ST_BUSY_ERASE;
}

// Runs after the BUSY_ERASE answer is on air. Blocks for the erase.
static void do_erase(void)
{
  tick_pause();
  flash_nrf5x_discard();   // a page cached by an earlier session of this run

  if (s_token_required) record_store();   // before the app is erased
  dfu_restart();

  dfu_start_packet_t sp = { .dfu_update_mode = DFU_UPDATE_APP, .app_image_size = s_size };
  dfu_update_packet_t pkt = { .packet_type = START_PACKET };
  pkt.params.start_packet = &sp;
  uint32_t err = dfu_start_pkt_handle(&pkt);   // erases the image pages, marks the app invalid
  if (err == NRF_SUCCESS)
  {
    pkt.packet_type = INIT_PACKET;
    pkt.params.data_packet.packet_length = s_init_len / 4u;
    pkt.params.data_packet.p_data_packet = s_init;
    err = dfu_init_pkt_handle(&pkt);
    if (err == NRF_SUCCESS) err = dfu_init_pkt_complete();
  }
  tick_resume();

  // False once the start packet has erased the image; still true when it
  // failed before that, so the idle return to the app keeps working.
  s_app_valid = bootloader_app_is_valid();
  s_last_rx = s_ms;
  if (err != NRF_SUCCESS)
  {
    fail(ST_DFU_ERROR);
    return;
  }
  s_state = S_ACTIVE;
  led_state(STATE_WRITING_STARTED);
}

// Stores chunk k. The DFU core keeps its own offset; flash_nrf5x_write()
// splits a chunk that crosses a page.
static bool store(uint32_t k, uint32_t const *data, uint32_t len)
{
  (void) k;
  dfu_update_packet_t pkt = { .packet_type = DATA_PACKET };
  pkt.params.data_packet.packet_length = len / 4u;
  pkt.params.data_packet.p_data_packet = (uint32_t *) data;
  uint32_t const err = dfu_data_pkt_handle(&pkt);
  return err == NRF_SUCCESS || err == NRF_ERROR_INVALID_LENGTH;   // INVALID_LENGTH: more data expected
}

// pl is word aligned (s_frame + 8).
static uint8_t on_data(uint32_t k, uint8_t const *pl, uint32_t len)
{
  if (k >= s_chunks || len != chunk_len(k)) return ST_BAD_PARAM;
  if (k < s_base) return ST_OK;                 // duplicate
  uint32_t const i = k - s_base;
  if (i > LDFU_WINDOW) return ST_OK;            // beyond the buffer: the updater sends it again

  if (i > 0)
  {
    // Chunks s_base+1 .. s_base+LDFU_WINDOW have distinct slots.
    memcpy(s_slots[k % LDFU_WINDOW], pl, len);
    s_bitmap |= 1u << (i - 1);
    return ST_OK;
  }

  // In order: store it, then every buffered chunk that follows.
  if (!store(k, (uint32_t const *) pl, len)) return fail(ST_DFU_ERROR);
  for (;;)
  {
    bool const next = s_bitmap & 1u;
    s_bitmap >>= 1;
    s_base++;
    if (!next) break;
    if (!store(s_base, s_slots[s_base % LDFU_WINDOW], chunk_len(s_base))) return fail(ST_DFU_ERROR);
  }
  return ST_OK;
}

// SHA-256 of the stored image equals the one of START (under the MAC): DATA
// frames are not authenticated, a forged chunk ends here.
static bool image_sha_ok(uint8_t const *p, uint32_t len)
{
  ldfu_sha256_t c;
  uint8_t h[LDFU_SHA256_LEN];
  ldfu_sha256_init(&c);
  while (len)
  {
    uint32_t const n = len < CODE_PAGE_SIZE ? len : CODE_PAGE_SIZE;
    ldfu_sha256_update(&c, p, n);
    p += n;
    len -= n;
    ldfu_wdt_feed();
  }
  ldfu_sha256_final(&c, h);
  return memcmp(h, s_sha, LDFU_SHA256_LEN) == 0;
}

static uint8_t on_finish(void)
{
  if (s_base < s_chunks) return ST_INCOMPLETE;

  // SHA-256 and the CRC16 check of dfu_image_validate read the whole image.
  tick_pause();
  uint8_t status = ST_OK;
  if (!image_sha_ok((uint8_t const *) DFU_BANK_0_REGION_START, s_size)) status = ST_BAD_CRC;
  else if (dfu_image_validate() != NRF_SUCCESS) status = ST_INVALID_IMAGE;
  tick_resume();
  return status;
}

static void on_frame(uint32_t len, int8_t rssi)
{
  uint8_t const  type    = s_frame[0];
  uint8_t const  session = s_frame[1];
  uint16_t const seq     = (uint16_t)(s_frame[6] | (s_frame[7] << 8));
  uint8_t const *pl      = &s_frame[LDFU_HDR_LEN];
  uint32_t const plen    = len - LDFU_HDR_LEN;

  uint8_t  status;
  uint32_t hold_ms = 0;
  bool     reply   = true;

  if (type == LDFU_START)
  {
    if (session != 0) return;
    status = on_start(pl, plen, &hold_ms);
    s_last_rx = s_ms;
  }
  else if (s_state == S_IDLE || session != s_session_id)
  {
    // No session, or another one: answer only an updater that waits for an answer.
    status = ST_BAD_STATE;
    reply  = (type == LDFU_DATA_ACKREQ || type == LDFU_POLL || type == LDFU_FINISH);
  }
  else
  {
    if (s_state == S_SUSPENDED) s_state = S_ACTIVE;   // the updater is back
    s_last_rx = s_ms;

    switch (type)
    {
      case LDFU_DATA:
      case LDFU_DATA_ACKREQ:
        status = (s_state == S_ACTIVE) ? on_data(seq, pl, plen) : s_fail_status;
        reply  = (type == LDFU_DATA_ACKREQ);
        break;

      case LDFU_FINISH:
        status = (s_state == S_ACTIVE) ? on_finish() : s_fail_status;
        break;

      case LDFU_POLL:
        status = (s_state == S_ACTIVE) ? ST_OK : s_fail_status;
        break;

      case LDFU_ABORT:
        session_end();
        status = ST_OK;
        break;

      default:
        return;
    }
  }

  s_last_rssi = rssi;
  if (reply) send_ack(status, seq, rssi, hold_ms);

  if (s_state == S_ERASING)
  {
    do_erase();
  }
  else if (type == LDFU_FINISH && status == ST_OK)
  {
    session_end();
    led_state(STATE_WRITING_FINISHED);
    ldfu_transport_close();
    // Settings save (drops the token record) -> wait_for_events() returns ->
    // main.c resets -> the app starts.
    dfu_image_activate();
  }
}

//--------------------------------------------------------------------+
// Transport API
//--------------------------------------------------------------------+
uint32_t ldfu_transport_update_start(uint32_t idle_ms)
{
  s_radio_dfu = true;
  if (idle_ms) s_idle_ms = idle_ms;
  // The inactivity timer of the DFU core starts with the first accepted START
  // (do_erase) and ends a session that went silent; until then s_idle_ms counts.
  dfu_timer_stop();
  s_app_valid = bootloader_app_is_valid();
  session_end();

  s_target_id = NRF_FICR->DEVICEADDR[0];
  if (s_target_id == 0) s_target_id = 0x4C444655u;
  ldfu_port_random((uint8_t *) &s_rng, sizeof(s_rng));
  s_rng |= 1u;
  new_nonce();

  app_timer_create(&s_tick_timer, APP_TIMER_MODE_REPEATED, tick_handler);
  app_timer_start(s_tick_timer, APP_TIMER_TICKS(TICK_MS), NULL);

  if (ldfu_radio_init(s_freq_hz, LDFU_TX_POWER_DBM) != 0) return NRF_ERROR_INTERNAL;
  ldfu_radio_rx_start();
  send_beacon();
  return NRF_SUCCESS;
}

uint32_t ldfu_transport_close(void)
{
  app_timer_stop(s_tick_timer);
  ldfu_radio_sleep();
  ldfu_port_deinit();
  return NRF_SUCCESS;
}

void ldfu_transport_task(void)
{
  if (!s_radio_dfu) return;

  size_t len = 0;
  int8_t rssi = 0;
  int const r = ldfu_radio_rx_poll(s_frame, LDFU_MAX_FRAME, &len, &rssi);
  if (r == LDFU_RADIO_DONE)
  {
    if (len >= LDFU_HDR_LEN && rd32(&s_frame[2]) == s_target_id) on_frame(len, rssi);
    return;
  }
  if (r == LDFU_RADIO_ERROR) ldfu_radio_rx_start();

  // Nobody updates it: no START for s_idle_ms, or, with the app still intact (a
  // START that failed before the erase), a session silent for as long. Then the
  // app starts, or without one main.c goes on to the next way in.
  if (s_state == S_IDLE ? s_ms > s_idle_ms : s_app_valid && since(s_last_rx) > s_idle_ms)
  {
    dfu_update_status_t st = { .status_code = DFU_TIMEOUT };
    bootloader_dfu_update_process(st);
    return;
  }

  if ((s_state == S_ACTIVE || s_state == S_FAILED) && since(s_last_rx) > LDFU_SESSION_TIMEOUT_MS)
  {
    if (s_state == S_ACTIVE) s_state = S_SUSPENDED;   // resumable within this run
    else session_end();
  }

  if ((s_state == S_IDLE || s_state == S_SUSPENDED) && (int32_t)(s_ms - s_next_beacon) >= 0)
  {
    send_beacon();
  }
}
