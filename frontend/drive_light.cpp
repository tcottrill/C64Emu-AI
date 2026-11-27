#include "drive_light.h"
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <algorithm>
#include <cmath>
#include <memory>

namespace frontend {

namespace {

// The LED is dark red when off and bright red when lit, each with a darker rim. Built on use:
// a wxColour must not be created before the toolkit is up (GTK).
wxColour led_off() { return wxColour(0x4A, 0x00, 0x00); }
wxColour led_off_rim() { return wxColour(0x1E, 0x00, 0x00); }
wxColour led_lit() { return wxColour(0xFF, 0x2A, 0x2A); }
wxColour led_lit_rim() { return wxColour(0x9A, 0x00, 0x00); }
wxColour led_highlight() { return wxColour(0xFF, 0xB4, 0xB4, 210); }

constexpr double diameter_of_height = 0.6;      // the circle's share of the field height

}   // namespace

DriveLight::DriveLight(wxWindow* parent) : wxWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetToolTip("Disk drive activity");
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    // A new monitor scale changes the sizes; a theme change changes the colours.
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& e) {
        e.Skip();
        InvalidateBestSize();
        Refresh();
    });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& e) {
        e.Skip();
        Refresh();
    });
}

void DriveLight::set(bool lit, int track) {
    if (lit == lit_ && track == track_) {
        return;
    }
    lit_ = lit;
    track_ = track;
    Refresh();
}

// Room for the circle and "T88": the status bar sizes its field from this.
wxSize DriveLight::DoGetBestClientSize() const {
    const wxFont font = GetParent()->GetFont();
    int text_width = 0;
    int text_height = 0;
    GetTextExtent("T88", &text_width, &text_height, nullptr, nullptr, &font);
    const int height = text_height + FromDIP(8);
    const int circle = int(std::lround(height * diameter_of_height));
    return wxSize(FromDIP(6) + circle + FromDIP(5) + text_width + FromDIP(6), height);
}

void DriveLight::paint() {
    wxAutoBufferedPaintDC dc(this);
    const wxColour background = GetParent()->GetBackgroundColour();
    dc.SetBackground(wxBrush(background));
    dc.Clear();
    const wxSize size = GetClientSize();
    const double diameter = size.y * diameter_of_height;
    const double left = FromDIP(6);
    const double centre_x = left + diameter / 2;
    const double centre_y = size.y / 2.0;
    {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (gc) {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetPen(wxPen(lit_ ? led_lit_rim() : led_off_rim(), std::max(1, FromDIP(1))));
            gc->SetBrush(wxBrush(lit_ ? led_lit() : led_off()));
            gc->DrawEllipse(centre_x - diameter / 2, centre_y - diameter / 2, diameter, diameter);
            if (lit_) {
                // A small highlight up and to the left, as a glowing lens has.
                const double highlight = diameter * 0.34;
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(wxBrush(led_highlight()));
                gc->DrawEllipse(centre_x - diameter * 0.26, centre_y - diameter * 0.30, highlight, highlight * 0.8);
            }
        }
    }
    if (track_ > 0) {
        const wxString text = wxString::Format("T%02d", track_);
        dc.SetFont(GetParent()->GetFont());
        dc.SetTextForeground(GetParent()->GetForegroundColour());
        const wxSize extent = dc.GetTextExtent(text);
        dc.DrawText(text, int(std::lround(left + diameter)) + FromDIP(5), (size.y - extent.y) / 2);
    }
}

}
