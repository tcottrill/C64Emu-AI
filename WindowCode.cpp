// =============================================================================
// WindowCode.cpp - Platform Layer & OpenGL Rendering
// =============================================================================

#include <vector>
#include <cstdint>
#include <string>
#include <cstdio>
#include <chrono>
#include "framework.h"
#include "WindowCode.h"
#include "resource.h"
#include "sys_log.h"
#include "rawinput.h"
#include "FrameLimiter.h"
#include "c64_emu.h"
#include "host/window/monitor_select.h"
#include "iniFile.h"
#include "glad.h"

#pragma comment(lib, "glad.lib")

using namespace std;
using namespace chrono;

#define MAX_LOADSTRING 100

// =============================================================
// WINDOWING / RENDERER GLOBALS
// =============================================================
HINSTANCE hInst;
WCHAR szTitle[MAX_LOADSTRING];
WCHAR szWindowClass[MAX_LOADSTRING];
HWND g_hWnd = nullptr;
HDC g_hDC = nullptr;
HGLRC g_hRC = nullptr;

// Application State
bool g_Running = true;
bool g_HasFocus = true;
bool g_IsMinimized = false;
bool g_IsFullscreen = false;
bool g_ShowCursor = true;       // Default: Visible
bool g_MouseCaptured = false;   // true when we clip/hide cursor in the window
RECT g_SavedWindowRect = {};    // To restore position after fullscreen

static std::wstring g_WindowTitleBase = L"Commodore 64 Emulator";
static const wchar_t* g_MouseCapturedSuffix = L" - Mouse Captured (F10 to release)";

// Display Settings
int g_windowWidth = C64_SCREEN_WIDTH * 3;
int g_windowHeight = C64_SCREEN_HEIGHT * 3;
int g_window_scale = 3;

// NTSC vertical crop (hide overscan rows at top/bottom)
static const int NTSC_CROP_TOP = 8;
static const int NTSC_CROP_BOTTOM = 8;
static const int NTSC_CROP_TOTAL = NTSC_CROP_TOP + NTSC_CROP_BOTTOM;

// Fullscreen letterbox tuning (adjust to taste)
float g_fs_fit = 0.98f;                  // 1.0 = maximum fit, <1 adds a small margin
float g_fs_base_aspect = 4.0f / 3.0f;    // requested "4:3" base box
float g_fs_ntsc_tweak = 1.0f;            // extra multiplier for NTSC width
float g_fs_pal_tweak = 1.0f;             // extra multiplier for PAL width
int   g_fs_offset_x = 0;                 // pixel offset for centering tweak
int   g_fs_offset_y = 0;                 // pixel offset for centering tweak

// OpenGL Resources
GLuint g_screenTexture = 0;
std::vector<uint32_t> g_pixelBuffer;

// Palette for static/noise when emulator not running
static const uint32_t STATIC_NOISE_PALETTE[] = {
	0xFF000000, 0xFFFFFFFF, 0xFF880000, 0xFFAAFFEE,
	0xFFCC44CC, 0xFF00CC55, 0xFF0000AA, 0xFFEEEE77,
	0xFFDD8855, 0xFF664400, 0xFFFF7777, 0xFF333333,
	0xFF777777, 0xFFAAFF66, 0xFF0088FF, 0xFFBBBBBB
};

// =============================================================
// FORWARD DECLARATIONS
// =============================================================
ATOM MyRegisterClass(HINSTANCE hInstance);
BOOL InitInstance(HINSTANCE, int);
LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK About(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK JoystickKeysDlgProc(HWND, UINT, WPARAM, LPARAM);
bool InitOpenGL(HWND hWnd);
void ShutdownOpenGL();
void Render();
void UpdateSettingsMenuChecks(HWND hWnd);
void ResizeWindowClient(HWND hWnd);
void ChangeVideoStandard(bool pal);
void ToggleFullscreen(HWND hWnd);
void UpdateCursorState();
void CaptureMouse(HWND hWnd);
void ReleaseMouse(HWND hWnd);
void UpdateWindowTitleForMouseCapture(HWND hWnd);
static void ComputePresentViewport(int winW, int winH, int* outX, int* outY, int* outW, int* outH);

// =============================================================================
// ToggleVSync - Toggles Vertical Synchronization (VSync) to control frame tearing.
// =============================================================================
void ToggleVSync(bool enable) {
	typedef BOOL(WINAPI* PFNWGLSWAPINTERVALEXTPROC)(int interval);
	PFNWGLSWAPINTERVALEXTPROC wglSwapIntervalEXT = NULL;
	wglSwapIntervalEXT = (PFNWGLSWAPINTERVALEXTPROC)wglGetProcAddress("wglSwapIntervalEXT");
	if (wglSwapIntervalEXT) wglSwapIntervalEXT(enable ? 1 : 0);
}

// =============================================================================
// ResizeWindowClient - Resizes the client area to maintain correct C64 aspect ratio.
// =============================================================================
void ResizeWindowClient(HWND hWnd)
{
	if (!hWnd || g_IsFullscreen) return; // Do not resize if fullscreen
	if (g_window_scale < 1) g_window_scale = 1;

	bool isPal = App_IsPAL();
	const float par = isPal ? PAR_PAL : PAR_NTSC;

	// For NTSC, we crop top/bottom rows from the display
	const int effectiveHeight = isPal ? C64_SCREEN_HEIGHT : (C64_SCREEN_HEIGHT - NTSC_CROP_TOTAL);

	// Calculate True Aspect Ratio using effective (possibly cropped) height
	const float targetAspect = ((float)C64_SCREEN_WIDTH * par) / (float)effectiveHeight;

	const int clientH = effectiveHeight * g_window_scale;
	const int clientW = (int)((float)clientH * targetAspect + 0.5f);

	RECT rc = { 0, 0, clientW, clientH };
	const DWORD style = (DWORD)GetWindowLongPtr(hWnd, GWL_STYLE);
	const DWORD exStyle = (DWORD)GetWindowLongPtr(hWnd, GWL_EXSTYLE);
	AdjustWindowRectEx(&rc, style, TRUE, exStyle);

	SetWindowPos(hWnd, NULL, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
		SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// =============================================================================
// ToggleFullscreen - Switches between Windowed and Borderless Fullscreen modes.
// NOTE: Always releases mouse capture on mode switch so cursor is visible.
// =============================================================================
void ToggleFullscreen(HWND hWnd)
{
	if (!hWnd) return;

	// Minor tweak requested:
	// When switching modes (Alt+Enter), always uncapture and show cursor.
	ReleaseMouse(hWnd);

	DWORD dwStyle = (DWORD)GetWindowLongPtr(hWnd, GWL_STYLE);

	if (!g_IsFullscreen) {
		// Switch TO Fullscreen (borderless)
		MONITORINFO mi = {};
		mi.cbSize = sizeof(mi);

		HMONITOR mon = MonitorFromWindow(hWnd, MONITOR_DEFAULTTOPRIMARY);
		if (!GetMonitorInfo(mon, &mi)) return;

		// Save current window rect (restore target)
		GetWindowRect(hWnd, &g_SavedWindowRect);

		// Remove windowed decorations
		SetWindowLongPtr(hWnd, GWL_STYLE, dwStyle & ~WS_OVERLAPPEDWINDOW);

		// Resize to monitor bounds
		SetWindowPos(
			hWnd,
			HWND_TOP,
			mi.rcMonitor.left,
			mi.rcMonitor.top,
			mi.rcMonitor.right - mi.rcMonitor.left,
			mi.rcMonitor.bottom - mi.rcMonitor.top,
			SWP_NOOWNERZORDER | SWP_FRAMECHANGED
		);

		g_IsFullscreen = true;

		// Refresh cached client size immediately
		RECT rc = {};
		GetClientRect(hWnd, &rc);
		g_windowWidth = (rc.right - rc.left);
		g_windowHeight = (rc.bottom - rc.top);
		if (g_windowWidth < 1) g_windowWidth = 1;
		if (g_windowHeight < 1) g_windowHeight = 1;

		// Ensure no lingering clip
		ClipCursor(NULL);
	}
	else {
		// Switch BACK to Windowed
		SetWindowLongPtr(hWnd, GWL_STYLE, dwStyle | WS_OVERLAPPEDWINDOW);

		SetWindowPos(
			hWnd,
			NULL,
			g_SavedWindowRect.left,
			g_SavedWindowRect.top,
			g_SavedWindowRect.right - g_SavedWindowRect.left,
			g_SavedWindowRect.bottom - g_SavedWindowRect.top,
			SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_NOZORDER
		);

		g_IsFullscreen = false;

		// Re-apply aspect-correct client sizing (your existing behavior)
		ResizeWindowClient(hWnd);

		// Refresh cached client size (after windowed sizing)
		RECT rc = {};
		GetClientRect(hWnd, &rc);
		g_windowWidth = (rc.right - rc.left);
		g_windowHeight = (rc.bottom - rc.top);
		if (g_windowWidth < 1) g_windowWidth = 1;
		if (g_windowHeight < 1) g_windowHeight = 1;

		// Ensure no lingering clip
		ClipCursor(NULL);
	}
}

// =============================================================================
// UpdateWindowTitleForMouseCapture - Adds/removes "Mouse Captured" suffix.
// =============================================================================
void UpdateWindowTitleForMouseCapture(HWND hWnd)
{
	if (!hWnd) return;

	std::wstring title = g_WindowTitleBase;
	if (g_MouseCaptured) {
		title += g_MouseCapturedSuffix;
	}
	SetWindowTextW(hWnd, title.c_str());
}

// =============================================================================
// CaptureMouse - Enables mouse capture mode (clip/hide while focused).
// IMPORTANT:
// - Do NOT call SetCapture() here. We only ClipCursor when focused.
// - SetCapture can cause "stuck" capture edge cases that break activation.
// =============================================================================
void CaptureMouse(HWND hWnd)
{
	if (!hWnd) return;

	g_MouseCaptured = true;

	LOG_INFO("CaptureMouse: enabled (HasFocus=%d Min=%d Full=%d)",
		g_HasFocus ? 1 : 0, g_IsMinimized ? 1 : 0, g_IsFullscreen ? 1 : 0);

	UpdateCursorState();
	UpdateWindowTitleForMouseCapture(hWnd);
}

// =============================================================================
// ReleaseMouse - Disables mouse capture mode (always unclipped/shown).
// Defensive: always clears ClipCursor, even if flags got out of sync.
// =============================================================================
void ReleaseMouse(HWND hWnd)
{
	if (!hWnd) return;

	if (g_MouseCaptured) {
		LOG_INFO("ReleaseMouse: disabled (HasFocus=%d Min=%d Full=%d)",
			g_HasFocus ? 1 : 0, g_IsMinimized ? 1 : 0, g_IsFullscreen ? 1 : 0);
	}

	g_MouseCaptured = false;

	// Always clear clip.
	ClipCursor(NULL);

	UpdateCursorState();
	UpdateWindowTitleForMouseCapture(hWnd);
}

// =============================================================================
// UpdateCursorState - Applies cursor visibility + ClipCursor based on state.
// Mirrors winmain.cpp behavior:
// - If not focused OR minimized: always unclip + show cursor.
// - If focused and mouse-captured: clip to client + hide cursor.
// - If focused but not mouse-captured: unclip + show cursor.
// =============================================================================
void UpdateCursorState()
{
	const bool active = (g_HasFocus && !g_IsMinimized);

	// If we are not active, never clip and always show cursor.
	if (!active) {
		ClipCursor(NULL);
		g_ShowCursor = true;

		CURSORINFO ci = { sizeof(CURSORINFO) };
		if (GetCursorInfo(&ci)) {
			bool isVisible = (ci.flags & CURSOR_SHOWING) != 0;
			if (!isVisible) {
				while (ShowCursor(TRUE) < 0) { /* loop until shown */ }
			}
		}
		return;
	}

	// Active: only clip/hide when "captured".
	if (g_MouseCaptured) {
		// Clip cursor to client rect (in screen coords).
		RECT rcClient = {};
		GetClientRect(g_hWnd, &rcClient);

		POINT tl = { rcClient.left, rcClient.top };
		POINT br = { rcClient.right, rcClient.bottom };
		ClientToScreen(g_hWnd, &tl);
		ClientToScreen(g_hWnd, &br);

		RECT rcClip = { tl.x, tl.y, br.x, br.y };
		ClipCursor(&rcClip);

		g_ShowCursor = false;

		CURSORINFO ci = { sizeof(CURSORINFO) };
		if (GetCursorInfo(&ci)) {
			bool isVisible = (ci.flags & CURSOR_SHOWING) != 0;
			if (isVisible) {
				while (ShowCursor(FALSE) >= 0) { /* loop until hidden */ }
			}
		}
	}
	else {
		// Active but not captured: unclip + show.
		ClipCursor(NULL);
		g_ShowCursor = true;

		CURSORINFO ci = { sizeof(CURSORINFO) };
		if (GetCursorInfo(&ci)) {
			bool isVisible = (ci.flags & CURSOR_SHOWING) != 0;
			if (!isVisible) {
				while (ShowCursor(TRUE) < 0) { /* loop until shown */ }
			}
		}
	}
}

// =============================================================================
// UpdateSettingsMenuChecks - Updates menu radio buttons to match current settings.
// =============================================================================
void UpdateSettingsMenuChecks(HWND hWnd)
{
	HMENU hMenu = GetMenu(hWnd);
	if (!hMenu) return;

	// Video Standard
	bool isPal = App_IsPAL();
	CheckMenuRadioItem(hMenu, IDM_VIDEO_NTSC, IDM_VIDEO_PAL, isPal ? IDM_VIDEO_PAL : IDM_VIDEO_NTSC, MF_BYCOMMAND);

	// Drive mode (gray out low-level if the dos1541 ROM didn't load)
	CheckMenuRadioItem(hMenu, IDM_DRIVE_LLE, IDM_DRIVE_HLE,
		App_IsDriveLLE() ? IDM_DRIVE_LLE : IDM_DRIVE_HLE, MF_BYCOMMAND);
	EnableMenuItem(hMenu, IDM_DRIVE_LLE,
		MF_BYCOMMAND | (App_DriveLLEAvailable() ? MF_ENABLED : MF_GRAYED));

	// Scale
	UINT scaleId = IDM_SCALE_3X;
	if (g_window_scale <= 1) scaleId = IDM_SCALE_1X;
	else if (g_window_scale == 2) scaleId = IDM_SCALE_2X;
	else if (g_window_scale == 3) scaleId = IDM_SCALE_3X;
	else scaleId = IDM_SCALE_4X;
	CheckMenuRadioItem(hMenu, IDM_SCALE_1X, IDM_SCALE_4X, scaleId, MF_BYCOMMAND);

	// Joystick Port
	int port = App_GetJoystickPort();
	CheckMenuRadioItem(hMenu, IDM_JOY_PORT1, IDM_JOY_PORT2, 
		(port == 1) ? IDM_JOY_PORT1 : IDM_JOY_PORT2, MF_BYCOMMAND);

	// Joystick Key Scheme
	JoystickKeyScheme scheme = App_GetJoystickKeyScheme();
	UINT schemeId = IDM_JOY_KEYS_ARROWS;
	switch (scheme) {
		case JOY_SCHEME_ARROWS: schemeId = IDM_JOY_KEYS_ARROWS; break;
		case JOY_SCHEME_WASD:   schemeId = IDM_JOY_KEYS_WASD;   break;
		case JOY_SCHEME_NUMPAD: schemeId = IDM_JOY_KEYS_NUMPAD; break;
		case JOY_SCHEME_CUSTOM: schemeId = IDM_JOY_KEYS_CUSTOM; break;
	}
	CheckMenuRadioItem(hMenu, IDM_JOY_KEYS_ARROWS, IDM_JOY_KEYS_CUSTOM, schemeId, MF_BYCOMMAND);
}

// =============================================================================
// ChangeVideoStandard - Orchestrates the switch between PAL and NTSC logic/layout.
// =============================================================================
void ChangeVideoStandard(bool pal)
{
	App_SetVideoStandard(pal);
	ResizeWindowClient(g_hWnd);
	UpdateSettingsMenuChecks(g_hWnd);
}

// =============================================================================
// Joystick Key Configuration Dialog
// =============================================================================
static JoystickKeyConfig g_dialog_keys;
static int g_capturing_control = 0;  // Which control is capturing key input (0 = none)

// Get control ID from index (1-5)
static int GetJoyControlID(int index) {
	switch (index) {
		case 1: return IDC_JOY_UP;
		case 2: return IDC_JOY_DOWN;
		case 3: return IDC_JOY_LEFT;
		case 4: return IDC_JOY_RIGHT;
		case 5: return IDC_JOY_FIRE;
		default: return 0;
	}
}

// Get key from dialog config by index (1-5)
static int* GetJoyKeyPtr(JoystickKeyConfig& cfg, int index) {
	switch (index) {
		case 1: return &cfg.key_up;
		case 2: return &cfg.key_down;
		case 3: return &cfg.key_left;
		case 4: return &cfg.key_right;
		case 5: return &cfg.key_fire;
		default: return nullptr;
	}
}

// Update all key displays in dialog
static void UpdateKeyDisplays(HWND hDlg)
{
	for (int i = 1; i <= 5; i++) {
		int* keyPtr = GetJoyKeyPtr(g_dialog_keys, i);
		if (keyPtr) {
			SetDlgItemTextA(hDlg, GetJoyControlID(i), App_GetKeyName(*keyPtr));
		}
	}
}

// =============================================================================
// JoystickKeysDlgProc - Dialog procedure for custom joystick key configuration
// =============================================================================
INT_PTR CALLBACK JoystickKeysDlgProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_INITDIALOG:
		// Initialize with current key config
		g_dialog_keys = App_GetJoystickKeys();
		g_capturing_control = 0;
		UpdateKeyDisplays(hDlg);
		return (INT_PTR)TRUE;

	case WM_COMMAND:
		// Handle clicking on key edit controls
		if (HIWORD(wParam) == EN_SETFOCUS) {
			int controlId = LOWORD(wParam);
			for (int i = 1; i <= 5; i++) {
				if (GetJoyControlID(i) == controlId) {
					g_capturing_control = i;
					SetDlgItemTextA(hDlg, controlId, "Press a key...");
					break;
				}
			}
			return (INT_PTR)TRUE;
		}

		switch (LOWORD(wParam))
		{
		case IDOK:
			// Apply the configured keys
			App_SetJoystickKeys(g_dialog_keys);
			EndDialog(hDlg, IDOK);
			return (INT_PTR)TRUE;

		case IDCANCEL:
			EndDialog(hDlg, IDCANCEL);
			return (INT_PTR)TRUE;
		}
		break;

	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:
		if (g_capturing_control != 0) {
			int vk = (int)wParam;
			
			// Ignore modifier-only keys when pressed alone as a capture
			if (vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU) {
				int* keyPtr = GetJoyKeyPtr(g_dialog_keys, g_capturing_control);
				if (keyPtr) {
					*keyPtr = vk;
				}
				g_capturing_control = 0;
				UpdateKeyDisplays(hDlg);
			}
			return (INT_PTR)TRUE;
		}
		break;
	}
	return (INT_PTR)FALSE;
}

// =============================================================================
// wWinMain - Main entry point handling initialization, message loop, and cleanup.
// =============================================================================
int APIENTRY wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPWSTR lpCmdLine, _In_ int nCmdShow)
{
	UNREFERENCED_PARAMETER(hPrevInstance);
	UNREFERENCED_PARAMETER(lpCmdLine);

	if (!LogOpen("c64Emu.log")) MessageBox(nullptr, L"Failed to open log", L"Warning", MB_OK);

	LOG_INFO("--- C64Emu Starting ---");

	// Load persistent settings (must happen before InitInstance uses g_window_scale)
	SetIniFile("c64Emu.ini");
	g_window_scale = get_config_int("Display", "Scale", 3);
	if (g_window_scale < 1) g_window_scale = 1;
	if (g_window_scale > 4) g_window_scale = 4;
	LOG_INFO("Loaded ini: Display.Scale=%d", g_window_scale);

	LoadStringW(hInstance, IDS_APP_TITLE, szTitle, MAX_LOADSTRING);
	LoadStringW(hInstance, IDC_WINDOWCODE, szWindowClass, MAX_LOADSTRING);
	MyRegisterClass(hInstance);

	if (!InitInstance(hInstance, nCmdShow)) return FALSE;

	if (!InitOpenGL(g_hWnd)) {
		MessageBox(g_hWnd, L"OpenGL Init Failed", L"Error", MB_OK | MB_ICONERROR);
		return FALSE;
	}

	if (FAILED(RawInput_Initialize(g_hWnd))) {
		MessageBox(g_hWnd, L"RawInput Init Failed", L"Error", MB_OK);
		return FALSE;
	}

	if (!App_Init()) {
		MessageBox(g_hWnd, L"Failed to init C64 Core (Missing ROMs?)", L"Error", MB_OK | MB_ICONERROR);
	}

	SetKeyCallback(App_KeyCallback);
	FrameLimiter::Init((double)App_GetFPS());

	// Initial State
	ResizeWindowClient(g_hWnd);
	UpdateSettingsMenuChecks(g_hWnd);
	UpdateCursorState();

	HACCEL hAccelTable = LoadAccelerators(hInstance, MAKEINTRESOURCE(IDC_WINDOWCODE));
	MSG msg = {};
	g_pixelBuffer.resize(C64_SCREEN_WIDTH * C64_SCREEN_HEIGHT, 0xFF000000);

	LOG_INFO("Entering Main Loop");
	/*
	while (g_Running)
	{
		bool shouldWait = g_IsMinimized || !g_HasFocus;

		if (shouldWait) {
			if (GetMessage(&msg, nullptr, 0, 0)) {
				if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg)) {
					TranslateMessage(&msg);
					DispatchMessage(&msg);
				}
				if (msg.message == WM_QUIT) g_Running = false;
			}
			else {
				g_Running = false;
			}
		}
		else {
			while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
			{
				if (msg.message == WM_QUIT) {
					g_Running = false;
					break;
				}
				if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg)) {
					TranslateMessage(&msg);
					DispatchMessage(&msg);
				}
			}
		}

		if (g_Running && !shouldWait) {
			App_Update();
			Render();
			SwapBuffers(g_hDC);
			FrameLimiter::Throttle();
		}
		else if (g_Running && shouldWait) {
			Sleep(1);
		}
	}
	*/
	while (g_Running)
	{
		// Recompute each iteration (do not keep stale shouldWait across dispatch).
		bool shouldWait = g_IsMinimized || !g_HasFocus;

		if (shouldWait) {
			// Block until we get at least one message (focus restore, activate, etc).
			int gm = GetMessage(&msg, nullptr, 0, 0);
			if (gm <= 0) {
				g_Running = false;
				break;
			}

			if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg)) {
				TranslateMessage(&msg);
				DispatchMessage(&msg);
			}
			if (msg.message == WM_QUIT) {
				g_Running = false;
				break;
			}

			// Drain any queued messages quickly.
			while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
			{
				if (msg.message == WM_QUIT) {
					g_Running = false;
					break;
				}
				if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg)) {
					TranslateMessage(&msg);
					DispatchMessage(&msg);
				}
			}

			// IMPORTANT: no Sleep() here. Loop back and recompute shouldWait.
			continue;
		}

		// Normal running: pump messages without blocking.
		while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT) {
				g_Running = false;
				break;
			}
			if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg)) {
				TranslateMessage(&msg);
				DispatchMessage(&msg);
			}
		}

		if (!g_Running) break;

		App_Update();
		Render();
		SwapBuffers(g_hDC);
		FrameLimiter::Throttle();
	}

	App_Shutdown();
	RawInput_Shutdown();
	ShutdownOpenGL();
	FrameLimiter::Shutdown();
	if (g_screenTexture) glDeleteTextures(1, &g_screenTexture);
	LogClose();
	return (int)msg.wParam;
}

// =============================================================================
// ComputePresentViewport - Computes a centered letterbox viewport for fullscreen.
// Uses a 4:3 base box, then applies PAR (PAL/NTSC) and per-standard tweak values.
// For NTSC, adjusts aspect ratio to account for vertical crop.
// =============================================================================
static void ComputePresentViewport(int winW, int winH, int* outX, int* outY, int* outW, int* outH)
{
	if (!outX || !outY || !outW || !outH) return;

	if (winW < 1) winW = 1;
	if (winH < 1) winH = 1;

	bool isPal = App_IsPAL();
	float par = isPal ? PAR_PAL : PAR_NTSC;

	float tweak = isPal ? g_fs_pal_tweak : g_fs_ntsc_tweak;
	float targetAspect = g_fs_base_aspect * par * tweak;

	// For NTSC, adjust aspect ratio to account for cropped rows
	// This widens the aspect proportionally so cropped content isn't stretched
	if (!isPal) {
		float cropAdjust = (float)C64_SCREEN_HEIGHT / (float)(C64_SCREEN_HEIGHT - NTSC_CROP_TOTAL);
		targetAspect *= cropAdjust;
	}

	if (targetAspect < 0.10f) targetAspect = 0.10f;

	float fit = g_fs_fit;
	if (fit < 0.10f) fit = 0.10f;
	if (fit > 1.00f) fit = 1.00f;

	float winAspect = (float)winW / (float)winH;

	int vpW = 0;
	int vpH = 0;

	if (winAspect >= targetAspect) {
		vpH = (int)((float)winH * fit + 0.5f);
		vpW = (int)((float)vpH * targetAspect + 0.5f);
	}
	else {
		vpW = (int)((float)winW * fit + 0.5f);
		vpH = (int)((float)vpW / targetAspect + 0.5f);
	}

	if (vpW < 1) vpW = 1;
	if (vpH < 1) vpH = 1;

	int vpX = (winW - vpW) / 2 + g_fs_offset_x;
	int vpY = (winH - vpH) / 2 + g_fs_offset_y;

	if (vpX < 0) vpX = 0;
	if (vpY < 0) vpY = 0;
	if (vpX + vpW > winW) vpX = (winW - vpW);
	if (vpY + vpH > winH) vpY = (winH - vpH);
	if (vpX < 0) vpX = 0;
	if (vpY < 0) vpY = 0;

	*outX = vpX;
	*outY = vpY;
	*outW = vpW;
	*outH = vpH;
}

// =============================================================================
// Render - Draws the emulator buffer or static noise to the OpenGL texture.
// In fullscreen, presents into a centered letterbox viewport (4:3 base + PAR).
// For NTSC, crops top/bottom rows from the texture via adjusted UV coordinates.
// =============================================================================
void Render()
{
	// Always clear the full backbuffer first (black bars around the centered view)
	glViewport(0, 0, g_windowWidth, g_windowHeight);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);

	if (g_IsFullscreen) {
		int vx = 0, vy = 0, vw = g_windowWidth, vh = g_windowHeight;
		ComputePresentViewport(g_windowWidth, g_windowHeight, &vx, &vy, &vw, &vh);
		glViewport(vx, vy, vw, vh);
	}
	else {
		glViewport(0, 0, g_windowWidth, g_windowHeight);
	}

	const uint32_t* c64_data = App_GetDisplayBuffer();

	if (c64_data) {
		memcpy(g_pixelBuffer.data(), c64_data, C64_SCREEN_WIDTH * C64_SCREEN_HEIGHT * sizeof(uint32_t));
	}
	else {
		static int frame = 0; frame++;
		for (int y = 0; y < C64_SCREEN_HEIGHT; ++y) {
			for (int x = 0; x < C64_SCREEN_WIDTH; ++x) {
				uint8_t c = ((x ^ y) + frame) & 0x0F;
				g_pixelBuffer[y * C64_SCREEN_WIDTH + x] = STATIC_NOISE_PALETTE[c];
			}
		}
	}

	glBindTexture(GL_TEXTURE_2D, g_screenTexture);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, C64_SCREEN_WIDTH, C64_SCREEN_HEIGHT,
		GL_BGRA, GL_UNSIGNED_BYTE, g_pixelBuffer.data());

	// Compute texture V coordinates - for NTSC, crop top/bottom rows
	bool isPal = App_IsPAL();
	float v_top, v_bottom;
	if (isPal) {
		v_top = 0.0f;
		v_bottom = 1.0f;
	}
	else {
		// NTSC: skip NTSC_CROP_TOP rows at top, NTSC_CROP_BOTTOM rows at bottom
		v_top = (float)NTSC_CROP_TOP / (float)C64_SCREEN_HEIGHT;
		v_bottom = (float)(C64_SCREEN_HEIGHT - NTSC_CROP_BOTTOM) / (float)C64_SCREEN_HEIGHT;
	}

	glEnable(GL_TEXTURE_2D);
	glBegin(GL_QUADS);
	glTexCoord2f(0.0f, v_bottom); glVertex2f(-1.0f, -1.0f);
	glTexCoord2f(1.0f, v_bottom); glVertex2f(1.0f, -1.0f);
	glTexCoord2f(1.0f, v_top);    glVertex2f(1.0f, 1.0f);
	glTexCoord2f(0.0f, v_top);    glVertex2f(-1.0f, 1.0f);
	glEnd();
	glDisable(GL_TEXTURE_2D);
}

// =============================================================================
// WndProc - Main Window Procedure handling input, menu commands, and window events.
// Focus/activation model is based on winmain.cpp.
// =============================================================================
LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_MOUSEACTIVATE:
		LOG_DEBUG("WM_MOUSEACTIVATE: wParam=%p lParam=%p", (void*)wParam, (void*)lParam);
		return MA_ACTIVATE;

	case WM_SETFOCUS:
		g_HasFocus = true;
		LOG_INFO("WM_SETFOCUS: HasFocus=1");
		UpdateCursorState();
		return 0;

	case WM_KILLFOCUS:
		g_HasFocus = false;
		LOG_INFO("WM_KILLFOCUS: HasFocus=0 -> ReleaseMouse");
		ReleaseMouse(hWnd);
		return 0;

	case WM_ACTIVATEAPP:
		g_HasFocus = (wParam != 0);
		LOG_INFO("WM_ACTIVATEAPP: HasFocus=%d (wParam=%d)", g_HasFocus ? 1 : 0, (int)wParam);
		if (!g_HasFocus) {
			ReleaseMouse(hWnd);
		}
		else {
			UpdateCursorState();
		}
		return 0;

	case WM_ACTIVATE:
		// Log only. Let DefWindowProc handle activation mechanics.
		LOG_DEBUG("WM_ACTIVATE: LOWORD=%u HIWORD=%u", (unsigned)LOWORD(wParam), (unsigned)HIWORD(wParam));
		break;

	case WM_SETCURSOR:
		if (g_HasFocus && g_MouseCaptured && LOWORD(lParam) == HTCLIENT) {
			SetCursor(NULL);
			return TRUE;
		}
		return DefWindowProc(hWnd, message, wParam, lParam);

	case WM_LBUTTONDOWN:
	case WM_RBUTTONDOWN:
	case WM_MBUTTONDOWN:
	case WM_XBUTTONDOWN:
		LOG_DEBUG("MouseDown: msg=0x%04X captured=%d focus=%d min=%d",
			(unsigned)message, g_MouseCaptured ? 1 : 0, g_HasFocus ? 1 : 0, g_IsMinimized ? 1 : 0);

		// If we're not focused, request focus (helps click-to-activate).
		if (GetFocus() != hWnd) SetFocus(hWnd);

		if (!g_MouseCaptured) {
			CaptureMouse(hWnd);
		}
		return 0;

	case WM_INPUT:
		if (g_HasFocus) {
			return RawInput_ProcessInput(hWnd, wParam, lParam);
		}
		// Log occasionally if needed (can be spammy).
		// LOG_DEBUG("WM_INPUT ignored (no focus)");
		break;

	case WM_SIZE:
	{
		g_windowWidth = LOWORD(lParam);
		g_windowHeight = HIWORD(lParam);
		g_IsMinimized = (wParam == SIZE_MINIMIZED);

		if (g_windowWidth < 1) g_windowWidth = 1;
		if (g_windowHeight < 1) g_windowHeight = 1;

		LOG_INFO("WM_SIZE: wParam=%u (min=%d) client=%dx%d",
			(unsigned)wParam, g_IsMinimized ? 1 : 0, g_windowWidth, g_windowHeight);

		// Critical: on minimize, always unclip/show.
		if (g_IsMinimized) {
			ReleaseMouse(hWnd);
		}
		else {
			UpdateCursorState();
		}
		return 0;
	}

	case WM_SYSKEYDOWN:
	{
		// Alt+Enter
		if (wParam == VK_RETURN) {
			bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
			bool contextAlt = (lParam & (1 << 29)) != 0;
			if (altDown || contextAlt) {
				LOG_INFO("Alt+Enter: ToggleFullscreen");
				ToggleFullscreen(hWnd);
				return 0;
			}
		}

		// F10: release mouse if captured; never activate menu
		if (wParam == VK_F10) {
			LOG_INFO("F10: release mouse (captured=%d)", g_MouseCaptured ? 1 : 0);
			if (g_MouseCaptured) {
				ReleaseMouse(hWnd);
			}
			return 0;
		}
		break;
	}

	case WM_KEYDOWN:
		// Alt+Enter can sometimes appear here depending on focus/menu state
		if (wParam == VK_RETURN) {
			bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
			if (altDown) {
				LOG_INFO("Alt+Enter (WM_KEYDOWN): ToggleFullscreen");
				ToggleFullscreen(hWnd);
				return 0;
			}
		}

		if (wParam == VK_F10) {
			LOG_INFO("F10 (WM_KEYDOWN): release mouse (captured=%d)", g_MouseCaptured ? 1 : 0);
			if (g_MouseCaptured) {
				ReleaseMouse(hWnd);
			}
			return 0;
		}

		if (wParam == VK_F11) {
			App_ToggleWarp();   // manual warp/fast-forward toggle
			LOG_INFO("F11 (WM_KEYDOWN): warp toggled");
			return 0;
		}
		break;

	case WM_SYSCOMMAND:
	{
		int command = (wParam & 0xFFF0);

		LOG_DEBUG("WM_SYSCOMMAND: cmd=0x%04X", (unsigned)command);

		if (command == SC_SCREENSAVE || command == SC_MONITORPOWER) {
			if (g_Running && !g_IsMinimized) return 0;
		}

		// Suppress Alt key menu activation (matches your intent and winmain.cpp)
		if (command == SC_KEYMENU && (lParam >> 16) <= 0) return 0;

		return DefWindowProc(hWnd, message, wParam, lParam);
	}

	case WM_COMMAND:
	{
		int wmId = LOWORD(wParam);
		switch (wmId)
		{
		case IDM_LOADROM:    
			App_LoadRomDialog(hWnd); 
			break;
		case IDM_EJECTCART:
			App_EjectCartridge();
			break;
		case IDM_LOADPRG:    App_LoadPRGDialog(hWnd); break;
		case IDM_LOADDISK:   App_LoadDiskDialog(hWnd); break;
		case IDM_RESET:      App_Reset(); break;
		case IDM_ABOUT:      DialogBox(hInst, MAKEINTRESOURCE(IDD_ABOUTBOX), hWnd, About); break;
		case IDM_EXIT:       DestroyWindow(hWnd); break;

		case IDM_VIDEO_NTSC: ChangeVideoStandard(false); break;
		case IDM_VIDEO_PAL:  ChangeVideoStandard(true); break;

		case IDM_DRIVE_LLE:  App_SetDriveMode(true);  UpdateSettingsMenuChecks(hWnd); break;
		case IDM_DRIVE_HLE:  App_SetDriveMode(false); UpdateSettingsMenuChecks(hWnd); break;

		case IDM_SCALE_1X: g_window_scale = 1; ResizeWindowClient(hWnd); UpdateSettingsMenuChecks(hWnd); set_config_int("Display", "Scale", g_window_scale); break;
		case IDM_SCALE_2X: g_window_scale = 2; ResizeWindowClient(hWnd); UpdateSettingsMenuChecks(hWnd); set_config_int("Display", "Scale", g_window_scale); break;
		case IDM_SCALE_3X: g_window_scale = 3; ResizeWindowClient(hWnd); UpdateSettingsMenuChecks(hWnd); set_config_int("Display", "Scale", g_window_scale); break;
		case IDM_SCALE_4X: g_window_scale = 4; ResizeWindowClient(hWnd); UpdateSettingsMenuChecks(hWnd); set_config_int("Display", "Scale", g_window_scale); break;

		// Joystick Port Selection
		case IDM_JOY_PORT1:
			App_SetJoystickPort(1);
			UpdateSettingsMenuChecks(hWnd);
			break;
		case IDM_JOY_PORT2:
			App_SetJoystickPort(2);
			UpdateSettingsMenuChecks(hWnd);
			break;

		// Joystick Key Schemes
		case IDM_JOY_KEYS_ARROWS:
			App_SetJoystickKeyScheme(JOY_SCHEME_ARROWS);
			UpdateSettingsMenuChecks(hWnd);
			break;
		case IDM_JOY_KEYS_WASD:
			App_SetJoystickKeyScheme(JOY_SCHEME_WASD);
			UpdateSettingsMenuChecks(hWnd);
			break;
		case IDM_JOY_KEYS_NUMPAD:
			App_SetJoystickKeyScheme(JOY_SCHEME_NUMPAD);
			UpdateSettingsMenuChecks(hWnd);
			break;
		case IDM_JOY_KEYS_CUSTOM:
			// Show custom key configuration dialog
			if (DialogBox(hInst, MAKEINTRESOURCE(IDD_JOYSTICK_KEYS), hWnd, JoystickKeysDlgProc) == IDOK) {
				UpdateSettingsMenuChecks(hWnd);
			}
			break;

		case IDM_TOGGLE_FULLSCREEN:
			ToggleFullscreen(hWnd);
			break;

		default: return DefWindowProc(hWnd, message, wParam, lParam);
		}
	}
	return 0;

	case WM_DESTROY:
		LOG_INFO("WM_DESTROY");
		ReleaseMouse(hWnd);
		g_Running = false;
		PostQuitMessage(0);
		return 0;

	default:
		return DefWindowProc(hWnd, message, wParam, lParam);
	}

	// For WM_ACTIVATE we intentionally fall through to default handling.
	return DefWindowProc(hWnd, message, wParam, lParam);
}

// =============================================================================
// InitOpenGL - Initializes OpenGL 3.3 Core context, pixel formats, and textures.
// =============================================================================
bool InitOpenGL(HWND hWnd)
{
	g_hDC = GetDC(hWnd);
	if (!g_hDC) return false;

	PIXELFORMATDESCRIPTOR pfd = {};
	pfd.nSize = sizeof(PIXELFORMATDESCRIPTOR);
	pfd.nVersion = 1;
	pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
	pfd.iPixelType = PFD_TYPE_RGBA;
	pfd.cColorBits = 32;
	pfd.cDepthBits = 24;
	pfd.cStencilBits = 8;
	pfd.iLayerType = PFD_MAIN_PLANE;

	int pixelFormat = ChoosePixelFormat(g_hDC, &pfd);
	if (pixelFormat == 0) return false;
	if (!SetPixelFormat(g_hDC, pixelFormat, &pfd)) return false;

	HGLRC tempRC = wglCreateContext(g_hDC);
	if (!tempRC) return false;
	if (!wglMakeCurrent(g_hDC, tempRC)) return false;

	if (!gladLoadGL()) return false;
	ToggleVSync(false);

	PFNWGLCREATECONTEXTATTRIBSARBPROC wglCreateContextAttribsARB =
		(PFNWGLCREATECONTEXTATTRIBSARBPROC)wglGetProcAddress("wglCreateContextAttribsARB");

	if (wglCreateContextAttribsARB)
	{
		int attribs[] = {
			WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
			WGL_CONTEXT_MINOR_VERSION_ARB, 3,
			WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB,
			0
		};
		wglMakeCurrent(nullptr, nullptr);
		wglDeleteContext(tempRC);
		g_hRC = wglCreateContextAttribsARB(g_hDC, nullptr, attribs);
		if (!g_hRC) g_hRC = wglCreateContext(g_hDC);
	}
	else {
		g_hRC = tempRC;
	}

	if (!wglMakeCurrent(g_hDC, g_hRC)) return false;
	if (!gladLoadGL()) return false;

	glEnable(GL_BLEND);
	glGenTextures(1, &g_screenTexture);
	glBindTexture(GL_TEXTURE_2D, g_screenTexture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_BGRA, C64_SCREEN_WIDTH, C64_SCREEN_HEIGHT, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);

	return true;
}

// =============================================================================
// ShutdownOpenGL - Releases the OpenGL context and Device Context resources.
// =============================================================================
void ShutdownOpenGL() {
	if (g_hRC) { wglMakeCurrent(nullptr, nullptr); wglDeleteContext(g_hRC); g_hRC = nullptr; }
	if (g_hDC) { ReleaseDC(g_hWnd, g_hDC); g_hDC = nullptr; }
}

// =============================================================================
// MyRegisterClass - Registers the main window class with Windows.
// =============================================================================
ATOM MyRegisterClass(HINSTANCE hInstance) {
	WNDCLASSEXW wcex = { 0 };
	wcex.cbSize = sizeof(WNDCLASSEX);
	wcex.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
	wcex.lpfnWndProc = WndProc;
	wcex.hInstance = hInstance;
	wcex.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_WINDOWCODE));
	wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wcex.lpszMenuName = MAKEINTRESOURCEW(IDC_WINDOWCODE);
	wcex.lpszClassName = szWindowClass;
	wcex.hIconSm = LoadIcon(wcex.hInstance, MAKEINTRESOURCE(IDI_SMALL));
	return RegisterClassExW(&wcex);
}

// =============================================================================
// InitInstance - Creates the main application window and centers it on screen.
// =============================================================================
BOOL InitInstance(HINSTANCE hInstance, int nCmdShow) {
	hInst = hInstance;

	g_WindowTitleBase = L"Commodore 64 Emulator";

	RECT windowRect = { 0, 0, C64_SCREEN_WIDTH * g_window_scale, C64_SCREEN_HEIGHT * g_window_scale };
	AdjustWindowRect(&windowRect, WS_OVERLAPPEDWINDOW, TRUE);

	int windowWidth = windowRect.right - windowRect.left;
	int windowHeight = windowRect.bottom - windowRect.top;
    const auto monitor = monsel::Select(get_config_int("main", "starting_monitor", 1),
        get_config_string(std::string("main"), std::string("starting_monitor_id"), std::string()));
    const RECT position = monsel::CenterInWorkArea(windowWidth, windowHeight, monitor);
    int posX = position.left;
    int posY = position.top;

	g_hWnd = CreateWindowW(szWindowClass, g_WindowTitleBase.c_str(), WS_OVERLAPPEDWINDOW,
		posX, posY, windowWidth, windowHeight, nullptr, nullptr, hInstance, nullptr);

	if (!g_hWnd) return FALSE;

	ShowWindow(g_hWnd, nCmdShow);
	UpdateWindow(g_hWnd);

	g_MouseCaptured = false;
	UpdateWindowTitleForMouseCapture(g_hWnd);

	return TRUE;
}

// =============================================================================
// About - Dialog procedure for the "About" box.
// =============================================================================
INT_PTR CALLBACK About(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam) {
	UNREFERENCED_PARAMETER(lParam);
	if (message == WM_INITDIALOG) return (INT_PTR)TRUE;
	if (message == WM_COMMAND && (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)) {
		EndDialog(hDlg, LOWORD(wParam));
		return (INT_PTR)TRUE;
	}
	return (INT_PTR)FALSE;
}
