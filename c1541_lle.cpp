#include "c1541_lle.h"
#include "sys_log.h"
#include <fstream>
#include <cstring>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include "host/fiber_linux.h"
#define __stdcall
#endif
#include <filesystem>

// Static memory handler wrappers route through pUserArea -> C1541*.
static uint8_t drive_read(unsigned int addr, MemoryReadByte* self) {
    return static_cast<C1541*>(self->pUserArea)->cpu_read((uint16_t)addr);
}
static void drive_write(unsigned int addr, unsigned char data, MemoryWriteByte* self) {
    static_cast<C1541*>(self->pUserArea)->cpu_write((uint16_t)addr, data);
}

C1541::C1541() {
    std::memset(ram, 0, sizeof(ram));
    std::memset(rom, 0, sizeof(rom));

    read_handlers[0]  = { 0x0000, 0xFFFF, drive_read,  this };
    read_handlers[1]  = { (unsigned int)-1, (unsigned int)-1, nullptr, nullptr };
    write_handlers[0] = { 0x0000, 0xFFFF, drive_write, this };
    write_handlers[1] = { (unsigned int)-1, (unsigned int)-1, nullptr, nullptr };

    // MEM points at RAM (never used because the full-range handler intercepts,
    // but the ctor requires a valid pointer). NMOS mode: addr 0/1 are normal RAM.
    cpu = new cpu_6502(ram, read_handlers, write_handlers, 0xFFFF, 1, CPU_NMOS_6502);
    cpu->mame_memory_handling(true);   // force handler path, not flat MEM
}

C1541::~C1541() { if (drive_fiber) DeleteFiber(drive_fiber); delete cpu; }

bool C1541::commit_disk() {
    disk.flush_track();
    if (!disk.dirty()) return true;                 // nothing to write
    if (disk.flush_to_file()) return true;
    // Still dirty: the next commit tries again. Say so, a silent failure here
    // is a lost SAVE.
    LOG_ERROR("1541: could not write the disk image back to its file (read-only or locked?)");
    return false;
}

bool C1541::load_rom(const std::string& path) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
    if (!f) return false;
    std::streamsize n = f.tellg();
    f.seekg(0);
    if (n == 0x4000) {                 // 16KB combined image
        f.read(reinterpret_cast<char*>(rom), 0x4000);
    } else if (n == 0x2000) {          // single 8KB half -> mirror into both
        f.read(reinterpret_cast<char*>(rom), 0x2000);
        std::memcpy(rom + 0x2000, rom, 0x2000);
    } else {
        return false;
    }
    have_rom = true;
    return true;
}

void C1541::reset() {
    std::memset(ram, 0, sizeof(ram));
    via1.reset();
    via2.reset();
    cpu_debt = 0;
    last_step_phase = 0;                 // match the reset VIA ORB (no stale stepper delta)
    last_motor_state = false;
    led_seen_ = false;
    disk_swap_cycles = 0;              // don't leave a swap mid-sequence across reset
    disk.set_track(18);                 // home the head deterministically (DOS re-bumps anyway)
    if (cpu) cpu->reset6502();          // reads reset vector from $FFFC/$FFFD (ROM)
    if (fiber_inited && drive_fiber) {  // restart the drive fiber with the reset CPU state
        DeleteFiber((LPVOID)drive_fiber);
        drive_fiber = CreateFiber(0, &C1541::fiber_start, this);
    }
}

// Real 1541 address decoding is PARTIAL: ROM is selected by A15 alone (so the
// 16KB image also appears at $8000-$BFFF), and the 74LS42 decoder ignores
// A13/A14 (so RAM/VIA windows repeat every $2000 below $8000). The VIAs decode
// only A0-A3 for the register select, mirroring every 16 bytes across their
// 1KB windows ($1800-$1BFF / $1C00-$1FFF). Obfuscated drive-side loader code
// uses these mirror addresses on purpose.
uint8_t C1541::cpu_read(uint16_t addr) {
    if (addr & 0x8000) return rom[addr & 0x3FFF];        // A15=1 -> DOS ROM (A14 ignored)
    uint16_t dec = addr & 0x1FFF;                        // A13/A14 not decoded
    if (dec < 0x0800) return ram[dec];                   // 2KB RAM
    if ((dec & 0x1C00) == 0x1800) return via1.readReg(addr & 0x0F);
    if ((dec & 0x1C00) == 0x1C00) return via2.readReg(addr & 0x0F);
    return (uint8_t)(addr >> 8);                         // open bus: floating high byte
}

void C1541::cpu_write(uint16_t addr, uint8_t data) {
    if (addr & 0x8000) return;                           // ROM: writes ignored
    uint16_t dec = addr & 0x1FFF;
    if (dec < 0x0800) { ram[dec] = data; return; }
    if ((dec & 0x1C00) == 0x1800) { via1.writeReg(addr & 0x0F, data); return; }
    if ((dec & 0x1C00) == 0x1C00) { via2.writeReg(addr & 0x0F, data); return; }
    // open bus: writes ignored
}

// --- Cycle-accurate drive CPU: fiber-based single-cycle stepping -------------
// The drive is slaved (sub-clocked one cycle per tick() by the C64), so it can't
// use the "CPU drives the world" model. Instead the drive CPU runs on its own
// fiber whose per-cycle hook yields back to the caller; tick() resumes it for
// exactly one cycle. The shared cpu_6502 core is unchanged.
void C1541::init_fibers() {
    if (fiber_inited) return;
    main_fiber  = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiber(nullptr);
    drive_fiber = CreateFiber(0, &C1541::fiber_start, this);
    cpu->set_cycle_callback(&C1541::drive_yield, this);   // each CPU cycle yields back to main
    fiber_inited = true;
}
void __stdcall C1541::fiber_start(void* p) {
    static_cast<C1541*>(p)->cpu_fiber_loop();
}
void C1541::cpu_fiber_loop() {
    for (;;) cpu->step6502();   // step6502 yields once per cycle via drive_yield()
}
bool C1541::drive_yield(void* user) {
    SwitchToFiber(static_cast<C1541*>(user)->main_fiber);
    return true;               // the drive bus is always available (no VIC BA on the drive)
}

void C1541::set_cycle_accurate(bool on) {
    if (cycle_accurate == on) return;
    cycle_accurate = on;
    cpu_debt = 0;                        // don't carry amortized cycles across a switch
    if (fiber_inited) {
        // The per-cycle yield hook must only be active in fiber mode: if it fired
        // on the plain step6502() path it would SwitchToFiber(main) from the main
        // fiber itself. Re-point it, and restart the drive fiber so no suspended
        // mid-instruction stack is left behind.
        cpu->set_cycle_callback(on ? &C1541::drive_yield : nullptr, on ? this : nullptr);
        if (drive_fiber) {
            DeleteFiber((LPVOID)drive_fiber);
            drive_fiber = CreateFiber(0, &C1541::fiber_start, this);
        }
    }
}

void C1541::tick() {
    // 1 drive cycle: clock both VIAs, exchange IEC, amortize one CPU instruction.
    wire_iec_to_via1();          // present current bus state to VIA1 inputs/CA1
    via1.tick();
    via2.tick();

    // --- VIA2 disk mechanism (head/GCR read path) ---
    uint8_t pb2 = via2.getORB() & via2.getDDRB();   // only actively-driven pins
    bool motor = (pb2 & 0x04) != 0;                 // PB2 spindle motor
    if (pb2 & 0x08) led_seen_ = true;               // PB3 activity LED
    uint8_t phase = pb2 & 0x03;                      // PB0,PB1 stepper phase
    if (phase != last_step_phase) {
        int d = (phase - last_step_phase) & 3;
        if (d == 1)      disk.step(+1);             // inward (toward track 35)
        else if (d == 3) disk.step(-1);            // outward (toward track 1)
        last_step_phase = phase;
    }
    disk.set_density((pb2 >> 5) & 0x03);            // PB5/PB6 set the read-clock divider

    // Write mode = the actual VIA2 CB2 LINE level (low = write gate open). The
    // DOS uses the fixed output modes (110 write / 111 read); auto-handshake
    // modes idle high (read). In CB2 input modes the real pin floats high via
    // its pull-up (read), hence the output-mode guard.
    uint8_t pcr2 = via2.getPCR();
    bool writing = (pcr2 & 0x80) != 0 && !via2.getCB2Output();

    bool byte_ready = false;
    if (motor && disk.mounted())
        byte_ready = disk.tick_surface(writing);   // read media / write-divider clock

    if (writing) {
        // Capture the DOS-written byte onto the track instead of presenting a read.
        if (byte_ready && disk.mounted()) disk.write_byte_at_head(via2.getPortAOutput());
    } else {
        via2.setPortAInput(disk.current_byte());   // present the byte under the head
    }
    uint8_t pb2in = 0xFF;                            // PB7 SYNC high (inactive) by default
    if (motor && !writing && disk.sync_active()) pb2in &= ~0x80; // SYNC only meaningful when reading

    // Write-protect sense (PB4) + disk-change signalling. PB4=1 means "not write
    // protected". On a swap, sequence WP protected->no-disk->protected->settle so
    // the DOS sees the transitions and re-reads the new disk (Pi1541 model).
    bool wp_writable;
    if (disk_swap_cycles > 0) {
        uint32_t r = disk_swap_cycles;
        if      (r > SWAP_NO_DISK + SWAP_INSERTING) wp_writable = false; // old disk ejecting
        else if (r > SWAP_INSERTING)                wp_writable = true;  // gap: no disk
        else                                        wp_writable = false; // new disk inserting
        disk_swap_cycles--;
    } else {
        wp_writable = true;     // settled (D64 images are treated as writable)
    }
    if (!wp_writable) pb2in &= ~0x10;                // clear PB4 when write-protected
    via2.setPortBInput(pb2in);

    // BYTE-READY. In read mode it's suppressed during a sync mark (the sync detector
    // holds the shifter's bit counter reset, so the first post-sync byte is the header
    // ID); in write mode it must fire every byte to pace the DOS's writes.
    bool br = byte_ready && (writing || !disk.sync_active());

    // The byte-ready line feeds TWO places on real hardware:
    // 1. VIA2 CA1 (active-low pulse; the DOS programs PCR2 for the falling edge).
    //    Fastloaders/protections poll the CA1 flag in $1C0D instead of BVC, so CA1
    //    must see every byte. Reading $1C01 clears the flag, as on the real chip.
    via2.setCA1(!br);

    // 2. The 6502 SO pin (sets V flag) - but only while SOE (VIA2 CA2 output) is
    //    high. The DOS keeps CA2 in manual-high mode; protections (V-MAX!, RapidLok)
    //    drop SOE to mask byte-ready while they manipulate the head.
    if (br && via2.getCA2Output())
        cpu->P |= 0x40;                             // 0x40 = V (overflow) flag

    // Motor on->off edge: a disk operation finished -> commit any writes to the host.
    if (last_motor_state && !motor) commit_disk();
    last_motor_state = motor;

    // Deliver the VIAs' (level-sensitive) IRQ line to the drive CPU, mirroring
    // C64Bus::update_cpu_irq(). Without this the drive never runs its VIA1 CA1
    // (ATN) interrupt handler and never answers the serial bus -> C64 hangs.
    cpu->set_irq_line(via1.irqLine() || via2.irqLine());

    if (cycle_accurate) {
        if (!fiber_inited) init_fibers();
        SwitchToFiber((LPVOID)drive_fiber);   // advance the drive CPU exactly one cycle
    } else {
        if (cpu_debt <= 0) cpu_debt = cpu->step6502();
        cpu_debt--;
    }
    wire_iec_from_via1();        // publish VIA1 outputs back onto the bus
}

// IEC wiring. Polarity follows the standard VICE-style mapping; it will be
// validated later by a functional LOAD"$",8 test once a DOS ROM is present.
// To flip a line's sense during bring-up, invert the individual line below.
void C1541::wire_iec_from_via1() {
    if (!iec) return;
    // Only pins configured as OUTPUTS drive the bus (orb & ddrb). Custom drive
    // code (e.g. the ESI loader) flips DDRB to take lines off the bus; using
    // raw ORB here kept phantom pulls active and pinned DATA low all through
    // the loader's ATN-strobed transfer.
    uint8_t orb  = via1.getORB();
    uint8_t ddrb = via1.getDDRB();
    uint8_t driven = orb & ddrb;
    iec->clk_drive  = (driven & 0x08) != 0;   // PB3 CLK out -> pull low
    bool data_out   = (driven & 0x02) != 0;   // PB1 DATA out -> pull low

    // PB4 ATNA feeds the UD3 XOR gate. As an input (DDRB.4=0) the pin floats
    // HIGH through the pull-up, which silences the gate while ATN is asserted.
    bool atna = (ddrb & 0x10) ? ((orb & 0x10) != 0) : true;

    // 1541 hardware ATN-acknowledge (XOR gate UD3, per Pi1541): DATA is also
    // pulled low when the ATNA level differs from the asserted ATN-in level.
    // On ATN assert (atna still 0) this auto-pulls DATA; the DOS sets ATNA to
    // match, releasing it once the drive is ready. (NOT a plain AND.)
    bool atna_pull  = (atna != iec->atn_low());
    iec->data_drive = data_out || atna_pull;
}

void C1541::wire_iec_to_via1() {
    if (!iec) return;
    // The 1541 reads the (active-low) bus through INVERTING buffers, so a VIA1 PB
    // input bit reads 1 when the line is ASSERTED (low), 0 when released (high).
    // This must match CA1 below (same ATN-in signal) or the ATN handler misreads.
    uint8_t pb = 0;
    if (iec->data_low()) pb |= 0x01;       // PB0 DATA in (1 = asserted)
    if (iec->clk_low())  pb |= 0x04;       // PB2 CLK in  (1 = asserted)
    if (iec->atn_low())  pb |= 0x80;       // PB7 ATN in  (1 = asserted)
    via1.setPortBInput(pb);
    via1.setCA1(iec->atn_low());           // ATN edge -> CA1 IRQ (DOS attention handler)
}
