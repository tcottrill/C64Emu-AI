// Low-level 1541 drive: 6502 + 2KB RAM + 16KB DOS ROM + two 6522 VIAs.
#pragma once
#include <cstdint>
#include <string>
#include "cpu_6502.h"
#include "via6522.h"
#include "iec_bus.h"
#include "gcr_disk.h"

class C1541 {
public:
    C1541();
    ~C1541();
    // Owns the drive CPU and its fiber.
    C1541(const C1541&) = delete;
    C1541& operator=(const C1541&) = delete;
    // Write pending changes back to the image file. Returns false, and logs,
    // when the file could not be written (read-only or locked image).
    bool commit_disk();

    bool load_rom(const std::string& path);   // 16KB dos1541 image
    bool rom_loaded() const { return have_rom; }
    void reset();

    // Clock exactly one drive (1MHz) cycle.
    void tick();

    // Opt-in: run the drive CPU cycle-accurately (one cycle per tick(), via a
    // fiber), so its VIA1 serial accesses land on the exact drive cycle. Default
    // off keeps the legacy instruction-amortized (cpu_debt) behavior untouched.
    // Safe to call at any time; a live switch restarts the drive CPU fiber.
    void set_cycle_accurate(bool on);

    // Bus coupling: call each cycle around tick().
    void set_iec(IECBus* b) { iec = b; }

    // Disk mounting (routes a D64 into this drive's GCR head model). Mounting
    // signals a disk change to the DOS by sequencing the write-protect line.
    bool mount_d64(const std::string& p) {
        commit_disk();                               // pending writes go to the OLD disk
        bool ok = disk.mount_d64(p);
        if (ok) disk_swap_cycles = DISK_SWAP_TOTAL;
        return ok;
    }
    void unmount_disk() {
        commit_disk();
        disk.unmount();
        disk_swap_cycles = DISK_SWAP_TOTAL;
    }
    int  disk_track() const { return disk.current_track(); }
    bool motor_on() const {   // VIA2 PB2 spindle (only meaningful when driven)
        return (via2.getORB() & via2.getDDRB() & 0x04) != 0;
    }
    // The red activity LED: VIA2 PB3, lit when the DOS drives that pin high.
    bool led_on() const {
        return (via2.getORB() & via2.getDDRB() & 0x08) != 0;
    }
    // True if the LED was on at any tick since the last call; clears the flag. Sticky, because
    // the UI samples once per displayed frame and a short flash must not be missed (warp).
    bool take_led_seen() {
        const bool seen = led_seen_;
        led_seen_ = false;
        return seen;
    }
    // True while the DOS disk controller has work queued: a job code (bit 7
    // set) in the job queue at $00-$05. It covers seeks, header searches and
    // read retries, when the serial bus is silent but a load is still going on.
    bool job_pending() const {
        return ((ram[0] | ram[1] | ram[2] | ram[3] | ram[4] | ram[5]) & 0x80) != 0;
    }

    // Inspection (tests/debug)
    uint16_t cpu_pc() const { return cpu ? cpu->get_pc() : 0; }
    VIA6522& via1_ref() { return via1; }
    VIA6522& via2_ref() { return via2; }
    GCRDisk& disk_ref() { return disk; }   // diagnostics: inspect surface / image / disk ID

    // Memory access used by the CPU handler + tests.
    uint8_t  cpu_read(uint16_t addr);
    void     cpu_write(uint16_t addr, uint8_t data);

    // Side-effect-free RAM peek/poke for diagnostics (zero page / 2KB RAM).
    uint8_t  dbg_read(uint16_t addr) const { return (addr < 0x0800) ? ram[addr] : 0; }
    void     dbg_write(uint16_t addr, uint8_t v) { if (addr < 0x0800) ram[addr] = v; }

    // Disassemble one instruction at addr in DRIVE memory (diagnostics only).
    std::string dbg_disasm(uint16_t addr, int* len = nullptr) {
        return cpu ? cpu->disassemble(addr, len) : std::string("?");
    }

private:
    cpu_6502* cpu = nullptr;
    MemoryReadByte  read_handlers[2];
    MemoryWriteByte write_handlers[2];

    uint8_t ram[0x0800];      // 2KB
    uint8_t rom[0x4000];      // 16KB ($C000-$FFFF)
    bool    have_rom = false;

    VIA6522 via1;             // IEC serial
    VIA6522 via2;             // disk mechanism (head/GCR read path)
    IECBus* iec = nullptr;

    GCRDisk disk;             // GCR head model (surface under the R/W head)
    uint8_t last_step_phase = 0;   // PB0/PB1 stepper phase from previous tick
    bool    last_motor_state = false;  // for motor on->off edge (flush writes to file)
    bool    led_seen_ = false;         // the LED was lit since take_led_seen() (see there)

    // Disk-change signalling: on mount, sequence the write-protect line (VIA2 PB4)
    // protected->no-disk->protected->settle so the DOS detects the swap and drops
    // its cached BAM/disk-ID (matches Pi1541). Counts down in tick().
    static const uint32_t SWAP_EJECTING  = 400000;
    static const uint32_t SWAP_NO_DISK   = 200000;
    static const uint32_t SWAP_INSERTING = 400000;
    static const uint32_t DISK_SWAP_TOTAL = SWAP_EJECTING + SWAP_NO_DISK + SWAP_INSERTING;
    uint32_t disk_swap_cycles = 0;

    int cpu_debt = 0;         // amortize instruction cycles, like the C64 loop

    // --- Cycle-accurate drive CPU (opt-in; fiber-based single-cycle stepping) ---
    bool  cycle_accurate = false;
    bool  fiber_inited = false;
    void* main_fiber = nullptr;     // the caller's fiber (resumed on each CPU-cycle yield)
    void* drive_fiber = nullptr;    // runs cpu_fiber_loop()
    void  init_fibers();
    void  cpu_fiber_loop();         // for(;;) cpu->step6502();  (yields each cycle)
#ifdef _WIN32
    static void __stdcall fiber_start(void* p);
#else
    static void fiber_start(void* p);
#endif
    static bool drive_yield(void* user);   // cpu cycle hook -> SwitchToFiber(main)

    void wire_iec_from_via1();   // VIA1 PB -> IEC pulls + ATN in (stub for now)
    void wire_iec_to_via1();     // IEC line state -> VIA1 PB input + CA1 (stub for now)
};
