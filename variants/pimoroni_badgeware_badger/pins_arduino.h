#pragma once

#include <stdint.h>

#include <cyw43_wrappers.h>

// Pin definitions taken from:
//    https://datasheets.raspberrypi.org/pico/pico-datasheet.pdf
//    https://shop.pimoroni.com/products/pimoroni-pico-plus-2
//    https://github.com/pimoroni/badger2350/blob/7f2fa36732eb8160ec91c8499afbb0935dff63ec/board/pimoroni_badger2350.h

#define PINS_COUNT (0u)
#define NUM_DIGITAL_PINS (8u)
#define NUM_ANALOG_INPUTS (0u)
#define NUM_ANALOG_OUTPUTS (0u)
#define ADC_RESOLUTION (12u)

#define PIN_VBAT_SENSE (26u)
#define SENSE_1V1 (28u)
#define SENSE_VBUS (12u)

#define RTC_ALARM (13u)

// LED_BUILTIN
#define PIN_LED (64u)
#define LED_BUILTIN PIN_LED

#define PIN_LED0 (0u)
#define PIN_LED1 (1u)
#define PIN_LED2 (2u)
#define PIN_LED3 (3u)

// SPI
#define PIN_EPAPER_BUSY (16u)
#define PIN_EPAPER_CS (17u)
#define PIN_SPI0_SCK (18u)
#define PIN_SPI0_MOSI (19u)
#define PIN_SPI0_MISO (31)
#define PIN_SPI0_DC (20u)
#define PIN_SPI0_RESET (21u)
#define PIN_SPI0_SS PIN_EPAPER_CS

// Wire
#define PIN_WIRE0_SDA (4u)
#define PIN_WIRE0_SCL (5u)
#define I2C_POWER_EN (27u)
#define RTC_ADDR (0x51u)

#define SERIAL_HOWMANY (0u)
#define SPI_HOWMANY (1u)
#define WIRE_HOWMANY (1u)

// No SPI

#define PIN_SERIAL1_TX (31)
#define PIN_SERIAL1_RX (31)
#define PIN_SERIAL2_TX (31)
#define PIN_SERIAL2_RX (31)

// PSRAM
#define RP2350_PSRAM_CS (8u)
#define RP2350_PSRAM_MAX_SCK_HZ (109 * 1000 * 1000)

#define PICO_RP2350A 1

static const uint8_t BUTTON_A = (7u);
static const uint8_t BUTTON_B = (9u);
static const uint8_t BUTTON_C = (10u);
static const uint8_t BUTTON_UP = (11u);
static const uint8_t BUTTON_DOWN = (6u);

static const uint8_t LED0 = PIN_LED0;
static const uint8_t LED1 = PIN_LED1;
static const uint8_t LED2 = PIN_LED2;
static const uint8_t LED3 = PIN_LED3;

static const uint8_t BUTTON_RESET = (14u);
static const uint8_t BUTTON_INT = (15u);
static const uint8_t BUTTON_HOME = (22u); // aka BOOT
