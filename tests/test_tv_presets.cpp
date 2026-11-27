// TV preset files (frontend/tv_presets.cpp): the file-name rule, save and load, forgiving
// parsing and delete. Works in a temporary folder it removes afterwards. No window, no GL
// context (GlView is only used for its numbers).
#include "tv_presets.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace frontend;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

static void write_file(const std::string& folder, const std::string& file, const std::string& text) {
    fs::create_directories(fs::u8path(folder));
    std::ofstream out(fs::u8path(folder) / fs::u8path(file), std::ios::binary);
    out << text;
}

static const TvPreset* find(const std::vector<TvPreset>& presets, const std::string& name) {
    for (const TvPreset& p : presets) if (p.name == name) return &p;
    return nullptr;
}

int main() {
    const fs::path root = fs::temp_directory_path() / ("c64emu-tv-presets-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const std::string folder = root.u8string() + "/tv-presets";
    set_tv_preset_folder(folder);
    CHECK(tv_preset_folder() == folder);

    // File-name rule.
    CHECK(tv_preset_file_name("Late night") == "Late night.c64tv");
    CHECK(tv_preset_file_name("a-b_c 1") == "a-b_c 1.c64tv");
    CHECK(tv_preset_file_name("a/b\\c:d*e?f\"g<h>i|j") == "a_b_c_d_e_f_g_h_i_j.c64tv");
    CHECK(tv_preset_file_name("  padded  ") == "padded.c64tv");
    CHECK(tv_preset_file_name("") == "preset.c64tv");
    CHECK(tv_preset_file_name("   ") == "preset.c64tv");
    CHECK(tv_preset_file_name(std::string(100, 'x')) == std::string(60, 'x') + ".c64tv");
    CHECK(tv_preset_file_name(std::string(59, 'x') + " " + std::string(10, 'y')) == std::string(59, 'x') + ".c64tv");   // trimmed after cutting
    CHECK(tv_preset_file_name("Caf\xC3\xA9 \xE2\x98\x85") == "Caf\xC3\xA9 \xE2\x98\x85.c64tv");   // non-ASCII is kept
    CHECK(tv_preset_file_name("CON") == "CON_.c64tv");
    CHECK(tv_preset_file_name("lpt1") == "lpt1_.c64tv");

    // Nothing there yet: the folder does not exist.
    CHECK(load_tv_presets().empty());

    // Save and load round trip, with spaces and non-ASCII characters in the name.
    GlView view;
    for (int i = 0; i < GlView::tv_knob_count; ++i) {
        const GlView::TvKnob& k = GlView::tv_knob(i);
        view.set_tv_value(i, k.low + (k.high - k.low) * (0.05f + 0.059f * float(i)));
    }
    const std::string name = "My \xC3\xA9t\xC3\xA9 TV \xE2\x98\x85";
    std::string error;
    CHECK(save_tv_preset(name, view, &error));
    CHECK(error.empty());
    std::vector<TvPreset> loaded = load_tv_presets();
    CHECK(loaded.size() == 1);
    if (loaded.size() == 1) {
        CHECK(loaded[0].name == name);
        for (int i = 0; i < GlView::tv_knob_count; ++i) {
            if (std::fabs(loaded[0].values[i] - view.tv_value(i)) > 0.0005f)
                std::printf("knob %d (%s): saved %f loaded %f\n", i, GlView::tv_knob(i).name, view.tv_value(i), loaded[0].values[i]);
            CHECK(std::fabs(loaded[0].values[i] - view.tv_value(i)) <= 0.0005f);
        }
    }
    // Saving the same name again replaces the file.
    CHECK(save_tv_preset(name, view, &error));
    CHECK(load_tv_presets().size() == 1);

    // A hand-written file: comment, unknown key, out-of-range value, missing knobs, blank and junk lines, CRLF.
    write_file(folder, "hand.c64tv",
        "# a comment\r\nname = Hand made\r\nunknown_key=5\r\nsaturation=9.5\r\nluma_blur=1.5\r\n\r\nnot a pair\r\nhue=-99\r\n");
    // No name= line: the file name is the name.
    write_file(folder, "No Name.c64tv", "contrast=1.25\n");
    // A ',' decimal separator is not a number: that knob keeps its default.
    write_file(folder, "comma.c64tv", "name=Comma\nluma_blur=1,5\nsaturation=0.5\nghost=abc\n");
    // Not a preset file, and a folder with the extension: both ignored.
    write_file(folder, "readme.txt", "name=Ignored\n");
    fs::create_directories(fs::u8path(folder) / "dir.c64tv");
    loaded = load_tv_presets();
    CHECK(loaded.size() == 4);
    const TvPreset* hand = find(loaded, "Hand made");
    CHECK(hand != nullptr);
    if (hand) {
        int index_of[GlView::tv_knob_count];
        for (int i = 0; i < GlView::tv_knob_count; ++i) index_of[i] = i;
        for (int i = 0; i < GlView::tv_knob_count; ++i) {
            const GlView::TvKnob& k = GlView::tv_knob(i);
            const std::string n = k.name;
            float expected = k.initial;
            if (n == "saturation") expected = k.high;     // 9.5 clamped to the range
            if (n == "luma_blur") expected = 1.5f;
            if (n == "hue") expected = k.low;             // -99 clamped
            CHECK(std::fabs(hand->values[index_of[i]] - expected) < 1e-6f);
        }
    }
    const TvPreset* nameless = find(loaded, "No Name");
    CHECK(nameless != nullptr);
    if (nameless) for (int i = 0; i < GlView::tv_knob_count; ++i) {
        const std::string n = GlView::tv_knob(i).name;
        CHECK(std::fabs(nameless->values[i] - (n == "contrast" ? 1.25f : GlView::tv_knob(i).initial)) < 1e-6f);
    }
    const TvPreset* comma = find(loaded, "Comma");
    CHECK(comma != nullptr);
    if (comma) for (int i = 0; i < GlView::tv_knob_count; ++i) {
        const std::string n = GlView::tv_knob(i).name;
        CHECK(std::fabs(comma->values[i] - (n == "saturation" ? 0.5f : GlView::tv_knob(i).initial)) < 1e-6f);
    }
    // Sorted by name, case-insensitively: Comma, Hand made, My..., No Name.
    if (loaded.size() == 4) {
        CHECK(loaded[0].name == "Comma");
        CHECK(loaded[1].name == "Hand made");
        CHECK(loaded[2].name == name);
        CHECK(loaded[3].name == "No Name");
    }

    // Delete removes the file.
    if (const TvPreset* mine = find(loaded, name)) {
        const TvPreset copy = *mine;
        CHECK(fs::exists(fs::u8path(copy.path)));
        CHECK(delete_tv_preset(copy));
        CHECK(!fs::exists(fs::u8path(copy.path)));
        CHECK(!delete_tv_preset(copy));
        CHECK(find(load_tv_presets(), name) == nullptr);
    } else {
        CHECK(false);
    }

    std::error_code ec;
    fs::remove_all(root, ec);
    set_tv_preset_folder(std::string());
    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("tv_presets: all checks passed\n");
    return 0;
}
