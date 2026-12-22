#pragma once

// Pin definitions taken from:
//    RAK definition: https://github.com/RAKWireless/RAK-RP-Arduino/
//    RAK datasheet: https://docs.rakwireless.com/Product-Categories/WisDuo/RAK11300-Module/Datasheet/#overview
//    Internal wiring of SX1262 module: https://forum.rakwireless.com/t/rak11300-pinout-rp2040-to-sx1262/8414/

// RAK's libraries and WisBlock examples test for this to detect the board
#define _VARIANT_RAK11300_

// LEDs on the RAK11310 WisBlock Core: green and blue
#define PIN_LED1       (23u)
#define PIN_LED2       (24u)
#define LED_GREEN      PIN_LED1
#define LED_BLUE       PIN_LED2
#define LED_CONN       PIN_LED2
#define PIN_LED        LED_GREEN

// WisBlock pin names, as RAK's examples and libraries use them
#define WB_IO1         (6u)
#define WB_IO2         (22u)
#define WB_IO3         (7u)
#define WB_IO4         (28u)
#define WB_IO5         (9u)
#define WB_IO6         (8u)
#define WB_A0          (26u)
#define WB_A1          (27u)

// Serial
#define PIN_SERIAL1_TX (0u)
#define PIN_SERIAL1_RX (1u)

// On the RP2040, GPIO4 can only be UART1 TX and GPIO5 UART1 RX
#define PIN_SERIAL2_TX (4u)
#define PIN_SERIAL2_RX (5u)

// SPI
#define PIN_SPI0_MISO  (16u)
#define PIN_SPI0_MOSI  (19u)
#define PIN_SPI0_SCK   (18u)
#define PIN_SPI0_SS    (17u)

// Hardwired to SX1262 Radio
#define PIN_SPI1_MISO  (12u)
#define PIN_SPI1_MOSI  (11u)
#define PIN_SPI1_SCK   (10u)
#define PIN_SPI1_SS    (13u)
// Reset / NReset PIN
#define PIN_SX1262_NRESET   (14u)
// Busy / GPIO PIN
#define PIN_SX1262_BUSY     (15u)
// DIO1 / IRQ PIN
#define PIN_SX1262_DIO1     (29u)
// Antenna Switch power control
#define PIN_SX1262_ANT_PWR  (25u)

// Wire
#define __WIRE0_DEVICE i2c1
#define PIN_WIRE0_SDA  (2u)
#define PIN_WIRE0_SCL  (3u)

#define __WIRE1_DEVICE i2c0
#define PIN_WIRE1_SDA  (20u)
#define PIN_WIRE1_SCL  (21u)

#define SERIAL_HOWMANY (2u)
#define SPI_HOWMANY    (2u)
#define WIRE_HOWMANY   (2u)

#include "../generic/common.h"
