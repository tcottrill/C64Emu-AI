// Disk-swap content test: read disk A's directory, swap to disk B (different
// disk), read the directory again, and PRINT both. If the second read shows A's
// content, the head is still serving the old disk's GCR after the swap.
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>

static void print_dir(C64System& sys, const char* tag) {
    std::printf("%s dir @ $0801: \"", tag);
    for (int i = 0; i < 160; ++i) {
        uint8_t c = sys.bus.ram[0x0801 + i];
        std::printf("%c", (c >= 32 && c < 127) ? c : '.');
    }
    std::printf("\"\n");
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string dA   = (argc > 2) ? argv[2] : "x64/Release/games/Telengard.d64";
    std::string dB   = (argc > 3) ? argv[3] : "x64/Release/games/Decathlon (1983)(Activision).d64";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(false);
    if (!sys.mount_d64(dA)) { std::printf("mount A failed\n"); return 2; }
    for (int i = 0; i < 240; ++i) sys.run_frame();

    // ML: LOAD"$",8,0 -> $0801 ; FB=1 ; wait FB==2 ; LOAD"$",8,0 -> $0801 ; FB=$AA ; spin.
    const uint8_t prog[] = {
        0xA9,0x24, 0x8D,0x40,0x03,
        0xA9,0x01, 0xA2,0x08, 0xA0,0x00, 0x20,0xBA,0xFF,
        0xA9,0x01, 0xA2,0x40, 0xA0,0x03, 0x20,0xBD,0xFF,
        0xA9,0x00, 0xA2,0x01, 0xA0,0x08, 0x20,0xD5,0xFF,
        0xA9,0x01, 0x85,0xFB,
        0xA5,0xFB, 0xC9,0x02, 0xD0,0xFA,                   // wait FB==2
        0xA9,0x24, 0x8D,0x40,0x03,
        0xA9,0x01, 0xA2,0x08, 0xA0,0x00, 0x20,0xBA,0xFF,
        0xA9,0x01, 0xA2,0x40, 0xA0,0x03, 0x20,0xBD,0xFF,
        0xA9,0x00, 0xA2,0x01, 0xA0,0x08, 0x20,0xD5,0xFF,
        0xA9,0xAA, 0x85,0xFB,
        0x4C,0x00,0xC0
    };
    for (size_t i = 0; i < sizeof(prog); ++i) sys.bus.ram[0xC000 + i] = prog[i];
    uint16_t spin = 0xC000 + (uint16_t)(sizeof(prog) - 3);
    sys.bus.ram[0xC000 + sizeof(prog) - 2] = spin & 0xFF;
    sys.bus.ram[0xC000 + sizeof(prog) - 1] = spin >> 8;
    sys.bus.ram[0xFB] = 0;
    sys.cpu->set_pc(0xC000);

    int state = 0, settle = 0;
    for (int frame = 0; frame < 4000; ++frame) {
        sys.run_frame();
        uint8_t fb = sys.bus.ram[0xFB];
        if (state == 0 && fb == 0x01) {
            print_dir(sys, "A");
            std::printf(">> swapping to %s\n", dB.c_str());
            sys.mount_d64(dB);
            settle = 120;            // let the ~1M-cycle swap window drain before reading B
            state = 1;
        } else if (state == 1) {
            if (--settle <= 0) { sys.bus.ram[0xFB] = 0x02; state = 2; }
        } else if (state == 2 && fb == 0xAA) {
            print_dir(sys, "B");
            // After the swap the head must serve the NEW disk: B's directory must
            // contain Decathlon's "COPYRIGHT" file, not stale Telengard content.
            bool found = false;
            for (int i = 0; i < 160 - 9; ++i)
                if (std::memcmp(&sys.bus.ram[0x0801 + i], "COPYRIGHT", 9) == 0) { found = true; break; }
            std::printf(found ? "RESULT: swap detected (B shows Decathlon)\n"
                              : "RESULT: FAIL - stale disk after swap\n");
            return found ? 0 : 1;
        }
    }
    std::printf("did not complete\n");
    return 1;
}
