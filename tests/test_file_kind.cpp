// detect_file_kind: content first, extension second. Needs no ROMs and no display.
#include "microtest.h"
#include "frontend/file_kind.h"
#include <filesystem>
#include <fstream>
#include <string>

using frontend::FileKind;
using frontend::detect_file_kind;
namespace fs=std::filesystem;

static fs::path dir;
// Writes a file in the scratch folder and returns its path as UTF-8 (C++17: u8string is a std::string).
static std::string make(const std::string& utf8_name,const std::string& content) {
    fs::path p=dir/fs::u8path(utf8_name);
    std::ofstream(p,std::ios::binary)<<content;
    return p.u8string();
}
static void run_all() {
    dir=fs::temp_directory_path()/"c64emu_test_file_kind";
    fs::remove_all(dir); fs::create_directories(dir);
    const std::string crt="C64 CARTRIDGE   "+std::string(48,'\0');
    CHECK(detect_file_kind(make("signature.prg",crt))==FileKind::Cartridge);
    CHECK(detect_file_kind(make("gcr.bin","GCR-1541"+std::string(40,'\0')))==FileKind::Disk);
    for(size_t size:{174848u,175531u,196608u,197376u})
        CHECK(detect_file_kind(make("size"+std::to_string(size)+".dat",std::string(size,'\1')))==FileKind::Disk);
    const std::string junk(100,'x');
    CHECK(detect_file_kind(make("a.PRG",junk))==FileKind::Program);
    CHECK(detect_file_kind(make("a.prg",junk))==FileKind::Program);
    CHECK(detect_file_kind(make("a.P00",junk))==FileKind::Program);
    CHECK(detect_file_kind(make("a.p00",junk))==FileKind::Program);
    CHECK(detect_file_kind(make("a.D64",junk))==FileKind::Disk);
    CHECK(detect_file_kind(make("a.d64",junk))==FileKind::Disk);
    CHECK(detect_file_kind(make("a.g64",junk))==FileKind::Disk);
    CHECK(detect_file_kind(make("a.CRT",junk))==FileKind::Cartridge);
    CHECK(detect_file_kind(make("a.crt",junk))==FileKind::Cartridge);
    CHECK(detect_file_kind(make("a.BIN",junk))==FileKind::Cartridge);
    CHECK(detect_file_kind(make("a.bin",junk))==FileKind::Cartridge);
    CHECK(detect_file_kind(make("a.ROM",junk))==FileKind::Cartridge);
    CHECK(detect_file_kind(make("a.rom",junk))==FileKind::Cartridge);
    CHECK(detect_file_kind(make("signature.dat","C64-TAPE-RAW"+std::string(20,'\0')))==FileKind::Tape);
    CHECK(detect_file_kind(make("a.TAP",junk))==FileKind::Tape);
    CHECK(detect_file_kind(make("a.tap",junk))==FileKind::Tape);
    CHECK(detect_file_kind(make("a.txt",junk))==FileKind::Unknown);
    CHECK(detect_file_kind((dir/"missing.prg").u8string())==FileKind::Unknown);
    CHECK(detect_file_kind(make("empty.prg",""))==FileKind::Program);
    CHECK(detect_file_kind(make(u8"my game éü.prg",junk))==FileKind::Program);
    CHECK(detect_file_kind(make(u8"disque été.dat",std::string(174848,'\1')))==FileKind::Disk);
    std::string name=frontend::file_kind_name(FileKind::Disk);
    CHECK(name=="disk image");
    fs::remove_all(dir);
}
TEST_MAIN()
