// Just enough of the nRF52840 for src/rollback/rollback.c on the host.
#pragma once
#include <stdint.h>
typedef struct { volatile uint32_t TASKS_START, RUNSTATUS, CRV, RREN, CONFIG, RR[8]; } wdt_t;
typedef struct { volatile uint32_t OUTSET, OUTCLR, IN, PIN_CNF[32]; } gpio_t;
typedef struct { volatile uint32_t RESETREAS; } power_t;
extern wdt_t wdt;
extern gpio_t p0;
extern power_t power;
#define NRF_WDT (&wdt)
#define NRF_P0 (&p0)
#define NRF_POWER (&power)
#define WDT_RR_RR_Reload 0x6E524635UL
#define WDT_CONFIG_SLEEP_Run 1UL
#define WDT_CONFIG_SLEEP_Pos 0
#define GPIO_PIN_CNF_DIR_Output 1UL
#define GPIO_PIN_CNF_DIR_Pos 0
#define GPIO_PIN_CNF_INPUT_Connect 0UL
#define GPIO_PIN_CNF_INPUT_Disconnect 1UL
#define GPIO_PIN_CNF_INPUT_Pos 1
#define GPIO_PIN_CNF_PULL_Pullup 3UL
#define GPIO_PIN_CNF_PULL_Pos 2
void NVIC_SystemReset(void) __attribute__((noreturn));
