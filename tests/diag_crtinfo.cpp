// Dump a .crt's header + CHIP-packet layout so two carts can be compared.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>
#include <string>
static uint32_t be32(const uint8_t* p) { return (p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static uint16_t be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: diag_crtinfo <file.crt>\n"); return 2; }
    std::ifstream f(argv[1], std::ios::binary | std::ios::ate);
    if (!f) { std::printf("open fail\n"); return 2; }
    size_t n = (size_t)f.tellg(); f.seekg(0);
    std::vector<uint8_t> d(n); f.read(reinterpret_cast<char*>(d.data()), n);
    if (n < 0x40 || std::memcmp(d.data(), "C64 CARTRIDGE   ", 16) != 0) { std::printf("not a CRT\n"); return 2; }

    uint32_t hdrlen = be32(&d[16]);
    uint16_t hw = be16(&d[22]);
    std::printf("%s\n  size=%zu hdrlen=%u hwtype=%u exrom=%u game=%u name=\"%.32s\"\n",
        argv[1], n, hdrlen, hw, d[24], d[25], (const char*)&d[32]);

    size_t off = (hdrlen >= 0x40) ? hdrlen : 0x40;
    int nchip = 0, minb = 9999, maxb = -1, roml = 0, romh = 0, other = 0;
    size_t totaldata = 0;
    while (off + 16 <= n) {
        if (std::memcmp(&d[off], "CHIP", 4) != 0) { std::printf("  [bad CHIP marker @ %zu]\n", off); break; }
        uint32_t plen = be32(&d[off + 4]);
        uint16_t ctype = be16(&d[off + 8]);
        uint16_t bank = be16(&d[off + 10]);
        uint16_t addr = be16(&d[off + 12]);
        uint16_t sz = be16(&d[off + 14]);
        nchip++;
        if (bank < minb) minb = bank; if (bank > maxb) maxb = bank;
        if (addr == 0x8000) roml++; else if (addr == 0xA000 || addr == 0xE000) romh++; else other++;
        totaldata += sz;
        if (nchip <= 4)
            std::printf("  CHIP%-3d type=%u bank=%-3u addr=$%04X size=%u plen=%u\n",
                nchip, ctype, bank, addr, sz, plen);
        if (plen == 0) break;
        off += plen;
    }
    std::printf("  => %d CHIPs, banks %d..%d, ROML@8000=%d ROMH@A000/E000=%d other=%d, data=%zu\n",
        nchip, minb, maxb, roml, romh, other, totaldata);
    return 0;
}
