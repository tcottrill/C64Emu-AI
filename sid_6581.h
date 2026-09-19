#pragma once
#include <cstdint>
#include <memory>

// =============================================================================
// sid_6581.h - SID 6581/8580 wrapper around the reSID16 engine
// =============================================================================
//
// This file is a wrapper around reSID, a MOS6581 SID emulator engine,
// Copyright (C) 2010 Dag Lem <resid@nimrod.no>, as modified for the
// SIDKick pico firmware (Copyright (C) Carsten Dachsbacher), and further
// modified for C64Emu (true single-cycle clocking, MSVC portability).
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// See resid16/COPYING for a copy of the GNU General Public License.
// =============================================================================

// Forward declaration only: the reSID16 headers define macros/typedefs
// (reg8, likely/unlikely, ...) that must not leak into the emulator headers.
class SID16;

class SID_6581 {
public:
    SID_6581();
    ~SID_6581();

    SID_6581(const SID_6581&) = delete;
    SID_6581& operator=(const SID_6581&) = delete;

    void reset();

    uint8_t read(uint8_t reg);
    void write(uint8_t reg, uint8_t data);
    int16_t clock();

    // Configuration
    void set_clock_hz(uint32_t hz);
    void set_potentiometers(uint8_t x, uint8_t y) { pot_x = x; pot_y = y; }
    void set_chip_model_8580(bool is8580);

private:
    std::unique_ptr<SID16> impl;

    // Paddle inputs ($D419/$D41A) are handled by the wrapper.
    uint8_t pot_x;
    uint8_t pot_y;
};
