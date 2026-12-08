// =============================================================================
// commodore64.h - Commodore 64 System Emulation
// Copyright (C) 2025 - Released under The Unlicense
// =============================================================================

#ifndef COMMODORE64_H
#define COMMODORE64_H

#include <cstdint>
#include <string>
#include <functional>
#include <vector>
#include <cstring>
#include <memory>

#include "cpu_6502.h"
#include "commodore1541.h"
#include "VICII.h"
#include "sid_6581.h"
#include "cia_6526.h"
#include "c1541_lle.h"
#include "iec_bus.h"
#include "datasette.h"

// =============================================================================
// CRT File Structures
// =============================================================================
#pragma pack(push, 1)
struct CrtHeader {
	char signature[16];
	uint32_t header_len;
	uint16_t version;
	uint16_t hardware_type;
	uint8_t exrom;
	uint8_t game;
	uint8_t reserved[6];
	char name[32];
};

struct CrtChipHeader {
	char signature[4];
	uint32_t packet_len;
	uint16_t chip_type;
	uint16_t bank;
	uint16_t load_addr;
	uint16_t size;
};
#pragma pack(pop)

// =============================================================================
// Cartridge Types
// =============================================================================
enum CartridgeType {
	CART_NONE = -1,
	CART_NORMAL = 0,
	CART_ACTION_REPLAY = 1,
	CART_KCS_POWER = 2,
	CART_FINAL_CARTRIDGE_III = 3,
	CART_SIMONS_BASIC = 4,
	CART_OCEAN_TYPE_1 = 5,
	CART_EXPERT = 6,
	CART_FUN_PLAY = 7,
	CART_SUPER_GAMES = 8,
	CART_ATOMIC_POWER = 9,
	CART_EPYX_FASTLOAD = 10,
	CART_WESTERMANN = 11,
	CART_REX = 12,
	CART_FINAL_CARTRIDGE_I = 13,
	CART_MAGIC_FORMEL = 14,
	CART_C64_GAME_SYSTEM = 15,
	CART_WARPSPEED = 16,
	CART_DINAMIC = 17,
	CART_ZAXXON = 18,
	CART_MAGIC_DESK = 19,
	CART_SUPER_SNAPSHOT_V5 = 20,
	CART_COMAL80 = 21,
	CART_STRUCTURED_BASIC = 22,
	CART_ROSS = 23,
	CART_DELA_EP64 = 24,
	CART_DELA_EP7X8 = 25,
	CART_DELA_EP256 = 26,
	CART_REX_EP256 = 27,
	CART_MIKRO_ASSEMBLER = 28,
	CART_FINAL_CARTRIDGE_PLUS = 29,
	CART_ACTION_REPLAY4 = 30,
	CART_STARDOS = 31,
	CART_EASYFLASH = 32,
	CART_EASYFLASH_XBANK = 33,
	CART_CAPTURE = 34,
	CART_ACTION_REPLAY3 = 35,
	CART_RETRO_REPLAY = 36,
	CART_MMC64 = 37,
	CART_MMC_REPLAY = 38,
	CART_IDE64 = 39,
	CART_SUPER_SNAPSHOT_V4 = 40,
	CART_GMOD2 = 60,
	CART_GMOD3 = 62,
	CART_TYPE_MAX
};

// =============================================================================
// Cartridge Constants and State
// =============================================================================
constexpr size_t CART_MAX_BANKS = 64;
constexpr size_t CART_BANK_SIZE = 8192;

struct CartridgeState {
	CartridgeType type = CART_NONE;
	uint8_t current_bank = 0;
	uint8_t num_banks = 0;
	
	// EasyFlash specific
	uint8_t easyflash_control = 0;
	uint8_t easyflash_bank = 0;
	bool easyflash_jumper = true;
	uint8_t easyflash_ram[256];
	// Ocean specific
	bool ocean_16k_mirror = false;
	
	// Generic
	bool cart_disabled = false;
	bool ultimax_mode = false;
	
	void reset() {
		current_bank = 0;
		easyflash_control = 0;
		easyflash_bank = 0;
		cart_disabled = false;
		ultimax_mode = false;
		ocean_16k_mirror = false;
		std::memset(easyflash_ram, 0xFF, sizeof(easyflash_ram));
	}
};

// =============================================================================
// System Constants
// =============================================================================
constexpr int C64_CPU_FREQ_NTSC = 1022727;
constexpr int C64_CPU_FREQ_PAL = 985248;

// =============================================================================
// C64 Keyboard
// =============================================================================
class C64Keyboard {
public:
	enum KeyCode {
		C64_KEY_DEL = 0x00, C64_KEY_RETURN = 0x01, C64_KEY_CRSR_LR = 0x02, C64_KEY_F7 = 0x03,
		C64_KEY_F1 = 0x04, C64_KEY_F3 = 0x05, C64_KEY_F5 = 0x06, C64_KEY_CRSR_UD = 0x07,
		C64_KEY_3 = 0x08, C64_KEY_W = 0x09, C64_KEY_A = 0x0A, C64_KEY_4 = 0x0B,
		C64_KEY_Z = 0x0C, C64_KEY_S = 0x0D, C64_KEY_E = 0x0E, C64_KEY_LSHIFT = 0x0F,
		C64_KEY_5 = 0x10, C64_KEY_R = 0x11, C64_KEY_D = 0x12, C64_KEY_6 = 0x13,
		C64_KEY_C = 0x14, C64_KEY_F = 0x15, C64_KEY_T = 0x16, C64_KEY_X = 0x17,
		C64_KEY_7 = 0x18, C64_KEY_Y = 0x19, C64_KEY_G = 0x1A, C64_KEY_8 = 0x1B,
		C64_KEY_B = 0x1C, C64_KEY_H = 0x1D, C64_KEY_U = 0x1E, C64_KEY_V = 0x1F,
		C64_KEY_9 = 0x20, C64_KEY_I = 0x21, C64_KEY_J = 0x22, C64_KEY_0 = 0x23,
		C64_KEY_M = 0x24, C64_KEY_K = 0x25, C64_KEY_O = 0x26, C64_KEY_N = 0x27,
		C64_KEY_PLUS = 0x28, C64_KEY_P = 0x29, C64_KEY_L = 0x2A, C64_KEY_MINUS = 0x2B,
		C64_KEY_PERIOD = 0x2C, C64_KEY_COLON = 0x2D, C64_KEY_AT = 0x2E, C64_KEY_COMMA = 0x2F,
		C64_KEY_POUND = 0x30, C64_KEY_ASTERISK = 0x31, C64_KEY_SEMICOLON = 0x32, C64_KEY_HOME = 0x33,
		C64_KEY_RSHIFT = 0x34, C64_KEY_EQUALS = 0x35, C64_KEY_UPARROW = 0x36, C64_KEY_SLASH = 0x37,
		C64_KEY_1 = 0x38, C64_KEY_LEFTARROW = 0x39, C64_KEY_CTRL = 0x3A, C64_KEY_2 = 0x3B,
		C64_KEY_SPACE = 0x3C, C64_KEY_CBM = 0x3D, C64_KEY_Q = 0x3E, C64_KEY_STOP = 0x3F,
		C64_KEY_NONE = 0xFF
	};
	void reset();
	void key_down(uint8_t key_code);
	void key_up(uint8_t key_code);
	uint8_t scan(uint8_t row_select);
	// Settle the port A (rows) and port B (cols) pin levels through the closed
	// keys. strong_cols: columns port B drives high as outputs. driven_low_rows:
	// rows port A drives low as outputs.
	void resolve_pins(uint8_t& rows, uint8_t& cols,
		uint8_t strong_cols = 0, uint8_t driven_low_rows = 0) const;
private:
	uint8_t matrix[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
};

// =============================================================================
// C64 Joystick
// =============================================================================
class C64Joystick {
public:
	enum Button { JOY_UP = 0x01, JOY_DOWN = 0x02, JOY_LEFT = 0x04, JOY_RIGHT = 0x08, JOY_FIRE = 0x10 };
	void reset();
	void set_button(Button btn, bool pressed);
	uint8_t read() const { return state; }
private:
	uint8_t state = 0xFF;
};

// =============================================================================
// C64 System Bus
// =============================================================================
class C64Bus {
public:
	uint8_t ram[65536];
	uint8_t basic_rom[8192];
	uint8_t kernal_rom[8192];
	uint8_t char_rom[4096];
	uint8_t color_ram[1024];

	// Banked cartridge ROM
	uint8_t cart_rom_l[CART_MAX_BANKS * CART_BANK_SIZE];
	uint8_t cart_rom_h[CART_MAX_BANKS * CART_BANK_SIZE];
	CartridgeState cart_state;

	VIC_II vic;
	CIA_6526 cia1;
	CIA_6526 cia2;
	SID_6581 sid;
	C64Keyboard keyboard;
	C64Joystick joystick1;
	C64Joystick joystick2;
	C1541HLE disk;
	cpu_6502* cpu = nullptr;

	// Low-level 1541 emulation + IEC serial bus coupling.
	enum DriveMode { DRIVE_HLE, DRIVE_LLE };
	DriveMode drive_mode = DRIVE_HLE;
	// Default: the CPU drives the world one cycle at a time (raster-exact, via the
	// cpu_cycle_thunk callback), so VIC/CIA/SID register writes land on the exact
	// cycle of the instruction. false = legacy bunched model (the world advances
	// per master cycle, the CPU is debt-stepped a whole instruction at a time);
	// opt-out via ini [CPU] CycleAccurate=0. Toggle via C64System::set_cpu_cycle_accurate().
	bool cpu_cycle_accurate = true;
	IECBus iec;
	C1541 drive_lle;

	uint8_t cpu_port_dir = 0x2F;
	uint8_t cpu_port_data = 0x37;
	bool is_pal = false;
	int cycles_per_frame;
	int cpu_freq;
	bool vic_irq = false;
	bool cia1_irq = false;
	bool cia2_nmi = false;
	uint8_t cpu_ddr = 0x00;
	uint8_t cpu_port_val = 0xFF;
	uint8_t cpu_port_float = 0x00;   // bits 3/6/7 as last driven while outputs (they float when inputs)

	// Datasette on the cassette port: the read line goes to CIA1 FLAG, the
	// PLAY key to port bit 4 (low while down), port bit 5 drives the motor.
	Datasette tape;
	bool tape_motor() const { return (cpu_ddr & 0x20) && !(cpu_port_val & 0x20); }
	bool tape_active() const { return tape.playing() && tape_motor(); }   // tape loading -> auto-warp
	// Levels on the 6510 port's input pins: bits 0-2 pulled high, bit 4 the
	// cassette sense, bit 5 (motor) reads 0, bits 3/6/7 float.
	uint8_t cpu_port_pins() const {
		return (uint8_t)(0x07 | (tape.playing() ? 0x00 : 0x10) | cpu_port_float);
	}
	void update_cpu_port_pins();     // hand cpu_port_pins() to the CPU core
	void tape_play();                // PLAY down (also when a tape is already playing)
	void tape_stop();                // STOP: releases PLAY
	void tape_rewind();
	void tape_eject();

	uint8_t exrom = 1;
	uint8_t game = 1;

	int cpu_debt = 0;            // CPU cycle-debt carried across the execute_frame loop
	int drive_clock_accum = 0;   // fractional drive-clock accumulator (1MHz vs cpu_freq)
	int tod_clock_accum = 0;     // mains-frequency accumulator for the CIA TOD pins
	// RESTORE holds /NMI low for a short pulse (the key feeds a one-shot, so a
	// held key gives one NMI). 2000 cycles is about 2 ms.
	static constexpr int RESTORE_PULSE_CYCLES = 2000;
	int restore_cycles = 0;
	void press_restore();        // RESTORE key down
	void update_cpu_nmi();       // drive the CPU /NMI pin from CIA2 and RESTORE
	void tick_slow_lines();      // per cycle: RESTORE pulse and TOD clock inputs

	// The std::function callbacks installed by the constructor capture `this`.
	C64Bus(const C64Bus&) = delete;
	C64Bus& operator=(const C64Bus&) = delete;

	std::vector<int16_t> audio_buffer;
	float cycles_per_sample = 0.0f;
	float sample_cycle_accumulator = 0.0f;
	int32_t audio_accumulator = 0;
	int32_t audio_samples_count = 0;
	int audio_sample_rate = 44100;
	int audio_fps = 60;

	C64Bus();
	void set_video_standard(bool pal);
	void init_audio(int sample_rate, int fps);
	void setup_cia_callbacks();
	void sync_iec_to_cia2();
	void update_cpu_irq();
	bool load_rom(const std::string& path, uint8_t* dest, size_t size);
	bool load_roms(const std::string& basic_path, const std::string& kernal_path, const std::string& chargen_path);
	uint8_t read(uint16_t addr);
	void write(uint16_t addr, uint8_t data);
	uint8_t read_io(uint16_t addr);
	void write_io(uint16_t addr, uint8_t data);
	uint8_t read_cartridge_io(uint16_t addr);
	void write_cartridge_io(uint16_t addr, uint8_t data);
	bool execute_cycle();
	void execute_frame();
	bool world_tick();                  // advance all chips + drive/IEC by one cycle; returns bus-available
	bool frame_done = false;            // set by world_tick when the VIC completes a frame
	static bool cpu_cycle_thunk(void* user) { return static_cast<C64Bus*>(user)->world_tick(); }
	// True while the low-level drive is spinning (seeking/reading) -> drives auto-warp.
	// "Loading" = motor on AND either serial traffic within the last half second
	// or a disk job queued in the drive (a long seek or header search keeps the
	// bus silent for longer than that). The motor alone keeps spinning for
	// seconds after a load, and games start their digi speech/music in that
	// window - warping there shreds the audio - so the motor is not enough.
	static constexpr uint32_t IEC_QUIET_LIMIT = 500000;   // C64 cycles (~0.5 s)
	uint32_t iec_quiet_cycles = 0x7FFFFFFF;
	uint8_t  iec_last_state = 0;
	bool drive_active() const {
		return drive_mode == DRIVE_LLE && drive_lle.motor_on() &&
			(iec_quiet_cycles < IEC_QUIET_LIMIT || drive_lle.job_pending());
	}
	const uint32_t* get_frame_buffer() const { return vic.frame_buffer; }
	void reset();
	bool load_prg(const std::string& path, bool autorun = false);
	bool load_cartridge(const std::string& path);
	bool load_cartridge_crt(const std::string& path);
	bool load_cartridge_bin(const std::string& path, CartridgeType type = CART_NORMAL);
	void eject_cartridge();
	void update_cartridge_mapping();
	static CartridgeType detect_bin_type(size_t file_size);
	static const char* get_cart_type_name(CartridgeType type);
};

// =============================================================================
// C64 System Wrapper
// =============================================================================
class C64System {
public:
	C64Bus bus;
	cpu_6502* cpu = nullptr;
	MemoryReadByte read_handlers[2];
	MemoryWriteByte write_handlers[2];
	std::string basic_path = "roms/basic.901226-01.bin";
	std::string kernal_path = "roms/kernal.901227-02.bin";
	std::string chargen_path = "roms/characters.901225-01.bin";
	std::string dos1541_path = "roms/dos1541";
	int mixer_channel_id = 0;
	bool video_is_pal = false;

	C64System();
	~C64System();
	bool init(const std::string& rom_path = "");
	void reset();            // C64 reset only (1541 keeps its RAM, CPU and disk)
	void hard_reset();       // C64 and 1541 together, like the reset line on real HW (disk kept)
	void run_frame();
	// Switch the CPU between the legacy bunched model (false, default) and the
	// raster-exact per-cycle model (true). Registers/clears the per-cycle callback.
	void set_cpu_cycle_accurate(bool on);
	bool cpu_cycle_accurate() const { return bus.cpu_cycle_accurate; }
	void set_video_standard(bool pal);
	bool is_pal() const { return bus.is_pal; }
	const uint32_t* get_display() const { return bus.get_frame_buffer(); }
	void key_down(C64Keyboard::KeyCode key_code);
	void key_up(C64Keyboard::KeyCode key_code);
	void set_joystick_button(int port, C64Joystick::Button btn, bool pressed);
	bool init_joystick();
	void shutdown_joystick();
	// Game controllers (host/input/padin.h): the first connected pad drives
	// joystick port `first_port` (1 or 2), the second pad the other port. Presses only
	// the pad's directions and fire; the caller resets the ports before and applies the
	// keyboard joystick after.
	void update_joystick(int first_port);
	bool load_prg(const std::string& path, bool autorun = false);
	bool load_cartridge(const std::string& path);
	void eject_cartridge();
	bool mount_d64(const std::string& path);
	void set_drive_folder(const std::string& path);
};

extern C64Bus* g_c64_bus;

// Old "Street Rod fix": skip the VIC bad-line stun for $D012-polling
// fastloaders during a low-level drive transfer. Off by default.
void set_raster_loader_ba_hack(bool on);

#endif // COMMODORE64_H
