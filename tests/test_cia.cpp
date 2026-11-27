// CIA 6526 timer/interrupt timing. Expected values are those of the Lorenz
// timer model (VICE ciatimer.c) and the VICE IFR pipeline for the old 6526,
// validated against the Lorenz test suite (CIA1TA..CIA2TB, ICR01, IMR, ONESHOT,
// FLIPOS, CIA1TAB, CIAxPB6/7) on 2026-09-23. This is a regression guard.
#include "microtest.h"
#include "../cia_6526.h"

struct Rig {
    CIA_6526 cia;
    int irq_on_cycle = -1, cycle = 0;
    bool irq = false;
    Rig() {
        cia.irq_callback = [this](bool a) { if (a && !irq) irq_on_cycle = cycle; irq = a; };
    }
    void step(int n = 1) { while (n--) { cycle++; cia.execute_cycle(); } }
};

static void test_start_delay_and_period() {
    // Latch 5, start: the counter holds for 2 cycles, then counts; underflow
    // in cycle 7 reloads at once and the reload cycle does not count, so the
    // period is latch+1 (next underflow in cycle 13).
    Rig r;
    r.cia.write(CIA_6526::TALO, 5);
    r.cia.write(CIA_6526::TAHI, 0);
    CHECK_EQ(r.cia.read(CIA_6526::TALO), 5);
    r.cia.write(CIA_6526::ICR, 0x81);
    r.cia.write(CIA_6526::CRA, 0x01);
    const int expect[] = { 5, 5, 4, 3, 2, 1, 5, 5, 4, 3, 2, 1, 5 };
    for (int i = 0; i < 13; ++i) { r.step(); CHECK_EQ(r.cia.read(CIA_6526::TALO), expect[i]); }
}

static void test_icr_and_irq_delay() {
    // Underflow in cycle 7: ICR shows the flag in 7 without bit 7; the IRQ line
    // and bit 7 follow one cycle later (6526). Reading ICR clears it.
    Rig q;
    q.cia.write(CIA_6526::TALO, 5);
    q.cia.write(CIA_6526::TAHI, 0);
    q.cia.write(CIA_6526::ICR, 0x81);
    q.cia.write(CIA_6526::CRA, 0x01);
    q.step(7);
    CHECK(!q.irq);
    q.step();
    CHECK(q.irq);
    CHECK_EQ(q.irq_on_cycle, 8);
    CHECK_EQ(q.cia.read(CIA_6526::ICR), 0x81);
    CHECK(!q.irq);                           // line drops with the read
    q.step();
    CHECK_EQ(q.cia.read(CIA_6526::ICR), 0x80);  // bit 7 lingers one cycle
    q.step(2);
    CHECK_EQ(q.cia.read(CIA_6526::ICR), 0x00);
}

static void test_icr_read_in_underflow_cycle() {
    // Lorenz ICR01: read at t (the underflow cycle) returns $01 and no IRQ follows.
    Rig r;
    r.cia.write(CIA_6526::TALO, 5);
    r.cia.write(CIA_6526::TAHI, 0);
    r.cia.write(CIA_6526::ICR, 0x81);
    r.cia.write(CIA_6526::CRA, 0x01);
    r.step(7);
    CHECK_EQ(r.cia.read(CIA_6526::ICR), 0x01);
    r.step(3);
    CHECK(!r.irq);
}

static void test_oneshot_stops() {
    // ONESHOT: CRA reads $09 the cycle before the underflow and $08 from the
    // underflow cycle on; the counter stays reloaded.
    Rig r;
    r.cia.write(CIA_6526::TALO, 5);
    r.cia.write(CIA_6526::TAHI, 0);
    r.cia.write(CIA_6526::CRA, 0x09);
    r.step(6);
    CHECK_EQ(r.cia.read(CIA_6526::CRA), 0x09);
    r.step();
    CHECK_EQ(r.cia.read(CIA_6526::CRA), 0x08);
    r.step(5);
    CHECK_EQ(r.cia.read(CIA_6526::TALO), 5);
}

static void test_imr_write_raises_pending() {
    // IMR: enabling a mask bit while its flag is already set raises the IRQ
    // (two cycles later on the 6526).
    Rig r;
    r.cia.write(CIA_6526::TALO, 2);
    r.cia.write(CIA_6526::TAHI, 0);
    r.cia.write(CIA_6526::CRA, 0x09);
    r.step(10);
    CHECK(!r.irq);
    r.cia.write(CIA_6526::ICR, 0x81);
    CHECK(!r.irq);
    r.step();
    CHECK(!r.irq);
    r.step();
    CHECK(r.irq);
}

static void test_pb6_toggle() {
    // PB6 output in toggle mode: high on start, flips at each underflow.
    Rig r;
    r.cia.write(CIA_6526::DDRB, 0x00);
    r.cia.write(CIA_6526::TALO, 2);
    r.cia.write(CIA_6526::TAHI, 0);
    r.cia.write(CIA_6526::CRA, 0x07);         // start, PB6 on, toggle
    CHECK(r.cia.read(CIA_6526::PRB) & 0x40);
    r.step(4);                                 // underflow in cycle 4 (latch 2 -> 2,2,1,0)
    CHECK(!(r.cia.read(CIA_6526::PRB) & 0x40));
    r.step(3);
    CHECK(r.cia.read(CIA_6526::PRB) & 0x40);
}

static void test_tod_reset_alarm_and_hour12() {
    // After reset the clock is stopped until the tenths register is written.
    {
        Rig r;
        for (int i = 0; i < 30; ++i) r.cia.tod_tick();
        CHECK_EQ(r.cia.read(CIA_6526::TOD_10TH), 0);
        r.cia.write(CIA_6526::TOD_10TH, 0);          // start
        for (int i = 0; i < 6; ++i) r.cia.tod_tick();   // CRA bit 7 = 0: 60 Hz input
        CHECK_EQ(r.cia.read(CIA_6526::TOD_10TH), 1);
    }
    // A restart begins a full tenth: counts from before the stop are dropped.
    {
        Rig r;
        r.cia.write(CIA_6526::TOD_10TH, 0);
        for (int i = 0; i < 4; ++i) r.cia.tod_tick();
        r.cia.write(CIA_6526::TOD_HR, 1);            // stop
        r.cia.write(CIA_6526::TOD_10TH, 0);          // restart
        for (int i = 0; i < 5; ++i) r.cia.tod_tick();
        CHECK_EQ(r.cia.read(CIA_6526::TOD_10TH), 0);
        r.cia.tod_tick();
        CHECK_EQ(r.cia.read(CIA_6526::TOD_10TH), 1);
    }
    // Writing hour 12 to the clock flips AM/PM; writing it to the alarm does not.
    {
        Rig r;
        r.cia.write(CIA_6526::TOD_HR, 0x12);
        CHECK_EQ(r.cia.read(CIA_6526::TOD_HR), 0x92);
        r.cia.read(CIA_6526::TOD_10TH);              // release the read latch
        r.cia.write(CIA_6526::TOD_HR, 0x92);
        CHECK_EQ(r.cia.read(CIA_6526::TOD_HR), 0x12);
        r.cia.read(CIA_6526::TOD_10TH);
    }
    // The alarm is compared when a register is written, not only on a tick:
    // setting the alarm to the current time raises the TOD interrupt.
    {
        Rig r;
        r.cia.write(CIA_6526::ICR, 0x84);
        r.cia.write(CIA_6526::CRB, 0x80);            // TOD writes go to the alarm
        r.cia.write(CIA_6526::TOD_HR, 1);            // reset time is 01:00:00.0
        r.step(4);
        CHECK(r.irq);
        CHECK_EQ(r.cia.read(CIA_6526::ICR) & 0x04, 0x04);
    }
}

static void run_all() {
    test_tod_reset_alarm_and_hour12();
    // Hours captures all four digits until AFTER the tenths read.
    for (int pal = 0; pal < 2; ++pal) {
        Rig r;
        r.cia.write(CIA_6526::CRA, pal ? 0x80 : 0);
        r.cia.write(CIA_6526::TOD_HR, 1);
        r.cia.write(CIA_6526::TOD_SEC, 0x59);
        r.cia.write(CIA_6526::TOD_10TH, 9);
        CHECK_EQ(r.cia.read(CIA_6526::TOD_HR), 1);
        for (int i = 0; i < (pal ? 5 : 6); ++i) r.cia.tod_tick();
        CHECK_EQ(r.cia.read(CIA_6526::TOD_SEC), 0x59);
        CHECK_EQ(r.cia.read(CIA_6526::TOD_MIN), 0);
        CHECK_EQ(r.cia.read(CIA_6526::TOD_10TH), 9);
        CHECK_EQ(r.cia.read(CIA_6526::TOD_10TH), 0);
        CHECK_EQ(r.cia.read(CIA_6526::TOD_MIN), 1);
    }
    // SDR writes in input mode must not manufacture received bytes/interrupts.
    for (int model = 0; model < 2; ++model) {
        Rig r;
        r.cia.set_new_model(model != 0);
        r.cia.write(CIA_6526::ICR, 0x88);
        r.cia.write(CIA_6526::TALO, 2);
        r.cia.write(CIA_6526::TAHI, 0);
        r.cia.write(CIA_6526::CRA, 1);
        r.cia.write(CIA_6526::SDR, 0x55);
        r.step(100);
        CHECK(!r.irq);
        CHECK_EQ(r.cia.read(CIA_6526::ICR) & 8, 0);
        // Switching to output must not transmit that input-mode write.
        r.cia.write(CIA_6526::CRA, 0x41);
        r.step(100);
        CHECK_EQ(r.cia.read(CIA_6526::ICR) & 8, 0);
        r.cia.write(CIA_6526::SDR, 0xaa);
        r.step(100);
        CHECK(r.irq);
        CHECK_EQ(r.cia.read(CIA_6526::ICR) & 8, 8);
        // Abandon an in-progress transfer when returning to input mode.
        r.cia.write(CIA_6526::SDR, 0x33);
        r.step(3);
        r.cia.write(CIA_6526::CRA, 1);
        r.step(100);
        CHECK_EQ(r.cia.read(CIA_6526::ICR) & 8, 0);
    }
    test_start_delay_and_period();
    test_icr_and_irq_delay();
    test_icr_read_in_underflow_cycle();
    test_oneshot_stops();
    test_imr_write_raises_pending();
    test_pb6_toggle();
}
TEST_MAIN()
