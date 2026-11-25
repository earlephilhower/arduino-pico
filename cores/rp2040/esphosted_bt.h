/*
    esphosted_bt.h - Bluetooth over an ESP-Hosted (ESP32-C6) SPI link

    Build glue for boards whose WiFi/BT co-processor is an ESP32 running
    esp-hosted-fg, driven by the ESPHost library:
      ESPHOST_BT              - board menu: the ESP-Hosted link also carries
                                Bluetooth HCI (see the esp_hosted menu option)
      ENABLE_BLE/ENABLE_CLASSIC - ipbtstack menu: BTstack is linked

    When ESPHOST_BT is not defined the Bluetooth entry points compile away
    to no-ops, so call sites (core __loop, BLE.begin, BluetoothHCI.begin)
    need no preprocessor guards of their own.

    Copyright (c) 2026 Pontus Oldberg

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Lesser General Public
    License as published by the Free Software Foundation; either
    version 2.1 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Lesser General Public License for more details.

    You should have received a copy of the GNU Lesser General Public
    License along with this library; if not, write to the Free Software
    Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
*/

#pragma once

#include <stdint.h>

#if defined(ESPHOST_BT) && (defined(ENABLE_BLE) || defined(ENABLE_CLASSIC))
#include <hci_transport.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if defined(ESPHOST_BT)

/**
 * Idempotent ESP-Hosted link bring-up: SPI driver init + control handshake.
 * Owns the single-slot ESP init-event callback for the whole build; the WiFi
 * driver (ESPHostLwIP::initHW) delegates here too, so whichever of WiFi and
 * Bluetooth initializes first brings the link up and the other rides on it.
 * Returns true once the link is up. No teardown is supported.
 */
bool esphostedLinkBringUp(void);

#if defined(ENABLE_BLE) || defined(ENABLE_CLASSIC)

/**
 * One-time BTstack bring-up: esphostedLinkBringUp(), then the BTstack run
 * loop and hci_init() with the ESP-Hosted HCI transport. Call before any
 * hci_power_control() (BLEClass::begin / BluetoothHCI::begin do this).
 */
void esphostedBtInit(void);

/**
 * Thread-context pump: services the ESP-Hosted SPI link, delivers queued
 * HCI frames to BTstack and runs the BTstack run loop (timers, deferred
 * callbacks). Called from __loop() and from any busy-wait that must make
 * HCI progress (e.g. BLE.begin()'s wait-for-address loop). No-op until
 * esphostedBtInit() has run.
 */
void esphostedBtLoop(void);

/**
 * BTstack HCI transport vtable for the ESP-Hosted link (used internally by
 * esphostedBtInit; exposed for tests).
 */
const hci_transport_t *hci_transport_esphosted_instance(void);

#else // ESPHOST_BT without BTstack: keep the __loop/begin hooks compiling

static inline void esphostedBtInit(void) {}
static inline void esphostedBtLoop(void) {}

#endif // ENABLE_BLE || ENABLE_CLASSIC

#else // !ESPHOST_BT: no-ops so unguarded call sites compile away

static inline void esphostedBtInit(void) {}
static inline void esphostedBtLoop(void) {}

#endif // ESPHOST_BT

#ifdef __cplusplus
}
#endif
