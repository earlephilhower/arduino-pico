/*
    delay() for the Raspberry Pi Pico RP2040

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

#include <Arduino.h>
#include <pico.h>
#include <pico/time.h>

#ifdef USE_TINYUSB
#include "Adafruit_TinyUSB_API.h"
#endif

#include "esphosted_bt.h"   // no-op entry points unless ESP-Hosted BT is built in

extern "C" void delay(unsigned long ms) __attribute__((weak));
extern "C" void yield() __attribute__((weak));

extern "C"
{

    void delay(unsigned long ms) {
        if (!ms) {
            return;
        }

        // With Bluetooth over an ESP-Hosted link live, slice the sleep so
        // the SPI link and BTstack keep moving through user code that just
        // sits in delay() (same lesson as ESP8266's WiFi-in-delay).  The
        // pump is a no-op when the stack isn't up, and re-entrancy from a
        // BTstack callback re-entering delay() is guarded inside it, so the
        // common (no-BT) path stays a plain sleep_ms().
        if (!esphostedBtActive()) {
            sleep_ms(ms);
            return;
        }
        while (ms) {
            unsigned long slice = (ms > 1) ? 1 : ms;
            sleep_ms(slice);
            ms -= slice;
            esphostedBtLoop();
        }
    }

    void delayMicroseconds(unsigned int usec) {
        if (!usec) {
            return;
        }
        sleep_us(usec);
    }

    void yield() {
#ifdef USE_TINYUSB
        TinyUSB_Device_Task();
        TinyUSB_Device_FlushCDC();
#endif
        // Keep an ESP-Hosted Bluetooth link (and BTstack) progressing when
        // user code blocks in a bare loop that only calls yield(); no-op
        // otherwise (see delay() above for the same mechanism).
        esphostedBtLoop();
    }


    uint32_t millis() {
        return to_ms_since_boot(get_absolute_time());
    }

    uint32_t micros() {
        return time_us_32();
    }

} // extern C
