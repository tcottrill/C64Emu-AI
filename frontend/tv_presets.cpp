#include "tv_presets.h"
#include <wx/string.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace frontend {

namespace {

std::string folder_override;
const char* const extension = ".c64tv";
const size_t max_file_name_characters = 60;

std::filesystem::path u8(const std::string& text) { return std::filesystem::u8path(text); }

std::string trimmed(const std::string& text) {
    const char* blanks = " \t\r\n";
    const size_t first = text.find_first_not_of(blanks);
    if (first == std::string::npos) return std::string();
    return text.substr(first, text.find_last_not_of(blanks) - first + 1);
}

bool reserved_on_windows(const wxString& stem) {
    wxString lower = stem.Lower();
    if (lower == "con" || lower == "prn" || lower == "aux" || lower == "nul") return true;
    return lower.length() == 4 && (lower.StartsWith("com") || lower.StartsWith("lpt")) && lower[3] >= '1' && lower[3] <= '9';
}

bool read_preset(const std::filesystem::path& file, TvPreset* out) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::stringstream buffer;
    buffer << in.rdbuf();
    if (in.bad()) return false;
    std::string text = buffer.str();
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);     // a UTF-8 byte order mark
    TvPreset preset;
    preset.path = file.u8string();
    preset.name = file.stem().u8string();
    for (int i = 0; i < GlView::tv_knob_count; ++i) preset.values[i] = GlView::tv_knob(i).initial;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        line = trimmed(line);
        if (line.empty() || line[0] == '#') continue;
        const size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        const std::string key = trimmed(line.substr(0, equals));
        const std::string value = trimmed(line.substr(equals + 1));
        if (key == "name") {
            if (!value.empty()) preset.name = value;
            continue;
        }
        for (int i = 0; i < GlView::tv_knob_count; ++i) {
            const GlView::TvKnob& knob = GlView::tv_knob(i);
            if (key != knob.name) continue;
            double number = 0;
            // ToCDouble reads a '.' decimal point whatever the locale, and fails on "0,8".
            if (wxString::FromUTF8(value.c_str()).ToCDouble(&number) && std::isfinite(number))
                preset.values[i] = std::clamp(float(number), knob.low, knob.high);
            break;
        }
    }
    *out = std::move(preset);
    return true;
}

}

std::string tv_preset_folder() {
    if (!folder_override.empty()) return folder_override;
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::current_path(ec);
    return (base / "tv-presets").u8string();
}

void set_tv_preset_folder(const std::string& folder) { folder_override = folder; }

std::string tv_preset_file_name(const std::string& name) {
    const wxString source = wxString::FromUTF8(name.c_str());
    wxString safe;
    for (wxUniChar ch : source) {
        const wxUniChar::value_type code = ch.GetValue();
        const bool keep = (code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9') ||
                          code == ' ' || code == '-' || code == '_' || code >= 0xA0;
        safe += keep ? ch : wxUniChar('_');
    }
    if (safe.length() > max_file_name_characters) safe = safe.Left(max_file_name_characters);
    safe.Trim(true).Trim(false);
    if (safe.empty()) safe = "preset";
    if (reserved_on_windows(safe)) safe += "_";
    return std::string(safe.ToUTF8().data()) + extension;
}

std::vector<TvPreset> load_tv_presets() {
    std::vector<TvPreset> presets;
    std::error_code ec;
    std::filesystem::directory_iterator it(u8(tv_preset_folder()), ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        std::error_code entry_ec;
        if (!it->is_regular_file(entry_ec)) continue;
        std::string ext = it->path().extension().u8string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(c < 128 ? std::tolower(c) : c); });
        if (ext != extension) continue;
        TvPreset preset;
        if (read_preset(it->path(), &preset)) presets.push_back(std::move(preset));
    }
    std::sort(presets.begin(), presets.end(), [](const TvPreset& a, const TvPreset& b) {
        const int order = wxString::FromUTF8(a.name.c_str()).CmpNoCase(wxString::FromUTF8(b.name.c_str()));
        return order != 0 ? order < 0 : a.path < b.path;
    });
    return presets;
}

bool save_tv_preset(const std::string& name, const GlView& view, std::string* error) {
    auto fail = [&](const std::string& message) { if (error) *error = message; return false; };
    std::string clean = name;
    for (char& c : clean) if (c == '\r' || c == '\n') c = ' ';
    clean = trimmed(clean);
    if (clean.empty()) return fail("The preset needs a name.");
    std::error_code ec;
    const std::filesystem::path folder = u8(tv_preset_folder());
    std::filesystem::create_directories(folder, ec);
    if (ec && !std::filesystem::is_directory(folder)) return fail("Cannot create the folder " + folder.u8string() + ": " + ec.message());
    const std::filesystem::path file = folder / u8(tv_preset_file_name(clean));
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return fail("Cannot write " + file.u8string());
    out << "# C64Emu TV preset\n";
    out << "name=" << clean << "\n";
    for (int i = 0; i < GlView::tv_knob_count; ++i)
        out << GlView::tv_knob(i).name << "=" << wxString::FromCDouble(view.tv_value(i), 3).ToUTF8().data() << "\n";
    out.flush();
    if (!out) return fail("Cannot write " + file.u8string());
    return true;
}

bool delete_tv_preset(const TvPreset& preset) {
    std::error_code ec;
    return std::filesystem::remove(u8(preset.path), ec) && !ec;
}

}
