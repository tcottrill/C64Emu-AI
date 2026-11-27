#include "tv_dialog.h"
#include <wx/wx.h>
#include <wx/spinctrl.h>
#include <wx/scrolwin.h>
#include <algorithm>
#include <cmath>

namespace frontend {

TvDialog::TvDialog(wxWindow* parent, GlView& view, std::function<void()> on_change)
    : wxDialog(parent, wxID_ANY, "TV Settings", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      view_(view), on_change_(std::move(on_change)) {
    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(new wxStaticText(this, wxID_ANY, "These settings apply to the TV screen type."), 0, wxALL, FromDIP(10));

    auto* preset_row = new wxBoxSizer(wxHORIZONTAL);
    preset_row->Add(new wxStaticText(this, wxID_ANY, "Preset"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    preset_ = new wxChoice(this, wxID_ANY);
    preset_->Append("Custom");
    for (int i = 0; i < GlView::tv_preset_count; ++i) preset_->Append(GlView::tv_preset_name(i));
    preset_row->Add(preset_, 1, wxEXPAND);
    outer->Add(preset_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    // Sixteen rows do not fit a small screen: the grid scrolls.
    auto* scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxBORDER_THEME);
    scroll->SetScrollRate(0, FromDIP(12));
    auto* grid = new wxFlexGridSizer(3, FromDIP(8), FromDIP(8));
    grid->AddGrowableCol(1);
    for (int i = 0; i < GlView::tv_knob_count; ++i) {
        const GlView::TvKnob& knob = GlView::tv_knob(i);
        grid->Add(new wxStaticText(scroll, wxID_ANY, knob.label), 0, wxALIGN_CENTER_VERTICAL);
        sliders_[i] = new wxSlider(scroll, wxID_ANY, 0, 0, 1000, wxDefaultPosition, FromDIP(wxSize(220, -1)));
        spins_[i] = new wxSpinCtrlDouble(scroll, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(90, -1)),
                                         wxSP_ARROW_KEYS, knob.low, knob.high, view_.tv_value(i), knob.step);
        spins_[i]->SetDigits(2);
        grid->Add(sliders_[i], 1, wxEXPAND);
        grid->Add(spins_[i], 0, wxALIGN_CENTER_VERTICAL);
        sliders_[i]->Bind(wxEVT_SLIDER, [this, i](wxCommandEvent&) {
            const GlView::TvKnob& k = GlView::tv_knob(i);
            changed(i, k.low + (k.high - k.low) * sliders_[i]->GetValue() / 1000.0f);
        });
        spins_[i]->Bind(wxEVT_SPINCTRLDOUBLE, [this, i](wxSpinDoubleEvent&) { changed(i, static_cast<float>(spins_[i]->GetValue())); });
        spins_[i]->Bind(wxEVT_KILL_FOCUS, [this, i](wxFocusEvent& event) {
            if (std::fabs(spins_[i]->GetValue() - view_.tv_value(i)) > 0.0051) changed(i, static_cast<float>(spins_[i]->GetValue()));
            event.Skip();
        });
    }
    auto* grid_box = new wxBoxSizer(wxVERTICAL);
    grid_box->Add(grid, 1, wxEXPAND | wxALL, FromDIP(8));
    scroll->SetSizer(grid_box);
    // About twelve rows are visible at first; the rest are a scroll away.
    const wxSize full = grid_box->GetMinSize();
    scroll->SetMinSize(wxSize(full.x + wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, this), std::min(full.y, FromDIP(400))));
    outer->Add(scroll, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(10));

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    auto* defaults = new wxButton(this, wxID_ANY, "Restore Defaults");
    buttons->Add(defaults);
    buttons->AddStretchSpacer();
    auto* close = new wxButton(this, wxID_CLOSE, "Close");
    buttons->Add(close);
    outer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizerAndFit(outer);
    SetMinSize(wxSize(GetSize().x, FromDIP(260)));

    preset_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        if (preset_->GetSelection() <= 0) return;
        view_.apply_tv_preset(preset_->GetSelection() - 1);
        sync();
        if (on_change_) on_change_();
    });
    defaults->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        view_.reset_tv_values();
        sync();
        if (on_change_) on_change_();
    });
    close->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Hide(); });
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) { Hide(); });
    sync();
}

void TvDialog::changed(int index, float value) {
    view_.set_tv_value(index, value);
    const float actual = view_.tv_value(index);
    const GlView::TvKnob& k = GlView::tv_knob(index);
    sliders_[index]->SetValue(static_cast<int>(std::lround((actual - k.low) * 1000.0f / (k.high - k.low))));
    spins_[index]->SetValue(actual);
    preset_->SetSelection(0);       // a hand-moved slider is a custom setting
    if (on_change_) on_change_();
}

void TvDialog::sync() {
    for (int i = 0; i < GlView::tv_knob_count; ++i) {
        const GlView::TvKnob& k = GlView::tv_knob(i);
        const float value = view_.tv_value(i);
        sliders_[i]->SetValue(static_cast<int>(std::lround((value - k.low) * 1000.0f / (k.high - k.low))));
        spins_[i]->SetValue(value);
    }
    preset_->SetSelection(view_.matching_tv_preset() + 1);   // -1 (none) selects "Custom"
}

}
