#pragma once
// Settings > TV Settings: one slider per TV-shader knob (see GlView::tv_knob), applied
// live. Modeless; closing it only hides it. The dialog reads and writes the values
// through the GlView it is given (numbers only, no GL calls) and calls on_change after
// every change so the owner can save them and repaint.
// The Preset choice lists "Custom", the built-in presets, then the user's own presets
// (files in the tv-presets folder, see tv_presets.h) with Save As, Delete and Open Folder.
#include "gl_view.h"      // pulls in aae_gl.h, which must precede wx's GL headers
#include "tv_presets.h"
#include <wx/dialog.h>
#include <functional>
#include <vector>

class wxButton;
class wxChoice;
class wxSlider;
class wxSpinCtrlDouble;

namespace frontend {

class TvDialog : public wxDialog {
public:
    TvDialog(wxWindow* parent, GlView& view, std::function<void()> on_change);
    // Re-reads every value from the GlView (after the owner changed them) and the user's
    // preset files from disk, then selects the preset the values equal, else "Custom".
    void sync();
private:
    void changed(int index, float value);
    void reload_presets();          // refills the choice from the built-in and user presets
    void select_matching();         // the choice follows the current values
    void show_values();             // moves every slider and spin box to the GlView's values
    void update_buttons();
    int user_index() const;         // index into user_ of the selected user preset, or -1
    void save_as();
    void delete_selected();
    GlView& view_;
    std::function<void()> on_change_;
    std::vector<TvPreset> user_;
    wxChoice* preset_ = nullptr;
    wxButton* save_as_ = nullptr;
    wxButton* delete_ = nullptr;
    wxSlider* sliders_[GlView::tv_knob_count] = {};
    wxSpinCtrlDouble* spins_[GlView::tv_knob_count] = {};
};

}
