/*
    Main handler for the Raspberry Pi Pico RP2040

    Copyright (c) 2021 Earle F. Philhower, III <earlephilhower@yahoo.com>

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

#include "Arduino.h"
#include "USB.h"
#include "CoreClock.h"
#include <pico/stdlib.h>
#include <pico/multicore.h>
#include <hardware/vreg.h>
#ifdef USE_TINYUSB
#include "Adafruit_TinyUSB_API.h"
#endif
#include <reent.h>
#ifdef RP2350_PSRAM_CS
#include "psram.h"
#endif
#include "esphosted_bt.h"

RP2040 rp2040;
extern "C" {
    volatile bool __otherCoreIdled = false;
    uint32_t* core1_separate_stack_address = nullptr;
};

extern void setup();
extern void loop();

#ifdef __FREERTOS
// FreeRTOS potential includes
extern void initFreeRTOS();
extern void startFreeRTOS();
volatile bool __freeRTOSinitted = false;
#endif

extern void __EnableBluetoothDebug(Print &);

// Weak empty variant initialization. May be redefined by variant files.
void initVariant() __attribute__((weak));

// We do normal workflow inits for the CYW32 boards.  If you need a custom init, define PICO_CYW43_NO_DEFAULT_INIT=1 in your makeboards
#if defined(PICO_CYW43_SUPPORTED) && !defined(PICO_CYW43_NO_DEFAULT_INIT)
#include "cyw43_wrappers.h"
void initVariant() {
#ifdef PICO_CYW43_PINOUT
    static uint cyw43_pin_array[CYW43_PIN_INDEX_WL_COUNT] = { PICO_CYW43_PINOUT };
    cyw43_set_pins_wl(cyw43_pin_array);
#endif // PICO_CYW43_PINOUT
    init_cyw43_wifi();
}
#else // !PICO_CYW43_SUPPORTED
void initVariant() {
}
#endif // PICO_CYW43_SUPPORTED

// Optional 2nd core setup and loop
bool core1_separate_stack __attribute__((weak)) = false;
bool core1_disable_systick __attribute__((weak)) = false;
extern void setup1() __attribute__((weak));
extern void loop1() __attribute__((weak));
void __attribute__((__noreturn__)) main1() {
    if (!core1_disable_systick) {
        // Don't install the SYSTICK exception handler. rp2040.getCycleCount will not work properly on core1
        rp2040.begin(1);
    }
    rp2040.fifo.registerCore();
    if (setup1) {
        setup1();
    }
    while (true) {
        if (loop1) {
            loop1();
        }
    }
}

void __initLFSMutex() __attribute__((weak));
void __initLFSMutex() { }

extern void __loop() {
#ifdef USE_TINYUSB
    yield();
#endif

    // Bluetooth over an ESP-Hosted link: pump the SPI bus and BTstack from
    // thread context (no-op unless ESPHOST_BT built in and BLE initialized).
    esphostedBtLoop();

    if (arduino::serialEventRun) {
        arduino::serialEventRun();
    }
    if (arduino::serialEvent1Run) {
        arduino::serialEvent1Run();
    }
    if (arduino::serialEvent2Run) {
        arduino::serialEvent2Run();
    }
}
static struct _reent *_impure_ptr1 = nullptr;

// Apply the clock / VREG / PSRAM-timing configuration selected by F_CPU on top of the
// SDK default clocks.  A no-op when F_CPU is the SDK default.  Called from main() at boot and
// by libraries (e.g. LowPower) after something has reset the clocks to the SDK defaults.
extern "C" void __applyCoreClockConfig() {
#if (defined(PICO_RP2040) && (F_CPU != 125000000)) || (defined(PICO_RP2350) && (F_CPU != 150000000))

#if defined(PICO_RP2040)
    // From runtime_init_clocks() to bump up RP2040 V for 200Mhz+ operation
    if ((F_CPU > 133000000) && (vreg_get_voltage() < VREG_VOLTAGE_1_15)) {
        vreg_set_voltage(VREG_VOLTAGE_1_15);
        // wait for voltage to settle; must use CPU cycles as TIMER is not yet clocked correctly
        busy_wait_at_least_cycles((uint32_t)((SYS_CLK_VREG_VOLTAGE_AUTO_ADJUST_DELAY_US * (uint64_t)XOSC_HZ) / 1000000));
    }
#endif

#if defined(RP2350_PSRAM_CS) && (F_CPU > 150000000)
    // Need to increase the qmi divider before upping sysclk to ensure we keep the output sck w/in legal bounds
    psram_reinit_timing(F_CPU);
    // Per datasheet, need to do a dummy access and memory barrier before it takes effect
    extern uint8_t __psram_start__;
    volatile uint8_t *x = &__psram_start__;
    *x ^= 0xff;
    *x ^= 0xff;
    asm volatile("" ::: "memory");
#endif

    set_sys_clock_khz(F_CPU / 1000, true);

#if defined(RP2350_PSRAM_CS) && (F_CPU < 150000000)
    psram_reinit_timing();
    // Per datasheet, need to do a dummy access and memory barrier before it takes effect
    extern uint8_t __psram_start__;
    volatile uint8_t *x = &__psram_start__;
    *x ^= 0xff;
    *x ^= 0xff;
    asm volatile("" ::: "memory");
#endif

#endif // over/underclock
}

bool __booted = false;

extern "C" int main() {
    __booted = true;

    __applyCoreClockConfig();

#ifndef __FREERTOS
    // Allocate impure_ptr (newlib temps) if there is a 2nd core running
    if (setup1 || loop1) {
        _impure_ptr1 = (struct _reent*)calloc(1, sizeof(struct _reent));
        _REENT_INIT_PTR(_impure_ptr1);
    }
#endif

    rp2040.begin(0);

#ifdef __FREERTOS
    initFreeRTOS();
    // initVariant will be done in the freertos task
#else
    initVariant();
#endif
    __initLFSMutex();

#ifndef NO_USB
#ifdef USE_TINYUSB
    TinyUSB_Device_Init(0);
#else
    USB.begin();
#if !defined(DISABLE_USB_SERIAL) && !defined(__FREERTOS)
    // Enable serial port for reset/upload always
    Serial.begin(115200);
#endif
#endif
#endif

#if defined DEBUG_RP2040_PORT && !defined(__FREERTOS)
    DEBUG_RP2040_PORT.begin(115200);
#if (defined(ENABLE_BLUETOOTH) || defined(ENABLE_BLE)) && defined(DEBUG_RP2040_BTSTACK)
    __EnableBluetoothDebug(DEBUG_RP2040_PORT);
#endif
#endif

#ifndef __FREERTOS
    if (setup1 || loop1) {
        rp2040.fifo.begin(2);
    } else {
        rp2040.fifo.begin(1);
    }
    rp2040.fifo.registerCore();
    if (setup1 || loop1) {
        delay(1); // Needed to make Picoprobe upload start 2nd core
        if (core1_separate_stack) {
            core1_separate_stack_address = (uint32_t*)malloc(0x2000);
            multicore_launch_core1_with_stack(main1, core1_separate_stack_address, 0x2000);
        } else {
            multicore_launch_core1(main1);
        }
    }
    setup();
    while (true) {
        loop();
        __loop();
    }
#else // __FREERTOS
    rp2040.fifo.begin(2);
    startFreeRTOS();
#endif
    return 0;
}

extern "C" unsigned long ulMainGetRunTimeCounterValue() {
    return time_us_32();
}

extern "C" void __register_impure_ptr(struct _reent *p) {
    if (get_core_num() == 0) {
        _impure_ptr = p;
    } else {
        _impure_ptr1 = p;
    }
}

extern "C" struct _reent *__wrap___getreent() __attribute__((weak));
extern "C" struct _reent *__wrap___getreent() {
    if (get_core_num() == 0) {
        return _impure_ptr;
    } else {
        return _impure_ptr1;
    }
}

// ESP8266 internal debug routine
extern void hexdump(const void* mem, uint32_t len, uint8_t cols)  __attribute__((weak));
void hexdump(const void* mem, uint32_t len, uint8_t cols) {
    const char* src = (const char*)mem;
    printf("\n[HEXDUMP] Address: %p len: 0x%lX (%ld)", src, len, len);
    while (len > 0) {
        uint32_t linesize = cols > len ? len : cols;
        printf("\n[%p] 0x%04x: ", src, (int)(src - (const char*)mem));
        for (uint32_t i = 0; i < linesize; i++) {
            printf("%02x ", *(src + i));
        }
        printf("  ");
        for (uint32_t i = linesize; i < cols; i++) {
            printf("   ");
        }
        for (uint32_t i = 0; i < linesize; i++) {
            unsigned char c = *(src + i);
            putc(isprint(c) ? c : '.', stdout);
        }
        src += linesize;
        len -= linesize;
    }
    printf("\n");
}

const String emptyString = "";

extern "C" void __attribute__((__noreturn__)) __wrap___stack_chk_fail() {
    while (true) {
        panic("*** stack smashing detected ***: terminated\n");
    }
}


// Pico_Low_Power needs stdio_flush...
// Non-blocking in every configuration: SerialUSB::flush() and TinyUSB_Device_FlushCDC() only
// kick off a transfer and never wait for a host.  Without USB (NO_USB) or with the Adafruit stack
// (where "Serial" only exists if the sketch pulls the library in) don't reference Serial at all.
// With the Adafruit device stack go through its TinyUSB_Device_FlushCDC(), like yield() does:
// it flushes every CDC instance (not just the first) and takes the library's own USB locking.
extern "C" void stdio_flush() {
#if defined(NO_USB)
    // Nothing to flush
#elif defined(USE_TINYUSB_HOST)
    // Native USB host mode: no device CDC to flush.
#elif defined(USE_TINYUSB)
    TinyUSB_Device_FlushCDC();
#else
    Serial.flush();
#endif
}

// exit/atexist have no meaning here
extern "C" void __wrap_exit(int status) {
    (void) status;
    panic("exit");
}

extern "C" int __wrap_atexit(void (*function)(void)) {
    (void) function;
    return 0; // We lie, sorry!
}

// OTA SD defines for the partition table when not using OTASD, just set to 0
#ifndef __OTASD
static const uint8_t __otasdsck __attribute__ ((section (".otasdpinsck"))) __attribute__ ((__used__)) = 0;
static const uint8_t __otasdmosi __attribute__ ((section (".otasdpinmosi"))) __attribute__ ((__used__)) = 0;
static const uint8_t __otasdmiso __attribute__ ((section (".otasdpinmiso"))) __attribute__ ((__used__)) = 0;
static const uint8_t __otasdcs __attribute__ ((section (".otasdpincs"))) __attribute__ ((__used__)) = 0;
#endif

