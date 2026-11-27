
#include "VICII.h"
#include <cstring>   // memset/memcpy if used
#include <cmath>     // if abs/math is used in the implementation

/*
CPU-visible timing (cycle table, bad lines, BA for matrix and sprite DMA, raster
IRQ, p/s-accesses) and the draw pipeline (graphics/sprite shift registers, the
sub-cycle register latencies of the 6569/6567, 1-pixel color register latency,
BMM fetch latency) follow VICE's viciisc core. Not modeled: the 8565/8562
(C64C) variants with their grey dots, the 6567R56A, the light pen, the VSP bug.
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
	border_state = true;
	vertical_border_ff = true;
	set_vborder = true;

	c_data = 0;
	g_data = 0;

	draw_ci = CycleInfo{};
	draw_cycle = 0;
	gbuf_pipe0 = gbuf_pipe1 = gbuf_reg = 0;
	c_pipe0 = c_pipe1 = c_reg = 0;
	gbuf_mc_flop = 0;
	gbuf_pixel_reg = 0;
	xscroll_pipe = 0;
	vmode11_pipe = vmode16_pipe = vmode16_pipe2 = 0;
	std::memset(sprite_x_pipe, 0, sizeof(sprite_x_pipe));
	spr_pri_bits = spr_mc_bits = spr_expx_bits = 0;
	spr_pending = spr_active = spr_halt = 0;
	std::memset(sbuf_reg, 0, sizeof(sbuf_reg));
	std::memset(sbuf_pixel_reg, 0, sizeof(sbuf_pixel_reg));
	sbuf_expx_flops = sbuf_mc_flops = 0;
	std::memset(color_prev, 0, sizeof(color_prev));
	reg11_delay = 0;

	irq_raster = false;
	irq_sprite_sprite = false;
	irq_sprite_data = false;
	irq_lightpen = false;
	// Release the IRQ line too: a reset with an interrupt pending must not
	// leave the CPU's IRQ input asserted until software next writes $D019.
	update_interrupts();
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

	// Collision registers and the light pen latches are read-only
	if (reg == SSCOL || reg == SDCOL || reg == LPX || reg == LPY) return;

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

	// Border flip-flops are decided here, at fetch time, from the registers as
	// they stand before this cycle's CPU access; draw_pixel() then applies them.
	check_border_horizontal();

	const bool can_sprite_sprite_irq = regs[SSCOL] == 0;
	const bool can_sprite_data_irq = regs[SDCOL] == 0;
	draw_pixel();

	if (clear_collisions) {
		regs[clear_collisions] = 0;
		clear_collisions = 0;
	}

	// Collision reads clear this cycle's pixels before IRQ edge detection.
	// Only a surviving zero-to-nonzero transition raises a new interrupt;
	// clearing collision data does not acknowledge an already latched IRQ.
	const bool new_sprite_sprite_irq = can_sprite_sprite_irq && regs[SSCOL];
	const bool new_sprite_data_irq = can_sprite_data_irq && regs[SDCOL];
	if (new_sprite_sprite_irq) irq_sprite_sprite = true;
	if (new_sprite_data_irq) irq_sprite_data = true;
	if (new_sprite_sprite_irq || new_sprite_data_irq) update_interrupts();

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

	check_border_vertical();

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
	// Latched before the CPU's access of this cycle: the fetch logic of the
	// next cycle sees both the old and the new $D011.
	reg11_delay = regs[CR1];

	return frame_complete;
}

// -----------------------------------------------------------------------------
// Pipeline Operations
// -----------------------------------------------------------------------------

uint8_t VIC_II::read_byte(uint16_t addr) {
	uint16_t full_addr = (vic_bank_addr + addr) & 0xFFFF;
	if (memory_read_callback) return memory_read_callback(full_addr);
	// Char ROM phantom mapping (Banks 0/2 at 0x1000-0x1FFF)
	if (is_char_rom(addr)) return char_rom[addr & 0x0FFF];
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

bool VIC_II::is_char_rom(uint16_t addr) const {
	// The system PLA can take the character ROM out of the VIC's view (Ultimax
	// cartridges); the fetch quirks that depend on ROM vs RAM must agree with it.
	if (char_rom_hidden_callback && char_rom_hidden_callback()) return false;
	return char_rom && (vic_bank_addr & 0x7000) == 0 && (addr & 0x7000) == 0x1000;
}

uint16_t VIC_II::g_fetch_addr(uint8_t mode, uint8_t char_code) const {
	uint16_t addr;
	if (mode & 0x20) addr = (uint16_t)(((regs[MEMPTR] & 0x08) << 10) | ((vc & 0x3FF) << 3) | rc);
	else             addr = (uint16_t)(((regs[MEMPTR] & 0x0E) << 10) | (char_code << 3) | rc);
	// ECM forces address lines 9 and 10 low (text and bitmap alike).
	if (mode & 0x40) addr &= 0x39FF;
	return addr;
}

void VIC_II::fetch_graphics() {
	// G-Access: Fetch Bitmap / Font pixels
	c_data = line_buffer[vmli & 0x3F];
	uint8_t char_code = c_data & 0xFF;
	// Clearing BMM reaches the address generator one cycle late, setting it
	// does not (VICE: regs[0x11] | (reg11_delay & 0x20)). ECM is immediate.
	const uint8_t mode = (uint8_t)(regs[CR1] | (reg11_delay & 0x20));
	uint16_t addr = g_fetch_addr(mode, char_code);

	// 6569/6567 quirk (VICE vicii_fetch_graphics): on the cycle BMM changes,
	// if the fetch moves from RAM to the character ROM, the low address byte
	// is still the one of the previous mode.
	if ((regs[CR1] ^ reg11_delay) & 0x20) {
		const uint16_t from = g_fetch_addr(reg11_delay, char_code);
		const uint16_t to   = g_fetch_addr(regs[CR1], char_code);
		if (!is_char_rom(from) && is_char_rom(to)) addr = (from & 0x00FF) | (to & 0x3F00);
	}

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

// Color sources of the graphics sequencer, indexed by ECM|BMM|MCM|pixel
// (VICE vicii-draw-cycle.c colors[]).
namespace {
	enum : uint8_t { K_NONE, K_VBUF_L, K_VBUF_H, K_CBUF, K_CBUF_MC, K_EXT, K_B0, K_B1, K_B2 };
	const uint8_t GFX_COLORS[32] = {
		K_B0, K_B0, K_CBUF, K_CBUF,             // ECM=0 BMM=0 MCM=0
		K_B0, K_B1, K_B2, K_CBUF_MC,            // ECM=0 BMM=0 MCM=1
		K_VBUF_L, K_VBUF_L, K_VBUF_H, K_VBUF_H, // ECM=0 BMM=1 MCM=0
		K_B0, K_VBUF_H, K_VBUF_L, K_CBUF,       // ECM=0 BMM=1 MCM=1
		K_EXT, K_EXT, K_CBUF, K_CBUF,           // ECM=1 BMM=0 MCM=0
		K_NONE, K_NONE, K_NONE, K_NONE,         // invalid modes: black
		K_NONE, K_NONE, K_NONE, K_NONE,
		K_NONE, K_NONE, K_NONE, K_NONE
	};
}

// Renders the 8 pixels of the PREVIOUS cycle (draw_ci/draw_cycle), like VICE's
// vicii_draw_cycle() with its cycle_flags_pipe: together with the two-stage
// g/c-data pipe this puts a CPU register write on the same pixel as hardware.
// Register changes inside the 8 pixels follow the 6569/6567 ("color latency")
// timing of VICE: mode bits at pixels 4/6/7, sprite priority/X-expand at 6,
// sprite multicolor at 7, sprite data/enable at 4, sprite X one cycle late.
void VIC_II::draw_pixel()
{
	const int dc = draw_cycle;
	const uint16_t dflags = draw_ci.flags;

	// X coordinate (sprite coordinate system) of the first pixel. X=0 is in
	// cycle 14; the cycles before it see the top of the counter range.
	const int line_px = is_pal ? 504 : 512;
	int beam_x0 = dc * 8 - 112;
	int xpos0 = beam_x0;
	// The 6567R8 holds its X counter for one cycle to fit 65 cycles into 512.
	if (!is_pal && dc >= 63) xpos0 -= 8;
	if (xpos0 < 0) xpos0 += line_px;

	const int y = raster_y - y_output_offset_pixels;
	const bool y_visible = (y >= 0 && y < C64_SCREEN_HEIGHT);

	// Border output (VICE draw_border8). main_border_ff was decided for this
	// cycle in check_border_horizontal(); border_state is what the previous
	// cycle left. A change reaches the picture at the start of the next eight
	// pixels with CSEL=1 (X=24 / X=344) and one pixel earlier with CSEL=0
	// (X=31 / X=335). CSEL is read as it stands now, at draw time.
	const bool csel = (regs[CR2] & 0x08) != 0;
	const int border_switch_pixel = csel ? 8 : 7;

	const bool vis_en = (dflags & CF_FETCH_C) != 0;
	const uint8_t dma_cycle_0 = (dflags & CF_SPR_PTR)  ? (uint8_t)(1 << draw_ci.spr) : 0;
	const uint8_t dma_cycle_2 = (dflags & CF_SPR_DATA) ? (uint8_t)(1 << draw_ci.spr) : 0;

	// Sprites whose X could match in this cycle
	uint8_t candidates = 0;
	for (int s = 0; s < 8; ++s)
		if ((xpos0 & 0x1F8) == (sprite_x_pipe[s] & 0x1F8)) candidates |= (uint8_t)(1 << s);

	for (int p = 0; p < 8; ++p)
	{
		// ---------------------------------------------------------------------
		// Sub-cycle register pipeline
		// ---------------------------------------------------------------------
		switch (p) {
		case 2:
			spr_active &= ~dma_cycle_2;
			break;
		case 3:
			spr_halt |= dma_cycle_0;
			break;
		case 4:
			vmode16_pipe = (regs[CR2] & 0x10) >> 2;
			vmode11_pipe |= (regs[CR1] & 0x60) >> 2;          // rising edge
			if (dflags & CF_SPR_DISP) {
				spr_pending = 0;
				for (int s = 0; s < 8; ++s) if (sprites[s].display) spr_pending |= (uint8_t)(1 << s);
			}
			if (dma_cycle_2) {
				const SpriteUnit& sp = sprites[draw_ci.spr];
				sbuf_reg[draw_ci.spr] = sp.dma ? (sp.shift_register & 0xFFFFFF) : 0;
			}
			break;
		case 6:
			vmode11_pipe &= (regs[CR1] & 0x60) >> 2;          // falling edge
			spr_pri_bits = regs[SPDP];
			spr_expx_bits = regs[SPXEX];
			break;
		case 7:
			if (vmode16_pipe && !vmode16_pipe2) gbuf_mc_flop = 0;
			vmode16_pipe2 = vmode16_pipe;
			{
				const uint8_t toggled = regs[SPMC] ^ spr_mc_bits;
				sbuf_mc_flops &= ~toggled;
				spr_mc_bits = regs[SPMC];
			}
			spr_halt &= ~dma_cycle_2;
			break;
		default:
			break;
		}

		// ---------------------------------------------------------------------
		// 1) Graphics sequencer
		// ---------------------------------------------------------------------
		if (p == xscroll_pipe) {
			c_reg = c_pipe1;
			gbuf_reg = gbuf_pipe1;
			gbuf_mc_flop = 1;
		}

		const uint8_t cbuf = (uint8_t)((c_reg >> 8) & 0x0F);
		const bool mc_char = (vmode11_pipe & 0x08) || (cbuf & 0x08);
		if (vmode16_pipe2) {
			if (mc_char) { if (gbuf_mc_flop) gbuf_pixel_reg = gbuf_reg >> 6; }
			else         gbuf_pixel_reg = (gbuf_reg & 0x80) ? 3 : 0;
		}
		else {
			// $D023 glitch handling on MCM 0->1 (see VICE draw_graphics)
			if (mc_char) gbuf_pixel_reg = (gbuf_reg & 0x80) ? 2 : 0;
			else         gbuf_pixel_reg = (gbuf_reg & 0x80) ? 3 : 0;
		}
		const uint8_t px = gbuf_pixel_reg;
		gbuf_reg <<= 1;
		gbuf_mc_flop ^= 1;

		const bool gfx_is_fg = (px & 2) != 0;
		const uint8_t gfx_src = GFX_COLORS[vmode11_pipe | vmode16_pipe | px];

		// ---------------------------------------------------------------------
		// 2) Sprite sequencers
		// ---------------------------------------------------------------------
		int xpos = xpos0 + p;
		if (xpos >= line_px) xpos -= line_px;

		if (candidates && spr_pending) {
			for (int s = 0; s < 8; ++s) {
				const uint8_t m = (uint8_t)(1 << s);
				if ((candidates & m) && (spr_pending & m) && !(spr_active & m) && !(spr_halt & m)
					&& xpos == sprite_x_pipe[s]) {
					sbuf_expx_flops |= m;
					sbuf_mc_flops |= m;
					spr_active |= m;
				}
			}
		}

		int top_sprite = -1;
		if (spr_active) {
			uint8_t hit = 0;
			for (int s = 7; s >= 0; --s) {
				const uint8_t m = (uint8_t)(1 << s);
				if (!(spr_active & m)) continue;

				if (sbuf_reg[s] || sbuf_pixel_reg[s]) {
					if (!(spr_halt & m)) {
						if (sbuf_expx_flops & m) {
							if (spr_mc_bits & m) {
								if (sbuf_mc_flops & m) sbuf_pixel_reg[s] = (uint8_t)((sbuf_reg[s] >> 22) & 3);
								sbuf_mc_flops ^= m;
							}
							else {
								sbuf_pixel_reg[s] = (uint8_t)(((sbuf_reg[s] >> 23) & 1) << 1);
							}
							sbuf_reg[s] = (sbuf_reg[s] << 1) & 0xFFFFFF;
						}
						if (spr_expx_bits & m) sbuf_expx_flops ^= m;
						else                   sbuf_expx_flops |= m;
					}
					if (sbuf_pixel_reg[s]) { top_sprite = s; hit |= m; }
				}
				else {
					spr_active &= ~m;
				}
			}

			// Accumulate collisions; execute_cycle handles reads and IRQs
			// after all pixels in this cycle have been drawn.
			if (hit && gfx_is_fg) {
				regs[SDCOL] |= hit;
			}
			if (hit & (hit - 1)) {
				regs[SSCOL] |= hit;
			}
		}

		// ---------------------------------------------------------------------
		// 3) Border unit
		// ---------------------------------------------------------------------
		const int beam_x = beam_x0 + p;
		const bool border = (p < border_switch_pixel) ? border_state : main_border_ff;

		// ---------------------------------------------------------------------
		// 4) Output
		// ---------------------------------------------------------------------
		const int x = beam_x + 104 - x_output_offset_pixels;
		if (!y_visible || x < 0 || x >= C64_SCREEN_WIDTH) continue;

		// Color registers are resolved one pixel late (VICE draw_colors_6569):
		// a write during this cycle reaches pixels 1-7, pixel 0 still sees
		// the values from before it.
		const uint8_t* cr = (p == 0) ? color_prev : &regs[EC];
		uint8_t color;
		if (border) {
			color = cr[0];
		}
		else if (top_sprite >= 0 && !(gfx_is_fg && (spr_pri_bits & (1 << top_sprite)))) {
			switch (sbuf_pixel_reg[top_sprite]) {
			case 1:  color = cr[SPMC0 - EC]; break;
			case 2:  color = cr[SP0C - EC + top_sprite]; break;
			default: color = cr[SPMC1 - EC]; break;
			}
		}
		else {
			switch (gfx_src) {
			case K_VBUF_L:  color = (uint8_t)(c_reg & 0x0F); break;
			case K_VBUF_H:  color = (uint8_t)((c_reg >> 4) & 0x0F); break;
			case K_CBUF:    color = cbuf; break;
			case K_CBUF_MC: color = cbuf & 0x07; break;
			case K_EXT:     color = cr[B0C - EC + ((c_reg >> 6) & 3)]; break;
			case K_B0:      color = cr[B0C - EC]; break;
			case K_B1:      color = cr[B1C - EC]; break;
			case K_B2:      color = cr[B2C - EC]; break;
			default:        color = 0; break;
			}
		}
		frame_buffer[y * C64_SCREEN_WIDTH + x] = C64_PALETTE[color & 0x0F];
	}

	// ---------------------------------------------------------------------
	// End of cycle: advance the pipes
	// ---------------------------------------------------------------------
	border_state = main_border_ff;
	for (int s = 0; s < 8; ++s) sprite_x_pipe[s] = sprites[s].x;
	std::memcpy(color_prev, &regs[EC], sizeof(color_prev));

	c_pipe1 = c_pipe0;
	gbuf_pipe1 = gbuf_pipe0;

	// Graphics only enter the sequencer in the 40 visible columns and outside
	// the vertical border; c-data only moves there too (it is 0 in idle state).
	if (vis_en && !vertical_border_ff) {
		gbuf_pipe0 = g_data;
		c_pipe0 = c_data;
		xscroll_pipe = regs[CR2] & 0x07;
	}
	else {
		gbuf_pipe0 = 0;
	}

	draw_ci = cycle_table[cycle];
	draw_cycle = cycle;
}

// -----------------------------------------------------------------------------
// Border Logic
// -----------------------------------------------------------------------------

// Vertical border, as VICE does it: the comparisons run every cycle against the
// current raster line. The top match (with DEN) opens the border at once; the
// bottom match only arms set_vborder, which takes effect at the next line start
// or at the left border check in check_border_horizontal(). Exact matches only, so RSEL
// changes that skip a comparison line leave the flip-flop alone (open border).
void VIC_II::check_border_vertical() {
	const bool rsel = (regs[CR1] & 0x08) != 0; // 0=24 rows, 1=25 rows
	const bool den  = (regs[CR1] & 0x10) != 0;

	if (raster_y == (rsel ? 51 : 55) && den) { vertical_border_ff = false; set_vborder = false; }
	if (raster_y == (rsel ? 251 : 247))      set_vborder = true;
	if (cycle == 1)                          vertical_border_ff = set_vborder;
}

// Horizontal border, as VICE check_hborder does it: the left check runs in
// cycle 17 (CSEL=1) or 18 (CSEL=0), the right check in cycle 57 (CSEL=1) or 56
// (CSEL=0), on every chip model. CSEL is sampled in that cycle, before the
// CPU's access, so a $D016 write in the check cycle itself comes too late for
// it. That is what lets software open the side border by switching CSEL.
void VIC_II::check_border_horizontal() {
	const bool csel = (regs[CR2] & 0x08) != 0;
	const bool rsel = (regs[CR1] & 0x08) != 0;

	if (cycle == (csel ? 17 : 18)) {
		if (raster_y == (rsel ? 251 : 247)) set_vborder = true;
		vertical_border_ff = set_vborder;
		if (!vertical_border_ff) main_border_ff = false;
	}
	if (cycle == (csel ? 57 : 56)) main_border_ff = true;
}
