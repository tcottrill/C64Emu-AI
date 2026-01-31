// =============================================================================
// commodore64.cpp - Commodore 64 System Emulation Implementation
// This is the core system files.
// Copyright (C) 2025 - Released under The Unlicense
// =============================================================================

#include "commodore64.h"
#include "joystick.h"
#include "sys_log.h"
#include <cstring>
#include <fstream>
#include <iostream>
#include <algorithm> // for std::clamp
#include <cmath>     // for filter math
#include <algorithm>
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

// EasyFlash memory config table from VICE.
// Index bits:
//   bit3 = jumper
//   bit2 = mode
//   bit1 = !exrom
//   bit0 = game
//
// Returned cfg is a small enum used by ApplyEasyFlashConfig().
static const uint8_t g_easyflash_memconfig[16] = {
	3, 3, 3, 3,
	2, 2, 0, 2,
	3, 3, 3, 1,
	3, 3, 0, 3
};


static void ApplyEasyFlashConfig(C64Bus* bus, uint8_t reg02)
{
	const uint8_t idx = (bus->cart_state.easyflash_jumper ? 8 : 0) | (reg02 & 0x07);
	const uint8_t cfg = g_easyflash_memconfig[idx];

	// IMPORTANT:
	// This mapping must match the cfg values produced by the VICE table above.
	//
	// cfg meanings (matching VICE EasyFlash behavior):
	//   0 = Ultimax  (EXROM=1 GAME=0)
	//   1 = 8K       (EXROM=0 GAME=1)
	//   2 = 16K      (EXROM=0 GAME=0)
	//   3 = Off      (EXROM=1 GAME=1)
	switch (cfg) {
	default:
	case 2: bus->exrom = 0; bus->game = 0; break; // 16K
	case 1: bus->exrom = 0; bus->game = 1; break; // 8K
	case 0: bus->exrom = 1; bus->game = 0; break; // Ultimax
	case 3: bus->exrom = 1; bus->game = 1; break; // Off
	}

	bus->cart_state.cart_disabled = (cfg == 3);

	LOG_DEBUG("EASYFLASH: reg02=$%02X idx=%u cfg=%u -> EXROM=%u GAME=%u disabled=%d",
		reg02, idx, cfg, bus->exrom, bus->game, bus->cart_state.cart_disabled ? 1 : 0);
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
		};

	// CIA2 NMI -> CPU NMI
	cia2.irq_callback = [this](bool active) {
		// NMI is edge-triggered (High-to-Low on hardware,
		// usually modelled as active-edge in emulators).
		// If your CIA sends 'true' for active (low voltage),
		// we trigger on the transition to active.

		if (active && !cia2_nmi) {
			// Rising edge of the interrupt signal
			if (cpu) cpu->nmi6502();

			// LOG_DEBUG("[BUS] CIA2 NMI Triggered");
		}
		cia2_nmi = active;
		};

	// VIC IRQ -> CPU IRQ
	vic.irq_callback = [this](bool active) {
		vic_irq = active;
		update_cpu_irq();
		};
}

void C64Bus::update_cpu_irq() {
	if (cpu) {
		if (vic_irq || cia1_irq) {
			cpu->irq6502(IRQ_HOLD);
		}
		else {
			cpu->m6502clearpendingint();
		}
	}
}

bool C64Bus::load_rom(const std::string& path, uint8_t* dest, size_t size) {
	std::ifstream file(path, std::ios::binary);
	if (!file.is_open()) {
		LOG_ERROR("Failed to load ROM: %s", path.c_str());
		return false;
	}
	file.read(reinterpret_cast<char*>(dest), size);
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

uint8_t C64Bus::read(uint16_t addr) {
	// 6510 On-Chip Ports
	if (addr == 0x0000) return cpu_ddr;
	if (addr == 0x0001) {
		return (uint8_t)((cpu_port_val & cpu_ddr) | (0xFF & ~cpu_ddr));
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

			// Zaxxon special: bank select on read
			if (cart_state.type == CART_ZAXXON) {
				cart_state.current_bank = (addr >= 0x9000) ? 1 : 0;
				bank_offset = (size_t)cart_state.current_bank * (size_t)CART_BANK_SIZE;
			}

			return cart_rom_l[bank_offset + (size_t)(addr - 0x8000)];
		}
	}

	// =========================================================================
	// 16K Cartridge (EXROM=0, GAME=0)
	// =========================================================================
	if (!exrom && !game) {
		if (addr >= 0x8000 && addr <= 0x9FFF) {
			return cart_rom_l[bank_offset + (size_t)(addr - 0x8000)];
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
		if (reg == CIA_6526::PRB) {
			uint8_t row_select = cia1.get_port_a_output();
			uint8_t kb_cols = keyboard.scan(row_select);
			uint8_t joy1 = joystick1.read();
			return kb_cols & joy1;
		}
		if (reg == CIA_6526::PRA) {
			uint8_t joy2 = joystick2.read();
			return cia1.read(reg) & joy2;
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
	
	// TOD clocks are driven by video sync (50Hz PAL / 60Hz NTSC)
	if (frame_complete) {
		cia1.tod_tick();
		cia2.tod_tick();
	}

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

// In commodore64.cpp :: C64Bus::execute_frame()

void C64Bus::execute_frame() {
	audio_buffer.clear();
	int cycles_done = 0;

	while (cycles_done < cycles_per_frame) {
		bool ba = !vic.is_ba_low();

		// --- 1541 HLE Trap Check ---
		// If handled (returns true), we simulate RTS and skip the instruction.
		if (cpu && disk.check_traps()) {
			// Add a small cycle penalty to simulate KERNAL overhead
			cycles_done += 30;
			continue;
		}

		// Execute system chips
		execute_cycle();

		if (cpu && ba) {
			// Check for Tight Loop Hangs
		   /*
		   uint16_t pc = cpu->get_pc();
		   if (pc == last_pc) {
			   same_pc_count++;
			   if (same_pc_count > 2000) {
					// Game is likely stuck waiting for a register change
					uint8_t opcode = read(pc);
					LOG_ERROR("[CPU] HANG DETECTED at $%04X (Opcode $%02X)", pc, opcode);

					// Dump suspicious IO registers
					LOG_ERROR("[CPU] SID OSC3: $%02X, CIA2 ICR: $%02X",
					   sid.read(0x1B), cia2.read(0x0D));

					same_pc_count = 0; // Reset to avoid log spam
			   }
		   } else {
			   last_pc = pc;
			   same_pc_count = 0;
		   }
		   */

		   // ... cpu step ...
			static int cpu_debt = 0;
			if (cpu_debt <= 0) {
				cpu_debt = cpu->step6502();
			}
			cpu_debt--;
		}

		cycles_done++;
	}
}

void C64Bus::reset() {
	for (int i = 0; i < 65536; i += 128) {
		for (int j = 0; j < 64; j++) ram[i + j] = 0x00;
		for (int j = 64; j < 128; j++) ram[i + j] = 0xFF;
	}

	// Power-on defaults for the 6510 port.
	// DDR=$2F, PORT=$37 yields LORAM=1, HIRAM=1, CHAREN=1.
	cpu_ddr = 0x2F;
	cpu_port_val = 0x37;
	cpu_port_dir = cpu_ddr;
	cpu_port_data = cpu_port_val;

	vic.reset();
	cia1.reset();
	cia2.reset();
	sid.reset();
	keyboard.reset();
	joystick1.reset();
	joystick2.reset();

	if (cpu) cpu->reset6502();

	LOG_INFO("C64 System Reset");
}

bool C64Bus::load_prg(const std::string& path, bool autorun)
{
	std::ifstream file(path, std::ios::binary);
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
	std::ifstream file(path, std::ios::binary);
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
		if (cart_state.easyflash_jumper) {
			exrom = 1;
			game = 0;  // Ultimax mode for boot
		}
		cart_state.easyflash_control = 0;
		cart_state.easyflash_bank = 0;
		std::memset(cart_state.easyflash_ram, 0xFF, 256);
		// Force a known boot mapping so vectors come from cart.
		// (Game code will quickly program DE02 anyway.)
		cart_state.easyflash_control = 0x06;
		ApplyEasyFlashConfig(this, cart_state.easyflash_control);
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
	std::ifstream file(path, std::ios::binary | std::ios::ate);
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
		std::memset(cart_state.easyflash_ram, 0xFF, 256);
		ApplyEasyFlashConfig(this, cart_state.easyflash_control);

		if (cart_state.easyflash_jumper) {
			exrom = 1;
			game = 0;
		}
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

void C64System::run_frame() {
	bus.execute_frame();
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
	LOG_INFO("Initializing joystick support...");
	if (install_joystick() != 0) {
		LOG_ERROR("Failed to initialize joystick");
		return false;
	}
	LOG_INFO("Joystick support initialized successfully");
	return true;
}

void C64System::shutdown_joystick() {
	LOG_INFO("Shutting down joystick support...");
	remove_joystick();
}

void C64System::update_joystick() {
	// Poll the joystick system
	poll_joystick();

	// Map joystick 0 (first XInput controller) to C64 joystick port 2
	// Use left analog stick for directions (d1=negative, d2=positive)
	if (num_joysticks > 0) {
		// Left stick Y-axis: d1=up (negative), d2=down (positive)
		bus.joystick2.set_button(C64Joystick::JOY_UP, joy_up);
		bus.joystick2.set_button(C64Joystick::JOY_DOWN, joy_down);

		// Left stick X-axis: d1=left (negative), d2=right (positive)
		bus.joystick2.set_button(C64Joystick::JOY_LEFT, joy_left);
		bus.joystick2.set_button(C64Joystick::JOY_RIGHT, joy_right);

		// A button for fire
		bus.joystick2.set_button(C64Joystick::JOY_FIRE, joy_b1);
	}
}

bool C64System::load_prg(const std::string& path, bool autorun) {
	return bus.load_prg(path, autorun);
}

bool C64System::load_cartridge(const std::string& path) {
	return bus.load_cartridge(path);
}

void C64System::eject_cartridge() {
	bus.exrom = 1;
	bus.game = 1;
	reset();
}

bool C64System::mount_d64(const std::string& path) {
	return bus.disk.mount_d64(path);
}

void C64System::set_drive_folder(const std::string& path) {
	bus.disk.set_virtual_directory(path);
	LOG_INFO("Virtual Drive folder changed to: %s", path.c_str());
}