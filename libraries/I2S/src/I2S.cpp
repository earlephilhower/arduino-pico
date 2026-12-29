/*
    I2SIn and I2SOut for Raspberry Pi Pico
    Implements one or more I2S interfaces using DMA

    Copyright (c) 2022 Earle F. Philhower, III <earlephilhower@yahoo.com>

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
#include <wiring_private.h> // __shim
#include "I2S.h"
#include "pio_i2s.pio.h"
#include <pico/stdlib.h>
#include <hardware/pll.h>


I2S::I2S(PinMode direction, pin_size_t bclk, pin_size_t data, pin_size_t mclk, pin_size_t data_rx) {
    _running = false;
    _bps = 16;
    _writtenHalf = false;
    _isInput = direction == INPUT || direction == INPUT_PULLUP;
    _isOutput = direction == OUTPUT || direction == INPUT_PULLUP;
    _pinBCLK = bclk;
    _pinDOUT = data;
    _pinDIN = direction == INPUT ? data : data_rx;
    _pinMCLK = mclk;
    _MCLKenabled = false;
#ifdef PIN_I2S_BCLK
    _pinBCLK = PIN_I2S_BCLK;
#endif

#ifdef PIN_I2S_DOUT
    if (_isOutput) {
        _pinDOUT = PIN_I2S_DOUT;
    }
#endif

#ifdef PIN_I2S_DIN
    if (_isInput) {
        _pinDIN = PIN_I2S_DIN;
    }
#endif
    _freq = 48000;
    _arbInput = nullptr;
    _cbdInput = nullptr;
    _arbOutput = nullptr;
    _cbdOutput = nullptr;
    _buffers = 6;
    _bufferWords = 0;
    _silenceSample = 0;
    _isLSBJ = false;
    _isTDM = false;
    _tdmChannels = 8;
    _swapClocks = false;
    _multMCLK = 256;
    _isSlave = false;
    _pgm = nullptr;
    _i2sMCLK = nullptr;
}

I2S::~I2S() {
    end();
}

bool I2S::setBCLK(pin_size_t pin) {
    if (_running || (pin > __GPIOCNT - 1)) {
        return false;
    }
    _pinBCLK = pin;
    return true;
}

bool I2S::setMCLK(pin_size_t pin) {
    if (_running || (pin >= __GPIOCNT)) {
        return false;
    }
    _pinMCLK = pin;
    return true;
}

bool I2S::setSlave() {
    if (_running) {
        return false;
    }
    _isSlave = true;
    return true;
}

bool I2S::setDATA(pin_size_t pin) {
    if (_running || (pin >= __GPIOCNT) || (_isOutput && _isInput)) {
        return false;
    }
    if (_isOutput) {
        _pinDOUT = pin;
    } else {
        _pinDIN = pin;
    }
    return true;
}

bool I2S::setDOUT(pin_size_t pin) {
    if (_running || (pin >= __GPIOCNT)) {
        return false;
    }
    _pinDOUT = pin;
    return true;
}

bool I2S::setDIN(pin_size_t pin) {
    if (_running || (pin >= __GPIOCNT)) {
        return false;
    }
    _pinDIN = pin;
    return true;
}

bool I2S::setBitsPerSample(int bps) {
    if (_running || ((bps != 8) && (bps != 16) && (bps != 24) && (bps != 32))) {
        return false;
    }
    _bps = bps;
    return true;
}

bool I2S::setBuffers(size_t buffers, size_t bufferWords, int32_t silenceSample) {
    if (_running || (buffers < 3) || (bufferWords < 8)) {
        return false;
    }
    _buffers = buffers;
    _bufferWords = bufferWords;
    _silenceSample = silenceSample;
    return true;
}

bool I2S::setFrequency(int newFreq) {
    _freq = newFreq;
    if (_running) {
        if (_isSlave) {
            pio_sm_set_clkdiv_int_frac(_pio, _sm, 1, 0);
        } else {
            if (_MCLKenabled) {
                pio_sm_set_clkdiv_int_frac(_pio, _sm, _bitClkDivider(), 0);
                if (_i2sMCLK) {
                    pio_sm_set_clkdiv_int_frac(_pioMCLK, _smMCLK, _MCLKDivider(), 0);
                }
            } else {
                float bitClk = _freq * _bps * (_isTDM ? (double)_tdmChannels : 2.0) /* channels */ * (_isInput && _isOutput ? 4.0 : 2.0) /* edges per clock */;
                pio_sm_set_clkdiv(_pio, _sm, (float)clock_get_hz(clk_sys) / bitClk);
            }
        }
    }
    return true;
}

bool I2S::setSysClk(int samplerate) { // optimise sys_clk for desired samplerate
    if (_MCLKenabled) {
        // MCLK is divided down from the system clock by a whole number and the bit clock follows
        // it, so the sample rate is only as accurate as the system clock is close to a multiple
        // of MCLK.  Look for the PLL setting which comes closest, within the range of system
        // clocks used by the table below.
#ifdef PICO_RP2350
        const uint32_t minHz = 100000000, maxHz = 156000000;
#else
        const uint32_t minHz = 150000000, maxHz = 216000000;
#endif
        uint32_t mClk = (uint32_t)_multMCLK * samplerate * 2 /* edges per clock */;
        uint32_t best = 0;
        uint64_t bestError = UINT64_MAX; // In parts per billion of the sample rate
        uint32_t bestDistance = UINT32_MAX;
        for (uint32_t fbdiv = PICO_PLL_VCO_MIN_FREQ_HZ / XOSC_HZ; mClk && (fbdiv <= PICO_PLL_VCO_MAX_FREQ_HZ / XOSC_HZ); fbdiv++) {
            uint32_t vco = fbdiv * XOSC_HZ;
            if (vco < PICO_PLL_VCO_MIN_FREQ_HZ) {
                continue;
            }
            for (uint32_t postdiv1 = 1; postdiv1 <= 7; postdiv1++) {
                for (uint32_t postdiv2 = 1; postdiv2 <= postdiv1; postdiv2++) {
                    if (vco % (postdiv1 * postdiv2)) {
                        continue;
                    }
                    uint32_t hz = vco / (postdiv1 * postdiv2);
                    if ((hz < minHz) || (hz > maxHz) || (hz < mClk)) {
                        continue;
                    }
                    uint64_t error = (uint64_t)(hz % mClk) * 1000000000ULL / hz;
                    uint32_t distance = hz > (uint32_t)F_CPU ? hz - (uint32_t)F_CPU : (uint32_t)F_CPU - hz;
                    // Stay as close as possible to the configured CPU speed between equals
                    if ((error < bestError) || ((error == bestError) && (distance < bestDistance))) {
                        best = hz;
                        bestError = error;
                        bestDistance = distance;
                    }
                }
            }
        }
        if (best) {
            return set_sys_clock_hz(best, false);
        }
    }
    if (_isInput && _isOutput) {
        samplerate *= 2; // We need 4 clocks per bit, not 2, in dual mode
    }
    int rate;
    // Numbers taken from I2SBrute either at 0.0% error or a "reasonable" if not minimal
#ifdef PICO_RP2350
    switch (samplerate) {
    case 8000:
    case 16000:
    case 24000:
    case 32000:
    case 48000:
    case 96000:
        rate = 153600; // Very mild overclock
        break;
    case 64000:
        rate = 102400;
        break;
    case 192000:
        rate = 147600;
        break;
    case 11025:
        rate = 156000; // Mild overclock
        break;
    case 22050:
        rate = 120000;
        break;
    case 44100:
        rate = 144000;
        break;
    case 88200:
        rate = 135600;
        break;
    default:
        rate = F_CPU; // unknown, don't change
        break;
    }
#else
    switch (samplerate) {
    case 8000:
    case 24000:
        rate = 192000;
        break;
    case 16000:
    case 32000:
    case 48000:
    case 96000:
        rate = 153600;
        break;
    case 64000:
        rate = 213000; // Mild overclock, OTW we drop 50% in speed
        break;
    case 192000:
        rate = 196800;
        break;
    case 11025:
        rate = 204000; // Very mild overclock
        break;
    case 22050:
        rate = 216000; // Mild overclock
        break;
    case 44100:
    case 88200:
        rate = 192000;
        break;
    default:
        rate = F_CPU;
        break;
    }
#endif
    return set_sys_clock_khz(rate, false);
}

bool I2S::setMCLKmult(int mult) {
    if (_running) {
        return false;
    }
    if ((mult % 64) == 0) {
        _MCLKenabled = true;
        _multMCLK = mult;
        return true;
    }
    return false;
}

bool I2S::setLSBJFormat() {
    if (_running || !_isOutput || _isInput) {
        return false;
    }
    _isLSBJ = true;
    return true;
}

bool I2S::setTDMFormat() {
    if (_running || !_isOutput) {
        return false;
    }
    _isTDM = true;
    return true;
}

bool I2S::setTDMChannels(int channels) {
    if (_running || !_isOutput) {
        return false;
    }
    _tdmChannels = channels;
    return true;
}

bool I2S::swapClocks() {
    if (_running) {
        return false;
    }
    _swapClocks = true;
    return true;
}

void I2S::onTransmit(void(*fn)(void)) {
    onTransmit(__shim, (void *)fn);
}

void I2S::onTransmit(void(*fn)(void *), void *cbData) {
    if (_isOutput) {
        _cbdOutput = fn;
        _cbdataOutput = cbData;
        if (_running) {
            _arbOutput->setCallback(_cbdOutput, _cbdataOutput);
        }
    }
}

void I2S::onReceive(void(*fn)(void)) {
    onReceive(__shim, (void *)fn);
}

void I2S::onReceive(void(*fn)(void *), void *cbData) {
    if (_isInput) {
        _cbdInput = fn;
        _cbdataInput = cbData;
        if (_running) {
            _arbInput->setCallback(_cbdInput, _cbdataInput);
        }
    }
}

int I2S::_MCLKDivider() {
    int mClk = _multMCLK * _freq * 2.0 /* edges per clock */;
    int div = clock_get_hz(clk_sys) / mClk;
    return div > 0 ? div : 1;
}

int I2S::_bitClkDivider() {
    // PIO clocks per sample for the bit clock and for MCLK
    int bitClkPerSample = _bps * (_isTDM ? _tdmChannels : 2) /* channels */ * (_isInput && _isOutput ? 4 : 2) /* edges per clock */;
    int mClkPerSample = _multMCLK * 2 /* edges per clock */;

    // Both dividers are whole numbers.  Dividing the system clock separately for each of them
    // leaves MCLK at something other than _multMCLK times the sample rate unless the system
    // clock happens to be a multiple of both.  Derive the bit clock divider from the MCLK one
    // instead, so that the two clocks always keep their ratio.
    int mClkSysPerSample = _MCLKDivider() * mClkPerSample;
    if ((mClkSysPerSample % bitClkPerSample) == 0) {
        return mClkSysPerSample / bitClkPerSample;
    }

    // The ratio between the clocks is not a whole number, they can only be approximated
    int div = clock_get_hz(clk_sys) / (_freq * bitClkPerSample);
    return div > 0 ? div : 1;
}

void I2S::MCLKbegin() {
    int off = 0;
    _i2sMCLK = new PIOProgram(&pio_i2s_mclk_program);
    _i2sMCLK->prepare(&_pioMCLK, &_smMCLK, &off, _pinMCLK, 1); // not sure how to use the same PIO
    pio_i2s_MCLK_program_init(_pioMCLK, _smMCLK, off, _pinMCLK);
    pio_sm_set_clkdiv_int_frac(_pioMCLK, _smMCLK, _MCLKDivider(), 0);
    pio_sm_set_enabled(_pioMCLK, _smMCLK, true);
}

pio_program_t *I2S::swap2SideSet(const pio_program_t *in) {
    int size = (sizeof(*in) + 4) % ~3; // Round up to nearest 32b word for alignment purposes
    size += in->length * sizeof(uint16_t);
    uint8_t *mem = (uint8_t *)malloc(size);
    memcpy(mem, in, sizeof(*in));
    pio_program_t *out = (pio_program_t *)mem;
    out->instructions = (uint16_t *)(mem + ((sizeof(*in) + 4) % ~3)); // Place the insn memory right after the struct
    uint16_t *dest = (uint16_t *)out->instructions;
    const uint16_t *src = in->instructions;
    for (int i = 0; i < in->length; i++) {
        uint16_t insn = src[i];
        uint16_t a = (insn & (1 << 12)) >> 1; // Move upper sideset bit down
        uint16_t b = (insn & (1 << 11)) << 1; // Move lower sideset bit up
        insn &= ~((1 << 12) | (1 << 11));
        insn |= a | b;
        dest[i] = insn;
    }
    return out;
}


bool I2S::begin() {
    if (_running) {
        return false;
    }

    _running = true;
    _hasPeeked = false;
    _isHolding = 0;

    // Determine the proper base program for the PIO
    // Probably should have started API with an enum/bitmask instead of bunch of flags, but we're here now...
    const pio_program *pgm;
    void (*init)(PIO pio, uint sm, uint offset, uint data_in_pin, uint data_out_pin, uint clock_pin_base, uint bits, uint channels);
    const int _SLAVE = 1 << 0;
    const int _OUTPUT = 1 << 1;
    const int _INPUT = 1 << 2;
    const int _TDM = 1 << 3;
    const int _LSBJ = 1 << 4;
    int selector = (_isSlave ? _SLAVE : 0) | (_isOutput ? _OUTPUT : 0) | (_isInput ? _INPUT : 0) | (_isTDM ? _TDM : 0) | (_isLSBJ ? _LSBJ : 0);
    switch (selector) {
    case _SLAVE + _OUTPUT:
        if (_bps > 16) {
            pgm = &pio_i2s_out_slave_32_program;
        } else {
            pgm = &pio_i2s_out_slave_16_program;
        }
        init = pio_i2s_out_slave_program_init;
        break;
    case _OUTPUT + _INPUT + _TDM:
        pgm = &pio_tdm_inout_program;
        init = pio_tdm_inout_program_init;
        break;
    case _OUTPUT + _INPUT:
        pgm = &pio_i2s_inout_program;
        init = pio_i2s_inout_program_init;
        break;
    case _OUTPUT + _TDM:
        pgm = &pio_tdm_out_program;
        init = pio_tdm_out_program_init;
        break;
    case _OUTPUT + _LSBJ:
        pgm = &pio_lsbj_out_program;
        init = pio_lsbj_out_program_init;
        break;
    case _OUTPUT:
        pgm = &pio_i2s_out_program;
        init = pio_i2s_out_program_init;
        break;
    case _SLAVE + _INPUT:
        pgm = &pio_i2s_in_slave_program;
        init = pio_i2s_in_slave_program_init;
        break;
    case _INPUT:
        pgm = &pio_i2s_in_program;
        init = pio_i2s_in_program_init;
        break;
    default:
        // Unsupported combination!
        _running = false;
        return false;
    }

    if (_swapClocks) {
        // If we swap, we need to save the generated bits and free on ::end
        _pgm = swap2SideSet(pgm);
        _i2s = new PIOProgram(_pgm);
    } else {
        _i2s = new PIOProgram(pgm);
    }

    // With the RP2350B there is a GPIO-base offset for PIOs, so need to pass the min/max pins to PIOProgram to set appropriately
    int minpin, maxpin;
    if (_isOutput && _isInput) {
        minpin = std::min(std::min((int)_pinDOUT, (int)_pinDIN), (int)_pinBCLK);
        maxpin = std::max(std::min((int)_pinDOUT, (int)_pinDIN), (int)_pinBCLK + 1);
    } else if (_isOutput) {
        minpin = std::min((int)_pinDOUT, (int)_pinBCLK);
        maxpin = std::max((int)_pinDOUT, (int)_pinBCLK + 1);
    } else {
        minpin = std::min((int)_pinDIN, (int)_pinBCLK);
        maxpin = std::max((int)_pinDIN, (int)_pinBCLK + 1);
    }

    int off = 0;
    if (!_i2s->prepare(&_pio, &_sm, &off, minpin, maxpin - minpin + 1)) {
        _running = false;
        free(_pgm);
        delete _i2s;
        _i2s = nullptr;
        return false;
    }

    init(_pio, _sm, off, _pinDIN, _pinDOUT, _pinBCLK, _bps, _tdmChannels);

    setFrequency(_freq);

    // Start MCLK if needed
    if (_MCLKenabled) {
        MCLKbegin();
    }

    // Calculate what to send on under/overflow based on the bits
    if (_bps == 8) {
        uint8_t a = _silenceSample & 0xff;
        _silenceSample = (a << 24) | (a << 16) | (a << 8) | a;
    } else if (_bps == 16) {
        uint16_t a = _silenceSample & 0xffff;
        _silenceSample = (a << 16) | a;
    }

    // Ensure a safe minimum if no buffersize is set
    if (!_bufferWords) {
        _bufferWords = 64 * (_bps == 32 ? 2 : 1);
    }

    // Generate the input ARB for DMA to RAM
    if (_isInput) {
        _arbInput = new AudioBufferManager(_buffers, _bufferWords, _silenceSample, INPUT);
        if (!_arbInput->begin(pio_get_dreq(_pio, _sm, false), (volatile void *)&_pio->rxf[_sm])) {
            _running = false;
            delete _arbInput;
            _arbInput = nullptr;
            free(_pgm);
            _pgm = nullptr;
            delete _i2s;
            _i2s = nullptr;
            return false;
        }
        if (_cbdInput) {
            _arbInput->setCallback(_cbdInput, _cbdataInput);
        }
    }

    // Generate the output ARB to dump from RAM to I2S
    if (_isOutput) {
        _arbOutput = new AudioBufferManager(_buffers, _bufferWords, _silenceSample, OUTPUT);
        if (!_arbOutput->begin(pio_get_dreq(_pio, _sm, true), &_pio->txf[_sm])) {
            _running = false;
            delete _arbOutput;
            _arbOutput = nullptr;
            delete _arbInput;
            _arbInput = nullptr;
            free(_pgm);
            _pgm = nullptr;
            delete _i2s;
            _i2s = nullptr;
            return false;
        }
        if (_cbdOutput) {
            _arbOutput->setCallback(_cbdOutput, _cbdataOutput);
        }
    }

    // Start the ball rolling!
    pio_sm_set_enabled(_pio, _sm, true);

    return true;
}

bool I2S::end() {
    if (_running) {
        if (_MCLKenabled) {
            pio_sm_set_enabled(_pioMCLK, _smMCLK, false);
            delete _i2sMCLK;
            _i2sMCLK = nullptr;
        }
        pio_sm_set_enabled(_pio, _sm, false);
        _running = false;
        delete _arbOutput;
        _arbOutput = nullptr;
        delete _arbInput;
        _arbInput = nullptr;
        free(_pgm);
        _pgm = nullptr;
        delete _i2s;
        _i2s = nullptr;
    }
    return true;
}

int I2S::available() {
    if (!_running || !_isInput) {
        return 0;
    } else {
        auto avail = _arbInput->available();
        avail *= 4; // 4 bytes per 32-bits
        if (_bps < 24) {
            avail += _isHolding / 8;
        }
        return avail;
    }
}

int I2S::read() {
    if (!_running || !_isInput) {
        return 0;
    }

    if (_hasPeeked) {
        _hasPeeked = false;
        return _peekSaved;
    }

    if (_isHolding <= 0) {
        read(&_holdWord, true);
        _isHolding = 32;
    }

    int ret;
    switch (_bps) {
    case 8:
        ret = _holdWord >> 24;
        _holdWord <<= 8;
        _isHolding -= 8;
        return ret;
    case 16:
        ret = _holdWord >> 16;
        _holdWord <<=  16;
        _isHolding -= 16;
        return ret;
    case 24:
    case 32:
    default:
        ret = _holdWord;
        _isHolding = 0;
        return ret;
    }
}

int I2S::peek() {
    if (!_running || !_isInput) {
        return 0;
    }
    if (!_hasPeeked) {
        _peekSaved = read();
        _hasPeeked = true;
    }
    return _peekSaved;
}

void I2S::flush() {
    if (_running) {
        if (_isOutput) {
            _arbOutput->flush();
        }
        if (_isInput) {
            _arbInput->flush();
        }
    }
}

size_t I2S::_writeNatural(int32_t s) {
    if (!_running || !_isOutput) {
        return 0;
    }
    switch (_bps) {
    case 8:
        _holdWord |= s & 0xff;
        if (_isHolding >= 24) {
            auto ret = write(_holdWord, true);
            _holdWord = 0;
            _isHolding = 0;
            return ret;
        } else {
            _holdWord <<= 8;
            _isHolding += 8;
            return 1;
        }
    case 16:
        _holdWord |= s & 0xffff;
        if (_isHolding) {
            auto ret = write(_holdWord, true);
            _holdWord = 0;
            _isHolding = 0;
            return ret;
        } else {
            _holdWord <<= 16;
            _isHolding = 16;
            return 1;
        }
    case 24:
    case 32:
    default:
        return write(s, true);
    }
}

size_t I2S::write(int32_t val, bool sync) {
    if (!_running || !_isOutput) {
        return 0;
    }
    return _arbOutput->write(val, sync);
}

size_t I2S::write8(int8_t l, int8_t r) {
    if (!_running || !_isOutput) {
        return 0;
    }
    int16_t o = (l << 8) | (r & 0xff);
    return write((int16_t) o);
}

size_t I2S::write16(int16_t l, int16_t r) {
    if (!_running || !_isOutput) {
        return 0;
    }
    int32_t o = (l << 16) | (r & 0xffff);
    return write((int32_t)o, true);
}

size_t I2S::write24(int32_t l, int32_t r) {
    return write32(l, r);
}

size_t I2S::write32(int32_t l, int32_t r) {
    if (!_running || !_isOutput) {
        return 0;
    }
    write((int32_t)l);
    write((int32_t)r);
    return 1;
}

size_t I2S::read(int32_t *val, bool sync) {
    if (!_running || !_isInput) {
        return 0;
    }
    return _arbInput->read((uint32_t *)val, sync);
}

bool I2S::read8(int8_t *l, int8_t *r) {
    if (!_running || !_isInput) {
        return false;
    }
    if (_isHolding) {
        *l = (_holdWord >> 8) & 0xff;
        *r = (_holdWord >> 0) & 0xff;
        _isHolding = 0;
    } else {
        read(&_holdWord, true);
        _isHolding = 16;
        *l = (_holdWord >> 24) & 0xff;
        *r = (_holdWord >> 16) & 0xff;
    }
    return true;
}

bool I2S::read16(int16_t *l, int16_t *r) {
    if (!_running || !_isInput) {
        return false;
    }
    int32_t o;
    read(&o, true);
    *l = (o >> 16) & 0xffff;
    *r = (o >> 0) & 0xffff;
    return true;
}

bool I2S::read24(int32_t *l, int32_t *r) {
    if (!_running || !_isInput) {
        return false;
    }
    read32(l, r);
    // 24-bit samples are read right-aligned, so left-align them to keep the binary point between 33.32
    *l <<= 8;
    *r <<= 8;
    return true;
}

bool I2S::read32(int32_t *l, int32_t *r) {
    if (!_running || !_isInput) {
        return false;
    }
    read(l, true);
    read(r, true);
    return true;
}

size_t I2S::read(uint8_t *buffer, size_t size) {
    // We can only read 32-bit chunks here
    if (size & 0x3 || !_running || !_isInput) {
        return 0;
    }
    return 4 * _arbInput->read((uint32_t *)buffer, size / sizeof(uint32_t), false);
}

size_t I2S::write(const uint8_t *buffer, size_t size) {
    // We can only write 32-bit chunks here
    if (size & 0x3 || !_running || !_isOutput) {
        return 0;
    }
    return 4 * _arbOutput->write((const uint32_t *)buffer, size / sizeof(uint32_t), false);
}

int I2S::availableForWrite() {
    if (!_running || !_isOutput) {
        return 0;
    } else {
        auto avail = _arbOutput->available();
        avail *= 4; // 4 bytes per 32-bits
        if (_bps < 24 && _isInput) {
            avail += _isHolding / 8;
        }
        return avail;
    }
}
