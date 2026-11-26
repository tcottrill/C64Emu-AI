// SAVE round-trip: copy a .d64, mount the copy, KERNAL-SAVE a small file, let the
// drive flush, then re-read the copy file and confirm the new file is on disk.
// Operates only on a temp copy - never touches the source image.
#include "commodore64.h"
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
#include <fstream>

static C64System sys;

static std::vector<uint8_t> read_file(const std::string& p) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    std::vector<uint8_t> v;
    if (!f) return v;
    std::streamsize n = f.tellg(); f.seekg(0);
    v.resize((size_t)n); f.read(reinterpret_cast<char*>(v.data()), n);
    return v;
}
static int count_seq(const std::vector<uint8_t>& v, const char* s, int len) {
    int c = 0;
    for (size_t i = 0; i + len <= v.size(); ++i) {
        bool m = true;
        for (int k = 0; k < len; ++k) if (v[i + k] != (uint8_t)s[k]) { m = false; break; }
        if (m) c++;
    }
    return c;
}

static bool saved_payload_matches(const std::string& path) {
    GCRDisk disk;
    if (!disk.mount_d64(path)) return false;
    uint8_t dir[256], data[256];
    int track=18,sector=1;
    for(int links=0;track && links<683;++links) {
        if(track>35 || sector>=GCRDisk::sectors_per_track(track) || !disk.read_sector(track,sector,dir))return false;
        for(int entry=0;entry<8;++entry) {
            const int off=entry*32;
            bool name=dir[off+2]==0x82;
            for(int i=0;i<16;++i)name &= dir[off+5+i]==(i<4?(uint8_t)"TEST"[i]:0xa0);
            if(!name)continue;
            int dt=dir[off+3],ds=dir[off+4];
            if(dt<1 || dt>35 || ds>=GCRDisk::sectors_per_track(dt) || !disk.read_sector(dt,ds,data))return false;
            if(data[0]!=0 || data[1]!=19 || data[2]!=0 || data[3]!=0x20)return false;
            for(int i=0;i<16;++i)if(data[4+i]!=0xaa)return false;
            return true;
        }
        track=dir[0];sector=dir[1];
    }
    return false;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base = (argc > 1) ? argv[1] : "x64/Release";
    std::string src  = (argc > 2) ? argv[2] : "x64/Release/games/Telengard.d64";
    std::string tmp  = "tests/_save_test.d64";

    // Copy source -> temp.
    {
        std::vector<uint8_t> img = read_file(src);
        if (img.empty()) { std::printf("FAIL: cannot read %s\n", src.c_str()); return 2; }
        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
        o.write(reinterpret_cast<const char*>(img.data()), (std::streamsize)img.size());
    }
    int before = count_seq(read_file(tmp), "TEST", 4);

    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(false);
    if (argc > 3 && std::string(argv[3]) == "cycle") sys.set_cpu_cycle_accurate(true);
    if (sys.bus.drive_mode != C64Bus::DRIVE_LLE) { std::printf("LLE not active\n"); return 2; }
    if (!sys.mount_d64(tmp)) { std::printf("mount failed\n"); return 2; }
    for (int i = 0; i < 240; ++i) sys.run_frame();

    // ML at $C000: name "TEST"; fill $2000-$200F with $AA; SETNAM/SETLFS; SAVE $2000-$2010.
    const uint8_t prog[] = {
        0xA9,0x54, 0x8D,0x40,0x03,  0xA9,0x45, 0x8D,0x41,0x03,   // 'T','E'
        0xA9,0x53, 0x8D,0x42,0x03,  0xA9,0x54, 0x8D,0x43,0x03,   // 'S','T'
        0xA9,0xAA, 0xA2,0x0F,                                    // LDA #$AA ; LDX #$0F
        0x9D,0x00,0x20, 0xCA, 0x10,0xFA,                         // floop: STA $2000,X ; DEX ; BPL floop
        0xA9,0x04, 0xA2,0x40, 0xA0,0x03, 0x20,0xBD,0xFF,         // SETNAM 4,$0340
        0xA9,0x01, 0xA2,0x08, 0xA0,0x01, 0x20,0xBA,0xFF,         // SETLFS 1,8,1
        0xA9,0x00, 0x85,0xFB,  0xA9,0x20, 0x85,0xFC,             // $FB/$FC = $2000 (start)
        0xA9,0xFB, 0xA2,0x10, 0xA0,0x20, 0x20,0xD8,0xFF,         // SAVE A=$FB, end=$2010
        0x08, 0x68, 0x85,0xFE,                                   // PHP;PLA;STA $FE (carry/err)
        0xA9,0xAA, 0x85,0xFD,                                    // STA $FD done
        0x4C,0x00,0xC0                                           // spin (patched)
    };
    for (size_t i = 0; i < sizeof(prog); ++i) sys.bus.ram[0xC000 + i] = prog[i];
    uint16_t spin = 0xC000 + (uint16_t)(sizeof(prog) - 3);
    sys.bus.ram[0xC000 + sizeof(prog) - 2] = spin & 0xFF;
    sys.bus.ram[0xC000 + sizeof(prog) - 1] = spin >> 8;
    sys.bus.ram[0xFD] = 0;
    sys.cpu->set_pc(0xC000);

    bool saved = false; int save_frame = -1;
    for (int frame = 0; frame < 6000; ++frame) {
        sys.run_frame();
        if (!saved && sys.bus.ram[0xFD] == 0xAA) {
            saved = true; save_frame = frame;
            std::printf("SAVE returned at frame %d  carry=%d (err if 1)\n", frame, sys.bus.ram[0xFE] & 1);
        }
        // After SAVE, wait for the motor to spin down (flush_to_file fires on motor-off).
        if (saved && frame > save_frame + 30 && !sys.bus.drive_lle.motor_on()) {
            std::printf("motor off at frame %d -> flushed\n", frame);
            break;
        }
    }
    if (!saved) { std::printf("FAIL: SAVE never returned\n"); std::remove(tmp.c_str()); return 1; }

    int after = count_seq(read_file(tmp), "TEST", 4);
    int aablk = count_seq(read_file(tmp), "\xAA\xAA\xAA\xAA\xAA\xAA\xAA\xAA", 8);
    std::printf("\"TEST\" in image: before=%d after=%d ; $AA-block present=%s\n",
        before, after, aablk > 0 ? "yes" : "no");
    const bool payload_ok=saved_payload_matches(tmp);
    std::printf("Directory entry, load address and all 16 saved bytes: %s\n",payload_ok?"match":"FAIL");
    bool ok = !(sys.bus.ram[0xFE]&1) && (after > before) && payload_ok;
    std::printf(ok ? "RESULT: SAVE round-trip OK\n" : "RESULT: FAIL - file not written\n");
    std::remove(tmp.c_str());
    return ok ? 0 : 1;
}
