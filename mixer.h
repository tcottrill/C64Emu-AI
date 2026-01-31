#pragma once

// -----------------------------------------------------------------------------
// Audio Mixer System - XAudio2 Based
// High-performance audio playback and mixing engine for game applications.
// Provides sample loading, playback, streaming, resampling, and volume/pan
// control using the Microsoft XAudio2 API. Supports both direct voice playback
// and software-mixed PCM channels with optional looping and streaming modes.
//
// Features:
//   - Load and manage multiple audio samples (WAV, PCM) from memory buffers.
//   - Play, stop, pause, and resume audio with per-channel control.
//   - Real-time volume, pan, and frequency adjustment.
//   - Software mixer for low-level control and streaming support.
//   - Integrated resampling for 8-bit and 16-bit audio.
//   - Thread-safe operation using mutex locking.
//   - Export samples to WAV format buffers.
//
// Dependencies:
//   - Microsoft XAudio2
//   - WAV loading/resampling helpers
//   - Logging utilities
//
// Note: This version uses buffer-based I/O - the caller is responsible for
// reading/writing files using their own file utilities.
//
// License:
//   This program is free software: you can redistribute it and/or modify
//   it under the terms of the GNU General Public License as published by
//   the Free Software Foundation, either version 3 of the License, or
//   (at your option) any later version.
//
//   This program is distributed in the hope that it will be useful,
//   but WITHOUT ANY WARRANTY; without even the implied warranty of
//   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
//   GNU General Public License for more details.
//
//   You should have received a copy of the GNU General Public License
//   along with this program. If not, see <https://www.gnu.org/licenses/>.
//
// -----------------------------------------------------------------------------

// Note for ME: This is the FULL INTEGER version of this code, 8/15/25
// Updated: Buffer-based I/O version - no direct file dependencies

#ifndef MIXER_H
#define MIXER_H

#include <string>
#include <cstdint>
#include <xaudio2.h>
#include <memory>
#include <vector>
#include <thread>
#include <condition_variable>
#include <atomic>
#include <algorithm>
#include <cmath>


// Convert legacy 0..255 values to 0..100 percent (rounded).
static inline int Volume255ToPercent(int v255)
{
	v255 = std::clamp(v255, 0, 255);
	// +127 for rounding when dividing by 255
	return (v255 * 100 + 127) / 255;
}

// Game-friendly curve: 0..100% slider -> linear gain for XAudio2.
// - Very quiet near the bottom (fast drop to ~-80 dB).
// - Smooth, perceptual mid (50% ? -6 dB).
// - 100% = 0 dB, 0% ? -80 dB.
//
// Implementation:
//   0..5%   -> quadratic ramp in dB from -80 dB up to -12 dB
//   5..100% -> linear in dB from -12 dB up to 0 dB
static inline float VolumePercentToLinear(int percent)
{
	percent = std::clamp(percent, 0, 100);
	const float x = percent / 100.0f;
	float dB;

	if (x <= 0.05f) {
		// 0..0.05 -> -80..-12 dB (quadratic makes the very-low range feel controllable)
		const float y = x / 0.05f;           // 0..1
		dB = -80.0f + 68.0f * (y * y);       // hits -12 dB at 5%
	}
	else {
		// 0.05..1.0 -> -12..0 dB (linear in dB gives ~ -6 dB around the mid)
		const float y = (x - 0.05f) / 0.95f; // 0..1
		dB = -12.0f + 12.0f * y;             // -12 dB at 5%, 0 dB at 100%
	}

	// Convert dB -> linear amplitude for XAudio2
	return std::pow(10.0f, dB / 20.0f);
}

// Enum for sound state
enum class SoundState {
	Null,
	Loaded,
	Playing,
	Stopped,
	PCM,
	Stream
};

// Represents a playback channel
struct CHANNEL {
	IXAudio2SourceVoice* voice = nullptr;
	XAUDIO2_BUFFER buffer = {};
	SoundState state = SoundState::Stopped;
	unsigned int pos = 0;
	int loaded_sample_num = -1;
	int id = 0;
	int looping = 0;
	double vol = 1.0;
	int stream_type = 0;
	bool isAllocated = false;
	bool isPlaying = false;
	bool isReleased = false;
	int frequency = 0;
	int volume = 255;
	int pan = 128;
};

// Represents a loaded audio sample
struct SAMPLE {
	WAVEFORMATEX fx = {};

	uint32_t sampleCount = 0;
	uint32_t dataSize = 0;
	SoundState state = SoundState::Null;
	int num = -1;
	std::string name;

	std::unique_ptr<uint8_t[]> data8;    // 8-bit PCM data
	std::unique_ptr<int16_t[]> data16;   // 16-bit PCM data
	void* buffer = nullptr;              // Pointer to active buffer (either data8 or data16)
};
/*
Volume setting notes:
If you already have 0-255:
sample_set_volume(ch, vol255);
If a UI gives 0-100:
sample_set_volume(ch, VolPercentToByte(uiPercent));
*/
// Byte (0..255) -> linear gain, routed through the existing percent curve.
// This preserves the loudness taper while moving call sites to 0..255.
inline float VolumeByteToLinear(int vol255) noexcept
{
	const int v = std::clamp(vol255, 0, 255);
	// Round to nearest percent (0..100), then reuse the existing curve.
	const int percent = (v * 100 + 127) / 255;
	return VolumePercentToLinear(percent);
}

// helper to map 0..100 -> 0..255 and forward
inline int VolPercentToByte(int percent) noexcept {
	percent = std::clamp(percent, 0, 100);
	return (percent * 255 + 50) / 100; // round-to-nearest
}

inline int VolByteToPercent(int vol255) noexcept {
	return std::clamp((vol255 * 100 + 127) / 255, 0, 100);
}

//Main Audio Mixer volume controls
float mixer_get_master_volume();
void mixer_set_master_volume(int volume);
// Master volume: 
// Optional convenience wrapper if you want a 0..255 version without touching callers:
inline void mixer_set_master_volume_255(int vol255) {
	const int percent = std::clamp((vol255 * 100 + 127) / 255, 0, 100);
	mixer_set_master_volume(percent);  // existing function
}

// Mixer core functions
int mixer_init(int rate, int fps);
// Just signals the audio thread to process
void mixer_update();
// Shutdown
void mixer_end();

// -----------------------------------------------------------------------------
// mixer_upload_sample16
// Replace/initialize a sample's PCM with mono/stereo 16-bit data and format.
// Allocates/reallocates internal storage as needed.
// Returns 0 on success, -1 on failure.
//
// Parameters:
//   samplenum - index into the mixer sample registry (the same value used by sample_start)
//   pcm       - pointer to interleaved 16-bit PCM
//   frames    - number of frames (samples per channel)
//   freq      - sample rate (e.g., 44100)
//   stereo    - false=mono, true=stereo
// -----------------------------------------------------------------------------
int mixer_upload_sample16(int samplenum,
	const int16_t* pcm,
	uint32_t frames,
	int freq,
	bool stereo = false);

// -----------------------------------------------------------------------------
// Sample loading from memory buffers (no file I/O)
// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
// load_sample_from_buffer
// Load a WAV sample from a memory buffer containing raw WAV file data.
// The caller is responsible for reading the file into the buffer using their
// own file I/O utilities.
//
// Parameters:
//   data           - pointer to WAV file data in memory
//   size           - size of the data buffer in bytes
//   name           - sample name for identification/logging (optional, can be nullptr
//                    or empty string - will auto-generate "sample_N" if not provided)
//   force_resample - if true, resample to system frequency on load (default: true)
//
// Returns:
//   Sample ID on success (>= 0), -1 on failure
// -----------------------------------------------------------------------------
int load_sample_from_buffer(const uint8_t* data, size_t size, const char* name = nullptr, bool force_resample = true);

// -----------------------------------------------------------------------------
// save_sample_to_buffer
// Export a loaded sample to a WAV file format buffer.
// The caller is responsible for writing the buffer to disk using their
// own file I/O utilities.
//
// Parameters:
//   samplenum  - sample ID to export
//   out_buffer - output vector that will receive the WAV file data
//
// Returns:
//   true on success, false on failure
// -----------------------------------------------------------------------------
bool save_sample_to_buffer(int samplenum, std::vector<uint8_t>& out_buffer);

// Sample playback control
void sample_stop(int chanid);
void sample_start(int chanid, int samplenum, int loop);
void sample_set_position(int chanid, int pos);
void sample_set_volume(int chanid, int volume);
int sample_get_volume(int chanid);
void sample_set_freq(int chanid, int freq);
int sample_get_freq(int chanid);
void sample_set_pan(int chanid, int pan);
int sample_get_pan(int chanid);
int sample_playing(int chanid);
void sample_end(int chanid);

// Mixer streaming
void sample_start_mixer(int chanid, int samplenum, int loop);
void sample_stop_mixer(int chanid);
void sample_end_mixer(int chanid);

// Streaming functions
int create_sample(int bits, bool is_stereo, int freq, int len, const std::string& name);
void stream_start(int chanid, int stream, int bits, int frame_rate, bool stereo);
void stream_start(int chanid, int stream, int bits, int frame_rate);
void stream_stop(int chanid, int stream);
void stream_update(int chanid, short* data);
void stream_update(int chanid, unsigned char* data);

// Xaudio2 Function Headers:
HRESULT xaudio2_init(int rate, int fps);
HRESULT xaudio2_update(BYTE* buffera, DWORD bufferLength);
void xaudio2_stop();
BYTE* GetNextBuffer();

// Wav File Loader Header:
int WavLoadFileInternal(unsigned char* buffer, int fileSize, SAMPLE* audioFile);

// Resampling functions
void resample_wav_8(SAMPLE* sample, int new_freq);
void resample_wav_16(SAMPLE* sample, int new_freq, bool use_cubic = true);

#ifdef USE_VUMETER
void mixer_get_vu(float* left, float* right);
void mixer_reset_vu();
#endif

double dBToAmplitude(double db);

// -----------------------------------------------------------------------------
// adjust_volume_dB
// In-place volume adjust on 16-bit PCM by a dB amount. Clamps to int16.
//
// Parameters:
//   samples     - pointer to 16-bit PCM samples (mono or interleaved; unchanged)
//   num_samples - number of 16-bit sample values (not frames)
//   dB          - gain in decibels (positive to boost, negative to cut)
// -----------------------------------------------------------------------------
void adjust_volume_dB(int16_t* samples, size_t num_samples, float dB);

// -----------------------------------------------------------------------------
// linear_interpolation_8    (DEFAULT PATH FOR 8-BIT PCM)
// Endpoint-aligned linear resampler for unsigned 8-bit PCM. No allocation.
//
// Parameters:
//   input        - pointer to 8-bit PCM (unsigned)
//   input_size   - number of input samples
//   output       - destination buffer
//   output_size  - number of output samples to generate
// -----------------------------------------------------------------------------
// OLD ORDER: (input, output, input_size, output_size)
void linear_interpolation_8(const uint8_t* input,
	uint8_t* output,
	int input_size,
	int output_size);
// -----------------------------------------------------------------------------
// lowpass_postfilter_16
// Optional light 5-tap low-pass postfilter for upsampled 16-bit PCM.
// Helpful to reduce imaging after upsampling. In-place.
//
// Parameters:
//   data    - pointer to 16-bit PCM (mono or interleaved acceptable)
//   samples - number of samples
// -----------------------------------------------------------------------------
void lowpass_postfilter_16(int16_t* data, int32_t samples);

// ============================== OPTIONAL WRAPPERS =============================
// These allocate with new[] and call the *_into() defaults under the hood.
// Use only when you explicitly want the function to allocate for you.
// ============================================================================

// -----------------------------------------------------------------------------
// linear_interpolation_16
// Allocating wrapper. Computes output length from ratio, allocates with new[],
// then calls linear_interpolation_16_into.
// NOTE: These operate on a single PCM stream (mono or deinterleaved). For
// interleaved stereo, resample L and R separately (per-channel).
//
// Parameters:
//   input_data     - pointer to 16-bit PCM samples
//   input_samples  - number of input samples
//   output_data    - [out] receives newly-allocated buffer (new[])
//   output_samples - [out] number of output samples
//   ratio          - output_rate / input_rate (e.g., 2.0 upsamples 22k -> 44k)
// -----------------------------------------------------------------------------
void linear_interpolation_16(const int16_t* input_data,
	int32_t input_samples,
	int16_t** output_data,
	int32_t* output_samples,
	float ratio);

// -----------------------------------------------------------------------------
// cubic_interpolation_16
// Allocating wrapper for higher-quality cubic resampling.
//
// NOTE: These operate on a single PCM stream (mono or deinterleaved). For
// interleaved stereo, resample L and R separately (per-channel).

// Parameters: same semantics as linear_interpolation_16.
// -----------------------------------------------------------------------------
void cubic_interpolation_16(const int16_t* input_data,
	int32_t input_samples,
	int16_t** output_data,
	int32_t* output_samples,
	float ratio);
// -------------------------- Non-allocating 16-bit -----------------------------
// NOTE: These operate on a single PCM stream (mono or deinterleaved). For
// interleaved stereo, resample L and R separately (per-channel).

void linear_interpolation_16_into(const int16_t* input_data,
	int32_t input_samples,
	int16_t* output_data,
	int32_t output_samples);

void cubic_interpolation_16_into(const int16_t* input_data,
	int32_t input_samples,
	int16_t* output_data,
	int32_t output_samples);

//
// WAV Filters
//

void highPassFilter(std::vector<int16_t>& audioSample, float cutoffFreq, float sampleRate);
void lowPassFilter(std::vector<int16_t>& audioSample, float cutoffFreq, float sampleRate);
// -----------------------------------------------------------------------------
// wav_filters.h
// Low-pass filter utilities for post-processing audio buffers.
// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
// design_biquad_lowpass
// Compute coefficients for a 2nd-order low-pass biquad filter
// using bilinear transform.
//
// Parameters:
//   fs   - sample rate in Hz
//   fc   - cutoff frequency in Hz
//   Q    - quality factor (default 0.707 for Butterworth)
//
// Outputs (by reference):
//   b0, b1, b2 - numerator coefficients
//   a1, a2     - denominator coefficients (a0 normalized to 1.0)
// -----------------------------------------------------------------------------
void design_biquad_lowpass(float fs, float fc, float Q,
	float& b0, float& b1, float& b2,
	float& a1, float& a2);

// -----------------------------------------------------------------------------
// biquad_lowpass_inplace_i16
// Apply a low-pass biquad filter to an array of int16_t samples in place.
//
// Parameters:
//   x       - pointer to audio buffer
//   n       - number of samples
//   fs      - sample rate in Hz
//   fc      - cutoff frequency in Hz
//   Q       - quality factor (default 0.707 for Butterworth)
//   passes  - how many times to apply the filter (default 1)
//             (more passes = steeper roll-off)
//
// Behavior:
//   - Processes samples in place.
//   - Clamps output to [-32768, 32767].
// -----------------------------------------------------------------------------
void biquad_lowpass_inplace_i16(int16_t* x, int n,
	float fs, float fc,
	float Q = 0.707f,
	int passes = 1);

// WAV SWEEP FUNCTIONS

// Forward declarations from mixer.h

void sample_set_volume(int chanid, int volume);  // 0..255 -> sets linear gain internally
int  sample_get_volume(int chanid);              // returns 0..255

void sample_set_pan(int chanid, int pan);        // 0..255, 128=center
int  sample_get_pan(int chanid);                 // returns 0..255

void sample_set_freq(int chanid, int freq_hz);   // effective voice pitch (Hz)
int  sample_get_freq(int chanid);                // base sample rate (Hz)

// -----------------------------------------------------------------------------
// wavsweep_init
// Ensures the sweep worker thread is running. Usually unnecessary to call
// explicitly because all public sweep APIs auto-init the worker.
// -----------------------------------------------------------------------------
void wavsweep_init();

// -----------------------------------------------------------------------------
// wavsweep_shutdown
// Stops the sweep worker thread and clears all active sweeps. Safe to call
// multiple times, and will also be invoked automatically at process exit.
// -----------------------------------------------------------------------------
void wavsweep_shutdown();

// -----------------------------------------------------------------------------
// _mixer_ramp_volume
// Linearly ramp channel volume to endvol over time_ms milliseconds.
// Parameters:
//   voice   - channel index
//   time_ms - duration in milliseconds (<=0 applies immediately)
//   endvol  - target volume in [0..255]
// -----------------------------------------------------------------------------
void mixer_ramp_volume(int voice, int time_ms, int endvol);

// -----------------------------------------------------------------------------
// _mixer_sweep_frequency
// Linearly sweep channel frequency to endfreq over time_ms milliseconds.
// Parameters:
//   voice    - channel index
//   time_ms  - duration in milliseconds (<=0 applies immediately)
//   endfreq  - target frequency in Hz
//
// Note:
//   Only effective for direct XAudio2 voices. Software-mixed channels ignore
//   frequency changes by design, matching the underlying mixer behavior.
// -----------------------------------------------------------------------------
void mixer_sweep_frequency(int voice, int time_ms, int endfreq);

// -----------------------------------------------------------------------------
// _mixer_sweep_pan
// Linearly sweep channel pan to endpan over time_ms milliseconds.
// Parameters:
//   voice   - channel index
//   time_ms - duration in milliseconds (<=0 applies immediately)
//   endpan  - target pan in [0..255] (128=center)
// -----------------------------------------------------------------------------
void mixer_sweep_pan(int voice, int time_ms, int endpan);

#endif // MIXER_H
