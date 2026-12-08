#include "ui.h"
#include "app_icon.h"
#include "host/image/png_loader.h"
#include <cstdlib>
#include <filesystem>
#include <vector>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

namespace frontend {

wxImage imageFromPng(const unsigned char* data, size_t size)
{
 int w = 0, h = 0, channels = 0;
 unsigned char* pixels = png_loader::load_from_memory(data, int(size), &w, &h, &channels, png_loader::rgba);
 if (!pixels) return wxImage();
 const bool hasAlpha = channels == png_loader::gray_alpha || channels == png_loader::rgba;
 const size_t count = size_t(w) * size_t(h);
 // wxImage takes ownership of malloc'd buffers and frees them with free().
 auto* rgb = static_cast<unsigned char*>(std::malloc(count * 3));
 auto* alpha = hasAlpha ? static_cast<unsigned char*>(std::malloc(count)) : nullptr;
 if (!rgb || (hasAlpha && !alpha)) {
  std::free(rgb);
  std::free(alpha);
  png_loader::image_free(pixels);
  return wxImage();
 }
 for (size_t i = 0; i < count; ++i) {
  rgb[i * 3] = pixels[i * 4];
  rgb[i * 3 + 1] = pixels[i * 4 + 1];
  rgb[i * 3 + 2] = pixels[i * 4 + 2];
  if (alpha) alpha[i] = pixels[i * 4 + 3];
 }
 png_loader::image_free(pixels);
 return alpha ? wxImage(w, h, rgb, alpha) : wxImage(w, h, rgb);
}

bool savePng(const wxImage& image, const wxString& path)
{
 if (!image.IsOk()) return false;
 const int w = image.GetWidth(), h = image.GetHeight();
 const auto file = std::filesystem::u8path(path.utf8_str().data());
 if (!image.HasAlpha()) return png_loader::write_png(file, w, h, png_loader::rgb, image.GetData());
 const unsigned char* rgb = image.GetData();
 const unsigned char* alpha = image.GetAlpha();
 std::vector<unsigned char> rgba(size_t(w) * size_t(h) * 4);
 for (size_t i = 0, n = size_t(w) * size_t(h); i < n; ++i) {
  rgba[i * 4] = rgb[i * 3];
  rgba[i * 4 + 1] = rgb[i * 3 + 1];
  rgba[i * 4 + 2] = rgb[i * 3 + 2];
  rgba[i * 4 + 3] = alpha[i];
 }
 return png_loader::write_png(file, w, h, png_loader::rgba, rgba.data());
}

// The 256 px icon from packaging/icons (tools/make-icons.py), compiled in, scaled to s.
wxImage appIconImage(int s)
{
 wxImage image = imageFromPng(appIconPng, sizeof appIconPng);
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
