#include "microtest.h"
#include "gcr_disk.h"
#include <fstream>
#include <cstdio>
#include <string>
#include <vector>

static const char* path="tests/_bits.g64";
static void put32(std::vector<uint8_t>& d,size_t p,uint32_t n) {
    for(int i=0;i<4;++i)d[p+i]=(uint8_t)(n>>(8*i));
}
static std::vector<uint8_t> pack(std::string bits,size_t bytes=64) {
    while(bits.size()<bytes*8)bits+="01";
    bits.resize(bytes*8);
    std::vector<uint8_t> data(bytes,0);
    for(size_t i=0;i<bits.size();++i)if(bits[i]=='1')data[i/8]|=0x80>>(i%8);
    return data;
}
static void fixture(const std::vector<uint8_t>& track,int zone) {
    std::vector<uint8_t> d(22,0);
    const char* sig="GCR-1541";for(int i=0;i<8;++i)d[i]=sig[i];
    d[9]=1;d[10]=(uint8_t)track.size();d[11]=(uint8_t)(track.size()>>8);
    put32(d,12,track.empty()?0:20);put32(d,16,zone);
    d[20]=d[10];d[21]=d[11];d.insert(d.end(),track.begin(),track.end());
    std::ofstream f(path,std::ios::binary);f.write((const char*)d.data(),d.size());
}
static int cycle_at(int bits,int zone) {return (bits*(64-4*zone)+15)/16;}

static void sync_alignment() {
    for(int zone=0;zone<4;++zone)for(int offset=0;offset<8;++offset)for(int ones:{9,10,11,40}) {
        std::string prefix;for(int i=0;i<8+offset;++i)prefix+=(i&1)?'1':'0';
        prefix.back()='0';
        const int start=(int)prefix.size();
        fixture(pack(prefix+std::string(ones,'1')+"0101001010100101"),zone);
        GCRDisk d;CHECK(d.mount_d64(path));d.set_track(1);d.set_density(zone);
        const int on=cycle_at(start+10,zone),off=cycle_at(start+ones+1,zone);
        const int byte=cycle_at(start+ones+8,zone);
        bool at_byte=false;uint8_t value=0;
        for(int c=1;c<=byte;++c) {
            bool ready=d.tick_surface();
            CHECK_EQ(d.sync_active(),ones>=10 && c>=on && c<off);
            if(d.sync_active())CHECK(!ready);
            if(c==byte){at_byte=ready;value=d.current_byte();}
        }
        if(ones>=10){CHECK(at_byte);CHECK_EQ(value,0x52);}
    }
}
static void sync_at_wrap() {
    auto bytes=pack("11101010010"); // 3 ones then the byte $52
    bytes.back()=0x7f; // 7 more ones across the revolution boundary
    fixture(bytes,3);GCRDisk d;CHECK(d.mount_d64(path));d.set_track(1);d.set_density(3);
    const int on=cycle_at(512+3,3),off=cycle_at(512+4,3),end=cycle_at(512+11,3);
    for(int c=1;c<=end;++c) {
        bool ready=d.tick_surface();
        CHECK_EQ(d.sync_active(),c>=on && c<off);
        if(c==end){CHECK(ready);CHECK_EQ(d.current_byte(),0x52);}
    }
}
static void stable_and_weak() {
    // Legal alternating cells remain exact for multiple revolutions.
    fixture(std::vector<uint8_t>(64,0x55),3);
    GCRDisk stable;CHECK(stable.mount_d64(path));stable.set_track(1);stable.set_density(3);
    int count=0;for(int c=0;c<64*26*3;++c)if(stable.tick_surface()){++count;CHECK_EQ(stable.current_byte(),0x55);}
    CHECK_EQ(count,64*3);CHECK(!stable.dirty());

    // Long no-transition regions vary on later revolutions. A following sync
    // recovers a fixed payload. Independent readers reproduce the same noise.
    auto track=pack(std::string(256,'0')+std::string(40,'1')+"0101001010100101");
    fixture(track,3);GCRDisk a,b;CHECK(a.mount_d64(path));CHECK(b.mount_d64(path));
    a.set_track(1);b.set_track(1);a.set_density(3);b.set_density(3);
    std::vector<std::vector<uint8_t>> weak(4);
    int recovered=0;
    for(int c=1;c<=64*26*4;++c) {
        bool ar=a.tick_surface(),br=b.tick_surface();
        CHECK_EQ(ar,br);CHECK_EQ(a.sync_active(),b.sync_active());CHECK_EQ(a.current_byte(),b.current_byte());
        int phase=(c-1)%(64*26)+1,rev=(c-1)/(64*26);
        if(ar && phase<cycle_at(256,3))weak[rev].push_back(a.current_byte());
        if(phase==cycle_at(256+40+8,3)){CHECK(ar);CHECK_EQ(a.current_byte(),0x52);++recovered;}
    }
    CHECK_EQ(recovered,4);CHECK(weak[0]!=weak[1]);CHECK(weak[1]!=weak[2]);
    bool nonzero=false;for(auto v:weak[0])nonzero|=v!=0;CHECK(nonzero);
    CHECK(!a.dirty());CHECK(!b.dirty());
    std::ifstream f(path,std::ios::binary);std::vector<uint8_t> saved((std::istreambuf_iterator<char>(f)),{});
    CHECK(std::vector<uint8_t>(saved.begin()+22,saved.end())==track);

    fixture({},3);GCRDisk blank;CHECK(blank.mount_d64(path));blank.set_track(1);blank.set_density(3);
    std::vector<uint8_t> first,second;
    for(int c=0;c<4096;++c)if(blank.tick_surface())(c<2048?first:second).push_back(blank.current_byte());
    CHECK(!first.empty());CHECK(first!=second);CHECK(!blank.dirty());
}
static void seek_phase() {
    // Two half-tracks of unequal size, the second with per-byte speed zones.
    // After 1/4 revolution on track 1, seeking must land at byte 32, not 16.
    std::vector<uint8_t> d(256,0x55);
    for(int i=0;i<28;++i)d[i]=0;
    const char* sig="GCR-1541";for(int i=0;i<8;++i)d[i]=sig[i];
    d[9]=2;d[10]=128;put32(d,12,28);put32(d,16,94);put32(d,20,3);put32(d,24,224);
    d[28]=64;d[29]=0;d[94]=128;d[95]=0;
    d[30+18]=0x54;d[30+19]=d[30+20]=0xff;d[30+21]=0x52;
    d[96+32]=0x54;d[96+33]=d[96+34]=0xff;d[96+35]=0x52;
    for(int i=224;i<256;++i)d[i]=0x1b;
    {std::ofstream f(path,std::ios::binary);f.write((const char*)d.data(),d.size());}
    GCRDisk disk;CHECK(disk.mount_d64(path));disk.set_track(1);
    for(int c=0;c<416;++c)disk.tick_surface();
    disk.step(1);
    for(int c=1;c<=116;++c) {
        bool ready=disk.tick_surface();
        CHECK_EQ(disk.sync_active(),c>=69 && c<94);
        if(c==116){CHECK(ready);CHECK_EQ(disk.current_byte(),0x52);}
    }
    disk.step(-1); // now 9/32 revolution = byte 18 on the original track
    for(int c=1;c<=104;++c) {
        bool ready=disk.tick_surface();
        CHECK_EQ(disk.sync_active(),c>=59 && c<82);
        if(c==104){CHECK(ready);CHECK_EQ(disk.current_byte(),0x52);}
    }
}
static void density_and_lifecycle() {
    // Dense clean transitions remain recoverable at a mismatched divider;
    // selecting another zone must not replace the bytes with random garbage.
    fixture(std::vector<uint8_t>(64,0x55),3);
    GCRDisk d;CHECK(d.mount_d64(path));d.set_track(1);d.set_density(0);
    int count=0;
    for(int c=0;c<2000;++c)if(d.tick_surface()){++count;CHECK_EQ(d.current_byte(),0x55);}
    CHECK(count>60);
    fixture(std::vector<uint8_t>(64,0xff),3);CHECK(d.mount_d64(path));d.set_density(3);
    for(int c=0;c<40;++c)d.tick_surface();CHECK(d.sync_active());
    d.unmount();CHECK(!d.sync_active());CHECK(!d.tick_surface());
    fixture(std::vector<uint8_t>(64,0x55),3);CHECK(d.mount_d64(path));
    for(int c=1;c<=26;++c){bool ready=d.tick_surface();CHECK(!d.sync_active());CHECK_EQ(ready,c==26);}
    CHECK_EQ(d.current_byte(),0x55);
}
static void write_gate_phase() {
    // A formatted track next to an absent half-track. Motor rotation continues
    // even when an attempted write has no backing track to update.
    std::vector<uint8_t> data(94,0x55);
    for(int i=0;i<28;++i)data[i]=0;
    const char* sig="GCR-1541";for(int i=0;i<8;++i)data[i]=sig[i];
    data[9]=2;data[10]=64;put32(data,12,28);put32(data,20,3);put32(data,24,3);
    data[28]=64;data[29]=0;
    data[30+19]=0x54;data[30+20]=data[30+21]=0xff;data[30+22]=0x52;
    {std::ofstream f(path,std::ios::binary);f.write((const char*)data.data(),data.size());}
    // Open the gate both on a byte boundary (416 = 16 bytes at 26 cycles) and
    // four cycles into a byte: the gate must not move the disk either way.
    for(int lead:{416,420}) for(bool empty:{false,true}) {
        GCRDisk control,writer;CHECK(control.mount_d64(path));CHECK(writer.mount_d64(path));
        control.set_track(1);writer.set_track(1);control.set_density(3);writer.set_density(3);
        for(int c=0;c<lead;++c){control.tick_surface();writer.tick_surface();}
        if(empty){control.step(1);writer.step(1);}
        // Cover both a full write-byte interval on empty media and a shorter
        // gate pulse on formatted media, before a byte is committed.
        const int duration=empty?26:7;
        for(int c=0;c<duration;++c){control.tick_surface();writer.tick_surface(true);}
        if(empty){control.step(-1);writer.step(-1);}
        else {control.step(1);writer.step(1);control.step(-1);writer.step(-1);}
        bool sync=false,payload=false;
        for(int c=0;c<300;++c) {
            bool cr=control.tick_surface(),wr=writer.tick_surface();
            CHECK_EQ(writer.sync_active(),control.sync_active());
            if(control.sync_active())sync=true;
            if(sync){CHECK_EQ(wr,cr);if(cr){CHECK_EQ(writer.current_byte(),control.current_byte());payload|=control.current_byte()==0x52;}}
        }
        CHECK(sync);CHECK(payload);CHECK(!writer.dirty());
    }
}
static void run_all(){sync_alignment();sync_at_wrap();stable_and_weak();seek_phase();density_and_lifecycle();write_gate_phase();std::remove(path);}
TEST_MAIN()
