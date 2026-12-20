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
#include "fatfs/ff.h"

//#define DEBUG 1

#ifndef DEBUG
#define uart_putc(a, b)
#define uart_puts(a, b)
#endif


uint8_t __attribute__((section (".globals"))) __attribute__((aligned(4))) page[12 * 1024]; // Temp read page + space for OTA bootload check
uint8_t __attribute__((section (".globals"))) __attribute__((aligned(4))) allff[512];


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


void do_ota() {
    FATFS fs;
    if (f_mount(&fs, "", 1)) {
        uart_puts(uart0, "\nnotmounted\n");
        return;
    }
    FIL ota;
    if (f_open(&ota, "firmware.bin", FA_READ)) {
        uart_puts(uart0, "\nnonewfw\n");
        return;
    }
    UINT br = 0;

    // Check firmware.bin is for this chip
    if (f_read(&ota, page, 12 * 1024, &br)) {
        return;
    }
    if (br != 12 * 1024) {
        return;
    }
#ifdef PICO_RP2040
    const int chipid = 2040;
#else
    const int chipid = 2350;
#endif
    if (*((uint16_t *)(&page[0x2fe0])) != chipid) {
        uart_puts(uart0, "\nwrongarch\n");
        return;
    }
    // No need to close, it's RO and we're going to reset anyway
    //f_close(&ota);

    FIL fil;
    if (f_open(&fil, "firmware.bin", FA_READ)) {
        uart_puts(uart0, "\nnonewfw\n");
        return;
    }
    
    uint32_t toWrite = XIP_BASE;
    do {
        FRESULT r;
        memset(page, 0xff, 4096);
        r = f_read(&fil, page, 4096, &br);
        if (r) {
            uart_puts(uart0, "\nreaderr\n");
            break;
        }
        // Only write pages which differ (i.e. preserve OTA pages unless the OTA shim changes)
        if (memcmp(page, (void*)toWrite, 4096)) {
            uart_puts(uart0, "\nwriting\n");
            // No work in other core and all this OTA is in flash, no need to disable IRQs
            //int save = save_and_disable_interrupts();
            flash_range_erase((intptr_t)toWrite - XIP_BASE, 4096);
            flash_range_program((intptr_t)toWrite - XIP_BASE, (const uint8_t *)page, 4096);
            //restore_interrupts(save);
        } else {
            uart_puts(uart0, "\nidentical\n");
        }
        toWrite += 4096;
    } while (br);
    // No need to close before rename, we're not going to use this again and it's RO anyway
    //f_close(&fil);

    uart_puts(uart0, "\ncompleted\n");
    f_unlink("firmware.old");
    f_rename("firmware.cur", "firmware.old");
    f_rename("firmware.bin", "firmware.cur");

    // Do a hard reset just in case the start up sequence is not the same
    watchdog_reboot(0, 0, 100);
    while (true) {
        tight_loop_contents();
    }

    __builtin_unreachable();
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

int main(int a, char **b) {
    (void) a;
    (void) b;

#ifdef DEBUG
    uart_init(uart0, 9600);
    gpio_set_function(16, GPIO_FUNC_UART);
    gpio_set_function(1, GPIO_FUNC_UART);
    uart_set_hw_flow(uart0, false, false);
    uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
#endif

    // if we arrive here, it looks like we have an OTA command in the LittleFS
    do_ota();

    // We use PIO0, clear it all
    reset_block_num(RESET_PIO0);
    // We also use GPIOs
    reset_block_num(RESET_IO_BANK0);
    reset_block_num(RESET_PADS_BANK0);
    // Bring them back...
    unreset_block_num_wait_blocking(RESET_PIO0);
    unreset_block_num_wait_blocking(RESET_IO_BANK0);
    unreset_block_num_wait_blocking(RESET_PADS_BANK0);

    // fallback to normal boot if do_ota() failed, e.g. due to CRC failure or corruption
    boot_normal();
    __builtin_unreachable();
}
#pragma GCC pop_options
