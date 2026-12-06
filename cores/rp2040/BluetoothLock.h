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
#if defined(ESPHOST_BT)
#include "esphosted_bt.h"
#if !defined(__FREERTOS)
#include "lwip_wrap.h"
#endif
#else
#include <pico/cyw43_arch.h>
#endif

class BluetoothLock {
public:
#if defined(ESPHOST_BT) && !defined(__FREERTOS)
    // Bluetooth over an ESP-Hosted link (no CYW43 on the bus): BTstack is
    // serviced from the main loop (esphostedBtLoop) and, when WiFi is
    // linked, from the lwIP/ESPHost background pump (low-priority IRQ, the
    // role the cyw43 background async context plays on Pico W).  LWIPMutex
    // is that lock here: the recursive async-context lock the background
    // pump holds during its pass, plus __inLWIP which defers the SPI
    // DATA_READY GPIO interrupt.  (The cyw43_thread_*/cyw43_arch
    // primitives below require an actual CYW43 chip.)
    BluetoothLock() {}
    ~BluetoothLock() {}

private:
    LWIPMutex _lock;
#elif defined(ESPHOST_BT)
    // ESP-Hosted link under FreeRTOS: BTstack is serviced from the Arduino
    // task (esphostedBtLoop) and from the LWIP task (the lwIP background
    // pump), and the lwIP driver shares this lock with its packet handling
    // -- the core's LWIPMutex is a no-op under FreeRTOS, so take the
    // recursive BT/link mutex directly (see esphosted_bt.h).
    BluetoothLock() {
        esphostedBtLock();
    }
    ~BluetoothLock() {
        esphostedBtUnlock();
    }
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
