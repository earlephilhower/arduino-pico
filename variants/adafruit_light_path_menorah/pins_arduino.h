#pragma once

// Use the board's VID/PID with the Adafruit TinyUSB stack as well.
#ifndef USB_VID
#define USB_VID USBD_VID
#endif
#ifndef USB_PID
#define USB_PID USBD_PID
#endif

// No discrete LED.
#define PIN_LED (31u)

// The front and rear chains share DIN and mirror 76 logical pixels.
#define PIN_NEOPIXEL (12u)
#define NUM_NEOPIXEL (76u)
// Active high; keep DIN low when enabling or disabling LED power.
#define NEOPIXEL_POWER (9u)

// Active low; configure both buttons with INPUT_PULLUP.
#define PIN_BUTTON_NIGHT (16u)
#define PIN_BUTTON_SCENE (17u)

// Switched battery voltage through a 100k/100k divider (multiply by 2).
#define PIN_VOLTAGE_MONITOR (29u)
// Open-drain: INPUT_PULLUP reads HIGH for USB, LOW for battery.
#define PIN_USB_SELECTED (0u)

// UARTs are not pinned out.
#define PIN_SERIAL1_TX (31u)
#define PIN_SERIAL1_RX (31u)
#define PIN_SERIAL2_TX (31u)
#define PIN_SERIAL2_RX (31u)

// SPI is not pinned out.
#define PIN_SPI0_MISO (31u)
#define PIN_SPI0_MOSI (31u)
#define PIN_SPI0_SCK (31u)
#define PIN_SPI0_SS (31u)
#define PIN_SPI1_MISO (31u)
#define PIN_SPI1_MOSI (31u)
#define PIN_SPI1_SCK (31u)
#define PIN_SPI1_SS (31u)

// Wire uses I2C1 on the STEMMA QT connector.
#define PIN_WIRE0_SDA (18u)
#define PIN_WIRE0_SCL (19u)
#define __WIRE0_DEVICE i2c1

// Wire1 is not pinned out.
#define PIN_WIRE1_SDA (31u)
#define PIN_WIRE1_SCL (31u)
#define __WIRE1_DEVICE i2c0

#define SERIAL_HOWMANY (0u)
#define SPI_HOWMANY (0u)
#define WIRE_HOWMANY (1u)

#include "../generic/common.h"
