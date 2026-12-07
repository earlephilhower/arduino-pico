/*
    esphosted_bt.cpp - Bluetooth over an ESP-Hosted (ESP32-C6) SPI link

    BTstack HCI transport + run loop for boards whose Bluetooth controller
    is an ESP32 co-processor running esp-hosted-fg, reached through the
    ESPHost library's HCI channel (CEspControl::sendHciPacket/getHciRx).

    Design notes:
    - The ESPHost driver multiplexes WiFi, control and HCI over one SPI
      link.  Frames are only exchanged when someone calls
      CEspControl::communicateWithEsp(); on the WiFi path that happens from
      the DATA_READY GPIO interrupt (LwipIntfDev) and from the lwIP_Ethernet
      background pump (low-priority IRQ).  A BLE-only sketch has no such
      pump, so esphostedBtLoop() provides one from thread context.  When
      lwIP_Ethernet is linked, esphostedBtInit() additionally registers the
      same servicing pass with the background pump, so BLE keeps flowing
      while user code blocks inside WiFiClient calls — the same model the
      CYW43 background async context provides on Pico W (BTstack and user
      BLE callbacks may therefore run in the low-priority background IRQ;
      BluetoothLock serializes the main thread against it).
    - pico-sdk's prebuilt liblwip-bt.a contains no BTstack run loop (only
      the async-context glue), so a minimal run loop is written here on top
      of the btstack_run_loop_base_* primitives, timed by millis() and
      serviced from esphostedBtLoop()/the background pump.
      btstack_run_loop_execute() is never used; the Arduino main loop is the
      driver.  Verified: advertising reaches the air (bluetoothctl scan sees
      the device) and BTstack timers fire from the pump.
      Task 7 (FreeRTOS): the background pump does not exist there (the LWIP
      task polls instead); the FreeRTOS build must run the pump from one
      dedicated task or add locking around esphostedBtLoop() and every
      BTstack entry point, and fix BluetoothLock's cyw43-based
      implementation which is unusable without a CYW43 chip.
    - Locking invariant: every pass over the link + BTstack (main-thread
      esphostedBtLoop, background pump, and the public API via
      BluetoothLock/transport) holds LWIPMutex, so the DATA_READY GPIO
      interrupt (which pumps the same link/queues but never enters BTstack)
      is the only other context touching CEspControl, and __inLWIP defers it
      while any of those run.  In a BLE-only build the DATA_READY interrupt
      is not even attached (only LwipIntfDev attaches it).
    - The ESPHost callback registry keeps one callback per event, so the
      ESPHost library's glue (EsphostedBtGlue.cpp) owns the ESP init-event
      callback for the whole build; the core reaches the driver only through
      the ops table the glue registers (esphostedBtRegisterOps), and the
      WiFi driver delegates bring-up to esphostedLinkBringUp().  Keeping
      CEspControl out of the core is what lets a sketch that uses neither
      WiFi nor BLE link without the ESPHost library.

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
#include <functional>

// Link-access serialization convention (WiFi+BLE coexistence):
// With WiFi up, the DATA_READY GPIO interrupt and the lwIP_Ethernet
// background pump touch the very same SPI link, queues and message routing
// that esphostedBtLoop() drives from thread context.  The rx/tx queues are
// plain std::queue, so these contexts must never be inside the driver at
// once.  The rule is the core's LWIPMutex: while held, __inLWIP makes the
// GPIO IRQ defer its work (and it re-fires when released); the background
// pump sets __inLWIP around its pass (LwipEthernet.cpp) and runs under the
// async-context lock that LWIPMutex also takes (recursive, so BTstack
// callbacks re-entering the transport or BluetoothLock are fine).  With the
// WiFi library absent the weak ethernet_arch_lwip_* hooks fall back to a
// plain recursive mutex, so BLE-only builds pay nothing.
// Under FreeRTOS the model changes: the packet handler runs in the LWIP
// task (not the IRQ) and LWIPMutex is a no-op, so the guard is the core's
// shared recursive BT/link mutex instead (see esphosted_bt.h); the lwIP
// driver adopts the same mutex as its hardware lock.
#include "lwip_wrap.h"

#ifdef __FREERTOS
#include "FreeRTOS.h"
#include "semphr.h"

static SemaphoreHandle_t s_btLinkMutex = nullptr;

void *esphostedBtMutex(void) {
    if (!s_btLinkMutex) {
        s_btLinkMutex = xSemaphoreCreateRecursiveMutex();
    }
    return s_btLinkMutex;
}

void esphostedBtLock(void) {
    if (s_btLinkMutex) {
        xSemaphoreTakeRecursive(s_btLinkMutex, portMAX_DELAY);
    }
}

void esphostedBtUnlock(void) {
    if (s_btLinkMutex) {
        xSemaphoreGiveRecursive(s_btLinkMutex);
    }
}

// RAII guard over the shared BT/link lock (FreeRTOS).
class EsphostedBtGuard {
public:
    EsphostedBtGuard() {
        esphostedBtLock();
    }
    ~EsphostedBtGuard() {
        esphostedBtUnlock();
    }
};
#else
// no-OS: the LWIPMutex convention described above.
typedef LWIPMutex EsphostedBtGuard;
#endif

// ---------------------------------------------------------------------------
// Driver hooks (registered by the ESPHost library's glue object)
// ---------------------------------------------------------------------------

static const esphostedHciOps *s_ops = nullptr;

void esphostedBtRegisterOps(const esphostedHciOps *ops) {
    s_ops = ops;
}

bool esphostedLinkBringUp(void) {
#ifdef __FREERTOS
    // Create the shared link lock before bring-up takes it (belt & braces:
    // the LwipIntfDev constructor already adopts/creates it whenever the
    // WiFi driver is linked).
    esphostedBtMutex();
#endif
    // Without the glue registered (no ESPHost library in the link) there is
    // no link to bring up; callers treat false as "Bluetooth unavailable".
    return s_ops && s_ops->bringUp();
}

// Background servicing hook (lwIP_Ethernet pump, low-priority IRQ context --
// the same model the CYW43 async background context uses on Pico W).  Weak:
// a BLE-only build links no lwIP_Ethernet, then esphostedBtLoop() from the
// main loop is the only servicing point.
extern int __addEthernetPacketHandler(std::function<void(void)>) __attribute__((weak));

static int s_bgHandlerId = -1;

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
    // sendHci only queues: the bytes go out on the next pump from
    // esphostedBtService().  Flow control stays BTstack's job (ACL credits
    // from HCI_Reset), like the CYW43 transport, so can_send_packet_now
    // stays NULL.
    // The TX queue is shared with the WiFi stack (and its DATA_READY IRQ
    // pump), so the push runs under the link lock (see file header).
    if (!s_ops) {
        return -1;
    }
    EsphostedBtGuard g;
    return s_ops->sendHci(packet_type, packet, (uint16_t) size);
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
    // Not used: data sources are polled in every esphostedBtService() pass.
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

static void esphostedBtService(void);

bool esphostedBtInit(void) {
    if (s_btInited) {
        return true;
    }
    // BLE-only builds never run lwip_init(), which is where the core
    // normally initializes __lwipMutex -- the LWIPMutex fallback uses it,
    // and bring-up below already takes LWIPMutex.
    recursive_mutex_init(&__lwipMutex);
    if (!esphostedLinkBringUp()) {
        return false; // retry on the next call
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
    // With WiFi linked, also service BTstack from the lwIP/ESPHost background
    // pump so BLE keeps flowing while user code blocks in WiFiClient calls
    // (Pico W gets this from the cyw43 background async context).
    if (__addEthernetPacketHandler && s_bgHandlerId < 0) {
        s_bgHandlerId = __addEthernetPacketHandler([]() {
            esphostedBtService();
        });
    }
    s_btInited = true;
    return true;
}

// One full servicing pass: pump the SPI link, deliver HCI frames to BTstack,
// run the BTstack run loop.  The whole pass runs under the link lock (no-OS:
// LWIPMutex -- the async-context lock the lwIP/ESPHost background pump also
// holds, plus __inLWIP which defers the SPI DATA_READY GPIO interrupt;
// FreeRTOS: the shared recursive BT/link mutex the lwIP driver adopts as
// its hardware lock); it is recursive, so BTstack callbacks re-entering the
// transport (sendHciPacket) or the public BLE API (BluetoothLock) are fine.
// Same-task recursion detection for esphostedBtService().
#ifdef __FREERTOS
static TaskHandle_t s_serviceOwner = nullptr;
static inline TaskHandle_t __btServiceOwnerHere(void) {
    return xTaskGetCurrentTaskHandle();
}
#else
static bool s_serviceOwner = false;
static inline bool __btServiceOwnerHere(void) {
    return true;
}
#endif

static void esphostedBtService(void) {
    if (!s_ops) {
        return;
    }
    // Re-entrancy guard for same-task recursion: BTstack packet handlers and
    // run-loop callbacks may run user code that calls delay()/yield(), which
    // also pump the link (see cores/rp2040/delay.cpp).  Servicing twice on
    // one stack would re-enter BTstack mid-dispatch.  Cross-task concurrency
    // (Arduino task vs the lwIP background pump) stays serialized by the
    // recursive link lock, which the caller cannot be holding here anyway
    // mid-service... it can: it is recursive.  So the owner check, not the
    // mutex, is what stops this task.
    if (s_serviceOwner == __btServiceOwnerHere()) {
        return;
    }
    s_serviceOwner = __btServiceOwnerHere();
    EsphostedBtGuard g;
    // 1. SPI pump: flush queued HCI/control TX, store RX frames in queues.
    s_ops->pump();

    // 2. Deliver HCI frames to BTstack.  The rxHciQueue pop races the
    //    DATA_READY IRQ's push; the link lock above excludes it.
    if (s_packetHandler) {
        uint8_t pktType = 0;
        uint16_t len;
        do {
            len = s_ops->getHciRx(&pktType,
                                  &s_rxBuffer[HCI_INCOMING_PRE_BUFFER_SIZE],
                                  HCI_INCOMING_PACKET_BUFFER_SIZE);
            if (len > 0) {
                s_packetHandler(pktType, &s_rxBuffer[HCI_INCOMING_PRE_BUFFER_SIZE], len);
            }
        } while (len > 0);
    }

    // 3. Service the run loop: data sources, deferred callbacks, timers.
    btstack_run_loop_base_poll_data_sources();
    btstack_run_loop_base_execute_callbacks();
    btstack_run_loop_base_process_timers(millis());
    s_serviceOwner = static_cast<decltype(s_serviceOwner)>(0);  // release ownership
}

void esphostedBtLoop(void) {
    if (!s_btInited) {
        return;
    }
    esphostedBtService();
}

bool esphostedBtActive(void) {
    return s_btInited;
}

#endif // ESPHOST_BT && (ENABLE_BLE || ENABLE_CLASSIC)
