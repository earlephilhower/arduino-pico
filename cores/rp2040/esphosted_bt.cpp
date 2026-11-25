/*
    esphosted_bt.cpp - Bluetooth over an ESP-Hosted (ESP32-C6) SPI link

    BTstack HCI transport + run loop for boards whose Bluetooth controller
    is an ESP32 co-processor running esp-hosted-fg, reached through the
    ESPHost library's HCI channel (CEspControl::sendHciPacket/getHciRx).

    Design notes:
    - The ESPHost driver multiplexes WiFi, control and HCI over one SPI
      link.  Frames are only exchanged when someone calls
      CEspControl::communicateWithEsp(); on the WiFi path that happens from
      the DATA_READY GPIO interrupt (LwipIntfDev).  A BLE-only sketch has no
      such pump, so esphostedBtLoop() provides one from thread context and
      also delivers HCI frames to BTstack there — BTstack is never called
      from IRQ context.
    - pico-sdk's prebuilt liblwip-bt.a contains no BTstack run loop (only
      the async-context glue), so a minimal run loop is written here on top
      of the btstack_run_loop_base_* primitives, timed by millis() and
      serviced from esphostedBtLoop().  btstack_run_loop_execute() is never
      used; the Arduino main loop is the driver.  Verified: advertising
      reaches the air (bluetoothctl scan sees the device) and BTstack
      timers fire from the pump.
      Task 7 (FreeRTOS): this run loop is single-threaded by design — the
      FreeRTOS build must either run the pump from one dedicated task (all
      BTstack calls stay on it) or add locking around esphostedBtLoop() and
      every BTstack entry point, and fix BluetoothLock's cyw43-based
      implementation which is unusable without a CYW43 chip.
    - IRQ-context invariant (Review Focus 2): no BTstack call ever happens
      from the SPI GPIO interrupt.  In a BLE-only build the DATA_READY
      interrupt is not even attached (only LwipIntfDev attaches it); HCI
      frames are popped and delivered to BTstack exclusively from
      esphostedBtLoop() in thread context.  WiFi coexistence (Task 6) must
      keep the rxHciQueue push/pop race-free.
    - The ESPHost callback registry keeps one callback per event, so this
      module owns the ESP init-event callback for the whole build and the
      WiFi driver delegates bring-up to esphostedLinkBringUp().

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

#include "esphosted_bt.h"

#ifdef ESPHOST_BT

#include <Arduino.h>
#include <string.h>

// Core sources are not given the library include paths, so reach the ESPHost
// driver through a relative path (same pattern as sdkoverride/).  The ESPHost
// library is pulled into the link by a textual include in the BLE library
// (see libraries/BLE/src/BLE.cpp); the WiFi driver already depends on it.
#include "../../libraries/ESPHost/src/CEspControl.h"

// ---------------------------------------------------------------------------
// ESP-Hosted link bring-up (shared with the WiFi driver)
// ---------------------------------------------------------------------------

static volatile bool s_linkUp = false;

static int esphostedInitEventCb(CCtrlMsgWrapper *resp) {
    (void) resp;
    s_linkUp = true;
    return ESP_CONTROL_OK;
}

bool esphostedLinkBringUp(void) {
    if (s_linkUp) {
        return true;
    }
    // CEspCbk keeps a single callback per event: the init-event slot belongs
    // to this module whenever ESPHOST_BT is defined.
    CEspControl::getInstance().listenForInitEvent(esphostedInitEventCb);
    if (CEspControl::getInstance().initSpiDriver() != 0) {
        return false;
    }
    uint32_t start = millis();
    while (!s_linkUp && (millis() - start < 10000)) {
        CEspControl::getInstance().communicateWithEsp();
        delay(100);
    }
    return s_linkUp;
}

#endif // ESPHOST_BT

#if defined(ESPHOST_BT) && (defined(ENABLE_BLE) || defined(ENABLE_CLASSIC))

#include <btstack.h>
#include <btstack_tlv_none.h>
#include <ble/le_device_db_tlv.h>

// ---------------------------------------------------------------------------
// BTstack HCI transport
// ---------------------------------------------------------------------------

static void (*s_packetHandler)(uint8_t packet_type, uint8_t *packet, uint16_t size) = nullptr;

// BTstack requires HCI_INCOMING_PRE_BUFFER_SIZE bytes of writable space in
// front of the packet it is handed (hci.c prepends its own header to ACL
// frames), same contract the CYW43 transport honors.
static uint8_t s_rxBuffer[HCI_INCOMING_PRE_BUFFER_SIZE + HCI_INCOMING_PACKET_BUFFER_SIZE] __attribute__((aligned(4)));

static void esphostedTransportInit(const void *transport_config) {
    (void) transport_config;
}

static int esphostedTransportOpen(void) {
    // The link is already up: esphostedBtInit() ran esphostedLinkBringUp()
    // before hci_init().  The C6 firmware initializes its BT controller at
    // boot, so there is nothing else to open.
    return 0;
}

static int esphostedTransportClose(void) {
    return 0;
}

static void esphostedTransportRegisterPacketHandler(void (*handler)(uint8_t packet_type, uint8_t *packet, uint16_t size)) {
    s_packetHandler = handler;
}

static int esphostedTransportSendPacket(uint8_t packet_type, uint8_t *packet, int size) {
    // BTstack passes the H4 packet type separately from the bare HCI packet;
    // the ESPHost HCI channel takes exactly that (the type travels in the
    // frame header, see the framing notes in CEspControl::sendHciPacket).
    // sendHciPacket only queues: the bytes go out on the next
    // communicateWithEsp() from esphostedBtLoop().  Flow control stays
    // BTstack's job (ACL credits from HCI_Reset), like the CYW43 transport,
    // so can_send_packet_now stays NULL.
    int rv = CEspControl::getInstance().sendHciPacket(packet_type, packet, (uint16_t) size);
    return rv == ESP_CONTROL_OK ? 0 : -1;
}

static const hci_transport_t s_transport = {
    /* const char * name; */                                        "ESPHOSTED",
    /* void   (*init) (const void *transport_config); */            &esphostedTransportInit,
    /* int    (*open)(void); */                                     &esphostedTransportOpen,
    /* int    (*close)(void); */                                    &esphostedTransportClose,
    /* void   (*register_packet_handler)(void (*)(...)); */         &esphostedTransportRegisterPacketHandler,
    /* int    (*can_send_packet_now)(uint8_t packet_type); */       NULL,
    /* int    (*send_packet)(...); */                               &esphostedTransportSendPacket,
    /* int    (*set_baudrate)(uint32_t baudrate); */                NULL,
    /* void   (*reset_link)(void); */                               NULL,
    /* void   (*set_sco_config)(...); */                            NULL,
};

const hci_transport_t *hci_transport_esphosted_instance(void) {
    return &s_transport;
}

// ---------------------------------------------------------------------------
// Minimal BTstack run loop (no-OS, polled from esphostedBtLoop)
// ---------------------------------------------------------------------------

static void rlInit(void) {
    btstack_run_loop_base_init();
}
static void rlAddDataSource(btstack_data_source_t *data_source) {
    btstack_run_loop_base_add_data_source(data_source);
}
static bool rlRemoveDataSource(btstack_data_source_t *data_source) {
    return btstack_run_loop_base_remove_data_source(data_source);
}
static void rlEnableDataSourceCallbacks(btstack_data_source_t *data_source, uint16_t callbacks) {
    btstack_run_loop_base_enable_data_source_callbacks(data_source, callbacks);
}
static void rlDisableDataSourceCallbacks(btstack_data_source_t *data_source, uint16_t callbacks) {
    btstack_run_loop_base_disable_data_source_callbacks(data_source, callbacks);
}
static void rlSetTimer(btstack_timer_source_t *ts, uint32_t timeout_in_ms) {
    ts->timeout = millis() + timeout_in_ms + 1;
}
static void rlAddTimer(btstack_timer_source_t *timer) {
    btstack_run_loop_base_add_timer(timer);
}
static bool rlRemoveTimer(btstack_timer_source_t *timer) {
    return btstack_run_loop_base_remove_timer(timer);
}
static void rlExecute(void) {
    // Not used: the Arduino main loop drives esphostedBtLoop() instead of
    // BTstack owning the thread.  Run the pump anyway if something insists.
    while (true) {
        esphostedBtLoop();
        delay(1);
    }
}
static void rlDumpTimer(void) {
    btstack_run_loop_base_dump_timer();
}
static uint32_t rlGetTimeMs(void) {
    return millis();
}
static void rlPollDataSourcesFromIRQ(void) {
    // Never called: HCI delivery and run-loop servicing happen in thread
    // context only (esphostedBtLoop), never from the SPI GPIO interrupt.
}
static void rlExecuteOnMainThread(btstack_context_callback_registration_t *callback_registration) {
    btstack_run_loop_base_add_callback(callback_registration);
}
static void rlTriggerExit(void) {
    // rlExecute() is never used, nothing to exit.
}

static const btstack_run_loop_t s_runLoop = {
    &rlInit,
    &rlAddDataSource,
    &rlRemoveDataSource,
    &rlEnableDataSourceCallbacks,
    &rlDisableDataSourceCallbacks,
    &rlSetTimer,
    &rlAddTimer,
    &rlRemoveTimer,
    &rlExecute,
    &rlDumpTimer,
    &rlGetTimeMs,
    &rlPollDataSourcesFromIRQ,
    &rlExecuteOnMainThread,
    &rlTriggerExit,
};

// ---------------------------------------------------------------------------
// Public entry points
// ---------------------------------------------------------------------------

static bool s_btInited = false;

void esphostedBtInit(void) {
    if (s_btInited) {
        return;
    }
    if (!esphostedLinkBringUp()) {
        return; // retry on the next call
    }
    btstack_memory_init();
    // Bonding-key storage: on Pico W this is configured by
    // btstack_cyw43_init() (flash-backed TLV); nothing does it for an
    // ESP-Hosted controller, and the LE security manager's IRK lookup
    // dereferences the unset device-db storage on the first connection
    // (hard fault).  The "none" TLV is a RAM-less no-op store: the device
    // db stays empty and bonds do not survive a reboot (a LittleFS-backed
    // TLV can replace it later).
    le_device_db_tlv_configure(btstack_tlv_none_init_instance(), NULL);
    btstack_run_loop_init(&s_runLoop);
    hci_init(hci_transport_esphosted_instance(), NULL);
    // No hci_set_chipset(): the C6 runs a standard LE controller, the default
    // (NULL) chipset needs no vendor-specific power-on commands.
    s_btInited = true;
}

void esphostedBtLoop(void) {
    if (!s_btInited) {
        return;
    }
    // 1. SPI pump: flush queued HCI/control TX, store RX frames in queues.
    CEspControl::getInstance().communicateWithEsp();

    // 2. Deliver HCI frames to BTstack (thread context, never from IRQ).
    if (s_packetHandler) {
        uint8_t pktType = 0;
        uint16_t len;
        while ((len = CEspControl::getInstance().getHciRx(pktType,
                       &s_rxBuffer[HCI_INCOMING_PRE_BUFFER_SIZE],
                       HCI_INCOMING_PACKET_BUFFER_SIZE)) > 0) {
            s_packetHandler(pktType, &s_rxBuffer[HCI_INCOMING_PRE_BUFFER_SIZE], len);
        }
    }

    // 3. Service the run loop: data sources, deferred callbacks, timers.
    btstack_run_loop_base_poll_data_sources();
    btstack_run_loop_base_execute_callbacks();
    btstack_run_loop_base_process_timers(millis());
}

#endif // ESPHOST_BT && (ENABLE_BLE || ENABLE_CLASSIC)
