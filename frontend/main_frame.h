// The main window: menus, button row, the OpenGL picture, keyboard and mouse input, dialogs and
// settings. The class is implemented in several files, one per job:
//   main_frame.cpp          construction, shutdown, the 16 ms tick
//   main_frame_menu.cpp     menu bar, button row, menu and button commands, monitor menu
//   main_frame_paint.cpp    OpenGL, painting, window size, fullscreen
//   main_frame_input.cpp    keys, mouse capture, focus and pause logic, drag and drop
//   main_frame_dialogs.cpp  the dialogs the window opens
//   main_frame_test.cpp     the test harnesses (--smoke and --smoke-test)
#pragma once
#include "gl_view.h"      // pulls in aae_gl.h, which must precede wx's GL headers
#include "drive_light.h"
#include "launch_options.h"
#include "tv_dialog.h"
#include "worker.h"
#include <wx/wx.h>
#include <wx/glcanvas.h>
#include <wx/wrapsizer.h>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <set>
#ifdef __WXMSW__
#include "host/window/monitor_select.h"
#endif

namespace frontend {

// The C64 picture as a wx image, cropped like the window shows it (screenshots).
wxImage image_of(const Frame& frame, bool pal);

class MainFrame final : public wxFrame {
public:
    // exit_code receives the process exit code when the run fails (the App owns it).
    MainFrame(const LaunchOptions& launch, int& exit_code);
    ~MainFrame() override;

private:
    // Menu and button command IDs. The ranges Scale1..Scale4, Arrows..Numpad and
    // FilterSmooth..FilterTv and TapePlay..TapeEject are tested as ranges: keep their order.
    enum Id {
        Cart = wxID_HIGHEST + 1,
        Eject, Prg, Disk, Reset, Pause, Shot, Pal, Ntsc, Lle, Hle,
        Scale1, Scale2, Scale3, Scale4,
        Port1, Port2,
        Arrows, Wasd, Numpad, Custom,
        Fullscreen, Warp, RomDir, PauseInactive, CaptureClick,
        FilterSmooth, FilterSharp, FilterCrisp, FilterTv,
        TvSettings, Open, KeyboardSettings, ShowToolbar, Kofi,
        Tape, TapePlay, TapeStop, TapeRewind, TapeEject,   // TapePlay.. in App_TapeControl order
    };

    // Saved names of the Settings > Screen Type choices, in menu order (they match ScreenType).
    static constexpr const char* filter_names_[4] = {"smooth", "sharp", "crisp", "tv"};

    // --- construction (main_frame.cpp, main_frame_menu.cpp, main_frame_paint.cpp)
    void load_window_settings();
    void build_menu_bar();
    wxMenu* build_file_menu();
    wxMenu* build_settings_menu();
    void build_button_row();
    void build_status_bar();
    void create_canvas();
    void bind_events();

    // --- shutdown and the timer (main_frame.cpp)
    void on_close(wxCloseEvent& event);
    void present();
    void tick(wxTimerEvent&);
    void show_error_box(const std::string& text);
    void show_notice_box(const std::string& text);

    // --- menu and button commands (main_frame_menu.cpp)
    void on_command(wxCommandEvent& event);
    void on_button(wxCommandEvent& event);
    void choose_screen_type(int id);
    void toggle_window_option(int id, bool checked);
    void set_toolbar(bool show, bool save = true);
    // Saves a window setting in c64Emu.ini through the worker, which owns the file.
    void save_setting(const char* section, const char* key, std::string value);
    void choose_rom_folder();
    void load_or_save_file(int id);

    // --- picture and window (main_frame_paint.cpp)
    static wxSize picture_size(int scale, bool pal);
    int bar_height_for(int width);
    void size_window(int scale, bool pal);
    void on_size(wxSizeEvent& event);
    void place_drive_light();
    void update_drive_light();
    void toggle_fullscreen();
    bool init_gl();
    void release_gl();
    void paint();

    // --- keyboard, mouse, focus, pause (main_frame_input.cpp)
    void key(wxKeyEvent& event, bool down);
    void update_mouse_clip();
    void capture_mouse();
    void release();
    void on_canvas_click(wxMouseEvent& event);
    void on_activate(wxActivateEvent& event);
    void on_iconize(wxIconizeEvent& event);
    void on_menu_open(wxMenuEvent& event);
    void on_menu_close(wxMenuEvent& event);
    void on_kill_focus(wxFocusEvent& event);
    void dropped(wxDropFilesEvent& event);
    void set_manual_pause(bool paused);
    void begin_modal();
    void end_modal();
    bool should_run(bool active, bool iconized) const;

    // --- dialogs (main_frame_dialogs.cpp)
    void show_tv_dialog();
    void tv_settings_changed();
    void on_tv_dialog_show(wxShowEvent& event);
    void destroy_tv_dialog();
    void show_about();
    void show_keyboard_dialog();
    void custom_keys();
    void open_file();

    // --- test harnesses (main_frame_test.cpp)
    void start_house_smoke();
    void smoke();
    void smoke_check_input();
    void smoke_set_toolbar(bool show);
    void smoke_check_toolbar(bool shown);
    void smoke_report();

#ifdef __WXMSW__
    // --- Windows: startup monitor (main_frame_menu.cpp) and window messages (main_frame_input.cpp)
    void center_on(const monsel::MonitorDesc& monitor);
    void refresh_monitors();
    void select_monitor(const monsel::MonitorDesc& monitor);
    void monitors_changed();
    WXLRESULT MSWWindowProc(WXUINT message, WXWPARAM wParam, WXLPARAM lParam) override;
#endif

    // The command line and start-up settings; exit_code_ is the App's process exit code.
    LaunchOptions launch_;
    int& exit_code_;

    // The emulation thread and the state it last published.
    Worker worker_;
    Snapshot state_;
    std::atomic<bool> present_pending_{false};

    // Picture.
    wxGLCanvas* canvas_ = nullptr;
    std::unique_ptr<wxGLContext> context_;
    GlView gl_;
    const std::chrono::steady_clock::time_point start_time_ = std::chrono::steady_clock::now();
    bool gl_ready_ = false;
    bool gl_failed_ = false;
    std::shared_ptr<const Frame> uploaded_frame_;   // the frame in the GL texture
    bool uploaded_pal_ = false;
    bool uploaded_ = false;
    int filter_ = 0;                 // Settings > Screen Type: 0 smooth, 1 sharp, 2 crisp, 3 tv

    // Window.
    wxPanel* bar_ = nullptr;         // the button row; hidden in fullscreen and when show_toolbar_ is off
    bool show_toolbar_ = true;       // Settings > Show Toolbar (saved as [Display] ShowToolbar)
    wxWrapSizer* row_ = nullptr;     // the buttons; wraps onto more lines when the picture is narrow
    wxPanel* tail_ = nullptr;        // the Ko-fi cup and About, right-aligned when the row fits one line
    wxButton* pause_button_ = nullptr;
    DriveLight* drive_light_ = nullptr;   // in the second status bar field
    bool drive_led_seen_ = false;    // a snapshot reported the light on that no tick has shown yet
    int drive_led_ticks_ = 0;        // ticks the light stays lit, so a brief flash is visible
    TvDialog* tv_dialog_ = nullptr;  // Settings > TV Settings; created on first use, a child of the frame
    wxTimer timer_{this};
    int scale_ = 0;
    bool sized_pal_ = false;
    int restore_size_ticks_ = 0;

    // Input, focus and pause.
    std::set<int> held_;
    bool closing_ = false;
    bool manual_pause_ = false;
    int modal_ = 0;                  // depth of open modal dialogs
    bool captured_ = false;
    bool pause_inactive_ = true;     // Settings > Pause When Inactive
    bool capture_on_click_ = false;  // Settings > Capture Mouse on Click

    // Messages already shown to the user (revisions of the worker's error and notice).
    uint64_t shown_error_ = 0;
    uint64_t shown_notice_ = 0;

    // Test harnesses.
    wxTimer smoke_timer_;            // --smoke-test: closes the window after a moment
    int smoke_stage_ = 0;
    int smoke_ticks_ = 0;
    uint64_t paused_frames_ = 0;
    bool smoke_keyboard_opened_ = false;
    bool parity_ok_ = true;
    bool toolbar_ok_ = true;         // --smoke: the window followed Show Toolbar off and on
    bool smoke_toolbar_start_ = true;

#ifdef __WXMSW__
    std::map<int, monsel::MonitorDesc> monitor_items_;
    wxMenu* monitor_menu_ = nullptr;
    monsel::MonitorDesc selected_monitor_;
#endif
};

}
