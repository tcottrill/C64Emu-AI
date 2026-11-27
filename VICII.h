#pragma once
#include <cstdint>
#include <functional>

// Internal Render Buffer Dimensions 
constexpr int C64_SCREEN_WIDTH = 384;
constexpr int C64_SCREEN_HEIGHT = 262;

// Standard Visible Window (used by Window/UI code)
//constexpr int VIC_VISIBLE_WIDTH = 403;
//constexpr int VIC_VISIBLE_HEIGHT = 284;

extern const uint32_t C64_PALETTE_PAL[16];
extern const uint32_t C64_PALETTE_NTSC[16];
extern const uint32_t* C64_PALETTE;

void C64_SetActivePalette(bool pal);


// =============================================================================
// VIC-II 6569 (PAL) / 6567R8 (NTSC) - Cycle Exact Implementation
// =============================================================================

class VIC_II {
public:
    // MOS 6567/6569 Register Map
    enum Registers {
        SP0X = 0x00, SP0Y = 0x01, SP1X = 0x02, SP1Y = 0x03,
        SP2X = 0x04, SP2Y = 0x05, SP3X = 0x06, SP3Y = 0x07,
        SP4X = 0x08, SP4Y = 0x09, SP5X = 0x0A, SP5Y = 0x0B,
        SP6X = 0x0C, SP6Y = 0x0D, SP7X = 0x0E, SP7Y = 0x0F,
        MSIGX = 0x10, CR1 = 0x11, RASTER = 0x12, LPX = 0x13,
        LPY = 0x14, SPENA = 0x15, CR2 = 0x16, SPYEX = 0x17,
        MEMPTR = 0x18, IRR = 0x19, IMR = 0x1A, SPDP = 0x1B,
        SPMC = 0x1C, SPXEX = 0x1D, SSCOL = 0x1E, SDCOL = 0x1F,
        EC = 0x20, B0C = 0x21, B1C = 0x22, B2C = 0x23, B3C = 0x24,
        SPMC0 = 0x25, SPMC1 = 0x26,
        SP0C = 0x27, SP1C = 0x28, SP2C = 0x29, SP3C = 0x2A,
        SP4C = 0x2B, SP5C = 0x2C, SP6C = 0x2D, SP7C = 0x2E
    };

    // 32-bit RGBA Output Buffer
    uint32_t frame_buffer[C64_SCREEN_WIDTH * C64_SCREEN_HEIGHT];

    // IRQ Callback to System Bus
    std::function<void(bool)> irq_callback;

    // CPU program counter, for the BA->AEC prefetch window: a c-access in the
    // first 3 cycles after BA drops reads $FF, with the color nibble taken
    // from the byte the CPU is addressing (VICE vicii_fetch_matrix).
    std::function<uint16_t()> cpu_pc_callback;

    // Optional system PLA mapping, with the full banked VIC address.
    // All graphics, matrix, pointer and sprite fetches use this path.
    std::function<uint8_t(uint16_t)> memory_read_callback;

    // Optional: true while the system PLA hides the character ROM from the
    // VIC (Ultimax cartridge). Keeps is_char_rom() in step with the mapping
    // that memory_read_callback applies.
    std::function<bool()> char_rom_hidden_callback;

    // Rendering Offsets
    int x_output_offset_pixels = 0;
    int y_output_offset_pixels = 0;

    // Construction / Setup
    VIC_II();
    void set_memory(uint8_t* ram_ptr, uint8_t* char_rom_ptr, uint8_t* color_ram_ptr);
    void set_pal(bool pal);
    void set_vic_bank(uint16_t bank);
    // New setter for both offsets
    void set_output_offsets(int x_px, int y_px) {
        x_output_offset_pixels = x_px;
        y_output_offset_pixels = y_px;
    }
    void reset();

    // CPU Interface
    uint8_t read(uint8_t reg);
    void write(uint8_t reg, uint8_t data);

    // Core Processing
    // Returns true if a V-Sync/Frame End occurred this cycle
    bool execute_cycle();

    // CPU Stun Signal (BA = Bus Available)
    // If false, CPU read accesses must wait (RDY line logic)
    bool is_ba_low() const { return ba_low; }

    // Helpers for Debugging
    uint16_t get_raster() const { return raster_y; }
    uint16_t get_cycle() const { return (uint16_t)cycle; }   // 1-based, as in VICE/Bauer


private:
    // Internal Sprite Unit State
    struct SpriteUnit {
        uint16_t x;             // 9-bit X (includes MSB from $d010 when latched)
        uint8_t  y;             // Y coordinate
        uint8_t  tile;          // Current sprite pointer (MP)
        uint8_t  color;         // Color index
        bool     enable;        // Enabled flag
        bool     y_expand;      // Y expansion enable ($d017)
        bool     x_expand;      // X expansion enable ($d01d)
        bool     multicolor;    // Multicolor enable ($d01c)
        bool     priority;      // Priority (0=front, 1=behind foreground)

        // Internal sequencer state (Bauer-style)
        uint32_t shift_register; // 24-bit s-access assembly register (3 bytes over 2 cycles)
        uint32_t pattern_data;   // 24-bit line data shown by the renderer (loaded after the 3rd byte)
        uint8_t  mc;             // MOB data counter (6-bit)
        uint8_t  mc_base;        // MOB data counter base (6-bit)
        bool     display;        // Display enabled (stays true until DMA ends)
        bool     dma;            // DMA active
        bool     expand_ff;      // "advance line" flip-flop (Bauer)
    };

    // Register File
    uint8_t regs[0x40];

    // Timing & Coordinates
    int cycle;          // Cycle within line, 1-based (1-63 PAL, 1-65 NTSC)
    int raster_y;       // Current Scanline
    int raster_irq;     // IRQ Target Line (9-bit)
    bool raster_irq_triggered; // Raster compare is edge-triggered (non-match -> match)
    bool start_of_frame;       // Last line ended; raster_y wraps to 0 in cycle 2
    bool is_pal;
    int cycles_per_line;
    int lines_per_frame;

    // Per-cycle schedule, modeled on VICE viciisc cycle_tab_pal / cycle_tab_ntsc.
    enum CycleFlags : uint16_t {
        CF_FETCH_G    = 0x0001,  // Phi1 g-access (16-55)
        CF_FETCH_C    = 0x0002,  // Phi2 c-access (15-54)
        CF_BA_FETCH   = 0x0004,  // BA low for bad-line matrix fetches (12-54)
        CF_UPDATE_VC  = 0x0008,  // 14
        CF_UPDATE_RC  = 0x0010,  // 58
        CF_UPDATE_MCB = 0x0020,  // 16
        CF_SPR_CRUNCH = 0x0040,  // 15
        CF_SPR_DMA    = 0x0080,  // PAL 55,56 / NTSC 56,57
        CF_SPR_EXP    = 0x0100,  // 56
        CF_SPR_DISP   = 0x0200,  // PAL 58 / NTSC 59
        CF_SPR_PTR    = 0x0400,  // Phi1 p-access + Phi2 s-access 0 for sprite `spr`
        CF_SPR_DATA   = 0x0800   // Phi1 s-access 1 + Phi2 s-access 2 for sprite `spr`
    };
    struct CycleInfo {
        uint16_t flags;
        uint8_t  spr;           // Sprite number for CF_SPR_PTR / CF_SPR_DATA
        uint8_t  spr_ba_mask;   // Sprites whose DMA pulls BA low in this cycle
    };
    CycleInfo cycle_table[66];  // Indexed by 1-based cycle
    void build_cycle_table();

    // Internal State Machine Registers (Christian Bauer Notation)
    uint16_t vc;        // Video Counter (10-bit)
    uint16_t vc_base;   // Video Counter Base (10-bit)
    uint8_t  rc;        // Row Counter (3-bit)
    uint16_t vmli;      // Video Matrix Line Index (0-39)

    // Flags
    bool     bad_line;          // Bad Line Condition active (re-evaluated every cycle)
    bool     allow_bad_lines;   // DEN was seen set during line $30
    bool     idle_state;        // True = idle, false = display state
    bool     ba_low;            // Bus Available Low (Stuns CPU)
    int      prefetch_cycles;   // Counts down the 3 cycles between BA low and AEC takeover
    uint8_t  clear_collisions;  // $1E/$1F was read: clear it after the next cycle's pixels
    uint8_t  last_bus_phi2;    // Value a Phi2 VIC access sees while the CPU still owns the bus

    // Graphics Pipeline Buffers
    uint16_t c_data;            // Character code buffer (12-bit including color RAM)
    uint8_t  g_data;            // Graphics data buffer (8-bit pixel data)

    // Draw pipeline (VICE vicii-draw-cycle.c). The renderer runs one cycle
    // behind the fetch logic, on the flags of the previous cycle.
    CycleInfo draw_ci;
    int       draw_cycle;
    uint8_t   gbuf_pipe0, gbuf_pipe1;    // g-data on its way to the shift register
    uint16_t  c_pipe0, c_pipe1;          // matching c-data
    uint8_t   gbuf_reg;                  // graphics shift register
    uint16_t  c_reg;                     // c-data belonging to gbuf_reg
    uint8_t   gbuf_mc_flop;
    uint8_t   gbuf_pixel_reg;
    uint8_t   xscroll_pipe;
    uint8_t   vmode11_pipe;              // ECM/BMM as seen by the sequencer (>>2)
    uint8_t   vmode16_pipe, vmode16_pipe2; // MCM, two stages

    int       sprite_x_pipe[8];          // sprite X compare values, one cycle late
    uint8_t   spr_pri_bits, spr_mc_bits, spr_expx_bits;
    uint8_t   spr_pending;               // display enabled, waiting for X match
    uint8_t   spr_active;                // shift register running
    uint8_t   spr_halt;                  // shifter frozen during the sprite's own DMA
    uint32_t  sbuf_reg[8];               // 24-bit sprite shift registers
    uint8_t   sbuf_pixel_reg[8];
    uint8_t   sbuf_expx_flops, sbuf_mc_flops;
    uint8_t   color_prev[15];            // $D020-$D02E as of the previous cycle (1-pixel color latency)
    uint8_t   reg11_delay;               // $D011 as of the previous cycle (BMM fetch latency)
    uint16_t line_buffer[64];   // Internal line buffer (12-bit: 8-bit char + 4-bit color), VMLI is 6-bit


    // Border Unit
    bool main_border_ff;        // Main Border Flip-Flop
    bool border_state;          // Border level the draw step carries from the previous cycle
    void check_border_horizontal();
    bool vertical_border_ff;    // Vertical Border Flip-Flop
    bool set_vborder;           // Bottom comparison matched: vertical border closes at the next check

    // External Memory Pointers
    uint8_t* ram;
    uint8_t* char_rom;
    uint8_t* color_ram;
    uint16_t vic_bank_addr;

    // Sprites
    SpriteUnit sprites[8];

    // Interrupt State
    bool irq_raster;
    bool irq_sprite_sprite;
    bool irq_sprite_data;
    bool irq_lightpen;

    // Internal Helper Methods
    void update_interrupts();
    // void update_memory_pointers();
    uint8_t read_byte(uint16_t addr);
    void sync_sprites_from_regs();

    // Rendering Pipeline Functions
    void draw_pixel();          // Renders 8 pixels for the current cycle
    void fetch_matrix();        // C-Access (Video Matrix + Color RAM)
    void fetch_graphics();      // G-Access (Character/Bitmap Data)
    bool is_char_rom(uint16_t addr) const;
    uint16_t g_fetch_addr(uint8_t mode, uint8_t char_code) const;
    void fetch_idle_graphics(); // G-Access in idle state ($3FFF / $39FF)
    void fetch_sprites_phi1(const CycleInfo& ci); // p-access / s-access 1
    void fetch_sprites_phi2(const CycleInfo& ci); // s-access 0 / s-access 2


    // Hardware Border Logic (rules 2/3; rules 1/4/5/6 are in draw_pixel)
    void check_border_vertical();
};

