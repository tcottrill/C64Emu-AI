// Shared pieces of the wxWidgets program: the icon, the About box with its theme
// choice, and the Ko-fi button. The same set every house wx app has (FreeSnip,
// Skein Downloader); about.cpp and image.cpp are their code under this namespace.
#pragma once
#include <wx/wx.h>
#include <wx/iconbndl.h>

namespace frontend {

// The Linux desktop file, metainfo, hicolor icon names and the Wayland app_id.
inline constexpr char appId[] = "io.github.tcottrill.C64Emu";

// The 256 px icon from packaging/icons (tools/make-icons.py), compiled in, scaled to s.
wxImage appIconImage(int s);
// Every icon size for a window: the exe's icon group on Windows, scaled PNGs elsewhere.
wxIconBundle appIcons();

// The About box: name, version, tagline, Theme choice (saved as "theme" in wxConfig).
void showAbout(wxWindow* parent);
// The saved theme, for wxApp::SetAppearance before the first window is created.
wxApp::Appearance savedAppearance();
// The drawn "Support me on Ko-fi" button; opens ko-fi.com/timcottrill. compact: the cup logo alone.
wxWindow* makeKofiButton(wxWindow* parent, bool compact = false);
// Opens the same page in the browser (the Help menu entry).
void openKofiPage();

}
