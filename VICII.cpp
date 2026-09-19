
#include "VICII.h"
#include <cstring>   // memset/memcpy if used
#include <cmath>     // if abs/math is used in the implementation

/*
CPU-visible timing (cycle table, bad lines, BA for matrix and sprite DMA, raster
IRQ, p/s-accesses) follows VICE's viciisc core. The renderer is still positional
at 8 pixels per cycle, without VICE's sub-cycle register pipelines.
Still open: Mode specific resolutions with different window and framebuffer sizes
Next Full Release:
TODO: VICII.h - Mode-specific constants for visible heights (roughly 232 NTSC / 284 PAL)
VICII class - Dynamic frame buffer allocation or separate buffers
WindowCode.cpp - Texture recreation on mode switch, window sizing per mode
Aspect ratio handling - PAL and NTSC have different pixel aspect ratios and different visible line counts
*/

// =============================================================================
// VIC-II Debug Logging (enable with #define VIC_DEBUG before including)
// =============================================================================
#ifdef VIC_DEBUG
#define VIC_LOG_SPRITE(spr, fmt, ...) \
    if (debug_sprites && (debug_sprite_num < 0 || debug_sprite_num == spr)) \
        LOG_DEBUG("[VIC SPR%d] " fmt, spr, ##__VA_ARGS__)
#define VIC_LOG_RASTER(fmt, ...) \
    if (debug_raster) LOG_DEBUG("[VIC RAST] " fmt, ##__VA_ARGS__)
#else
#define VIC_LOG_SPRITE(spr, fmt, ...) ((void)0)
#define VIC_LOG_RASTER(fmt, ...) ((void)0)
#endif

const uint32_t C64_PALETTE_PAL[16] = {
	0xFF000000,  // 0  Black
	0xFFFFFFFF,  // 1  White
	0xFF68372B,  // 2  Red
	0xFF70A4B2,  // 3  Cyan
	0xFF6F3D86,  // 4  Purple
	0xFF588D43,  // 5  Green
	0xFF352879,  // 6  Blue
	0xFFB8C76F,  // 7  Yellow
	0xFF6F4F25,  // 8  Orange
	0xFF433900,  // 9  Brown
	0xFF9A6759,  // 10 Light Red
	0xFF444444,  // 11 Dark Grey
	0xFF6C6C6C,  // 12 Grey
	0xFF9AD284,  // 13 Light Green
	0xFF6C5EB5,  // 14 Light Blue
	0xFF959595   // 15 Light Grey
};

const uint32_t C64_PALETTE_NTSC[16] = {
	0xFF000000,  // 0  Black
	0xFFFFFFFF,  // 1  White
	0xFF7C352B,  // 2  Red
	0xFF5AA6B1,  // 3  Cyan
	0xFF694185,  // 4  Purple
	0xFF5D8643,  // 5  Green
	0xFF212E78,  // 6  Blue
	0xFFCFBE6F,  // 7  Yellow
	0xFF894A26,  // 8  Orange
	0xFF5B3300,  // 9  Brown
	0xFFAF6459,  // 10 Light Red
	0xFF434343,  // 11 Dark Grey
	0xFF6B6B6B,  // 12 Grey
	0xFFA0CB84,  // 13 Light Green
	0xFF5665B3,  // 14 Light Blue
	0xFF959595   // 15 Light Grey
};

// Default to NTSC palette since your Bus defaults to NTSC timing.
const uint32_t* C64_PALETTE = C64_PALETTE_NTSC;

// -----------------------------------------------------------------------------
// C64_SetActivePalette
// Selects which palette C64_PALETTE points to.
// -----------------------------------------------------------------------------
void C64_SetActivePalette(bool pal) {
	C64_PALETTE = pal ? C64_PALETTE_PAL : C64_PALETTE_NTSC;
}


// =============================================================================
// VIC-II Implementation
// =============================================================================

VIC_II::VIC_II() {
	ram = nullptr; char_rom = nullptr; color_ram = nullptr;
	set_pal(false);
	reset();
}

void VIC_II::set_memory(uint8_t* ram_ptr, uint8_t* char_rom_ptr, uint8_t* color_ram_ptr) {
	ram = ram_ptr; char_rom = char_rom_ptr; color_ram = color_ram_ptr;
}

void VIC_II::set_pal(bool pal) {
	is_pal = pal;
	cycles_per_line = pal ? 63 : 65;
	lines_per_frame = pal ? 312 : 263;
	build_cycle_table();
}

void VIC_II::set_vic_bank(uint16_t bank) {
	vic_bank_addr = bank;
}

void VIC_II::reset() {
	std::memset(regs, 0, sizeof(regs));
	std::memset(frame_buffer, 0, sizeof(frame_buffer));
	std::memset(sprites, 0, sizeof(sprites));
	std::memset(line_buffer, 0, sizeof(line_buffer));

	// NOTE: Do NOT reset x/y_output_offset_pixels here.
	// They are configured by the Bus/System during init.

	cycle = 0;          // first execute_cycle() advances to cycle 1
	raster_y = 0;
	raster_irq = 0;
	raster_irq_triggered = false;
	start_of_frame = false;
	for (int s = 0; s < 8; ++s) sprites[s].expand_ff = true;

	// Registers defaults
	regs[0x19] = 0x70; // IRR
	regs[0x1A] = 0xF0; // IMR

	vc = 0; vc_base = 0; rc = 0; vmli = 0;
	vic_bank_addr = 0x0000;
	bad_line = false;
	allow_bad_lines = false;
	idle_state = true;
	ba_low = false;
	prefetch_cycles = 3 + 1;
	last_bus_phi2 = 0xFF;
	clear_collisions = 0;

	// Scanline 0 is in the VBLANK/Border area, so the frame must start with border enabled.
	main_border_ff = true;
	vertical_border_ff = true;

	c_data = 0;
	g_data = 0;
	last_g_data = 0;
	last_c_data = 0;

	irq_raster = false;
	irq_sprite_sprite = false;
	irq_sprite_data = false;
	irq_lightpen = false;
}
// -----------------------------------------------------------------------------
// Register Access
// -----------------------------------------------------------------------------

uint8_t VIC_II::read(uint8_t reg) {
	reg &= 0x3F;
	uint8_t value;

	if (reg == RASTER)   value = raster_y & 0xFF;
	else if (reg == CR1) value = (regs[CR1] & 0x7F) | ((raster_y & 0x100) >> 1);
	// Collision registers clear on read, but only after this cycle's pixels
	// (VICE clear_collisions): a collision drawn in the read cycle is lost.
	else if (reg == SSCOL || reg == SDCOL) { value = regs[reg]; clear_collisions = reg; }
	else if (reg >= 0x2F)  value = 0xFF;
	// Unconnected bits read as 1
	else if (reg == CR2)    value = regs[reg] | 0xC0;
	else if (reg == MEMPTR) value = regs[reg] | 0x01;
	else if (reg == IMR)    value = regs[reg] | 0xF0;
	else if (reg >= EC)     value = regs[reg] | 0xF0;
	else                    value = regs[reg];

	last_bus_phi2 = value;
	return value;
}

void VIC_II::write(uint8_t reg, uint8_t data)
{
	reg &= 0x3F;
	last_bus_phi2 = data;

	if (reg == SPYEX) {
		// Clearing MxYE while the expansion flip-flop is reset sets it again;
		// done in cycle 15 this scrambles MC ("sprite crunch").
		for (int s = 0; s < 8; ++s) {
			if (!(data & (1 << s)) && !sprites[s].expand_ff) {
				if (cycle_table[cycle].flags & CF_SPR_CRUNCH) {
					const uint8_t mc = sprites[s].mc, mcb = sprites[s].mc_base;
					sprites[s].mc = (0x2A & (mcb & mc)) | (0x15 & (mcb | mc));
				}
				sprites[s].expand_ff = true;
			}
		}
	}

	if (reg == RASTER) {
		// Low 8 bits of raster IRQ compare
		raster_irq = (raster_irq & 0x100) | data;
		return;
	}

	if (reg == CR1) {
		regs[CR1] = data;

		// Bit 7 of CR1 is raster IRQ MSB (RASTER9) mirror.
		if (data & 0x80) raster_irq |= 0x100;
		else             raster_irq &= 0x0FF;

		return;
	}

	if (reg == IRR) {
		// Acknowledge interrupts
		if (data & 0x01) irq_raster = false;
		if (data & 0x02) irq_sprite_data = false;
		if (data & 0x04) irq_sprite_sprite = false;
		if (data & 0x08) irq_lightpen = false;
		update_interrupts();
		return;
	}

	if (reg == IMR) {
		regs[IMR] = data & 0x0F;
		update_interrupts();
		return;
	}

	// Collision registers are read-only
	if (reg == SSCOL || reg == SDCOL) return;

	if (reg < 0x2F) {
		regs[reg] = data;

		// Any sprite-related register write should immediately sync our sprite units.
		if ((reg <= SP7Y) || (reg == MSIGX) || (reg == SPENA) || (reg == SPYEX) || (reg == SPDP) ||
			(reg == SPMC) || (reg == SPXEX) || (reg >= SP0C && reg <= SP7C)) {
			sync_sprites_from_regs();
		}
	}
}

void VIC_II::update_interrupts() {
	uint8_t active = 0;
	if (irq_raster) active |= 0x01;
	if (irq_sprite_data) active |= 0x02;
	if (irq_sprite_sprite) active |= 0x04;
	if (irq_lightpen) active |= 0x08;

	regs[IRR] = active | 0x70;
	if (active & (regs[IMR] & 0x0F)) {
		regs[IRR] |= 0x80;
		if (irq_callback) irq_callback(true);
	}
	else {
		if (irq_callback) irq_callback(false);
	}
}

// -----------------------------------------------------------------------------
// Cycle Table
// -----------------------------------------------------------------------------

// Same schedule as VICE viciisc cycle_tab_pal (6569) / cycle_tab_ntsc (6567R8),
// generated instead of listed: the sprite slots are regular (p-access every
// second cycle, BA low from 3 cycles before the p-access to the last s-access).
void VIC_II::build_cycle_table()
{
	std::memset(cycle_table, 0, sizeof(cycle_table));
	const int n = cycles_per_line;

	for (int c = 1; c <= n; ++c) {
		uint16_t f = 0;
		if (c >= 16 && c <= 55) f |= CF_FETCH_G;
		if (c >= 15 && c <= 54) f |= CF_FETCH_C;
		if (c >= 12 && c <= 54) f |= CF_BA_FETCH;
		if (c == 14) f |= CF_UPDATE_VC;
		if (c == 15) f |= CF_SPR_CRUNCH;
		if (c == 16) f |= CF_UPDATE_MCB;
		if (c == 56) f |= CF_SPR_EXP;
		if (c == 58) f |= CF_UPDATE_RC;
		if (is_pal) {
			if (c == 55 || c == 56) f |= CF_SPR_DMA;
			if (c == 58)            f |= CF_SPR_DISP;
		}
		else {
			if (c == 56 || c == 57) f |= CF_SPR_DMA;
			if (c == 59)            f |= CF_SPR_DISP;
		}
		cycle_table[c].flags = f;
	}

	// Sprite 0 p-access: cycle 58 (PAL) / 59 (NTSC); each further sprite +2, wrapping.
	const int first_ptr = is_pal ? 58 : 59;
	for (int s = 0; s < 8; ++s) {
		const int ptr = ((first_ptr + s * 2 - 1) % n) + 1;
		const int dat = (ptr % n) + 1;
		cycle_table[ptr].flags |= CF_SPR_PTR;
		cycle_table[ptr].spr = (uint8_t)s;
		cycle_table[dat].flags |= CF_SPR_DATA;
		cycle_table[dat].spr = (uint8_t)s;
		for (int k = -3; k <= 1; ++k) {
			const int c = ((ptr + k - 1 + n) % n) + 1;
			cycle_table[c].spr_ba_mask |= (uint8_t)(1 << s);
		}
	}
}

// -----------------------------------------------------------------------------
// Core Cycle Execution
// -----------------------------------------------------------------------------

// Called once per machine cycle BEFORE the CPU's bus access of that cycle, like
// VICE vicii_cycle(): registers written by the CPU in cycle N are seen by the
// VIC logic of cycle N+1, and is_ba_low() afterwards refers to this cycle.
bool VIC_II::execute_cycle()
{
	bool frame_complete = false;

	// Phi2 sprite fetches of the cycle that is ending (after the CPU ran).
	fetch_sprites_phi2(cycle_table[cycle]);

	cycle++;
	if (cycle > cycles_per_line) cycle = 1;
	const CycleInfo& ci = cycle_table[cycle];

	// -------------------------------------------------------------------------
	// Phi1: g-access / sprite p- and s-access, then render this cycle's pixels
	// -------------------------------------------------------------------------
	if (ci.flags & CF_FETCH_G) {
		if (!idle_state) fetch_graphics();
		else             fetch_idle_graphics();
	}
	else {
		// No g-access outside cycles 16-55: the sequencer shifts in zeros.
		g_data = 0;
	}
	fetch_sprites_phi1(ci);

	draw_pixel();

	if (clear_collisions) {
		regs[clear_collisions] = 0;
		clear_collisions = 0;
	}

	// Border rules 2/3 are evaluated in the last cycle of the line.
	if (cycle == cycles_per_line) check_border_vertical();

	// -------------------------------------------------------------------------
	// Phi2: line / frame bookkeeping
	// -------------------------------------------------------------------------
	if (cycle == 1) {
		if (raster_y >= lines_per_frame - 1) start_of_frame = true;

		// Last chance to see DEN in line $30; no bad lines after $F7.
		if (raster_y == 0x30 && !allow_bad_lines && (regs[CR1] & 0x10)) allow_bad_lines = true;
		if (raster_y == 0xF7) allow_bad_lines = false;
		bad_line = false;

		if (!start_of_frame) raster_y++;
	}
	else if (cycle == 2 && start_of_frame) {
		// The raster counter holds its last value for one extra cycle and only
		// then wraps, so line 0 starts (and its raster IRQ fires) in cycle 2.
		start_of_frame = false;

		// Fill any unused buffer lines with border color. Needed for NTSC, where
		// the frame has fewer lines than the buffer height.
		int last_rendered_y = (lines_per_frame - 1) - y_output_offset_pixels;
		if (last_rendered_y < C64_SCREEN_HEIGHT - 1) {
			uint32_t border_color = C64_PALETTE[regs[EC] & 0x0F];
			for (int fill_y = last_rendered_y + 1; fill_y < C64_SCREEN_HEIGHT; ++fill_y) {
				for (int fill_x = 0; fill_x < C64_SCREEN_WIDTH; ++fill_x) {
					frame_buffer[fill_y * C64_SCREEN_WIDTH + fill_x] = border_color;
				}
			}
		}

		raster_y = 0;
		vc_base = 0;
		vc = 0;
		allow_bad_lines = false;
		frame_complete = true;
	}

	// Raster IRQ: edge-triggered compare, evaluated every cycle, so writing the
	// current line to $D012/$D011 fires it in the following cycle.
	if (raster_y == raster_irq) {
		if (!raster_irq_triggered) {
			raster_irq_triggered = true;
			irq_raster = true;
			update_interrupts();
		}
	}
	else {
		raster_irq_triggered = false;
	}

	// -------------------------------------------------------------------------
	// Sprite logic (Bauer 3.8.1)
	// -------------------------------------------------------------------------
	const uint8_t ry = (uint8_t)(raster_y & 0xFF);

	// Rule 7/8: MCBASE <- MC when the expansion flip-flop is set; DMA ends at 63.
	if (ci.flags & CF_UPDATE_MCB) {
		for (int s = 0; s < 8; ++s) {
			if (sprites[s].expand_ff) {
				sprites[s].mc_base = sprites[s].mc;
				// Only DMA ends here; the display stays on until the display
				// check so the 21st sprite line is still shown.
				if (sprites[s].mc_base == 63) sprites[s].dma = false;
			}
		}
	}

	// Rule 3: MxE is only consulted here, when DMA starts. Clearing it later
	// does not stop a running sprite.
	if (ci.flags & CF_SPR_DMA) {
		for (int s = 0; s < 8; ++s) {
			if (sprites[s].enable && sprites[s].y == ry && !sprites[s].dma) {
				sprites[s].dma = true;
				sprites[s].mc_base = 0;
				sprites[s].expand_ff = true;
			}
		}
	}

	// Rule 2
	if (ci.flags & CF_SPR_EXP) {
		for (int s = 0; s < 8; ++s) {
			if (sprites[s].dma && sprites[s].y_expand) sprites[s].expand_ff = !sprites[s].expand_ff;
		}
	}

	// Rule 4: MC <- MCBASE; display on if DMA is on and Y matches, off once DMA ended.
	if (ci.flags & CF_SPR_DISP) {
		for (int s = 0; s < 8; ++s) {
			sprites[s].mc = sprites[s].mc_base;
			if (sprites[s].dma) {
				if (sprites[s].enable && sprites[s].y == ry) sprites[s].display = true;
			}
			else {
				sprites[s].display = false;
			}
		}
	}

	// -------------------------------------------------------------------------
	// Graphics logic
	// -------------------------------------------------------------------------

	// DEN is sampled throughout line $30 ...
	if (raster_y == 0x30 && !allow_bad_lines) allow_bad_lines = (regs[CR1] & 0x10) != 0;

	// ... and the bad line condition itself is re-evaluated every cycle, so a
	// $D011 write can create or cancel one mid-line (FLD, linecrunch, DMA delay).
	if (allow_bad_lines) {
		if ((raster_y & 7) == (regs[CR1] & 7)) {
			bad_line = true;
			idle_state = false;
		}
		else {
			bad_line = false;
		}
	}

	if (ci.flags & CF_UPDATE_VC) {
		vc = vc_base;
		vmli = 0;
		if (bad_line) rc = 0;
	}

	if (ci.flags & CF_UPDATE_RC) {
		if (rc == 7) {
			idle_state = true;
			vc_base = vc;
		}
		if (!idle_state || bad_line) {
			rc = (rc + 1) & 7;
			idle_state = false;
		}
	}

	// -------------------------------------------------------------------------
	// BA
	// -------------------------------------------------------------------------
	uint8_t dma_mask = 0;
	for (int s = 0; s < 8; ++s) if (sprites[s].dma) dma_mask |= (uint8_t)(1 << s);

	ba_low = (bad_line && (ci.flags & CF_BA_FETCH)) || (dma_mask & ci.spr_ba_mask);

	// The VIC only takes the bus (AEC) 3 cycles after BA went low. +1 because
	// the counter is already decremented in the first BA cycle.
	if (ba_low) { if (prefetch_cycles) prefetch_cycles--; }
	else        prefetch_cycles = 3 + 1;

	// Phi2: c-access
	if (bad_line && (ci.flags & CF_FETCH_C)) fetch_matrix();

	last_bus_phi2 = 0xFF;

	return frame_complete;
}

// -----------------------------------------------------------------------------
// Pipeline Operations
// -----------------------------------------------------------------------------

uint8_t VIC_II::read_byte(uint16_t addr) {
	uint16_t full_addr = (vic_bank_addr + addr) & 0xFFFF;
	// Char ROM phantom mapping (Banks 0/2 at 0x1000-0x1FFF)
	if (char_rom && (vic_bank_addr & 0x7000) == 0 && (addr & 0x7000) == 0x1000) {
		return char_rom[addr & 0x0FFF];
	}
	return ram[full_addr];
}

void VIC_II::fetch_matrix() {
	// C-Access: only happens on bad lines, into the 40-entry line buffer that
	// the g-accesses of the next 8 lines read back.
	uint8_t char_code, color;

	if (prefetch_cycles) {
		// BA has not been low for 3 cycles yet: the CPU still drives the bus.
		// The VIC reads $FF, and the color nibble comes from the opcode fetch.
		char_code = 0xFF;
		const uint16_t pc = cpu_pc_callback ? cpu_pc_callback() : 0;
		color = ram[pc] & 0x0F;
	}
	else {
		uint16_t screen_base = ((regs[MEMPTR] & 0xF0) << 6); // x64 -> x1024
		char_code = read_byte(screen_base + (vc & 0x3FF));
		color = color_ram[vc & 0x03FF] & 0x0F;
	}

	line_buffer[vmli & 0x3F] = (uint16_t)((uint16_t(color) << 8) | char_code);
}

void VIC_II::fetch_graphics() {
	// G-Access: Fetch Bitmap / Font pixels
	c_data = line_buffer[vmli & 0x3F];
	uint8_t char_code = c_data & 0xFF;
	uint16_t addr = 0;

	bool bmm = regs[CR1] & 0x20;
	bool ecm = regs[CR1] & 0x40;

	if (bmm) {
		uint16_t bitmap_base = ((regs[MEMPTR] & 0x08) << 10);
		addr = bitmap_base + ((vc & 0x3FF) * 8) + rc;
	}
	else {
		uint16_t char_base = ((regs[MEMPTR] & 0x0E) << 10);
		addr = char_base + (char_code * 8) + rc;
	}
	// ECM forces address lines 9 and 10 low (text and bitmap alike).
	if (ecm) addr &= 0x39FF;

	g_data = read_byte(addr);

	// Advance pointers
	vc = (vc + 1) & 0x3FF;
	vmli = (vmli + 1) & 0x3F;
}

void VIC_II::fetch_idle_graphics() {
	// Idle state: g-access at $3FFF ($39FF with ECM), displayed with the
	// video matrix data forced to 0. VC/VMLI do not advance.
	g_data = read_byte((regs[CR1] & 0x40) ? 0x39FF : 0x3FFF);
	c_data = 0;
}

void VIC_II::fetch_sprites_phi1(const CycleInfo& ci)
{
	if (ci.flags & CF_SPR_PTR) {
		// p-access happens every line, DMA or not.
		uint16_t screen_base = ((regs[MEMPTR] & 0xF0) << 6);
		sprites[ci.spr].tile = read_byte(screen_base + 0x3F8 + ci.spr);
	}
	else if (ci.flags & CF_SPR_DATA) {
		SpriteUnit& sp = sprites[ci.spr];
		if (sp.dma) {
			uint8_t b = read_byte(uint16_t(sp.tile) * 64u + sp.mc);
			sp.mc = (sp.mc + 1) & 0x3F;
			sp.shift_register = (sp.shift_register & 0xFF00FF) | (uint32_t(b) << 8);
		}
	}
}

void VIC_II::fetch_sprites_phi2(const CycleInfo& ci)
{
	if (!(ci.flags & (CF_SPR_PTR | CF_SPR_DATA))) return;

	SpriteUnit& sp = sprites[ci.spr];
	if (!sp.dma) return;

	// Without the bus (BA low for less than 3 cycles) the VIC sees whatever the
	// CPU cycle left there.
	uint8_t b = last_bus_phi2;
	if (!prefetch_cycles) b = read_byte(uint16_t(sp.tile) * 64u + sp.mc);
	sp.mc = (sp.mc + 1) & 0x3F;

	if (ci.flags & CF_SPR_PTR) {
		sp.shift_register = (sp.shift_register & 0x00FFFF) | (uint32_t(b) << 16);
	}
	else {
		sp.shift_register = (sp.shift_register & 0xFFFF00) | b;
		// All 3 bytes are in: this is the line the renderer shows next.
		sp.pattern_data = sp.shift_register;
	}
}

void VIC_II::sync_sprites_from_regs()
{
	const uint8_t en = regs[SPENA];
	const uint8_t xexp = regs[SPXEX];
	const uint8_t yexp = regs[SPYEX];
	const uint8_t mcm = regs[SPMC];
	const uint8_t pri = regs[SPDP];
	const uint8_t msbx = regs[MSIGX];

	for (int i = 0; i < 8; ++i) {
		sprites[i].enable = (en >> i) & 1;
		sprites[i].x_expand = (xexp >> i) & 1;
		sprites[i].y_expand = (yexp >> i) & 1;
		sprites[i].multicolor = (mcm >> i) & 1;
		sprites[i].priority = (pri >> i) & 1;

		uint16_t xlo = regs[SP0X + i * 2];
		uint16_t xhi = ((msbx >> i) & 1) ? 0x100 : 0x000;
		sprites[i].x = xlo | xhi;

		sprites[i].y = regs[SP0Y + i * 2];
		sprites[i].color = regs[SP0C + i] & 0x0F;

		// Per Bauer: if Y expand bit is cleared, advance-line FF is set.
		if (!sprites[i].y_expand) {
			sprites[i].expand_ff = true;
		}
		// Clearing MxE does not stop a sprite in progress (rule 2 only
		// reads it when DMA starts); the sprite finishes its 21 lines.
	}
}

// -----------------------------------------------------------------------------
// Pixel Generation & Output
// -----------------------------------------------------------------------------

uint32_t VIC_II::get_pixel_color(uint8_t pix, uint16_t c_val, uint8_t bg_src)
{
	// pix:
	// - Standard modes: 0 or 1
	// - Multicolor modes: 0..3
	//
	// c_val layout:
	//   low 8  = screen byte (char code in text mode, color nibbles in bitmap modes)
	//   high 4 = color RAM nibble (0..15)

	const bool mcm = (regs[CR2] & 0x10) != 0; // global multicolor
	const bool bmm = (regs[CR1] & 0x20) != 0; // bitmap mode
	const bool ecm = (regs[CR1] & 0x40) != 0; // extended color (text mode)

	// Invalid modes (ECM with BMM and/or MCM) output black; the sequencer
	// still runs, so priority and collisions keep working (see draw_pixel).
	if (ecm && (bmm || mcm)) return C64_PALETTE[0];

	const uint8_t screen_byte = (uint8_t)(c_val & 0xFF);
	const uint8_t color_nib = (uint8_t)((c_val >> 8) & 0x0F);

	uint8_t color_idx = regs[B0C] & 0x0F;

	if (!bmm) {
		// Text mode

		if (ecm) {
			// ECM: background chosen by char code bits 6-7
			if (pix) {
				color_idx = color_nib;
			}
			else {
				const uint8_t sel = (screen_byte >> 6) & 3;
				if (sel == 0) color_idx = regs[B0C] & 0x0F;
				if (sel == 1) color_idx = regs[B1C] & 0x0F;
				if (sel == 2) color_idx = regs[B2C] & 0x0F;
				if (sel == 3) color_idx = regs[B3C] & 0x0F;
			}
		}
		else if (mcm && (color_nib & 0x08)) {
			// Multicolor text (only when color RAM bit 3 is set)
			// 00 = B0, 01 = B1, 10 = B2, 11 = color_nib[2:0]
			const uint8_t v = pix & 3;
			if (v == 0) color_idx = regs[B0C] & 0x0F;
			if (v == 1) color_idx = regs[B1C] & 0x0F;
			if (v == 2) color_idx = regs[B2C] & 0x0F;
			if (v == 3) color_idx = color_nib & 0x07;
		}
		else {
			// Standard text
			color_idx = pix ? color_nib : (regs[B0C] & 0x0F);

			// If global MCM is set but this char is hires, the priority logic treats "1" as foreground.
			// Color selection remains hires here.
		}
	}
	else {
		// Bitmap mode
		// screen_byte provides two nibbles in hires bitmap, or two colors in multicolor bitmap.
		const uint8_t hi = (screen_byte >> 4) & 0x0F;
		const uint8_t lo = (screen_byte >> 0) & 0x0F;

		if (mcm) {
			// Multicolor bitmap:
			// 00 = B0, 01 = hi, 10 = lo, 11 = color RAM nibble
			const uint8_t v = pix & 3;
			if (v == 0) color_idx = regs[B0C] & 0x0F;
			if (v == 1) color_idx = hi;
			if (v == 2) color_idx = lo;
			if (v == 3) color_idx = color_nib;
		}
		else {
			// Hires bitmap: 0 = lo, 1 = hi
			color_idx = pix ? hi : lo;
		}
	}

	return C64_PALETTE[color_idx & 0x0F];
}

void VIC_II::draw_pixel()
{
	// Reset X-scroll history at start of line to prevent wrapping artifacts
	if (cycle == 1) {
		last_g_data = 0;
		last_c_data = 0;
	}

	// Cycle N covers VIC-space pixels N*8 .. N*8+7 (g-access of cycle 16 -> X $18).
	const int base_x = (cycle * 8);

	// Apply Vertical Output Offset for centering. Lines outside the frame
	// buffer are not drawn, but the border flip-flops must still be clocked.
	const int y = raster_y - y_output_offset_pixels;
	const bool y_visible = (y >= 0 && y < C64_SCREEN_HEIGHT);

	// Border unit comparison values (Bauer 3.9), in VIC X/Y coordinates.
	// Sprite/VIC X = pixel - 104 in this renderer (X $18 = pixel 128).
	const bool csel = (regs[CR2] & 0x08) != 0;
	const bool rsel = (regs[CR1] & 0x08) != 0;
	const bool den  = (regs[CR1] & 0x10) != 0;
	const int left_x  = csel ? 24 : 31;
	const int right_x = csel ? 344 : 335;
	const int top_y   = rsel ? 51 : 55;
	const int bot_y   = rsel ? 251 : 247;

	const bool mcm_global = (regs[CR2] & 0x10) != 0;
	const bool bmm = (regs[CR1] & 0x20) != 0;
	const int x_scroll = regs[CR2] & 7;

	// The sprite X counter wraps: $000-$1F7 on the 6569, $000-$1FF on the
	// 6567R8, which holds its count for 8 pixels around cycle 62 to fit the
	// 65-cycle line (VICE cycle_tab_ntsc xpos column). X=0 is in cycle 13; the
	// cycles before it see the top of the range, so a sprite at X >= $1E0
	// comes in from the left edge.
	const int line_px = is_pal ? 504 : 512;
	int xpos_adjust = 0;
	if (!is_pal) xpos_adjust = (cycle >= 63) ? -8 : (cycle == 62) ? -4 : 0;

	// Sprites are sequenced (and collide) everywhere, including under the
	// border and outside the frame buffer; only skip them when none is shown.
	bool any_sprite = false;
	for (int s = 0; s < 8; ++s) if (sprites[s].display) { any_sprite = true; break; }

	for (int p = 0; p < 8; ++p)
	{
		// VIC-space X (Internal coordinate)
		const int vic_x = base_x + p;
		const int beam_x = vic_x - 104;

		// Border rules 1, 4, 5, 6: exact comparisons, so CSEL/RSEL switching
		// can make a comparison never match (hyperscreen), and the vertical
		// flip-flop can only be reset while DEN is set.
		if (beam_x == right_x) main_border_ff = true;
		if (beam_x == left_x) {
			if (raster_y == bot_y)        vertical_border_ff = true;
			if (raster_y == top_y && den) vertical_border_ff = false;
			if (!vertical_border_ff)      main_border_ff = false;
		}

		// Output-space X (Screen coordinate)
		const int x = vic_x - x_output_offset_pixels;
		const bool visible = y_visible && x >= 0 && x < C64_SCREEN_WIDTH;

		if (!visible && !any_sprite)
			continue;

		// -----------------------------------------------------------------
		// 1) Background graphics (text/bitmap)
		// -----------------------------------------------------------------
		uint8_t gfx_pix = 0;
		bool gfx_is_fg = false;

		// SCROLL LOGIC: Data Shifting
		// effective_p is the bit index adjusted for scroll delay.
		// If negative, we fetch bits from the PREVIOUS cycle (last_g_data).
		int effective_p = p - x_scroll;

		uint8_t data_byte = 0;
		uint16_t color_word = 0;

		if (effective_p < 0) {
			data_byte = last_g_data;
			color_word = last_c_data;
			// Wrap index: -1 becomes 7, -2 becomes 6...
			effective_p += 8;
		}
		else {
			data_byte = g_data;
			color_word = c_data;
		}

		// While the vertical border flip-flop is set the graphics
		// sequencer outputs only the background color (Bauer 3.9);
		// sprites remain visible on top of it.
		if (vertical_border_ff) {
			data_byte = 0;
			color_word = 0;
		}

		// Multicolor sequencing: MCM with BMM, or MCM with color bit 3 set.
		// ECM does not change how pixels are sequenced, so the invalid modes
		// still produce foreground for priority and collisions.
		const uint8_t color_nib = (uint8_t)((color_word >> 8) & 0x0F);
		if (mcm_global && (bmm || (color_nib & 0x08))) {
			// Extract the 2-bit pair corresponding to effective_p.
			// effective_p: 0,1 -> Pair 3. 2,3 -> Pair 2. etc.
			int shift = ((7 - effective_p) >> 1) * 2;
			gfx_pix = (data_byte >> shift) & 3;
			// Only bit-pairs 10 and 11 are foreground for sprite
			// priority and collisions; 01 counts as background.
			gfx_is_fg = (gfx_pix & 2) != 0;
		}
		else {
			// Hires: Simple bit extraction (MSB first)
			gfx_pix = (data_byte >> (7 - effective_p)) & 1;
			gfx_is_fg = (gfx_pix != 0);
			if (mcm_global && gfx_pix == 1) gfx_pix = 2; // Map Hires '1' to FG color logic
		}

		// -----------------------------------------------------------------
		// 2) Sprites
		// -----------------------------------------------------------------
		// Sprites use absolute coordinates and are NOT affected by x_scroll.
		uint8_t top_sprite_color = 0;
		bool have_sprite_pixel = false;
		bool top_sprite_behind_fg = false;

		if (any_sprite)
		{
			uint8_t sprite_hit_mask = 0;
			bool new_collision_irq = false;

			int xpos = beam_x + xpos_adjust;
			if (xpos < 0) xpos += line_px;

			for (int s = 0; s < 8; ++s)
			{
				if (!sprites[s].display) continue;

				// X values the counter never reaches ($1F8-$1FF on PAL) never match.
				if ((int)sprites[s].x >= line_px) continue;

				int sx = xpos - (int)sprites[s].x;
				if (sx < 0) sx += line_px;

				if (sprites[s].x_expand) {
					if (sx >= 48) continue;
					sx >>= 1;
				}
				else {
					if (sx >= 24) continue;
				}

				uint8_t spr_pix = 0;
				if (!sprites[s].multicolor) {
					spr_pix = (sprites[s].pattern_data >> (23 - sx)) & 1;
				}
				else {
					int pair = sx >> 1;
					spr_pix = (sprites[s].pattern_data >> (22 - pair * 2)) & 3;
				}

				if (spr_pix == 0) continue;
				sprite_hit_mask |= (1 << s);

				// Collision with foreground graphics. The IRQ is raised only when
				// the collision register goes from zero to non-zero (once per
				// read of $D01F), not on every colliding pixel.
				if (gfx_is_fg) {
					if (regs[SDCOL] == 0) { irq_sprite_data = true; new_collision_irq = true; }
					regs[SDCOL] |= (uint8_t)(1 << s);
				}

				if (!have_sprite_pixel) {
					have_sprite_pixel = true;
					top_sprite_behind_fg = sprites[s].priority;

					if (!sprites[s].multicolor) {
						top_sprite_color = sprites[s].color & 0x0F;
					}
					else {
						if (spr_pix == 1) top_sprite_color = regs[SPMC0] & 0x0F;
						else if (spr_pix == 2) top_sprite_color = sprites[s].color & 0x0F;
						else top_sprite_color = regs[SPMC1] & 0x0F;
					}
				}
			}

			if ((sprite_hit_mask & (sprite_hit_mask - 1)) != 0) {
				if (regs[SSCOL] == 0) { irq_sprite_sprite = true; new_collision_irq = true; }
				regs[SSCOL] |= sprite_hit_mask;
			}

			if (new_collision_irq) update_interrupts();
		}

		if (!visible)
			continue;

		// -----------------------------------------------------------------
		// 3) Final mix: the border is simply laid over everything else.
		// -----------------------------------------------------------------
		uint32_t final_color;
		if (main_border_ff)
			final_color = C64_PALETTE[regs[EC] & 0x0F];
		else if (have_sprite_pixel && (!top_sprite_behind_fg || !gfx_is_fg))
			final_color = C64_PALETTE[top_sprite_color & 0x0F];
		else
			final_color = get_pixel_color(gfx_pix, color_word, 0);

		frame_buffer[y * C64_SCREEN_WIDTH + x] = final_color;
	}

	// Update history for next cycle
	last_g_data = g_data;
	last_c_data = c_data;
}

// -----------------------------------------------------------------------------
// Border Logic
// -----------------------------------------------------------------------------

// Bauer 3.9 rules 2 and 3: evaluated in the last cycle of every line. The
// horizontal rules (1, 4, 5, 6) live in draw_pixel(), at pixel resolution.
void VIC_II::check_border_vertical() {
	const bool rsel = (regs[CR1] & 0x08) != 0; // 0=24 rows, 1=25 rows
	const bool den  = (regs[CR1] & 0x10) != 0;
	const int top_cmp = rsel ? 51 : 55;
	const int bot_cmp = rsel ? 251 : 247;

	// Exact matches only: a RSEL change that skips the compare line leaves
	// the flip-flop as it is (that is the open-border trick). With DEN
	// clear the flip-flop is never reset, so the whole screen shows border.
	if (raster_y == bot_cmp)        vertical_border_ff = true;
	if (raster_y == top_cmp && den) vertical_border_ff = false;
}
