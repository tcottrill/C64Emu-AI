#pragma once
// Settings > TV Settings: one slider per TV-shader knob (see GlView::tv_knob), applied
// live. Modeless; closing it only hides it. The dialog reads and writes the values
// through the GlView it is given (numbers only, no GL calls) and calls on_change after
// every change so the owner can save them and repaint.
#include "gl_view.h"      // pulls in glew.h, which must precede wx's GL headers
#include <wx/dialog.h>
#include <functional>

class wxChoice;
class wxSlider;
class wxSpinCtrlDouble;

namespace frontend {

class TvDialog : public wxDialog {
public:
    TvDialog(wxWindow* parent, GlView& view, std::function<void()> on_change);
    // Re-reads every value from the GlView (after the owner changed them).
    void sync();
private:
    void changed(int index, float value);
    GlView& view_;
    std::function<void()> on_change_;
    wxChoice* preset_ = nullptr;
    wxSlider* sliders_[GlView::tv_knob_count] = {};
    wxSpinCtrlDouble* spins_[GlView::tv_knob_count] = {};
};

}
