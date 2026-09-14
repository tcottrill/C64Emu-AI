// Headless fastloader repro: mount a cracked .d64, type LOAD"*",8 + RUN via the
// KERNAL keyboard buffer (real C64 KERNAL + real 1541 DOS over IEC), run many
// frames, and dump where BOTH CPUs sit. Used to locate the LLE fastloader hang.
//
// Build: see tests\run_tests.bat (same source list as diag_dir).
// Usage: diag_fastload.exe [base_dir] [d64_path]
#include "commodore64.h"
#include "gcr_disk.h"
#include <cstdio>
#include <cstdint>
#include <string>

// IEC edge trace hooks (defined in commodore64.cpp).
extern void set_iec_trace(bool on);
extern void dump_iec_trace();
extern void dump_chain_trace();
extern void set_disable_ba(bool b);

static void dump(C64System& sys, const char* tag) {
    C64Bus& b = sys.bus;
    bool motor = b.drive_lle.motor_on();
    std::printf("[%-7s] C64=$%04X DRV=$%04X motor=%d ATN=%d CLK=%d DATA=%d  V1IFR=$%02X V1PB=$%02X V2IFR=$%02X V2PB=$%02X trk=%d\n",
        tag, sys.cpu->get_pc(), b.drive_lle.cpu_pc(), motor ? 1 : 0,
        b.iec.atn_low(), b.iec.clk_low(), b.iec.data_low(),
        b.drive_lle.via1_ref().getIFR(), b.drive_lle.via1_ref().getPortBOutput(),
        b.drive_lle.via2_ref().getIFR(), b.drive_lle.via2_ref().getPortBOutput(),
        b.drive_lle.disk_track());
}

// Disassemble `count` instructions of DRIVE code starting at `start`.
static void disasm_drive(C64Bus& b, uint16_t start, int count) {
    std::printf("  --- drive code @ $%04X ---\n", start);
    uint16_t a = start;
    for (int i = 0; i < count; ++i) {
        int len = 1;
        std::string s = b.drive_lle.dbg_disasm(a, &len);
        std::printf("    $%04X: %s\n", a, s.c_str());
        a = (uint16_t)(a + (len > 0 ? len : 1));
    }
}

// Disassemble `count` instructions of C64 code starting at `start`.
static void disasm_c64(C64System& sys, uint16_t start, int count) {
    std::printf("  --- C64 code @ $%04X ---\n", start);
    uint16_t a = start;
    for (int i = 0; i < count; ++i) {
        int len = 1;
        std::string s = sys.cpu->disassemble(a, &len);
        std::printf("    $%04X: %s\n", a, s.c_str());
        a = (uint16_t)(a + (len > 0 ? len : 1));
    }
}

// Single-step the C64 `n` instructions, logging PC + live IEC line state. Shows
// whether the serial lines oscillate cycle-to-cycle (debounce never settles).
static void step_trace_c64(C64System& sys, int n) {
    std::printf("  --- C64 step trace (PC : ATN CLK DATA) ---\n");
    for (int i = 0; i < n; ++i) {
        uint16_t pc = sys.cpu->get_pc();
        int len = 0;
        std::string s = sys.cpu->disassemble(pc, &len);
        std::printf("    $%04X %-16s ATN=%d CLK=%d DATA=%d  DRV=$%04X\n",
            pc, s.c_str(), sys.bus.iec.atn_low(), sys.bus.iec.clk_low(),
            sys.bus.iec.data_low(), sys.bus.drive_lle.cpu_pc());
        sys.cpu->step6502();
    }
}

// Dump the C64 stack as JSR return-address candidates (reveals the call chain).
static void dump_stack_c64(C64System& sys) {
    uint8_t s = sys.cpu->m6502_get_reg(cpu_6502::M6502_S);
    std::printf("  --- C64 stack (S=$%02X) return-addr candidates (actual = +1) ---\n", s);
    for (int a = s + 1; a + 1 <= 0xFF; a += 2) {
        uint8_t lo = sys.bus.ram[0x0100 + a];
        uint8_t hi = sys.bus.ram[0x0100 + a + 1];
        uint16_t ret = (uint16_t)((hi << 8) | lo);
        std::printf("    $01%02X: $%04X  (-> $%04X)\n", a, ret, (uint16_t)(ret + 1));
    }
}

// Dump the drive stack page region as return-address candidates.
static void dump_stack_drive(C64Bus& b) {
    std::printf("  --- drive stack region $01E0-$01FF (return-addr candidates) ---\n");
    for (int a = 0x01E0; a + 1 <= 0x01FF; a += 2) {
        uint8_t lo = b.drive_lle.dbg_read((uint16_t)a);
        uint8_t hi = b.drive_lle.dbg_read((uint16_t)(a + 1));
        uint16_t ret = (uint16_t)((hi << 8) | lo);
        std::printf("    $%04X: $%04X  (-> $%04X)\n", a, ret, (uint16_t)(ret + 1));
    }
}

static void dump_mem_drive(C64Bus& b, uint16_t start, int n) {
    std::printf("  drive mem $%04X:", start);
    for (int i = 0; i < n; ++i) std::printf(" %02X", b.drive_lle.dbg_read((uint16_t)(start + i)));
    std::printf("\n");
}
static void dump_mem_c64(C64System& sys, uint16_t start, int n) {
    std::printf("  C64 mem $%04X:", start);
    for (int i = 0; i < n; ++i) std::printf(" %02X", sys.bus.ram[(uint16_t)(start + i)]);
    std::printf("\n");
}

// Stuff the KERNAL keyboard buffer ($0277.., count $00C6) with PETSCII bytes.
static void type_line(C64Bus& bus, const uint8_t* bytes, int n) {
    for (int i = 0; i < n && i < 10; ++i) bus.ram[0x0277 + i] = bytes[i];
    bus.ram[0x00C6] = (uint8_t)(n < 10 ? n : 10);
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2]
        : "x64/Release/games/Street Rod (1989)(California Dreams)(Side A)(cr HTL).d64";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    bool pal = (argc > 3 && std::string(argv[3]) == "pal");
    sys.set_video_standard(pal);
    std::printf("video standard: %s\n", pal ? "PAL" : "NTSC");
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) { std::printf("FAIL: LLE drive not active\n"); return 2; }
    // Default: debt model (BA-stun suppressed during LLE transfer). Pass "ca" as
    // arg 4 to cycle-step BOTH CPUs (C64 per-cycle + drive fiber) - this also
    // enables the IEC edge trace / chain logger, which live in world_tick().
    bool cyc = (argc > 4 && std::string(argv[4]) == "ca");
    sys.set_cpu_cycle_accurate(cyc);
    std::printf(cyc ? "cycle-accurate C64+drive: ON\n"
                    : "cycle-accurate drive CPU: OFF (debt model); BA-stun suppressed during LLE transfer\n");
    if (!sys.mount_d64(d64)) { std::printf("FAIL: mount %s\n", d64.c_str()); return 2; }
    std::printf("mounted: %s\n", d64.c_str());
    if (getenv("NOBA")) { set_disable_ba(true); std::printf(">>> BA bad-line stun FULLY DISABLED (diagnostic)\n"); }

    for (int i = 0; i < 300; ++i) sys.run_frame();      // boot to READY
    dump(sys, "READY");

    // Type: LOAD"*",8   (relocating load of the first file -> $0801, sets BASIC ptrs)
    const uint8_t cmd_load[] = { 0x4C,0x4F,0x41,0x44,0x22,0x2A,0x22,0x2C,0x38,0x0D };
    type_line(sys.bus, cmd_load, sizeof(cmd_load));
    for (int i = 0; i < 1500; ++i) sys.run_frame();     // let the (normal) first-file load finish
    dump(sys, "LOADED");

    // Type: RUN  (executes the crack stub -> loads + plays the demo)
    const uint8_t cmd_run[] = { 0x52,0x55,0x4E,0x0D };
    type_line(sys.bus, cmd_run, sizeof(cmd_run));
    for (int i = 0; i < 1000; ++i) sys.run_frame();     // let the crack intro come up
    dump(sys, "intro");
    set_iec_trace(true);   // capture the game-load handshake from here on

    // Tap SPACE / RETURN (alternating) + fire (port 2) periodically to pass the
    // intro / start the GAME loader, robust to intro length and to crack screens
    // that gate on RETURN, while watching for the game-load deadlock.
    int lo = 0xFFFF, hi = 0; int stuck = 0;
    for (int frame = 0; frame < 16000; ++frame) {
        bool press = (frame % 140) < 30;                // ~0.5s tap every ~2.3s
        bool use_ret = ((frame / 140) & 1) != 0;        // every other tap = RETURN
        auto key = use_ret ? C64Keyboard::C64_KEY_RETURN : C64Keyboard::C64_KEY_SPACE;
        if (press) { sys.key_down(key); sys.set_joystick_button(2, C64Joystick::JOY_FIRE, true); }
        else       { sys.key_up(C64Keyboard::C64_KEY_SPACE); sys.key_up(C64Keyboard::C64_KEY_RETURN); sys.set_joystick_button(2, C64Joystick::JOY_FIRE, false); }
        sys.run_frame();
        uint16_t pc = sys.cpu->get_pc();
        if (pc < lo) lo = pc;
        if (pc > hi) hi = pc;
        if (frame % 60 == 0) {                          // each ~1s, check PC spread over the last second
            int span = hi - lo;
            if (span < 0x40 && sys.bus.drive_lle.motor_on()) stuck++; else stuck = 0;
            lo = 0xFFFF; hi = 0;
            if (frame % 2000 == 0) dump(sys, "running");
            if (stuck >= 5) {                           // ~5s pinned in a tiny PC range with motor on
                std::printf("\nHANG: C64 pinned in a tiny PC range with drive motor on.\n");
                for (int k = 0; k < 14; ++k) { dump(sys, "hang"); sys.run_frame(); }
                uint16_t cpc = sys.cpu->get_pc();
                disasm_c64(sys, (uint16_t)(cpc >= 12 ? cpc - 12 : 0), 24);
                uint16_t dpc = sys.bus.drive_lle.cpu_pc();
                disasm_drive(sys.bus, (uint16_t)(dpc >= 12 ? dpc - 12 : 0), 28);
                dump_iec_trace();
                return 1;
            }
        }
    }
    std::printf("\nran 9000 frames (no progress). Stuck state:\n");
    dump(sys, "end");
    dump_chain_trace();                     // the (track,sector)->link chain the drive actually walked

    // Compare the drive's chain against the D64 image's TRUE sector links.
    GCRDisk ref;
    if (ref.mount_d64(d64)) {
        std::printf("  --- D64 image TRUE links (track 27) ---\n");
        int secs[] = { 7, 17, 9, 13, 15 };
        for (int s : secs) {
            uint8_t d[256]; ref.read_sector(27, s, d);
            std::printf("    t27 s%2d -> link t%d s%d   data[$0A]=%02X data[$0C]=%02X\n",
                s, d[0], d[1], d[0x0A], d[0x0C]);
        }
    }
    uint16_t pc = sys.cpu->get_pc();
    disasm_c64(sys, (uint16_t)(pc >= 6 ? pc - 6 : pc), 18);   // where the loaded game is looping
    disasm_c64(sys, 0x0FE6, 16);                              // C64 loader entry seen in the trajectory
    uint16_t dpc = sys.bus.drive_lle.cpu_pc();
    disasm_drive(sys.bus, (uint16_t)(dpc >= 8 ? dpc - 8 : 0), 26);   // the drive's stuck loop
    dump_iec_trace();                                         // the IEC handshake edges
    std::printf("  VIC $D011=%02X(DEN=%d) $D016=%02X $D018=%02X $D020=%02X $D021=%02X  IRQvec=%02X%02X NMIvec=%02X%02X  P=%02X\n",
        sys.bus.vic.read(0x11), (sys.bus.vic.read(0x11) >> 4) & 1, sys.bus.vic.read(0x16), sys.bus.vic.read(0x18),
        sys.bus.vic.read(0x20), sys.bus.vic.read(0x21),
        sys.bus.ram[0x0315], sys.bus.ram[0x0314], sys.bus.ram[0x0319], sys.bus.ram[0x0318],
        sys.cpu->m6502_get_reg(cpu_6502::M6502_P));
    (void)&step_trace_c64; (void)&dump_stack_drive; (void)&disasm_c64; (void)&dump_iec_trace;
    (void)&dump_stack_c64; (void)&dump_mem_c64;
    return 0;
}
