#pragma once

#include <cstdint>
#include <string>
#include <functional>
#include <vector>
#include <cstring> // for memset
#include <memory>


// =============================================================================
// CIA 6526 Complex Interface Adapter
// =============================================================================

class CIA_6526 {
public:
    enum Registers {
        PRA = 0x00, PRB = 0x01, DDRA = 0x02, DDRB = 0x03,
        TALO = 0x04, TAHI = 0x05, TBLO = 0x06, TBHI = 0x07,
        TOD_10TH = 0x08, TOD_SEC = 0x09, TOD_MIN = 0x0A, TOD_HR = 0x0B,
        SDR = 0x0C, ICR = 0x0D, CRA = 0x0E, CRB = 0x0F
    };

    // External Hooks
    std::function<void(bool)> irq_callback;
    std::function<void(uint8_t, uint8_t)> port_a_callback; // Data, Direction
    std::function<void(uint8_t, uint8_t)> port_b_callback; // Data, Direction

    CIA_6526();
    void reset();

    // Port Interface
    void set_port_a_input(uint8_t value);
    void set_port_b_input(uint8_t value);
    uint8_t get_port_a_output();
    uint8_t get_port_b_output();
    void flag_input(); // FLAG pin trigger

    // CPU Interface
    uint8_t read(uint8_t reg);
    void write(uint8_t reg, uint8_t data);

    // Ticking
    void execute_cycle();
    
    // TOD Clock - call this at 50Hz (PAL) or 60Hz (NTSC) from video sync
    void tod_tick();
    
    // Set the actual TOD input frequency (true = 50Hz/PAL, false = 60Hz/NTSC)
    void set_tod_input_frequency(bool is_50hz) { tod_input_50hz = is_50hz; }

private:
    // TOD input frequency (from video system)
    bool tod_input_50hz = false;  // false = 60Hz (NTSC), true = 50Hz (PAL)
    
    // Port Registers
    uint8_t pra = 0xFF, prb = 0xFF;
    uint8_t ddra = 0, ddrb = 0;
    uint8_t port_a_input = 0xFF, port_b_input = 0xFF;

    // Timers
    uint16_t timer_a = 0xFFFF, timer_a_latch = 0xFFFF;
    uint16_t timer_b = 0xFFFF, timer_b_latch = 0xFFFF;
    bool timer_a_running = false, timer_b_running = false;
    bool timer_a_oneshot = false, timer_b_oneshot = false;
    bool timer_a_pb6_output = false, timer_a_toggle = false;
    bool timer_b_pb7_output = false, timer_b_toggle = false;
    bool timer_b_count_ta = false; // Cascade mode

    // Control Registers
    uint8_t cra = 0, crb = 0;

    // Interrupts
    uint8_t icr_data = 0, icr_mask = 0;

    // Time of Day (TOD)
    uint8_t tod_10th = 0, tod_sec = 0, tod_min = 0, tod_hr = 1;
    uint8_t alarm_10th = 0, alarm_sec = 0, alarm_min = 0, alarm_hr = 0;
    bool tod_running = true, tod_latched = false;
    uint8_t tod_latch[4];
    int tod_divider = 0;  // Divider counter for 50/60Hz input to 10Hz output

    // Serial Port
    uint8_t sdr = 0;
    int sdr_count = 0;
    bool sdr_pending = false;

    // Helpers
    void timer_a_underflow();
    void timer_b_underflow();
    void increment_tod();
    void update_irq();
};
