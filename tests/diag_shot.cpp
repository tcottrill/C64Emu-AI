// Boot to READY (optionally type a line), run N frames and dump the VIC frame
// buffer as raw 32-bit pixels (384x262, 0xAARRGGBB) for a visual check.
// Usage: diag_shot.exe [base] [out.raw] [frames] [pal]
#include "commodore64.h"
#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string out  = (argc > 2) ? argv[2] : "shot.raw";
    int frames = (argc > 3) ? std::atoi(argv[3]) : 200;
    bool pal = (argc > 4) && std::string(argv[4]) == "pal";

    static C64System sys;
    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(pal);
    for (int i = 0; i < frames; ++i) sys.run_frame();

    FILE* f = std::fopen(out.c_str(), "wb");
    if (!f) return 2;
    std::fwrite(sys.bus.get_frame_buffer(), 4, C64_SCREEN_WIDTH * C64_SCREEN_HEIGHT, f);
    std::fclose(f);
    std::printf("wrote %s\n", out.c_str());
    return 0;
}
