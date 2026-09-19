// Digi/speech capture: LLE-load a disk, start the game with fire, and record the
// SID stream. Prints per-frame min/max/clip statistics once audio gets busy and
// writes the whole capture as a 16-bit mono WAV for inspection.
// Usage: diag_speech.exe [base] [d64] [wav] [frames] [pal]
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

static void type_str(C64System& sys, const char* s) {
    while (*s) {
        int n = 0;
        for (; n < 10 && s[n]; ++n) sys.bus.ram[0x0277 + n] = (uint8_t)s[n];
        sys.bus.ram[0x00C6] = (uint8_t)n;
        s += n;
        for (int f = 0; f < 25; ++f) sys.run_frame();
    }
}

static void write_wav(const std::string& path, const std::vector<int16_t>& pcm, uint32_t rate) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    uint32_t bytes = (uint32_t)(pcm.size() * 2), u32; uint16_t u16;
    std::fwrite("RIFF", 1, 4, f); u32 = 36 + bytes; std::fwrite(&u32, 4, 1, f);
    std::fwrite("WAVEfmt ", 1, 8, f); u32 = 16; std::fwrite(&u32, 4, 1, f);
    u16 = 1; std::fwrite(&u16, 2, 1, f); u16 = 1; std::fwrite(&u16, 2, 1, f);
    std::fwrite(&rate, 4, 1, f); u32 = rate * 2; std::fwrite(&u32, 4, 1, f);
    u16 = 2; std::fwrite(&u16, 2, 1, f); u16 = 16; std::fwrite(&u16, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    std::fclose(f);
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string d64  = (argc > 2) ? argv[2] : "x64/Release/games/Impossible Mission (1984)(Epyx).d64";
    std::string wav  = (argc > 3) ? argv[3] : "speech.wav";
    int frames = (argc > 4) ? std::atoi(argv[4]) : 6000;
    bool pal = (argc > 5) && std::string(argv[5]) == "pal";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(pal);
    if (!sys.mount_d64(d64)) { std::printf("FAIL: mount\n"); return 2; }

    for (int i = 0; i < 300; ++i) sys.run_frame();
    type_str(sys, "LOAD\"*\",8,1\r");

    int load_frames = 0, warp_frames = 0;
    // Wait for the load to finish (back at the KERNAL input loop, motor off), then RUN.
    // A disk that auto-starts never returns here; the timeout just falls through.
    for (int i = 0; i < 9000; ++i) {
        sys.run_frame();
        load_frames++; if (sys.bus.drive_active()) warp_frames++;
        uint16_t pc = sys.cpu->get_pc();
        if (i > 200 && !sys.bus.drive_lle.motor_on() && pc >= 0xE5C0 && pc <= 0xE5E0) {
            std::printf("load done after %d frames; drive_active (auto-warp) in %d of %d\n", i, warp_frames, load_frames);
            type_str(sys, "RUN\r");
            break;
        }
    }

    std::vector<int16_t> pcm;
    size_t per_frame = 0;
    for (int frame = 0; frame < frames; ++frame) {
        bool press = (frame % 140) < 30;
        sys.set_joystick_button(2, C64Joystick::JOY_FIRE, press);
        sys.run_frame();

        const auto& ab = sys.bus.audio_buffer;
        if (ab.size() > per_frame) per_frame = ab.size();
        int mn = 32767, mx = -32768, clip = 0; long long sum = 0; long long tv = 0;
        for (size_t i = 0; i < ab.size(); ++i) {
            int s = ab[i];
            if (s < mn) mn = s; if (s > mx) mx = s;
            if (s >= 32700 || s <= -32700) clip++;
            sum += s;
            if (i) { int d = s - ab[i - 1]; tv += d < 0 ? -d : d; }
        }
        pcm.insert(pcm.end(), ab.begin(), ab.end());
        if (frame % 250 == 0)
            std::printf("-- f%5d PC=$%04X motor=%d trk=%d n=%zu min=%d max=%d tv=%lld\n", frame, sys.cpu->get_pc(),
                sys.bus.drive_lle.motor_on() ? 1 : 0, sys.bus.drive_lle.disk_track(), ab.size(), mn, mx,
                ab.empty() ? 0 : tv / (long long)ab.size());
        // "Busy" = lots of sample-to-sample movement (digi playback).
        if (!ab.empty() && (tv / (long long)ab.size()) > 60)
            std::printf("f%5d t=%6.2fs min=%6d max=%6d mean=%6lld clip=%3d tv=%5lld PC=$%04X motor=%d\n",
                frame, pcm.size() / (double)(per_frame * (pal ? 50 : 60)), mn, mx,
                sum / (long long)ab.size(), clip, tv / (long long)ab.size(),
                sys.cpu->get_pc(), sys.bus.drive_active() ? 1 : 0);
    }
    uint32_t rate = (uint32_t)(per_frame * (pal ? 50 : 60));
    write_wav(wav, pcm, rate);
    std::printf("wrote %s: %zu samples, ~%u Hz\n", wav.c_str(), pcm.size(), rate);
    return 0;
}
