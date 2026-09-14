// Open-collector IEC serial bus. Each line is LOW if ANY device pulls it.
// We track each side's "pull-low" intent; the line level is the OR of pulls.
#pragma once
#include <cstdint>

struct IECBus {
    // true = that side is actively pulling the line LOW.
    bool atn_c64 = false,  atn_drive = false;
    bool clk_c64 = false,  clk_drive = false;
    bool data_c64 = false, data_drive = false;

    // Line is LOW (asserted/true) if either side pulls it.
    bool atn_low()  const { return atn_c64  || atn_drive;  }
    bool clk_low()  const { return clk_c64  || clk_drive;  }
    bool data_low() const { return data_c64 || data_drive; }

    void reset() { *this = IECBus(); }
};
