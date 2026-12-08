// Shared pieces of the wxWidgets program: the icon, the About box with its theme
// choice, and the Ko-fi button. The same set every house wx app has (FreeSnip,
// Skein Downloader); about.cpp and image.cpp are their code under this namespace.
#pragma once
#include <wx/wx.h>
#include <wx/iconbndl.h>
#include <functional>

namespace frontend {

// The Linux desktop file, metainfo, hicolor icon names and the Wayland app_id.
inline constexpr char appId[] = "io.github.tcottrill.C64Emu";

// The 256 px icon from packaging/icons (tools/make-icons.py), compiled in, scaled to s.
wxImage appIconImage(int s);
// Every icon size for a window: the exe's icon group on Windows, scaled PNGs elsewhere.
wxIconBundle appIcons();

// PNG decoding and encoding go through the shared png_loader (host/image), not a wx image
// handler: wxWidgets is built without libpng and zlib. A null wxImage when decoding fails.
wxImage imageFromPng(const unsigned char* data, size_t size);
bool savePng(const wxImage& image, const wxString& path);

// The About box: name, version, tagline, Theme choice. The theme ("system", "light" or
// "dark") is kept in c64Emu.ini, not wxConfig, so nothing goes to the registry: the app hands
// in the saved value at start and a function that saves a new choice.
void showAbout(wxWindow* parent);
void setSavedTheme(const wxString& theme);
void setThemeSaver(std::function<void(const wxString&)> save);
// The saved theme, for wxApp::SetAppearance before the first window is created.
wxApp::Appearance savedAppearance();
// The drawn "Support me on Ko-fi" button; opens ko-fi.com/timcottrill. compact: the cup logo alone.
wxWindow* makeKofiButton(wxWindow* parent, bool compact = false);
// Opens the same page in the browser (the Help menu entry).
void openKofiPage();

}
