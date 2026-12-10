/*
    CYW43 TCP/Ethernet wrappers
    Copyright (c) 2023 Earle F. Philhower, III <earlephilhower@yahoo.com>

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

#if defined(PICO_CYW43_SUPPORTED)

#include <lwip/netif.h>
#include <lwip/timeouts.h>
extern "C" {
#include <cyw43.h>
#include <cyw43_stats.h>
}
#include <pico/cyw43_arch.h>
#include <pico/cyw43_driver.h>
#include <pico/lwip_nosys.h>
#include <hardware/resets.h>
#include <hardware/gpio.h>
#include <hardware/adc.h>
#include <hardware/clocks.h>
#include <Arduino.h>
#ifdef __FREERTOS
extern void __startLWIPThread();
#endif

// From cyw43_ctrl.c
#define WIFI_JOIN_STATE_KIND_MASK (0x000f)
#define WIFI_JOIN_STATE_ACTIVE  (0x0001)
#define WIFI_JOIN_STATE_FAIL    (0x0002)
#define WIFI_JOIN_STATE_NONET   (0x0003)
#define WIFI_JOIN_STATE_BADAUTH (0x0004)
#define WIFI_JOIN_STATE_AUTH    (0x0200)
#define WIFI_JOIN_STATE_LINK    (0x0400)
#define WIFI_JOIN_STATE_KEYED   (0x0800)
#define WIFI_JOIN_STATE_ALL     (0x0e01)

// The core can't directly call a library, so put in a dummy weak one to be overridden by one in lwip_cyw43 library
extern struct netif *__getCYW43Netif() __attribute__((weak));
struct netif *__getCYW43Netif() {
    return nullptr;
}

extern struct netif *__getCYW43NetifByItf(int itf) __attribute__((weak));
struct netif *__getCYW43NetifByItf(int itf) {
    if (itf == 0) {
        // Backward-compatible default: use the single-interface getter
        return __getCYW43Netif();
    }
    (void) itf;
    return nullptr;
}

// CB from the cyw43 driver
extern "C" void __wrap_cyw43_cb_process_ethernet(void *cb_data, int itf, size_t len, const uint8_t *buf) {
    (void) cb_data;
    struct netif *netif = __getCYW43NetifByItf(itf);
    if (netif && (netif->flags & NETIF_FLAG_LINK_UP)) {
        struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_POOL);
        if (p != nullptr) {
            pbuf_take(p, buf, len);
            if ((netif->input(p, netif) != ERR_OK)) {
                pbuf_free(p);
            }
            CYW43_STAT_INC(PACKET_IN_COUNT);
        }
    }
}

// The CYW43 reports the station keyed right after the 4-way handshake, but frames sent in the
// first few ms after that are mostly lost (measured on a home router: a DHCP DISCOVER sent 0-1 ms
// after keyed was answered 3-5 times in 13, 5 ms after 11/13, 20 ms after 13/13). Bringing the
// netif link up starts DHCP, so do it a little later. That also keeps lwIP from sending from
// inside the CYW43 event handler, whose event data shares the driver's buffer with outgoing frames.
static constexpr u32_t _staLinkUpDelayMs = 20;

static void _staLinkUp(void *arg) {
    // Skip it if the interface was ended or the join was lost in the meantime
    struct netif *netif = __getCYW43NetifByItf(CYW43_ITF_STA);
    if (netif && netif == arg && cyw43_wifi_link_status(&cyw43_state, CYW43_ITF_STA) == CYW43_LINK_JOIN) {
        netif_set_link_up(netif);
    }
}

extern "C" void __wrap_cyw43_cb_tcpip_set_link_up(cyw43_t *self, int itf) {
    (void) self;
    struct netif *netif = __getCYW43NetifByItf(itf);
    if (netif) {
        if (itf == CYW43_ITF_STA) {
            sys_untimeout(_staLinkUp, netif);
            sys_timeout(_staLinkUpDelayMs, _staLinkUp, netif);
        } else {
            netif_set_link_up(netif);
        }
    }
}

extern "C" void __wrap_cyw43_cb_tcpip_set_link_down(cyw43_t *self, int itf) {
    (void) self;
    struct netif *netif = __getCYW43NetifByItf(itf);
    if (netif) {
        sys_untimeout(_staLinkUp, netif);
        netif_set_link_down(netif);
    }
    if (itf == 0) {
        self->wifi_join_state &= ~WIFI_JOIN_STATE_ACTIVE;
    }
}

// CBs from the SDK, not needed here as we do TCP later in the game
extern "C" void __wrap_cyw43_cb_tcpip_init(cyw43_t *self, int itf) {
    (void) self;
    (void) itf;
}

extern "C" void __wrap_cyw43_cb_tcpip_deinit(cyw43_t *self, int itf) {
    (void) self;
    (void) itf;
}

#ifndef WIFICC
#define WIFICC CYW43_COUNTRY_WORLDWIDE
#endif

// Taken from https://datasheets.raspberrypi.com/picow/connecting-to-the-internet-with-pico-w.pdf
// also discussion in https://github.com/earlephilhower/arduino-pico/issues/849
static bool CheckPicoW() {
#ifdef PICO_RP2040
    adc_init();
    auto dir = gpio_get_dir(29);
    auto fnc = gpio_get_function(29);
    adc_gpio_init(29);
    adc_select_input(3);
    auto adc29 = adc_read();
    gpio_set_function(29, fnc);
    gpio_set_dir(29, dir);

    dir = gpio_get_dir(25);
    fnc = gpio_get_function(25);
    gpio_init(25);
    gpio_set_dir(25, GPIO_IN);
    auto gp25 = gpio_get(25);
    gpio_set_function(25, fnc);
    gpio_set_dir(25, dir);

    if (gp25) {
        return true; // Can't tell, so assume yes
    } else if (adc29 < 200) {
        return true; // PicoW
    } else {
        return false;
    }
#else
    return true;
#endif
}

bool __isPicoW = true;

extern "C" void init_cyw43_wifi() {
    __isPicoW = CheckPicoW();
    if (__isPicoW) {
#ifdef __FREERTOS
        __startLWIPThread(); // CYW43 async object does work with lwip_callbacks, need to make sure this is available before beginning
#endif
        // Fix for overclocked CPU: SPI communication breaks down with default "div by 2" speed
        // So, divide clock by 4 for anything including and above 250MHz CPU frequency.
        if (clock_get_hz(clk_sys) >= 250000000) {
            cyw43_set_pio_clock_divisor(4, 0); // div by 4.0
        }
        cyw43_arch_init_with_country(WIFICC);
    }
}


extern "C" void __pinMode(pin_size_t pin, PinMode mode);
extern "C" void __digitalWrite(pin_size_t pin, PinStatus val);
extern "C" PinStatus __digitalRead(pin_size_t pin);

// WiFi.powerOff() is in effect: set by powerOff(), cleared by powerOn().  The driver powers the chip up again by itself when a call needs it
// (WiFi.begin(), a scan, an LED write), so the chip counts as off only while WL_ON is low as well.  WiFi.isPoweredOn() and the GPIO check
// below read this one place.
static bool __cywOffRequested = false;

extern "C" bool __cyw43PoweredOff() {
    return __cywOffRequested && !gpio_get_out_level(CYW43_PIN_WL_REG_ON);
}

extern "C" void __cyw43SetOffRequested(bool off) {
    __cywOffRequested = off;
}

// analogRead(29) is VSYS / 3 on the Pico W / Pico 2 W.  The divider (R5 20 kOhm, then Q1, then R6 10 kOhm to ground) is connected by Q1, whose gate is GPIO25 (the
// chip's select line), and GPIO29 is the chip's clock while the chip is powered.  With the chip off, analogRead(29) turns the divider on for the read only (it draws
// about 0.12 mA at 3.7 V while it is on) and gives GPIO25 back as an input; the divider is settled a few microseconds after GPIO25 goes high.
extern "C" bool __cyw43VsysReadBegin(pin_size_t pin) {
    if ((CYW43_PIN_WL_CS != 25) || (CYW43_PIN_WL_CLOCK != 29) || (pin != CYW43_PIN_WL_CLOCK) || !__cyw43PoweredOff()) {
        return false;
    }
    gpio_init(CYW43_PIN_WL_CS);
    gpio_set_dir(CYW43_PIN_WL_CS, GPIO_OUT);
    gpio_put(CYW43_PIN_WL_CS, 1);
    adc_gpio_init(CYW43_PIN_WL_CLOCK); // the chip's clock pin (a PIO pin) back to an ADC input
    busy_wait_us(50);
    return true;
}

extern "C" void __cyw43VsysReadEnd(bool switched) {
    if (switched) {
        gpio_put(CYW43_PIN_WL_CS, 0);                 // discharge the FET's gate (it stays on while the pin floats with the gate charged), then release the pin as the driver left it
        busy_wait_us(5);
        gpio_set_dir(CYW43_PIN_WL_CS, GPIO_IN);
        gpio_set_function(CYW43_PIN_WL_CS, GPIO_FUNC_NULL);
    }
}

// What a CYW43 GPIO call (LED_BUILTIN and the chip's other GPIOs, pins 64 and up) does while WiFi.powerOff() is in effect.  The chip cannot answer:
// panic with a message rather than a silent LED that never lights.  Making it a silent no-op instead is a change in this one function.
static void __cywGpioOffCheck(pin_size_t pin) {
    if (__cyw43PoweredOff()) {
        panic("CYW43 GPIO %d (pin %d) used while WiFi.powerOff() is in effect; call WiFi.powerOn() first", pin - 64, pin);
    }
}

extern "C" void cyw43_pinMode(pin_size_t pin, PinMode mode) {
#if defined PIN_LED
    if (!__isPicoW && (pin == PIN_LED)) {
        pin = 25;  // Silently swap in the Pico's LED
    }
#endif
    if (pin < 64) {
        __pinMode(pin, mode);
    } else {
        // TBD - There is no GPIO direction control in the driver
    }
}

extern "C" void cyw43_digitalWrite(pin_size_t pin, PinStatus val) {
#if defined PIN_LED
    if (!__isPicoW && (pin == PIN_LED)) {
        pin = 25;  // Silently swap in the Pico's LED
    }
#endif
    if (pin < 64) {
        __digitalWrite(pin, val);
    } else {
        __cywGpioOffCheck(pin);
        cyw43_arch_gpio_put(pin - 64, val == HIGH ? 1 : 0);
    }
}

extern "C" PinStatus cyw43_digitalRead(pin_size_t pin) {
#ifdef PIN_LED
    if (!__isPicoW && (pin == PIN_LED)) {
        pin = 25;  // Silently swap in the Pico's LED
    }
#endif
    if (pin < 64) {
        return __digitalRead(pin);
    } else {
        __cywGpioOffCheck(pin);
        return cyw43_arch_gpio_get(pin - 64) ? HIGH : LOW;
    }
}

extern "C" void pinMode(pin_size_t pin, PinMode mode) {
    cyw43_pinMode(pin, mode);
}

extern "C" void digitalWrite(pin_size_t pin, PinStatus val) {
    cyw43_digitalWrite(pin, val);
}

extern "C" PinStatus digitalRead(pin_size_t pin) {
    return cyw43_digitalRead(pin);
}

#endif
