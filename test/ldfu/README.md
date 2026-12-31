# LDFU simulator

The radio DFU code of this bootloader and the session code of the LDFU updater
(from the [LDFU bootloader](https://github.com/mesh-cz/ldfu-bootloader) 1.1.0, `test/sim`),
built for the host and run against each other in virtual time. A full update
takes well under a second of real time, so every change can be checked against
loss, outages and power cuts before it goes to a repeater on the bench.

```sh
make -C test/ldfu run            # all scenarios
make -C test/ldfu run S=resume   # scenarios whose name contains "resume", with their log
```

It needs only a host `gcc`/`g++` and `make`.

## What is real and what is simulated

Real code, unchanged:

- repeater: `src/ldfu/ldfu_transport.c`, `src/ldfu/ldfu_sha256.c` with
  tinycrypt, the SDK11 DFU core
  (`dfu_single_bank.c`), the init packet check (`src/dfu_init.c`), the flash
  page cache (`src/flash_nrf5x.c`), CRC16;
- updater: `session.cpp` and `scan.cpp` of `ldfu-updater`, as copies in
  `updater/`.

Simulated (`stub/`, `world.cpp`, `upd_env.cpp`):

- **flash**: 1 MiB NOR flash (a write only clears bits), page erase 85 ms, word
  write 41 µs, both blocking the repeater as on the chip;
- **RAM** at `0x20000000`: the hand-over block of `start ldfu ota` survives a
  reset, not a power cut;
- **air**: 50 kbit/s airtime per frame, half duplex on both sides, the SX1262
  receive buffer holds the newest frame only, frequencies must match;
  per-frame loss each way, outages, frames dropped on purpose;
- **someone else on the air**: sees every frame and may change what arrives
  (`world::set_tamper`), or sends frames of its own;
- **power**: cuts at a time or in the middle of a chosen page erase or word
  write (the page is left half erased, the word half written);
- **start-up**: the parts of `main.c` and `bootloader.c` that enter radio DFU
  and act on its end, as small copies in `bl_unit.c`.

Not simulated: the SX1262 driver (`ldfu_radio.c`), the CPU time of the hash
checks, USB/UF2 DFU, BLE DFU, the turns BLE and LDFU take without a valid
application (`main.c`), the watchdog. The hardware RNG gives numbers from the
seeded world random generator.

## Scenarios

| Name | What it checks |
| --- | --- |
| `normal` | 300 KB application, clean link, every chunk sent once |
| `loss10`, `loss30` | 10 % and 30 % frame loss each way |
| `outage-short` | 30 s without a link inside the session timeout |
| `outage-resume` | the updater gives up, the repeater suspends, a second session resumes and sends only what is missing |
| `bad-token` | a wrong token changes nothing; the right one works afterwards |
| `no-app-no-token` | blank repeater: radio DFU without a token |
| `power-cut-erase` | power cut during the erase: the token record brings back radio DFU with the token and the frequency |
| `power-cut-write` | the same in the middle of the transfer |
| `request-power-on` | `start ldfu ota` followed by a power-on reset: the request in flash is enough |
| `request-slots-full` | all 32 request slots taken: the page is compacted, the settings survive |
| `idle-timeout` | nobody comes: back to the application after 10 minutes |
| `abandoned` | cut off for good in the middle of a transfer: the DFU core ends the session after 6 minutes, the next start wants the same token |
| `finish-ack-lost` | the answer to FINISH is lost: the updater concludes from the silence |
| `bad-crc16` | a wrong image CRC is refused, nothing invalid starts |
| `cancel` | the user cancels: ABORT, then a new session works |
| `bl-refused` | START for a new bootloader (mode `0x02`) is refused, nothing is erased |
| `start-ack-lost` | the BUSY_ERASE answer is lost: the updater keeps asking past the erase, the repeated START keeps the session (no second erase) |
| `forged-chunk` | a chunk changed on the air so that CRC32 and CRC16 still match: the image is refused (SHA-256) |
| `replay-start` | a START recorded from the air, replayed after a power cut (same token): BAD_TOKEN and nothing erased |
| `stale-nonce` | the updater missed the latest beacon: BAD_TOKEN with the new nonce, the second START works |
| `old-updater` | a v1 START (token in clear) gets BAD_PARAM, nothing changes |
| `sha256-vectors` | SHA-256 (FIPS 180-2 examples) and HMAC-SHA256 (RFC 4231) |

The checks look at the repeater flash (image in place, application valid,
token record gone), not only at what the updater reports.

## Updater code

`updater/` is a copy of `ldfu-updater/updater/src` (`session.cpp`, `scan.cpp` and
the headers they include) of LDFU 1.1.0, unchanged.

## Notes for changes

- A new static variable in one of the included repeater files must also be
  reset in `bl_reset_statics()` (`bl_unit.c`), or it survives a simulated
  reset.
- The flash is mapped at `0x30000000` (address 0 cannot be mapped on a host),
  RAM at `0x20000000`; `stub/dfu_types.h` moves the bootloader addresses
  accordingly. On 64-bit Linux the binary is linked with `-no-pie` so static
  data stays below 4 GiB (the code casts pointers to `uint32_t`).
