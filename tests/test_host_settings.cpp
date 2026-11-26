#include "iniFile.h"
#include <fstream>
#include <cstdio>
int main() {
    const char* path = "host-settings-test.ini";
    { std::ofstream f(path, std::ios::binary); f << "[Video]\r\nStandard=PAL\r\n[Display]\r\nScale=2\r\n"; }
    SetIniFile(path);
    bool ok = std::string(get_config_string("Video", "Standard", "NTSC")) == "PAL" && get_config_int("Display", "Scale", 1) == 2;
    const char* monitor_id = "\\\\?\\DISPLAY#ACM1234#instance#{guid}";
    set_config_string("main", "starting_monitor_id", monitor_id);
    SetIniFile(path);
    ok = ok && std::string(get_config_string("main", "starting_monitor_id", "")) == monitor_id;
    std::remove(path);
    return ok ? 0 : 1;
}
