// =============================================================================
// commodore64.cpp - Commodore 64 System Emulation Implementation
// This is the core system files.
// Copyright (C) 2025 - Released under The Unlicense
// =============================================================================

#include "commodore64.h"
#include "host/input/padin.h"
#include "host/input/pad_to_joystick.h"
#include "sys_log.h"
#include <cstring>
#include <fstream>
#include <iostream>
#include <algorithm> // for std::clamp
#include <cmath>     // for filter math
#include <cctype>
#include <filesystem>


namespace fs = std::filesystem;

// =============================================================================
// Byte swap helpers (use existing _byteswap_ushort if on MSVC)
// =============================================================================
#ifndef CART_SWAP16
#ifdef _MSC_VER
#define CART_SWAP16(x) _byteswap_ushort(x)
#define CART_SWAP32(x) _byteswap_ulong(x)
#else
#define CART_SWAP16(x) __builtin_bswap16(x)
#define CART_SWAP32(x) __builtin_bswap32(x)
#endif
#endif

static void ApplyEasyFlashConfig(C64Bus* bus, uint8_t reg02)
{
	// EasyFlash control register $DE02:  bit0 = GAME, bit1 = EXROM, bit2 = MODE,
	// bit7 = LED.  /EXROM is always driven by the EXROM bit.  /GAME is driven by the
	// GAME bit when MODE=1, and by the boot jumper only when MODE=0 (boot).  Lines are
	// active-low; bus->exrom/game use 0 = asserted (ROM mapped in).
	//
	// Computed straight from the spec — the old 16-entry table folded the jumper into
	// the index for MODE=1 too, so a normal 16K config ($87) wrongly became "off" and
	// the cart banked itself out (e.g. the Maniac Mansion EasyFlash conversion).
	const int game_bit  = (reg02 >> 0) & 1;
	const int exrom_bit = (reg02 >> 1) & 1;
	const int mode      = (reg02 >> 2) & 1;

	bus->exrom = exrom_bit ? 0 : 1;                         // EXROM bit set -> /EXROM active
	bus->game  = mode ? (game_bit ? 0 : 1)                  // MODE=1: GAME from the GAME bit
	                  : (bus->cart_state.easyflash_jumper ? 0 : 1);  // MODE=0: GAME from jumper
	bus->cart_state.cart_disabled = (bus->exrom == 1 && bus->game == 1);

	LOG_DEBUG("EASYFLASH: reg02=$%02X mode=%d -> EXROM=%u GAME=%u disabled=%d",
		reg02, mode, bus->exrom, bus->game, bus->cart_state.cart_disabled ? 1 : 0);
}




// =============================================================================
// get_cart_type_name - Returns human-readable cartridge type name
// =============================================================================
const char* C64Bus::get_cart_type_name(CartridgeType type) {
	switch (type) {
	case CART_NONE: return "None";
	case CART_NORMAL: return "Normal";
	case CART_ACTION_REPLAY: return "Action Replay";
	case CART_KCS_POWER: return "KCS Power";
	case CART_FINAL_CARTRIDGE_III: return "Final Cartridge III";
	case CART_SIMONS_BASIC: return "Simons' BASIC";
	case CART_OCEAN_TYPE_1: return "Ocean Type 1";
	case CART_EXPERT: return "Expert";
	case CART_FUN_PLAY: return "Fun Play";
	case CART_SUPER_GAMES: return "Super Games";
	case CART_ATOMIC_POWER: return "Atomic Power";
	case CART_EPYX_FASTLOAD: return "Epyx FastLoad";
	case CART_WESTERMANN: return "Westermann";
	case CART_REX: return "Rex";
	case CART_FINAL_CARTRIDGE_I: return "Final Cartridge I";
	case CART_MAGIC_FORMEL: return "Magic Formel";
	case CART_C64_GAME_SYSTEM: return "C64 Game System";
	case CART_WARPSPEED: return "WarpSpeed";
	case CART_DINAMIC: return "Dinamic";
	case CART_ZAXXON: return "Zaxxon";
	case CART_MAGIC_DESK: return "Magic Desk";
	case CART_SUPER_SNAPSHOT_V5: return "Super Snapshot V5";
	case CART_COMAL80: return "COMAL-80";
	case CART_EASYFLASH: return "EasyFlash";
	case CART_EASYFLASH_XBANK: return "EasyFlash xbank";
	case CART_RETRO_REPLAY: return "Retro Replay";
	case CART_ACTION_REPLAY4: return "Action Replay 4";
	case CART_ACTION_REPLAY3: return "Action Replay 3";
	case CART_GMOD2: return "GMod2";
	case CART_GMOD3: return "GMod3";
	default: return "Unknown";
	}
}

// =============================================================================
// detect_bin_type - Auto-detect cartridge type from file size
// =============================================================================
CartridgeType C64Bus::detect_bin_type(size_t file_size) {
	switch (file_size) {
	case 8192:    return CART_NORMAL;      // 8KB
	case 16384:   return CART_NORMAL;      // 16KB
	case 65536:   return CART_OCEAN_TYPE_1; // 64KB
	case 131072:  return CART_OCEAN_TYPE_1; // 128KB
	case 262144:  return CART_OCEAN_TYPE_1; // 256KB
	case 524288:  return CART_OCEAN_TYPE_1; // 512KB
	case 1048576: return CART_EASYFLASH;   // 1MB
	default:
		if (file_size <= 16384) return CART_NORMAL;
		return CART_OCEAN_TYPE_1;
	}
}

// =============================================================================
// Global Instance
// =============================================================================

C64Bus* g_c64_bus = nullptr;

// =============================================================================
// C64 Keyboard Implementation
// =============================================================================

void C64Keyboard::reset() {
	for (int i = 0; i < 8; i++) {
		matrix[i] = 0xFF;
	}
}

void C64Keyboard::key_down(uint8_t key_code) {
	if (key_code == C64_KEY_NONE) return; // Updated Enum Name
	int row = key_code >> 3;
	int col = key_code & 0x07;
	matrix[row] &= ~(1 << col);
}

void C64Keyboard::key_up(uint8_t key_code) {
	if (key_code == C64_KEY_NONE) return; // Updated Enum Name
	int row = key_code >> 3;
	int col = key_code & 0x07;
	matrix[row] |= (1 << col);
}

uint8_t C64Keyboard::scan(uint8_t row_select) {
	uint8_t result = 0xFF;

	for (int row = 0; row < 8; row++) {
		if ((row_select & (1 << row)) == 0) {
			// This row is selected (active low)
			result &= matrix[row];
		}
	}

	return result;
}

void C64Keyboard::resolve_pins(uint8_t& rows, uint8_t& cols,
	uint8_t strong_cols, uint8_t driven_low_rows) const {
	// Closed keys connect the two ports in either direction. Propagate low
	// levels until stable, including joystick grounding and multi-key ghosting.
	//
	// Port B drives a high output much harder than port A sinks a low one, so
	// a column that port B outputs high (strong_cols) holds its level against a
	// single closed key and passes nothing on. Two or more low port A outputs
	// (driven_low_rows) on the same column do overpower it. This follows VICE
	// read_ciapb / ciapb_forcelow and its testprogs/CIA/ciaports.
	uint8_t overpowered = 0;
	for (int col = 0; col < 8; ++col) {
		const uint8_t bit = (uint8_t)(1 << col);
		if (!(strong_cols & bit)) continue;
		int sinks = 0;
		for (int row = 0; row < 8; ++row)
			if ((driven_low_rows & (1 << row)) && !(matrix[row] & bit)) ++sinks;
		if (sinks >= 2) overpowered |= bit;
	}
	const uint8_t held_high = (uint8_t)(strong_cols & ~overpowered);

	uint8_t old_rows, old_cols;
	do {
		old_rows = rows; old_cols = cols;
		for (int row = 0; row < 8; ++row) {
			if (!(rows & (1 << row))) cols &= (uint8_t)(matrix[row] | held_high);
			if ((uint8_t)~cols & (uint8_t)~matrix[row]) rows &= ~(1 << row);
		}
	} while (rows != old_rows || cols != old_cols);
}

// =============================================================================
// C64 Joystick Implementation
// =============================================================================

void C64Joystick::reset() {
	state = 0xFF;
}

void C64Joystick::set_button(Button btn, bool pressed) {
	if (pressed) {
		state &= ~btn;
	}
	else {
		state |= btn;
	}
}
// =============================================================================
// C64 Bus Implementation
// =============================================================================

C64Bus::C64Bus() {
	// Initialize memory
	std::memset(ram, 0, sizeof(ram));
	std::memset(color_ram, 0, sizeof(color_ram));

	// Standard C64 power-on RAM pattern
	for (int i = 0; i < 65536; i += 128) {
		for (int j = 0; j < 64; j++) {
			ram[i + j] = 0x00;
		}
		for (int j = 64; j < 128; j++) {
			ram[i + j] = 0xFF;
		}
	}

	// Setup VIC memory pointers
	vic.set_memory(ram, char_rom, color_ram);
	// The VIC has its own PLA view, independent of the CPU's $0001 port.
	// In Ultimax, ROMH's upper 4K replaces the top of every VIC bank;
	// all remaining VIC addresses see RAM, including the chargen windows.
	vic.memory_read_callback = [this](uint16_t addr) -> uint8_t {
		if (exrom && !game) {
			if ((addr & 0x3fff) >= 0x3000)
				return cart_rom_h[size_t(cart_state.current_bank) * CART_BANK_SIZE +
					0x1000 + (addr & 0xfff)];
			return ram[addr];
		}
		if ((addr & 0x7000) == 0x1000) return char_rom[addr & 0xfff];
		return ram[addr];
	};
	vic.char_rom_hidden_callback = [this] { return exrom && !game; };
	// HLE drive needs a back-pointer to the bus, or check_traps() bails on its
	// first line (!bus) and never intercepts the KERNAL -> "DEVICE NOT PRESENT".
	disk.set_bus(this);
	// CHANGED: Center the 320x200 image inside the 384x262 NTSC frame
	// X Offset 96: Centers the main graphics (starts ~cycle 16/px 128)
	// Y Offset 20: Centers the main graphics (starts ~line 51)
	vic.set_output_offsets(96, 20);

	setup_cia_callbacks();

	// Default Cartridge State: Disconnected (High)
	exrom = 1;
	game = 1;

	// Default Video Standard (NTSC)
	set_video_standard(false);

	// Audio defaults
	audio_sample_rate = 44100;
	audio_fps = 60;
}

void C64Bus::set_video_standard(bool pal) {
	is_pal = pal;

	// VIC timing
	vic.set_pal(pal);

	// System timing
	cpu_freq = pal ? C64_CPU_FREQ_PAL : C64_CPU_FREQ_NTSC;
	cycles_per_frame = pal ? (63 * 312) : (65 * 263);

	// Palette
	C64_SetActivePalette(pal);

	sid.set_clock_hz(cpu_freq);
	
	// TOD clocks receive 50Hz (PAL) or 60Hz (NTSC) from video sync
	cia1.set_tod_input_frequency(pal);
	cia2.set_tod_input_frequency(pal);
}

void C64Bus::init_audio(int sample_rate, int fps) {
	audio_sample_rate = sample_rate;
	audio_fps = fps;

	audio_accumulator = 0;
	audio_samples_count = 0;
	sample_cycle_accumulator = 0;

	// Calculate cycles per audio sample to generate EXACTLY the number of samples
	// that the mixer expects per frame (sample_rate / fps).
	//
	// Fixed calculation: cycles_per_sample = cycles_per_frame / samples_per_frame
	//   - This ensures we generate exactly the samples the mixer expects
	//   - PAL: 19656/882 = 22.29 -> generates exactly 882 samples
	//   - NTSC: 17095/735 = 23.26 -> generates exactly 735 samples
	//
	// The slight pitch difference (<0.3%) is imperceptible but fixes audio glitches.
	int samples_per_frame = sample_rate / fps;
	cycles_per_sample = (float)cycles_per_frame / (float)samples_per_frame;

	// Pre-allocate buffer for one frame + safety margin
	audio_buffer.clear();
	audio_buffer.reserve(samples_per_frame + 200);
}

void C64Bus::setup_cia_callbacks() {
	// CIA1 Port A: Keyboard row select, joystick 2
	cia1.port_a_callback = [this](uint8_t data, uint8_t dir) {
		// Directly connected to keyboard matrix row select
		};

	// CIA1 IRQ -> CPU IRQ
	cia1.irq_callback = [this](bool active) {
		cia1_irq = active;
		update_cpu_irq();
		};

	// CIA2 Port A: VIC bank select, IEC serial bus
	cia2.port_a_callback = [this](uint8_t data, uint8_t dir) {
		// Bits 0-1 select VIC bank (active low!)
		uint8_t bank_bits = (~data) & 0x03;
		uint16_t vic_bank = bank_bits * 0x4000;
		vic.set_vic_bank(vic_bank);
		if (drive_mode == DRIVE_LLE) {
			// The inverters see the pin level, not the direction: a pin set
			// as input floats high and pulls its line ($DD02 loaders).
			const uint8_t pins = (uint8_t)(data | ~dir);
			iec.atn_c64  = (pins & 0x08) != 0;    // PA3 ATN out
			iec.clk_c64  = (pins & 0x10) != 0;    // PA4 CLK out
			iec.data_c64 = (pins & 0x20) != 0;    // PA5 DATA out
		}
		};

	// CIA2 NMI -> CPU NMI
	cia2.irq_callback = [this](bool active) {
		// NMI pin: the core latches the inactive->active edge itself and takes
		// it at the next instruction boundary. This callback fires from inside
		// world_tick() (mid-instruction in cycle-accurate mode), so it must not
		// call nmi6502() directly.
		cia2_nmi = active;
		update_cpu_nmi();
		};

	// VIC IRQ -> CPU IRQ
	vic.irq_callback = [this](bool active) {
		vic_irq = active;
		update_cpu_irq();
		};
	vic.cpu_pc_callback = [this]() -> uint16_t { return cpu ? cpu->get_pc() : (uint16_t)0; };
}

void C64Bus::sync_iec_to_cia2() {
	uint8_t in = 0xFF;                         // released lines read high
	if (iec.clk_low())  in &= ~0x40;           // PA6 CLK in -> 0 when low
	if (iec.data_low()) in &= ~0x80;           // PA7 DATA in -> 0 when low
	cia2.set_port_a_input(in);

	// Called once per C64 cycle: time since the last serial-line edge, for
	// drive_active(). Saturates instead of wrapping.
	const uint8_t st = (uint8_t)((iec.atn_low() ? 1 : 0) | (iec.clk_low() ? 2 : 0) | (iec.data_low() ? 4 : 0));
	if (st != iec_last_state) { iec_last_state = st; iec_quiet_cycles = 0; }
	else if (iec_quiet_cycles < 0x7FFFFFFF) iec_quiet_cycles++;
}

// /NMI is one wired-OR line shared by CIA2 and the RESTORE key. The CPU acts
// on the falling edge only, so RESTORE does nothing while CIA2 already holds
// the line low, exactly as on the real machine.
void C64Bus::update_cpu_nmi() {
	if (cpu) cpu->set_nmi_line(cia2_nmi || restore_cycles > 0);
}

void C64Bus::press_restore() {
	restore_cycles = RESTORE_PULSE_CYCLES;
	update_cpu_nmi();
}

// Once per C64 cycle: the RESTORE pulse, and the TOD clocks. The CIA TOD pins
// are fed from the mains frequency (50 or 60 Hz), not from the video frame
// rate, which is 50.12 Hz PAL / 59.83 Hz NTSC and would drift minutes a day.
void C64Bus::tick_slow_lines() {
	if (restore_cycles > 0 && --restore_cycles == 0) update_cpu_nmi();
	// Datasette: a pulse ending is a falling edge on the read line, which the
	// CIA latches on FLAG. At the end of the tape PLAY pops up (sense goes high).
	if (tape.playing() && tape.tick(tape_motor(), (uint32_t)cpu_freq)) {
		cia1.flag_input();
		if (!tape.playing()) update_cpu_port_pins();
	}
	tod_clock_accum += is_pal ? 50 : 60;
	if (tod_clock_accum >= cpu_freq) {
		tod_clock_accum -= cpu_freq;
		cia1.tod_tick();
		cia2.tod_tick();
	}
}

void C64Bus::update_cpu_port_pins() {
	if (cpu) cpu->set_6510_port_in(cpu_port_pins());
}

void C64Bus::tape_play()   { tape.play(); update_cpu_port_pins(); }
void C64Bus::tape_stop()   { tape.stop(); update_cpu_port_pins(); }
void C64Bus::tape_rewind() { tape.rewind(); update_cpu_port_pins(); }
void C64Bus::tape_eject()  { tape.eject(); update_cpu_port_pins(); }

void C64Bus::update_cpu_irq() {
	// Level-sensitive IRQ pin: the core samples it every bus cycle and polls
	// before an instruction's last cycle, as the NMOS 6502 does.
	if (cpu) cpu->set_irq_line(vic_irq || cia1_irq);
}

bool C64Bus::load_rom(const std::string& path, uint8_t* dest, size_t size) {
	std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
	if (!file.is_open()) {
		LOG_ERROR("Failed to load ROM: %s", path.c_str());
		return false;
	}
	file.read(reinterpret_cast<char*>(dest), size);
	if ((size_t)file.gcount() != size) {
		LOG_ERROR("ROM short read: %s (%lld of %zu bytes)",
			path.c_str(), (long long)file.gcount(), size);
		return false;
	}
	LOG_INFO("Loaded ROM: %s (%zu bytes)", path.c_str(), size);
	return true;
}

bool C64Bus::load_roms(const std::string& basic_path,
	const std::string& kernal_path,
	const std::string& chargen_path) {
	bool success = true;
	success &= load_rom(basic_path, basic_rom, sizeof(basic_rom));
	success &= load_rom(kernal_path, kernal_rom, sizeof(kernal_rom));
	success &= load_rom(chargen_path, char_rom, sizeof(char_rom));
	return success;
}

int g_d012_recent = 0;   // counts down after a CPU read of $D012 (raster); see world_tick BA logic

uint8_t C64Bus::read(uint16_t addr) {
	// 6510 On-Chip Ports
	if (addr == 0x0000) return cpu_ddr;
	if (addr == 0x0001) {
		return (uint8_t)((cpu_port_val & cpu_ddr) | (cpu_port_pins() & ~cpu_ddr));
	}

	uint8_t banking = (uint8_t)((cpu_port_val | (uint8_t)~cpu_ddr) & 0x07);
	bool loram = (banking & 0x01) != 0;
	bool hiram = (banking & 0x02) != 0;
	bool charen = (banking & 0x04) != 0;

	// Current cartridge bank offset
	size_t bank_offset = (size_t)cart_state.current_bank * (size_t)CART_BANK_SIZE;

	// =========================================================================
	// Ultimax Mode (EXROM=1, GAME=0)
	// =========================================================================
	if (exrom && !game) {
		// ROML at $8000-$9FFF
		if (addr >= 0x8000 && addr <= 0x9FFF) {
			return cart_rom_l[bank_offset + (size_t)(addr - 0x8000)];
		}
		// ROMH at $E000-$FFFF
		if (addr >= 0xE000) {
			return cart_rom_h[bank_offset + (size_t)(addr - 0xE000)];
		}
		// I/O area still accessible
		if (addr >= 0xD000 && addr <= 0xDFFF) {
			return read_io(addr);
		}
		// RAM only at $0000-$0FFF in Ultimax
		if (addr < 0x1000) {
			return ram[addr];
		}
		// Everything else is open bus in Ultimax
		return 0xFF;
	}

	// =========================================================================
	// 8K Cartridge (EXROM=0, GAME=1)
	// =========================================================================
	if (!exrom && game) {
		if (addr >= 0x8000 && addr <= 0x9FFF) {
			// ROML is only mapped when the CPU port keeps LORAM+HIRAM high. If the
			// program banks the cartridge out, $8000-$9FFF reads the RAM underneath.
			if (loram && hiram) {
				// Zaxxon special: bank select on read
				if (cart_state.type == CART_ZAXXON) {
					cart_state.current_bank = (addr >= 0x9000) ? 1 : 0;
					bank_offset = (size_t)cart_state.current_bank * (size_t)CART_BANK_SIZE;
				}

				return cart_rom_l[bank_offset + (size_t)(addr - 0x8000)];
			}
			return ram[addr];
		}
	}

	// =========================================================================
	// 16K Cartridge (EXROM=0, GAME=0)
	// =========================================================================
	if (!exrom && !game) {
		if (addr >= 0x8000 && addr <= 0x9FFF) {
			// ROML needs LORAM+HIRAM; banked out -> RAM underneath. (ROMH below is
			// gated on HIRAM only, matching the 16K cartridge config.)
			if (loram && hiram) {
				return cart_rom_l[bank_offset + (size_t)(addr - 0x8000)];
			}
			return ram[addr];
		}

		if (addr >= 0xA000 && addr <= 0xBFFF) {
			if (hiram) {
				// ---------------------------------------------------------------------
				// OCEAN Type 1 (most <=256KB Ocean carts):
				// In 16K config, ROMH ($A000-$BFFF) mirrors the same 8K bank as ROML.
				// This is required for Ocean Type A behavior; otherwise BIN-style loads
				// have ROMH as 0xFF and carts fail to boot.
				//
				// Requires: cart_state.ocean_16k_mirror set by cart loader when
				//           Ocean Type 1 uses 16K mirror mode (<=256KB style).
				// ---------------------------------------------------------------------
				if (cart_state.type == CART_OCEAN_TYPE_1 && cart_state.ocean_16k_mirror) {
					return cart_rom_l[bank_offset + (size_t)(addr - 0xA000)];
				}

				return cart_rom_h[bank_offset + (size_t)(addr - 0xA000)];
			}
			return ram[addr];
		}
	}

	// =========================================================================
	// Standard C64 Mapping
	// =========================================================================

	// BASIC ROM ($A000-$BFFF)
	if (addr >= 0xA000 && addr <= 0xBFFF) {
		if (loram && hiram) {
			return basic_rom[addr - 0xA000];
		}
		return ram[addr];
	}

	// I/O Area / Char ROM ($D000-$DFFF)
	if (addr >= 0xD000 && addr <= 0xDFFF) {
		if (loram || hiram) {
			if (charen) {
				return read_io(addr);
			}
			else {
				return char_rom[addr - 0xD000];
			}
		}
		return ram[addr];
	}

	// KERNAL ROM ($E000-$FFFF)
	if (addr >= 0xE000) {
		if (hiram) {
			return kernal_rom[addr - 0xE000];
		}
		return ram[addr];
	}

	return ram[addr];
}

void C64Bus::write(uint16_t addr, uint8_t data) {
	// CPU Port ($0000-$0001)
	// Keep both the visible registers and the banking mirrors consistent.
	if (addr == 0x0000) {
		cpu_ddr = data;
		cpu_port_dir = data;
		return;
	}
	if (addr == 0x0001) {
		cpu_port_val = data;
		cpu_port_data = data;
		return;
	}

	uint8_t banking = (uint8_t)((cpu_port_val | (uint8_t)~cpu_ddr) & 0x07);
	bool loram = (banking & 0x01) != 0;
	bool hiram = (banking & 0x02) != 0;
	bool charen = (banking & 0x04) != 0;

	// Ultimax (EXROM=1, GAME=0): I/O at $D000-$DFFF is always mapped (CHAREN
	// irrelevant); RAM exists only at $0000-$0FFF; cartridge ROM and the unmapped
	// holes ignore writes.
	if (exrom && !game) {
		if (addr >= 0xD000 && addr <= 0xDFFF) { write_io(addr, data); return; }
		if (addr < 0x1000) ram[addr] = data;
		return;
	}

	// I/O Area writes
	if (addr >= 0xD000 && addr <= 0xDFFF) {
		if ((loram || hiram) && charen) {
			write_io(addr, data);
			return;
		}
	}

	// RAM is always writable (writes through ROM)
	ram[addr] = data;
}

uint8_t C64Bus::read_io(uint16_t addr) {
	// VIC-II ($D000-$D3FF, mirrored)
	if (addr >= 0xD000 && addr <= 0xD3FF) {
		// A read of $D012 (raster) marks a raster-aware loader trying to dodge
		// bad lines -> the BA-stun suppression below keys off this.
		if ((addr & 0x3F) == 0x12) g_d012_recent = 1000;
		return vic.read(addr & 0x3F);
	}

	// SID ($D400-$D7FF, mirrored)
	if (addr >= 0xD400 && addr <= 0xD7FF) {
		return sid.read(addr & 0x1F);
	}

	// Color RAM ($D800-$DBFF)
	if (addr >= 0xD800 && addr <= 0xDBFF) {
		return color_ram[addr - 0xD800] | 0xF0;
	}

	// CIA1 ($DC00-$DCFF, mirrored)
	if (addr >= 0xDC00 && addr <= 0xDCFF) {
		uint8_t reg = addr & 0x0F;
		if (reg == CIA_6526::PRA || reg == CIA_6526::PRB) {
			// Start with released external inputs: retaining a previous scan's
			// lows would latch keys after release or a change of scan direction.
			cia1.set_port_a_input(0xff);
			cia1.set_port_b_input(0xff);
			uint8_t rows = cia1.get_port_a_output() & joystick2.read();
			uint8_t cols = cia1.get_port_b_output() & joystick1.read();
			keyboard.resolve_pins(rows, cols, cia1.port_b_driven_high(), cia1.port_a_driven_low());
			// Read pin levels, including external lows on pins configured as
			// outputs. A timer output enabled on PB6/PB7 drives its pin last:
			// the keyboard matrix cannot pull it low (VICE read_ciapb order).
			return reg == CIA_6526::PRA ? rows : cia1.apply_pb_timer_outputs(cols);
		}
		return cia1.read(reg);
	}

	// CIA2 ($DD00-$DDFF, mirrored)
	if (addr >= 0xDD00 && addr <= 0xDDFF) {
		return cia2.read(addr & 0x0F);
	}

	// Cartridge I/O ($DE00-$DFFF)
	if (addr >= 0xDE00 && addr <= 0xDFFF) {
		return read_cartridge_io(addr);
	}

	return 0xFF;
}


void C64Bus::write_io(uint16_t addr, uint8_t data) {
	// VIC-II
	if (addr >= 0xD000 && addr <= 0xD3FF) {
		vic.write(addr & 0x3F, data);
		return;
	}

	// SID
	if (addr >= 0xD400 && addr <= 0xD7FF) {
		sid.write(addr & 0x1F, data);
		return;
	}

	// Color RAM
	if (addr >= 0xD800 && addr <= 0xDBFF) {
		color_ram[addr - 0xD800] = data & 0x0F;
		return;
	}

	// CIA1
	if (addr >= 0xDC00 && addr <= 0xDCFF) {
		cia1.write(addr & 0x0F, data);
		return;
	}

	// CIA2
	if (addr >= 0xDD00 && addr <= 0xDDFF) {
		cia2.write(addr & 0x0F, data);
		return;
	}

	// Cartridge I/O ($DE00-$DFFF)
	if (addr >= 0xDE00 && addr <= 0xDFFF) {
		write_cartridge_io(addr, data);
		return;
	}
}


bool C64Bus::execute_cycle() {
	bool frame_complete = vic.execute_cycle();
	cia1.execute_cycle();
	cia2.execute_cycle();
	
	tick_slow_lines();

	// Run SID Physics
	int16_t sample = sid.clock();

	// Audio Oversampling / Downsampling
	audio_accumulator += sample;
	audio_samples_count++;

	sample_cycle_accumulator += 1.0f;
	if (sample_cycle_accumulator >= cycles_per_sample) {
		sample_cycle_accumulator -= cycles_per_sample;

		// Average the accumulated samples
		if (audio_samples_count > 0) {
			int16_t final_sample = (int16_t)(audio_accumulator / audio_samples_count);
			audio_buffer.push_back(final_sample);
		}

		audio_accumulator = 0;
		audio_samples_count = 0;
	}

	return frame_complete;
}

// Advance everything except the CPU by one C64 cycle. This is the body of the
// old execute_cycle() plus the per-cycle drive/IEC tail that used to live in
// execute_frame(). Registered as the CPU's cycle callback (cpu_cycle_thunk) so
// the CPU drives the whole machine one cycle at a time. Returns bus-available:
// false -> a CPU read stalls this cycle (VIC bad line / sprite DMA).
// --- debug: IEC edge ring trace (records serial-line changes during a load) ---
#include <cstdio>
bool g_iec_trace_on = false;
bool g_disable_ba = false;                 // debug: force bus-available (no VIC bad-line CPU stun)
// "Street Rod fix": skip the VIC BA stun while a $D012-polling fastloader runs an LLE
// transfer. Off by default now that BA timing follows VICE; [Drive] RasterLoaderBaHack=1
// in the ini turns it back on.
bool g_raster_loader_ba_hack = false;
void set_raster_loader_ba_hack(bool b) { g_raster_loader_ba_hack = b; }
void set_disable_ba(bool b) { g_disable_ba = b; }
namespace {
	struct IecEdge { uint8_t st; uint16_t c64pc, drvpc; };
	IecEdge s_iec_ring[1024];
	int s_iec_head = 0, s_iec_count = 0;
	uint8_t s_iec_last = 0xFF;
	// drive sector-chain trace: (current track/sector, next-link track/sector) at $064A
	struct ChainPt { uint8_t ct, cs, nt, ns; };
	ChainPt s_chain[400];
	int s_chain_n = 0;
	uint16_t s_dpc_last = 0;
}
void set_iec_trace(bool on) { g_iec_trace_on = on; s_iec_last = 0xFF; s_iec_head = 0; s_iec_count = 0; s_chain_n = 0; s_dpc_last = 0; }
void dump_chain_trace() {
	int n = s_chain_n < 400 ? s_chain_n : 400;
	std::printf("  --- drive sector chain (cur t/s -> next-link t/s), %d entries ---\n", n);
	for (int i = 0; i < n; ++i)
		std::printf("    t%2d s%2d  ->  t%2d s%2d\n", s_chain[i].ct, s_chain[i].cs, s_chain[i].nt, s_chain[i].ns);
}
void dump_iec_trace() {
	int n = s_iec_count < 1024 ? s_iec_count : 1024;
	int start = (s_iec_head - n + 1024) % 1024;
	std::printf("  --- IEC edge trace (last %d changes: ATN CLK DATA  C64pc DRVpc) ---\n", n);
	for (int i = 0; i < n; ++i) {
		IecEdge& e = s_iec_ring[(start + i) % 1024];
		std::printf("    ATN=%d CLK=%d DATA=%d  C64=$%04X DRV=$%04X\n",
			e.st & 1, (e.st >> 1) & 1, (e.st >> 2) & 1, e.c64pc, e.drvpc);
	}
}

bool C64Bus::world_tick() {
	bool fc = vic.execute_cycle();
	cia1.execute_cycle();
	cia2.execute_cycle();
	if (fc) frame_done = true;
	tick_slow_lines();

	int16_t sample = sid.clock();
	audio_accumulator += sample;
	audio_samples_count++;
	sample_cycle_accumulator += 1.0f;
	if (sample_cycle_accumulator >= cycles_per_sample) {
		sample_cycle_accumulator -= cycles_per_sample;
		if (audio_samples_count > 0)
			audio_buffer.push_back((int16_t)(audio_accumulator / audio_samples_count));
		audio_accumulator = 0;
		audio_samples_count = 0;
	}

	if (drive_mode == DRIVE_LLE) {
		// Publish the bus to the CIA2 PA inputs BEFORE this cycle's drive ticks.
		// world_tick() runs ahead of the CPU's memory access in the same cycle,
		// so publishing afterwards let a $DD00 read see a line the drive changed
		// in that very cycle - one cycle too early (VICE runs the drive only up
		// to the current cycle before an I/O read). Timed 2-bit loaders sample
		// a few cycles after each drive write, and their start-of-byte wait loop
		// jitters by up to 6 cycles, so that one cycle broke them: Ski or Die's
		// game loader read the next dibit and failed with "INSERT SIDE 1".
		// The C64's own write still reaches the drive on the next drive tick.
		sync_iec_to_cia2();
		// Clock the drive at its true 1.000 MHz against the C64 clock using an
		// exact integer accumulator (every C64 cycle adds 1,000,000; each drive
		// tick costs cpu_freq). Timed fastloader transfers need this ratio.
		drive_clock_accum += 1000000;
		while (drive_clock_accum >= cpu_freq) {
			drive_clock_accum -= cpu_freq;
			drive_lle.tick();
		}
	}

	if (g_iec_trace_on) {
		uint16_t dpc = drive_lle.cpu_pc();
		if (dpc == 0x064A && s_dpc_last != 0x064A && s_chain_n < 400)
			s_chain[s_chain_n++] = { drive_lle.dbg_read(0x18), drive_lle.dbg_read(0x19),
									 drive_lle.dbg_read(0x06), drive_lle.dbg_read(0x07) };
		s_dpc_last = dpc;
		uint8_t st = (uint8_t)((iec.atn_low() ? 1 : 0) | (iec.clk_low() ? 2 : 0) | (iec.data_low() ? 4 : 0));
		if (st != s_iec_last) {
			s_iec_last = st;
			s_iec_ring[s_iec_head] = { st, cpu ? cpu->get_pc() : (uint16_t)0, drive_lle.cpu_pc() };
			s_iec_head = (s_iec_head + 1) % 1024;
			if (s_iec_count < 1024) s_iec_count++;
		}
	}

	// Suppress the VIC bad-line CPU stun ONLY for a raster-synchronized fastloader
	// that is actively dodging bad lines (it polls $D012 -> g_d012_recent > 0)
	// during an LLE transfer (motor on). Such loaders time their serial bit-bang
	// assuming their chosen lines are NOT stunned, and the LLE can't reproduce the
	// stun cycle-exactly, so the stun corrupts them. Loaders that do NOT poll the
	// raster (e.g. the ESI crack of Defender of the Crown) rely on the normal stun
	// timing and are left untouched. Gameplay (motor off) is never affected.
	if (g_d012_recent > 0) g_d012_recent--;
	if (g_disable_ba) return true;
	if (g_raster_loader_ba_hack && drive_mode == DRIVE_LLE && drive_lle.motor_on() && g_d012_recent > 0) return true;
	// The 6510 only honors RDY on read cycles: after BA drops it still completes
	// up to three consecutive writes and halts on the first read. That is why
	// the VIC waits three cycles before taking AEC.
	if (cpu && cpu->cycle_is_write) return true;
	return !vic.is_ba_low();     // false -> CPU read stalls this cycle
}

void C64Bus::execute_frame() {
	audio_buffer.clear();

	// --- Legacy bunched model (OPT-OUT: ini [CPU] CycleAccurate=0) ----------
	// Advance the world one master cycle at a time and debt-step the CPU when the
	// bus is available. A whole instruction executes at once, so its register
	// writes reach the VIC up to 6 cycles early. Kept as a fallback.
	if (!cpu_cycle_accurate) {
		int cycles_done = 0;
		while (cycles_done < cycles_per_frame) {
			// Street Rod fix: a raster-synchronized fastloader (it polls $D012 ->
			// g_d012_recent) times its serial bit-bang assuming its chosen lines are
			// NOT bad-line-stunned; the LLE drive can't reproduce the stun timing
			// cycle-exactly, so the stun corrupts the transfer. Skip the stun for such
			// loaders during an active LLE transfer (motor on). Stun-reliant loaders
			// (no $D012 poll, e.g. Defender of the Crown) and gameplay (motor off) are
			// left exactly as before.
			const bool skip_stun = (g_raster_loader_ba_hack && drive_mode == DRIVE_LLE && drive_lle.motor_on() && g_d012_recent > 0);
			if (g_d012_recent > 0) g_d012_recent--;

			// 1541 HLE trap: simulate KERNAL overhead and skip the instruction.
			if (drive_mode == DRIVE_HLE && cpu && disk.check_traps()) {
				cycles_done += 30;
				continue;
			}

			execute_cycle();                 // VIC + CIA + SID + audio (no drive)

			// BA as of THIS cycle: the VIC runs first, as in world_tick().
			const bool ba = skip_stun || !vic.is_ba_low();

			if (cpu && ba) {
				if (cpu_debt <= 0) cpu_debt = cpu->step6502();
				cpu_debt--;
			}

			if (drive_mode == DRIVE_LLE) {
				// Clock the drive at its true 1.000 MHz against the C64 clock (PAL
				// 985248 / NTSC 1022727 Hz) with an exact integer accumulator - the
				// same ratio the cycle-accurate path uses. A plain 1:1 tick runs the
				// drive 1.5% slow (PAL) / 2.3% fast (NTSC), enough to corrupt the
				// tail of a timed fastloader byte window.
				drive_clock_accum += 1000000;
				while (drive_clock_accum >= cpu_freq) {
					drive_clock_accum -= cpu_freq;
					drive_lle.tick();        // 1 drive cycle
				}
				sync_iec_to_cia2();          // publish combined bus -> CIA2 PA inputs
			}

			cycles_done++;
		}
		return;
	}

	// --- Raster-exact per-cycle model (DEFAULT) -----------------------------
	// The CPU drives the world: step6502() calls world_tick once per cycle (and
	// spins it during BA stalls). The frame ends when the VIC completes a frame.
	frame_done = false;
	while (!frame_done) {
		if (cpu && drive_mode == DRIVE_HLE && disk.check_traps()) {
			for (int i = 0; i < 30 && !frame_done; ++i) world_tick();
			continue;
		}
		if (cpu) cpu->step6502();
		else     world_tick();   // no CPU attached: still advance video/audio/chips
	}
}

void C64Bus::reset() {
	for (int i = 0; i < 65536; i += 128) {
		for (int j = 0; j < 64; j++) ram[i + j] = 0x00;
		for (int j = 64; j < 128; j++) ram[i + j] = 0xFF;
	}

	// Reset state of the 6510 port: direction register and output latch are
	// both cleared (VICE c64pla reset: pport.dir = pport.data = 0), which is
	// also what the CPU core holds after reset6502(). All lines are inputs, the
	// pull-ups give LORAM=HIRAM=CHAREN=1, so the KERNAL is mapped in. This is
	// why the KERNAL writes $01 before $00: writing the DDR first would drive
	// the still-zero latch onto the banking lines.
	cpu_ddr = 0x00;
	cpu_port_val = 0x00;
	cpu_port_dir = cpu_ddr;
	cpu_port_data = cpu_port_val;

	vic.reset();
	cia1.reset();
	cia2.reset();
	sid.reset();
	keyboard.reset();
	joystick1.reset();
	joystick2.reset();

	cpu_debt = 0;                 // don't carry CPU cycle-debt across a reset
	drive_clock_accum = 0;
	tod_clock_accum = 0;
	restore_cycles = 0;
	cia2_nmi = false;
	update_cpu_nmi();             // release /NMI: a reset ends a RESTORE pulse
	vic.set_vic_bank(0);         // CIA2 PA isn't written until the KERNAL runs; default bank 0

	if (cpu) {
		cpu->reset6502();
		cpu_port_float = (uint8_t)(cpu_port_val & cpu_ddr & 0xC8);
		update_cpu_port_pins();   // a reset leaves PLAY down: the key is mechanical
	}

	// EasyFlash: a C64 reset returns the control register to its boot state, so the
	// cart re-boots in Ultimax from bank 0 ROMH (the cart's code reprograms $DE02).
	if (cart_state.type == CART_EASYFLASH) {
		cart_state.easyflash_control = 0;
		cart_state.easyflash_bank = 0;
		cart_state.current_bank = 0;
		exrom = 1; game = 0;
		cart_state.cart_disabled = false;
	}

	iec.reset();
	// Releasing the lines is not serial traffic: do not let it start auto-warp.
	iec_last_state = 0;
	iec_quiet_cycles = 0x7FFFFFFF;
	// This resets the C64 alone; the drive keeps its RAM, CPU and head (used when a
	// cartridge is inserted or the video standard changes). On real hardware the C64's
	// RESET line also reaches the 1541 through IEC pin 6, so the Reset button calls
	// C64System::hard_reset(), which reboots the drive too (mounted disk kept).

	LOG_INFO("C64 System Reset (1541 left running)");
}

bool C64Bus::load_prg(const std::string& path, bool autorun)
{
	std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
	if (!file.is_open())
		return false;

	// Read load address (first 2 bytes, little-endian)
	uint8_t lo = 0, hi = 0;
	file.read(reinterpret_cast<char*>(&lo), 1);
	file.read(reinterpret_cast<char*>(&hi), 1);
	uint16_t load_addr = (uint16_t)lo | ((uint16_t)hi << 8);

	// Load file data into RAM starting at load_addr
	uint16_t addr = load_addr;
	while (file.good() && addr < 0x10000) {
		uint8_t byte = 0;
		file.read(reinterpret_cast<char*>(&byte), 1);
		if (file.gcount() == 0)
			break;
		ram[addr++] = byte;
	}

	// ---------------------------------------------------------
	// BASIC pointer fixup for PRGs loaded at $0801
	// ---------------------------------------------------------
	// This makes RUN/LIST/SYS stubs behave and avoids immediate corruption.
	// ZP pointers:
	//   TXTTAB  = $2B/$2C (start of BASIC text)
	//   VARTAB  = $2D/$2E (start of variables)
	//   ARYTAB  = $2F/$30 (start of arrays)
	//   STREND  = $31/$32 (end of arrays / start of strings)
	//   FRETOP  = $33/$34 (string space top)
	//   MEMSIZ  = $37/$38 (top of BASIC RAM)
	if (load_addr == 0x0801) {
		const uint8_t end_lo = (uint8_t)(addr & 0xFF);
		const uint8_t end_hi = (uint8_t)((addr >> 8) & 0xFF);

		// Required leading zero before BASIC start
		ram[0x0800] = 0x00;

		// BASIC text starts at $0801
		ram[0x2B] = 0x01;
		ram[0x2C] = 0x08;

		// Variables/arrays/strings start right after program text
		ram[0x2D] = end_lo; ram[0x2E] = end_hi; // VARTAB
		ram[0x2F] = end_lo; ram[0x30] = end_hi; // ARYTAB
		ram[0x31] = end_lo; ram[0x32] = end_hi; // STREND

		// Default top of BASIC RAM on a stock C64 is $A000.
		// Keep FRETOP and MEMSIZ consistent.
		const uint16_t memsiz = 0xA000;
		ram[0x37] = (uint8_t)(memsiz & 0xFF);
		ram[0x38] = (uint8_t)((memsiz >> 8) & 0xFF);
		ram[0x33] = ram[0x37];
		ram[0x34] = ram[0x38];
	}

	// ---------------------------------------------------------
	// Keyboard buffer injection for autorun
	// ---------------------------------------------------------
	// Key buffer: $0277.. (max 10 chars), count at $00C6.
	// If BASIC stub loaded at $0801: inject RUN<CR>.
	// Otherwise: inject SYS <load_addr><CR>.
	if (autorun) {
		auto push_key = [&](uint8_t petscii) {
			uint8_t& n = ram[0x00C6];
			if (n >= 10)
				return;
			ram[0x0277 + n] = petscii;
			n = (uint8_t)(n + 1);
			};

		// Clear any previous pending keys
		ram[0x00C6] = 0;

		if (load_addr == 0x0801) {
			// "RUN" + RETURN
			push_key((uint8_t)'R');
			push_key((uint8_t)'U');
			push_key((uint8_t)'N');
			push_key((uint8_t)13);
		}
		else {
			// "SYS " + decimal address + RETURN
			// (This avoids writing a BASIC stub into RAM.)
			push_key((uint8_t)'S');
			push_key((uint8_t)'Y');
			push_key((uint8_t)'S');
			push_key((uint8_t)' ');

			// Convert load_addr to decimal string
			char buf[8];
			int v = (int)load_addr;
			int pos = 0;

			// Build decimal in reverse
			char tmp[8];
			int tpos = 0;
			if (v == 0) {
				tmp[tpos++] = '0';
			}
			else {
				while (v > 0 && tpos < 7) {
					tmp[tpos++] = (char)('0' + (v % 10));
					v /= 10;
				}
			}

			// Reverse into buf
			while (tpos > 0 && pos < 7) {
				buf[pos++] = tmp[--tpos];
			}
			buf[pos] = 0;

			for (int i = 0; i < pos; ++i) {
				push_key((uint8_t)buf[i]);
			}
			push_key((uint8_t)13);
		}
	}

	LOG_INFO("Loaded PRG: %s (Addr: $%04X, Size: %d)",
		path.c_str(), load_addr, (int)(addr - load_addr));

	return true;
}

// =============================================================================
// load_cartridge - Main entry point (detects format by extension)
// =============================================================================
bool C64Bus::load_cartridge(const std::string& path) {
	std::string ext;
	size_t dot = path.rfind('.');
	if (dot != std::string::npos) {
		ext = path.substr(dot);
		for (auto& c : ext) c = (char)tolower((unsigned char)c);
	}

	if (ext == ".crt") {
		return load_cartridge_crt(path);
	}
	else if (ext == ".bin" || ext == ".rom") {
		return load_cartridge_bin(path);
	}

	// Try CRT first, then BIN
	if (load_cartridge_crt(path)) return true;
	return load_cartridge_bin(path);
}

// =============================================================================
// load_cartridge_crt - Load .CRT format cartridge
// =============================================================================

bool C64Bus::load_cartridge_crt(const std::string& path) {
	std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
	if (!file.is_open()) {
		LOG_ERROR("Failed to open cartridge: %s", path.c_str());
		return false;
	}

	CrtHeader header;
	file.read(reinterpret_cast<char*>(&header), sizeof(CrtHeader));

	if (strncmp(header.signature, "C64 CARTRIDGE", 13) != 0) {
		LOG_ERROR("Invalid CRT signature: %s", path.c_str());
		return false;
	}

	uint32_t header_len = CART_SWAP32(header.header_len);
	uint16_t hw_type = CART_SWAP16(header.hardware_type);

	LOG_INFO("CRT: %s", header.name);
	LOG_INFO("  Type: %d (%s)", hw_type, get_cart_type_name((CartridgeType)hw_type));
	LOG_INFO("  EXROM=%d GAME=%d", header.exrom, header.game);

	// Initialize
	eject_cartridge();
	cart_state.type = (CartridgeType)hw_type;
	cart_state.reset();
	exrom = header.exrom;
	game = header.game;

	// Skip extended header
	if (header_len > sizeof(CrtHeader)) {
		file.seekg(header_len, std::ios::beg);
	}

	// Clear ROM
	std::memset(cart_rom_l, 0xFF, sizeof(cart_rom_l));
	std::memset(cart_rom_h, 0xFF, sizeof(cart_rom_h));

	// Read CHIP packets
	uint8_t max_bank = 0;
	while (file.peek() != EOF) {
		CrtChipHeader chip;
		file.read(reinterpret_cast<char*>(&chip), sizeof(CrtChipHeader));
		if (file.gcount() < (std::streamsize)sizeof(CrtChipHeader)) break;
		if (strncmp(chip.signature, "CHIP", 4) != 0) break;

		uint32_t packet_len = CART_SWAP32(chip.packet_len);
		uint16_t bank = CART_SWAP16(chip.bank);
		uint16_t load_addr = CART_SWAP16(chip.load_addr);
		uint16_t size = CART_SWAP16(chip.size);

		// Guard against a malformed packet_len underflowing the subtraction.
		if (packet_len < sizeof(CrtChipHeader)) {
			LOG_ERROR("CRT: bad packet_len %u (< header)", packet_len);
			break;
		}
		size_t data_size = packet_len - sizeof(CrtChipHeader);
		if (data_size > size) data_size = size;

		LOG_DEBUG("  CHIP: bank=%d addr=$%04X size=%d", bank, load_addr, size);

		if (bank > max_bank) max_bank = bank;
		if (bank >= CART_MAX_BANKS) {
			file.seekg(data_size, std::ios::cur);
			continue;
		}

		size_t offset = bank * CART_BANK_SIZE;

		// === THIS IS THE FIX ===
		// Handle 16KB chips at $8000 that span both ROML and ROMH
		if (load_addr == 0x8000 || load_addr == 0x0000) {
			// Read ROML (first 8KB)
			size_t roml_size = (data_size < CART_BANK_SIZE) ? data_size : CART_BANK_SIZE;
			file.read(reinterpret_cast<char*>(&cart_rom_l[offset]), roml_size);

			// If this is a 16KB chip, the second 8KB goes to ROMH
			if (data_size > CART_BANK_SIZE) {
				size_t romh_size = data_size - CART_BANK_SIZE;
				if (romh_size > CART_BANK_SIZE) romh_size = CART_BANK_SIZE;
				file.read(reinterpret_cast<char*>(&cart_rom_h[offset]), romh_size);

				// Skip any remaining data beyond 16KB
				if (data_size > 2 * CART_BANK_SIZE) {
					file.seekg(data_size - 2 * CART_BANK_SIZE, std::ios::cur);
				}
			}
		}
		else if (load_addr == 0xA000 || load_addr == 0xE000) {
			size_t read_size = (data_size < CART_BANK_SIZE) ? data_size : CART_BANK_SIZE;
			file.read(reinterpret_cast<char*>(&cart_rom_h[offset]), read_size);

			// Skip any extra data
			if (data_size > CART_BANK_SIZE) {
				file.seekg(data_size - CART_BANK_SIZE, std::ios::cur);
			}
		}
		else {
			// Unknown load address - skip all data
			file.seekg(data_size, std::ios::cur);
		}
	}

	cart_state.num_banks = max_bank + 1;
	LOG_INFO("  Banks: %d", cart_state.num_banks);

	// Type-specific init
	switch (cart_state.type) {
	case CART_NORMAL:
		// Use EXROM/GAME from header (already set)
		cart_state.current_bank = 0;
		break;

	case CART_EASYFLASH:
		cart_state.easyflash_control = 0;
		cart_state.easyflash_bank = 0;
		cart_state.current_bank = 0;
		std::memset(cart_state.easyflash_ram, 0xFF, 256);
		// Boot in Ultimax: the reset vector at $FFFC comes from cart bank 0 ROMH
		// ($E000-$FFFF). The cart's own boot code reprograms $DE02 immediately
		// (handled spec-correctly by ApplyEasyFlashConfig).
		exrom = 1;
		game = 0;
		cart_state.cart_disabled = false;
		break;

	case CART_OCEAN_TYPE_1:
	{
		cart_state.current_bank = 0;

		// VICE behavior:
		// - <= 256KB: 16K game config, mirror ROML into ROMH
		// - 512KB:    8K game config
		//
		// num_banks is 8KB banks.
		// 256KB => 32 banks, 512KB => 64 banks.
		if (cart_state.num_banks >= 64) {
			// Type B (512KB)
			cart_state.ocean_16k_mirror = false;
			exrom = 0;
			game = 1; // 8K
			LOG_INFO("OCEAN: using 8K config (512KB style), banks=%u", cart_state.num_banks);
		}
		else {
			// Type A (<= 256KB) - 16K with mirroring
			cart_state.ocean_16k_mirror = true;
			exrom = 0;
			game = 0; // 16K
			LOG_INFO("OCEAN: using 16K mirror config (<=256KB style), banks=%u", cart_state.num_banks);
		}
	}
	break;

	case CART_C64_GAME_SYSTEM:
	case CART_DINAMIC:
	case CART_MAGIC_DESK:
		exrom = 0;
		game = 1;
		cart_state.current_bank = 0;
		break;

	case CART_ZAXXON:
	case CART_SIMONS_BASIC:
		exrom = 0;
		game = 0;
		break;

	case CART_EPYX_FASTLOAD:
		exrom = 0;
		game = 1;
		break;

	default:
		break;
	}

	LOG_INFO("Cartridge loaded: %s", path.c_str());
	LOG_INFO("  Final EXROM=%d GAME=%d", exrom, game);
	return true;
}

// =============================================================================
// load_cartridge_bin - Load raw .BIN/.ROM cartridge
// =============================================================================
bool C64Bus::load_cartridge_bin(const std::string& path, CartridgeType type) {
	std::ifstream file(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
	if (!file.is_open()) {
		LOG_ERROR("Failed to open: %s", path.c_str());
		return false;
	}

	size_t file_size = (size_t)file.tellg();
	file.seekg(0, std::ios::beg);

	LOG_INFO("BIN cartridge: %s (%zu bytes)", path.c_str(), file_size);

	if (type == CART_NORMAL && file_size > 16384) {
		type = detect_bin_type(file_size);
	}
	LOG_INFO("  Type: %s", get_cart_type_name(type));

	eject_cartridge();
	cart_state.type = type;
	cart_state.reset();

	std::memset(cart_rom_l, 0xFF, sizeof(cart_rom_l));
	std::memset(cart_rom_h, 0xFF, sizeof(cart_rom_h));

	switch (type) {
	case CART_NORMAL:
		if (file_size <= 8192) {
			file.read(reinterpret_cast<char*>(cart_rom_l), file_size);
			exrom = 0;
			game = 1;
		}
		else if (file_size <= 16384) {
			file.read(reinterpret_cast<char*>(cart_rom_l), 8192);
			file.read(reinterpret_cast<char*>(cart_rom_h), file_size - 8192);
			exrom = 0;
			game = 0;
		}
		else {
			LOG_ERROR("BIN too large for normal cart");
			return false;
		}
		cart_state.num_banks = 1;
		break;

	case CART_OCEAN_TYPE_1:
	{
		size_t num_banks = (file_size + CART_BANK_SIZE - 1) / CART_BANK_SIZE;
		if (num_banks > CART_MAX_BANKS) num_banks = CART_MAX_BANKS;

		for (size_t b = 0; b < num_banks; b++) {
			size_t to_read = CART_BANK_SIZE;
			if (b * CART_BANK_SIZE + to_read > file_size) {
				to_read = file_size - b * CART_BANK_SIZE;
			}
			file.read(reinterpret_cast<char*>(&cart_rom_l[b * CART_BANK_SIZE]), to_read);
		}

		cart_state.num_banks = (uint8_t)num_banks;
		cart_state.current_bank = 0;

		if (cart_state.num_banks >= 64) {
			cart_state.ocean_16k_mirror = false;
			exrom = 0; game = 1; // 8K
			LOG_INFO("OCEAN(BIN): using 8K config (512KB style), banks=%u", cart_state.num_banks);
		}
		else {
			cart_state.ocean_16k_mirror = true;
			exrom = 0; game = 0; // 16K mirror
			LOG_INFO("OCEAN(BIN): using 16K mirror config (<=256KB style), banks=%u", cart_state.num_banks);
		}
	}
	break;
	case CART_C64_GAME_SYSTEM:
	case CART_MAGIC_DESK:
	case CART_DINAMIC:
	{
		size_t num_banks = (file_size + CART_BANK_SIZE - 1) / CART_BANK_SIZE;
		if (num_banks > CART_MAX_BANKS) num_banks = CART_MAX_BANKS;

		for (size_t b = 0; b < num_banks; b++) {
			size_t to_read = CART_BANK_SIZE;
			if (b * CART_BANK_SIZE + to_read > file_size) {
				to_read = file_size - b * CART_BANK_SIZE;
			}
			file.read(reinterpret_cast<char*>(&cart_rom_l[b * CART_BANK_SIZE]), to_read);
		}

		cart_state.num_banks = (uint8_t)num_banks;
		cart_state.current_bank = 0;
		exrom = 0;
		game = 1;
		LOG_INFO("  Loaded %zu banks", num_banks);
	}
	break;

	case CART_EASYFLASH:
	{
		// EasyFlash BIN: interleaved ROML/ROMH per bank
		size_t num_banks = file_size / (2 * CART_BANK_SIZE);
		if (num_banks > CART_MAX_BANKS) num_banks = CART_MAX_BANKS;

		for (size_t b = 0; b < num_banks; b++) {
			file.read(reinterpret_cast<char*>(&cart_rom_l[b * CART_BANK_SIZE]), CART_BANK_SIZE);
			file.read(reinterpret_cast<char*>(&cart_rom_h[b * CART_BANK_SIZE]), CART_BANK_SIZE);
		}

		cart_state.num_banks = (uint8_t)num_banks;
		cart_state.easyflash_control = 0;
		cart_state.easyflash_bank = 0;
		cart_state.current_bank = 0;
		std::memset(cart_state.easyflash_ram, 0xFF, 256);
		// Boot in Ultimax: reset vector comes from cart bank 0 ROMH.
		exrom = 1;
		game = 0;
		cart_state.cart_disabled = false;
		LOG_INFO("  Loaded %zu EasyFlash banks", num_banks);
	}
	break;

	default:
		LOG_ERROR("Unsupported cart type for BIN");
		return false;
	}

	LOG_INFO("BIN loaded successfully");
	return true;
}

// =============================================================================
// eject_cartridge - Remove cartridge and reset state
// =============================================================================
void C64Bus::eject_cartridge() {
	cart_state.type = CART_NONE;
	cart_state.reset();
	exrom = 1;
	game = 1;
	std::memset(cart_rom_l, 0xFF, sizeof(cart_rom_l));
	std::memset(cart_rom_h, 0xFF, sizeof(cart_rom_h));
	LOG_INFO("Cartridge ejected");
}

// =============================================================================
// read_cartridge_io - Handle reads from $DE00-$DFFF
// =============================================================================
uint8_t C64Bus::read_cartridge_io(uint16_t addr) {
	switch (cart_state.type) {
	case CART_EASYFLASH:
	{
		// IO2 RAM at $DF00-$DFFF
		if (addr >= 0xDF00) {
			return cart_state.easyflash_ram[addr & 0xFF];
		}

		// IO1 regs at $DE00-$DEFF
		// VICE: (addr & 2) selects register
		if ((addr >= 0xDE00) && (addr <= 0xDEFF)) {
			if (addr & 2) return cart_state.easyflash_control; // $DE02/$DE03...
			return cart_state.easyflash_bank;                  // $DE00/$DE01...
		}
	}
	break;

	case CART_ACTION_REPLAY:
	case CART_ACTION_REPLAY4:
	case CART_RETRO_REPLAY:
		// These typically have ROM at $DE00
		if (addr >= 0xDE00 && addr <= 0xDEFF) {
			return cart_rom_l[cart_state.current_bank * CART_BANK_SIZE + (addr & 0xFF)];
		}
		break;

	default:
		break;
	}
	return 0xFF;
}

// =============================================================================
// write_cartridge_io - Handle writes to $DE00-$DFFF
// =============================================================================
void C64Bus::write_cartridge_io(uint16_t addr, uint8_t data) {
	switch (cart_state.type) {

	case CART_EASYFLASH:
	{
		if ((addr >= 0xDE00) && (addr <= 0xDEFF)) {
			if ((addr & 2) == 0) {
				// Bank register
				cart_state.easyflash_bank = data & 0x3F;
				cart_state.current_bank = cart_state.easyflash_bank;

				if (cart_state.current_bank >= cart_state.num_banks) {
					cart_state.current_bank = 0;
				}

				LOG_DEBUG("EASYFLASH: bank=%u (num_banks=%u)", cart_state.current_bank, cart_state.num_banks);
			}
			else {
				// Mode register
				cart_state.easyflash_control = data & 0x87; // keep LED/mode/!exrom/game
				ApplyEasyFlashConfig(this, cart_state.easyflash_control);
			}
			break;
		}

		// IO2 RAM
		if (addr >= 0xDF00) {
			cart_state.easyflash_ram[addr & 0xFF] = data;
			break;
		}
	}
	break;


	case CART_OCEAN_TYPE_1:
		if (addr >= 0xDE00 && addr <= 0xDEFF) {
			// Bank select: bits 0-5
			cart_state.current_bank = data & 0x3F;
			if (cart_state.current_bank >= cart_state.num_banks) {
				cart_state.current_bank = 0;
			}
		}
		break;

	case CART_C64_GAME_SYSTEM:
		if (addr >= 0xDE00 && addr <= 0xDEFF) {
			// Low nibble of address = bank
			cart_state.current_bank = addr & 0x3F;
			if (cart_state.current_bank >= cart_state.num_banks) {
				cart_state.current_bank = 0;
			}
		}
		break;

	case CART_DINAMIC:
		if (addr >= 0xDE00 && addr <= 0xDE0F) {
			cart_state.current_bank = addr & 0x0F;
			if (cart_state.current_bank >= cart_state.num_banks) {
				cart_state.current_bank = 0;
			}
		}
		break;

	case CART_MAGIC_DESK:
		if (addr >= 0xDE00 && addr <= 0xDEFF) {
			if (data & 0x80) {
				// Disable cartridge
				cart_state.cart_disabled = true;
				exrom = 1;
				game = 1;
			}
			else {
				cart_state.current_bank = data & 0x3F;
				if (cart_state.current_bank >= cart_state.num_banks) {
					cart_state.current_bank = 0;
				}
			}
		}
		break;

	case CART_ZAXXON:
		// Zaxxon: Read from $8000-$8FFF selects bank 0
		//         Read from $9000-$9FFF selects bank 1
		// No write handling needed
		break;

	case CART_SIMONS_BASIC:
		if (addr == 0xDE00) {
			// Toggle between 8K and 16K mode
			if (game) {
				game = 0;  // Enable ROMH
			}
			else {
				game = 1;  // Disable ROMH
			}
		}
		break;

	case CART_EPYX_FASTLOAD:
		// Epyx has a timeout mechanism - any access resets it
		// For now, just ensure it stays enabled
		exrom = 0;
		game = 1;
		break;

	default:
		break;
	}
}
// =============================================================================
// CPU Memory Callback Wrappers
// =============================================================================

static uint8_t c64_cpu_read_wrapper(unsigned int addr, struct MemoryReadByte* info) {
	return g_c64_bus ? g_c64_bus->read(static_cast<uint16_t>(addr)) : 0;
}

static void c64_cpu_write_wrapper(unsigned int addr, unsigned char data, struct MemoryWriteByte* info) {
	if (g_c64_bus) {
		g_c64_bus->write(static_cast<uint16_t>(addr), data);
	}
}

static void c64_port_callback(uint8_t data, uint8_t dir) {
	if (g_c64_bus) {
		// Keep all port mirrors in sync. The memory map logic uses cpu_port_val/cpu_ddr.
		g_c64_bus->cpu_port_val = data;
		g_c64_bus->cpu_ddr = dir;
		g_c64_bus->cpu_port_data = data;
		g_c64_bus->cpu_port_dir = dir;
		// Input pins: bits 0-2 are pulled high, bit 4 is the cassette sense
		// (high unless PLAY is down), bit 5 (motor) reads 0, bits 3, 6 and 7 are
		// unconnected: as inputs they keep the level last driven while they were
		// outputs (Lorenz CPUPORT; VICE also models a slow fall-off, not done here).
		g_c64_bus->cpu_port_float = (uint8_t)(((g_c64_bus->cpu_port_float & ~dir) | (data & dir)) & 0xC8);
		g_c64_bus->update_cpu_port_pins();
	}
}
// =============================================================================
// C64 System Implementation
// =============================================================================

C64System::C64System() {
	g_c64_bus = &bus;

	read_handlers[0] = { 0x0000, 0xFFFF, c64_cpu_read_wrapper, nullptr };
	read_handlers[1] = { (unsigned int)-1, (unsigned int)-1, nullptr, nullptr };

	write_handlers[0] = { 0x0000, 0xFFFF, c64_cpu_write_wrapper, nullptr };
	write_handlers[1] = { (unsigned int)-1, (unsigned int)-1, nullptr, nullptr };

	cpu = new cpu_6502(bus.ram, read_handlers, write_handlers, 0xFFFF, 0, CPU_6510);
	cpu->set_6510_port_callback(c64_port_callback);
	bus.cpu = cpu;
	// Register the per-cycle callback (and put the drive CPU in the same mode)
	// according to the default; C64System::set_cpu_cycle_accurate() toggles it.
	set_cpu_cycle_accurate(bus.cpu_cycle_accurate);
}

C64System::~C64System() {
	delete cpu;
	g_c64_bus = nullptr;
}

bool C64System::init(const std::string& rom_path) {
	std::string base_path = rom_path;
	if (!base_path.empty() && base_path.back() != '/' && base_path.back() != '\\') {
		base_path += "/";
	}

	if (!bus.load_roms(base_path + basic_path,
		base_path + kernal_path,
		base_path + chargen_path)) {
		LOG_ERROR("Failed to load C64 ROMs");
		return false;
	}

	// Low-level 1541: load the drive DOS ROM. Fall back to HLE if absent.
	if (!bus.drive_lle.load_rom(base_path + dos1541_path)) {
		LOG_ERROR("dos1541 ROM not found at %s - falling back to HLE drive", (base_path + dos1541_path).c_str());
		bus.drive_mode = C64Bus::DRIVE_HLE;
	} else {
		bus.drive_lle.set_iec(&bus.iec);
		bus.drive_lle.reset();
		bus.drive_mode = C64Bus::DRIVE_LLE;
		LOG_INFO("1541 DOS ROM loaded - low-level drive active");
	}

	// Ensure audio buffering matches the current video standard.
	const int fps = bus.is_pal ? 50 : 60;
	bus.init_audio(bus.audio_sample_rate, fps);

	

	// --- VIRTUAL DRIVE SETUP ---
	// Set virtual drive to current directory.
	// This allows the HLE drive to scan local files if no D64 is mounted.
    // We create vdrive directory if it doesn't exist
	const std::string vdrive_path = "vdrive";
	if (!fs::exists(vdrive_path)) {
		try {
			fs::create_directories(vdrive_path);
			LOG_INFO("Created virtual drive directory: %s", vdrive_path.c_str());
		}
		catch (const fs::filesystem_error& e) {
			LOG_ERROR("Failed to create vdrive directory: %s", e.what());
			// Fall back to current directory if creation fails
			bus.disk.set_virtual_directory(".");
			bus.reset();
			return true;
		}
	}

	// Set virtual drive to vdrive subdirectory
	bus.disk.set_virtual_directory(vdrive_path);
	
	bus.reset();
	return true;
}

void C64System::set_video_standard(bool pal) {
	bus.set_video_standard(pal);

	// Re-init audio buffering to match fps.
	const int fps = pal ? 50 : 60;
	bus.init_audio(bus.audio_sample_rate, fps);

	// Avoid mid-frame weirdness when switching standards.
	reset();
}

void C64System::reset() {
	bus.reset();
}

void C64System::hard_reset() {
	bus.drive_lle.reset();   // power-cycle the 1541 (the mounted disk image is kept)
	bus.reset();             // then reset the C64
}

void C64System::run_frame() {
	bus.execute_frame();
}

void C64System::set_cpu_cycle_accurate(bool on) {
	bus.cpu_cycle_accurate = on;
	if (on) cpu->set_cycle_callback(&C64Bus::cpu_cycle_thunk, &bus);
	else    cpu->set_cycle_callback(nullptr, nullptr);
	// The drive CPU must follow the same mode: pure-timed fastloaders need the
	// drive-side $1800 bit-bang to land on its exact cycle too, not at the
	// instruction boundaries of the amortized model.
	bus.drive_lle.set_cycle_accurate(on);
	bus.cpu_debt = 0;            // don't carry CPU debt / drive phase across a switch
	bus.drive_clock_accum = 0;
	bus.frame_done = false;
}

void C64System::key_down(C64Keyboard::KeyCode key) {
	bus.keyboard.key_down(key);
}

void C64System::key_up(C64Keyboard::KeyCode key) {
	bus.keyboard.key_up(key);
}

void C64System::set_joystick_button(int port, C64Joystick::Button btn, bool pressed) {
	if (port == 1) bus.joystick1.set_button(btn, pressed);
	else if (port == 2) bus.joystick2.set_button(btn, pressed);
}

bool C64System::init_joystick() {
	LOG_INFO("Initializing game controller support...");
	padin::device_change(); // look at every slot at once
	int found = 0;
	for (int slot = 0; slot < padin::slots; ++slot) {
		padin::State state;
		if (!padin::read(slot, &state)) continue;
		++found;
		LOG_INFO("Game controller in slot %d: %s", slot + 1, padin::name(slot));
	}
	LOG_INFO("%d game controller(s) connected (others are picked up when plugged in)", found);
	return true;
}

void C64System::shutdown_joystick() {
	LOG_INFO("Shutting down game controller support...");
	padin::shutdown();
}

void C64System::update_joystick(int first_port) {
	const int ports[2] = { first_port == 1 ? 1 : 2, first_port == 1 ? 2 : 1 };
	int used = 0;
	// Every slot is read each frame (the backends count on it); the first two connected
	// pads, lowest slot first, drive the two ports.
	for (int slot = 0; slot < padin::slots; ++slot) {
		padin::State state;
		if (!padin::read(slot, &state) || used >= 2) continue;
		const JoyBits joy = pad_to_joystick(state);
		const int port = ports[used++];
		set_joystick_button(port, C64Joystick::JOY_UP, joy.up);
		set_joystick_button(port, C64Joystick::JOY_DOWN, joy.down);
		set_joystick_button(port, C64Joystick::JOY_LEFT, joy.left);
		set_joystick_button(port, C64Joystick::JOY_RIGHT, joy.right);
		set_joystick_button(port, C64Joystick::JOY_FIRE, joy.fire);
	}
}

bool C64System::load_prg(const std::string& path, bool autorun) {
	const bool ok = bus.load_prg(path, autorun);
	LOG_INFO("Load program%s: %s (%s)", autorun ? " (autorun)" : "", path.c_str(), ok ? "ok" : "FAILED");
	return ok;
}

bool C64System::load_cartridge(const std::string& path) {
	const bool ok = bus.load_cartridge(path);
	LOG_INFO("Load cartridge: %s (%s)", path.c_str(), ok ? "ok" : "FAILED");
	return ok;
}

void C64System::eject_cartridge() {
	bus.exrom = 1;
	bus.game = 1;
	reset();
}

bool C64System::mount_d64(const std::string& path) {
	const bool lle = bus.drive_mode == C64Bus::DRIVE_LLE;
	// Active drive is the low-level 1541: route the image into its GCR head model.
	const bool ok = lle ? bus.drive_lle.mount_d64(path) : bus.disk.mount_d64(path);
	LOG_INFO("Mount disk (%s drive): %s (%s)", lle ? "LLE" : "HLE", path.c_str(), ok ? "ok" : "FAILED");
	return ok;
}

void C64System::set_drive_folder(const std::string& path) {
	bus.disk.set_virtual_directory(path);
	LOG_INFO("Virtual Drive folder changed to: %s", path.c_str());
}
