/*
    PIO-based SPI Master library for the Raspberry Pi Pico RP2040

    Copyright (c) 2025 Earle F. Philhower, III <earlephilhower@yahoo.com>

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

#include "SoftwareSPI.h"
#include <hardware/gpio.h>
#include <hardware/regs/pio.h>
#include <hardware/structs/iobank0.h>
#include <hardware/irq.h>
#include "spi.pio.h"

#ifdef USE_TINYUSB
// For Serial when selecting TinyUSB.  Can't include in the core because Arduino IDE
// will not link in libraries called from the core.  Instead, add the header to all
// the standard libraries in the hope it will still catch some user cases where they
// use these libraries.
// See https://github.com/earlephilhower/arduino-pico/issues/167#issuecomment-848622174
#include <Adafruit_TinyUSB.h>
#endif

SoftwareSPI::SoftwareSPI(pin_size_t sck, pin_size_t miso, pin_size_t mosi, pin_size_t cs) {
    _running = false;
    _initted = false;
    _spis = SPISettings(1, LSBFIRST, SPI_MODE0); // Ensure spi_init called by setting current freq to 0
    _sck = sck;
    _miso = miso;
    _mosi = mosi;
    _cs = cs;
}

void SoftwareSPI::_adjustPIO(int bits) {
    if (_bits == bits) {
        return; // Nothing to do!
    }
    // Manually set the shiftctl and possibly Y for 8 bits
    pio_sm_set_enabled(_pio, _sm, false);
    uint32_t v = _pio->sm[_sm].shiftctrl ;
    // Clear shift threshold in/out values
    v &= ~(PIO_SM0_SHIFTCTRL_PULL_THRESH_BITS | PIO_SM0_SHIFTCTRL_PUSH_THRESH_BITS);
    // Set push and pull threshold
    v |= (bits & 0x1f) << PIO_SM0_SHIFTCTRL_PUSH_THRESH_LSB;
    v |= (bits & 0x1f) << PIO_SM0_SHIFTCTRL_PULL_THRESH_LSB;
    _pio->sm[_sm].shiftctrl = v;
    if (_hwCS) {
        pio_sm_exec(_pio, _sm, pio_encode_set(pio_x, bits - 2));
        pio_sm_exec(_pio, _sm, pio_encode_set(pio_y, bits - 2));
    }
    pio_sm_set_enabled(_pio, _sm, true);
    _bits = bits;
}

uint8_t SoftwareSPI::transfer(uint8_t data) {
    uint8_t ret;
    if (!_initted) {
        return 0;
    }
    data = (_spis.getBitOrder() == MSBFIRST) ? data : _helper.reverseByte(data);
    DEBUGSPI("SoftwareSPI::transfer(%02x), cpol=%d, cpha=%d", data, _helper.cpol(_spis), _helper.cpha(_spis));
    _adjustPIO(8);
    io_rw_8 *txfifo = (io_rw_8 *) &_pio->txf[_sm];
    io_rw_8 *rxfifo = (io_rw_8 *) &_pio->rxf[_sm];
    while (pio_sm_is_tx_fifo_full(_pio, _sm)) { /* noop wait */ }
    *txfifo = data;
    while (pio_sm_is_rx_fifo_empty(_pio, _sm)) { /* noop wait for in data */ }
    ret = *rxfifo;
    ret = (_spis.getBitOrder() == MSBFIRST) ? ret : _helper.reverseByte(ret);
    DEBUGSPI("SoftwareSPI: read back %02x", ret);
    return ret;
}

uint16_t SoftwareSPI::transfer16(uint16_t data) {
    uint16_t ret;
    if (!_initted) {
        return 0;
    }
    data = (_spis.getBitOrder() == MSBFIRST) ? data : _helper.reverse16Bit(data);
    DEBUGSPI("SoftwareSPI::transfer16(%04x), cpol=%d, cpha=%d", data, _helper.cpol(_spis), _helper.cpha(_spis));
    _adjustPIO(16);
    io_rw_16 *txfifo = (io_rw_16 *) &_pio->txf[_sm];
    io_rw_16 *rxfifo = (io_rw_16 *) &_pio->rxf[_sm];
    while (pio_sm_is_tx_fifo_full(_pio, _sm)) { /* noop wait */ }
    *txfifo = data;
    while (pio_sm_is_rx_fifo_empty(_pio, _sm)) { /* noop wait for in data */ }
    ret = *rxfifo;
    ret = (_spis.getBitOrder() == MSBFIRST) ? ret : _helper.reverse16Bit(ret);
    DEBUGSPI("SoftwareSPI: read back %04x", ret);
    return ret;
}

void SoftwareSPI::transfer(void *buf, size_t count) {
    transfer(buf, buf, count);
}

void SoftwareSPI::transfer(const void *csrc, void *cdest, size_t count) {
    if (!_initted) {
        return;
    }
    DEBUGSPI("SoftwareSPI::transfer(%p, %p %d)", csrc, cdest, count);
    const uint8_t *src = reinterpret_cast<const uint8_t *>(csrc);
    uint8_t *dest = reinterpret_cast<uint8_t *>(cdest);
    _adjustPIO(8);
    io_rw_8 *txfifo = (io_rw_8 *) &_pio->txf[_sm];
    io_rw_8 *rxfifo = (io_rw_8 *) &_pio->rxf[_sm];
    int txleft = count;
    int rxleft = count;

    if (_spis.getBitOrder() == !MSBFIRST) {
        // We're going to hack like heck here and reverse the txbuf into the receive buff (because txbuff is const
        // Then by construction SPI will send before it received, we can use the rx buff to trans and recv
        for (size_t i = 0; i < count; i++) {
            dest[i] = _helper.reverseByte(src[i]);
        }
        src = dest; // We'll transmit the flipped data...
    }

    while (txleft || rxleft) {
        while (txleft && !pio_sm_is_tx_fifo_full(_pio, _sm)) {
            if (src) {
                *txfifo = *src++;
            } else {
                *txfifo = 0xff;
            }
            txleft--;
        }
        while (rxleft && !pio_sm_is_rx_fifo_empty(_pio, _sm)) {
            if (dest) {
                *dest++ = *rxfifo;
            } else {
                (void)*rxfifo;
            }
            rxleft--;
        }
    }

    if (_spis.getBitOrder() == !MSBFIRST) {
        // Now we have data in recv but also need to flip it before returning to the app
        for (size_t i = 0; i < count; i++) {
            dest[i] = _helper.reverseByte(dest[i]);
        }
    }
    DEBUGSPI("SoftwareSPI::transfer completed");
}

void SoftwareSPI::beginTransaction(SPISettings settings) {
    DEBUGSPI("SoftwareSPI::beginTransaction(clk=%lu, bo=%s)", settings.getClockFreq(), (settings.getBitOrder() == MSBFIRST) ? "MSB" : "LSB");
    // Mask first: a usingInterrupt() handler must not run while the bus is set up again below.
    // It would take the bus as already set up for its settings and find it in reset or disabled
    // (SPI: its transfer then never completes) or at the new clock.
    _helper.maskInterrupts();
    if (_initted && settings == _spis) {
        DEBUGSPI("SoftwareSPI: Reusing existing initted SPI");
    } else {
        /* Only de-init if the clock changes frequency */
        if (settings.getClockFreq() != _spis.getClockFreq()) {
            DEBUGSPI("SoftwareSPI: initting SPI");
            float divider = (float)rp2040.f_cpu() / (float)settings.getClockFreq();
            divider /= _hwCS ? 4.0f : 4.0f;
            pio_sm_set_clkdiv(_pio, _sm, divider);
            DEBUGSPI("SoftwareSPI: divider=%f", divider);
        }
        _spis = settings;
        // Note we can only change frequency, not CPOL/CPHA (which would be physically not too useful anyway)
        _initted = true;
    }
}

void SoftwareSPI::endTransaction(void) {
    DEBUGSPI("SoftwareSPI::endTransaction()");
    _helper.unmaskInterrupts();
}

bool SoftwareSPI::setCS(pin_size_t pin) {
    if (pin < 1) {
        // CS is SCK+1, so has to be at least GPIO1
        return false;
    }
    if (!_running || (_cs == pin)) {
        _cs = pin;
        _sck = _cs - 1;
        return true;
    }
    return false;
}

bool SoftwareSPI::setSCK(pin_size_t pin) {
    if (!_running || (_sck == pin)) {
        _sck = pin;
        _cs = pin + 1;
        return true;
    }
    return false;
}

bool SoftwareSPI::setMISO(pin_size_t pin) {
    if (!_running || (_miso == pin)) {
        _miso = pin;
        return true;
    }
    return false;
}

bool SoftwareSPI::setMOSI(pin_size_t pin) {
    if (!_running || (_mosi == pin)) {
        _mosi = pin;
        return true;
    }
    return false;
}

void SoftwareSPI::begin(bool hwCS) {
    if (_running) {
        return;
    }
    DEBUGSPI("SoftwareSPI::begin(%d), rx=%d, cs=%d, sck=%d, tx=%d", hwCS, _miso, _cs, _sck, _mosi);
    float divider = (float)rp2040.f_cpu() / (float)_spis.getClockFreq();
    DEBUGSPI("SoftwareSPI: divider=%f", divider);
    if (!hwCS) {
        _spi = new PIOProgram(_helper.cpha(_spis) == SPI_CPHA_0 ? &spi_cpha0_program : &spi_cpha1_program);
        if (!_spi->prepare(&_pio, &_sm, &_off, _sck, 1)) {
            _running = false;
            delete _spi;
            _spi = nullptr;
            return;
        }
        pio_spi_init(_pio, _sm, _off, 8, divider / 4.0f, _helper.cpha(_spis), _helper.cpol(_spis), _sck, _mosi, _miso);
    } else {
        _spi = new PIOProgram(_helper.cpha(_spis) == SPI_CPHA_0 ? &spi_cpha0_cs_program : &spi_cpha1_cs_program);
        if (!_spi->prepare(&_pio, &_sm, &_off, _sck, 2)) {
            _running = false;
            delete _spi;
            _spi = nullptr;
            return;
        }
        pio_spi_cs_init(_pio, _sm, _off, 8, divider / 4.0f, _helper.cpha(_spis), _helper.cpol(_spis), _sck, _mosi, _miso);
    }
    _hwCS = hwCS;
    _bits = 8;
    // Give a default config in case user doesn't use beginTransaction
    beginTransaction(_spis);
    endTransaction();
    _running = true;
}

void SoftwareSPI::end() {
    DEBUGSPI("SoftwareSPI::end()");
    if (_initted) {
        DEBUGSPI("SoftwareSPI: deinitting currently active SPI");
        _initted = false;
        pio_sm_set_enabled(_pio, _sm, false);
        // TODO - We don't have a good PIOProgram reclamation method so this will possibly leak an SM
    }
    _spis = SPISettings(0, LSBFIRST, SPI_MODE0);
    _running = false;
}

void SoftwareSPI::setBitOrder(BitOrder order) {
    _spis = SPISettings(_spis.getClockFreq(), order, _spis.getDataMode());
    beginTransaction(_spis);
    endTransaction();
}

void SoftwareSPI::setDataMode(uint8_t uc_mode) {
    _spis = SPISettings(_spis.getClockFreq(), _spis.getBitOrder(), uc_mode);
    beginTransaction(_spis);
    endTransaction();
}

void SoftwareSPI::setClockDivider(uint8_t uc_div) {
    (void) uc_div; // no-op
}
