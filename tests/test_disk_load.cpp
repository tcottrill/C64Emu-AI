// Real KERNAL + 1541 DOS load through IEC, using only generated disk contents.
// Usage: test_disk_load BASE_WITH_ROMS OUTPUT_DIRECTORY
#include "commodore64.h"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <memory>

static void save(const std::filesystem::path& p,const std::vector<uint8_t>& d){
    std::ofstream f(p,std::ios::binary);f.write((const char*)d.data(),d.size());
}
static void put32(std::vector<uint8_t>& d,size_t p,uint32_t n){for(int i=0;i<4;++i)d[p+i]=(uint8_t)(n>>(i*8));}
int main(int argc,char** argv){
    if(argc!=3)return 2;
    std::filesystem::path out=std::filesystem::absolute(argv[2]);std::filesystem::create_directories(out);
    auto d64=out/"generated.d64",g64=out/"generated.g64",unaligned=out/"unaligned.g64";
    std::vector<uint8_t> disk(174848,0);
    size_t bam=GCRDisk::d64_offset(18,0),dir=GCRDisk::d64_offset(18,1);
    disk[bam]=18;disk[bam+1]=1;disk[bam+2]=0x41;disk[bam+0xa2]='A';disk[bam+0xa3]='B';
    disk[dir+1]=0xff;disk[dir+2]=0x82;disk[dir+3]=1;disk[dir+4]=0;disk[dir+30]=1;
    for(int i=0;i<16;++i)disk[dir+5+i]=i<5?(uint8_t)"PROBE"[i]:0xa0;
    disk[1]=131;disk[2]=0;disk[3]=0x20;
    for(int i=0;i<128;++i)disk[4+i]=(uint8_t)(i^0x5a);
    save(d64,disk);
    GCRDisk source;if(!source.mount_d64(d64.u8string()))return 2;
    std::vector<uint8_t> raw(12+84*8,0);
    std::memcpy(raw.data(),"GCR-1541",8);raw[9]=84;raw[10]=0;raw[11]=0x20;
    for(int t=1;t<=35;++t){
        auto bytes=source.build_track_gcr(t);size_t pos=raw.size(),slot=(t-1)*2;
        put32(raw,12+slot*4,(uint32_t)pos);
        put32(raw,12+84*4+slot*4,(32-GCRDisk::cycles_per_byte(t))/2);
        raw.push_back((uint8_t)bytes.size());raw.push_back((uint8_t)(bytes.size()>>8));
        raw.insert(raw.end(),bytes.begin(),bytes.end());
    }
    save(g64,raw);
    // Rotate every track by three bits without changing its data or length.
    // The DOS must find SYNC and assemble bytes across G64 storage boundaries.
    auto rotated=raw;
    for(int t=1;t<=35;++t) {
        size_t slot=(t-1)*2,table=12+slot*4;
        size_t pos=raw[table]|(raw[table+1]<<8)|(raw[table+2]<<16)|(raw[table+3]<<24);
        size_t count=raw[pos]|(raw[pos+1]<<8);pos+=2;
        for(size_t b=0;b<count;++b)rotated[pos+b]=(uint8_t)((raw[pos+b]<<3)|(raw[pos+(b+1)%count]>>5));
    }
    save(unaligned,rotated);
    for(bool pal:{false,true})for(const auto& path:{d64,g64,unaligned}){
        auto sys=std::make_unique<C64System>();
        // argv[1] is the folder that holds the ROM files themselves.
        sys->basic_path="basic.901226-01.bin";sys->kernal_path="kernal.901227-02.bin";
        sys->chargen_path="characters.901225-01.bin";sys->dos1541_path="dos1541";
        if(!sys->init(argv[1]) || sys->bus.drive_mode!=C64Bus::DRIVE_LLE)return 2;
        sys->set_video_standard(pal);sys->set_cpu_cycle_accurate(true);
        if(!sys->mount_d64(path.u8string()))return 2;
        for(int n=0;n<240;++n)sys->run_frame();
        const uint8_t prog[]={
            0xa9,0x2a,0x8d,0x40,0x03, // name '*'
            0xa9,1,0xa2,8,0xa0,1,0x20,0xba,0xff,
            0xa9,1,0xa2,0x40,0xa0,3,0x20,0xbd,0xff,
            0xa9,0,0x20,0xd5,0xff, // LOAD to file address
            0x08,0x68,0x85,0xfe, // status
            0xa9,0xaa,0x85,0xfb,0x4c,0x23,0xc0
        };
        std::memcpy(sys->bus.ram+0xc000,prog,sizeof(prog));sys->bus.ram[0xfb]=0;
        const uint16_t spin=0xc000+(uint16_t)sizeof(prog)-3;
        sys->bus.ram[0xc000+sizeof(prog)-2]=(uint8_t)spin;
        sys->bus.ram[0xc000+sizeof(prog)-1]=(uint8_t)(spin>>8);
        sys->cpu->set_pc(0xc000);
        int frame=0;while(frame++<1800 && sys->bus.ram[0xfb]!=0xaa)sys->run_frame();
        bool ok=sys->bus.ram[0xfb]==0xaa && !(sys->bus.ram[0xfe]&1);
        for(int i=0;i<128;++i)ok=ok && sys->bus.ram[0x2000+i]==(uint8_t)(i^0x5a);
        std::printf("%s %s %s frames=%d status=%02x\n",ok?"PASS":"FAIL",pal?"PAL":"NTSC",path.filename().string().c_str(),frame,sys->bus.ram[0xfe]);
        if(!ok)return 1;
    }
    return 0;
}
