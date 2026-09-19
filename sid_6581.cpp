// =============================================================================
// sid_6581.cpp - SID 6581/8580 wrapper around the reSID16 engine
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

#include "sid_6581.h"
#include "resid16/sid.h"

SID_6581::SID_6581()
    : impl(new SID16()), pot_x(0xFF), pot_y(0xFF)
{
    impl->set_chip_model(MOS6581);
    // Must be enabled explicitly: ExternalFilter::enabled is otherwise
    // left uninitialized by the reSID16 constructor.
    impl->enable_external_filter(true);
    impl->reset();
}

SID_6581::~SID_6581() = default;

void SID_6581::reset()
{
    impl->reset();
}

uint8_t SID_6581::read(uint8_t reg)
{
    reg &= 0x1F;
    if (reg == 0x19) return pot_x;
    if (reg == 0x1A) return pot_y;
    return static_cast<uint8_t>(impl->read(reg));
}

void SID_6581::write(uint8_t reg, uint8_t data)
{
    impl->write(reg & 0x1F, data);
}

int16_t SID_6581::clock()
{
    impl->clock();
    // output() already clamps to 16 bits.
    return static_cast<int16_t>(impl->output());
}

void SID_6581::set_clock_hz(uint32_t hz)
{
    // The engine is clocked one CPU cycle at a time by the caller, so the
    // nominal clock rate is not needed here.
    (void)hz;
}

void SID_6581::set_chip_model_8580(bool is8580)
{
    impl->set_chip_model(is8580 ? MOS8580 : MOS6581);
}
