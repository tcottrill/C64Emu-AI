#include "gl_view.h"      // pulls in glew.h, which must precede wx's GL headers
#include "tv_dialog.h"
#include "keyboard_dialog.h"
#include <wx/wx.h>
#include <wx/display.h>
#include <wx/glcanvas.h>
#include <wx/stdpaths.h>
#include <wx/filename.h>
#include <wx/filedlg.h>
#include <wx/aboutdlg.h>
#include <wx/iconbndl.h>
#include <wx/mstream.h>
#include <wx/dirdlg.h>
#include <wx/config.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include "ui.h"
#include "worker.h"
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif
#include "sys_log.h"
#include "iniFile.h"
#ifdef __WXMSW__
#include "host/window/monitor_select.h"
#include "host/input/padin.h"
#include <mmsystem.h>
#endif
#include <filesystem>
#include <fstream>
#include <set>
#include <map>
#include <algorithm>
#include <cstring>

using namespace frontend;
namespace {
enum { Cart=wxID_HIGHEST+1,Eject,Prg,Disk,Reset,Pause,Shot,Pal,Ntsc,Lle,Hle,
       Scale1,Scale2,Scale3,Scale4,Port1,Port2,Arrows,Wasd,Numpad,Custom,Fullscreen,Warp,RomDir,PauseInactive,CaptureClick,
       FilterSmooth,FilterSharp,FilterCrisp,FilterTv,TvSettings,Open,KeyboardSettings };
// Saved names of the Settings > Screen Type choices, in menu order (they match ScreenType).
const char* const filter_names[]={"smooth","sharp","crisp","tv"};
Options options;
std::string smoke_output;
// --smoke-test (house switch, used by CTest and the package builds): open the real
// window with a synthetic picture, optionally the About box, optionally save what
// the window draws to a PNG, then exit. No ROMs, no audio, no settings written.
bool house_smoke=false, smoke_about=false;
int smoke_delay_ms=0;          // --smoke-ms N: how long --smoke-test waits before it captures and exits
int scaling_override=-1;      // --smooth / --sharp / --crisp / --tv: this run only, nothing saved
int tv_preset_override=-1;    // --tv-preset N: a TV preset for this run only, nothing saved
std::string tv_user_preset_name;                // --tv-preset NAME: a user preset (tv-presets folder), same rules
const TvPreset* tv_user_preset=nullptr;         // resolved in OnInit once the data folder is known
std::vector<TvPreset> tv_user_presets;
bool smoke_tv_dialog=false;   // --tv-dialog: open the TV settings at start (the smoke capture then shows them)
bool smoke_keyboard_dialog=false;   // --keyboard-dialog: open the Keyboard settings once the worker is ready (the smoke capture shows them)
wxString smoke_screenshot;
int result_code=0;
int initial_scale=3;
bool initial_pal=false;
#ifdef __WXMSW__
int starting_monitor=1, monitor_override=0;
std::string starting_monitor_id, monitor_id_override;
#endif

// wx portable key symbols -> persisted Windows-compatible application IDs.
#ifdef __WXGTK__
// Physical key position (Linux evdev scancode) -> the Windows VK that key has
// on a US keyboard. The C64 matrix is positional, so the main typing block is
// mapped by position: a layout-dependent character (AZERTY '&' on the 1 key,
// UK '#') must never be mistaken for a VK with the same number.
int positional_vk(int scancode) {
    static const unsigned char row_digits[]={'1','2','3','4','5','6','7','8','9','0',189,187};
    static const unsigned char row_q[]={'Q','W','E','R','T','Y','U','I','O','P',219,221};
    static const unsigned char row_a[]={'A','S','D','F','G','H','J','K','L',186,222,192};
    static const unsigned char row_z[]={220,'Z','X','C','V','B','N','M',188,190,191};
    if(scancode>=2&&scancode<=13)return row_digits[scancode-2];
    if(scancode>=16&&scancode<=27)return row_q[scancode-16];
    if(scancode>=30&&scancode<=41)return row_a[scancode-30];
    if(scancode>=43&&scancode<=53)return row_z[scancode-43];
    return 0;
}
#endif
int key_id(const wxKeyEvent& event) {
    int k=event.GetKeyCode();
#ifdef __WXGTK__
    // GTK reports the X11/Wayland hardware keycode, which is evdev + 8.
    if(int vk=positional_vk(int(event.GetRawKeyFlags())-8))return vk;
#endif
    if(k>=WXK_F1 && k<=WXK_F24) return 112+k-WXK_F1;
    if(k>=WXK_NUMPAD0 && k<=WXK_NUMPAD9) return 96+k-WXK_NUMPAD0;
    switch(k) {
    case WXK_SHIFT:
#ifdef __WXMSW__
        return (event.GetRawKeyFlags() & 0x00ff0000)==0x00360000 ? 161 : 160;
#else
        return event.GetRawKeyCode()==0xffe2 ? 161 : 160;
#endif
    case WXK_CONTROL:
#ifdef __WXMSW__
        return (event.GetRawKeyFlags() & 0x01000000) ? 163 : 162;
#else
        return event.GetRawKeyCode()==0xffe4 ? 163 : 162;
#endif
    case WXK_ALT:
#ifdef __WXMSW__
        return (event.GetRawKeyFlags() & 0x01000000) ? 165 : 164;
#else
        return event.GetRawKeyCode()==0xffea || event.GetRawKeyCode()==0xfe03 ? 165 : 164;
#endif
    case WXK_NUMPAD_ENTER: return 108;
    default: break;
    }
#ifdef __WXMSW__
    // For character keys wx reports the character of the active layout, while
    // Windows also hands us the layout-independent virtual key: use that. It
    // keeps every key binding persisted by the Raw Input frontend valid. Named
    // keys (numpad, navigation, function) keep the portable mapping below so
    // the numpad works the same with NumLock on or off.
    // WXK_NONE is what wx reports for letters of non-Latin layouts.
    const bool character_key=k==WXK_NONE||(k>=33&&k<256&&k!=WXK_DELETE);
    if(character_key&&event.GetRawKeyCode()>0&&event.GetRawKeyCode()<256)
        return int(event.GetRawKeyCode());
#endif
    switch(k) {
    case WXK_RETURN: return 13;
    case WXK_BACK: return 8; case WXK_TAB: return 9; case WXK_ESCAPE: return 27;
    case WXK_SPACE: return 32; case WXK_PAGEUP: return 33; case WXK_PAGEDOWN: return 34;
    case WXK_END: return 35; case WXK_HOME: return 36;
    case WXK_LEFT: return 37; case WXK_UP: return 38; case WXK_RIGHT: return 39; case WXK_DOWN: return 40;
    case WXK_INSERT: return 45; case WXK_DELETE: return 46;
    case WXK_PAUSE: return 19; case WXK_CAPITAL: return 20;
    case WXK_NUMLOCK: return 144; case WXK_SCROLL: return 145;
    case WXK_WINDOWS_LEFT: return 91; case WXK_WINDOWS_RIGHT: return 92; case WXK_WINDOWS_MENU: return 93;
    case WXK_SNAPSHOT: return 44;
    case WXK_NUMPAD_MULTIPLY: return 106; case WXK_NUMPAD_ADD: return 107;
    case WXK_NUMPAD_SUBTRACT: return 109; case WXK_NUMPAD_DIVIDE: return 111;
    case WXK_NUMPAD_DECIMAL: case WXK_NUMPAD_DELETE: return 110;
    case WXK_NUMPAD_INSERT: return 96; case WXK_NUMPAD_END: return 97; case WXK_NUMPAD_DOWN: return 98;
    case WXK_NUMPAD_PAGEDOWN: return 99; case WXK_NUMPAD_LEFT: return 100; case WXK_NUMPAD_BEGIN: return 101;
    case WXK_NUMPAD_RIGHT: return 102; case WXK_NUMPAD_HOME: return 103; case WXK_NUMPAD_UP: return 104; case WXK_NUMPAD_PAGEUP: return 105;
    case ';': case ':': return 186; case '=': case '+': return 187;
    case ',': case '<': return 188; case '-': case '_': return 189;
    case '.': case '>': return 190; case '/': case '?': return 191;
    case '`': case '~': return 192; case '[': case '{': return 219;
    case '\\': case '|': return 220; case ']': case '}': return 221;
    case '\'': case '"': return 222;
    default:
        // Only letters and digits share their number with a VK. Codes 33-47
        // are punctuation characters here but navigation keys as VKs.
        if((k>='0'&&k<='9')||(k>='A'&&k<='Z'))return k;
        return 0;
    }
}
wxImage image_of(const Frame& frame,bool pal) {
    int crop=pal ? 0 : 8, height=262-2*crop;
    wxImage image(384,height);
    auto out=image.GetData();
    for(int y=0;y<height;++y) for(int x=0;x<384;++x) {
        uint32_t p=frame.pixels[(y+crop)*384+x];
        *out++=(p>>16)&255; *out++=(p>>8)&255; *out++=p&255;
    }
    return image;
}
class MainFrame final:public wxFrame {
    Worker worker_;
    Snapshot state_;
    wxGLCanvas* canvas_=nullptr;
    std::unique_ptr<wxGLContext> context_;
    GlView gl_;
    TvDialog* tv_dialog_=nullptr;    // Settings > TV Settings; created on first use, a child of the frame
    const std::chrono::steady_clock::time_point start_time_=std::chrono::steady_clock::now();
    bool gl_ready_=false, gl_failed_=false;
    std::shared_ptr<const Frame> uploaded_frame_;   // the frame in the GL texture
    bool uploaded_pal_=false, uploaded_=false;
    wxPanel* bar_=nullptr;          // the button row; hidden in fullscreen
    wxButton* pause_button_=nullptr;
    wxTimer timer_{this};
    wxTimer smoke_timer_;            // --smoke-test: closes the window after a moment
    std::set<int> held_;
    bool closing_=false, manual_pause_=false;
    int modal_=0;                    // depth of open modal dialogs
    int scale_=0, smoke_stage_=0, smoke_ticks_=0;
    bool sized_pal_=false;
    uint64_t paused_frames_=0;
    uint64_t shown_error_=0;
    uint64_t shown_notice_=0;
    bool captured_=false;
    bool smoke_keyboard_opened_=false;
    bool pause_inactive_=true;       // Settings > Pause When Inactive
    bool capture_on_click_=false;    // Settings > Capture Mouse on Click
    int filter_=0;                   // Settings > Screen Type: 0 smooth, 1 sharp, 2 crisp, 3 tv
    bool parity_ok_=true;
    int restore_size_ticks_=0;
    std::atomic<bool> present_pending_{false};
#ifdef __WXMSW__
    std::map<int,monsel::MonitorDesc> monitor_items_;
    wxMenu* monitor_menu_=nullptr;
    monsel::MonitorDesc selected_monitor_;
#endif
public:
    MainFrame():wxFrame(nullptr,wxID_ANY,"Commodore 64 Emulator") {
        SetIcons(appIcons());
        auto bar=new wxMenuBar;
        auto file=new wxMenu;
        file->Append(Open,"&Open...\tCtrl+O"); file->AppendSeparator();
        file->Append(Cart,"Load &Cart..."); file->Append(Eject,"&Eject Cart");
        file->Append(Prg,"Load &PRG..."); file->Append(Disk,"Load &Disk...");
        file->AppendSeparator(); file->Append(RomDir,"Set R&OM Folder...");
        file->AppendSeparator(); file->Append(Reset,"&Reset");
        file->AppendCheckItem(Pause,"&Pause"); file->Append(Shot,"Save &Screenshot...");
        file->AppendSeparator(); file->Append(wxID_EXIT,"E&xit"); bar->Append(file,"&File");
        auto settings=new wxMenu;
        settings->AppendRadioItem(Ntsc,"&NTSC Video"); settings->AppendRadioItem(Pal,"&PAL Video");
        auto drive=new wxMenu; drive->AppendRadioItem(Lle,"&Low-level (1541)"); drive->AppendRadioItem(Hle,"&High-level (HLE)");
        settings->AppendSubMenu(drive,"&Drive");
        auto scale=new wxMenu; for(int i=0;i<4;++i) scale->AppendRadioItem(Scale1+i,wxString::Format("%dx",i+1));
        settings->AppendSubMenu(scale,"&Scale");
        auto port=new wxMenu; port->AppendRadioItem(Port1,"Port &1"); port->AppendRadioItem(Port2,"Port &2");
        settings->AppendSubMenu(port,"Joystick &Port");
        auto keys=new wxMenu; keys->AppendRadioItem(Arrows,"&Arrows + RCtrl"); keys->AppendRadioItem(Wasd,"&WASD + Space");
        keys->AppendRadioItem(Numpad,"&Numpad"); keys->AppendRadioItem(Custom,"&Custom..."); settings->AppendSubMenu(keys,"Joystick &Keys");
        settings->Append(KeyboardSettings,"&Keyboard...");
        settings->Append(Fullscreen,"Toggle &Fullscreen\tAlt+Enter"); settings->Append(Warp,"Toggle &Warp\tF11");
        // Window behaviour, kept with the theme in wxConfig (they are not emulator settings).
        pause_inactive_=wxConfigBase::Get()->ReadBool("pause_when_inactive",true);
        capture_on_click_=wxConfigBase::Get()->ReadBool("capture_mouse_on_click",false);
        {
            // "scaling_filter" replaced the earlier on/off "smooth_scaling" setting.
            const bool was_smooth=wxConfigBase::Get()->ReadBool("smooth_scaling",true);
            const wxString saved=wxConfigBase::Get()->Read("scaling_filter",was_smooth?"smooth":"sharp");
            filter_=0;
            for(int i=0;i<4;++i)if(saved==filter_names[i])filter_=i;
            if(scaling_override>=0)filter_=scaling_override;
        }
        auto filter=new wxMenu;
        filter->AppendRadioItem(FilterSmooth,"S&mooth");
        filter->AppendRadioItem(FilterSharp,"&Sharp (hard pixel edges)");
        filter->AppendRadioItem(FilterCrisp,"&Crisp (whole-number enlargement, then smoothed)");
        filter->AppendRadioItem(FilterTv,"&TV (composite: soft, with colour fringing)");
        filter->Check(FilterSmooth+filter_,true);
        settings->AppendSubMenu(filter,"Scree&n Type");
        settings->Append(TvSettings,"&TV Settings...");
        // The TV screen type's settings, one wxConfig value per knob, read before the first paint.
        for(int i=0;i<GlView::tv_knob_count;++i){const auto& knob=GlView::tv_knob(i);
            gl_.set_tv_value(i,float(wxConfigBase::Get()->ReadDouble(wxString("tv_")+knob.name,knob.initial)));}
        if(tv_preset_override>=0)gl_.apply_tv_preset(tv_preset_override);
        if(tv_user_preset)for(int i=0;i<GlView::tv_knob_count;++i)gl_.set_tv_value(i,tv_user_preset->values[i]);
        settings->AppendSeparator();
        settings->AppendCheckItem(PauseInactive,"Pause When &Inactive")->Check(pause_inactive_);
        settings->AppendCheckItem(CaptureClick,"&Capture Mouse on Click (F10 releases)")->Check(capture_on_click_);
#ifdef __WXMSW__
        monitor_menu_=new wxMenu;
        settings->AppendSubMenu(monitor_menu_,"Startup &Monitor");
        selected_monitor_=monsel::Select(starting_monitor,starting_monitor_id);
        refresh_monitors();
#endif
        bar->Append(settings,"&Settings");
        auto help=new wxMenu; help->Append(wxID_ABOUT,"&About..."); bar->Append(help,"&Help"); SetMenuBar(bar);
        wxAcceleratorEntry shortcuts[4];
        shortcuts[0].Set(wxACCEL_ALT,'/',wxID_ABOUT);
        shortcuts[1].Set(wxACCEL_ALT|wxACCEL_SHIFT,'/',wxID_ABOUT);
        shortcuts[2].Set(wxACCEL_ALT,WXK_RETURN,Fullscreen);
        shortcuts[3].Set(wxACCEL_NORMAL,WXK_F11,Warp);
        SetAcceleratorTable(wxAcceleratorTable(4,shortcuts));
        CreateStatusBar();
        // House layout: one row of plain native buttons for the everyday actions, with
        // the Ko-fi button and About at the far right. The menu bar keeps the settings.
        bar_=new wxPanel(this);
        auto row=new wxBoxSizer(wxHORIZONTAL);
        auto add=[&](const wxString& label,int id) {
            auto button=new wxButton(bar_,id,label);
            row->Add(button,0,(row->GetItemCount()?wxLEFT:0)|wxALIGN_CENTER_VERTICAL,FromDIP(6));
            return button;
        };
        add("Open...",Open);
        add("Reset",Reset); pause_button_=add("Pause",Pause); add("Screenshot...",Shot); add("Quit",wxID_EXIT);
        row->AddStretchSpacer();
        row->Add(makeKofiButton(bar_),0,wxLEFT|wxALIGN_CENTER_VERTICAL,FromDIP(12));
        add("About",wxID_ABOUT);
        auto bar_box=new wxBoxSizer(wxVERTICAL); bar_box->Add(row,0,wxALL|wxEXPAND,FromDIP(6)); bar_->SetSizer(bar_box);
        // A button click is the same command as its menu item. The keyboard goes back
        // to the C64 afterwards: a focused button would swallow Space and Return.
        bar_->Bind(wxEVT_BUTTON,[this](wxCommandEvent& e) {
            if(e.GetId()==Pause) { set_manual_pause(!manual_pause_); }
            else menu(e);
            if(!closing_&&!IsBeingDeleted())canvas_->SetFocus();
        });
        // Emulator keys must bypass dialog navigation (notably Return/Tab).
        // The picture is an OpenGL 3.3 core texture (see gl_view.cpp); the context is
        // created now and made current in the first paint, once the window is realised.
        wxGLAttributes attrs;
        attrs.PlatformDefaults().RGBA().DoubleBuffer().Depth(0).EndList();
        canvas_=new wxGLCanvas(this,attrs,wxID_ANY,wxDefaultPosition,wxDefaultSize,wxWANTS_CHARS);
        wxGLContextAttrs context_attrs;
        context_attrs.PlatformDefaults().CoreProfile().OGLVersion(3,3).EndList();
        context_=std::make_unique<wxGLContext>(canvas_,nullptr,&context_attrs);
        auto sizer=new wxBoxSizer(wxVERTICAL); sizer->Add(bar_,0,wxEXPAND); sizer->Add(canvas_,1,wxEXPAND); SetSizer(sizer);
        size_window(initial_scale,initial_pal);
#ifdef __WXMSW__
        center_on(selected_monitor_);
#else
        Centre();
#endif
        // Dropping a file opens it like File > Open. The canvas covers most of the window, so it takes drops too.
        DragAcceptFiles(true);canvas_->DragAcceptFiles(true);
        Bind(wxEVT_DROP_FILES,&MainFrame::dropped,this);canvas_->Bind(wxEVT_DROP_FILES,&MainFrame::dropped,this);
        canvas_->Bind(wxEVT_PAINT,[this](wxPaintEvent&){paint();});
        canvas_->Bind(wxEVT_SIZE,[this](wxSizeEvent& e){update_mouse_clip();canvas_->Refresh(false);e.Skip();});
        for(auto event:{wxEVT_LEFT_DOWN,wxEVT_RIGHT_DOWN,wxEVT_MIDDLE_DOWN,wxEVT_AUX1_DOWN,wxEVT_AUX2_DOWN})
            canvas_->Bind(event,[this](wxMouseEvent&) {
                // Capturing hides and confines the pointer (F10 releases it). It is an
                // option, off by default: a click otherwise just gives the C64 the keyboard.
                if(capture_on_click_||!smoke_output.empty())capture_mouse();else canvas_->SetFocus();
            });
        canvas_->Bind(wxEVT_MOUSE_CAPTURE_LOST,[this](wxMouseCaptureLostEvent&){release();});
        Bind(wxEVT_MOVE,[this](wxMoveEvent& e){update_mouse_clip();e.Skip();});
        canvas_->Bind(wxEVT_KEY_DOWN,[this](wxKeyEvent& e){key(e,true);});
        canvas_->Bind(wxEVT_KEY_UP,[this](wxKeyEvent& e){key(e,false);});
        canvas_->Bind(wxEVT_KILL_FOCUS,[this](wxFocusEvent& e){e.Skip();if(!IsBeingDeleted())release();});
        Bind(wxEVT_ACTIVATE,[this](wxActivateEvent& e){e.Skip();if(IsBeingDeleted())return;release(); if(smoke_output.empty())worker_.post({Action::Active,should_run(e.GetActive(),IsIconized())});});
        Bind(wxEVT_ICONIZE,[this](wxIconizeEvent& e){e.Skip();if(IsBeingDeleted())return;release();worker_.post({Action::Active,should_run(IsActive(),e.IsIconized())});});
        Bind(wxEVT_MENU_OPEN,[this](wxMenuEvent& e){e.Skip();if(IsBeingDeleted())return;release();worker_.post({Action::Active,0});});
        Bind(wxEVT_MENU_CLOSE,[this](wxMenuEvent& e){e.Skip();if(IsBeingDeleted())return;if(!modal_)worker_.post({Action::Active,should_run(IsActive(),IsIconized())});});
        Bind(wxEVT_MENU,&MainFrame::menu,this);
        Bind(wxEVT_CLOSE_WINDOW,[this](wxCloseEvent& e){
            if(state_.done) {worker_.join();release_gl();destroy_tv_dialog();Destroy();return;}
            closing_=true; release(); worker_.post({Action::Stop});
            if(e.CanVeto())e.Veto();
        });
        Bind(wxEVT_TIMER,&MainFrame::tick,this);
        // The worker announces each finished frame, so presentation follows the
        // emulation clock. The timer only drives menus, status and dialogs.
        worker_.on_frame=[this]{
            if(!present_pending_.exchange(true))CallAfter([this]{present_pending_=false;present();});
        };
        worker_.start(options); timer_.Start(16); Show(); canvas_->SetFocus();
        if(smoke_tv_dialog)CallAfter([this]{if(!closing_)show_tv_dialog();});
        if(house_smoke)start_house_smoke();
    }
    ~MainFrame() override { worker_.post({Action::Stop}); worker_.join(); }
    void present() {
        if(closing_||state_.done)return;
        auto latest=worker_.snapshot();
        if(latest.done)return;              // tick() owns shutdown handling
        state_=std::move(latest);
        canvas_->Refresh(false);
    }
    // The picture size for a scale, in pixels (C64 pixels are not square).
    static wxSize picture_size(int scale,bool pal) {
        return wxSize(int(384*(pal?.9375:.75)*scale),(pal?262:246)*scale);
    }
    void size_window(int scale,bool pal) {
        // The canvas gets exactly the picture; the button row sets the least width,
        // so at small scales the picture is centred in a wider canvas (see paint()).
        GetSizer()->SetItemMinSize(canvas_,picture_size(scale,pal));
        // wxFrame's client size already excludes its status/menu bars.
        SetClientSize(GetSizer()->ComputeFittingClientSize(this));
        Layout();
    }
    void set_manual_pause(bool paused) {
        manual_pause_=paused;
        GetMenuBar()->Check(Pause,paused);
        pause_button_->SetLabel(paused?"Resume":"Pause");
        worker_.post({Action::Pause,paused});
    }
    void update_mouse_clip() {
#ifdef __WXMSW__
        if(captured_&&canvas_){const auto p=canvas_->ClientToScreen(wxPoint(0,0));const auto s=canvas_->GetClientSize();RECT r{p.x,p.y,p.x+s.x,p.y+s.y};ClipCursor(&r);}
#endif
    }
    void capture_mouse() {
        canvas_->SetFocus();captured_=true;
#ifndef __WXMSW__
        if(!canvas_->HasCapture())canvas_->CaptureMouse();
#endif
        update_mouse_clip();canvas_->SetCursor(wxCursor(wxCURSOR_BLANK));
        SetTitle("Commodore 64 Emulator - Mouse Captured (F10 to release)");
    }
    void release() {
        held_.clear();worker_.post({Action::Release});
#ifdef __WXMSW__
        if(captured_)ClipCursor(nullptr);
#endif
        captured_=false;if(canvas_->HasCapture())canvas_->ReleaseMouse();canvas_->SetCursor(wxNullCursor);
        SetTitle("Commodore 64 Emulator");
    }
#ifdef __WXMSW__
    void center_on(const monsel::MonitorDesc& monitor) {
        RECT r=monsel::CenterInWorkArea(GetSize().x,GetSize().y,monitor);
        SetWindowPos((HWND)GetHandle(),nullptr,r.left,r.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    void refresh_monitors() {
        for(const auto& item:monitor_items_){monitor_menu_->Destroy(item.first);wxWindow::UnreserveControlId(item.first);}
        monitor_items_.clear();
        for(const auto& monitor:monsel::Enumerate()){
            int id=wxWindow::NewControlId();monitor_items_[id]=monitor;
            wxString label=wxString::Format("%d%s",monitor.number,monitor.primary?" (primary)":"");
            if(!monitor.friendlyName.empty())label+=" - "+wxString::FromUTF8(monitor.friendlyName);
            monitor_menu_->AppendRadioItem(id,label);
            if(monitor.handle==selected_monitor_.handle)monitor_menu_->Check(id,true);
        }
    }
    WXLRESULT MSWWindowProc(WXUINT message,WXWPARAM wParam,WXLPARAM lParam) override {
        if(message==WM_SYSCOMMAND){
            auto command=wParam&0xfff0;
            if(command==SC_KEYMENU&&lParam==0)return 0;
            if((command==SC_SCREENSAVE||command==SC_MONITORPOWER)&&!closing_&&!IsIconized())return 0;
        }
        if(message==WM_DEVICECHANGE)padin::device_change();   // a pad may have been plugged in: look at once
        if((message==WM_SYSKEYDOWN||message==WM_KEYDOWN)&&wParam==VK_F10&&canvas_){release();return 0;}
        if(message==WM_DISPLAYCHANGE&&monitor_menu_)CallAfter([this]{
            if(closing_)return;
            selected_monitor_=monsel::Select(starting_monitor,starting_monitor_id);refresh_monitors();
            RECT r{};GetWindowRect((HWND)GetHandle(),&r);
            if(!monsel::IsRectVisible(r)){if(IsFullScreen())ShowFullScreen(false);center_on(monsel::Primary());}
            update_mouse_clip();
        });
        return wxFrame::MSWWindowProc(message,wParam,lParam);
    }
#endif
    void key(wxKeyEvent& e,bool down) {
        int k=key_id(e);
        if(e.AltDown()&&(e.GetKeyCode()=='/'||e.GetKeyCode()=='?')){if(down&&!e.IsAutoRepeat())show_about();return;}
        if(k==121) {if(down)release();return;}
        if(k==122) {if(down&&!e.IsAutoRepeat())worker_.post({Action::Warp});return;}
        if(k==13&&e.AltDown()) {if(down&&!e.IsAutoRepeat())toggle_fullscreen();return;}
        if(e.ControlDown()&&!e.AltDown()&&k=='O') {if(down&&!e.IsAutoRepeat()&&!modal_&&!closing_)open_file();return;}   // File > Open (Ctrl+O): not a C64 key
        if(!k||modal_||closing_)return;
#ifdef __WXMSW__
        // With both Shift keys held, Windows reports only one key-up, for the
        // key released last. Release whichever Shift is physically up, or the
        // other one stays held in the C64 matrix until focus is lost.
        if(!down&&(k==160||k==161)) {
            for(int shift:{160,161})
                if(held_.count(shift)&&!(GetKeyState(shift)&0x8000)){held_.erase(shift);worker_.post({Action::Key,shift,0});}
            return;
        }
#endif
        if(down) {if(!held_.insert(k).second)return;} else held_.erase(k);
        worker_.post({Action::Key,k,down?1:0});
    }
    void toggle_fullscreen() {
        release();ShowFullScreen(!IsFullScreen());
        bar_->Show(!IsFullScreen());Layout();    // fullscreen is the picture alone
        if(!IsFullScreen()){
#ifdef __WXGTK__
            // GTK restores menu/status widgets asynchronously. Its cached
            // client area still excludes them until configure events settle.
            restore_size_ticks_=2;
#else
            size_window(state_.scale,state_.pal);
#endif
        }
        canvas_->Refresh(false);canvas_->SetFocus();
    }
    // Creates the GL objects on the first paint: the window must be realised before
    // the context can be made current (GTK). A failure is reported once and ends the run.
    bool init_gl() {
        if(gl_ready_)return true;
        if(gl_failed_)return false;
        std::string error;
        if(!context_->IsOK())error="Unable to create an OpenGL 3.3 context. Check the display driver.";
        else if(!canvas_->SetCurrent(*context_))error="Unable to use the OpenGL context. Check the display driver.";
        else if(!gl_.init(&error)){}
        if(!error.empty()){
            gl_failed_=true;result_code=1;
            CallAfter([this,error]{
                if(IsBeingDeleted())return;
                begin_modal();wxMessageBox(wxString::FromUTF8(error),"C64 Emulator",wxOK|wxICON_ERROR,this);end_modal();
                Close();
            });
            return false;
        }
        canvas_->SetSwapInterval(1);   // present on the vertical blank
        if(!gl_.tv_available())GetMenuBar()->Enable(FilterTv,false);
        gl_ready_=true;
        return true;
    }
    // Frees the GL objects while the context can still be made current.
    void release_gl() {
        if(gl_ready_&&canvas_->SetCurrent(*context_))gl_.shutdown();
        gl_ready_=false;gl_failed_=true;context_.reset();   // failed: no late paint may start GL again
    }
    void paint() {
        wxPaintDC dc(canvas_);    // required even though GL does the drawing
        if(!init_gl())return;
        canvas_->SetCurrent(*context_);
        const wxSize client=canvas_->GetClientSize();
        const double dpi=canvas_->GetContentScaleFactor();
        // Seconds for the TV faults that move (snow, wobble, hum bars); wrapped to keep the float precise.
        gl_.set_time(float(std::fmod(std::chrono::duration<double>(std::chrono::steady_clock::now()-start_time_).count(),600.0)));
        const int width=std::max(1,int(client.x*dpi)),height=std::max(1,int(client.y*dpi));
        glViewport(0,0,width,height);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
        if(state_.frame) {
            // One picture shape everywhere: that of the window's scale steps (pixel
            // dimensions times the pixel aspect ratio), so nothing changes shape between
            // a window and fullscreen. The picture is centred; fullscreen leaves a small
            // margin. (The old fullscreen formula applied the pixel aspect ratio to a
            // 4:3 box, which squeezed the picture to about 1.07:1 on NTSC.)
            const wxSize unit=picture_size(1,state_.pal);
            const double aspect=double(unit.x)/unit.y;
            int w=width,h=height;
            if(IsFullScreen()){w=int(w*.98);h=int(h*.98);}
            if(double(w)/h>=aspect)w=int(h*aspect+0.5);else h=int(w/aspect+0.5);
            w=std::max(1,w);h=std::max(1,h);
            // GL's origin is the bottom left corner.
            glViewport((width-w)/2,(height-h)/2,w,h);
            if(uploaded_frame_!=state_.frame||uploaded_pal_!=state_.pal||!uploaded_) {
                const int crop=state_.pal?0:8;
                gl_.upload(state_.frame->pixels.data()+crop*384,384,262-2*crop);
                uploaded_frame_=state_.frame;uploaded_pal_=state_.pal;uploaded_=true;
            }
            // Settings > Screen Type (the enum order is the menu order).
            gl_.draw(static_cast<ScreenType>(filter_),w,h);
        }
        canvas_->SwapBuffers();
    }
    void begin_modal(){++modal_;release();worker_.post({Action::Active,0});}
    void end_modal(){if(--modal_>0)return;worker_.post({Action::Active,should_run(IsActive(),IsIconized())});canvas_->SetFocus();}
    // Whether the emulation runs: never under a dialog; otherwise only in the
    // active, visible window, unless "Pause When Inactive" is switched off.
    bool should_run(bool active,bool iconized) const {
        if(modal_)return false;
        // The TV settings are used while watching the picture: losing activation to them is not inactivity.
        if(tv_dialog_&&tv_dialog_->IsShown()&&!iconized)return true;
        return !pause_inactive_||(active&&!iconized);
    }
    // Settings > TV Settings: modeless, the emulator keeps running (no begin_modal). Each change is saved at once.
    void show_tv_dialog() {
        if(!tv_dialog_){
            tv_dialog_=new TvDialog(this,gl_,[this]{
                for(int i=0;i<GlView::tv_knob_count;++i)wxConfigBase::Get()->Write(wxString("tv_")+GlView::tv_knob(i).name,double(gl_.tv_value(i)));
                wxConfigBase::Get()->Flush();
                if(canvas_)canvas_->Refresh(false);
            });
            // When it is shown or hidden the run state changes (see should_run).
            tv_dialog_->Bind(wxEVT_SHOW,[this](wxShowEvent& e){e.Skip();CallAfter([this]{if(!closing_&&!IsBeingDeleted())worker_.post({Action::Active,should_run(IsActive(),IsIconized())});});});
            // Beside the picture window when there is room, else over its right edge.
            const wxRect area=wxDisplay(wxDisplay::GetFromWindow(this)).GetClientArea();
            const wxSize size=tv_dialog_->GetSize();
            tv_dialog_->SetPosition(wxPoint(std::max(area.x,std::min(GetRect().GetRight()+8,area.GetRight()-size.x)),std::max(area.y,std::min(GetRect().y,area.GetBottom()-size.y))));
        }
        tv_dialog_->sync();
        tv_dialog_->Show();tv_dialog_->Raise();
    }
    void destroy_tv_dialog(){if(tv_dialog_){tv_dialog_->Destroy();tv_dialog_=nullptr;}}
    void show_about(){begin_modal();showAbout(this);end_modal();}
    // Settings > Keyboard: modal, so the emulator pauses and no key reaches the C64. The dialog edits a
    // draft; OK sends it to the worker (which saves it in the ini), Cancel changes nothing.
    void show_keyboard_dialog() {
        begin_modal();
        const JoystickKeyConfig& joy=state_.keys;
        KeyboardDialog dialog(this,state_.keyboard_mode,state_.key_bindings,{joy.key_up,joy.key_down,joy.key_left,joy.key_right,joy.key_fire});
        // --smoke-test ends the dialog from outside and must leave the settings alone.
        if(dialog.ShowModal()==wxID_OK&&!house_smoke){Command c{Action::Keyboard,dialog.mode()};c.path=dialog.bindings();worker_.post(c);}
        end_modal();
    }
    // Saves what a window draws as a PNG (smoke tests), as FreeSnip's saveWindow.
    static void save_window(wxTopLevelWindow* window,const wxString& path) {
#ifdef __WXGTK__
        // Rendering the widget tree also works on Wayland, where the screen cannot be read back.
        GtkWidget* widget=window->GetHandle();
        const int w=gtk_widget_get_allocated_width(widget),h=gtk_widget_get_allocated_height(widget);
        cairo_surface_t* surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,w,h);
        cairo_t* cr=cairo_create(surface);
        gtk_widget_draw(widget,cr);
        cairo_destroy(cr);
        cairo_surface_write_to_png(surface,path.utf8_str());
        cairo_surface_destroy(surface);
#else
        window->Raise();
        window->Update();
        const wxRect area=window->GetScreenRect();
        wxBitmap bitmap(area.GetSize());
        {
            wxMemoryDC memory(bitmap);
            wxScreenDC screen;
            memory.Blit(0,0,area.width,area.height,&screen,area.x,area.y);
        }
        bitmap.ConvertToImage().SaveFile(path,wxBITMAP_TYPE_PNG);
#endif
    }
    // --smoke-test: the window is up with the synthetic picture; optionally open
    // About, optionally save the top window as a PNG, then close everything.
    void start_house_smoke() {
        if(smoke_about)CallAfter([this]{show_about();});
        smoke_timer_.Bind(wxEVT_TIMER,[this](wxTimerEvent&) {
            wxTopLevelWindow* target=this;
            wxDialog* dialog=nullptr;
            // A modal dialog (About) is what the capture shows; the modeless TV dialog only with --tv-dialog.
            for(auto* window:wxTopLevelWindows)
                if(auto* d=wxDynamicCast(window,wxDialog);d&&d->IsShown()&&(d!=tv_dialog_||smoke_tv_dialog)){target=d;if(d!=tv_dialog_)dialog=d;}
            if(!smoke_screenshot.empty())save_window(target,smoke_screenshot);
            if(dialog)dialog->EndModal(wxID_OK);
            Close();
        });
        smoke_timer_.StartOnce(smoke_delay_ms>0?smoke_delay_ms:smoke_screenshot.empty()?700:1500);
    }
    void custom_keys() {
        begin_modal(); wxDialog dialog(this,wxID_ANY,"Configure Joystick Keys");
        auto box=new wxBoxSizer(wxVERTICAL);box->Add(new wxStaticText(&dialog,wxID_ANY,"Click a field and press a key to assign it."),0,wxALL,12);
        JoystickKeyConfig keys=state_.keys;int* values[]={&keys.key_up,&keys.key_down,&keys.key_left,&keys.key_right,&keys.key_fire};
        const char* labels[]={"Up","Down","Left","Right","Fire"};
        for(int i=0;i<5;++i){auto row=new wxBoxSizer(wxHORIZONTAL);row->Add(new wxStaticText(&dialog,wxID_ANY,labels[i]),1,wxALL,6);
            auto field=new wxTextCtrl(&dialog,wxID_ANY,wxString::FromUTF8(App_GetKeyName(*values[i])),wxDefaultPosition,wxSize(150,-1),wxTE_READONLY);
            int* value=values[i];field->Bind(wxEVT_KEY_DOWN,[field,value](wxKeyEvent& e){int k=key_id(e);if(k){*value=k;field->SetValue(wxString::FromUTF8(App_GetKeyName(k)));}});
            row->Add(field,0,wxALL,6);box->Add(row,0,wxEXPAND);}
        box->Add(dialog.CreateButtonSizer(wxOK|wxCANCEL),0,wxALL|wxALIGN_RIGHT,12);dialog.SetSizerAndFit(box);
        if(dialog.ShowModal()==wxID_OK){Command c{Action::Custom};c.keys=keys;worker_.post(c);}end_modal();
    }
    // File > Open and the Open button: the worker decides from the file what it is.
    void open_file() {
        begin_modal();
        wxFileDialog dialog(this,"Open C64 File",{},{},"C64 files (*.d64;*.g64;*.prg;*.p00;*.crt;*.bin)|*.d64;*.g64;*.prg;*.p00;*.crt;*.bin|Disk images (*.d64;*.g64)|*.d64;*.g64|Programs (*.prg;*.p00)|*.prg;*.p00|Cartridges (*.crt;*.bin)|*.crt;*.bin|All files|*",wxFD_OPEN|wxFD_FILE_MUST_EXIST);
        if(dialog.ShowModal()==wxID_OK){Command c{Action::Open};c.path=dialog.GetPath().ToUTF8().data();worker_.post(c);}
        end_modal();
    }
    void dropped(wxDropFilesEvent& e) {
        if(closing_||IsBeingDeleted()||modal_||e.GetNumberOfFiles()<1)return;
        Command c{Action::Open};c.path=e.GetFiles()[0].ToUTF8().data();worker_.post(c);
        canvas_->SetFocus();
    }
    void menu(wxCommandEvent& e) {
        int id=e.GetId(); if(closing_)return;
        if(id==Open){open_file();return;}
        if(id==wxID_EXIT){Close();return;}if(id==Fullscreen){toggle_fullscreen();return;}
        if(id==wxID_ABOUT){show_about();return;}
#ifdef __WXMSW__
        auto monitor=monitor_items_.find(id);
        if(monitor!=monitor_items_.end()){
            selected_monitor_=monitor->second;starting_monitor=selected_monitor_.number;starting_monitor_id=selected_monitor_.deviceId;
            release();bool full=IsFullScreen();if(full)toggle_fullscreen();center_on(selected_monitor_);if(full)toggle_fullscreen();
            Command c{Action::Monitor,starting_monitor};c.path=starting_monitor_id;worker_.post(c);return;
        }
#endif
        if(id==Custom){custom_keys();return;}
        if(id==TvSettings){show_tv_dialog();return;}
        if(id==KeyboardSettings){show_keyboard_dialog();return;}
        if(id>=FilterSmooth&&id<=FilterTv) {
            filter_=id-FilterSmooth;
            wxConfigBase::Get()->Write("scaling_filter",wxString(filter_names[filter_]));
            wxConfigBase::Get()->Flush();
            canvas_->Refresh(false);
            return;
        }
        if(id==PauseInactive||id==CaptureClick) {
            if(id==PauseInactive)pause_inactive_=e.IsChecked();else capture_on_click_=e.IsChecked();
            wxConfigBase::Get()->Write(id==PauseInactive?"pause_when_inactive":"capture_mouse_on_click",e.IsChecked());
            wxConfigBase::Get()->Flush();
            if(!capture_on_click_&&captured_)release();
            return;
        }
        if(id==RomDir) {
            begin_modal();
            wxDirDialog dialog(this,"Select the folder containing the C64 ROM files",wxString::FromUTF8(state_.roms),wxDD_DEFAULT_STYLE|wxDD_DIR_MUST_EXIST);
            if(dialog.ShowModal()==wxID_OK){Command c{Action::Roms};c.path=dialog.GetPath().ToUTF8().data();worker_.post(c);}
            end_modal();return;
        }
        if(id==Cart||id==Prg||id==Disk||id==Shot) {
            begin_modal();bool save=id==Shot;
            wxString filter=id==Cart?"Cartridges (*.crt;*.bin)|*.crt;*.bin|All files|*":id==Prg?"Programs (*.prg)|*.prg|All files|*":id==Disk?"Disk images (*.d64;*.g64)|*.d64;*.g64|All files|*":"PNG image (*.png)|*.png";
            wxFileDialog dialog(this,save?"Save Screenshot":"Load C64 File",{}, {},filter,save?wxFD_SAVE|wxFD_OVERWRITE_PROMPT:wxFD_OPEN|wxFD_FILE_MUST_EXIST);
            if(dialog.ShowModal()==wxID_OK){if(save){if(state_.frame&&!image_of(*state_.frame,state_.pal).SaveFile(dialog.GetPath(),wxBITMAP_TYPE_PNG))wxMessageBox("Unable to save screenshot.","Error",wxOK|wxICON_ERROR,this);}
                else {Command c{id==Cart?Action::Cart:id==Prg?Action::Prg:Action::Disk};c.path=dialog.GetPath().ToUTF8().data();worker_.post(c);}}
            end_modal();return;
        }
        if(id>=Scale1&&id<=Scale4){worker_.post({Action::Scale,id-Scale1+1});return;}
        if(id>=Arrows&&id<=Numpad){worker_.post({Action::Scheme,id-Arrows});return;}
        switch(id){
        case Reset:worker_.post({Action::Reset});break;case Eject:worker_.post({Action::Eject});break;
        case Pause:set_manual_pause(e.IsChecked());break;
        case Pal:case Ntsc:worker_.post({Action::Pal,id==Pal});break;
        case Lle:case Hle:worker_.post({Action::Drive,id==Lle});break;
        case Port1:case Port2:worker_.post({Action::Port,id==Port1?1:2});break;
        case Warp:worker_.post({Action::Warp});break;
        }
    }
    void tick(wxTimerEvent&) {
        state_=worker_.snapshot();
        // The timer keeps firing inside a modal dialog's event loop. Shutdown
        // waits for the dialog to close: destroying the frame under it is not safe.
        if(state_.done&&modal_)return;
        if(state_.done){worker_.join();timer_.Stop();if(!state_.error.empty()&&!closing_)wxMessageBox(wxString::FromUTF8(state_.error),"Error",wxOK|wxICON_ERROR,this);release_gl();destroy_tv_dialog();Destroy();return;}
        if(closing_)return;
        if(!state_.ready)return;
        if(restore_size_ticks_>0&&--restore_size_ticks_==0&&!IsFullScreen())size_window(state_.scale,state_.pal);
        if(scale_!=state_.scale||sized_pal_!=state_.pal){scale_=state_.scale;sized_pal_=state_.pal; if(!IsFullScreen())size_window(scale_,sized_pal_);}
        auto bar=GetMenuBar();bar->Check(state_.pal?Pal:Ntsc,true);bar->Check(state_.lle?Lle:Hle,true);bar->Enable(Lle,state_.lle_available);
        bar->Check(Scale1+state_.scale-1,true);bar->Check(state_.port==1?Port1:Port2,true);bar->Check(Arrows+state_.scheme,true);
        SetStatusText(wxString::Format("%s | %s | %s | %llu frames",state_.pal?"PAL":"NTSC",state_.lle?"1541":"HLE",state_.paused?(manual_pause_?"Paused":"Paused (inactive)"):state_.warp?"Warp":"Running",static_cast<unsigned long long>(state_.frames)));
        canvas_->Refresh(false);
        // One dialog at a time: a nested tick must not open another message
        // box, or re-enter the smoke sequence, while a dialog is up.
        if(modal_)return;
        if(!smoke_output.empty()){smoke();return;}
        // --keyboard-dialog: open it once, as soon as the worker has published the keyboard settings.
        if(house_smoke&&smoke_keyboard_dialog&&!smoke_keyboard_opened_){smoke_keyboard_opened_=true;CallAfter([this]{if(!closing_&&!IsBeingDeleted())show_keyboard_dialog();});}
        if(house_smoke)return;              // runs without ROMs: no error boxes
        if(!state_.error.empty()&&shown_error_!=state_.error_revision){shown_error_=state_.error_revision;begin_modal();wxMessageBox(wxString::FromUTF8(state_.error),"C64 Emulator",wxOK|wxICON_ERROR,this);end_modal();}
        if(!state_.notice.empty()&&shown_notice_!=state_.notice_revision){shown_notice_=state_.notice_revision;begin_modal();wxMessageBox(wxString::FromUTF8(state_.notice),"C64 Emulator",wxOK|wxICON_INFORMATION,this);end_modal();}
    }
    void smoke() {
        ++smoke_ticks_;
        if(smoke_ticks_>3600){std::ofstream report(std::filesystem::u8path(smoke_output+".txt"));report<<"FAIL timeout frames="<<state_.frames<<" ready="<<state_.basic_ready<<" error="<<state_.error<<"\n";result_code=2;Close();return;}
        // Booted: BASIC waits at READY., or a startup program has taken over. The
        // worker loads a startup program only after BASIC was ready, and a running
        // program is exactly when the READY. prompt is no longer current.
        if(smoke_stage_==0&&state_.frames>=240&&(state_.basic_ready||!options.startup.empty())){
            wxKeyEvent key_event(wxEVT_KEY_DOWN);
            key_event.m_keyCode=WXK_NUMPAD_DELETE;parity_ok_&=key_id(key_event)==110;
            key_event.m_keyCode=WXK_ALT;key_event.m_rawFlags=0x01000000;key_event.m_rawCode=0xffea;
            parity_ok_&=key_id(key_event)==165;
#ifdef __WXMSW__
            parity_ok_&=monsel::FromWindow((HWND)GetHandle()).handle==selected_monitor_.handle;
            wxMouseEvent click(wxEVT_RIGHT_DOWN);canvas_->GetEventHandler()->ProcessEvent(click);
            RECT clip{};GetClipCursor(&clip);auto origin=canvas_->ClientToScreen(wxPoint(0,0));
            parity_ok_&=captured_&&GetTitle().Contains("F10 to release")&&clip.left==origin.x&&clip.top==origin.y;
            SendMessageW((HWND)canvas_->GetHandle(),WM_SYSKEYDOWN,VK_F10,0);
            parity_ok_&=!captured_&&!GetTitle().Contains("Captured");
            release();
#endif
            // Exercise a real nested wx dialog loop; Cancel must not apply keys.
            const auto before=state_.keys;
            CallAfter([]{for(auto window:wxTopLevelWindows)if(auto dialog=wxDynamicCast(window,wxDialog))if(dialog->IsModal())dialog->EndModal(wxID_CANCEL);});
            custom_keys();
            if(state_.keys.key_up!=before.key_up){result_code=3;Close();return;}
            worker_.post({Action::Pause,1});smoke_stage_=1;smoke_ticks_=0;
        }
        else if(smoke_stage_==1&&state_.paused){paused_frames_=state_.frames;SetSize(850,640);toggle_fullscreen();worker_.post({Action::Scale,2});smoke_stage_=2;smoke_ticks_=0;}
        else if(smoke_stage_==2&&smoke_ticks_>20){
            toggle_fullscreen();smoke_stage_=3;smoke_ticks_=0;
        }
        else if(smoke_stage_==3&&smoke_ticks_>20){
            Layout();
            const int expected_width=int(384*(state_.pal?.9375:.75)*2);
            const int expected_height=(state_.pal?262:246)*2;
            bool ok=parity_ok_&&state_.frames==paused_frames_&&state_.loaded&&state_.frame&&state_.error.empty()
                // The picture height is exact; the button row may make the canvas wider.
                &&!IsFullScreen()&&canvas_->GetClientSize().y==expected_height&&canvas_->GetClientSize().x>=expected_width;
            if(state_.frame)ok=image_of(*state_.frame,state_.pal).SaveFile(wxString::FromUTF8(smoke_output+".png"),wxBITMAP_TYPE_PNG)&&ok;
            std::ofstream report(std::filesystem::u8path(smoke_output+".txt"));report<<(ok?"PASS":"FAIL")<<" frames="<<state_.frames<<" paused_resize_fullscreen=1 parity="<<parity_ok_<<" canvas="<<canvas_->GetClientSize().x<<"x"<<canvas_->GetClientSize().y<<"\n";
            result_code=ok?0:1;Close();Close();smoke_stage_=4;
        }
    }
};
class App final:public wxApp {
public:
    bool OnInit() override {
#ifdef __WXGTK__
        // The Wayland app_id / X11 class must match the .desktop file for the taskbar icon.
        g_set_prgname(appId);
#endif
        wxInitAllImageHandlers();SetAppName("C64Emu");SetVendorName("tcottrill");
        // The theme chosen in About lives in wxConfig (registry on Windows, a file on
        // Linux). The emulator's own settings stay in c64Emu.ini, shared with the
        // original Win32 frontend.
        wxConfigBase::Set(new wxConfig("C64Emu","tcottrill"));
        SetAppearance(savedAppearance());   // before the first window (Windows applies it only then)
        // Linux: settings go under ~/.local/share and ~/.config (XDG), not a dot folder in $HOME.
        wxStandardPaths::Get().SetFileLayout(wxStandardPaths::FileLayout_XDG);
        wxString data=wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
        options.roms=(data+"/roms/").ToUTF8().data();
        std::string explicit_data;
        for(int i=1;i<argc;++i){wxString arg=argv[i];auto next=[&](){return i+1<argc?std::string(wxString(argv[++i]).ToUTF8()):std::string();};
            if(arg=="--rom-dir"){options.roms=next();options.roms_explicit=true;}else if(arg=="--data-dir")explicit_data=next();else if(arg=="--config")options.config=next();
#ifdef __WXMSW__
            else if(arg=="--monitor"||arg=="-monitor"){wxString value=wxString::FromUTF8(next());long number=0;if(!value.ToLong(&number)||number<1||number>32767){wxMessageBox("Monitor must be a positive number.","C64 Emulator");return false;}monitor_override=int(number);monitor_id_override.clear();}
            else if(arg=="--monitor-id"||arg=="-monitorid")monitor_id_override=next();
#endif
            else if(arg=="--smooth")scaling_override=0;else if(arg=="--sharp")scaling_override=1;else if(arg=="--crisp")scaling_override=2;else if(arg=="--tv")scaling_override=3;
            else if(arg=="--tv-preset"){
                const wxString value=wxString::FromUTF8(next());long n=-1;
                if(value.ToLong(&n)){if(n<0||n>=GlView::tv_preset_count){wxMessageBox(wxString::Format("--tv-preset takes a number from 0 to %d, or the name of a preset you saved.",GlView::tv_preset_count-1),"C64 Emulator",wxOK|wxICON_ERROR);return false;}tv_preset_override=int(n);}
                else if(value.empty()){wxMessageBox("--tv-preset needs a number from 0 to "+wxString::Format("%d",GlView::tv_preset_count-1)+", or the name of a preset you saved.","C64 Emulator",wxOK|wxICON_ERROR);return false;}
                else tv_user_preset_name=value.ToUTF8().data();}
            else if(arg=="--tv-dialog")smoke_tv_dialog=true;else if(arg=="--keyboard-dialog")smoke_keyboard_dialog=true;
            else if(arg=="--smoke-test")house_smoke=true;else if(arg=="--about")smoke_about=true;else if(arg=="--smoke-ms")smoke_delay_ms=atoi(next().c_str());else if(arg=="--screenshot")smoke_screenshot=wxString::FromUTF8(next());
            else if(arg=="--smoke")smoke_output=next();else if(arg=="--silent")options.silent=true;else if(arg=="-cycle"||arg=="/cycle"||arg=="--cycle")options.cycle=true;
            else if(arg=="--help"){wxMessageBox("c64emu [--rom-dir PATH] [--data-dir PATH] [--config FILE] [--cycle] [--silent] [--smooth | --sharp | --crisp | --tv] [--tv-preset N|NAME] [--tv-dialog] [--keyboard-dialog] [FILE]\n\n--tv-preset: TV look, for this run only: N is 0 Good monitor, 1 Family TV, 2 Worn out; NAME is a preset you saved in TV Settings (the tv-presets folder). --tv-dialog: open TV Settings at start.\n\nTesting: --smoke-test [--about] [--keyboard-dialog] [--screenshot PNG] [--smoke-ms N]\n--keyboard-dialog: with --smoke-test, open Settings > Keyboard and capture it.","C64Emu");return false;}
            else if(arg.StartsWith("-")){wxMessageBox("Unknown option: "+arg+"\nRun with --help for the list of options.","C64 Emulator",wxOK|wxICON_ERROR);return false;}
            else options.startup=arg.ToUTF8().data();}
        if(!options.startup.empty())options.startup=std::filesystem::absolute(std::filesystem::u8path(options.startup)).u8string();
        options.roms=std::filesystem::absolute(std::filesystem::u8path(options.roms)).u8string()+"/";
        if(!options.config.empty())options.config=std::filesystem::absolute(std::filesystem::u8path(options.config)).u8string();
        if(!smoke_output.empty())smoke_output=std::filesystem::absolute(std::filesystem::u8path(smoke_output)).u8string();
        if(house_smoke) {
            // Nothing of the user's is read or written: no audio, a scratch data folder.
            options.silent=true;options.roms_explicit=true;
            if(!smoke_screenshot.empty()){wxFileName shot(smoke_screenshot);shot.MakeAbsolute();smoke_screenshot=shot.GetFullPath();}
            if(explicit_data.empty())explicit_data=std::string((wxStandardPaths::Get().GetTempDir()+"/c64emu-smoke-test").ToUTF8());
        }
        if(!explicit_data.empty())data=wxString::FromUTF8(explicit_data);
        else if(!wxFileExists(data+"/c64Emu.ini"))data=wxStandardPaths::Get().GetUserDataDir();
        if(!wxFileName::Mkdir(data,wxS_DIR_DEFAULT,wxPATH_MKDIR_FULL)&&!wxDirExists(data)){wxMessageBox("Cannot create the data folder:\n"+data,"C64 Emulator",wxOK|wxICON_ERROR);return false;}
        wxFileName data_path(data,wxEmptyString);data_path.MakeAbsolute();data=data_path.GetPath();
        wxSetWorkingDirectory(data);
        if(!tv_user_preset_name.empty()){
            tv_user_presets=load_tv_presets();
            const wxString wanted=wxString::FromUTF8(tv_user_preset_name.c_str());
            for(const TvPreset& p:tv_user_presets)if(wanted.CmpNoCase(wxString::FromUTF8(p.name.c_str()))==0){tv_user_preset=&p;break;}
            if(!tv_user_preset){wxMessageBox("There is no TV preset named \""+wanted+"\" in\n"+wxString::FromUTF8(tv_preset_folder().c_str()),"C64 Emulator",wxOK|wxICON_ERROR);return false;}
        }
        if(options.config.empty())options.config=std::string((data+"/c64Emu.ini").ToUTF8());
        // Read startup placement before the worker starts owning INI state.
        SetIniFile(options.config.c_str());
        initial_scale=std::clamp(get_config_int("Display","Scale",3),1,4);
        initial_pal=get_config_string(std::string("Video"),std::string("Standard"),std::string("NTSC"))=="PAL";
#ifdef __WXMSW__
        starting_monitor=monitor_override?monitor_override:get_config_int("main","starting_monitor",1);
        starting_monitor_id=monitor_override?"":get_config_string(std::string("main"),std::string("starting_monitor_id"),std::string());
        if(!monitor_id_override.empty())starting_monitor_id=monitor_id_override;
#endif
        LogOpen("c64Emu.log");if(!smoke_output.empty())Log::setLevel(Log::Level::Error);
#ifdef __WXMSW__
        // Timers and thread waits otherwise run on the 15.6 ms system tick,
        // which cannot pace 50/60 Hz frames evenly.
        timeBeginPeriod(1);
#endif
        new MainFrame;return true;
    }
    int OnRun() override {wxApp::OnRun();return result_code;}
    int OnExit() override {
#ifdef __WXMSW__
        timeEndPeriod(1);
#endif
        LogClose();return 0;
    }
};
}
wxIMPLEMENT_APP(App);
