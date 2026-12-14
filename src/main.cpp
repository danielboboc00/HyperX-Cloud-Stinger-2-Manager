// Cloud Stinger 2 Battery: battery level of the HyperX Cloud Stinger 2 Wireless in the Windows tray.
// There is always one icon and one panel, even with two of these headsets on the same PC.

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shellscalingapi.h>
#include <dbt.h>
#include <algorithm>
#include "audio.h"
#include "draw.h"
#include "resource.h"

using std::max;
using std::min;

namespace {

constexpr wchar_t APP_NAME[] = L"Cloud Stinger 2 Battery";
constexpr wchar_t HEADSET_SOUND[] = L"Cloud Stinger 2 Wireless";  // part of the name of its sound output
constexpr wchar_t RUN_KEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RUN_VALUE[] = L"CloudStinger2Battery";

enum : UINT { WM_APP_TRAY = WM_APP + 1, WM_APP_RESULT, WM_APP_SHOW, WM_APP_QUIT, WM_APP_AUDIO, WM_APP_VOLUME };
enum : UINT_PTR { TIMER_POLL = 1, TIMER_ANIMATE, TIMER_DEVICES, TIMER_AUDIO, TIMER_VOLUME, TIMER_TEST };
enum : UINT {
    CMD_OPEN = 1, CMD_REFRESH, CMD_PIN, CMD_AUTOSTART, CMD_SOUND_SETTINGS, CMD_EXIT,
    CMD_ICON = 100, CMD_INTERVAL = 200, CMD_LOW = 300, CMD_THEME = 400,
    CMD_AUDIO = 1000  // + 100 for inputs + position in the list
};

const int INTERVALS[] = { 1, 2, 5, 10, 15, 30 };
const int LOW_LEVELS[] = { 10, 15, 20, 25, 30, 40 };

enum Theme { THEME_WINDOWS, THEME_DARK, THEME_LIGHT, THEME_COUNT };

struct Settings {
    int     interval = 5;   // minutes
    int     icon = ICON_NUMBER;
    int     theme = THEME_WINDOWS;  // of the panel and the menus; the tray icon always suits the taskbar
    bool    pinned = false;
    int     x = CW_USEDEFAULT, y = CW_USEDEFAULT;  // pinned position
    Palette palette = { RGB(61, 204, 127), RGB(245, 181, 61), RGB(236, 84, 84), 25 };
};

HWND      g_wnd;
Settings  g_cfg;
wchar_t   g_ini[MAX_PATH];
bool      g_demo;

Row  g_rows[MAX_HEADSETS];
int  g_count;
bool g_everRead, g_reading, g_readAgain;
SYSTEMTIME g_readAt;

UINT      g_dpi = 96;
Button    g_hover = BTN_NONE;
bool      g_tracking, g_menuOpen, g_dragging;
ULONGLONG g_hiddenAt, g_sweepStart;
float     g_sweep = 1;

AudioDevice g_audio[AUDIO_FLOW_COUNT][MAX_AUDIO_DEVICES];
int         g_audioCount[AUDIO_FLOW_COUNT];
Volume      g_volume = { -1, false };
int         g_wantedVolume, g_appliedVolume;  // while the slider is dragged

const wchar_t* g_note = L"";  // what came of a sound test, shown at the bottom for a while
ULONGLONG      g_noteUntil;

HICON g_trayIcon;
UINT  g_taskbarCreated;

// ---------------------------------------------------------------- settings

void SettingsPath() {
    PWSTR dir = nullptr;
    if (SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &dir) == S_OK && lstrlenW(dir) < MAX_PATH - 40) {
        wsprintfW(g_ini, L"%s\\CloudStinger2Battery", dir);
        CreateDirectoryW(g_ini, nullptr);
        lstrcatW(g_ini, L"\\settings.ini");
    }
    CoTaskMemFree(dir);
}

int ReadInt(const wchar_t* key, int fallback) { return (int)GetPrivateProfileIntW(L"app", key, fallback, g_ini); }

void WriteInt(const wchar_t* key, int value) {
    if (g_demo) return;
    wchar_t v[16];
    wsprintfW(v, L"%d", value);
    WritePrivateProfileStringW(L"app", key, v, g_ini);
}

COLORREF ReadColor(const wchar_t* key, COLORREF fallback) {
    wchar_t v[16] = L"";
    GetPrivateProfileStringW(L"colors", key, L"", v, 16, g_ini);
    const wchar_t* hex = v[0] == L'#' ? v + 1 : v;
    if (lstrlenW(hex) != 6) return fallback;
    wchar_t* end;
    unsigned long rgb = wcstoul(hex, &end, 16);
    return *end ? fallback : RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255);
}

void LoadSettings() {
    Settings d;
    g_cfg.interval = min(max(ReadInt(L"interval", d.interval), 1), 240);
    g_cfg.palette.lowAt = min(max(ReadInt(L"low", d.palette.lowAt), 1), 49);
    int icon = ReadInt(L"icon", d.icon);
    g_cfg.icon = icon >= 0 && icon < ICON_STYLE_COUNT ? icon : ICON_NUMBER;
    int theme = ReadInt(L"theme", d.theme);
    g_cfg.theme = theme >= 0 && theme < THEME_COUNT ? theme : THEME_WINDOWS;
    g_cfg.pinned = ReadInt(L"pinned", 0) != 0;
    g_cfg.x = ReadInt(L"x", d.x);
    g_cfg.y = ReadInt(L"y", d.y);
    g_cfg.palette.high = ReadColor(L"high", d.palette.high);
    g_cfg.palette.medium = ReadColor(L"medium", d.palette.medium);
    g_cfg.palette.low = ReadColor(L"low", d.palette.low);
}

// The Run key itself is the setting, so it can never disagree with a copy in the ini file.
bool AutostartCommand(wchar_t* out) {
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    wsprintfW(out, L"\"%s\" --hidden", exe);
    return true;
}

bool AutostartValue(wchar_t* out, DWORD chars) {
    DWORD bytes = chars * sizeof(wchar_t);
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE, RRF_RT_REG_SZ, nullptr, out, &bytes) == ERROR_SUCCESS;
}

bool AutostartOn() {
    wchar_t v[MAX_PATH + 32];
    return AutostartValue(v, MAX_PATH + 32);
}

void SetAutostart(bool on) {
    wchar_t cmd[MAX_PATH + 32];
    if (!on) RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE);
    else if (AutostartCommand(cmd))
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE, REG_SZ, cmd, (lstrlenW(cmd) + 1) * sizeof(wchar_t));
}

// If the exe was moved since autostart was enabled, point the entry at the new location.
// An entry that still leads to an existing file belongs to another copy and is left alone.
void RepairAutostart() {
    wchar_t cmd[MAX_PATH + 32];
    if (!AutostartValue(cmd, MAX_PATH + 32) || cmd[0] != L'"') return;
    wchar_t* end = wcschr(cmd + 1, L'"');
    if (!end) return;
    *end = 0;
    if (GetFileAttributesW(cmd + 1) == INVALID_FILE_ATTRIBUTES) SetAutostart(true);
}

bool ThemeIsLight(const wchar_t* value) {
    DWORD v = 1, size = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", value,
                 RRF_RT_REG_DWORD, nullptr, &v, &size);
    return v != 0;
}

bool PanelIsLight() { return g_cfg.theme == THEME_WINDOWS ? ThemeIsLight(L"AppsUseLightTheme") : g_cfg.theme == THEME_LIGHT; }

// ---------------------------------------------------------------- tray icon

NOTIFYICONDATAW TrayData() {
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_wnd;
    nid.uID = 1;
    return nid;
}

void UpdateTray(bool add = false) {
    NOTIFYICONDATAW nid = TrayData();
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    UINT dpi = taskbar ? GetDpiForWindow(taskbar) : GetDpiForSystem();
    HICON icon = MakeTrayIcon(g_rows, g_count, (IconStyle)g_cfg.icon, g_cfg.palette, ThemeIsLight(L"SystemUsesLightTheme"),
                              GetSystemMetricsForDpi(SM_CXSMICON, dpi));
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP | NIF_MESSAGE;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = icon;

    int used = 0;
    for (int i = 0; i < g_count; i++) {
        wchar_t line[80];
        const Headset& h = g_rows[i].headset;
        if (h.level > 0) wsprintfW(line, L"%s%s: %d%%", i ? L"\n" : L"", h.name, h.level);
        else wsprintfW(line, L"%s%s: %s", i ? L"\n" : L"", h.name, h.level == Headset::OFF ? L"off" : L"not readable");
        int n = lstrlenW(line);
        if (used + n >= (int)ARRAYSIZE(nid.szTip)) break;
        lstrcpyW(nid.szTip + used, line);
        used += n;
    }
    if (!g_count) lstrcpyW(nid.szTip, g_everRead ? L"No headset found" : L"Looking for the headset");

    if (add) {
        Shell_NotifyIconW(NIM_ADD, &nid);
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
    } else {
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
    if (g_trayIcon) DestroyIcon(g_trayIcon);
    g_trayIcon = icon;
}

// ---------------------------------------------------------------- panel

void ReadVolumes() {
    g_volume = GetVolume();
    for (int i = 0; i < g_count; i++) {
        Volume v = GetVolume(i + 1);
        g_rows[i].volume = v.percent;
        g_rows[i].muted = v.muted;
    }
}

void LoadAudio() {
    for (int f = 0; f < AUDIO_FLOW_COUNT; f++) g_audioCount[f] = ListAudioDevices((AudioFlow)f, g_audio[f], MAX_AUDIO_DEVICES);
    const wchar_t* products[MAX_HEADSETS];
    for (int i = 0; i < g_count; i++) products[i] = g_rows[i].headset.product;
    FollowVolumes(products, g_count);
    ReadVolumes();
}

const wchar_t* DefaultDeviceName(AudioFlow f) {
    for (int i = 0; i < g_audioCount[f]; i++)
        if (g_audio[f][i].isDefault) return g_audio[f][i].name;
    return L"";
}

bool OutputIsHeadset() { return wcsstr(DefaultDeviceName(AUDIO_OUTPUT), HEADSET_SOUND) != nullptr; }

void Paint() {
    if (!IsWindowVisible(g_wnd)) return;
    PanelState st = {};
    st.rows = g_rows;
    st.count = g_count;
    st.sweep = g_sweep;
    st.hover = g_hover;
    st.pinned = g_cfg.pinned;
    st.light = PanelIsLight();
    st.palette = g_cfg.palette;
    st.output = DefaultDeviceName(AUDIO_OUTPUT);
    st.input = DefaultDeviceName(AUDIO_INPUT);
    st.toHeadset = OutputIsHeadset();
    st.volume = g_dragging ? g_wantedVolume : g_volume.percent;
    st.muted = g_volume.muted && !g_dragging;
    st.test = TestNow();

    SoundTest test = st.test.running;
    if (test == TEST_RECORDING) wsprintfW(st.footer, L"Speak now\x2026 %d", RECORD_MS / 1000 - min((int)(st.test.progress * RECORD_MS), RECORD_MS - 1) / 1000);
    else if (GetTickCount64() < g_noteUntil) lstrcpyW(st.footer, g_note);
    else if (test == TEST_PLAYING) lstrcpyW(st.footer, L"This is how you sound");
    else if (test == TEST_LEFT) lstrcpyW(st.footer, L"Playing on the left");
    else if (test == TEST_RIGHT) lstrcpyW(st.footer, L"Playing on the right");
    else if (g_hover == BTN_REFRESH) lstrcpyW(st.footer, L"Check now");
    else if (g_hover == BTN_THEME) lstrcpyW(st.footer, st.light ? L"Switch to dark" : L"Switch to light");
    else if (g_hover == BTN_PIN) lstrcpyW(st.footer, g_cfg.pinned ? L"Stop keeping on top" : L"Keep on top, drag to move");
    else if (g_hover == BTN_MENU) lstrcpyW(st.footer, L"Settings");
    else if (g_hover == BTN_OUTPUT) lstrcpyW(st.footer, L"Choose where sound plays");
    else if (g_hover == BTN_MUTE) lstrcpyW(st.footer, g_volume.muted ? L"Unmute" : L"Mute");
    else if (g_hover == BTN_VOLUME) lstrcpyW(st.footer, L"Windows volume, drag or scroll");
    else if (g_hover == BTN_INPUT) lstrcpyW(st.footer, L"Choose the microphone");
    else if (g_hover == BTN_RECORD) lstrcpyW(st.footer, L"Record 3 seconds and hear yourself");
    else if (g_hover == BTN_PLAY) lstrcpyW(st.footer, st.test.bars ? L"Play it again. Closing the panel erases it" : L"Nothing recorded yet");
    else if (g_hover == BTN_LEFT) lstrcpyW(st.footer, st.toHeadset ? L"Test the left side of the headset" : L"Test the left speaker");
    else if (g_hover == BTN_RIGHT) lstrcpyW(st.footer, st.toHeadset ? L"Test the right side of the headset" : L"Test the right speaker");
    else if (g_demo) lstrcpyW(st.footer, L"Demo with a made-up level");
    else if (!g_everRead || g_reading) lstrcpyW(st.footer, L"Checking\x2026");
    else {
        wchar_t time[32] = L"";
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &g_readAt, nullptr, time, 32);
        int every = g_cfg.interval;
        if (every == 1) wsprintfW(st.footer, L"Updated %s \x00B7 checks every minute", time);
        else wsprintfW(st.footer, L"Updated %s \x00B7 checks every %d min", time, every);
    }
    PaintPanel(g_wnd, st, g_dpi);
}

UINT DpiOf(HMONITOR m) {
    UINT x = 96, y = 96;
    GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &x, &y);
    return x;
}

// Puts the panel where it belongs: at its own spot when pinned, otherwise next to the tray icon.
void Place() {
    RECT icon = {};
    NOTIFYICONIDENTIFIER id = { sizeof(id) };
    id.hWnd = g_wnd;
    id.uID = 1;
    bool placed = g_cfg.pinned && g_cfg.x != CW_USEDEFAULT && g_cfg.y != CW_USEDEFAULT;
    bool haveIcon = !placed && Shell_NotifyIconGetRect(&id, &icon) == S_OK;

    POINT anchor = { 0, 0 };
    if (placed) {
        SIZE half = PanelSize(g_count, g_dpi);
        anchor = { g_cfg.x + half.cx / 2, g_cfg.y + half.cy / 2 };
    } else if (haveIcon) {
        anchor = { (icon.left + icon.right) / 2, (icon.top + icon.bottom) / 2 };
    }
    HMONITOR mon = MonitorFromPoint(anchor, placed || haveIcon ? MONITOR_DEFAULTTONEAREST : MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    g_dpi = DpiOf(mon);
    SIZE size = PanelSize(g_count, g_dpi);
    RECT wa = mi.rcWork;

    int x, y;
    if (placed) {
        x = g_cfg.x;
        y = g_cfg.y;
    } else {
        x = haveIcon ? anchor.x - size.cx / 2 : wa.right;
        y = haveIcon && anchor.y < (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2 ? wa.top : wa.bottom;
    }
    // Keep it on screen. The shadow may hang over the edge; a small gap to the taskbar stays visible.
    int over = placed ? PanelShadow(g_dpi) : PanelShadow(g_dpi) - MulDiv(8, g_dpi, 96);
    x = max((int)wa.left - over, min(x, (int)wa.right + over - (int)size.cx));
    y = max((int)wa.top - over, min(y, (int)wa.bottom + over - (int)size.cy));
    SetWindowPos(g_wnd, HWND_TOPMOST, x, y, size.cx, size.cy, SWP_NOACTIVATE);
}

bool AnimationsOn() {
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on;
}

void ShowPanel(bool activate) {
    WatchAudio(g_wnd, WM_APP_AUDIO, WM_APP_VOLUME);
    LoadAudio();
    Place();
    g_hover = BTN_NONE;
    if (!IsWindowVisible(g_wnd) && AnimationsOn()) {
        g_sweep = 0;
        g_sweepStart = GetTickCount64();
        SetTimer(g_wnd, TIMER_ANIMATE, USER_TIMER_MINIMUM, nullptr);
    }
    ShowWindow(g_wnd, activate ? SW_SHOW : SW_SHOWNA);
    if (activate) SetForegroundWindow(g_wnd);
    Paint();
}

void HidePanel() {
    KillTimer(g_wnd, TIMER_ANIMATE);
    KillTimer(g_wnd, TIMER_TEST);
    DropRecording();  // nothing you say outlives the panel
    g_noteUntil = 0;
    g_sweep = 1;
    ShowWindow(g_wnd, SW_HIDE);
    g_hiddenAt = GetTickCount64();
}

void SetPinned(bool on) {
    g_cfg.pinned = on;
    if (on) {
        RECT r;
        GetWindowRect(g_wnd, &r);
        g_cfg.x = r.left;
        g_cfg.y = r.top;
        WriteInt(L"x", g_cfg.x);
        WriteInt(L"y", g_cfg.y);
    }
    WriteInt(L"pinned", on);
    Paint();
}

// ---------------------------------------------------------------- reading the headsets

struct Result {
    int     count;
    Headset headsets[MAX_HEADSETS];
};

DWORD WINAPI ReadThread(void*) {
    Result* r = (Result*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Result));
    if (r) r->count = ReadHeadsets(r->headsets, MAX_HEADSETS);
    if (!PostMessageW(g_wnd, WM_APP_RESULT, 0, (LPARAM)r) && r) HeapFree(GetProcessHeap(), 0, r);
    return 0;
}

void Refresh() {
    if (g_demo) return;
    if (g_reading) {
        g_readAgain = true;
        return;
    }
    HANDLE t = CreateThread(nullptr, 128 * 1024, ReadThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!t) return;
    CloseHandle(t);
    g_reading = true;
    Paint();
}

void SchedulePoll() { SetTimer(g_wnd, TIMER_POLL, g_cfg.interval * 60 * 1000, nullptr); }

void Apply(const Headset* fresh, int count) {
    Row rows[MAX_HEADSETS] = {};
    bool taken[MAX_HEADSETS] = {};
    int n = 0;

    // Known headsets keep their place in the list, new ones go to the end.
    for (int i = 0; i < g_count; i++)
        for (int j = 0; j < count; j++)
            if (!taken[j] && lstrcmpW(g_rows[i].headset.id, fresh[j].id) == 0) {
                taken[j] = true;
                rows[n] = g_rows[i];
                rows[n++].headset = fresh[j];
                break;
            }
    for (int j = 0; j < count; j++)
        if (!taken[j]) rows[n++].headset = fresh[j];

    // Number identical names: "Cloud Stinger 2", "Cloud Stinger 2 (2)".
    for (int i = 0; i < n; i++) {
        int same = 1;
        for (int j = 0; j < i; j++)
            if (wcsncmp(rows[j].headset.name, rows[i].headset.name, lstrlenW(rows[i].headset.name)) == 0) {
                wchar_t next = rows[j].headset.name[lstrlenW(rows[i].headset.name)];
                if (!next || (next == L' ' && rows[j].headset.name[lstrlenW(rows[i].headset.name) + 1] == L'(')) same++;
            }
        if (same > 1) wsprintfW(rows[i].headset.name + lstrlenW(rows[i].headset.name), L" (%d)", same);
    }

    bool resized = n != g_count;
    memcpy(g_rows, rows, sizeof(rows));
    g_count = n;
    g_everRead = true;
    GetLocalTime(&g_readAt);

    if (IsWindowVisible(g_wnd)) {
        if (resized) Place();
        LoadAudio();
    }
    UpdateTray();
    Paint();

    for (int i = 0; i < g_count; i++)
        if (g_rows[i].headset.level > 0) g_rows[i].lastLevel = g_rows[i].headset.level;
}

// Shows what a low battery looks like without having to wait for one.
void LoadDemo() {
    Headset h = { L"demo", L"Cloud Stinger 2", L"", 18 };
    Apply(&h, 1);
}

// ---------------------------------------------------------------- menu

void Run(UINT cmd);

void ApplyMenuTheme();

void SetTheme(int theme) {
    g_cfg.theme = theme;
    WriteInt(L"theme", theme);
    ApplyMenuTheme();
    Paint();
}

void PickAudio(UINT choice) {
    UINT flow = choice / 100, i = choice % 100;
    if (flow >= AUDIO_FLOW_COUNT || (int)i >= g_audioCount[flow]) return;
    if (!SetAudioDefault(g_audio[flow][i].id)) Run(CMD_SOUND_SETTINGS);  // Windows said no, so let it be changed there
    LoadAudio();
    Paint();
}

void Run(UINT cmd) {
    if (cmd == CMD_OPEN) { ShowPanel(true); Refresh(); }
    else if (cmd == CMD_REFRESH) Refresh();
    else if (cmd == CMD_PIN) {
        if (!g_cfg.pinned && !IsWindowVisible(g_wnd)) ShowPanel(true);
        SetPinned(!g_cfg.pinned);
    }
    else if (cmd == CMD_SOUND_SETTINGS) ShellExecuteW(nullptr, nullptr, L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
    else if (cmd == CMD_AUTOSTART) SetAutostart(!AutostartOn());
    else if (cmd == CMD_EXIT) DestroyWindow(g_wnd);
    else if (cmd >= CMD_AUDIO) PickAudio(cmd - CMD_AUDIO);
    else if (cmd >= CMD_THEME) SetTheme(cmd - CMD_THEME);
    else if (cmd >= CMD_LOW) {
        g_cfg.palette.lowAt = LOW_LEVELS[cmd - CMD_LOW];
        WriteInt(L"low", g_cfg.palette.lowAt);
        UpdateTray();
        Paint();
    }
    else if (cmd >= CMD_INTERVAL) {
        g_cfg.interval = INTERVALS[cmd - CMD_INTERVAL];
        WriteInt(L"interval", g_cfg.interval);
        if (!g_demo) SchedulePoll();
        Paint();
    }
    else if (cmd >= CMD_ICON) {
        g_cfg.icon = cmd - CMD_ICON;
        WriteInt(L"icon", g_cfg.icon);
        UpdateTray();
    }
}

// Windows draws menus light unless a program asks otherwise, and only asks by number: these two
// uxtheme functions have no names. Without them the menus simply stay light.
void ApplyMenuTheme() {
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    auto setMode = (int(WINAPI*)(int))(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    auto flush = (void(WINAPI*)())(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    if (setMode) setMode(1 + g_cfg.theme);  // 1 = follow the Windows app theme, 2 = dark, 3 = light
    if (flush) flush();
}

HMENU AudioMenu(AudioFlow flow) {
    HMENU menu = CreatePopupMenu();
    UINT base = CMD_AUDIO + flow * 100;
    int n = g_audioCount[flow];
    for (int i = 0; i < n; i++) {
        const AudioDevice& d = g_audio[flow][i];
        wchar_t text[200];
        int k = 0;
        for (const wchar_t* c = d.name; *c; c++) {
            if (*c == L'&') text[k++] = L'&';  // a single one would underline the next letter
            text[k++] = *c;
        }
        text[k] = 0;
        AppendMenuW(menu, MF_STRING, base + i, text);
        if (d.isDefault) CheckMenuRadioItem(menu, base, base + i, base + i, MF_BYCOMMAND);
    }
    if (!n) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, flow == AUDIO_OUTPUT ? L"No sound output" : L"No microphone");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CMD_SOUND_SETTINGS, L"Windows sound settings");
    return menu;
}

// Shows the menu, carries out the choice and frees the menu with its submenus.
void Track(HMENU menu, POINT at, const RECT* keepClear = nullptr) {
    TPMPARAMS tpm = { sizeof(tpm) };
    if (keepClear) tpm.rcExclude = *keepClear;
    g_menuOpen = true;
    SetForegroundWindow(g_wnd);  // without this the menu does not close when clicking elsewhere
    UINT cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_VERTICAL, at.x, at.y, g_wnd, keepClear ? &tpm : nullptr);
    PostMessageW(g_wnd, WM_NULL, 0, 0);
    g_menuOpen = false;
    DestroyMenu(menu);

    if (cmd) Run(cmd);
    // While the menu was up the panel did not close itself, so catch up.
    if (IsWindow(g_wnd) && !g_cfg.pinned && IsWindowVisible(g_wnd) && GetForegroundWindow() != g_wnd) HidePanel();
}

void ShowMenu(POINT at) {
    HMENU icons = CreatePopupMenu();
    AppendMenuW(icons, MF_STRING, CMD_ICON + ICON_NUMBER, L"Number");
    AppendMenuW(icons, MF_STRING, CMD_ICON + ICON_BAR, L"Bar");
    CheckMenuRadioItem(icons, CMD_ICON, CMD_ICON + ICON_STYLE_COUNT - 1, CMD_ICON + g_cfg.icon, MF_BYCOMMAND);

    HMENU themes = CreatePopupMenu();
    AppendMenuW(themes, MF_STRING, CMD_THEME + THEME_WINDOWS, L"Same as Windows");
    AppendMenuW(themes, MF_STRING, CMD_THEME + THEME_DARK, L"Dark");
    AppendMenuW(themes, MF_STRING, CMD_THEME + THEME_LIGHT, L"Light");
    CheckMenuRadioItem(themes, CMD_THEME, CMD_THEME + THEME_COUNT - 1, CMD_THEME + g_cfg.theme, MF_BYCOMMAND);

    wchar_t text[32];
    HMENU every = CreatePopupMenu();
    for (UINT i = 0; i < ARRAYSIZE(INTERVALS); i++) {
        wsprintfW(text, INTERVALS[i] == 1 ? L"%d minute" : L"%d minutes", INTERVALS[i]);
        AppendMenuW(every, MF_STRING, CMD_INTERVAL + i, text);
        if (INTERVALS[i] == g_cfg.interval) CheckMenuRadioItem(every, CMD_INTERVAL, CMD_INTERVAL + i, CMD_INTERVAL + i, MF_BYCOMMAND);
    }

    HMENU low = CreatePopupMenu();
    for (UINT i = 0; i < ARRAYSIZE(LOW_LEVELS); i++) {
        wsprintfW(text, L"At %d%% or less", LOW_LEVELS[i]);
        AppendMenuW(low, MF_STRING, CMD_LOW + i, text);
        if (LOW_LEVELS[i] == g_cfg.palette.lowAt) CheckMenuRadioItem(low, CMD_LOW, CMD_LOW + i, CMD_LOW + i, MF_BYCOMMAND);
    }

    LoadAudio();
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, CMD_OPEN, L"Open");
    AppendMenuW(menu, MF_STRING | (g_demo ? MF_GRAYED : 0), CMD_REFRESH, L"Check now");
    AppendMenuW(menu, MF_STRING | (g_cfg.pinned ? MF_CHECKED : 0), CMD_PIN, L"Keep on top");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)AudioMenu(AUDIO_OUTPUT), L"Sound output");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)AudioMenu(AUDIO_INPUT), L"Microphone");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)low, L"Turn red");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)icons, L"Tray icon");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)themes, L"Theme");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)every, L"Check every");
    AppendMenuW(menu, MF_STRING | (AutostartOn() ? MF_CHECKED : 0) | (g_demo ? MF_GRAYED : 0), CMD_AUTOSTART, L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CMD_EXIT, L"Exit");
    SetMenuDefaultItem(menu, CMD_OPEN, FALSE);
    Track(menu, at);
}

void ShowDevicePicker(Button b) {
    LoadAudio();
    RECT r = PanelButton(b, g_count, g_dpi);
    MapWindowPoints(g_wnd, nullptr, (POINT*)&r, 2);
    Track(AudioMenu(b == BTN_OUTPUT ? AUDIO_OUTPUT : AUDIO_INPUT), { r.left, r.bottom }, &r);
}

void Note(const wchar_t* text) {
    g_note = text;
    g_noteUntil = GetTickCount64() + 4000;
    SetTimer(g_wnd, TIMER_TEST, 40, nullptr);  // also takes the note away again
}

// Something is playing, but would anyone hear it?
void WarnIfUnheard() {
    if (OutputIsHeadset() && g_count == 1 && g_rows[0].headset.level == Headset::OFF) Note(L"Switch the headset on to hear it");
    else if (g_volume.muted || !g_volume.percent) Note(L"The Windows volume is muted");
}

void PlayBack() {
    if (PlayRecording()) WarnIfUnheard();
    else Note(L"Could not play the recording");
}

// A second click on what is running stops it.
void ClickTest(Button b) {
    SoundTest was = TestNow().running;
    g_noteUntil = 0;
    if (b == BTN_RECORD) {
        if (was == TEST_RECORDING) {
            StopTest();
            if (TestNow().bars) PlayBack();
        } else if (!StartRecording()) {
            Note(L"Could not open the microphone");
        }
    } else if (b == BTN_PLAY) {
        if (was == TEST_PLAYING) StopTest();
        else if (was != TEST_RECORDING && TestNow().bars) PlayBack();
    } else if (was == (b == BTN_LEFT ? TEST_LEFT : TEST_RIGHT)) {
        StopTest();
    } else if (!PlaySide(b == BTN_RIGHT)) {
        Note(L"Could not play the sound");
    } else {
        WarnIfUnheard();
    }
    if (TestNow().running) SetTimer(g_wnd, TIMER_TEST, 40, nullptr);
    Paint();
}

void Click(Button b) {
    if (b == BTN_REFRESH) Refresh();
    else if (b == BTN_THEME) {
        // Going back to the theme Windows has also means following Windows again.
        bool light = !PanelIsLight();
        SetTheme(light == ThemeIsLight(L"AppsUseLightTheme") ? THEME_WINDOWS : light ? THEME_LIGHT : THEME_DARK);
    }
    else if (b == BTN_PIN) SetPinned(!g_cfg.pinned);
    else if (b == BTN_MENU) {
        POINT pt;
        GetCursorPos(&pt);
        ShowMenu(pt);
    }
    else if (b == BTN_OUTPUT || b == BTN_INPUT) ShowDevicePicker(b);
    else if (b == BTN_MUTE) {
        SetMuted(!g_volume.muted);
        ReadVolumes();
        Paint();
    }
    else if (b >= BTN_RECORD) ClickTest(b);
}

void StepVolume(int by) {
    if (g_volume.percent < 0 || !by) return;
    SetVolume(g_volume.percent + by);
    ReadVolumes();
    Paint();
}

// For a USB headset every change is a command to its dongle. The slider moves with the mouse, but
// passes on at most twenty changes a second.
void DragVolume(int percent) {
    if (percent == g_wantedVolume) return;
    bool first = g_wantedVolume < 0;
    g_wantedVolume = percent;
    if (first) {
        SetVolume(g_appliedVolume = percent);
        SetTimer(g_wnd, TIMER_VOLUME, 50, nullptr);
    }
    Paint();
}

// ---------------------------------------------------------------- window

void OnTray(UINT event, int x, int y) {
    if (event == WM_CONTEXTMENU) ShowMenu({ x, y });
    else if (event == NIN_SELECT || event == NIN_KEYSELECT) {
        // Clicking the icon takes focus away from an open panel, which closes it before this arrives.
        // Reopening it right away would make it impossible to close with the icon.
        if (IsWindowVisible(g_wnd)) {
            if (g_cfg.pinned) SetForegroundWindow(g_wnd);
            else HidePanel();
        } else if (GetTickCount64() - g_hiddenAt > 250) {
            Run(CMD_OPEN);
        }
    }
}

LRESULT CALLBACK WndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_taskbarCreated && msg) {  // Explorer restarted and lost all icons
        UpdateTray(true);
        return 0;
    }
    switch (msg) {
    case WM_APP_TRAY:
        OnTray(LOWORD(lp), GET_X_LPARAM(wp), GET_Y_LPARAM(wp));
        return 0;
    case WM_APP_SHOW:
        Run(CMD_OPEN);
        return 0;
    case WM_APP_AUDIO:  // one change arrives as several messages
        SetTimer(w, TIMER_AUDIO, 100, nullptr);
        return 0;
    case WM_APP_VOLUME:
        ReadVolumes();
        Paint();
        return 0;
    case WM_APP_QUIT:
        DestroyWindow(w);
        return 0;
    case WM_APP_RESULT: {
        g_reading = false;
        if (Result* r = (Result*)lp) {
            Apply(r->headsets, r->count);
            HeapFree(GetProcessHeap(), 0, r);
        }
        SchedulePoll();
        if (g_readAgain) {
            g_readAgain = false;
            Refresh();
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_ANIMATE) {
            float t = min(1.0f, (GetTickCount64() - g_sweepStart) / 380.0f);
            g_sweep = 1 - (1 - t) * (1 - t) * (1 - t);
            if (t >= 1) KillTimer(w, TIMER_ANIMATE);
            Paint();
        } else if (wp == TIMER_AUDIO) {
            KillTimer(w, TIMER_AUDIO);
            if (IsWindowVisible(w)) { LoadAudio(); Paint(); }
        } else if (wp == TIMER_VOLUME) {
            if (g_appliedVolume != g_wantedVolume) SetVolume(g_appliedVolume = g_wantedVolume);
        } else if (wp == TIMER_TEST) {
            bool changes = TestNow().running || GetTickCount64() >= g_noteUntil;
            if (TickTest() == TEST_RECORDING) {
                if (!TestNow().bars) Note(L"Could not record anything");
                else if (TestNow().silent) Note(L"Heard nothing. Is the microphone muted?");
                else PlayBack();
            }
            if (!TestNow().running && GetTickCount64() >= g_noteUntil) KillTimer(w, TIMER_TEST);
            if (changes) Paint();
        } else {
            if (wp == TIMER_DEVICES) KillTimer(w, TIMER_DEVICES);
            Refresh();
        }
        return 0;
    case WM_DEVICECHANGE:
        // A dongle shows up as several devices at once; wait for the burst to end. After plugging in,
        // also give it time to start before asking it anything.
        if (!g_demo && wp == DBT_DEVICEARRIVAL) SetTimer(w, TIMER_DEVICES, 3000, nullptr);
        else if (!g_demo && wp == DBT_DEVICEREMOVECOMPLETE) SetTimer(w, TIMER_DEVICES, 1000, nullptr);
        return TRUE;
    case WM_POWERBROADCAST:
        if (!g_demo && wp == PBT_APMRESUMEAUTOMATIC) SetTimer(w, TIMER_DEVICES, 4000, nullptr);
        return TRUE;
    case WM_SETTINGCHANGE:
        if (lp && lstrcmpiW((const wchar_t*)lp, L"ImmersiveColorSet") == 0) {
            ApplyMenuTheme();
            UpdateTray();
            Paint();
        }
        return 0;
    case WM_DISPLAYCHANGE:
        if (IsWindowVisible(w)) { Place(); Paint(); }
        UpdateTray();
        return 0;
    case WM_DPICHANGED: {
        const RECT* r = (const RECT*)lp;
        g_dpi = HIWORD(wp);
        SetWindowPos(w, nullptr, r->left, r->top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        Paint();
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && !g_cfg.pinned && !g_menuOpen && IsWindowVisible(w)) HidePanel();
        return 0;

    case WM_NCHITTEST: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(w, &pt);
        return g_cfg.pinned && PanelHitTest(pt, g_count, g_dpi) == BTN_NONE ? HTCAPTION : HTCLIENT;  // drag anywhere
    }
    case WM_EXITSIZEMOVE:
        if (g_cfg.pinned) SetPinned(true);  // remembers the new position
        return 0;
    case WM_NCLBUTTONDBLCLK:
        return 0;
    case WM_LBUTTONDOWN:
        if (PanelHitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }, g_count, g_dpi) != BTN_VOLUME) return 0;
        if (g_volume.percent < 0) return 0;
        SetCapture(w);
        g_dragging = true;
        g_wantedVolume = -1;
        DragVolume(PanelVolumeAt(GET_X_LPARAM(lp), g_dpi));
        return 0;
    case WM_CAPTURECHANGED:
        if (g_dragging) {
            g_dragging = false;
            KillTimer(w, TIMER_VOLUME);
            if (g_appliedVolume != g_wantedVolume) SetVolume(g_wantedVolume);
            ReadVolumes();
            Paint();
        }
        return 0;
    case WM_MOUSEWHEEL: {
        static int turned;  // touchpads and fine wheels send fractions of a notch
        turned += GET_WHEEL_DELTA_WPARAM(wp);
        int steps = turned * 2 / WHEEL_DELTA;  // two percent per notch, like Windows
        turned -= steps * WHEEL_DELTA / 2;
        StepVolume(steps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (g_dragging) {
            DragVolume(PanelVolumeAt(GET_X_LPARAM(lp), g_dpi));
            return 0;
        }
        Button b = PanelHitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }, g_count, g_dpi);
        if (!g_tracking) {
            TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, w, 0 };
            g_tracking = TrackMouseEvent(&t);
        }
        if (b != g_hover) { g_hover = b; Paint(); }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_tracking = false;
        if (g_hover != BTN_NONE) { g_hover = BTN_NONE; Paint(); }
        return 0;
    case WM_LBUTTONUP:
        if (g_dragging) {
            ReleaseCapture();
            return 0;
        }
        Click(PanelHitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }, g_count, g_dpi));
        return 0;
    case WM_RBUTTONUP:
    case WM_NCRBUTTONUP: {
        POINT pt;
        GetCursorPos(&pt);
        ShowMenu(pt);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE && !g_cfg.pinned) HidePanel();
        else if (wp == VK_F5) Refresh();
        else if (wp == VK_UP || wp == VK_RIGHT) StepVolume(2);
        else if (wp == VK_DOWN || wp == VK_LEFT) StepVolume(-2);
        else if (wp == VK_APPS) {
            RECT r;
            GetWindowRect(w, &r);
            ShowMenu({ (r.left + r.right) / 2, (r.top + r.bottom) / 2 });
        }
        return 0;
    case WM_CLOSE:  // Alt+F4 puts the panel away; Exit in the menu quits
        if (g_cfg.pinned) SetPinned(false);
        HidePanel();
        return 0;
    case WM_ENDSESSION:
        if (wp) DestroyWindow(w);
        return 0;
    case WM_DESTROY: {
        DropRecording();
        NOTIFYICONDATAW nid = TrayData();
        Shell_NotifyIconW(NIM_DELETE, &nid);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(w, msg, wp, lp);
}

bool HasArg(const wchar_t* args, const wchar_t* name) { return args && wcsstr(args, name) != nullptr; }

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int) {
    g_demo = HasArg(args, L"--demo");
    bool hidden = HasArg(args, L"--hidden");
    bool quit = HasArg(args, L"--quit");  // used by the installer before it replaces or removes the exe
    const wchar_t* cls = g_demo ? L"CloudStinger2BatteryDemo" : L"CloudStinger2Battery";

    // Only one copy ever runs. Starting it again just opens the panel of the first one.
    wchar_t mutex[64];
    wsprintfW(mutex, L"Local\\%s", cls);
    CreateMutexW(nullptr, FALSE, mutex);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND first = FindWindowW(cls, nullptr);
        DWORD pid = 0;
        if (first) GetWindowThreadProcessId(first, &pid);
        if (first && quit) {
            HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
            PostMessageW(first, WM_APP_QUIT, 0, 0);
            if (process) {
                WaitForSingleObject(process, 5000);
                CloseHandle(process);
            }
        } else if (first && !hidden) {
            AllowSetForegroundWindow(pid);
            PostMessageW(first, WM_APP_SHOW, 0, 0);
        }
        return 0;
    }
    if (quit) return 0;

    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) || !DrawInit()) return 1;
    if (!g_demo) {
        SettingsPath();
        LoadSettings();
        RepairAutostart();
    }
    ApplyMenuTheme();

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = cls;
    RegisterClassExW(&wc);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls, APP_NAME, WS_POPUP, 0, 0, 10, 10,
                            nullptr, nullptr, inst, nullptr);
    if (!g_wnd) return 1;

    DEV_BROADCAST_DEVICEINTERFACE_W filter = {};
    filter.dbcc_size = sizeof(filter);
    filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    filter.dbcc_classguid = { 0x4D1E55B2, 0xF16F, 0x11CF, { 0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30 } };  // HID
    RegisterDeviceNotificationW(g_wnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);

    UpdateTray(true);
    if (g_demo) LoadDemo();
    else Refresh();
    if (!hidden || g_cfg.pinned) ShowPanel(!hidden);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);

    StopAudio();
    if (g_trayIcon) DestroyIcon(g_trayIcon);
    DrawShutdown();
    CoUninitialize();
    return 0;
}
