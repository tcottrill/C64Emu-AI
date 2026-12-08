#include "file_kind.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace frontend {
FileKind detect_file_kind(const std::string& utf8_path) {
    const auto path=std::filesystem::u8path(utf8_path);
    std::ifstream in(path,std::ios::binary);
    if(!in) return FileKind::Unknown;
    char head[16]={};
    in.read(head,sizeof head);
    const size_t got=size_t(in.gcount());
    in.clear();
    in.seekg(0,std::ios::end);
    const std::streamoff size=in.tellg();
    // Content comes first: a file renamed or downloaded with the wrong extension
    // is still recognised by its signature or by the exact size of a D64 image.
    if(got==16&&std::memcmp(head,"C64 CARTRIDGE   ",16)==0) return FileKind::Cartridge;
    if(got>=8&&std::memcmp(head,"GCR-1541",8)==0) return FileKind::Disk;
    if(got>=12&&std::memcmp(head,"C64-TAPE-RAW",12)==0) return FileKind::Tape;
    if(size==174848||size==175531||size==196608||size==197376) return FileKind::Disk;
    // Raw cartridge dumps (.bin, .rom) have no signature at all, so for them the
    // extension is all there is to go on. Program files are only a load address
    // followed by data, with no signature either.
    std::string ext=path.extension().string();
    std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(ext==".d64"||ext==".g64") return FileKind::Disk;
    if(ext==".crt"||ext==".bin"||ext==".rom") return FileKind::Cartridge;
    if(ext==".prg"||ext==".p00") return FileKind::Program;
    if(ext==".tap") return FileKind::Tape;
    return FileKind::Unknown;
}
const char* file_kind_name(FileKind kind) {
    switch(kind) {
    case FileKind::Program: return "program";
    case FileKind::Disk: return "disk image";
    case FileKind::Cartridge: return "cartridge";
    case FileKind::Tape: return "tape image";
    default: return "unknown";
    }
}
}
