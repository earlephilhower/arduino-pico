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
#include "ff.h"

//#define DEBUG 1

#ifndef DEBUG
#define uart_putc(a, b)
#define uart_puts(a, b)
#endif

// Byte access
uint8_t *__SDPINOUT__ = (uint8_t *)(XIP_BASE + 0x3000 - 0x10 - 0x4);
// Whole 4 pins in a 32b word
uint32_t *__SDPINOUT32__ = (uint32_t *)(XIP_BASE + 0x3000 - 0x10 - 0x4);

int _MISO;  // AKA SPI RX  sdpinout[0]
int _MOSI;  // AKA SPI TX  sdpinout[1]
int _CS;    //             sdpinout[2]
int _SCK;   //             sdpinout[3]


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

uint8_t page[4096]; // Temp read page

void do_ota() {
    FATFS fs;
    if (f_mount(&fs, "", 1)) {
        uart_puts(uart0, "\nsdnomount\n");
        return;
    }
    FIL fil;
    if (f_open(&fil, "firmware.bin", FA_READ)) {
        uart_puts(uart0, "\nnonewfw\n");
        return;
    }

    // Check it's for this chip, skip 1st 2 pages and check 3rd.  Don't call seek to avoid linking in add'l code
    UINT br = 0;
    if (f_read(&fil, page, 4096, &br)) {
        return;
    }
    if (f_read(&fil, page, 4096, &br)) {
        return;
    }
    if (f_read(&fil, page, 4096, &br)) {
        return;
    }
#ifdef PICO_RP2040
    const int chipid = 2040;
#else
    const int chipid = 2350;
#endif
    if (*((uint16_t *)(page + 0xfe0)) != chipid) {
        uart_puts(uart0, "\nwrongarch\n");
        return;
    }
    f_close(&fil);

    // Reopen file to reset pointer and flash it...
    if (f_open(&fil, "firmware.bin", FA_READ)) {
        uart_puts(uart0, "\nnonewfw\n");
        return;
    }

    br = 0;
    uint32_t toWrite = XIP_BASE;
    int cnt = 0;
    do {
        FRESULT r;
        memset(page, 0xff, 4096);
        r = f_read(&fil, page, 4096, &br);
        if (r) {
            uart_puts(uart0, "\nreaderr\n");
            break;
        }
        // Need to patch in the SD pinout on 3rd page if we're already written
        cnt++;
        if (cnt == 3) { // We already know we hafve valid SDPINOUT or we wouldn't be reading the file
            *(uint32_t *)&page[4096 - 0x10 - 0x04] = *((uint32_t *)__SDPINOUT__);
        }
        // Only write pages which differ (i.e. preserve OTA pages unless the OTA shim changes)
        if (memcmp(page, (void*)toWrite, 4096)) {
            uart_puts(uart0, "\nwriting\n");
            int save = save_and_disable_interrupts();
            flash_range_erase((intptr_t)toWrite - XIP_BASE, 4096);
            flash_range_program((intptr_t)toWrite - XIP_BASE, (const uint8_t *)page, 4096);
            restore_interrupts(save);
        } else {
            uart_puts(uart0, "\nskipping\n");
        }
        toWrite += 4096;
    } while (br);
    f_close(&fil);
    uart_puts(uart0, "\ncompleted\n");
    f_unlink("firmware.old");
    f_rename("firmware.cur", "firmware.old");
    f_rename("firmware.bin", "firmware.cur");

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

int main(int a, char **b) {
    (void) a;
    (void) b;

#ifdef DEBUG
    uart_init(uart0, 115200);
    gpio_set_function(16, GPIO_FUNC_UART);
    gpio_set_function(1, GPIO_FUNC_UART);
    uart_set_hw_flow(uart0, false, false);
    uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
#endif

    // Read out the encoded SPI pinout anc check if it's set/sane
    _MISO = __SDPINOUT__[0];
    _MOSI = __SDPINOUT__[1];
    _CS   = __SDPINOUT__[2];
    _SCK  = __SDPINOUT__[3];

    // Identical pins or pins over 47 are not legal
    if ((_MISO == _MOSI) || (_MISO == _CS) || (_MISO == _SCK) || (_MOSI == _CS) || (_MOSI == _SCK) || (_CS == _SCK) || //over64) {
        (_MISO > 47) || (_MOSI > 47) || (_CS > 47) || (_SCK > 47)) {
        // Any identical it's not right (this will be the case when all are 0 on initial upload bood, too)
        boot_normal();
        __builtin_unreachable();
    }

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

// Clear out some unwanted extra code
int __wrap_atexit(void (*function)(void)) {
    (void) function;
    return 0;
}

// Clear out some unwanted extra code
void __wrap_exit(int status) {
    (void) status;
    while (1) continue;
}

void __wrap_panic(const char *x) {
    (void) x;
    while (1) continue;
}

void __wrap_panic_unsupported() {
    while (1) continue;
}

void __wrap_hard_assertion_failure() {
    while (1) continue;
}

#ifndef __arm__
// The RISC-V code is enormous, so we provide minimalistic versions to fit in 12K
void *__wrap_memset(void *s, int c, size_t n) {
    uint8_t *p = (uint8_t *)s;
    for (size_t i = 0; i < n; i++) {
        p[i] = c;
    }
    return s;
}

void *__wrap_memcpy(void *dest, const void *src, size_t n) {
    uint8_t *s = (uint8_t *)src;
    uint8_t *d = (uint8_t *)dest;
    for (size_t i = 0; i < n; i++) {
        d[i] = s[i];
    }
    return dest;;
}

char *__wrap_strchr(const char *s, int c) {
    do {
        if (*s == (char)c)
            return (char *)s;
    } while (*s++);
    return 0; // or NULL
}

int __wrap_memcmp(const void *s1, const void *s2, size_t n) {
    const unsigned char *p1 = s1, *p2 = s2;
    while (n--) {
        if (*p1 != *p2) return *p1 - *p2;
        p1++; p2++;
    }
    return 0;
}
#endif
