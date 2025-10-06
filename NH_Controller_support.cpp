#include <windows.h>
bool oskMode = false;


void setGlobalShift(bool down) {
	keybd_event(VK_SHIFT, MapVirtualKey(VK_SHIFT, 0), down ? 0 : KEYEVENTF_KEYUP, 0);
}


#include <SDL.h>
#include <map>
#include <vector>
#include <chrono>
#include <string>
#include <thread>
#include <fstream>
#include <filesystem>
#include <cctype>
#include <algorithm>


#include <gdiplus.h>
#include <shlwapi.h>
#include "resource.h"

struct SDL2Extractor {
	SDL2Extractor() {
		char exePath[MAX_PATH];
		GetModuleFileNameA(NULL, exePath, MAX_PATH);
		std::string appDir = std::filesystem::path(exePath).parent_path().string();
		HMODULE hInstance = GetModuleHandle(NULL);
		HRSRC hRes = FindResource(hInstance, MAKEINTRESOURCE(IDR_SDL2_DLL), RT_RCDATA);
		if (!hRes) return;
		DWORD resSize = SizeofResource(hInstance, hRes);
		HGLOBAL hData = LoadResource(hInstance, hRes);
		void* pData = LockResource(hData);
		std::string dllPath = appDir + "\\SDL2.dll";
		std::ofstream out(dllPath, std::ios::binary);
		out.write(reinterpret_cast<const char*>(pData), resSize);
		out.close();
	}
};
static SDL2Extractor sdl2_extractor;

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shlwapi.lib")
using namespace Gdiplus;

std::string GAME_WINDOW_TITLE = "Engine";




// === D-pad debounce ===
static Uint8 prevHat = 0;
Uint8 hat = 0;

HWND hKeyboardWnd = NULL;

// === Selector integration ===
struct KeyPos {
	float x, y, w, h;
};
Bitmap* selectorImage = nullptr;
int selectorRow = 0;
int selectorCol = 0;
std::vector<std::vector<KeyPos>> keyGrid;

void BuildKeyGrid() {
	keyGrid = {
		{ {40, 15, 0, 0}, {130, 15, 0, 0}, {220, 15, 0, 0}, {305, 15, 0, 0}, {395, 15, 0, 0},
		  {480, 15, 0, 0}, {570, 15, 0, 0}, {660, 15, 0, 0}, {750, 15, 0, 0}, {835, 15, 0, 0} },
		{ {40, 100, 0, 0}, {130, 100, 0, 0}, {220, 100, 0, 0}, {305, 100, 0, 0}, {395, 100, 0, 0},
		  {480, 100, 0, 0}, {570, 100, 0, 0}, {660, 100, 0, 0}, {750, 100, 0, 0}, {835, 100, 0, 0} },
		{ {40, 175, 0, 0}, {130, 175, 0, 0}, {220, 175, 0, 0}, {305, 175, 0, 0}, {395, 175, 0, 0},
		  {480, 175, 0, 0}, {570, 175, 0, 0}, {660, 175, 0, 0}, {750, 175, 0, 0}, {835, 175, 0, 0} },
		{ {40, 256, 0, 0}, {130, 256, 0, 0}, {220, 256, 0, 0}, {305, 256, 0, 0},
		  {395, 256, 0, 0}, {480, 256, 0, 0} },
		{ {100, 340, 0, 0}, {330, 340, 0, 0}, {545, 340, 0, 0}, {765, 340, 0, 0} }
	};
}

void MoveSelector(int dRow, int dCol) {
	selectorRow += dRow;
	selectorCol += dCol;
	if (selectorRow < 0) selectorRow = 0;
	if (selectorRow >= (int)keyGrid.size()) selectorRow = (int)keyGrid.size() - 1;
	if (selectorCol < 0) selectorCol = 0;
	if (selectorCol >= (int)keyGrid[selectorRow].size()) selectorCol = (int)keyGrid[selectorRow].size() - 1;
	InvalidateRect(hKeyboardWnd, NULL, TRUE);
}


Bitmap* LoadBitmapFromResource(HINSTANCE hInstance, int resID) {
	HRSRC hResource = FindResource(hInstance, MAKEINTRESOURCE(resID), RT_RCDATA);
	if (!hResource) return nullptr;
	DWORD imageSize = SizeofResource(hInstance, hResource);
	const void* pResourceData = LockResource(LoadResource(hInstance, hResource));
	if (!pResourceData) return nullptr;

	HGLOBAL hBuffer = GlobalAlloc(GMEM_MOVEABLE, imageSize);
	if (!hBuffer) return nullptr;
	void* pBuffer = GlobalLock(hBuffer);
	memcpy(pBuffer, pResourceData, imageSize);
	GlobalUnlock(hBuffer);

	IStream* pStream = nullptr;
	CreateStreamOnHGlobal(hBuffer, TRUE, &pStream);
	Bitmap* bmp = new Bitmap(pStream, FALSE);
	pStream->Release();
	return bmp;
}

HWND hOverlayWnd = NULL;
Bitmap* overlayImage = nullptr;
bool dragging = false;
POINT dragStart = { 0 };

void DrawOverlay(HDC hdc, RECT rc) {
	if (!overlayImage) return;
	Graphics g(hdc);
	float scale = 0.7f;  // 70% size
	g.DrawImage(overlayImage, 0, 0, (INT)(overlayImage->GetWidth() * scale), (INT)(overlayImage->GetHeight() * scale));

}

LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	switch (msg) {
	case WM_LBUTTONDOWN: {
		POINT pt = { LOWORD(lParam), HIWORD(lParam) };
		RECT closeRect = { overlayImage->GetWidth() * 0.7f - 20, 0, overlayImage->GetWidth() * 0.7f, 20 };
		if (PtInRect(&closeRect, pt)) {
			HWND hEngine = FindWindowA(NULL, GAME_WINDOW_TITLE.c_str());
			if (hEngine) {
				DWORD pid;
				GetWindowThreadProcessId(hEngine, &pid);
				HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
				if (hProc) {
					TerminateProcess(hProc, 0);
					CloseHandle(hProc);
				}
			}
			PostQuitMessage(0);
			return 0;
		}
		dragging = true;
		GetCursorPos(&dragStart);
		SetCapture(hwnd);
		break;
	}
	case WM_LBUTTONUP:
		dragging = false;
		ReleaseCapture();
		break;
	case WM_MOUSEMOVE:
		if (dragging) {
			POINT pt;
			GetCursorPos(&pt);
			int dx = pt.x - dragStart.x;
			int dy = pt.y - dragStart.y;
			RECT rc;
			GetWindowRect(hwnd, &rc);
			MoveWindow(hwnd, rc.left + dx, rc.top + dy, rc.right - rc.left, rc.bottom - rc.top, TRUE);
			dragStart = pt;
		}
		break;
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		RECT rc;
		GetClientRect(hwnd, &rc);
		DrawOverlay(hdc, rc);
		EndPaint(hwnd, &ps);
		break;
	}
	case WM_DESTROY:
		PostQuitMessage(0);
		break;
	}
	return DefWindowProc(hwnd, msg, wParam, lParam);
}

void ShowOverlay(HINSTANCE hInstance) {
	GdiplusStartupInput gdiplusStartupInput;
	ULONG_PTR gdiplusToken;
	GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);

	overlayImage = LoadBitmapFromResource(hInstance, 105); // IDB_CONTROLS_OVERLAY

	WNDCLASS wc = {};
	wc.lpfnWndProc = OverlayProc;
	wc.hInstance = hInstance;
	wc.lpszClassName = L"OverlayWindow";
	RegisterClass(&wc);

	int width = overlayImage->GetWidth() * 0.7f;
	int height = overlayImage->GetHeight() * 0.7f;
	hOverlayWnd = CreateWindowEx(WS_EX_LAYERED, wc.lpszClassName, L"", WS_POPUP, 0, 0, width, height, NULL, NULL, hInstance, NULL);
	SetLayeredWindowAttributes(hOverlayWnd, 0, 255, LWA_ALPHA);
	ShowWindow(hOverlayWnd, SW_SHOWNORMAL);
	UpdateWindow(hOverlayWnd);
}


using Clock = std::chrono::steady_clock;
using TimePoint = std::chrono::time_point<Clock>;

std::string appDir;
std::map<int, TimePoint> buttonPressTimes;
std::map<WORD, bool> keyStates;
HWND hWndGame = nullptr;
DWORD lastFocusTime = 0;

// === OSK movement and scale ===
float rightStickX = 0.0f, rightStickY = 0.0f;
float oskScale = 1.0f;
bool oskSizeChanged = false;

void focusGameWindowIfNeeded() {
	DWORD now = GetTickCount();
	if (!hWndGame || now - lastFocusTime > 15000) {
		hWndGame = FindWindowA(NULL, GAME_WINDOW_TITLE.c_str());
		if (hWndGame) SetForegroundWindow(hWndGame);
		lastFocusTime = now;
	}
}

void sendInputKey(WORD vk, bool down) {
	if (keyStates[vk] == down) return;
	keyStates[vk] = down;

	INPUT input = {};
	input.type = INPUT_KEYBOARD;
	input.ki.wVk = vk;
	input.ki.wScan = MapVirtualKey(vk, MAPVK_VK_TO_VSC);
	input.ki.dwFlags = KEYEVENTF_SCANCODE;
	// Ensure arrow keys are sent as extended keys (E0-prefixed)
	if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN) {
		input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
	}
	if (!down) input.ki.dwFlags |= KEYEVENTF_KEYUP;

	focusGameWindowIfNeeded();
	SendInput(1, &input, sizeof(INPUT));
}

void tapKey(WORD vk) {
	sendInputKey(vk, true);
	Sleep(30);
	sendInputKey(vk, false);
}


void sendChar(char c, bool /*forceShift*/) {
	SHORT vk = VkKeyScanA(c);
	if (vk == -1) return;

	BYTE vk_code = vk & 0xFF;
	tapKey(vk_code);
}



void mouseClick(bool down) {
	INPUT input = {};
	input.type = INPUT_MOUSE;
	input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
	focusGameWindowIfNeeded();
	SendInput(1, &input, sizeof(INPUT));
}

void rightMouseClick(bool down) {
	INPUT input = {};
	input.type = INPUT_MOUSE;
	input.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
	focusGameWindowIfNeeded();
	SendInput(1, &input, sizeof(INPUT));
}

void handleOptionsFile(const std::string& appDir) {
	std::string originalPath = appDir + "\\options";
	std::string backupPath = appDir + "\\options_backup";
	std::error_code ec;
	std::filesystem::rename(originalPath, backupPath, ec);
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	std::ofstream outFile(originalPath, std::ios::trunc);
	outFile << "volume.music=0.5000000\n"
		<< "volume.sound=0.5000000\n"
		<< "volume.dialog=0.5000000\n"
		<< "gameoption.musicscheme=0\n"
		<< "gameoption.newinterface_on=1\n"
		<< "gameoption.newicons_on=1\n"
		<< "gameoption.langinterface=0\n"
		<< "gameoption.keyboardlayout=0\n"
		<< "gameoption.animation_on=1\n"
		<< "gameoption.btlinterface_on=0\n"
		<< "cameramode.follow_on=1\n"
		<< "cameramode.invertcameras=0\n"
		<< "arcademode.realism_mode=0\n"
		<< "buildsettings.general_game=0\n"
		<< "buildsettings.ship_info=1\n"
		<< "buildsettings.visit_deck=1\n"
		<< "buildsettings.enable_buildingset=1\n"
		<< "buildsettings.enable_brothel=1\n"
		<< "buildsettings.corpsemode=3\n"
		<< "buildsettings.autoloot_on=1\n"
		<< "buildsettings.graphical=0\n"
		<< "buildsettings.loc_camera=0\n"
		<< "buildsettings.dialog_camera=0.3500000\n"
		<< "buildsettings.onsea_compass=2\n"
		<< "buildsettings.default_sails=1\n"
		<< "buildsettings.pirates_black_sails=2\n"
		<< "buildsettings.difficulty=0\n"
		<< "buildsettings.deathrate=40\n"
		<< "buildsettings.salary_multiplier=3\n"
		<< "buildsettings.no_theft=0\n"
		<< "buildsettings.lock_open=0\n"
		<< "buildsettings.generate_storms=1\n"
		<< "buildsettings.realism_character=0\n"
		<< "buildsettings.auto_skill_system=1\n"
		<< "buildsettings.enable_weaponsmod=1\n"
		<< "buildsettings.enable_ammomod=1\n"
		<< "buildsettings.sweden_allowed=1\n"
		<< "buildsettings.realism_interface=0\n"
		<< "buildsettings.it_rpg_style=1\n"
		<< "buildsettings.sy_rpg_style=0\n"
		<< "buildsettings.realistic_ship_purchase=0\n"
		<< "buildsettings.persuasion_tags=0\n"
		<< "buildsettings.realism_sea=0\n"
		<< "buildsettings.cannonpowder_mod=1\n"
		<< "buildsettings.food_on=1\n"
		<< "buildsettings.wdmap_ship_show_mode=0\n"
		<< "buildsettings.national_paint_schemes=1\n"
		<< "buildsettings.sailho_infolevel=2\n"
		<< "buildsettings.relation_ignore_friendly=1\n"
		<< "storyline=5\n"
		<< "controls=1\n"
		<< "controls.primaryland.ChrForward=key_w\n"
		<< "controls.primaryland.ChrForward.state=0\n"
		<< "controls.primaryland.ChrBackward=key_s\n"
		<< "controls.primaryland.ChrBackward.state=0\n"
		<< "controls.primaryland.ChrStrafeLeft=key_a\n"
		<< "controls.primaryland.ChrStrafeLeft.state=0\n"
		<< "controls.primaryland.ChrStrafeRight=key_d\n"
		<< "controls.primaryland.ChrStrafeRight.state=0\n"
		<< "controls.primaryland.ChrRun=vk_shift\n"
		<< "controls.primaryland.ChrRun.state=1\n"
		<< "controls.primaryland.ChrAction=vk_space\n"
		<< "controls.primaryland.ChrAction.state=0\n"
		<< "controls.primaryland.ChrActionAlt=vk_space\n"
		<< "controls.primaryland.ChrActionAlt.state=0\n"
		<< "controls.primaryland.equip=key_f\n"
		<< "controls.primaryland.equip.state=0\n"
		<< "controls.primaryland.ChrFightMode=key_e\n"
		<< "controls.primaryland.ChrFightMode.state=0\n"
		<< "controls.primaryland.BOAL_UsePotion=key_c\n"
		<< "controls.primaryland.BOAL_UsePotion.state=0\n"
		<< "controls.primaryland.SCHEFFNOW_RUSH=key_h\n"
		<< "controls.primaryland.SCHEFFNOW_RUSH.state=0\n"
		<< "controls.primaryland.Rapid_Raid=vk_numpad9\n"
		<< "controls.primaryland.Rapid_Raid.state=0\n"
		<< "controls.primaryland.ChrCamCameraSwitch=vk_tab\n"
		<< "controls.primaryland.ChrCamCameraSwitch.state=0\n"
		<< "controls.primaryland.LICommandsActivate=vk_return\n"
		<< "controls.primaryland.LICommandsActivate.state=0\n"
		<< "controls.primaryland.BIFastCommand=vk_f3\n"
		<< "controls.primaryland.BIFastCommand.state=0\n"
		<< "controls.primaryland.nk_dialogstart=key_t\n"
		<< "controls.primaryland.nk_dialogstart.state=0\n"
		<< "controls.primaryland.NK_AlwaysRunToggle=key_k\n"
		<< "controls.primaryland.NK_AlwaysRunToggle.state=0\n"
		<< "controls.primaryland.Sulan_ArchipelagoMap=key_m\n"
		<< "controls.primaryland.Sulan_ArchipelagoMap.state=0\n"
		<< "controls.primaryland.Interface=vk_f2\n"
		<< "controls.primaryland.Interface.state=0\n"
		<< "controls.fightmodecontrols.ChrForward=key_w\n"
		<< "controls.fightmodecontrols.ChrForward.state=0\n"
		<< "controls.fightmodecontrols.ChrBackward=key_s\n"
		<< "controls.fightmodecontrols.ChrBackward.state=0\n"
		<< "controls.fightmodecontrols.ChrStrafeLeft=key_a\n"
		<< "controls.fightmodecontrols.ChrStrafeLeft.state=0\n"
		<< "controls.fightmodecontrols.ChrStrafeRight=key_d\n"
		<< "controls.fightmodecontrols.ChrStrafeRight.state=0\n"
		<< "controls.fightmodecontrols.ChrRun=vk_shift\n"
		<< "controls.fightmodecontrols.ChrRun.state=1\n"
		<< "controls.fightmodecontrols.equip=key_f\n"
		<< "controls.fightmodecontrols.equip.state=0\n"
		<< "controls.fightmodecontrols.ChrFightMode=key_e\n"
		<< "controls.fightmodecontrols.ChrFightMode.state=0\n"
		<< "controls.fightmodecontrols.ChrAttackFast=vk_lbutton\n"
		<< "controls.fightmodecontrols.ChrAttackFast.state=0\n"
		<< "controls.fightmodecontrols.ChrBlock=vk_rbutton\n"
		<< "controls.fightmodecontrols.ChrBlock.state=0\n"
		<< "controls.fightmodecontrols.ChrRecoil=key_z\n"
		<< "controls.fightmodecontrols.ChrRecoil.state=0\n"
		<< "controls.fightmodecontrols.ChrFire=key_q\n"
		<< "controls.fightmodecontrols.ChrFire.state=0\n"
		<< "controls.fightmodecontrols.BOAL_UsePotion=key_c\n"
		<< "controls.fightmodecontrols.BOAL_UsePotion.state=0\n"
		<< "controls.fightmodecontrols.SCHEFFNOW_RUSH=key_h\n"
		<< "controls.fightmodecontrols.SCHEFFNOW_RUSH.state=0\n"
		<< "controls.fightmodecontrols.Rapid_Raid=vk_numpad9\n"
		<< "controls.fightmodecontrols.Rapid_Raid.state=0\n"
		<< "controls.fightmodecontrols.ChrCamCameraSwitch=vk_tab\n"
		<< "controls.fightmodecontrols.ChrCamCameraSwitch.state=0\n"
		<< "controls.fightmodecontrols.LICommandsActivate=vk_return\n"
		<< "controls.fightmodecontrols.LICommandsActivate.state=0\n"
		<< "controls.fightmodecontrols.BIFastCommand=vk_f3\n"
		<< "controls.fightmodecontrols.BIFastCommand.state=0\n"
		<< "controls.fightmodecontrols.nk_dialogstart=key_t\n"
		<< "controls.fightmodecontrols.nk_dialogstart.state=0\n"
		<< "controls.fightmodecontrols.NK_AlwaysRunToggle=key_k\n"
		<< "controls.fightmodecontrols.NK_AlwaysRunToggle.state=0\n"
		<< "controls.fightmodecontrols.Interface=vk_f2\n"
		<< "controls.fightmodecontrols.Interface.state=0\n"
		<< "controls.sailing3pers.ShipCamera_Forward=vk_lbutton\n"
		<< "controls.sailing3pers.ShipCamera_Forward.state=0\n"
		<< "controls.sailing3pers.ShipCamera_Backward=vk_rbutton\n"
		<< "controls.sailing3pers.ShipCamera_Backward.state=0\n"
		<< "controls.sailing3pers.Ship_TurnLeft=key_a\n"
		<< "controls.sailing3pers.Ship_TurnLeft.state=0\n"
		<< "controls.sailing3pers.Ship_TurnRight=key_d\n"
		<< "controls.sailing3pers.Ship_TurnRight.state=0\n"
		<< "controls.sailing3pers.Ship_RaiseSails=key_w\n"
		<< "controls.sailing3pers.Ship_RaiseSails.state=0\n"
		<< "controls.sailing3pers.Ship_LowerSails=key_s\n"
		<< "controls.sailing3pers.Ship_LowerSails.state=0\n"
		<< "controls.sailing3pers.Ship_PowerUp=vk_add\n"
		<< "controls.sailing3pers.Ship_PowerUp.state=0\n"
		<< "controls.sailing3pers.Ship_PowerDown=vk_subtract\n"
		<< "controls.sailing3pers.Ship_PowerDown.state=0\n"
		<< "controls.sailing3pers.Ship_PowerZero=vk_multiply\n"
		<< "controls.sailing3pers.Ship_PowerZero.state=0\n"
		<< "controls.sailing3pers.Ship_Fire=key_q\n"
		<< "controls.sailing3pers.Ship_Fire.state=0\n"
		<< "controls.sailing3pers.TIH_FireDrill=key_c\n"
		<< "controls.sailing3pers.TIH_FireDrill.state=0\n"
		<< "controls.sailing3pers.MiniMapZoomIn=key_e\n"
		<< "controls.sailing3pers.MiniMapZoomIn.state=0\n"
		<< "controls.sailing3pers.MiniMapZoomOut=key_f\n"
		<< "controls.sailing3pers.MiniMapZoomOut.state=0\n"
		<< "controls.sailing3pers.Sea_CameraSwitch=vk_tab\n"
		<< "controls.sailing3pers.Sea_CameraSwitch.state=0\n"
		<< "controls.sailing3pers.BICommandsActivate=vk_return\n"
		<< "controls.sailing3pers.BICommandsActivate.state=0\n"
		<< "controls.sailing3pers.BIFastCommand=vk_f3\n"
		<< "controls.sailing3pers.BIFastCommand.state=0\n"
		<< "controls.sailing3pers.ControlDown=vk_control\n"
		<< "controls.sailing3pers.ControlDown.state=0\n"
		<< "controls.sailing3pers.ControlUp=vk_control\n"
		<< "controls.sailing3pers.ControlUp.state=4\n"
		<< "controls.sailing3pers.NK_AlwaysRunToggle=key_k\n"
		<< "controls.sailing3pers.NK_AlwaysRunToggle.state=0\n"
		<< "controls.sailing3pers.Sulan_ArchipelagoMap=key_m\n"
		<< "controls.sailing3pers.Sulan_ArchipelagoMap.state=0\n"
		<< "controls.sailing3pers.Interface=vk_f2\n"
		<< "controls.sailing3pers.Interface.state=0\n"
		<< "controls.sailing1pers.DeckCamera_Forward=vk_rbutton\n"
		<< "controls.sailing1pers.DeckCamera_Forward.state=0\n"
		<< "controls.sailing1pers.DeckCamera_Backward=vk_lbutton\n"
		<< "controls.sailing1pers.DeckCamera_Backward.state=0\n"
		<< "controls.sailing1pers.Ship_TurnLeft=key_a\n"
		<< "controls.sailing1pers.Ship_TurnLeft.state=0\n"
		<< "controls.sailing1pers.Ship_TurnRight=key_d\n"
		<< "controls.sailing1pers.Ship_TurnRight.state=0\n"
		<< "controls.sailing1pers.Ship_RaiseSails=key_w\n"
		<< "controls.sailing1pers.Ship_RaiseSails.state=0\n"
		<< "controls.sailing1pers.Ship_LowerSails=key_s\n"
		<< "controls.sailing1pers.Ship_LowerSails.state=0\n"
		<< "controls.sailing1pers.Ship_PowerUp=vk_add\n"
		<< "controls.sailing1pers.Ship_PowerUp.state=0\n"
		<< "controls.sailing1pers.Ship_PowerDown=vk_subtract\n"
		<< "controls.sailing1pers.Ship_PowerDown.state=0\n"
		<< "controls.sailing1pers.Ship_PowerZero=vk_multiply\n"
		<< "controls.sailing1pers.Ship_PowerZero.state=0\n"
		<< "controls.sailing1pers.Ship_Fire=key_q\n"
		<< "controls.sailing1pers.Ship_Fire.state=0\n"
		<< "controls.sailing1pers.Aimed_Ship_Fire=key_v\n"
		<< "controls.sailing1pers.Aimed_Ship_Fire.state=0\n"
		<< "controls.sailing1pers.TIH_FireDrill=key_c\n"
		<< "controls.sailing1pers.TIH_FireDrill.state=0\n"
		<< "controls.sailing1pers.TelescopeIn=vk_control\n"
		<< "controls.sailing1pers.TelescopeIn.state=0\n"
		<< "controls.sailing1pers.TelescopeOut=vk_control\n"
		<< "controls.sailing1pers.TelescopeOut.state=4\n"
		<< "controls.sailing1pers.MiniMapZoomIn=key_e\n"
		<< "controls.sailing1pers.MiniMapZoomIn.state=0\n"
		<< "controls.sailing1pers.MiniMapZoomOut=key_f\n"
		<< "controls.sailing1pers.MiniMapZoomOut.state=0\n"
		<< "controls.sailing1pers.Sea_CameraSwitch=vk_tab\n"
		<< "controls.sailing1pers.Sea_CameraSwitch.state=0\n"
		<< "controls.sailing1pers.BICommandsActivate=vk_return\n"
		<< "controls.sailing1pers.BICommandsActivate.state=0\n"
		<< "controls.sailing1pers.BIFastCommand=vk_f3\n"
		<< "controls.sailing1pers.BIFastCommand.state=0\n"
		<< "controls.sailing1pers.NK_AlwaysRunToggle=key_k\n"
		<< "controls.sailing1pers.NK_AlwaysRunToggle.state=0\n"
		<< "controls.sailing1pers.Sulan_ArchipelagoMap=key_m\n"
		<< "controls.sailing1pers.Sulan_ArchipelagoMap.state=0\n"
		<< "controls.sailing1pers.Interface=vk_f2\n"
		<< "controls.sailing1pers.Interface.state=0\n"
		<< "controls.worldmapcontrols.WMapShipSailUp=key_w\n"
		<< "controls.worldmapcontrols.WMapShipSailUp.state=0\n"
		<< "controls.worldmapcontrols.WMapShipSailDown=key_s\n"
		<< "controls.worldmapcontrols.WMapShipSailDown.state=0\n"
		<< "controls.worldmapcontrols.WMapShipTurnLeft=key_a\n"
		<< "controls.worldmapcontrols.WMapShipTurnLeft.state=0\n"
		<< "controls.worldmapcontrols.WMapShipTurnRight=key_d\n"
		<< "controls.worldmapcontrols.WMapShipTurnRight.state=0\n"
		<< "controls.worldmapcontrols.WMapCameraSwitch=vk_tab\n"
		<< "controls.worldmapcontrols.WMapCameraSwitch.state=0\n"
		<< "controls.worldmapcontrols.WMapCameraRotate=vk_control\n"
		<< "controls.worldmapcontrols.WMapCameraRotate.state=0\n"
		<< "controls.worldmapcontrols.WMapForward=vk_lbutton\n"
		<< "controls.worldmapcontrols.WMapForward.state=0\n"
		<< "controls.worldmapcontrols.WMapBackward=vk_rbutton\n"
		<< "controls.worldmapcontrols.WMapBackward.state=0\n"
		<< "controls.worldmapcontrols.WMapCancel=vk_return\n"
		<< "controls.worldmapcontrols.WMapCancel.state=0\n"
		<< "controls.worldmapcontrols.WMapSkipEncounter=key_b\n"
		<< "controls.worldmapcontrols.WMapSkipEncounter.state=0\n"
		<< "controls.worldmapcontrols.Sulan_ArchipelagoMap=key_m\n"
		<< "controls.worldmapcontrols.Sulan_ArchipelagoMap.state=0\n"
		<< "controls.worldmapcontrols.Interface=vk_f2\n"
		<< "controls.worldmapcontrols.Interface.state=0\n"
		<< "controls.general.ScreenCleaning=vk_f9\n"
		<< "controls.general.ScreenCleaning.state=0\n"
		<< "controls.general.BOAL_Control=key_r\n"
		<< "controls.general.BOAL_Control.state=0\n"
		<< "controls.general.BOAL_Control0=key_g\n"
		<< "controls.general.BOAL_Control0.state=0\n"
		<< "controls.general.nk_dialogstart=key_t\n"
		<< "controls.general.nk_dialogstart.state=0\n"
		<< "controls.general.NK_AlwaysRunToggle=key_k\n"
		<< "controls.general.NK_AlwaysRunToggle.state=0\n"
		<< "controls.general.NK_LogsToggle=key_l\n"
		<< "controls.general.NK_LogsToggle.state=0\n"
		<< "controls.general.Sulan_ArchipelagoMap=key_m\n"
		<< "controls.general.Sulan_ArchipelagoMap.state=0\n"
		<< "controls.general.BOAL_Control2=key_o\n"
		<< "controls.general.BOAL_Control2.state=0\n"
		<< "nomusicinterrupt=1\n"
		<< "mouse.x_sensitivity=0.5000000\n"
		<< "mouse.y_sensitivity=0.5000000\n"
		<< "video.contrast=1.0000000\n"
		<< "video.gamma=1.0000000\n"
		<< "video.brightness=0.0000000\n"
		<< "profile.free_play=Player\n"
		<< "end=1";
	outFile.close();
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
}

void restoreOptionsFile(const std::string& appDir) {
	std::string originalPath = appDir + "\\options";
	std::string backupPath = appDir + "\\options_backup";
	std::error_code ec;
	std::filesystem::remove(originalPath, ec);
	std::filesystem::rename(backupPath, originalPath, ec);
}


std::string detectEngineExe(const std::string& dir) {
	std::vector<std::string> candidates = { "Engine.exe", "ENGINE.exe", "maelstrom.exe" };
	for (const auto& exe : candidates) {
		std::string fullPath = dir + "\\" + exe;
		if (std::filesystem::exists(fullPath)) {
			return exe;
		}
	}
	return "Engine.exe"; // fallback default
}

void launchAndMonitorEngine() {
	char exePath[MAX_PATH];
	GetModuleFileNameA(NULL, exePath, MAX_PATH);
	std::string dir(exePath);
	dir = dir.substr(0, dir.find_last_of("\\/"));
	std::string engineExeName = detectEngineExe(dir);
	std::string enginePath = dir + "\\" + engineExeName;
	GAME_WINDOW_TITLE = engineExeName.substr(0, engineExeName.find_last_of("."));

	STARTUPINFOA si = { sizeof(si) };
	PROCESS_INFORMATION pi;
	if (!CreateProcessA(enginePath.c_str(), NULL, NULL, NULL, FALSE, 0, NULL, dir.c_str(), &si, &pi)) {
		MessageBoxA(0, "Could not start Engine.exe!", "Error", MB_ICONERROR);
		exit(1);
	}

	std::thread([=]() {
		WaitForSingleObject(pi.hProcess, INFINITE);
		CloseHandle(pi.hProcess);
		CloseHandle(pi.hThread);
		restoreOptionsFile(appDir);
		exit(0);
		}).detach();
}

void ProcessWindowsMessages() {
	MSG msg;
	while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}
}



// === New Keyboard overlay logic (L3 + R3 toggle) ===

Bitmap* keyboardImage = nullptr;
bool keyboardVisible = false;
bool capsLockActive = false;
std::string char_mapping[] = { "1234567890","abcdefghij","klmnopqrst","uvwxyz" };

// === Added overlay position and scale variables ===
float keyboardPosX = 100.0f;
float keyboardPosY = 100.0f;
float keyboardScale = 1.0f;


LRESULT CALLBACK KeyboardProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	switch (msg) {
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		RECT rc;
		GetClientRect(hwnd, &rc);

		HDC memDC = CreateCompatibleDC(hdc);
		HBITMAP memBitmap = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
		HGDIOBJ oldBitmap = SelectObject(memDC, memBitmap);

		Graphics g(memDC);
		g.SetSmoothingMode(SmoothingModeAntiAlias);

		if (keyboardImage) {
			int targetWidth = rc.right - rc.left;
			int targetHeight = rc.bottom - rc.top;
			g.DrawImage(keyboardImage, 0, 0, targetWidth, targetHeight);
		}

		if (selectorImage && !keyGrid.empty()) {
			KeyPos kp = keyGrid[selectorRow][selectorCol];
			float selX = kp.x * keyboardScale;
			float selY = kp.y * keyboardScale;
			float selW = selectorImage->GetWidth() * keyboardScale;
			float selH = selectorImage->GetHeight() * keyboardScale;

			ImageAttributes attr;
			g.DrawImage(selectorImage, RectF(selX, selY, selW, selH), 0, 0,
				(REAL)selectorImage->GetWidth(), (REAL)selectorImage->GetHeight(),
				UnitPixel, &attr);
		}

		BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDC, 0, 0, SRCCOPY);

		SelectObject(memDC, oldBitmap);
		DeleteObject(memBitmap);
		DeleteDC(memDC);
		EndPaint(hwnd, &ps);
		break;
	}
	case WM_DESTROY:
		keyboardVisible = false;
		hKeyboardWnd = NULL;
		break;
	}
	return DefWindowProc(hwnd, msg, wParam, lParam);
}
void ShowKeyboardOverlay(HINSTANCE hInstance) {
	// Explicitly re-sync global shift when opening OSK
	if (capsLockActive) {
		setGlobalShift(true);
	}

	if (keyboardVisible) return;

	keyboardImage = LoadBitmapFromResource(hInstance, capsLockActive ? IDB_BACKGROUND_CAPS : IDB_BACKGROUND);
	selectorImage = LoadBitmapFromResource(hInstance, IDB_SELECTOR);
	BuildKeyGrid();
	if (!keyboardImage) return;

	WNDCLASS wc = {};
	wc.lpfnWndProc = KeyboardProc;
	wc.hInstance = hInstance;
	wc.lpszClassName = L"KeyboardWindow";
	RegisterClass(&wc);

	int width = keyboardImage->GetWidth() * 0.3f;
	int height = keyboardImage->GetHeight() * 0.3f;

	hKeyboardWnd = CreateWindowEx(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
		wc.lpszClassName, L"", WS_POPUP, 50, 50, width, height, NULL, NULL, hInstance, NULL);

	SetLayeredWindowAttributes(hKeyboardWnd, 0, 255, LWA_ALPHA);
	ShowWindow(hKeyboardWnd, SW_SHOWNORMAL);
	UpdateWindow(hKeyboardWnd);
	keyboardVisible = true;
}

void HideKeyboardOverlay() {
	// Reset global shift on OSK close
	setGlobalShift(false);

	if (hKeyboardWnd) {
		DestroyWindow(hKeyboardWnd);
		hKeyboardWnd = NULL;
	}
	keyboardVisible = false;
}

bool l3Pressed = false;
bool r3Pressed = false;
Uint32 l3r3LastTime = 0;
const Uint32 toggleThresholdMs = 300;








int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
	char exePath[MAX_PATH];
	GetModuleFileNameA(NULL, exePath, MAX_PATH);
	appDir = std::string(exePath);
	appDir = appDir.substr(0, appDir.find_last_of("\\/"));
	ShowOverlay(hInstance);
	handleOptionsFile(appDir);

	launchAndMonitorEngine();

	SDL_Init(SDL_INIT_GAMECONTROLLER);
	SDL_GameController* controller = nullptr;
	if (SDL_NumJoysticks() > 0 && SDL_IsGameController(0)) {
		controller = SDL_GameControllerOpen(0);
	}

	if (!controller) return -1;


	// === CONTROLLER BUTTON TO KEY BINDINGS ===
	std::map<SDL_GameControllerButton, std::vector<WORD>> controllerToVKBindings = {
		{ SDL_CONTROLLER_BUTTON_DPAD_UP,    { VK_UP, 'W', VK_F3 } },
		{ SDL_CONTROLLER_BUTTON_DPAD_DOWN,  { VK_DOWN, 'S', 'M' } },
		{ SDL_CONTROLLER_BUTTON_DPAD_LEFT,  { VK_LEFT, 'C', 'H' } },
		{ SDL_CONTROLLER_BUTTON_DPAD_RIGHT, { VK_RIGHT, VK_CONTROL } },
		{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, { VK_RBUTTON } },
		{ SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, { 'Q', 'V' } },
		{ SDL_CONTROLLER_BUTTON_A, { } }, // Mouse Left handled separately
		{ SDL_CONTROLLER_BUTTON_B, { 'E' } },
		{ SDL_CONTROLLER_BUTTON_X, { VK_RETURN, VK_NUMPAD5 } },
		{ SDL_CONTROLLER_BUTTON_Y, { 'F' } },
		{ SDL_CONTROLLER_BUTTON_BACK, { VK_ESCAPE } },
		{ SDL_CONTROLLER_BUTTON_START, { VK_F1 } },
		{ SDL_CONTROLLER_BUTTON_GUIDE, { VK_F2 } },
		{ SDL_CONTROLLER_BUTTON_LEFTSTICK, { VK_TAB } },
		{ SDL_CONTROLLER_BUTTON_RIGHTSTICK, { 'K' } }
	};

	std::map<SDL_GameControllerButton, bool> previousButtonStates;

	auto updateControllerButtons = [&](SDL_GameController* controller) {
		if (!keyboardVisible) {

			for (const auto& pair : controllerToVKBindings) {
				SDL_GameControllerButton button = pair.first;
				bool isPressed = SDL_GameControllerGetButton(controller, button);
				bool wasPressed = previousButtonStates[button];
				if (isPressed != wasPressed) {
					previousButtonStates[button] = isPressed;
					for (WORD vk : pair.second) {
						sendInputKey(vk, isPressed);
					}
				}
			}

			// Handle special mouse clicks separately
			bool aPressed = SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_A);
			static bool aWasPressed = false;
			if (aPressed != aWasPressed) {
				aWasPressed = aPressed;
				mouseClick(aPressed);
			}

			bool l1Pressed = SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
			static bool l1WasPressed = false;
			if (l1Pressed != l1WasPressed) {
				l1WasPressed = l1Pressed;
				rightMouseClick(l1Pressed);
			}


			// === Left Stick Digital Direction Handling ===
			static bool leftUp = false, leftDown = false, leftLeft = false, leftRight = false;
			Sint16 lx = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTX);
			Sint16 ly = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTY);
			const Sint16 dirThreshold = 16000;

			bool nowUp = ly < -dirThreshold;
			bool nowDown = ly > dirThreshold;
			bool nowLeft = lx < -dirThreshold;
			bool nowRight = lx > dirThreshold;

			if (nowUp != leftUp) {
				leftUp = nowUp;
				sendInputKey('W', nowUp);
				sendInputKey(VK_NUMPAD4, nowUp);
				sendInputKey(VK_NUMPAD3, nowUp);
			}
			if (nowDown != leftDown) {
				leftDown = nowDown;
				sendInputKey('S', nowDown);
				sendInputKey(VK_NUMPAD1, nowDown);
				sendInputKey(VK_NUMPAD6, nowDown);
			}
			if (nowLeft != leftLeft) {
				leftLeft = nowLeft;
				sendInputKey('A', nowLeft);
			}
			if (nowRight != leftRight) {
				leftRight = nowRight;
				sendInputKey('D', nowRight);
			}

			// === Trigger Axis Logic ===
			static bool l2Held = false, r2Held = false;
			Sint16 l2 = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERLEFT);
			Sint16 r2 = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);

			bool l2Now = l2 > 16000;
			bool r2Now = r2 > 16000;

			if (l2Now != l2Held) {
				l2Held = l2Now;
				sendInputKey('G', l2Now);
			}
			if (r2Now != r2Held) {
				r2Held = r2Now;
				sendInputKey('R', r2Now);
			}

		}
		};
	while (true) {
		ProcessWindowsMessages();
		SDL_GameControllerUpdate();
		prevHat = hat;
		updateControllerButtons(controller);

		Sint16 rx = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_RIGHTX);
		Sint16 ry = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_RIGHTY);

		float deadZone = 8000.0f;
		float maxZone = 32000.0f;
		float magnitude = sqrtf((float)(rx * rx + ry * ry));

		float normX = 0.0f, normY = 0.0f;
		if (magnitude > deadZone) {
			float effectiveRange = maxZone - deadZone;
			float scaledMag = (magnitude - deadZone) / effectiveRange;
			if (scaledMag > 1.0f) scaledMag = 1.0f;

			float easing = 0.05f;  // ease-in feel
			float accel = powf(scaledMag, 1.5f) * 7.0f;  // non-linear acceleration

			normX = ((float)rx / magnitude) * accel;
			normY = ((float)ry / magnitude) * accel;

			INPUT input = {};
			input.type = INPUT_MOUSE;
			input.mi.dx = (LONG)normX;
			input.mi.dy = (LONG)normY;
			input.mi.dwFlags = MOUSEEVENTF_MOVE;
			focusGameWindowIfNeeded();
			SendInput(1, &input, sizeof(INPUT));
		}


		bool l3Now = SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_LEFTSTICK);
		bool r3Now = SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_RIGHTSTICK);
		Uint32 now = SDL_GetTicks();
		if (l3Now && !l3Pressed) {
			l3r3LastTime = now;
		}
		if (r3Now && !r3Pressed && (now - l3r3LastTime) < toggleThresholdMs) {
			if (keyboardVisible) {
				HideKeyboardOverlay();
			}
			else {
				ShowKeyboardOverlay(hInstance);
			}
			l3r3LastTime = 0;
		}
		l3Pressed = l3Now;
		r3Pressed = r3Now;


		// === Overlay control logic addition ===
		if (keyboardVisible) {
			const Sint16 deadzone = 8000;

			Sint16 rx = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_RIGHTX);
			Sint16 ry = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_RIGHTY);
			Sint16 ly = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTY);

			float moveSpeed = 15.0f;
			float scaleSpeed = 0.02f;

			if (abs(rx) > deadzone) {
				keyboardPosX += rx / 32768.0f * moveSpeed;
			}
			if (abs(ry) > deadzone) {
				keyboardPosY += ry / 32768.0f * moveSpeed;
			}
			if (abs(ly) > deadzone) {
				keyboardScale -= ly / 32768.0f * scaleSpeed;
				if (keyboardScale < 0.1f) keyboardScale = 0.1f;
				if (keyboardScale > 2.0f) keyboardScale = 2.0f;
			}

			// Update window size and position based on scale
			SetWindowPos(hKeyboardWnd, HWND_TOPMOST, (int)keyboardPosX, (int)keyboardPosY,
				(int)(keyboardImage->GetWidth() * keyboardScale), (int)(keyboardImage->GetHeight() * keyboardScale),
				SWP_NOZORDER | SWP_NOACTIVATE);
			InvalidateRect(hKeyboardWnd, NULL, TRUE);


			static bool oskUpPressed = false;
			static bool oskDownPressed = false;
			static bool oskLeftPressed = false;
			static bool oskRightPressed = false;

			bool upNow = SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_DPAD_UP);
			bool downNow = SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
			bool leftNow = SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
			bool rightNow = SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);

			if (upNow && !oskUpPressed) MoveSelector(-1, 0);
			if (downNow && !oskDownPressed) MoveSelector(1, 0);
			if (leftNow && !oskLeftPressed) MoveSelector(0, -1);
			if (rightNow && !oskRightPressed) MoveSelector(0, 1);

			oskUpPressed = upNow;
			oskDownPressed = downNow;
			oskLeftPressed = leftNow;
			oskRightPressed = rightNow;

			bool xNow = SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_X);
			static bool xPrev = false;
			if (xNow && !xPrev) {
				if (selectorRow == 4 && selectorCol == 0) {
					capsLockActive = !capsLockActive;
					setGlobalShift(capsLockActive);
					if (keyboardImage) delete keyboardImage;
					keyboardImage = LoadBitmapFromResource(hInstance, capsLockActive ? IDB_BACKGROUND_CAPS : IDB_BACKGROUND);
				}
				else if (selectorRow == 3 && selectorCol == 6) {
					sendInputKey(VK_LEFT, true);
					Sleep(30);
					sendInputKey(VK_LEFT, false);
				}
				else if (selectorRow == 3 && selectorCol == 7) {
					sendInputKey(VK_RIGHT, true);
					Sleep(30);
					sendInputKey(VK_RIGHT, false);
				}
				else if (selectorRow >= 0 && selectorRow < 4) {
					if (selectorCol >= 0 && selectorCol < (int)char_mapping[selectorRow].length()) {
						char keyChar = char_mapping[selectorRow][selectorCol];
						if (isalpha(keyChar)) {
							sendChar(keyChar, capsLockActive);
						}
						else {
							tapKey(VkKeyScanA(keyChar) & 0xFF);
						}
					}
				}
				else if (selectorRow == 4 && selectorCol == 1) {
					tapKey(VK_BACK);
				}
				else if (selectorRow == 4 && selectorCol == 2) {
					tapKey(VK_SPACE);
				}
				else if (selectorRow == 4 && selectorCol == 3) {
					tapKey(VK_RETURN);
					HideKeyboardOverlay();
				}
			}
			xPrev = xNow;



			// Block game input logic entirely
			continue;
		}


		SDL_Delay(8);
	}

	SDL_GameControllerClose(controller);
	SDL_Quit();
	return 0;



	prevHat = hat;
}