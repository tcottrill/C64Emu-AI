// Headless cartridge boot test. Loads a .crt, resets, and logs the C64 PC so we
// can see whether it boots into the cart or hangs.  Usage: diag_cart.exe [base] [crt]
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string crt  = (argc > 2) ? argv[2] : "x64/Release/games/mmm.crt";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    if (!sys.load_cartridge(crt)) { std::printf("FAIL: load_cartridge %s\n", crt.c_str()); return 2; }
    std::printf("cart loaded: %s\n  type=%d banks=%d exrom=%d game=%d\n",
        crt.c_str(), (int)sys.bus.cart_state.type, sys.bus.cart_state.num_banks,
        sys.bus.exrom, sys.bus.game);

    sys.reset();                                  // boot the cartridge
    uint16_t lo = 0xFFFF, hi = 0;
    for (int f = 0; f < 4000; ++f) {
        sys.run_frame();
        uint16_t pc = sys.cpu->get_pc();
        if (pc < lo) lo = pc; if (pc > hi) hi = pc;
        if (f % 400 == 0)
            std::printf("f%5d C64=$%04X exrom=%d game=%d  EF[bank=%02X ctrl=%02X]\n",
                f, pc, sys.bus.exrom, sys.bus.game,
                sys.bus.cart_state.easyflash_bank, sys.bus.cart_state.easyflash_control);
        if ((f % 400) == 399) { lo = 0xFFFF; hi = 0; }
    }
    std::printf("END C64=$%04X exrom=%d game=%d  D020=%02X D011=%02X\n",
        sys.cpu->get_pc(), sys.bus.exrom, sys.bus.game,
        sys.bus.vic.read(0x20), sys.bus.vic.read(0x11));

    // Disassemble the loop it's sitting in.
    uint16_t pc = sys.cpu->get_pc();
    std::printf("--- code @ $%04X ---\n", (uint16_t)(pc - 4));
    uint16_t a = (uint16_t)(pc - 4);
    for (int i = 0; i < 12; ++i) { int len = 1; std::string t = sys.cpu->disassemble(a, &len);
        std::printf("  $%04X: %s\n", a, t.c_str()); a = (uint16_t)(a + (len > 0 ? len : 1)); }

    // Press fire/space and see if it advances out of that loop.
    uint16_t flo = 0xFFFF, fhi = 0;
    for (int f = 0; f < 4000; ++f) {
        bool press = (f % 120) < 40;
        if (press) { sys.key_down(C64Keyboard::C64_KEY_SPACE); sys.set_joystick_button(2, C64Joystick::JOY_FIRE, true); }
        else       { sys.key_up(C64Keyboard::C64_KEY_SPACE);   sys.set_joystick_button(2, C64Joystick::JOY_FIRE, false); }
        sys.run_frame();
        uint16_t p = sys.cpu->get_pc(); if (p < flo) flo = p; if (p > fhi) fhi = p;
    }
    std::printf("after fire: PC range $%04X..$%04X  bank=%02X ctrl=%02X  D020=%02X D021=%02X\n",
        flo, fhi, sys.bus.cart_state.easyflash_bank, sys.bus.cart_state.easyflash_control,
        sys.bus.vic.read(0x20), sys.bus.vic.read(0x21));
    return 0;
}
