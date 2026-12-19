/*
    ota.c - OTA stub that copies from LittleFS to flash
    Copyright (c) 2022 Earle F. Philhower, III.  All rights reserved.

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

#include <stdint.h>
#include <string.h>
#include <hardware/irq.h>
#include <hardware/structs/scb.h>
#include <hardware/sync.h>
#include <hardware/flash.h>
#include <pico/time.h>
#include <pico/runtime_init.h>
#include <hardware/gpio.h>
#include <hardware/uart.h>
#include <hardware/watchdog.h>
#include "ota_lfs.h"
#include "../include/ota_command.h"

//#define DEBUG 1

#ifndef DEBUG
#define uart_putc(a, b)
#define uart_puts(a, b)
#endif

uint8_t **__FS_START__ = (uint8_t **)(XIP_BASE + 0x3000 - 0x10 + 0x0);
uint8_t **__FS_END__   = (uint8_t **)(XIP_BASE + 0x3000 - 0x10 + 0x4);

void dumphex(uint32_t x) {
#ifndef DEBUG
    (void) x;
#else
    uart_puts(uart0, "0x");
    for (int nibble = 7; nibble >= 0; nibble--) {
        uint32_t n = 0x0f & (x >> (nibble * 4));
        char c = n < 10 ? '0' + n : 'A' + n - 10;
        uart_putc(uart0, c);
    }
#endif
}

extern OTACmdPage _ota_cmd;
static uint32_t blockToErase;


bool has_ota() {
    if (*__FS_START__ == *__FS_END__) {
        return false;
    }
    if (!lfsMount(*__FS_START__, 4096, *__FS_END__ - *__FS_START__)) {
        return false;
    }

    // We are very naughty and record the last block read, since it should be the actual data block of the
    // OTA structure.  We'll erase it behind the scenes to avoid bringing in all of LittleFS write infra.
    if (!lfsReadOTA(&_ota_cmd, &blockToErase)) {
        return false;
    }

    if (memcmp(_ota_cmd.sign, "Pico OTA", 8)) {
        return false; // No signature
    }

    return true;
}

// GCC 16 for RISC-V actually notices that we're doing a CRC and expands it into a big ol'
// table (>1KB) blowing up the code space needed.  For RV, disable any optimization.
// This is probably a GCC 16.1 RV bug
#ifndef __arm__
#pragma GCC push_options
#pragma GCC optimize("O0")
#endif
uint32_t __attribute__ ((noinline)) crc32() {
    uint32_t crc = 0xffffffff;
    const uint8_t *data = (const uint8_t *)&_ota_cmd;
    for (uint32_t i = 0; i < offsetof(OTACmdPage, crc32); i++) {
        crc ^= data[i];
        for (int j = 0; j < 8; j++) {
            if (crc & 1) {
                crc = (crc >> 1) ^ 0xedb88320;
            } else {
                crc >>= 1;
            }
        }
    }
    crc = ~crc;
    return crc;
}
#ifndef __arm__
#pragma GCC pop_options
#endif

bool open_file(const char *fname, uint32_t foffset) {
    uart_puts(uart0, "write: open ");
    uart_puts(uart0, fname);
    uart_puts(uart0, " = ");
    if (!lfsOpen(fname)) {
        uart_puts(uart0, "failed\n");
        return false;
    }
    uart_puts(uart0, "success\n");
    uart_puts(uart0, "seek ");
    dumphex(foffset);
    uart_puts(uart0, " = ");
    if (!lfsSeek(foffset)) {
        uart_puts(uart0, "failed\n");
        return false;
    }
    uart_puts(uart0, "success\n");
    return true;
}

void do_ota() {
    uint32_t crc = crc32();
    if (crc != _ota_cmd.crc32) {
        uart_puts(uart0, "\ncrc32 mismatch\n");
        return;
    }

    if (!_ota_cmd.count) {
        uart_puts(uart0, "\nno ota count\n");
        return;
    }

    for (uint32_t i = 0; i < _ota_cmd.count; i++) {
        switch (_ota_cmd.cmd[i].command) {
            case _OTA_WRITE:
                if (!open_file(_ota_cmd.cmd[i].write.filename, _ota_cmd.cmd[i].write.fileOffset)) {
                    return;
                }

                uint32_t toRead = _ota_cmd.cmd[i].write.fileLength;
                uint32_t toWrite = _ota_cmd.cmd[i].write.flashAddress;

                // Verify the CPU architecture if the upload contains an app
                if ((toWrite == XIP_BASE) && (toRead > 12 * 1024)) {
                    uint8_t *p = lfsRead(12 * 1024);
                    if (!p) {
                        uart_puts(uart0, "read failed\n");
                        return;
                    }
#ifdef PICO_RP2040
                    const int chipid = 2040;
#else
                    const int chipid = 2350;
#endif
                    if (*((uint16_t *)(&p[0x2fe0])) != chipid) {
                        uart_puts(uart0, "\nwrongarch\n");
                        return;
                    }
                    // Just re-open the file from scratch.  Can't reverse seek
                    if (!open_file(_ota_cmd.cmd[i].write.filename, _ota_cmd.cmd[i].write.fileOffset)) {
                        return;
                    }
                }

                while (toRead) {
                    uint32_t len = (toRead < 4096) ? toRead : 4096;
                    uint8_t *p = lfsRead(len);
                    if (!p) {
                        uart_puts(uart0, "read failed\n");
                        return;
                    }
                    uart_puts(uart0, "toread = ");
                    dumphex(toRead);
                    uart_puts(uart0, "\ntowrite = ");
                    dumphex(toWrite);
                    uart_puts(uart0, "\n");
                    // Only write pages which differ (i.e. preserve OTA pages unless the OTA shim changes)
                    if (memcmp(p, (void*)toWrite, 4096)) {
                        uart_puts(uart0, "writing\n");
                        // No work in other core and all this OTA is in flash, no need to disable IRQs
                        //int save = save_and_disable_interrupts();
                        flash_range_erase((intptr_t)toWrite - XIP_BASE, 4096);
                        flash_range_program((intptr_t)toWrite - XIP_BASE, (const uint8_t *)p, 4096);
                        //restore_interrupts(save);
                    } else {
                        uart_puts(uart0, "identical to flash, skipping\n");
                    }
                    toRead -= len;
                    toWrite += 4096;
                }
                lfsClose();
                break;
            default:
                // TODO - verify
                break;
        }
    }

    uart_puts(uart0, "\nota completed\n");

    // Work completed, erase record.
    lfsEraseBlock(blockToErase);

    // Do a hard reset just in case the start up sequence is not the same
    watchdog_reboot(0, 0, 100);
    while (true) {
        tight_loop_contents();
    }
}

#pragma GCC push_options
#pragma GCC optimize("O0")
__attribute__((noreturn))
void boot_normal() {
#ifdef __riscv
    extern void __mainapp();
    __mainapp();
#else
    // Reset the interrupt/etc. vectors to the real app.  Will be copied to RAM in app's runtime_init
    scb_hw->vtor = (uint32_t)0x10003000;

    // Jump to it
    register uint32_t* sp asm("sp");
    register uint32_t _sp = *(uint32_t *)0x10003000;
    register void (*fcn)(void) = (void (*)(void)) *(uint32_t *)0x10003004;
    sp = (uint32_t *)_sp;
    fcn();
    (void)sp;
#endif

    __builtin_unreachable();
}

void check_ota() {
    // this runs before the full runtime and hardware is initialized to prevent
    // initialization happening again in the application. Care must be taken that
    // no uninitialized peripheral or part of the runtime is used.
    // If necessary, init routines can be moved before check_ota() by adjusting
    // their PICO_RUNTIME_INIT_* in CMakeLists.txt.
    // refer to this source for existing init routines:
    // https://github.com/raspberrypi/pico-sdk/blob/2.1.0/src/rp2_common/pico_runtime_init/include/pico/runtime_init.h
    if (!has_ota()) {
        boot_normal();
    }
}
PICO_RUNTIME_INIT_FUNC_RUNTIME(check_ota, "00099");

int main(int a, char **b) {
    (void) a;
    (void) b;

#ifdef DEBUG
    uart_init(uart0, 115200);
    gpio_set_function(0, GPIO_FUNC_UART);
    gpio_set_function(1, GPIO_FUNC_UART);
    uart_set_hw_flow(uart0, false, false);
    uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
#endif

    // if we arrive here, it looks like we have an OTA command in the LittleFS
    do_ota();

    // fallback to normal boot if do_ota() failed, e.g. due to CRC failure or corruption
    boot_normal();
}
#pragma GCC pop_options
