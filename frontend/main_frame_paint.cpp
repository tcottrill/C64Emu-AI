// MainFrame: the OpenGL canvas and context, painting, the window size for a scale, and fullscreen.
#include "main_frame.h"
#include <algorithm>
#include <cmath>

namespace frontend {

namespace {

// The emulator's frame: 384 x 262 pixels. NTSC shows 246 of the 262 rows, PAL all of them.
constexpr int frame_width = 384;
constexpr int frame_height = 262;
constexpr int ntsc_crop_rows = 8;               // rows cut at the top and at the bottom for NTSC
constexpr double ntsc_pixel_aspect = .75;       // C64 pixels are not square
constexpr double pal_pixel_aspect = .9375;

}   // namespace

wxImage image_of(const Frame& frame, bool pal) {
    int crop = pal ? 0 : ntsc_crop_rows;
    int height = frame_height - 2 * crop;
    wxImage image(frame_width, height);
    auto out = image.GetData();
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < frame_width; ++x) {
            uint32_t p = frame.pixels[(y + crop) * frame_width + x];
            *out++ = (p >> 16) & 255;
            *out++ = (p >> 8) & 255;
            *out++ = p & 255;
        }
    }
    return image;
}

// The picture is an OpenGL 3.3 core texture (see gl_view.cpp); the context is
// created now and made current in the first paint, once the window is realised.
void MainFrame::create_canvas() {
    // Emulator keys must bypass dialog navigation (notably Return/Tab).
    wxGLAttributes attrs;
    attrs.PlatformDefaults().RGBA().DoubleBuffer().Depth(0).EndList();
    canvas_ = new wxGLCanvas(this, attrs, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxWANTS_CHARS);
    wxGLContextAttrs context_attrs;
    context_attrs.PlatformDefaults().CoreProfile().OGLVersion(3, 3).EndList();
    context_ = std::make_unique<wxGLContext>(canvas_, nullptr, &context_attrs);
}

// The picture size for a scale, in pixels (C64 pixels are not square).
wxSize MainFrame::picture_size(int scale, bool pal) {
    const double aspect = pal ? pal_pixel_aspect : ntsc_pixel_aspect;
    return wxSize(int(frame_width * aspect * scale), (pal ? frame_height : frame_height - 2 * ntsc_crop_rows) * scale);
}

void MainFrame::size_window(int scale, bool pal) {
    // The canvas gets exactly the picture; the button row sets the least width,
    // so at small scales the picture is centred in a wider canvas (see paint()).
    GetSizer()->SetItemMinSize(canvas_, picture_size(scale, pal));
    // wxFrame's client size already excludes its status/menu bars.
    SetClientSize(GetSizer()->ComputeFittingClientSize(this));
    Layout();
}

void MainFrame::toggle_fullscreen() {
    release();
    ShowFullScreen(!IsFullScreen());
    bar_->Show(!IsFullScreen());
    Layout();    // fullscreen is the picture alone
    if (!IsFullScreen()) {
#ifdef __WXGTK__
        // GTK restores menu/status widgets asynchronously. Its cached
        // client area still excludes them until configure events settle.
        restore_size_ticks_ = 2;
#else
        size_window(state_.scale, state_.pal);
#endif
    }
    canvas_->Refresh(false);
    canvas_->SetFocus();
}

// Creates the GL objects on the first paint: the window must be realised before
// the context can be made current (GTK). A failure is reported once and ends the run.
bool MainFrame::init_gl() {
    if (gl_ready_) {
        return true;
    }
    if (gl_failed_) {
        return false;
    }
    std::string error;
    if (!context_->IsOK()) {
        error = "Unable to create an OpenGL 3.3 context. Check the display driver.";
    } else if (!canvas_->SetCurrent(*context_)) {
        error = "Unable to use the OpenGL context. Check the display driver.";
    } else if (!gl_.init(&error)) {
        // gl_.init reports the reason in error
    }
    if (!error.empty()) {
        gl_failed_ = true;
        exit_code_ = 1;
        CallAfter([this, error] {
            if (IsBeingDeleted()) {
                return;
            }
            begin_modal();
            wxMessageBox(wxString::FromUTF8(error), "C64 Emulator", wxOK | wxICON_ERROR, this);
            end_modal();
            Close();
        });
        return false;
    }
    canvas_->SetSwapInterval(1);   // present on the vertical blank
    if (!gl_.tv_available()) {
        GetMenuBar()->Enable(FilterTv, false);
    }
    gl_ready_ = true;
    return true;
}

// Frees the GL objects while the context can still be made current.
void MainFrame::release_gl() {
    if (gl_ready_ && canvas_->SetCurrent(*context_)) {
        gl_.shutdown();
    }
    gl_ready_ = false;
    gl_failed_ = true;
    context_.reset();   // failed: no late paint may start GL again
}

void MainFrame::paint() {
    wxPaintDC dc(canvas_);    // required even though GL does the drawing
    if (!init_gl()) {
        return;
    }
    canvas_->SetCurrent(*context_);
    const wxSize client = canvas_->GetClientSize();
    const double dpi = canvas_->GetContentScaleFactor();
    // Seconds for the TV faults that move (snow, wobble, hum bars); wrapped to keep the float precise.
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_time_).count();
    gl_.set_time(float(std::fmod(elapsed, 600.0)));
    const int width = std::max(1, int(client.x * dpi));
    const int height = std::max(1, int(client.y * dpi));
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (state_.frame) {
        // One picture shape everywhere: that of the window's scale steps (pixel
        // dimensions times the pixel aspect ratio), so nothing changes shape between
        // a window and fullscreen. The picture is centred; fullscreen leaves a small
        // margin. (The old fullscreen formula applied the pixel aspect ratio to a
        // 4:3 box, which squeezed the picture to about 1.07:1 on NTSC.)
        const wxSize unit = picture_size(1, state_.pal);
        const double aspect = double(unit.x) / unit.y;
        int w = width;
        int h = height;
        if (IsFullScreen()) {
            w = int(w * .98);
            h = int(h * .98);
        }
        if (double(w) / h >= aspect) {
            w = int(h * aspect + 0.5);
        } else {
            h = int(w / aspect + 0.5);
        }
        w = std::max(1, w);
        h = std::max(1, h);
        // GL's origin is the bottom left corner.
        glViewport((width - w) / 2, (height - h) / 2, w, h);
        if (uploaded_frame_ != state_.frame || uploaded_pal_ != state_.pal || !uploaded_) {
            const int crop = state_.pal ? 0 : ntsc_crop_rows;
            gl_.upload(state_.frame->pixels.data() + crop * frame_width, frame_width, frame_height - 2 * crop);
            uploaded_frame_ = state_.frame;
            uploaded_pal_ = state_.pal;
            uploaded_ = true;
        }
        // Settings > Screen Type (the enum order is the menu order).
        gl_.draw(static_cast<ScreenType>(filter_), w, h);
    }
    canvas_->SwapBuffers();
}

}
