#include "ui.h"
#include "app_icon.h"
#include <wx/mstream.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

namespace frontend {

// The 256 px icon from packaging/icons (tools/make-icons.py), compiled in, scaled to s.
wxImage appIconImage(int s)
{
 if (!wxImage::FindHandler(wxBITMAP_TYPE_PNG)) wxImage::AddHandler(new wxPNGHandler);
 wxMemoryInputStream in(appIconPng, sizeof appIconPng);
 wxImage image(in, wxBITMAP_TYPE_PNG);
 if (image.IsOk() && image.GetWidth() != s) image.Rescale(s, s, wxIMAGE_QUALITY_HIGH);
 return image;
}

wxIconBundle appIcons()
{
#ifdef __WXMSW__
 // Every size of the exe's "appicon" group (packaging/icons/c64emu.ico): wx gives the
 // title bar and taskbar the size for the window's DPI.
 wxIconBundle resource(wxString("appicon"), static_cast<WXHINSTANCE>(::GetModuleHandleW(nullptr)));
 if (!resource.IsEmpty()) return resource;
#endif
 wxIconBundle icons;
 for (int s : { 16, 20, 24, 32, 40, 48, 64, 128, 256 }) {
  wxIcon icon;
  icon.CopyFromBitmap(wxBitmap(appIconImage(s)));
  icons.AddIcon(icon);
 }
 return icons;
}

}
