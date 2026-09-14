#include "microtest.h"
#include "via6522.h"

static void run_all() {
    VIA6522 via;
    via.reset();

    // Port A: set all outputs, write a value, read it back on the output latch.
    via.writeReg(0x3, 0xFF);   // DDRA = all outputs
    via.writeReg(0x1, 0xA5);   // ORA = 0xA5
    CHECK_EQ(via.getPortAOutput(), 0xA5);

    // Timer 1 one-shot: load latch, write T1C-H to start, expect IFR6 after underflow.
    via.writeReg(0xB, 0x00);   // ACR = one-shot, PB7 disabled
    via.writeReg(0x4, 0x05);   // T1L-L = 5
    via.writeReg(0x5, 0x00);   // T1C-H = 0 -> counter loads 0x0005, starts
    for (int i = 0; i < 10; ++i) via.tick();
    CHECK(via.getIFR() & 0x40);          // T1 interrupt flag set
}
TEST_MAIN()
