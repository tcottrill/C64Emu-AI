// Game-boot trace harness: mounts a .d64, types LOAD"*",8,1 and RUN via the
// keyboard buffer (exactly like a user), then profiles where BOTH CPUs execute.
// Built to diagnose fastloader cracks: if the drive PC runs in $0000-$07FF, the
// loader uploaded custom code into drive RAM (M-W/M-E) and we disassemble it.
//
// Usage: diag_boot <base> <d64> [pal] [frames]
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>
#include <map>

static C64System sys;   // ~1.1MB; static, not on the stack

static void feed_keys(const char* s) {
    // Inject into the KERNAL keyboard buffer ($0277..$0280, count at $C6).
    int n = 0;
    while (s[n] && n < 10) { sys.bus.ram[0x0277 + n] = (uint8_t)s[n]; n++; }
    sys.bus.ram[0xC6] = (uint8_t)n;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2] : "x64/Release/games/Telengard.d64";
    bool pal         = (argc > 3) && std::string(argv[3]) == "pal";
    int budget       = (argc > 4) ? atoi(argv[4]) : 9000;

    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(pal);
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) { std::printf("LLE not active\n"); return 2; }
    if (!sys.mount_d64(d64)) { std::printf("mount failed\n"); return 2; }
    std::printf("mounted %s  (%s, budget %d frames)\n", d64.c_str(), pal ? "PAL" : "NTSC", budget);

    for (int i = 0; i < 240; ++i) sys.run_frame();   // to READY

    // Type the load command in two chunks (buffer holds 10).
    feed_keys("LOAD\"*\",8");
    for (int i = 0; i < 30; ++i) sys.run_frame();
    feed_keys(",1\r");

    bool motor_seen = false, run_fed = false, last_motor = false;
    int run_frame_at = -1;
    long drv_ram_frames = 0; int first_ram_frame = -1;
    uint16_t max_lp = 0, last_lp = 0; long irq_frames = 0; int broke_frame = -1, last_lp_frame = -1;
    std::map<uint16_t, long> drv_hist, c64_hist;

    struct Snap { uint16_t cpc, dpc; uint8_t lines, v1ifr, v2pb; };
    Snap ring[32] = {}; int ring_n = 0;

    int frame = 0;
    for (; frame < budget; ++frame) {
        sys.run_frame();
        bool motor = sys.bus.drive_lle.motor_on();
        if (motor) motor_seen = true;
        if (motor != last_motor) {                    // log every motor edge
            std::printf("motor %s at frame %d (drvPC=$%04X)\n",
                motor ? "ON " : "off", frame, sys.bus.drive_lle.cpu_pc());
            last_motor = motor;
        }
        if (!run_fed && motor_seen && !motor) {       // load finished -> RUN
            std::printf("load done at frame %d -> RUN\n", frame);
            feed_keys("RUN\r");
            run_fed = true;
            run_frame_at = frame;
        }
        // Cracktros poll the CIA matrix / joystick directly: press real keys.
        // Every ~300 frames after RUN, hold SPACE + joy2 fire for 5 frames.
        if (run_fed && frame > run_frame_at + 240) {
            int ph = (frame - run_frame_at) % 300;
            if (ph == 0) {
                sys.key_down(C64Keyboard::C64_KEY_SPACE);
                sys.set_joystick_button(2, C64Joystick::JOY_FIRE, true);
            } else if (ph == 5) {
                sys.key_up(C64Keyboard::C64_KEY_SPACE);
                sys.set_joystick_button(2, C64Joystick::JOY_FIRE, false);
            }
        }
        uint16_t dpc = sys.bus.drive_lle.cpu_pc();
        uint16_t cpc = sys.cpu->get_pc();
        drv_hist[dpc]++; c64_hist[cpc]++;
        if (dpc < 0x0800) { drv_ram_frames++; if (first_ram_frame < 0) {
            first_ram_frame = frame;
            std::printf("*** drive executing UPLOADED CODE in drive RAM at frame %d (PC=$%04X)\n", frame, dpc);
        } }
        // PATH A: track the HTL loader's destination pointer ($AE/$AF) to find
        // exactly how far the transfer gets before it breaks, plus IRQ activity.
        if (run_fed) {
            uint16_t lp = sys.bus.ram[0xAE] | (sys.bus.ram[0xAF] << 8);
            if (lp != last_lp) { last_lp = lp; last_lp_frame = frame; }
            if (lp > max_lp) max_lp = lp;
            if (cpc >= 0xEA31 && cpc <= 0xEA80) irq_frames++;     // KERNAL IRQ handler
            if (broke_frame < 0 && frame > run_frame_at + 40 &&
                cpc >= 0xE5C0 && cpc <= 0xE5E0) {                  // fell back to BASIC READY
                broke_frame = frame;
                std::printf("*** BREAK: C64->READY at frame %d  loadptr=$%04X (max $%04X, last advance frame %d)  IRQframes=%ld\n",
                    frame, lp, max_lp, last_lp_frame, irq_frames);
            }
        }
        Snap& s = ring[ring_n++ & 31];
        s.cpc = cpc; s.dpc = dpc;
        s.lines = (uint8_t)((sys.bus.iec.atn_low()<<2)|(sys.bus.iec.clk_low()<<1)|sys.bus.iec.data_low());
        s.v1ifr = sys.bus.drive_lle.via1_ref().getIFR();
        s.v2pb  = sys.bus.drive_lle.via2_ref().getPortBOutput();
    }

    std::printf("\n=== END STATE after %d frames ===\n", frame);
    std::printf("motor=%d run_fed=%d drv-in-RAM frames=%ld (first at %d)\n",
        sys.bus.drive_lle.motor_on(), run_fed, drv_ram_frames, first_ram_frame);
    std::printf("PATH A: loadptr max=$%04X  last-advance frame=%d  break frame=%d  IRQframes=%ld\n",
        max_lp, last_lp_frame, broke_frame, irq_frames);

    std::printf("\nlast snapshots (c64pc drvpc ACD v1IFR v2PB):\n");
    for (int i = 0; i < 8; ++i) {
        Snap& s = ring[(ring_n - 8 + i) & 31];
        std::printf("  $%04X  $%04X  %d%d%d  $%02X $%02X\n", s.cpc, s.dpc,
            (s.lines>>2)&1, (s.lines>>1)&1, s.lines&1, s.v1ifr, s.v2pb);
    }

    auto top = [](std::map<uint16_t, long> h, const char* tag) {   // by value: keep originals
        std::printf("\ntop %s PCs:\n", tag);
        for (int k = 0; k < 6; ++k) {
            uint16_t best = 0; long bn = 0;
            for (auto& kv : h) if (kv.second > bn) { bn = kv.second; best = kv.first; }
            if (!bn) break;
            std::printf("  $%04X  x%ld\n", best, bn);
            h.erase(best);
        }
    };
    top(drv_hist, "DRIVE");
    top(c64_hist, "C64");

    // If the drive ran uploaded code, disassemble around the hang PC.
    uint16_t dpc_now = sys.bus.drive_lle.cpu_pc();
    if (dpc_now < 0x0800) {
        uint16_t start = (dpc_now >= 0x20) ? (uint16_t)(dpc_now - 0x20) : 0;
        std::printf("\nDRIVE uploaded code around $%04X:\n", dpc_now);
        uint16_t pc = start;
        for (int i = 0; i < 24 && pc < 0x0800; ++i) {
            int len = 1;
            std::string s = sys.bus.drive_lle.dbg_disasm(pc, &len);
            std::printf("%c $%04X: %s\n", (pc == dpc_now) ? '>' : ' ', pc, s.c_str());
            pc += (len > 0) ? len : 1;
        }
    }

    // Disassemble around the BUSIEST C64 RAM PCs (the real wait loops), not just
    // wherever the final sample happened to land (often mid-IRQ).
    {
        std::map<uint16_t, long> hist2 = c64_hist;
        uint16_t done[4] = { 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF };
        for (int k = 0; k < 3; ++k) {
            uint16_t best = 0; long bn = 0;
            for (auto& kv : hist2)
                if (kv.second > bn && kv.first < 0xA000) { bn = kv.second; best = kv.first; }
            if (!bn) break;
            // Skip if within 0x30 of an already-dumped loop.
            bool dup = false;
            for (uint16_t d : done) if (d != 0xFFFF && (uint16_t)(best - d) < 0x30) dup = true;
            // Drain neighbors so the next pick is a different loop.
            for (auto it = hist2.begin(); it != hist2.end();)
                if ((uint16_t)(it->first - (best - 0x18)) < 0x40) it = hist2.erase(it); else ++it;
            if (dup) { k--; continue; }
            done[k] = best;
            uint16_t start = (best >= 0x14) ? (uint16_t)(best - 0x14) : 0;
            std::printf("\nC64 hot loop around $%04X:\n", best);
            uint16_t pc = start;
            for (int i = 0; i < 18; ++i) {
                int len = 1;
                std::string s = sys.cpu->disassemble(pc, &len);
                std::printf("%c $%04X: %s\n", (pc == best) ? '>' : ' ', pc, s.c_str());
                pc += (len > 0) ? len : 1;
            }
        }
    }

    // Optional fixed-region C64 disassembly (arg 5 = hex start), e.g. CF60.
    if (argc > 5) {
        uint16_t start = (uint16_t)strtol(argv[5], nullptr, 16);
        std::printf("\nC64 RAM dump at $%04X:\n", start);
        uint16_t pc = start;
        for (int i = 0; i < 40; ++i) {
            int len = 1;
            std::string s = sys.cpu->disassemble(pc, &len);
            std::printf("  $%04X: %s\n", pc, s.c_str());
            pc += (len > 0) ? len : 1;
        }
    }

    // Machine state the loop might be polling.
    std::printf("\nVIC: D011=$%02X D012=$%02X D019=$%02X D01A=$%02X  (screen %s)\n",
        sys.bus.vic.read(0x11), sys.bus.vic.read(0x12),
        sys.bus.vic.read(0x19), sys.bus.vic.read(0x1A),
        (sys.bus.vic.read(0x11) & 0x10) ? "ON" : "BLANKED");
    std::printf("IRQ vec ($0314/15)=$%02X%02X  NMI vec ($0318/19)=$%02X%02X  $DC0E=%02X\n",
        sys.bus.ram[0x0315], sys.bus.ram[0x0314],
        sys.bus.ram[0x0319], sys.bus.ram[0x0318],
        sys.bus.cia1.read(0x0E));
    std::printf("zp/flags: $02=%02X $A0-A2=%02X %02X %02X  $C5=%02X $C6=%02X $91=%02X\n",
        sys.bus.ram[0x02], sys.bus.ram[0xA0], sys.bus.ram[0xA1], sys.bus.ram[0xA2],
        sys.bus.ram[0xC5], sys.bus.ram[0xC6], sys.bus.ram[0x91]);
    return 0;
}
