#pragma once
#include <windows.h>
#include "hid.h"
#include "soundtest.h"

enum Button { BTN_NONE = -1, BTN_REFRESH, BTN_THEME, BTN_PIN, BTN_MENU, BTN_MUTE, BTN_OUTPUT, BTN_VOLUME, BTN_INPUT,
              BTN_RECORD, BTN_PLAY, BTN_LEFT, BTN_RIGHT, BTN_COUNT };
enum IconStyle { ICON_NUMBER, ICON_BAR, ICON_STYLE_COUNT };

struct Palette {
    COLORREF high, medium, low;
    int      lowAt;  // percent; at or below this the low color is used
};

struct Row {
    Headset headset;
    int     lastLevel;  // last real reading, 0 = none yet
    int     volume;     // of the headset itself in percent, -1 = unknown
    bool    muted;
};

struct PanelState {
    const Row* rows;
    int        count;
    float      sweep;        // 0..1, opening animation of the gauges
    Button     hover;
    bool       pinned;
    bool       light;        // theme
    Palette    palette;
    const wchar_t* output;   // current sound devices, empty = none
    const wchar_t* input;
    bool       toHeadset;    // the output is the headset
    int        volume;       // percent, -1 = no output
    bool       muted;
    TestState  test;
    wchar_t    footer[96];
};

bool DrawInit();
void DrawShutdown();

SIZE PanelSize(int count, UINT dpi);             // window size, shadow included
int  PanelShadow(UINT dpi);                      // width of the transparent border around the card
RECT PanelButton(Button b, int count, UINT dpi);  // in window coordinates
Button PanelHitTest(POINT pt, int count, UINT dpi);
int PanelVolumeAt(int x, UINT dpi);               // the percentage the slider has at this spot
void PaintPanel(HWND hwnd, const PanelState& s, UINT dpi);

// The caller owns the returned icon. lightTaskbar picks the neutral color that stays visible.
HICON MakeTrayIcon(const Row* rows, int count, IconStyle style, const Palette& p, bool lightTaskbar, int size);

#ifdef DEV_TOOLS
bool SavePanelPng(const PanelState& s, UINT dpi, const wchar_t* file);
bool SaveTrayPng(const Row* rows, int count, IconStyle style, const Palette& p, bool lightTaskbar, int size, const wchar_t* file);
bool SaveAppIconPng(int size, const wchar_t* file);
#endif
