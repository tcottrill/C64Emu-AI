#pragma once

#include <cstdint>
#include <string>
#include <functional>
#include <vector>
#include <cstring> // for memset
#include <memory>


// =============================================================================
// CIA 6526 Complex Interface Adapter
//
// Timers follow Wolfgang Lorenz's "A Software Model of the CIA6526" as used
// by VICE (core/ciatimer.c): a per-cycle state word with the 2-cycle start,
// force-load and one-shot delays. The interrupt flag register follows VICE's
// core/ciacore.c delay pipeline (ifr_delay), default model is the old 6526
// (IRQ one cycle after the underflow); the 6526A/8521 timing is available
// with set_new_model(true).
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
    // Pins the chip actively drives, for resolving what is wired to the ports.
    uint8_t port_a_driven_low() const { return (uint8_t)(ddra & ~pra); }
    uint8_t port_b_driven_high() const { return (uint8_t)(ddrb & prb); }
    // Force PB6/PB7 to the timer A/B output levels where CRA/CRB bit 1 enables them.
    uint8_t apply_pb_timer_outputs(uint8_t pins) const;
    void flag_input(); // FLAG pin trigger

    // Serial pins are open drain: true means released/high. Change inputs
    // between execute_cycle calls, at the same boundary as CPU register I/O.
    // CNT rising edges synchronize SP sampling two subsequent clocks later.
    void set_sp_input(bool high) { sp_input = high; }
    void set_cnt_input(bool high);
    bool get_sp_output() const { return sp_output; }
    bool get_cnt_output() const { return cnt_output; }
    std::function<void(bool sp_released, bool cnt_released)> serial_output_callback;

    // CPU Interface
    uint8_t read(uint8_t reg);
    void write(uint8_t reg, uint8_t data);

    // Ticking: once per system cycle, BEFORE the CPU's bus access of that cycle.
    void execute_cycle();

    // TOD Clock - call this at 50Hz (PAL) or 60Hz (NTSC) from video sync
    void tod_tick();

    // Set the actual TOD input frequency (true = 50Hz/PAL, false = 60Hz/NTSC)
    void set_tod_input_frequency(bool is_50hz) { tod_input_50hz = is_50hz; }

    // false = MOS 6526 (C64, IRQ one cycle after the condition), true = 6526A/8521 (C64C)
    void set_new_model(bool on) { new_model = on; }

private:
    // ---- Timer state word (Lorenz model) ----
    enum : uint16_t {
        T_CR_START   = 0x001,   // CR bit 0
        T_COUNT2     = 0x002,
        T_STEP       = 0x004,   // one CNT / timer A underflow pulse
        T_CR_ONESHOT = 0x008,   // CR bit 3
        T_CR_FLOAD   = 0x010,   // CR bit 4 (strobe)
        T_PHI2IN     = 0x020,   // counting system clocks (CR bit 5 inverted)
        T_COUNT3     = 0x040,
        T_LOAD1      = 0x080,
        T_ONESHOT0   = 0x100,
        T_LOAD       = 0x200,
        T_OUT        = 0x400,   // underflow in this cycle
        T_COUNT      = 0x800,
        T_ONESHOT    = 0x1000
    };
    static constexpr uint16_t T_CR_MASK = T_CR_START | T_CR_ONESHOT | T_CR_FLOAD | T_PHI2IN;

    struct Timer {
        uint16_t cnt = 0xFFFF;
        uint16_t latch = 0xFFFF;
        uint16_t state = 0;
        bool toggle = false;    // PBx toggle flip-flop (tat/tbt)
        bool underflow = false; // set by step() when the timer underflowed this cycle
        void step();            // one system cycle
        void set_ctrl(uint8_t cr);
        void set_latch_lo(uint8_t v);
        void set_latch_hi(uint8_t v);
        bool running() const { return (state & T_CR_START) != 0; }
    };
    static uint16_t next_state(uint16_t s);

    // ---- IFR delay pipeline (VICE ciacore.c) ----
    enum : uint32_t {
        IRQ_ACK1   = 0x0001, IRQ_ACK0   = 0x0002, IRQ_ACK_1  = 0x0004, IRQ_ACK_2 = 0x0008,
        IRQ_D7SET1 = 0x0010, IRQ_D7SET0 = 0x0020, IRQ_D7SET_1 = 0x0040,
        IRQ_RAISE1 = 0x0100, IRQ_RAISE0 = 0x0200, IRQ_RAISE_1 = 0x0400,
        IRQ_READ0  = 0x1000, IRQ_READ1  = 0x2000, IRQ_READ2  = 0x4000,
        IRQ_CLEAR  = IRQ_ACK_2 | IRQ_D7SET_1 | IRQ_RAISE_1 | IRQ_READ2
    };
    static constexpr uint8_t IM_TA = 0x01, IM_TB = 0x02, IM_TOD = 0x04, IM_SDR = 0x08, IM_FLAG = 0x10, IM_SET = 0x80;

    bool new_model = false;

    // TOD input frequency (from video system)
    bool tod_input_50hz = false;  // false = 60Hz (NTSC), true = 50Hz (PAL)

    // Port Registers
    uint8_t pra = 0xFF, prb = 0xFF;
    uint8_t ddra = 0, ddrb = 0;
    uint8_t port_a_input = 0xFF, port_b_input = 0xFF;

    // Timers
    Timer ta, tb;

    // Control Registers (as written, strobe bit removed)
    uint8_t cra = 0, crb = 0;

    // Interrupts
    uint8_t icr_mask = 0;       // IMR
    uint8_t irqflags = 0;       // IFR incl. bit 7
    uint8_t new_irqflags = 0;   // conditions raised in this cycle
    uint8_t ack_irqflags = 0;   // bits acknowledged by the last ICR read (new model)
    uint32_t ifr_delay = 0;
    bool irq_line = false;
    bool icr_read_last_cycle = false;   // rdi == rclk-1 (timer B bug, old model)
    bool tb_bug = false;

    // Time of Day (TOD)
    uint8_t tod_10th = 0, tod_sec = 0, tod_min = 0, tod_hr = 1;
    uint8_t alarm_10th = 0, alarm_sec = 0, alarm_min = 0, alarm_hr = 0;
    bool tod_running = true, tod_latched = false;
    uint8_t tod_latch[4];
    int tod_divider = 0;  // Divider counter for 50/60Hz input to 10Hz output

    // Serial Port
    uint8_t sdr = 0;
    uint8_t tx_shift = 0, tx_buffer = 0, rx_shift = 0;
    unsigned tx_edges = 0, rx_bits = 0, rx_edges = 0;
    bool tx_buffered = false;
    bool sp_input = true, cnt_input = true;
    bool sp_output = true, cnt_output = true;
    bool cnt_rise_pending = false;
    uint8_t tx_load_pipe = 0, tx_clock_pipe = 0, serial_irq_pipe = 0;
    unsigned rx_sample_delay = 0;
    bool ta_underflow_previous = false;
    uint8_t cnt_history = 0x0f;
    bool serial_force_finish = false;
    void serial_cycle();
    void serial_direction_change(bool output);
    void serial_pins(bool sp, bool cnt);

    // Helpers
    void set_irq_flag(uint8_t bits);
    void run_ifr_cycle();
    void set_int(bool on);
    void increment_tod();
    void check_tod_alarm();
};
