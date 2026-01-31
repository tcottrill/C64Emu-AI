#pragma once
#include <cstdint>

// =============================================================================
// SID 6581/8580 Sound Interface Device - reSID-Accurate Implementation
// =============================================================================
//
// Key accuracy improvements over typical implementations:
// - Correct envelope generator timing with hardware-measured rate periods
// - Exponential counter with exact hardware thresholds (93,54,26,14,6,0)  
// - Combined waveform tables approximating chip-measured behavior
// - Proper noise LFSR with correct bit extraction
// - State-variable filter with 6581 nonlinear distortion
// - Voice 3 disconnect feature
// - Nonlinear volume DAC for accurate digi playback
// =============================================================================

class SID_6581 {
public:
    SID_6581();
    void reset();

    uint8_t read(uint8_t reg);
    void write(uint8_t reg, uint8_t data);
    int16_t clock();

    // Configuration
    void set_clock_hz(uint32_t hz);
    void set_potentiometers(uint8_t x, uint8_t y) { pot_x = x; pot_y = y; }

private:
    // ==========================================================================
    // Envelope States
    // ==========================================================================
    enum EnvState {
        ENV_ATTACK,
        ENV_DECAY_SUSTAIN,
        ENV_RELEASE
    };

    // ==========================================================================
    // Voice Structure
    // ==========================================================================
   // ==========================================================================
    // Voice Structure
    // ==========================================================================
    struct Voice {
        // Registers (directly from SID writes)
        uint16_t freq;           // Oscillator frequency (16-bit)
        uint16_t pulse;          // Pulse width (12-bit)
        uint8_t  ctrl;           // Control register
        uint8_t  ad;             // Attack/Decay register
        uint8_t  sr;             // Sustain/Release register

        // Oscillator state
        uint32_t accumulator;    // 24-bit phase accumulator
        uint32_t shift_register; // 23-bit noise LFSR
        bool     sync_dest;      // Sync signal received

        // Envelope state
        EnvState env_state;      // Current ADSR phase
        uint8_t  env_vol;        // 8-bit envelope counter (0-255)

        // reSID-specific Envelope Generator State
        uint16_t rate_counter;   // 16-bit rate counter (Counts UP)
        uint16_t rate_period;    // Current rate period from table
        uint8_t  exponential_counter;  // Counts exponential steps
        uint8_t  exp_period;     // Current exponential counter period
        bool     hold_zero;      // "Frozen at zero" flag

        // Cached ADSR values
        uint8_t  attack;
        uint8_t  decay;
        uint8_t  sustain;
        uint8_t  release;
    };

    // ==========================================================================
    // Internal State
    // ==========================================================================
    uint8_t regs[32];           // Register shadow
    Voice voices[3];            // Three voices

    // Filter state
    uint16_t cutoff;            // 11-bit cutoff frequency
    uint8_t  res_filt;          // Resonance and voice filter routing
    uint8_t  mode_vol;          // Filter mode and master volume
    int32_t  f_low;             // Lowpass integrator output
    int32_t  f_band;            // Bandpass integrator output
    int32_t  f_high;            // Highpass output (computed)

    // Output state
    int32_t prev_sid_output;    // For DC blocker
    int32_t prev_filtered_output;

    // External inputs
    uint8_t pot_x;
    uint8_t pot_y;

    // ==========================================================================
    // Internal Methods
    // ==========================================================================
    uint32_t wave_calc(int v);      // Waveform generation
    void     envelope_calc(int v);  // Envelope processing
    int16_t  filter_calc(int16_t input);  // Filter processing
    void     init_tables();         // Initialize lookup tables

    // ==========================================================================
    // Static Lookup Tables
    // ==========================================================================

    // Envelope rate counter periods (hardware-measured)
    static const uint16_t rate_period_table[16];

    // Sustain level expansion (4-bit to 8-bit)
    static const uint8_t sustain_level_table[16];

    // Combined waveform tables (chip-measured behavior)
    // 4096 entries = 12-bit accumulator top bits
    static uint16_t wave_tri_saw[4096];    // Triangle + Sawtooth
    static uint16_t wave_pulse_saw[4096];  // Pulse + Sawtooth
    static uint16_t wave_pulse_tri[4096];  // Pulse + Triangle
    static uint16_t wave_all[4096];        // Pulse + Saw + Triangle

    // Nonlinear volume tables (6581 DAC characteristic)
    static uint16_t master_volume_table[16];
    static uint16_t mixer_DC_table[16];

    // Filter cutoff frequency table (6581 nonlinear response)
    static float cutoff_ratio_table[2048];
};

