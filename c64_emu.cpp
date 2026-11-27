// This is the emulator backend, setup and file loader. 

#include "c64_emu.h"
#include "sys_log.h"
#include "c64_keymap.h"
#ifdef C64_WX
#include "host/keys.h"
#include "host/audio/mixer.h"
#else
#include "rawinput.h"
#include "mixer.h"
#include "FrameLimiter.h"
#endif
#include "iniFile.h"
#include <string>
#include <thread>
#include <chrono>
#include <cstdio>
#include <algorithm>
#include <vector>

static std::string rom_directory;
static bool force_cycle = false;
static uint64_t frame_count = 0;
static bool silent_audio = false;
static int g_audio_rate = 44100;   // rate the mixer actually runs at
void App_SetSilent(bool silent) { silent_audio = silent; }
void App_SetRomDirectory(const std::string& path, bool cycle) { rom_directory = path; force_cycle = cycle; }
uint64_t App_FrameCount() { return frame_count; }

// =============================================================================
// INTERNAL STATE (Emulator Side)
// =============================================================================

// C64 System Core
static C64System* g_c64 = nullptr;
static bool g_romLoaded = false;

// Region / Timing
static bool g_video_is_pal = false; // default NTSC
static int  g_video_fps = 60;       // default NTSC

// Audio State
static bool g_audio_inited = false;
static int  g_sid_stream_id = -1;
static const int AUDIO_SAMPLE_RATE = 44100;

// Input State
static bool g_keys[256] = { false };

// =============================================================================
// JOYSTICK CONFIGURATION STATE
// =============================================================================
static int g_joystick_port = 2;  // Default to port 2 (most games use this)
// Numpad is the default keyboard-joystick so the arrow keys stay free to act as
// the C64 cursor keys (CRSR up/down/left/right). App_KeyCallback diverts any key
// matching the active scheme away from the keyboard matrix (see IsJoystickKey),
// so an arrows-based scheme would otherwise swallow the cursor keys entirely.
static JoystickKeyScheme g_joy_scheme = JOY_SCHEME_NUMPAD;

// Preset key configurations
static const JoystickKeyConfig g_joy_preset_arrows = {
    VK_UP,       // up
    VK_DOWN,     // down
    VK_LEFT,     // left
    VK_RIGHT,    // right
    VK_RCONTROL  // fire
};

static const JoystickKeyConfig g_joy_preset_wasd = {
    'W',         // up
    'S',         // down
    'A',         // left
    'D',         // right
    VK_SPACE     // fire
};

static const JoystickKeyConfig g_joy_preset_numpad = {
    VK_NUMPAD8,  // up
    VK_NUMPAD2,  // down
    VK_NUMPAD4,  // left
    VK_NUMPAD6,  // right
    VK_NUMPAD0   // fire
};

// Custom key config (starts as copy of arrows)
static JoystickKeyConfig g_joy_custom = {
    VK_UP,       // up
    VK_DOWN,     // down
    VK_LEFT,     // left
    VK_RIGHT,    // right
    VK_RCONTROL  // fire
};

// Get current active key config based on scheme
static const JoystickKeyConfig& GetActiveJoyConfig()
{
    switch (g_joy_scheme) {
        case JOY_SCHEME_WASD:   return g_joy_preset_wasd;
        case JOY_SCHEME_NUMPAD: return g_joy_preset_numpad;
        case JOY_SCHEME_CUSTOM: return g_joy_custom;
        case JOY_SCHEME_ARROWS:
        default:                return g_joy_preset_arrows;
    }
}

// =============================================================================
// HELPER: Audio Re-initialization
// =============================================================================
static void ReinitAudioForVideoStandard()
{
    if (silent_audio) return;
	LOG_INFO("ReinitAudio: Starting audio reinit for %d fps", g_video_fps);

	// 1. Stop existing stream
	if (g_audio_inited && g_sid_stream_id >= 0) {
		stream_stop(g_sid_stream_id, 0);
		g_sid_stream_id = -1;
	}

	// 2. Shutdown mixer
	if (g_audio_inited) {
		mixer_end();
		g_audio_inited = false;
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}

	// 3. Init mixer
	if (!mixer_init(AUDIO_SAMPLE_RATE, g_video_fps)) {
		LOG_ERROR("ReinitAudio: Failed to init mixer!");
		return;
	}

	// The backend may grant a different rate than requested (ALSA commonly
	// gives 48000). The stream buffer is sized from the granted rate, so the
	// core has to generate samples at that rate too.
	g_audio_rate = AUDIO_SAMPLE_RATE;
#ifdef C64_WX
	if (mixer_get_output_rate() > 0) g_audio_rate = mixer_get_output_rate();
#endif
	if (g_c64) g_c64->bus.init_audio(g_audio_rate, g_video_fps);

	// 4. Start new stream
	stream_start(0, 0, 16, g_video_fps, false);
	g_sid_stream_id = 0;
	g_audio_inited = true;

	LOG_INFO("ReinitAudio: Complete at %d Hz", g_audio_rate);
}

// =============================================================================
// KEYBOARD MAPPING
// =============================================================================
// What a PC key does is decided by c64keymap::resolve_key (c64_keymap.cpp): the
// layout (Symbolic or Positional) plus the user's per-key overrides. This file
// only holds the settings, presses the result and remembers it per key so the
// key-up releases exactly what the key-down pressed.
// =============================================================================

// The key numbers in c64_keymap.h are the C64Keyboard::KeyCode values.
static_assert(c64keymap::K_DEL == C64Keyboard::C64_KEY_DEL && c64keymap::K_LSHIFT == C64Keyboard::C64_KEY_LSHIFT &&
	c64keymap::K_RSHIFT == C64Keyboard::C64_KEY_RSHIFT && c64keymap::K_STOP == C64Keyboard::C64_KEY_STOP &&
	c64keymap::K_CBM == C64Keyboard::C64_KEY_CBM && c64keymap::K_AT == C64Keyboard::C64_KEY_AT &&
	c64keymap::K_Q == C64Keyboard::C64_KEY_Q && c64keymap::K_1 == C64Keyboard::C64_KEY_1,
	"c64_keymap.h key numbers must match C64Keyboard::KeyCode");

static c64keymap::KeyboardMode g_kbd_mode = c64keymap::KeyboardMode::Symbolic;
static c64keymap::KeyBindings g_kbd_bindings = c64keymap::default_bindings();
static c64keymap::KeyResult g_activeCombo[256]; // per-vk pressed keys so key-up releases correctly

static void C64Combo_Press(const c64keymap::KeyResult& c)
{
	for (uint8_t i = 0; i < c.count; ++i) {
		g_c64->key_down(static_cast<C64Keyboard::KeyCode>(c.keys[i]));
	}
}

static void C64Combo_Release(const c64keymap::KeyResult& c)
{
	for (int i = (int)c.count - 1; i >= 0; --i) {
		g_c64->key_up(static_cast<C64Keyboard::KeyCode>(c.keys[i]));
	}
}

void InitKeyboardMapping()
{
	// Clear per-vk active combos.
	for (int i = 0; i < 256; ++i) {
		g_activeCombo[i] = c64keymap::KeyResult();
	}
}

static void LoadKeyboardSettings()
{
	g_kbd_mode = c64keymap::mode_from_name(get_config_string(std::string("Keyboard"), std::string("Mode"), std::string("symbolic")));
	g_kbd_bindings = c64keymap::deserialize_bindings(get_config_string(std::string("Keyboard"), std::string("Bindings"), std::string()));
	LOG_INFO("Loaded ini: Keyboard.Mode=%s, %d key override(s)", c64keymap::mode_name(g_kbd_mode),
		(int)std::count_if(g_kbd_bindings.begin(), g_kbd_bindings.end(), [](int a) { return a != c64keymap::ACTION_DEFAULT; }));
}


// =============================================================================
// PUBLIC INTERFACE IMPLEMENTATION
// =============================================================================

void App_SetVideoStandard(bool pal)
{
	LOG_INFO("App: Switching to %s mode", pal ? "PAL" : "NTSC");

	g_video_is_pal = pal;
	g_video_fps = pal ? 50 : 60;

	// Persist to ini
	set_config_string("Video", "Standard", pal ? "PAL" : "NTSC");

	if (g_c64) {
		g_c64->set_video_standard(pal);
	}

	// Audio depends on FPS
	ReinitAudioForVideoStandard();

	// Frame limiter depends on FPS
#ifndef C64_WX
	FrameLimiter::Shutdown();
	FrameLimiter::Init((double)g_video_fps);
#endif
}

bool App_IsPAL() { return g_video_is_pal; }
int  App_GetFPS() { return g_video_fps; }

// --- Drive mode (low-level 1541 vs high-level KERNAL-trap) --------------------
static std::string g_mounted_disk;     // last mounted .d64 (re-mounted on mode switch)

bool App_DriveLLEAvailable() { return g_c64 && g_c64->bus.drive_lle.rom_loaded(); }
bool App_IsDriveLLE()        { return g_c64 && g_c64->bus.drive_mode == C64Bus::DRIVE_LLE; }

void App_SetDriveMode(bool lle)
{
	if (!g_c64) return;
	if (lle && !g_c64->bus.drive_lle.rom_loaded()) {
		LOG_ERROR("Cannot select low-level drive: dos1541 ROM not loaded");
		return;                          // can't go LLE without the DOS ROM
	}
	g_c64->bus.drive_mode = lle ? C64Bus::DRIVE_LLE : C64Bus::DRIVE_HLE;
	set_config_string("Drive", "Mode", lle ? "lle" : "hle");
	LOG_INFO("Drive mode -> %s", lle ? "LLE" : "HLE");
	// Re-mount the current disk into the now-active drive so it's ready to use.
	if (!g_mounted_disk.empty()) g_c64->mount_d64(g_mounted_disk);
}
bool App_IsRomLoaded() { return g_romLoaded; }

const uint32_t* App_GetDisplayBuffer()
{
	if (g_c64 && g_romLoaded) {
		return g_c64->get_display();
	}
	return nullptr;
}

// =============================================================================
// JOYSTICK CONFIGURATION API
// =============================================================================

void App_SetJoystickPort(int port)
{
    if (port == 1 || port == 2) {
        g_joystick_port = port;
        set_config_int("Joystick", "Port", g_joystick_port);
        LOG_INFO("Joystick port set to %d", port);
    }
}

int App_GetJoystickPort()
{
    return g_joystick_port;
}

void App_SetJoystickKeyScheme(JoystickKeyScheme scheme)
{
    g_joy_scheme = scheme;
    set_config_int("Joystick", "KeyScheme", (int)g_joy_scheme);
    const char* scheme_names[] = { "Arrows", "WASD", "Numpad", "Custom" };
    LOG_INFO("Joystick key scheme set to %s", scheme_names[scheme]);
}

JoystickKeyScheme App_GetJoystickKeyScheme()
{
    return g_joy_scheme;
}

void App_SetJoystickKeys(const JoystickKeyConfig& config)
{
    g_joy_custom = config;
    g_joy_scheme = JOY_SCHEME_CUSTOM;

    // Persist all custom keys and the scheme
    set_config_int("Joystick", "KeyScheme", (int)g_joy_scheme);
    set_config_int("Joystick", "KeyUp",    g_joy_custom.key_up);
    set_config_int("Joystick", "KeyDown",  g_joy_custom.key_down);
    set_config_int("Joystick", "KeyLeft",  g_joy_custom.key_left);
    set_config_int("Joystick", "KeyRight", g_joy_custom.key_right);
    set_config_int("Joystick", "KeyFire",  g_joy_custom.key_fire);

    LOG_INFO("Custom joystick keys configured and saved");
}

JoystickKeyConfig App_GetJoystickKeys()
{
    return GetActiveJoyConfig();
}

// Helper to get human-readable key name
const char* App_GetKeyName(int vk_key)
{
    static char buf[32];
    
    // Common special keys
    switch (vk_key) {
        case VK_UP:       return "Up";
        case VK_DOWN:     return "Down";
        case VK_LEFT:     return "Left";
        case VK_RIGHT:    return "Right";
        case VK_SPACE:    return "Space";
        case VK_RETURN:   return "Enter";
        case VK_LCONTROL: return "LCtrl";
        case VK_RCONTROL: return "RCtrl";
        case VK_LSHIFT:   return "LShift";
        case VK_RSHIFT:   return "RShift";
        case VK_LMENU:    return "LAlt";
        case VK_RMENU:    return "RAlt";
        case VK_NUMPAD0:  return "Num0";
        case VK_NUMPAD1:  return "Num1";
        case VK_NUMPAD2:  return "Num2";
        case VK_NUMPAD3:  return "Num3";
        case VK_NUMPAD4:  return "Num4";
        case VK_NUMPAD5:  return "Num5";
        case VK_NUMPAD6:  return "Num6";
        case VK_NUMPAD7:  return "Num7";
        case VK_NUMPAD8:  return "Num8";
        case VK_NUMPAD9:  return "Num9";
        case VK_TAB:      return "Tab";
        case VK_BACK:     return "Backspace";
        case VK_DELETE:   return "Delete";
        case VK_INSERT:   return "Insert";
        case VK_HOME:     return "Home";
        case VK_END:      return "End";
        case VK_PRIOR:    return "PageUp";
        case VK_NEXT:     return "PageDown";
        default: break;
    }
    
    // Letters and numbers
    if (vk_key >= 'A' && vk_key <= 'Z') {
        buf[0] = (char)vk_key;
        buf[1] = '\0';
        return buf;
    }
    if (vk_key >= '0' && vk_key <= '9') {
        buf[0] = (char)vk_key;
        buf[1] = '\0';
        return buf;
    }
    
    // Function keys
    if (vk_key >= VK_F1 && vk_key <= VK_F12) {
        std::snprintf(buf, sizeof(buf), "F%d", vk_key - VK_F1 + 1);
        return buf;
    }
    
    std::snprintf(buf, sizeof(buf), "0x%02X", vk_key);
    return buf;
}

// =============================================================================
// INPUT HANDLING
// =============================================================================

// Check if a key is currently a joystick key (to avoid double-mapping)
static bool IsJoystickKey(int vk_key)
{
    const JoystickKeyConfig& cfg = GetActiveJoyConfig();
    return (vk_key == cfg.key_up || 
            vk_key == cfg.key_down || 
            vk_key == cfg.key_left || 
            vk_key == cfg.key_right || 
            vk_key == cfg.key_fire);
}

void UpdateJoystick() {
	if (!g_c64) return;
	g_c64->bus.joystick1.reset();
	g_c64->bus.joystick2.reset();

	g_c64->update_joystick(); // XInput

	// Get current key configuration
	const JoystickKeyConfig& cfg = GetActiveJoyConfig();
	
	// Check configured keys (primary keys based on current scheme)
	bool up    = g_keys[cfg.key_up    & 0xFF];
	bool down  = g_keys[cfg.key_down  & 0xFF];
	bool left  = g_keys[cfg.key_left  & 0xFF];
	bool right = g_keys[cfg.key_right & 0xFF];
	bool fire  = g_keys[cfg.key_fire  & 0xFF];

	// Apply to configured port
	if (up)    g_c64->set_joystick_button(g_joystick_port, C64Joystick::JOY_UP, true);
	if (down)  g_c64->set_joystick_button(g_joystick_port, C64Joystick::JOY_DOWN, true);
	if (left)  g_c64->set_joystick_button(g_joystick_port, C64Joystick::JOY_LEFT, true);
	if (right) g_c64->set_joystick_button(g_joystick_port, C64Joystick::JOY_RIGHT, true);
	if (fire)  g_c64->set_joystick_button(g_joystick_port, C64Joystick::JOY_FIRE, true);
}

void App_KeyCallback(int vk_key, int scancode, int action, int mods)
{
	(void)scancode;
	(void)mods;

	// Track raw key state for other subsystems (joystick emu, UI, etc.)
	if (vk_key >= 0 && vk_key < 256) {
		g_keys[vk_key] = (action != 0);
	}

	if (!g_c64) return;
	if (vk_key < 0 || vk_key >= 256) return;

	// -------------------------------------------------------------------------
	// KEY UP: release whatever this vk_key pressed on its key-down, whatever the
	// layout, bindings, joystick scheme or Shift state are now.
	// -------------------------------------------------------------------------
	if (action == 0) {
		if (g_activeCombo[vk_key].count > 0) {
			C64Combo_Release(g_activeCombo[vk_key]);
			g_activeCombo[vk_key].count = 0;
		}
		return;
	}

	// -------------------------------------------------------------------------
	// Skip keyboard mapping for joystick keys to prevent conflicts
	// -------------------------------------------------------------------------
	if (IsJoystickKey(vk_key)) {
		// Joystick keys are handled in UpdateJoystick(), not keyboard matrix
		return;
	}

	// -------------------------------------------------------------------------
	// KEY DOWN: ask the key map what this key does (layout + overrides).
	// -------------------------------------------------------------------------
	// Symbolic layout needs the Shift state; the PC Shift keys are not passed on.
	const bool shiftHeld = (g_keys[KEY_LSHIFT] || g_keys[KEY_RSHIFT]) ? true : false;
	const c64keymap::KeyResult result = c64keymap::resolve_key(g_kbd_mode, g_kbd_bindings, vk_key, shiftHeld);

	// RESTORE is not part of the keyboard matrix; it triggers NMI, on key-down only
	// (default key F12).
	if (result.restore) {
		LOG_DEBUG("RESTORE: NMI (vk %d)", vk_key);
		g_c64->bus.press_restore();   // pulses the /NMI line shared with CIA2
	}

	if (result.count > 0) {
		// A repeated key-down must not leave an earlier press behind.
		if (g_activeCombo[vk_key].count > 0) C64Combo_Release(g_activeCombo[vk_key]);
		C64Combo_Press(result);
		g_activeCombo[vk_key] = result;
	}
}

// =============================================================================
// KEYBOARD SETTINGS API (emulation thread)
// =============================================================================

void App_SetKeyboardMode(int mode)
{
	const c64keymap::KeyboardMode m = mode == (int)c64keymap::KeyboardMode::Positional
		? c64keymap::KeyboardMode::Positional : c64keymap::KeyboardMode::Symbolic;
	App_ReleaseInput();
	g_kbd_mode = m;
	set_config_string("Keyboard", "Mode", c64keymap::mode_name(g_kbd_mode));
	LOG_INFO("Keyboard layout set to %s", c64keymap::mode_name(g_kbd_mode));
}

int App_GetKeyboardMode() { return (int)g_kbd_mode; }

void App_SetKeyBindings(const std::string& serialized)
{
	App_ReleaseInput();
	g_kbd_bindings = c64keymap::deserialize_bindings(serialized);
	const std::string text = c64keymap::serialize_bindings(g_kbd_bindings);
	set_config_string("Keyboard", "Bindings", text);
	LOG_INFO("Keyboard overrides saved: %s", text.empty() ? "(none)" : text.c_str());
}

std::string App_GetKeyBindings() { return c64keymap::serialize_bindings(g_kbd_bindings); }


// =============================================================================
// LIFECYCLE
// =============================================================================

bool App_Init() {
	LOG_INFO("Initializing App / C64 Core");

	InitKeyboardMapping();

	g_c64 = new C64System();
	if (!g_c64) return false;
    if (!rom_directory.empty()) {
        g_c64->basic_path = "basic.901226-01.bin";
        g_c64->kernal_path = "kernal.901227-02.bin";
        g_c64->chargen_path = "characters.901225-01.bin";
        g_c64->dos1541_path = "dos1541";
    }

	// ---------------------------------------------------------------------------
	// Load persistent settings from ini (replaces hardcoded defaults)
	// ---------------------------------------------------------------------------
	{
		// Video standard
		const std::string stdStr = get_config_string(std::string("Video"), std::string("Standard"), std::string("NTSC"));
		g_video_is_pal = (stdStr == "PAL");
		g_video_fps = g_video_is_pal ? 50 : 60;
		LOG_INFO("Loaded ini: Video.Standard=%s (%d fps)", stdStr.c_str(), g_video_fps);

		// Joystick port
		g_joystick_port = get_config_int("Joystick", "Port", 2);
		if (g_joystick_port != 1 && g_joystick_port != 2) g_joystick_port = 2;
		LOG_INFO("Loaded ini: Joystick.Port=%d", g_joystick_port);

		// Joystick key scheme
		int schemeVal = get_config_int("Joystick", "KeyScheme", (int)JOY_SCHEME_NUMPAD);
		if (schemeVal >= (int)JOY_SCHEME_ARROWS && schemeVal <= (int)JOY_SCHEME_CUSTOM)
			g_joy_scheme = (JoystickKeyScheme)schemeVal;
		else
			g_joy_scheme = JOY_SCHEME_ARROWS;
		LOG_INFO("Loaded ini: Joystick.KeyScheme=%d", (int)g_joy_scheme);

		LoadKeyboardSettings();

		// Custom joystick keys (only meaningful when scheme is CUSTOM, but always load)
		g_joy_custom.key_up    = get_config_int("Joystick", "KeyUp",    VK_UP);
		g_joy_custom.key_down  = get_config_int("Joystick", "KeyDown",  VK_DOWN);
		g_joy_custom.key_left  = get_config_int("Joystick", "KeyLeft",  VK_LEFT);
		g_joy_custom.key_right = get_config_int("Joystick", "KeyRight", VK_RIGHT);
		g_joy_custom.key_fire  = get_config_int("Joystick", "KeyFire",  VK_RCONTROL);
		LOG_INFO("Loaded ini: Joystick custom keys Up=0x%02X Down=0x%02X Left=0x%02X Right=0x%02X Fire=0x%02X",
			g_joy_custom.key_up, g_joy_custom.key_down, g_joy_custom.key_left,
			g_joy_custom.key_right, g_joy_custom.key_fire);
	}

	// Init Audio first time
	ReinitAudioForVideoStandard();

	// Load ROMs
	// With no ROM directory set, the default paths already point into roms/
	// under the working directory.
	if (!g_c64->init(rom_directory)) {
		LOG_ERROR("ROMs not found");
		delete g_c64;
		g_c64 = nullptr;
		return false;
	}

	g_c64->set_video_standard(g_video_is_pal);

	// Cycle-accurate CPU/VIC mode (default on). The CPU drives the VIC one cycle
	// at a time so mid-screen raster effects land on the exact cycle. Opt out
	// with ini [CPU] CycleAccurate=0 (legacy model: a whole instruction executes
	// first, its register writes reach the VIC early); "-cycle" forces it on.
	{
		bool cycle_accurate = get_config_int("CPU", "CycleAccurate", 1) != 0;
#ifndef C64_WX
		std::wstring cl = GetCommandLineW();
		if (cl.find(L"-cycle") != std::wstring::npos || cl.find(L"/cycle") != std::wstring::npos)
			cycle_accurate = true;
#else
        if (force_cycle) cycle_accurate = true;
#endif
		g_c64->set_cpu_cycle_accurate(cycle_accurate);
		LOG_INFO("CPU cycle-accurate mode: %s", cycle_accurate ? "ON" : "off");
	}

	// Drive mode override from ini (lle/hle). Auto-selection happened in
	// C64System::init based on whether the DOS ROM loaded. The ini can force
	// hle, or force lle only if the DOS ROM actually loaded.
	{
		const std::string driveStr = get_config_string(std::string("Drive"), std::string("Mode"), std::string("auto"));
		if (driveStr == "hle") {
			g_c64->bus.drive_mode = C64Bus::DRIVE_HLE;
			LOG_INFO("Loaded ini: Drive.Mode=hle (forced HLE)");
		}
		else if (driveStr == "lle") {
			if (g_c64->bus.drive_lle.rom_loaded()) {
				g_c64->bus.drive_mode = C64Bus::DRIVE_LLE;
				LOG_INFO("Loaded ini: Drive.Mode=lle (forced LLE)");
			}
			else {
				g_c64->bus.drive_mode = C64Bus::DRIVE_HLE;
				LOG_ERROR("Loaded ini: Drive.Mode=lle requested but DOS ROM not loaded - using HLE");
			}
		}
		else {
			LOG_INFO("Loaded ini: Drive.Mode=%s (auto: %s)", driveStr.c_str(),
				g_c64->bus.drive_mode == C64Bus::DRIVE_LLE ? "LLE" : "HLE");
		}
	}

	// Auto-warp while the LLE drive loads (32x fast-forward; display/audio stay
	// at normal rate). Set [Drive] WarpOnDisk=0 in the ini to run the drive in
	// lock-step real time - authentic 1541 speed (~400 B/s), for watching timed
	// loader behavior exactly as on hardware. F11 manual warp still available.
	App_SetWarpOnDisk(get_config_int("Drive", "WarpOnDisk", 1) != 0);

	// Old "Street Rod fix" (no BA stun for $D012-polling fastloaders). Default off.
	{
		const bool hack = get_config_int("Drive", "RasterLoaderBaHack", 0) != 0;
		set_raster_loader_ba_hack(hack);
		LOG_INFO("Loaded ini: Drive.RasterLoaderBaHack=%d", hack ? 1 : 0);
	}
	LOG_INFO("Loaded ini: Drive.WarpOnDisk=%d (auto fast-forward while loading: %s)",
		App_GetWarpOnDisk() ? 1 : 0, App_GetWarpOnDisk() ? "on" : "off");

	if (!g_c64->init_joystick()) {
		LOG_ERROR("Joystick init failed");
	}

	g_romLoaded = true;
	return true;
}

// --- Warp / fast-forward -----------------------------------------------------
// The standard 1541 is ~400 bytes/sec, so a disk load takes tens of seconds in
// real time. "Warp" runs extra emulation frames per displayed frame: the display
// still refreshes at 50/60fps (FrameLimiter unchanged) but emulation races ahead.
static bool g_warp_on_disk = true;    // auto-warp while the LLE drive is loading
static bool g_warp_hold    = false;   // manual warp (toggled by hotkey/menu)
static const int WARP_MULTIPLIER = 32; // ~32x while active (a 45s load -> ~1.5s)

bool App_WarpActive() {
	if (!g_c64 || !g_romLoaded) return false;
	if (g_warp_hold) return true;
	return g_warp_on_disk && g_c64->bus.drive_active();
}
void App_ToggleWarp()        { g_warp_hold = !g_warp_hold; }
void App_SetWarpOnDisk(bool on) { g_warp_on_disk = on; }
bool App_GetWarpOnDisk()     { return g_warp_on_disk; }

void App_Update() {
	UpdateJoystick();

	if (g_c64 && g_romLoaded) {
		int frames = App_WarpActive() ? WARP_MULTIPLIER : 1;
		for (int i = 0; i < frames; ++i) {
			g_c64->run_frame();
            ++frame_count;
		}
		// Push only the final frame's audio buffer (it is cleared each frame), so
		// the mixer gets one buffer per display frame -> fast-forwarded audio.
		if (g_audio_inited && g_sid_stream_id >= 0 && !g_c64->bus.audio_buffer.empty()) {
			// stream_update takes no length: it always copies one frame of
			// g_audio_rate / fps samples. The core produces a sample more or
			// less than that from frame to frame, so hand over a buffer of
			// exactly that length, holding the last sample to fill a short one.
			const auto& produced = g_c64->bus.audio_buffer;
			static std::vector<short> frame;
			frame.resize((size_t)(g_audio_rate / g_video_fps));
			const size_t n = std::min(frame.size(), produced.size());
			std::copy_n(produced.begin(), n, frame.begin());
			std::fill(frame.begin() + n, frame.end(), produced[n - 1]);
			stream_update(g_sid_stream_id, frame.data());
		}
	}

	if (g_audio_inited) {
		mixer_update();
	}
}

void App_Shutdown() {
	LOG_INFO("App Shutdown");
	if (g_c64) {
		g_c64->shutdown_joystick();
		delete g_c64;
		g_c64 = nullptr;
	}
	g_romLoaded = false;

	if (g_audio_inited) {
		if (g_sid_stream_id >= 0) stream_stop(g_sid_stream_id, 0);
		mixer_end();
		g_audio_inited = false;
	}
}

void App_Reset() {
	if (g_c64) g_c64->reset();
}

// =============================================================================
// FILE IO WRAPPERS
// =============================================================================

#ifndef C64_WX
void App_LoadRomDialog(HWND hWnd)
{
	WCHAR szFile[MAX_PATH] = {};
	WCHAR szCurrentDir[MAX_PATH] = {};
	GetCurrentDirectory(MAX_PATH, szCurrentDir);

	OPENFILENAME ofn = {};
	ofn.lStructSize = sizeof(OPENFILENAME);
	ofn.hwndOwner = hWnd;
	ofn.lpstrFile = szFile;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrFilter = L"C64 Cartridge (*.crt;*.bin)\0*.crt;*.bin\0All Files\0*.*\0";
	ofn.nFilterIndex = 1;
	ofn.lpstrInitialDir = szCurrentDir;
	ofn.lpstrTitle = L"Load Cartridge ROM";
	ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;

	if (GetOpenFileName(&ofn))
	{
		char narrowPath[MAX_PATH];
		WideCharToMultiByte(CP_UTF8, 0, ofn.lpstrFile, -1, narrowPath, MAX_PATH, nullptr, nullptr);

		if (g_c64) {
			if (g_c64->load_cartridge(narrowPath)) {
				g_c64->reset();
				LOG_INFO("Cartridge loaded: %s", narrowPath);
			}
			else {
				MessageBox(hWnd, L"Failed to load cartridge ROM", L"Error", MB_OK | MB_ICONERROR);
			}
		}
	}
	SetCurrentDirectory(szCurrentDir);
}

void App_LoadPRGDialog(HWND hWnd)
{
	WCHAR szFile[MAX_PATH] = {};
	WCHAR szCurrentDir[MAX_PATH] = {};
	GetCurrentDirectory(MAX_PATH, szCurrentDir);

	OPENFILENAME ofn = {};
	ofn.lStructSize = sizeof(OPENFILENAME);
	ofn.hwndOwner = hWnd;
	ofn.lpstrFile = szFile;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrFilter = L"C64 Program (*.prg)\0*.prg\0All Files\0*.*\0";
	ofn.nFilterIndex = 1;
	ofn.lpstrInitialDir = szCurrentDir;
	ofn.lpstrTitle = L"Load PRG File";
	ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;

	if (GetOpenFileName(&ofn))
	{
		char narrowPath[MAX_PATH];
		WideCharToMultiByte(CP_UTF8, 0, ofn.lpstrFile, -1, narrowPath, MAX_PATH, nullptr, nullptr);

		if (g_c64 && g_c64->load_prg(narrowPath, true)) {
			MessageBox(hWnd, L"PRG loaded. Type RUN and press ENTER.", L"PRG Loaded", MB_OK);
		}
		else {
			MessageBox(hWnd, L"Failed to load PRG file", L"Error", MB_OK | MB_ICONERROR);
		}
	}
	SetCurrentDirectory(szCurrentDir);
}

void App_LoadDiskDialog(HWND hWnd)
{
	WCHAR szFile[MAX_PATH] = {};
	WCHAR szCurrentDir[MAX_PATH] = {};
	GetCurrentDirectory(MAX_PATH, szCurrentDir);

	OPENFILENAME ofn = {};
	ofn.lStructSize = sizeof(OPENFILENAME);
	ofn.hwndOwner = hWnd;
	ofn.lpstrFile = szFile;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrFilter = L"Disk Images (*.d64;*.g64)\0*.d64;*.g64\0D64 Sector Image (*.d64)\0*.d64\0G64 Raw-GCR Image (*.g64)\0*.g64\0All Files\0*.*\0";
	ofn.nFilterIndex = 1;
	ofn.lpstrInitialDir = szCurrentDir;
	ofn.lpstrTitle = L"Load Disk Image (.d64 / .g64)";
	ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;

	if (GetOpenFileName(&ofn))
	{
		char narrowPath[MAX_PATH];
		WideCharToMultiByte(CP_UTF8, 0, ofn.lpstrFile, -1, narrowPath, MAX_PATH, nullptr, nullptr);

		if (g_c64 && g_c64->mount_d64(narrowPath)) {
			g_mounted_disk = narrowPath;   // remember for drive-mode re-mount
			MessageBox(hWnd, L"Disk mounted. Use LOAD\"$\",8 to list.", L"Disk Loaded", MB_OK);
		}
		else {
			MessageBox(hWnd, L"Failed to load disk image", L"Error", MB_OK | MB_ICONERROR);
		}
	}
	SetCurrentDirectory(szCurrentDir);
}

#endif

bool App_LoadRom(const std::string& path) {
    if (!g_c64 || !g_c64->load_cartridge(path)) return false;
    App_ReleaseInput();
    g_c64->reset();
    return true;
}
bool App_LoadPRG(const std::string& path) { return g_c64 && g_c64->load_prg(path, true); }
bool App_BasicReady() {
    if (!g_c64) return false;
    // BASIC is waiting for input when "READY." is the line just above the
    // cursor, the cursor is in column 0 and the keyboard buffer is empty. A
    // stale READY. further up the screen, with a program running below it, does
    // not count. The screen address comes from the KERNAL variable, not $0400.
    const uint8_t* ram = g_c64->bus.ram;
    const uint8_t ready[] = {18,5,1,4,25,46};       // screen codes for READY.
    const int row = ram[0xD6];                      // cursor row, 0-24
    if (row < 1 || row > 24 || ram[0xD3] != 0 || ram[0xC6] != 0) return false;
    const unsigned line_above = (unsigned(ram[0x0288]) << 8) + unsigned(row - 1) * 40;
    if (line_above + sizeof(ready) > 0x10000) return false;
    return std::memcmp(ram + line_above, ready, sizeof(ready)) == 0;
}
bool App_KeyboardReleased() {
    for (bool key : g_keys) if (key) return false;
    return !g_c64 || g_c64->bus.keyboard.scan(0)==0xff;
}
bool App_LoadDisk(const std::string& path) {
    if (!g_c64 || !g_c64->mount_d64(path)) return false;
    g_mounted_disk = path;
    return true;
}
void App_ReleaseInput() {
    for (int key = 0; key < 256; ++key) App_KeyCallback(key, 0, 0, 0);
    if (g_c64) {
        g_c64->bus.keyboard.reset();
        g_c64->bus.joystick1.reset();
        g_c64->bus.joystick2.reset();
    }
}

void App_EjectCartridge() {
	if (g_c64) {
		g_c64->eject_cartridge();
		LOG_INFO("Cartridge ejected");
	}
}
