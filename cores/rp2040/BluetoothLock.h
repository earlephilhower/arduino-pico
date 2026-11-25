/*
    Bluetooth lock helper class

    Copyright (c) 2024 Earle F. Philhower, III <earlephilhower@yahoo.com>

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

#if defined(ENABLE_CLASSIC) || defined(ENABLE_BLE)

#include <_needsbt.h>
#include <Arduino.h>
#include <pico/cyw43_arch.h>

class BluetoothLock {
public:
#if defined(ESPHOST_BT) && !defined(__FREERTOS)
    // Bluetooth over an ESP-Hosted link (no CYW43 on the bus): on the no-OS
    // core every BTstack call — the public API and the esphostedBtLoop()
    // pump — runs on the main thread, and the SPI GPIO interrupt never
    // enters BTstack, so there is nothing to serialize against.
    // (The FreeRTOS build needs a real mutex; the cyw43_thread_* primitives
    // below require an actual CYW43 chip.)
    BluetoothLock() {}
    ~BluetoothLock() {}
#elif defined(__FREERTOS)
    BluetoothLock() {
        cyw43_thread_enter();
    }
    ~BluetoothLock() {
        cyw43_thread_exit();
    }
#else
    BluetoothLock() {
        async_context_acquire_lock_blocking(cyw43_arch_async_context());
    }

    ~BluetoothLock() {
        async_context_release_lock(cyw43_arch_async_context());
    }
#endif
};

#endif
