// Settings file round trips: CRLF input, values that contain '#', ';' and
// spaces (monitor device IDs, folder paths), and inline comments.
#include "iniFile.h"
#include <fstream>
#include <cstdio>
#include <string>

static int failures = 0;
static void expect(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
}
static std::string text(const char* section, const char* key) {
    return get_config_string(std::string(section), std::string(key), std::string());
}

int main() {
    const char* path = "host-settings-test.ini";
    {
        std::ofstream f(path, std::ios::binary);
        f << "[Video]\r\nStandard=PAL ; inline comment\r\n[Display]\r\nScale=2\r\n[Unknown]\r\nKeep=me\r\n";
    }
    SetIniFile(path);
    expect(text("Video", "Standard") == "PAL", "CRLF value with an inline comment");
    expect(get_config_int("Display", "Scale", 1) == 2, "integer value");

    const std::string monitor_id = "\\\\?\\DISPLAY#ACM1234#instance#{guid}";
    const std::string folder = "C:\\My Games\\C64 ROMs; set #2";
    set_config_string("main", "starting_monitor_id", monitor_id.c_str());
    set_config_string("Paths", "RomDir", folder.c_str());
    SetIniFile(path);    // reload from disk
    expect(text("main", "starting_monitor_id") == monitor_id, "device ID with '#' survives a reload");
    expect(text("Paths", "RomDir") == folder, "folder with spaces, ';' and '#' survives a reload");
    expect(text("Unknown", "Keep") == "me", "unknown section is retained");

    std::remove(path);
    std::printf("host settings: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
