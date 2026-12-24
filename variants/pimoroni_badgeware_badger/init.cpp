/*
    Initialize the Pico W WiFi driver

    Copyright (c) 2022 Earle F. Philhower, III <earlephilhower@yahoo.com>
    Copyright (c) 2026 Linus Warnatz <linus@libewa.xyz>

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

#include "pins_arduino.h"
#include <cyw43_wrappers.h>

extern "C" void initVariant() {
    static uint cyw43_pin_array[CYW43_PIN_INDEX_WL_COUNT] = {
        23, // CYW43_PIN_INDEX_WL_REG_ON
        24, // CYW43_PIN_INDEX_WL_DATA_OUT
        24, // CYW43_PIN_INDEX_WL_DATA_IN
        24, // CYW43_PIN_INDEX_WL_HOST_WAKE
        29, // CYW43_PIN_INDEX_WL_CLOCK
        25  // CYW43_PIN_INDEX_WL_CS
    };
    cyw43_set_pins_wl(cyw43_pin_array);
    init_cyw43_wifi();
    pinMode(LED0, OUTPUT);
    pinMode(LED1, OUTPUT);
    pinMode(LED2, OUTPUT);
    pinMode(LED3, OUTPUT);
    pinMode(BUTTON_A, INPUT_PULLUP);
    pinMode(BUTTON_B, INPUT_PULLUP);
    pinMode(BUTTON_C, INPUT_PULLUP);
    pinMode(BUTTON_UP, INPUT_PULLUP);
    pinMode(BUTTON_DOWN, INPUT_PULLUP);

    pinMode(BUTTON_HOME, INPUT_PULLUP);
}
