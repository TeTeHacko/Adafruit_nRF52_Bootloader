/*
 * The MIT License (MIT)
 *
 * Copyright (c) 2018 Ha Thach for Adafruit Industries
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

// Seeed SenseCAP Solar Node P1 / P1-Pro: XIAO nRF52840 module on the Seeed carrier.
// Pins as in MeshCore variants/sensecap_solar and oltaco/Adafruit_nRF52_Bootloader_OTAFIX
// (src/boards/sensecap_solar_p1). The XIAO definition must not be used here: its
// BUTTON_DFU_OTA (P0.03) is the LoRa DIO1 on this board.

#ifndef _SENSECAP_SOLAR_P1_H
#define _SENSECAP_SOLAR_P1_H

/*------------------------------------------------------------------*/
/* LED
 *------------------------------------------------------------------*/
#define LEDS_NUMBER      1
#define LED_PRIMARY_PIN  PINNUM(0, 19) // blue (the app's LoRa TX LED)
#define LED_STATE_ON     1

#define NEOPIXELS_NUMBER 0

/*------------------------------------------------------------------*/
/* BUTTON
 *------------------------------------------------------------------*/
// The one user button, active low. Held while pressing reset: OTA DFU (DFU + OTA both read it).
#define BUTTON_DFU     PINNUM(1, 1)
#define BUTTON_DFU_OTA PINNUM(1, 1)
#define BUTTON_PULL    NRF_GPIO_PIN_PULLUP

//--------------------------------------------------------------------+
// BLE OTA
//--------------------------------------------------------------------+
#define BLEDIS_MANUFACTURER "Seeed"
#define BLEDIS_MODEL        "SenseCAP Solar Node P1"

//--------------------------------------------------------------------+
// USB
//--------------------------------------------------------------------+
#define USB_DESC_VID          0x2886
#define USB_DESC_UF2_PID      0x0044
#define USB_DESC_CDC_ONLY_PID 0x0044

//------------- UF2 -------------//
#define UF2_PRODUCT_NAME "Seeed Solar Node P1"
#define UF2_VOLUME_LABEL "SENSECAP"
#define UF2_BOARD_ID     "nRF52840-SeeedSenseCAPSolarP1-v1"
#define UF2_INDEX_URL    "https://www.seeedstudio.com/"

#endif // _SENSECAP_SOLAR_P1_H
