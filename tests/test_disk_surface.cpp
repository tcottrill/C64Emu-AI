#include "microtest.h"
#include "gcr_disk.h"
#include <fstream>
#include <vector>
#include <cstdio>

static void put32(std::vector<uint8_t>& d, size_t p, uint32_t n) {
    for (int i=0;i<4;++i) d[p+i]=(uint8_t)(n>>(8*i));
}
static std::vector<uint8_t> fixture(bool variable) {
    std::vector<uint8_t> d(20+2+64+16,0);
    const char* sig="GCR-1541";
    for(int i=0;i<8;++i)d[i]=sig[i];
    d[9]=1; d[10]=64; put32(d,12,20); put32(d,16,variable?86:3);
    d[20]=64;
    const uint8_t stable[]={0x55,0x56,0x59,0x5a};
    for(int i=0;i<64;++i)d[22+i]=stable[i%4]; // no weak (long zero) regions
    // First byte in bits 7:6, then 5:4, 3:2, 1:0 (G64 specification).
    for(int i=86;i<102;++i)d[i]=0x1b; // 0,1,2,3 repeating
    return d;
}
static void save(const char* path,const std::vector<uint8_t>& d) {
    std::ofstream f(path,std::ios::binary); f.write((const char*)d.data(),d.size());
}
static void run_all() {
    const char* path="tests/_surface.g64";
    const char* bad="tests/_surface_bad.g64";
    auto data=fixture(true); save(path,data);
    GCRDisk d; CHECK(d.mount_d64(path)); d.set_track(1);
    int elapsed=0;
    for(int b=0;b<8;++b) {
        int n=0; do { ++n; } while(!d.tick_surface() && n<100);
        CHECK_EQ(n,32-2*(b%4)); CHECK_EQ(d.current_byte(),data[22+b]); elapsed+=n;
    }
    // A rejected malformed speed map must not replace the mounted disk/path.
    auto broken=data; put32(broken,16,0xfffffff0); save(bad,broken);
    CHECK(!d.mount_d64(bad)); CHECK(d.mounted());
    for(int n=0;n<32;++n)d.tick_surface();
    CHECK_EQ(d.current_byte(),data[22+8]);
    // Raw G64 writes survive reopening, without rewriting speed metadata.
    d.write_byte_at_head(0xa5); d.flush_track(); CHECK(d.dirty());
    CHECK(d.flush_to_file()); CHECK(!d.dirty());
    GCRDisk reopened; CHECK(reopened.mount_d64(path)); reopened.set_track(1);
    for(int b=0;b<=8;++b) { int n=0; while(!reopened.tick_surface() && ++n<100){} }
    CHECK_EQ(reopened.current_byte(),0xa5);
    std::ifstream f(path,std::ios::binary); std::vector<uint8_t> after((std::istreambuf_iterator<char>(f)),{});
    f.close();
    data[22+8]=0xa5; CHECK(after==data);
    // Read divider changes must not slow down the rotating medium.
    auto rotation=fixture(false);rotation[22+20]=rotation[22+21]=0xff;rotation[22+22]=0x52;
    save(path,rotation); GCRDisk slow,normal;
    CHECK(slow.mount_d64(path)); CHECK(normal.mount_d64(path));
    slow.set_track(1); normal.set_track(1); slow.set_density(0); normal.set_density(3);
    for(int n=0;n<416;++n) { slow.tick_surface(); normal.tick_surface(); }
    slow.set_density(3);
    // The receiver may be misaligned after a density mismatch, but the next
    // sync/payload must arrive at the same physical time in both drives.
    bool synced=false,payload=false;
    for(int n=0;n<8*26;++n) {
        bool sr=slow.tick_surface(),nr=normal.tick_surface();
        if(normal.sync_active())synced=true;
        if(synced){CHECK_EQ(slow.sync_active(),normal.sync_active());CHECK_EQ(sr,nr);}
        if(synced && nr){CHECK_EQ(slow.current_byte(),normal.current_byte());payload|=normal.current_byte()==0x52;}
    }
    CHECK(synced);CHECK(payload);
    // Writing is clocked by the drive divider, including formatting a track
    // whose previous recording used a different density.
    auto old=fixture(false); put32(old,16,0); save(path,old);
    GCRDisk writer; CHECK(writer.mount_d64(path));writer.set_track(1);writer.set_density(3);
    for(int b=0;b<4;++b) {
        int count=0; do { ++count; } while(!writer.tick_surface(true) && count<100);
        CHECK_EQ(count,26);writer.write_byte_at_head((uint8_t)(0xa0+b));
    }
    writer.flush_track(); CHECK(writer.flush_to_file());
    std::ifstream wf(path,std::ios::binary); std::vector<uint8_t> written((std::istreambuf_iterator<char>(wf)),{});
    wf.close();
    for(int b=0;b<4;++b)CHECK_EQ(written[22+b],0xa0+b);
    // Those four bytes now carry zone 3 and the rest of the track zone 0: the
    // mixed map needs a speed block, which is appended to the image.
    CHECK_EQ(written.size(),old.size()+16);                 // ceil(64 / 4) block bytes
    CHECK_EQ(written[16]|(written[17]<<8),(int)old.size()); // table entry -> the new block
    CHECK_EQ(written[old.size()],0xff);                     // bytes 0-3: zone 3
    CHECK_EQ(written[old.size()+1],0x00);                   // bytes 4-7: zone 0
    { GCRDisk mixed; CHECK(mixed.mount_d64(path)); }         // and the image still mounts

    // A track rewritten at another density reads back at that density, in
    // this session and after the image is saved and reopened.
    save(path,old);
    std::vector<uint8_t> pattern(64);
    const uint8_t stable_bytes[]={0x55,0x56,0x59,0x5a};
    for(int i=0;i<64;++i)pattern[i]=stable_bytes[i%4];
    pattern[0]=pattern[1]=0xff;pattern[2]=0x52;              // SYNC, then a marker byte
    auto read_after_sync=[&](GCRDisk& disk) {
        std::vector<uint8_t> got;bool synced=false;
        for(int c=0;c<3*64*26 && got.size()<12;++c) {
            const bool ready=disk.tick_surface();
            if(disk.sync_active()){synced=true;got.clear();}
            else if(synced && ready)got.push_back(disk.current_byte());
        }
        return got;
    };
    GCRDisk rewrite; CHECK(rewrite.mount_d64(path));rewrite.set_track(1);rewrite.set_density(3);
    for(int b=0;b<64;++b) {
        int count=0; do { ++count; } while(!rewrite.tick_surface(true) && count<100);
        rewrite.write_byte_at_head(pattern[b]);
    }
    auto got=read_after_sync(rewrite);
    CHECK_EQ(got.size(),12u);
    for(size_t i=0;i<got.size();++i)CHECK_EQ(got[i],pattern[2+i]);
    rewrite.flush_track(); CHECK(rewrite.flush_to_file());
    std::ifstream rf(path,std::ios::binary); std::vector<uint8_t> saved((std::istreambuf_iterator<char>(rf)),{});
    rf.close();
    CHECK_EQ(saved.size(),old.size());                       // one zone for the whole track:
    CHECK_EQ(saved[16],3);                                   // just the table entry changes
    GCRDisk again; CHECK(again.mount_d64(path));again.set_track(1);again.set_density(3);
    got=read_after_sync(again);
    CHECK_EQ(got.size(),12u);
    for(size_t i=0;i<got.size();++i)CHECK_EQ(got[i],pattern[2+i]);
    // Some images alias the same track data from two half-track entries.
    auto alias=fixture(false);alias.insert(alias.begin()+20,8,0);
    alias[9]=2;put32(alias,12,28);put32(alias,16,28);put32(alias,20,3);put32(alias,24,3);
    save(path,alias);GCRDisk shared;CHECK(shared.mount_d64(path));shared.set_track(1);
    for(int n=0;n<26;++n)shared.tick_surface();
    shared.write_byte_at_head(0xb7);shared.flush_track();shared.step(1);
    for(int n=0;n<64*26;++n)shared.tick_surface();
    CHECK_EQ(shared.current_byte(),0xb7);
    // Write gate must discard the read detector's old sync run immediately.
    auto sync=fixture(false);sync[22]=sync[23]=0xff;save(path,sync);
    GCRDisk gate;CHECK(gate.mount_d64(path));gate.set_track(1);gate.set_density(3);
    for(int n=0;n<52;++n)gate.tick_surface();
    CHECK(gate.sync_active());
    CHECK(!gate.tick_surface(true));CHECK(!gate.sync_active());
    for(int n=1;n<26;++n)gate.tick_surface(true);
    gate.write_byte_at_head(0x55);
    CHECK(!gate.tick_surface());CHECK(!gate.sync_active());
    std::remove(path); std::remove(bad);
}
TEST_MAIN()
