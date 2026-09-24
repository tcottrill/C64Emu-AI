// Wolfgang Lorenz's C64 emulator test suite (2.15), run on the full machine.
// The test programs chain themselves via the KERNAL LOAD; the HLE drive serves
// them from a folder of .prg files, so no 1541 timing is involved. The screen
// is scraped to follow the chain: a "RIGHT" line is a failed comparison (the
// test then waits for a key), "READY." without a next test is an abort.
// Usage: diag_lorenz.exe [base] [prgdir] [order.txt] [first] [last] [pal|ntsc]
#include "commodore64.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

static C64System sys;

static void type_str(const char* s) {
    while (*s) {
        int n = 0;
        for (; n < 10 && s[n]; ++n) sys.bus.ram[0x0277 + n] = (uint8_t)s[n];
        sys.bus.ram[0x00C6] = (uint8_t)n;
        s += n;
        for (int f = 0; f < 6; ++f) sys.run_frame();
    }
}

static std::string screen_text() {
    std::string t; t.reserve(25 * 41);
    for (int y = 0; y < 25; ++y) {
        for (int x = 0; x < 40; ++x) {
            uint8_t c = sys.bus.ram[0x0400 + y * 40 + x] & 0x7F;
            char ch;
            if (c == 0) ch = '@';
            else if (c <= 26) ch = (char)('A' + c - 1);
            else if (c >= 32 && c <= 63) ch = (char)c;
            else ch = '.';
            t += ch;
        }
        t += '\n';
    }
    return t;
}

static bool has_token(const std::string& s, const std::string& tok) {
    size_t p = 0;
    while ((p = s.find(tok, p)) != std::string::npos) {
        bool l = (p == 0) || s[p - 1] == ' ' || s[p - 1] == '\n' || s[p - 1] == '.';
        size_t e = p + tok.size();
        bool r = (e >= s.size()) || s[e] == ' ' || s[e] == '\n' || s[e] == '.';
        if (l && r) return true;
        p = e;
    }
    return false;
}

// Last non-blank screen row, trimmed. The KERNAL prints "READY." as the last
// line when a program ends; the READY. left over from the LOAD sits above RUN.
static std::string last_line(const std::string& scr) {
    std::string last;
    size_t p = 0;
    for (int y = 0; y < 25; ++y) {
        std::string line = scr.substr(p, 40); p += 41;
        size_t b = line.find_first_not_of(' '), e = line.find_last_not_of(' ');
        if (b != std::string::npos) last = line.substr(b, e - b + 1);
    }
    return last;
}

static void dump_screen(FILE* log, const std::string& scr) {
    std::fprintf(log, "  +----------------------------------------+\n");
    size_t p = 0;
    for (int y = 0; y < 25; ++y) {
        std::string line = scr.substr(p, 40); p += 41;
        size_t e = line.find_last_not_of(' ');
        if (e != std::string::npos) std::fprintf(log, "  |%-40s|\n", line.c_str());
    }
    std::fprintf(log, "  +----------------------------------------+\n");
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string base   = (argc > 1) ? argv[1] : "x64/Release";
    std::string prgdir = (argc > 2) ? argv[2] : "x64/Release/games/tsuit215_d64/prg";
    std::string order  = (argc > 3) ? argv[3] : "x64/Release/games/tsuit215_d64/order.txt";
    std::string first  = (argc > 4) ? argv[4] : "START";
    std::string last   = (argc > 5) ? argv[5] : "FINISH";
    bool pal = !(argc > 6 && std::string(argv[6]) == "ntsc");

    std::vector<std::string> names;
    { std::ifstream f(order); std::string l; while (std::getline(f, l)) { while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back(); if (!l.empty()) names.push_back(l); } }
    int i_first = -1, i_last = -1;
    for (int i = 0; i < (int)names.size(); ++i) { if (names[i] == first) i_first = i; if (names[i] == last) i_last = i; }
    if (i_first < 0 || i_last < 0 || i_last < i_first) { std::printf("bad range %s..%s\n", first.c_str(), last.c_str()); return 2; }

    if (!sys.init(base)) { std::printf("init failed\n"); return 2; }
    sys.set_video_standard(pal);
    sys.bus.drive_mode = C64Bus::DRIVE_HLE;
    sys.bus.disk.set_virtual_directory(prgdir);
    std::printf("Lorenz suite %s..%s (%d tests), %s, cycle-accurate=%d\n", first.c_str(), last.c_str(),
        i_last - i_first + 1, pal ? "PAL" : "NTSC", sys.cpu_cycle_accurate() ? 1 : 0);
    for (int i = 0; i < 240; ++i) sys.run_frame();

    FILE* log = stdout;
    const int fps = pal ? 50 : 60;
    const int TEST_TIMEOUT = 8 * 60 * fps;      // emulated time per test
    int cur = i_first, failures_cur = 0, passed = 0, failed = 0, aborted = 0, timeouts = 0;
    std::string last_logged;
    std::vector<std::string> failed_names;

    auto load_and_run = [&](int idx) {
        std::string cmd = "LOAD\"" + names[idx] + "\",8\r";
        type_str(cmd.c_str());
        for (int i = 0; i < 30; ++i) sys.run_frame();
        type_str("RUN\r");
        for (int i = 0; i < 10; ++i) sys.run_frame();
    };

    load_and_run(cur);
    std::string prev = screen_text(), baseline = prev;
    int stable = 0, frames_in_test = 0;
    bool done = false;

    while (!done) {
        sys.run_frame();
        frames_in_test++;
        std::string scr = screen_text();
        if (scr == prev) stable++; else { stable = 0; prev = scr; }

        // Did the chain reach a later test?
        int seen = -1;
        for (int i = cur + 1; i < (int)names.size() && i <= cur + 3; ++i)
            if (has_token(scr, names[i])) seen = i;
        if (seen > cur) {
            for (int i = cur; i < seen; ++i) {
                if (i == cur && failures_cur) { failed++; failed_names.push_back(names[i]); std::fprintf(log, "FAIL %s (%d mismatch screens)\n", names[i].c_str(), failures_cur); }
                else { passed++; std::fprintf(log, "PASS %s\n", names[i].c_str()); }
            }
            if (seen > i_last) { done = true; break; }
            cur = seen; failures_cur = 0; frames_in_test = 0; last_logged.clear();
            continue;
        }

        bool ready = (scr != baseline) && last_line(scr) == "READY.";
        bool mismatch = has_token(scr, "RIGHT");

        if (mismatch && stable >= 25 && scr != last_logged) {
            last_logged = scr;
            failures_cur++;
            std::fprintf(log, "-- %s mismatch #%d:\n", names[cur].c_str(), failures_cur);
            dump_screen(log, scr);
            if (failures_cur < 3) {
                sys.bus.ram[0x0277] = ' '; sys.bus.ram[0x00C6] = 1;     // any key: continue
            }
            else {
                sys.bus.ram[0x0277] = 3; sys.bus.ram[0x00C6] = 1;       // STOP: abort this test
                for (int i = 0; i < 60; ++i) sys.run_frame();
                failed++; failed_names.push_back(names[cur]);
                std::fprintf(log, "FAIL %s (aborted after %d mismatch screens)\n", names[cur].c_str(), failures_cur);
                if (cur >= i_last) { done = true; break; }
                cur++; failures_cur = 0; frames_in_test = 0; last_logged.clear();
                load_and_run(cur); prev = baseline = screen_text(); stable = 0;
            }
            continue;
        }

        if (ready && stable >= 60 && frames_in_test > 120) {
            // Back in BASIC without the next test starting.
            if (cur >= i_last && names[cur] == "FINISH") { passed++; std::fprintf(log, "PASS %s\n", names[cur].c_str()); done = true; break; }
            aborted++; failed_names.push_back(names[cur]);
            std::fprintf(log, "ABORT %s (READY. after %.1fs):\n", names[cur].c_str(), frames_in_test / (double)fps);
            dump_screen(log, scr);
            if (cur >= i_last) { done = true; break; }
            cur++; failures_cur = 0; frames_in_test = 0; last_logged.clear();
            load_and_run(cur); prev = baseline = screen_text(); stable = 0;
            continue;
        }

        if (frames_in_test > TEST_TIMEOUT) {
            timeouts++; failed_names.push_back(names[cur]);
            std::fprintf(log, "TIMEOUT %s (PC=$%04X):\n", names[cur].c_str(), sys.cpu->get_pc());
            dump_screen(log, scr);
            if (cur >= i_last) { done = true; break; }
            sys.reset();
            for (int i = 0; i < 240; ++i) sys.run_frame();
            cur++; failures_cur = 0; frames_in_test = 0; last_logged.clear();
            load_and_run(cur); prev = baseline = screen_text(); stable = 0;
        }
    }

    std::fprintf(log, "\nSUMMARY %s..%s: %d passed, %d failed, %d aborted, %d timeouts\n",
        first.c_str(), last.c_str(), passed, failed, aborted, timeouts);
    for (auto& n : failed_names) std::fprintf(log, "  %s\n", n.c_str());
    return failed_names.empty() ? 0 : 1;
}
