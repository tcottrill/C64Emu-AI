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
extern const uint32_t* C64_ACTIVE_PALETTE;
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

    // Light Pen Trigger (Called by CIA/Input)
    void trigger_light_pen();

    // Core Processing
    // Returns true if a V-Sync/Frame End occurred this cycle
    bool execute_cycle();

    // CPU Stun Signal (BA = Bus Available)
    // If false, CPU read accesses must wait (RDY line logic)
    bool is_ba_low() const { return ba_low; }

    // Helpers for Debugging
    uint16_t get_raster() const { return raster_y; }
    uint16_t get_cycle() const { return raster_x; }


private:
    // Internal Sprite Unit State
    struct SpriteUnit {
        uint16_t x;             // 9-bit X (includes MSB from $d010 when latched)
        uint8_t  y;             // Y coordinate
        uint8_t  tile;          // Current sprite pointer (MP)
        uint8_t  tile_next;     // Latched pointer fetched at end-of-line (used for sprites 0-2 timing)
        uint8_t  color;         // Color index
        bool     enable;        // Enabled flag
        bool     y_expand;      // Y expansion enable ($d017)
        bool     x_expand;      // X expansion enable ($d01d)
        bool     multicolor;    // Multicolor enable ($d01c)
        bool     priority;      // Priority (0=front, 1=behind foreground)

        // Internal sequencer state (Bauer-style)
        uint32_t shift_register; // 24-bit shifter (we also mirror into pattern_data)
        uint32_t pattern_data;   // 24-bit line data (3 bytes)
        uint8_t  mc;             // MOB data counter (6-bit)
        uint8_t  mc_base;        // MOB data counter base (6-bit)
        bool     display;        // Display enabled (stays true until DMA ends)
        bool     dma;            // DMA active
        bool     expand_ff;      // "advance line" flip-flop (Bauer)
    };

    // Register File
    uint8_t regs[0x40];

    // Timing & Coordinates
    int raster_x;       // Cycle within line (0-62 PAL, 0-64 NTSC)
    int raster_y;       // Current Scanline
    int raster_irq;     // IRQ Target Line (9-bit)
    bool is_pal;
    int cycles_per_line;
    int lines_per_frame;

    // Internal State Machine Registers (Christian Bauer Notation)
    uint16_t vc;        // Video Counter (10-bit)
    uint16_t vc_base;   // Video Counter Base (10-bit)
    uint8_t  rc;        // Row Counter (3-bit)
    uint16_t vmli;      // Video Matrix Line Index (0-39)

    // Flags
    bool     bad_line;          // Bad Line Condition active
    bool     bad_line_enable;   // Bad Line allowed range
    bool     display_state;     // True = fetching G-data, False = Idle
    bool     idle_state;        // Idle bus fetch state
    bool     ba_low;            // Bus Available Low (Stuns CPU)

    // Graphics Pipeline Buffers
    uint16_t c_data;            // Character code buffer (12-bit including color RAM)
    uint8_t  g_data;            // Graphics data buffer (8-bit pixel data)
    uint8_t  gfx_shift;         // Graphics Shift Register (not strictly needed if drawing 8px/cycle, but good for accuracy)
    uint16_t line_buffer[40];   // Internal line buffer (12-bit: 8-bit char + 4-bit color)


    // Border Unit
    bool main_border_ff;        // Main Border Flip-Flop
    bool vertical_border_ff;    // Vertical Border Flip-Flop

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
    void fetch_sprite(int num, int step); // P-Access (Pointer) and S-Access (Data)

    // Mode Decoding Helpers
    uint32_t get_pixel_color(uint8_t pix, uint16_t c_val, uint8_t bg_src);

    // Hardware Border Logic (rules 2/3; rules 1/4/5/6 are in draw_pixel)
    void check_border_vertical();
};

