/*
    LwipEthernet.cpp

    Handles the async context for wired Ethernet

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

#include <LwipEthernet.h>
#include <lwip_wrap.h>
#include <lwip/timeouts.h>
#include <lwip/dns.h>
#include <pico/mutex.h>
#if defined(PICO_CYW43_SUPPORTED)
#include <pico/cyw43_arch.h>
#endif

#if defined(__FREERTOS)
#include <pico/async_context_freertos.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
static SemaphoreHandle_t _lwip_ethernet_mutex;
static TaskHandle_t _ethernetTask = nullptr;
static void ethernetTask(void *param);
#else
#include <pico/async_context_threadsafe_background.h>
static async_context_threadsafe_background_t lwip_ethernet_async_context;

static async_context_t *lwip_ethernet_init_default_async_context(void) {
    async_context_threadsafe_background_config_t config = async_context_threadsafe_background_default_config();
    if (async_context_threadsafe_background_init(&lwip_ethernet_async_context, &config)) {
        return &lwip_ethernet_async_context.core;
    }
    return NULL;
}
// Async context that pumps the ethernet controllers
static async_when_pending_worker_t always_pending_update_timeout_worker;
static async_at_time_worker_t ethernet_timeout_worker;
static async_context_t *_context = nullptr;

#endif

#include <functional>
#include <map>

bool __ethernetContextInitted = false;

// Theoretically support multiple interfaces
static std::map<int, std::function<void(void)>> _handlePacketList;

void ethernet_arch_lwip_begin() {
    __startEthernetContext();
#ifdef __FREERTOS
    xSemaphoreTake(_lwip_ethernet_mutex, portMAX_DELAY);
#else
#if defined(PICO_CYW43_SUPPORTED)
    if (rp2040.isPicoW()) {
        // Lock the arch context directly: cyw43_arch_lwip_begin() goes through the driver's own context pointer, which
        // cyw43_arch_deinit() clears before it removes the lwIP workers (their timeout code runs this under lock): NULL dereference
        async_context_t *ctx = cyw43_arch_async_context();
        if (ctx) {
            async_context_acquire_lock_blocking(ctx);
        }
        return;
    }
#endif
    async_context_acquire_lock_blocking(_context);
#endif
}

void ethernet_arch_lwip_end() {
#ifdef __FREERTOS
    xSemaphoreGive(_lwip_ethernet_mutex);
#else
#if defined(PICO_CYW43_SUPPORTED)
    if (rp2040.isPicoW()) {
        async_context_t *ctx = cyw43_arch_async_context();
        if (ctx) {
            async_context_release_lock(ctx);
        }
        return;
    }
#endif
    async_context_release_lock(_context);
#endif
}

int __addEthernetPacketHandler(std::function<void(void)> _packetHandler) {
    static int id = 0xdead;
#ifdef __FREERTOS
    // Only create the task if we need to poll
    if (!_ethernetTask) {
        // The poll task only schedules: its work runs via lwip_callback(),
        // i.e. in the LWIP task, and its first sys_timeouts_sleeptime() is
        // a wrapped lwIP call.  Both need the LWIP task's queue, so make
        // sure it exists (idempotent; same early start as the cyw43 driver
        // and ESPHostLwIP::begin perform).
        extern void __startLWIPThread();
        __startLWIPThread();
        xTaskCreate(ethernetTask, "EthPoll", 256, nullptr, 1, &_ethernetTask);
    }
#endif
    ethernet_arch_lwip_begin();
    _handlePacketList.insert({id, _packetHandler});
    ethernet_arch_lwip_end();
    return id++;
}

void __removeEthernetPacketHandler(int id) {
    ethernet_arch_lwip_begin();
    _handlePacketList.erase(id);
    ethernet_arch_lwip_end();
}

#define GPIOSTACKSIZE 8
#if defined(PICO_RP2350) && !PICO_RP2350A // RP2350B
#define GPIOIRQREGS 6
#define GPIOIRQREGSINIT 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff
#else
#define GPIOIRQREGS 4
#define GPIOIRQREGSINIT 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff
#endif

static uint32_t gpioMaskStack[GPIOSTACKSIZE][GPIOIRQREGS];
static uint32_t gpioMask[GPIOIRQREGS] = {GPIOIRQREGSINIT};

void ethernet_arch_lwip_gpio_mask() {
    noInterrupts();
    memmove(gpioMaskStack[1], gpioMaskStack[0], GPIOIRQREGS * sizeof(uint32_t) * (GPIOSTACKSIZE - 1)); // Push down the stack
    io_bank0_irq_ctrl_hw_t *irq_ctrl_base = get_core_num() ? &io_bank0_hw->proc1_irq_ctrl : &io_bank0_hw->proc0_irq_ctrl;
    for (int i = 0; i < GPIOIRQREGS; i++) {
        gpioMaskStack[0][i] = irq_ctrl_base->inte[i];
        irq_ctrl_base->inte[i] = irq_ctrl_base->inte[i] & gpioMask[i];
    }
    interrupts();
}

void ethernet_arch_lwip_gpio_unmask() {
    noInterrupts();
    io_bank0_irq_ctrl_hw_t *irq_ctrl_base = get_core_num() ? &io_bank0_hw->proc1_irq_ctrl : &io_bank0_hw->proc0_irq_ctrl;
    for (int i = 0; i < GPIOIRQREGS; i++) {
        irq_ctrl_base->inte[i] = gpioMaskStack[0][i];
    }
    memmove(gpioMaskStack[0], gpioMaskStack[1],  GPIOIRQREGS * sizeof(uint32_t) * (GPIOSTACKSIZE - 1)); // Pop up the stack
    interrupts();
}

// To be called after IRQ is set, so we can just rad from the IOREG instead of duplicating the calculation
void __addEthernetGPIO(int pin) {
    int idx = pin / 8;
    int off = (pin % 8) * 4;
    gpioMask[idx] &= ~(0xf << off);
}

void __removeEthernetGPIO(int pin) {
    int idx = pin / 8;
    int off = (pin % 8) * 4;
    gpioMask[idx] |= 0xf << off;
}


static volatile bool _dns_lookup_pending = false;

static void _dns_found_callback(const char *name, const ip_addr_t *ipaddr, void *callback_arg) {
    (void) name;
    if (!_dns_lookup_pending) {
        return;
    }
    if (ipaddr) {
        *(IPAddress *)callback_arg = IPAddress(ipaddr);
    }
    _dns_lookup_pending = false; // resume hostByName
}

int hostByName(const char* aHostname, IPAddress& aResult, int timeout_ms) {
    ip_addr_t addr;
    aResult = static_cast<uint32_t>(0xffffffff);

    if (aResult.fromString(aHostname)) {
        // Host name is a IP address use it!
        return 1;
    }

#if LWIP_IPV4 && LWIP_IPV6
    err_t err = dns_gethostbyname_addrtype(aHostname, &addr, &_dns_found_callback, &aResult, LWIP_DNS_ADDRTYPE_DEFAULT);
#else
    err_t err = dns_gethostbyname(aHostname, &addr, &_dns_found_callback, &aResult);
#endif
    if (err == ERR_OK) {
        aResult = IPAddress(&addr);
    } else if (err == ERR_INPROGRESS) {
        _dns_lookup_pending = true;
        uint32_t now = millis();
        while ((millis() - now < (uint32_t)timeout_ms) && _dns_lookup_pending) {
            delay(1);
        }
        _dns_lookup_pending = false;
        if (aResult.isSet()) {
            err = ERR_OK;
        }
    }

    if (err == ERR_OK) {
        return 1;
    }

    return 0;
}

static uint32_t _pollingPeriod = 20;

// We have a background pump which calls sys_check_timeouts on a periodic basis
// and polls all Ethernet interfaces
#ifdef __FREERTOS

static void stage2(void *cbData) {
    (void) cbData;
    ethernet_arch_lwip_gpio_mask();
    // Scan the installed Ethernet drivers
    for (auto handlePacket : _handlePacketList) {
        // Note that each NIC needs to use its own mutex to ensure LWIP isn't doing something with it at the time we want to poll
        handlePacket.second();
    }
    ethernet_arch_lwip_gpio_unmask();
    // Do LWIP stuff as needed
    sys_check_timeouts();
}

static void ethernetTask(void *param) {
    (void) param;
    while (true) {
        uint32_t sleep_ms = sys_timeouts_sleeptime();
        if (sleep_ms > _pollingPeriod) {
            sleep_ms = _pollingPeriod;
        }
        vTaskDelay(sleep_ms / portTICK_PERIOD_MS);
        lwip_callback(stage2, nullptr);
    }
}
#else
// This will only be called under the protection of the async context mutex, so no re-entrancy checks needed
static void ethernet_timeout_reached(__unused async_context_t *context, __unused async_at_time_worker_t *worker) {
    assert(worker == &ethernet_timeout_worker);
    // Announce lwIP/link activity just like the LWIPMutex does on the thread
    // side, so the packet-reception GPIO interrupt (LwipIntfDev::_irq, which
    // runs at a much higher priority than this background worker) defers
    // instead of re-entering handlePackets()/sys_check_timeouts() here.
    // Without this, a busy link (e.g. Bluetooth HCI on the same SPI bus)
    // corrupts the lwIP timer lists and the driver's message queues.
    __inLWIP = __inLWIP + 1;
    ethernet_arch_lwip_gpio_mask(); // Ensure non-polled devices won't interrupt us
    for (auto handlePacket : _handlePacketList) {
        handlePacket.second();
        sys_check_timeouts();
    }
    ethernet_arch_lwip_gpio_unmask();
    __inLWIP = __inLWIP - 1;
    if (__needsIRQEN && !__inLWIP) {
        __needsIRQEN = false;
        ethernet_arch_lwip_gpio_unmask();
    }
}

// The when pending worker that's always pending and scheduling the actual ethernet_timeout_worker seems redundant
// but actually has interesting behaviour:
// It causes ethernet_timeout_reached to not be called when user code does frequent lwip calls.
// This happens because user code leaving _context (see lwip_wrap.h) causes this worker to run,
// which reschedules ethernet_timeout_worker.
static void update_next_timeout(async_context_t *context, async_when_pending_worker_t *worker) {
    assert(worker == &always_pending_update_timeout_worker);
    worker->work_pending = true;
    async_context_add_at_time_worker_in_ms(context, &ethernet_timeout_worker, _pollingPeriod);
}
#endif


void __startEthernetContext() {
    if (__ethernetContextInitted) {
        return;
    }
#ifdef __FREERTOS
    _lwip_ethernet_mutex = xSemaphoreCreateMutex();
#else
#if defined(PICO_CYW43_SUPPORTED)
    if (rp2040.isPicoW()) {
        _context = cyw43_arch_async_context();
    } else {
        _context = lwip_ethernet_init_default_async_context();
    }
#else
    _context = lwip_ethernet_init_default_async_context();
#endif
    ethernet_timeout_worker.do_work = ethernet_timeout_reached;
    always_pending_update_timeout_worker.work_pending = true;
    always_pending_update_timeout_worker.do_work = update_next_timeout;
    async_context_add_when_pending_worker(_context, &always_pending_update_timeout_worker);
#endif
    __ethernetContextInitted = true;
}

#ifndef __FREERTOS
extern "C" {
    async_context_t *__getEthernetContext() {
        if (!__ethernetContextInitted) {
            __startEthernetContext();
        }
        return _context;
    }
}

#endif

void lwipPollingPeriod(int ms) {
    if (ms > 0) {
        // No need for mutexes, this is an atomic 32b write
        _pollingPeriod = ms;
    }
}

std::function<void(struct netif *)>  _scb;
void __setStateChangeCallback(std::function<void(struct netif *)> s) {
    _scb = s;
}

std::function<void(struct netif *)> _addNetifCB;
void __setAddNetifCallback(std::function<void(struct netif *)> s) {
    _addNetifCB = s;
}

std::function<void(struct netif *)> _removeNetifCB;
void __setRemoveNetifCallback(std::function<void(struct netif *)> s) {
    _removeNetifCB = s;
}
