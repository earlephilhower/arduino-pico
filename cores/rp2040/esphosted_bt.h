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
    Driver hooks the ESPHost library registers at link time (see
    libraries/ESPHost/src/EsphostedBtGlue.cpp).  The core must not reference
    CEspControl directly: a sketch using neither WiFi nor BLE never links the
    ESPHost library, and a hard reference there would break its link.  The
    glue object is pulled in (and registers itself) by BLE.begin() and by the
    WiFi driver's initHW(), i.e. exactly when the driver is present.
*/
typedef struct esphostedHciOps {
    /** Idempotent link bring-up: true once the ESP init-event handshake done */
    bool (*bringUp)(void);
    /** One SPI pump: flush queued TX frames, store RX frames in queues */
    void (*pump)(void);
    /** Queue one H4 HCI packet (type + bare packet); 0 on success */
    int (*sendHci)(uint8_t packetType, uint8_t *packet, uint16_t size);
    /** Pop one received HCI frame; returns packet length, 0 when empty */
    uint16_t (*getHciRx)(uint8_t *packetType, uint8_t *buf, uint16_t bufsize);
} esphostedHciOps;

/**
    Register the driver hooks (called by the ESPHost library glue; last
    registration wins, all registrations are identical).
*/
void esphostedBtRegisterOps(const esphostedHciOps *ops);

/**
    Pull the ESPHost library's BT glue into the link and register it.  Call
    from any entry point that needs the ESP-Hosted link (BLE.begin, WiFi
    driver init); without a call site the glue -- and with it the whole
    ESPHost driver -- stays out of sketches that use neither.
*/
void esphostedBtGlueInstall(void);

/**
    Idempotent ESP-Hosted link bring-up: SPI driver init + control handshake.
    Owns the single-slot ESP init-event callback for the whole build; the WiFi
    driver (ESPHostLwIP::initHW) delegates here too, so whichever of WiFi and
    Bluetooth initializes first brings the link up and the other rides on it.
    Returns true once the link is up. No teardown is supported.
*/
bool esphostedLinkBringUp(void);

#ifdef __FREERTOS
/**
    Recursive link lock, FreeRTOS builds.  The core's LWIPMutex is a no-op
    under FreeRTOS (lwIP is thread-confined to its own task there), but the
    ESP-Hosted SPI link and its message queues are entered from several
    tasks: the Arduino task (esphostedBtLoop, the public BLE API through
    BluetoothLock, link bring-up) and the LWIP task (the driver's
    handlePackets/linkoutput and the lwIP background pump when it services
    BTstack).  One recursive mutex covers them all: the LwipIntfDev
    constructor adopts it as its hardware mutex when ESPHOST_BT is defined,
    so a single lock serializes every driver pass.  Recursive because BTstack
    callbacks re-enter the transport (sendHci) and BluetoothLock while a
    servicing pass holds it.  (Task-owned recursion is essential here: the
    Arduino, LWIP and USB tasks are all pinned to core 0, so a pico
    recursive_mutex -- which tracks ownership per CORE -- would let two of
    them into the driver at once.)

    Constraint inherited from the Pico W background-context model: a BLE
    callback running inside the background pump must not call blocking WiFi
    APIs (they post work to the LWIP task, which is the task running the
    callback).

    esphostedBtMutex() returns the FreeRTOS SemaphoreHandle_t (created on
    first use; every first use is on the Arduino task before the LWIP task
    can reach the driver).  esphostedBtLock/Unlock are no-ops until then.
*/
void *esphostedBtMutex(void);
void esphostedBtLock(void);
void esphostedBtUnlock(void);
#endif

#if defined(ENABLE_BLE) || defined(ENABLE_CLASSIC)

/**
    One-time BTstack bring-up: esphostedLinkBringUp(), then the BTstack run
    loop and hci_init() with the ESP-Hosted HCI transport. Call before any
    hci_power_control() (BLEClass::begin / BluetoothHCI::begin do this).
    Returns true when BTstack is initialized; false if the ESP-Hosted link
    did not come up (callers must not touch BTstack then).
*/
bool esphostedBtInit(void);

/**
    Thread-context pump: services the ESP-Hosted SPI link, delivers queued
    HCI frames to BTstack and runs the BTstack run loop (timers, deferred
    callbacks). Called from __loop() and from any busy-wait that must make
    HCI progress (e.g. BLE.begin()'s wait-for-address loop). No-op until
    esphostedBtInit() has run.
*/
void esphostedBtLoop(void);

/**
    True once esphostedBtInit() has brought up the stack -- lets delay()
    choose between a plain sleep and pump-sliced sleeps.
*/
bool esphostedBtActive(void);

/**
    BTstack HCI transport vtable for the ESP-Hosted link (used internally by
    esphostedBtInit; exposed for tests).
*/
const hci_transport_t *hci_transport_esphosted_instance(void);

#else // ESPHOST_BT without BTstack: keep the __loop/begin hooks compiling
// (esphostedBtGlueInstall is declared above for all ESPHOST_BT builds; the
// glue object itself is linked via the WiFi driver in that configuration)

static inline bool esphostedBtInit(void) {
    return true;
}
static inline void esphostedBtLoop(void) {}
static inline bool esphostedBtActive(void) {
    return false;
}

#endif // ENABLE_BLE || ENABLE_CLASSIC

#else // !ESPHOST_BT: no-ops so unguarded call sites compile away

static inline bool esphostedBtInit(void) {
    return true;
}
static inline void esphostedBtLoop(void) {}
static inline void esphostedBtGlueInstall(void) {}
static inline bool esphostedBtActive(void) {
    return false;
}

#endif // ESPHOST_BT

#ifdef __cplusplus
}
#endif
