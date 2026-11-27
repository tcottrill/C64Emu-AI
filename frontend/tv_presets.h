#pragma once
// The user's own TV presets: one small text file per preset (extension .c64tv) in the
// folder "tv-presets" inside the data folder. No GL calls and no dialogs here; the
// functions only read and write the numbers of the GlView knob table.
//
// File format, UTF-8, one key=value per line, '#' starts a comment line:
//     # C64Emu TV preset
//     name=Late night
//     luma_blur=0.80
//     ...one line per knob, keyed by the knob's save name (GlView::tv_knob(i).name)
// Loading is forgiving: unknown keys are ignored, a missing knob keeps its default, values
// are clamped to the knob's range, a missing name= uses the file name, and numbers are
// read with a '.' decimal point whatever the user's locale.
#include "gl_view.h"
#include <array>
#include <string>
#include <vector>

namespace frontend {

struct TvPreset {
    std::string name;      // as the user typed it
    std::string path;      // the file it was read from (UTF-8)
    std::array<float, GlView::tv_knob_count> values;
};

// The folder holding the preset files: "tv-presets" in the working directory (the data folder).
std::string tv_preset_folder();
// For tests only: use this folder instead; an empty string restores the default.
void set_tv_preset_folder(const std::string& folder);

// "Late night!" -> "Late night_.c64tv". Letters (non-ASCII ones too), digits, space, '-' and
// '_' are kept, anything else becomes '_'; trimmed, at most 60 characters before the
// extension; "preset" when nothing is left; names Windows reserves (CON, NUL, COM1...) get a '_'.
std::string tv_preset_file_name(const std::string& name);

// Every readable preset file in the folder, sorted by name (case-insensitive). Files that
// cannot be read are skipped silently. A missing folder gives an empty list.
std::vector<TvPreset> load_tv_presets();
// Writes the view's current knob values as the preset "name" (creating the folder, replacing
// a file of the same file name). On failure returns false with a message in *error.
bool save_tv_preset(const std::string& name, const GlView& view, std::string* error);
bool delete_tv_preset(const TvPreset& preset);

}
