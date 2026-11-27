// The disk drive light in the status bar: a round red LED like the one on the front of a 1541,
// and the head's track number beside it.
#pragma once
#include <wx/wx.h>

namespace frontend {

class DriveLight final : public wxWindow {
public:
    // parent is the status bar; the light takes its background, text colour and font.
    explicit DriveLight(wxWindow* parent);

    // Shows the light lit or dark and the track (0: no number). Repaints only when something changed.
    void set(bool lit, int track);

protected:
    wxSize DoGetBestClientSize() const override;

private:
    void paint();

    bool lit_ = false;
    int track_ = 0;
};

}
