# TTH fork of the Adafruit nRF52 Bootloader

The bootloader of a small MeshCore fleet: XIAO nRF52840 bench boards, openHop modem
boards and SenseCAP Solar Node P1 repeaters on masts. The default branch
`tth/stable` is upstream `master` plus the changes below; releases are
the tags `0.11.0-tthN`. Home: https://git.rfa.cz/tth-pub/nrf52-bootloader, mirrored to
https://github.com/TeTeHacko/Adafruit_nRF52_Bootloader. Upstream's own workflows are
disabled here; everything that can go upstream is offered there as a PR.

## Why a fork

- **Updates go over BLE.** A mast has no USB within reach, so BLE OTA DFU must work from
  Linux (BlueZ) and Android, must survive a dropped link, and a node left without an app
  must still be reachable over BLE. 0.10/0.11 reset on connect from BlueZ
  ([#425](https://github.com/adafruit/Adafruit_nRF52_Bootloader/issues/425)) and could
  leave a fully received, validated image without a running app
  ([#426](https://github.com/adafruit/Adafruit_nRF52_Bootloader/issues/426)).
- **The application updates itself in place** (firmware delta over the mesh) and records
  the new image in the bootloader settings page. 0.11's flash protection (ACL) covers that
  page, so it has to stay writable.

## What differs from upstream

| change | upstream | in this fork |
|---|---|---|
| Buttonless OTA app jump through a reset (the ACL stays armed after a soft jump, [#399](https://github.com/adafruit/Adafruit_nRF52_Bootloader/issues/399)) | open PR [#407](https://github.com/adafruit/Adafruit_nRF52_Bootloader/pull/407) | merged |
| No reset on a rejected connection parameter update, data length or MTU reply (BlueZ connects, #425) | open PR [#427](https://github.com/adafruit/Adafruit_nRF52_Bootloader/pull/427) | yes |
| Activate the image once the link is down; inactivity timer stopped on ACTIVATE (#426) | open PR [#428](https://github.com/adafruit/Adafruit_nRF52_Bootloader/pull/428) | yes |
| Notifying a peer that is gone is not an error (no reset with the app already erased) | open PR [#429](https://github.com/adafruit/Adafruit_nRF52_Bootloader/pull/429) | yes |
| Ask for 30 ms without slave latency, no local latency during the erase (DFU about 2.4x faster) | open PR [#430](https://github.com/adafruit/Adafruit_nRF52_Bootloader/pull/430) | yes |
| `OTA_DFU_ONLY_WITHOUT_APP`: with `DEFAULT_TO_OTA_DFU`, only a missing app selects BLE OTA, USB requests stay on USB | open PR [#423](https://github.com/adafruit/Adafruit_nRF52_Bootloader/pull/423) | merged; on for `sensecap_solar_p1` only |
| `APP_WRITES_SETTINGS` (make/CMake option, off by default): the settings page stays out of the flash protection, the bootloader code and MBR params stay protected | - | yes |
| `APP_ROLLBACK` (make/CMake option, off by default, in releases from `0.11.0-tth5` on; needs `APP_WRITES_SETTINGS`, nRF52840 with a P25Q16H on P0.20-P0.25): a self-updated application gets one start under a 180 s watchdog and has to confirm itself, otherwise the previous image is copied back from the external flash; an update cut half way is undone the same way (`src/rollback`, host test `make -C test/rollback`) | - | prototype |
| `LDFU` (make/CMake option, off by default, in releases from `0.11.0-tth5` on; needs `APP_ROLLBACK`, a board with `ldfu_board.h`): takes the application over LoRa, too ([LDFU](https://github.com/mesh-cz/LDFU) protocol 2, from the [LDFU bootloader](https://github.com/mesh-cz/ldfu-bootloader) 1.1.0, `src/ldfu`, simulator `make -C test/ldfu run`), see [below](#every-way-in-one-bootloader) | - | prototype |
| `LTO` (make/CMake option, off by default, in releases from `0.11.0-tth5` on): link time optimization, about 4 KB smaller | - | prototype |
| Reset after a BLE OTA session instead of jumping straight into the app (an app started on the leftover SoftDevice/radio state can hang or come up with dead peripherals; as [axxlabs@fb5332a](https://github.com/axxlabs/Adafruit_nRF52_Bootloader/commit/fb5332aba63252d3eee44abe0a6dda1b53798ebf)) | - | yes |
| Board `sensecap_solar_p1` (LED P0.19, button P1.01; the XIAO definition's OTA button P0.03 is the LoRa DIO1 on this board), pins as in [oltaco's OTAFIX fork](https://github.com/oltaco/Adafruit_nRF52_Bootloader_OTAFIX/tree/master/src/boards/sensecap_solar_p1) | - | yes |
| Release workflow `.gitea/workflows/tth-release.yml` | - | yes |

The BLE DFU changes were tested on XIAO nRF52840 boards and a SenseCAP Solar node: a
5-hour soak of 148 DFUs from BlueZ (20 of them cut off on purpose, all recovered over
BLE), DFUs from Android 9 (nRF Connect), and the bootloader swap itself over BLE from
[oltaco's OTAFIX 2.2](https://github.com/oltaco/Adafruit_nRF52_Bootloader_OTAFIX/releases/tag/0.9.2-OTAFIX2.2-BP1.3) to `0.11.0-tth3`, on the bench (state checked over SWD) and then on a
mast. Details are in the PR descriptions.

## Every way in one bootloader

`APP_WRITES_SETTINGS=1 APP_ROLLBACK=1 LDFU=1 LTO=1` gives USB (UF2, serial), BLE DFU, LDFU and
the rollback of a self-updated application in one image. The application finds out from the
structure at `0xFD900` (bits: rollback, LDFU); the version stays `0.11.0-tthN`.

**With a valid application** the bootloader starts it. `GPREGRET` `0xA8` alone means BLE DFU as
before; `0xA8` with an LDFU hand-over block in RAM, or a valid LDFU request in the settings page,
means LDFU. An LDFU session nobody starts goes back to the application after 10 minutes.

**Without a valid application**, in this order:

1. rollback, when the external flash holds the previous image and the record says so;
2. an explicit request (double reset, button, `GPREGRET`) goes where it always went;
3. otherwise the ways take turns, with a reset between them: USB (only with USB power, 5 s for a
   host to enumerate it; not with `DEFAULT_TO_OTA_DFU`), BLE DFU for 60 s, LDFU for 60 s. A way
   somebody uses goes on; the 6 minute inactivity timer of the DFU core ends an abandoned one.

After 20 rounds (40 minutes and more) without USB power each round is followed by a pause of
10 minutes with the radios asleep, so a node on a battery is reachable for 2 minutes in every 12
and does not empty the battery in between. USB power ends the pause.

An interrupted LDFU transfer leaves its session token in the settings page (`0xFF800`): LDFU then
takes only a START that proves this token, and the first turn is LDFU. **Without an application and
without that token anybody in radio range can send an application**, exactly as with the LDFU
bootloader 1.1.0 (and as with BLE DFU); a build with `SIGNED_FW` takes only a signed one on every way.

Not taken over from LDFU 1.1.0: the update of the bootloader itself by radio (START mode `0x02` is
refused), use BLE or USB.

State of `0.11.0-tth5`: every way was tried once on a XIAO nRF52840 and a SenseCAP Solar, plain and
locked (UF2 and CDC on a XIAO Sense), LDFU at -9 dBm on one table. Not tried: a real power cut, a
node on its battery only, LDFU over a distance at the 22 dBm the releases use (`LDFU_TX_POWER_DBM`).

## Releases

https://git.rfa.cz/tth-pub/nrf52-bootloader/releases (mirrored with the signed packages to
https://github.com/TeTeHacko/Adafruit_nRF52_Bootloader/releases), per board (`xiao_nrf52840_ble`,
`xiao_nrf52840_ble_sense`, `sensecap_solar_p1`), from `0.11.0-tth5` on with every way
in one image (above), up to `tth4` with `APP_WRITES_SETTINGS` only:

- `<board>.zip`: SoftDevice + bootloader DFU package (serial or BLE DFU),
- `<board>.hex`: SoftDevice + bootloader for a programmer,
- `<board>.bl.bin`: the bootloader alone, as it sits at `0xF4000` (SWD),
- `<board>.locked.*`: the same built with `SIGNED_FW`: no UF2, takes only signed
  packages; `.locked.update.uf2` moves an unlocked UF2 bootloader to it.

The release is built unsigned; https://git.rfa.cz/tth-pub/fw-signing (workflow
`sign`, which holds the key) then adds to the same release the signed copies
(`<board>[.locked].blsigned.zip`, the only packages a locked board accepts),
`provenance.json`, and a `SHA256SUMS` over every file with its signature
`SHA256SUMS.sig` (namespace `meshcore-fw`, signer in `keys/fw_allowed_signers`
of fw-signing). Releases up to `0.11.0-tth4` have them only in the fw-signing
release `nrf52-bootloader-<tag>`, which every signed tag still gets.

## Updating the bootloader

A SoftDevice + bootloader package invalidates the application: put the app back
afterwards.

- **USB:** from the bootloader's serial port,
  `adafruit-nrfutil dfu serial -pkg <board>.zip -p <port> -b 115200 --singlebank`.
- **BLE:** legacy DFU of `<board>.zip` with START type 3 (SoftDevice + bootloader), e.g.
  the Nordic DFU library (nRF Connect). `sensecap_solar_p1` then comes up in BLE OTA
  (`AdaDFU`, at the app's address + 1) and takes the application the same way; the XIAO
  builds come up in USB DFU. With `LDFU` every board comes up as described in
  [Every way in one bootloader](#every-way-in-one-bootloader): BLE OTA for 60 s in every round.
- **SWD:** after `reset halt` (the ACL is cleared only by a reset), write `<board>.bl.bin`
  at `0xF4000`; read the settings page (`0xFF000`) first and keep it.

---

# Adafruit nRF52 Bootloader

[![Build Status](https://github.com/adafruit/Adafruit_nRF52_Bootloader/workflows/Build/badge.svg)](https://github.com/adafruit/Adafruit_nRF52_Bootloader/actions)

A CDC/DFU/UF2 bootloader for Nordic nRF52 microcontroller. UF2 is an easy-to-use bootloader that appears as a flash drive. You can just copy `.uf2`-format application images to the flash drive to load new firmware. See https://github.com/Microsoft/uf2 for more information.

DFU via serial/CDC requires [adafruit-nrfutil](https://github.com/adafruit/Adafruit_nRF52_nrfutil), a modified version of [Nordic nrfutil](https://github.com/NordicSemiconductor/pc-nrfutil). Install `python3` if it is not installed already and run this command to install adafruit-nrfutil from PyPi:

```
$ pip3 install --user adafruit-nrfutil
```

## Supported Boards

Officially supported boards are:

- [Adafruit CLUE](https://www.adafruit.com/product/4500)
- [Adafruit Circuit Playground Bluefruit](https://www.adafruit.com/product/4333)
- [Adafruit Feather nRF52832](https://www.adafruit.com/product/3406)
- [Adafruit Feather nRF52840 Express](https://www.adafruit.com/product/4062)
- [Adafruit Feather nRF52840 Sense](https://www.adafruit.com/product/4516)
- [Adafruit ItsyBitsy nRF52840 Express](https://www.adafruit.com/product/4481)
- [Adafruit LED Glasses Driver nRF52840](https://www.adafruit.com/product/5217)
- Adafruit Metro nRF52840 Express
- [Raytac MDBT50Q-RX Dongle](https://www.adafruit.com/product/5199)

In addition, there is also lots of other 3rd-party boards which are added by other makers, users and community. Check
out the [complete list of all boards here](/supported_boards.md).

## Features

- DFU over Serial and OTA (application, Bootloader+SD)
- Self-upgradable via Serial and OTA
- DFU using UF2 (https://github.com/Microsoft/uf2) (application only)
- Auto-enter DFU briefly on startup for DTR auto-reset trick (832 only)
- Supports dual bank firmware updates (disabled by default)
- Supports signed firmware updates (disabled by default)

Note: For OTA, `Packet Receipt Notification` (PRN) must be 8 or less, which can be configured in nRF DFU. Otherwise, the
bootloader will run out of
memory.

## How to use

There are two pins, `DFU` and `FRST` that bootloader will check upon reset/power:

- `Double Reset` Reset twice within 500 ms will enter DFU with UF2 and CDC support (only works with nRF52840)
- `DFU = LOW` and `FRST = HIGH`: Enter bootloader with UF2 and CDC support
- `DFU = LOW` and `FRST = LOW`: Enter bootloader with OTA, to upgrade with a mobile application such as Nordic nrfConnect/Toolbox
- <s>`DFU = HIGH` and `FRST = LOW`: Factory Reset mode: erase firmware application and its data</s>
- `DFU = HIGH` and `FRST = HIGH`: Go to application code if it is present, otherwise enter DFU with UF2
- The `GPREGRET` register can also be set to force the bootloader can enter any of above modes (plus a CDC-only mode for Arduino).
`GPREGRET` is set by the application before performing a soft reset.

```c
#include "nrf_nvic.h"
void reset_to_uf2(void) {
  NRF_POWER->GPREGRET = 0x57; // 0xA8 OTA, 0x4e Serial
  NVIC_SystemReset();         // or sd_nvic_SystemReset();
}
```

On the Nordic PCA10056 DK board, `DFU` is connected to **Button1**, and `FRST` is connected to **Button2**.
So holding down **Button1** while clicking **RESET** will put the board into USB bootloader mode, with UF2 and CDC support.
Holding down **Button2** while clicking **RESET** will put the board into OTA (over-the-air) bootloader mode.

On the Nordic PCA10059 Dongle board, `DFU` is connected to the white button.
`FRST` is connected to pin 1.10. Ground it to pull `FRST` low, as if you had pushed an `FRST`  button.
There is an adjacent ground pad.

For other boards, please check the board definition for details.

### Making your own UF2

To create your own UF2 DFU update image, simply use the [Python conversion script](https://github.com/Microsoft/uf2/blob/master/utils/uf2conv.py) on a .bin file or .hex file, specifying the family as **0xADA52840** (nRF52840) or **0x621E937A** (nRF52833).

```
nRF52840
uf2conv.py firmware.hex -c -f 0xADA52840

nRF52833
uf2conv.py firmware.hex -c -f 0x621E937A
```

If using a .bin file with the conversion script you must specify application address with the -b switch, this address depend on the SoftDevice size/version e.g S140 v6 is 0x26000, v7 is 0x27000

```
nRF52840
uf2conv.py firmware.bin -c -b 0x26000 -f 0xADA52840

nRF52833
uf2conv.py firmware.bin -c -b 0x27000 -f 0x621E937A
```

To create a UF2 image for bootloader from a .hex file using separated family of **0xd663823c**

```
uf2conv.py bootloader.hex -c -f 0xd663823c
```

## Burn & Upgrade with pre-built binaries

You can burn and/or upgrade the bootloader with either a J-link or DFU (serial) to a specific pre-built binary version
without the hassle of installing a toolchain and compiling the code.
This is preferred if you are not developing/customizing the bootloader.
Pre-builtin binaries are available on GitHub [releases](https://github.com/adafruit/Adafruit_nRF52_Bootloader/releases)

Note: The bootloader can be downgraded. Since the binary release is a merged version of
both bootloader and the Nordic SoftDevice, you can freely upgrade/downgrade to any version you like.

## How to compile and build 

You should only continue if you are looking to develop bootloader for your own.
You must have have a J-Link available to "unbrick" your device.

### Prerequisites

- ARM GCC
- [CMake](https://cmake.org/)
- [Ninja](https://ninja-build.org/), for the CMake build below (as CI does)
- Nordic's [nRF5x Command Line Tools](https://www.nordicsemi.com/Software-and-Tools/Development-Tools/nRF-Command-Line-Tools)
- [Python IntelHex](https://pypi.org/project/IntelHex/)

### Build:

Firstly clone this repo including its submodules with following command:

```
git clone --recurse-submodules https://github.com/adafruit/Adafruit_nRF52_Bootloader
```

For git versions before `2.13.0` you have to do that manually:
```
git clone https://github.com/adafruit/Adafruit_nRF52_Bootloader
cd Adafruit_nRF52_Bootloader
git submodule update --init
```

#### Build using `make`

The Makefile is a thin wrapper over the CMake build below: it configures `_build/build-{board}` with CMake's Unix
Makefiles generator (`make CMAKE_GENERATOR=Ninja ...` selects another), then builds through it. Build with
`make BOARD={board} all`, adding `-j` for a parallel build, for example:

```
make BOARD=feather_nrf52840_express all
```

For the list of supported boards, run `make` without `BOARD=` :

```
make
You must provide a BOARD parameter with 'BOARD='
Supported boards are:
- adm_b_nrf52840_1
- ae_bl652_bo
...
Makefile:37: *** BOARD not defined.  Stop.
```

Each `make` configures from an empty CMake cache, so only the variables of that invocation apply: `DEBUG=1`,
`DUALBANK_FW=1`, `DEFAULT_TO_OTA_DFU=1`, `SIGNED_FW=1` with `SIGNED_FW_QX`/`SIGNED_FW_QY`, `FORCE_UF2=1`,
`SD_VERSION`, `SD_NAME`, `SD_HEX`, `USE_NFCT=yes|no`, `CROSS_COMPILE`; `BUILD=` and `BIN=` move the build and
`copy-artifact` directories. Local defaults can go in an untracked `Makefile.user`.

#### Build using `cmake`

CI and releases build with CMake. Initialize your build environment by passing your board to `cmake` via
`-DBOARD={board}`:

```bash
cmake -S . -B build -G Ninja -DBOARD=feather_nrf52840_express
```

And then build it with:

```bash
cmake --build build
```

To list all supported targets, run:

```bash
cmake --build build --target help
```

The build directory then holds the release artifacts: `{board}_bootloader-{version}_{sd}_{sdversion}.hex` (bootloader,
MBR and SoftDevice), the matching `.zip` DFU package (needs `adafruit-nrfutil`),
`update-{board}_bootloader-{version}_nosd.uf2` (bootloader self-update) and `{board}_bootloader-{version}_nosd.hex`
(bootloader and MBR). Options: `-DDUALBANK_FW=ON`, `-DDEFAULT_TO_OTA_DFU=ON`,
`-DSIGNED_FW=ON -DSIGNED_FW_QX=... -DSIGNED_FW_QY=...`, `-DFORCE_UF2=ON`.

To build individual targets, specify it with `cmake --build`:

```bash
cmake --build build --target bootloader
```

### Flash

To flash the bootloader and MBR (without SoftDevice) using JLink:

```
make BOARD=feather_nrf52840_express flash
```

If you are using pyocd as debugger, add `FLASHER=pyocd` to make command:

```
make BOARD=feather_nrf52840_express FLASHER=pyocd flash
```

To upgrade the bootloader using DFU Serial via port /dev/ttyACM0

```
make BOARD=feather_nrf52840_express SERIAL=/dev/ttyACM0 flash-dfu
```

To flash SoftDevice (erases only the sectors it writes):

```
make BOARD=feather_nrf52840_express flash-sd
```

To flash MBR only

```
make BOARD=feather_nrf52840_express flash-mbr
```

To erase the whole chip: `make BOARD=feather_nrf52840_express erase`.

### Dual bank firmware support:

This bootloader can split the FLASH memory into 2 partitions, one for the last successfully uploaded firmware, and the other for the new firmware that is being uploaded. In case the firmware upload fails, the bootloader will revert to the last working firmware version. The only drawback is that the maximum firmware size is half of the device FLASH size: That is why it is disabled by default.
You can enable this feature by passing DUALBANK_FW=1 to the make process while compiling the bootloader

### Signed firmware support:
This bootloader can validate that the uploaded firmware is digitally signed, and refuse to install unsigned or signed with the improper key firmware. Because this will make Arduino uploads stop working (because they are not digitally signed), this feature is disabled by default.
But if you want to ensure noone else is allowed to upload firmware to your device, this option is probably what you want to enable.

To create a signing key, you will need the adafruit-nrfutil utility. First, generate a signing key and store at given path by using

```
adafruit-nrfutil keys --gen-key stored_key.pem
```

This command will create a signing key and store it in the file stored_key.pem.  STORE THIS FILE IN A SAFE PLACE, as without it, you won't be able to sign your firmware packages, and the bootloader will refuse to flash them!!

Now, you must show the verification key (that is calculated from the signing key):

```
adafruit-nrfutil keys --show-vk code stored_key.pem
```

This command will read your signing key (from the file stored_key.pem) and display C source code with the Qx and Qy arrays: Something along the lines

```
static uint8_t Qx[] = { ... };
static uint8_t Qy[] = { ... };
```

You must save the Qx and Qy values, remove all spaces, and pass them to the make command line
```
make BOARD=feather_nrf52840_express SIGNED_FW=1 SIGNED_FW_QX='Qx values' SIGNED_FW_QY='Qy values'
```

And replace Qx values with the Qx array values, and the Qy values with the Qy array values. That will create a bootloader that ONLY accepts firmware signed with the stored_key.pem signing key. Take into account that the option SIGNED_FW=1 is what enables to build a bootloader that enforces signing, and will ALSO result in disabling UF2 support, as UF2 format does NOT support signing keys. There is an option (only for testing!) called FORCE_UF2 that will FORCE UF2 support on bootloaders that enforce firmware security. It is there to bypass security so you can test a secure bootloader and have a way to recover it something goes wrong, but should NEVER be used if you want to enforce security

Finally, to create a signed firmware application/bootloader update package, you can use, for example

```
adafruit-nrfutil dfu genpkg --dev-type 0x0052 --sd-req 0x0123 --application "application.hex" --key-file "stored_key.pem" "application_package.zip"
```

Please, use full paths for all files. The examples omit them for clarity!

And, to upload it to your device, 

```
adafruit-nrfutil.exe --verbose dfu serial -pkg "application_package.zip" -p /dev/tty0 -b 115200
```

### Common makefile problems

#### `arm-none-eabi-gcc`: No such file or directory

If you get the following error ...

```
make BOARD=feather_nrf52840_express all
Compiling file: main.c
/bin/sh: /usr/bin/arm-none-eabi-gcc: No such file or directory
make: *** [_build/main.o] Error 127
```

... you may need to pass the location of the GCC ARM toolchain binaries to `make` using
the variable `CROSS_COMPILE` as below:
```
make CROSS_COMPILE=/opt/gcc-arm-none-eabi-9-2019-q4-major/bin/arm-none-eabi- BOARD=feather_nrf52832 all
```

For other compile errors, check the gcc version with `arm-none-eabi-gcc --version` to insure it is at least 9.x.

#### `ModuleNotFoundError: No module named 'intelhex'`

Install python-intelhex with

```
pip install intelhex
```

#### `make: nrfjprog: No such file or directory`

Make sure that `nrfjprog` is available from the command-line. This binary is
part of Nordic's nRF5x Command Line Tools.
