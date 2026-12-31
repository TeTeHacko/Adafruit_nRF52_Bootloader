// LDFU radio wiring: XIAO nRF52840 Sense + Wio-SX1262 (pins as in the MeshCore variant, D1..D10 mapped to GPIO).
#define LDFU_BOARD_ID         4
#define SX1262_CS_PIN         PINNUM(0, 4)    // D4
#define SX1262_RESET_PIN      PINNUM(0, 28)   // D2
#define SX1262_BUSY_PIN       PINNUM(0, 29)   // D3
#define SX1262_DIO1_PIN       PINNUM(0, 3)    // D1
#define SX1262_SCK_PIN        PINNUM(1, 13)   // D8
#define SX1262_MISO_PIN       PINNUM(1, 14)   // D9
#define SX1262_MOSI_PIN       PINNUM(1, 15)   // D10
#define SX1262_RXEN_PIN       PINNUM(0, 5)    // D5, RF switch RX enable
