#include "draw.h"
#include <objidl.h>
#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>

using namespace Gdiplus;

namespace {

ULONG_PTR g_gdiplus;

// Panel layout, in 96-dpi units.
constexpr float SHADOW = 14, WIDTH = 316, PAD = 12;
constexpr float HEADER = 44, ROW = 76, GAP = 8, EMPTY = 96, SOUND = 36, FOOTER = 34;
constexpr float BTN = 28;
constexpr int HEADER_BUTTONS = BTN_MUTE;  // the ones before it sit in the header
constexpr int SOUND_ROWS = 4;  // output, volume, microphone, tests
constexpr float SLIDER_LEFT = SHADOW + PAD + 53, SLIDER_RIGHT = SHADOW + WIDTH - PAD - 60;

struct Theme {
    Color card, border, row, text, muted, faint, track, hover;
};
const Theme DARK  = { Color(255, 28, 29, 33), Color(255, 52, 54, 61), Color(255, 38, 40, 45), Color(255, 242, 243, 245),
                      Color(255, 166, 170, 179), Color(255, 112, 116, 126), Color(255, 62, 65, 73), Color(255, 54, 57, 64) };
const Theme LIGHT = { Color(255, 249, 249, 251), Color(255, 214, 216, 222), Color(255, 238, 239, 243), Color(255, 26, 27, 31),
                      Color(255, 90, 94, 104), Color(255, 138, 142, 152), Color(255, 211, 214, 221), Color(255, 225, 227, 233) };

Color LevelColor(int level, const Palette& p) {
    COLORREF c = level <= p.lowAt ? p.low : level < 50 ? p.medium : p.high;
    return Color(255, GetRValue(c), GetGValue(c), GetBValue(c));
}

Color Mix(Color a, Color b, float share) {
    auto m = [&](BYTE x, BYTE y) { return (BYTE)(x + (y - x) * share + 0.5f); };
    return Color(255, m(a.GetR(), b.GetR()), m(a.GetG(), b.GetG()), m(a.GetB(), b.GetB()));
}

// Black or white, whichever reads better on the given background.
Color InkOn(Color c) {
    float luma = 0.299f * c.GetR() + 0.587f * c.GetG() + 0.114f * c.GetB();
    return luma > 125 ? Color(255, 16, 17, 20) : Color(255, 255, 255, 255);
}

void RoundRect(GraphicsPath& path, RectF r, float radius) {
    float d = min(radius * 2, min(r.Width, r.Height));
    path.Reset();
    path.AddArc(r.X, r.Y, d, d, 180, 90);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    path.CloseFigure();
}

void FillRound(Graphics& g, RectF r, float radius, Color c) {
    GraphicsPath path;
    RoundRect(path, r, radius);
    SolidBrush b(c);
    g.FillPath(&b, &path);
}

// Headset silhouette: headband, two ear cups, microphone boom. Drawn on a 24x24 grid.
void DrawHeadset(Graphics& g, RectF box, Color c, bool mic) {
    float u = box.Width / 24;
    auto at = [&](float x, float y, float w, float h) { return RectF(box.X + x * u, box.Y + y * u, w * u, h * u); };
    Pen band(c, 2.3f * u);
    band.SetStartCap(LineCapRound);
    band.SetEndCap(LineCapRound);
    g.DrawArc(&band, at(4, 3.2f, 16, 18), 180, 180);
    FillRound(g, at(2, 11.6f, 5.4f, 8.4f), 2.2f * u, c);
    FillRound(g, at(16.6f, 11.6f, 5.4f, 8.4f), 2.2f * u, c);
    if (mic) {
        Pen boom(c, 1.6f * u);
        boom.SetStartCap(LineCapRound);
        boom.SetEndCap(LineCapRound);
        g.DrawBezier(&boom, box.X + 4.8f * u, box.Y + 19.5f * u, box.X + 5.2f * u, box.Y + 22.2f * u,
                     box.X + 7.5f * u, box.Y + 22.4f * u, box.X + 11.5f * u, box.Y + 22.4f * u);
    }
}

struct Painter {
    Graphics& g;
    float     s;  // pixels per 96-dpi unit

    void Text(const wchar_t* str, const wchar_t* face, float size, Color c, RectF r, StringAlignment h,
              StringAlignment v = StringAlignmentCenter) {
        Font font(face, size * s, FontStyleRegular, UnitPixel);
        StringFormat f(StringFormat::GenericTypographic());
        f.SetAlignment(h);
        f.SetLineAlignment(v);
        f.SetTrimming(StringTrimmingEllipsisCharacter);
        f.SetFormatFlags(StringFormatFlagsNoWrap);
        SolidBrush b(c);
        g.DrawString(str, -1, &font, r, &f, &b);
    }
    float Width(const wchar_t* str, const wchar_t* face, float size) {
        Font font(face, size * s, FontStyleRegular, UnitPixel);
        RectF out;
        g.MeasureString(str, -1, &font, PointF(0, 0), StringFormat::GenericTypographic(), &out);
        return out.Width;
    }
};

const wchar_t* const BODY = L"Segoe UI";
const wchar_t* const STRONG = L"Segoe UI Semibold";
const wchar_t* const SYMBOLS = L"Segoe MDL2 Assets";

float BodyHeight(int count) { return count ? count * ROW + (count - 1) * GAP : EMPTY; }

RectF ButtonRect(int i, int count, float s) {
    if (i >= BTN_RECORD) {
        const struct { float x, width; } at[] = { { 10, 76 }, { 92, 92 }, { 194, 28 }, { 254, 28 } };
        float y = SHADOW + HEADER + BodyHeight(count) + GAP + SOUND * (SOUND_ROWS - 1);
        return RectF((SHADOW + PAD + at[i - BTN_RECORD].x) * s, (y + 2) * s, at[i - BTN_RECORD].width * s, (SOUND - 10) * s);
    }
    if (i >= HEADER_BUTTONS) {
        int row = i == BTN_MUTE ? BTN_VOLUME - BTN_OUTPUT : i - BTN_OUTPUT;
        float y = SHADOW + HEADER + BodyHeight(count) + GAP + SOUND * row;
        if (i == BTN_MUTE) return RectF((SHADOW + PAD + 10) * s, (y + 4) * s, 28 * s, (SOUND - 8) * s);
        return RectF((SHADOW + PAD) * s, y * s, (WIDTH - 2 * PAD) * s, SOUND * s);
    }
    float x = SHADOW + WIDTH - PAD - BTN * (HEADER_BUTTONS - i);
    return RectF(x * s, (SHADOW + (HEADER - BTN) / 2 + 1) * s, BTN * s, BTN * s);
}

void PaintRow(Painter& p, const PanelState& st, const Theme& t, const Row& row, RectF r) {
    Graphics& g = p.g;
    float s = p.s;
    int level = row.headset.level;
    bool on = level > 0, low = on && level <= st.palette.lowAt;
    Color accent = on ? LevelColor(level, st.palette) : t.faint;

    // A low headset gets a red card, so it cannot be missed.
    FillRound(g, r, 10 * s, low ? Mix(t.row, accent, 0.65f) : t.row);
    if (low) {
        RectF inside = r;
        inside.Inflate(-1.5f * s, -1.5f * s);
        FillRound(g, inside, 8.5f * s, Mix(t.row, accent, st.light ? 0.16f : 0.2f));
    }

    // Gauge with the headset inside it.
    float d = 50 * s, stroke = 5 * s;
    RectF ring(r.X + 13 * s + stroke / 2, r.Y + (r.Height - d) / 2 + stroke / 2, d - stroke, d - stroke);
    Pen track(t.track, stroke);
    g.DrawEllipse(&track, ring);
    if (on) {
        Pen arc(accent, stroke);
        arc.SetStartCap(LineCapRound);
        arc.SetEndCap(LineCapRound);
        g.DrawArc(&arc, ring, -90, max(0.5f, 3.6f * level * st.sweep));
    }
    float glyph = 23 * s;
    DrawHeadset(g, RectF(ring.X + (ring.Width - glyph) / 2, ring.Y + (ring.Height - glyph) / 2, glyph, glyph),
                on ? t.text : t.faint, true);

    // Level on the right.
    float right = r.GetRight() - 16 * s, numW;
    wchar_t num[8];
    if (on) {
        wsprintfW(num, L"%d", level);
        float pct = p.Width(L"%", BODY, 14), dig = p.Width(num, STRONG, 29);
        p.Text(L"%", BODY, 14, t.muted, RectF(right - pct - s, r.Y + 5 * s, pct + 4 * s, r.Height), StringAlignmentNear);
        p.Text(num, STRONG, 29, t.text, RectF(right - pct - dig - 5 * s, r.Y - s, dig + 4 * s, r.Height), StringAlignmentNear);
        numW = pct + dig + 5 * s;
    } else {
        const wchar_t* word = level == Headset::OFF ? L"Off" : L"N/A";
        numW = p.Width(word, STRONG, 16);
        p.Text(word, STRONG, 16, t.faint, RectF(right - numW - s, r.Y, numW + 4 * s, r.Height), StringAlignmentNear);
    }

    // Name and status in between.
    float left = r.X + 76 * s;
    float width = right - numW - 8 * s - left;
    wchar_t status[64];
    if (low) lstrcpyW(status, L"Low, charge soon");
    else if (on && row.muted) lstrcpyW(status, L"Muted");
    else if (on && row.volume >= 0) wsprintfW(status, L"Volume %d%%", row.volume);
    else if (on) lstrcpyW(status, L"Connected");
    else if (level == Headset::UNREADABLE) lstrcpyW(status, L"Can't open the dongle");
    else if (row.lastLevel) wsprintfW(status, L"Was at %d%%", row.lastLevel);
    else lstrcpyW(status, L"Switched off");
    p.Text(row.headset.name, STRONG, 14.5f, on ? t.text : t.muted, RectF(left, r.Y + 17 * s, width, 21 * s), StringAlignmentNear);
    p.Text(status, low ? STRONG : BODY, 12, !low ? t.muted : st.light ? Color(255, 184, 38, 38) : Mix(accent, Color(255, 255, 255, 255), 0.45f), RectF(left, r.Y + 38 * s, width, 18 * s), StringAlignmentNear);
}

void PaintVolume(Painter& p, const PanelState& st, const Theme& t) {
    float s = p.s;
    RectF r = ButtonRect(BTN_VOLUME, st.count, s), mute = ButtonRect(BTN_MUTE, st.count, s);
    bool silent = st.muted || st.volume <= 0, hot = st.hover == BTN_VOLUME;

    if (st.hover == BTN_MUTE) FillRound(p.g, mute, 6 * s, t.hover);
    const wchar_t* icon = st.muted || st.volume < 0 ? L"\xE74F" : st.volume == 0 ? L"\xE992" : st.volume < 34 ? L"\xE993" : st.volume < 67 ? L"\xE994" : L"\xE995";
    p.Text(icon, SYMBOLS, 14, st.hover == BTN_MUTE ? t.text : t.muted, RectF(mute.X, mute.Y + s, mute.Width, mute.Height), StringAlignmentCenter);

    float left = SLIDER_LEFT * s, width = (SLIDER_RIGHT - SLIDER_LEFT) * s, middle = r.Y + r.Height / 2, thick = 4 * s;
    FillRound(p.g, RectF(left, middle - thick / 2, width, thick), thick / 2, t.track);
    if (st.volume >= 0) {
        float at = width * st.volume / 100, d = (hot ? 16 : 13) * s;
        Color c = silent ? t.faint : t.text;
        if (at > thick) FillRound(p.g, RectF(left, middle - thick / 2, at, thick), thick / 2, c);
        FillRound(p.g, RectF(left + at - d / 2, middle - d / 2, d, d), d / 2, c);
    }
    wchar_t text[8] = L"\x2013";
    if (st.volume >= 0) wsprintfW(text, L"%d%%", st.volume);
    p.Text(text, BODY, 12, silent ? t.faint : t.text, RectF(r.GetRight() - 54 * s, r.Y, 42 * s, r.Height), StringAlignmentFar);
}

// Record and play on the left, the two sides of the output on the right.
void PaintTests(Painter& p, const PanelState& st, const Theme& t) {
    Graphics& g = p.g;
    float s = p.s;
    const Color red(255, 236, 84, 84), green(255, 61, 204, 127);
    const TestState& test = st.test;
    auto pill = [&](Button b, bool active) {
        RectF r = ButtonRect(b, st.count, s);
        FillRound(g, r, 7 * s, active || st.hover == b ? t.track : t.hover);
        return r;
    };

    bool recording = test.running == TEST_RECORDING;
    RectF r = pill(BTN_RECORD, recording);
    float dot = 9 * s;
    FillRound(g, RectF(r.X + 11 * s, r.Y + (r.Height - dot) / 2, dot, dot), recording ? 2 * s : dot / 2, red);
    p.Text(recording ? L"Stop" : L"Record", BODY, 12, t.text, RectF(r.X + 26 * s, r.Y, r.Width - 28 * s, r.Height), StringAlignmentNear);

    // The recording itself: it grows while recording and fills with color while playing.
    bool playing = test.running == TEST_PLAYING, ready = test.bars && !recording;
    r = pill(BTN_PLAY, playing);
    p.Text(playing ? L"\xE71A" : L"\xE768", SYMBOLS, 10, ready ? t.text : t.faint, RectF(r.X + 8 * s, r.Y + s, 14 * s, r.Height), StringAlignmentCenter);
    for (int i = 0; i < WAVE_BARS; i++) {
        bool filled = i < test.bars;
        float h = max(2.0f, filled ? test.bar[i] * (r.Height / s - 8) : 0) * s;
        Color c = !filled ? t.faint : recording ? red : playing && i < test.progress * test.bars ? green : t.muted;
        FillRound(g, RectF(r.X + (27 + i * 3) * s, r.Y + (r.Height - h) / 2, 2 * s, h), s, c);
    }

    for (Button b : { BTN_LEFT, BTN_RIGHT }) {
        bool active = test.running == (b == BTN_LEFT ? TEST_LEFT : TEST_RIGHT);
        r = pill(b, active);
        if (active) FillRound(g, r, 7 * s, green);
        p.Text(b == BTN_LEFT ? L"L" : L"R", STRONG, 12, active ? InkOn(green) : t.text, r, StringAlignmentCenter);
    }
    float glyph = 20 * s, middle = (r.X + ButtonRect(BTN_LEFT, st.count, s).GetRight()) / 2;
    RectF between(middle - glyph / 2, r.Y + (r.Height - glyph) / 2, glyph, glyph);
    if (st.toHeadset) DrawHeadset(g, between, t.muted, false);
    else p.Text(L"\xE7F5", SYMBOLS, 16, t.muted, RectF(between.X - 2 * s, between.Y + s, glyph + 4 * s, glyph), StringAlignmentCenter);
}

void PaintAll(Graphics& g, const PanelState& st, float s, SIZE px) {
    const Theme& t = st.light ? LIGHT : DARK;
    Painter p = { g, s };
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));

    RectF card(SHADOW * s, SHADOW * s, px.cx - 2 * SHADOW * s, px.cy - 2 * SHADOW * s);
    for (int i = (int)SHADOW - 2; i > 0; i -= 2) {
        RectF r(card.X - i * s, card.Y - (i - 3) * s, card.Width + 2 * i * s, card.Height + 2 * i * s - s);
        FillRound(g, r, (12 + i) * s, Color(st.light ? 7 : 14, 0, 0, 0));
    }
    FillRound(g, card, 12 * s, t.border);
    RectF inner = card;
    inner.Inflate(-s, -s);
    FillRound(g, inner, 11 * s, t.card);

    // Header
    p.Text(L"Cloud Stinger 2 Battery", STRONG, 13, t.muted, RectF(card.X + (PAD + 4) * s, card.Y + s, 170 * s, HEADER * s), StringAlignmentNear);
    const wchar_t* const glyphs[HEADER_BUTTONS] = { L"\xE72C", st.light ? L"\xE708" : L"\xE706", st.pinned ? L"\xE77A" : L"\xE718", L"\xE713" };
    for (int i = 0; i < HEADER_BUTTONS; i++) {
        RectF r = ButtonRect(i, st.count, s);
        if (st.hover == i) FillRound(g, r, 6 * s, t.hover);
        Color c = st.hover == i || (i == BTN_PIN && st.pinned) ? t.text : t.muted;
        p.Text(glyphs[i], SYMBOLS, 14, c, RectF(r.X, r.Y + s, r.Width, r.Height), StringAlignmentCenter);
    }

    // Headsets
    RectF body(card.X + PAD * s, card.Y + HEADER * s, card.Width - 2 * PAD * s, BodyHeight(st.count) * s);
    for (int i = 0; i < st.count; i++)
        PaintRow(p, st, t, st.rows[i], RectF(body.X, body.Y + i * (ROW + GAP) * s, body.Width, ROW * s));
    if (!st.count) {
        FillRound(g, body, 10 * s, t.row);
        DrawHeadset(g, RectF(body.X + (body.Width - 26 * s) / 2, body.Y + 13 * s, 26 * s, 26 * s), t.faint, true);
        p.Text(L"No headset found", STRONG, 14, t.text, RectF(body.X, body.Y + 44 * s, body.Width, 20 * s), StringAlignmentCenter);
        p.Text(L"Plug in its USB dongle and it appears here", BODY, 12, t.muted, RectF(body.X, body.Y + 64 * s, body.Width, 18 * s), StringAlignmentCenter);
    }

    // Sound: output, its volume, microphone, tests
    RectF sound = ButtonRect(BTN_OUTPUT, st.count, s);
    sound.Height *= SOUND_ROWS;
    FillRound(g, sound, 10 * s, t.row);
    for (Button b : { BTN_OUTPUT, BTN_INPUT }) {
        RectF r = ButtonRect(b, st.count, s);
        bool out = b == BTN_OUTPUT, hot = st.hover == b;
        const wchar_t* name = out ? st.output : st.input;
        if (hot) FillRound(g, r, 10 * s, t.hover);
        p.Text(out ? L"\xE7F5" : L"\xE720", SYMBOLS, 14, hot ? t.text : t.muted, RectF(r.X + 10 * s, r.Y + s, 28 * s, r.Height), StringAlignmentCenter);
        p.Text(name && *name ? name : out ? L"No sound output" : L"No microphone", BODY, 12, t.text,
               RectF(r.X + 46 * s, r.Y, r.Width - 78 * s, r.Height), StringAlignmentNear);
        p.Text(L"\xE70D", SYMBOLS, 9, hot ? t.text : t.muted, RectF(r.GetRight() - 32 * s, r.Y + s, 24 * s, r.Height), StringAlignmentCenter);
    }
    PaintVolume(p, st, t);
    PaintTests(p, st, t);

    p.Text(st.footer, BODY, 11.5f, t.muted, RectF(card.X + (PAD + 4) * s, sound.GetBottom(), card.Width - 2 * (PAD + 4) * s, FOOTER * s), StringAlignmentNear);
}

// Draws text as a shape stretched to fill the box, so "7", "42" and "100" all use the icon fully.
void FitText(Graphics& g, const wchar_t* str, RectF box, Color c) {
    GraphicsPath path;
    FontFamily family(L"Segoe UI");
    path.AddString(str, -1, &family, FontStyleBold, 100, PointF(0, 0), StringFormat::GenericTypographic());
    RectF b;
    path.GetBounds(&b);
    if (b.Width <= 0 || b.Height <= 0) return;
    float sy = box.Height / b.Height;
    float sx = min(sy * 1.1f, box.Width / b.Width);
    sy = min(sy, sx * 1.5f);
    Matrix m;
    m.Translate(box.X + (box.Width - b.Width * sx) / 2, box.Y + (box.Height - b.Height * sy) / 2);
    m.Scale(sx, sy);
    m.Translate(-b.X, -b.Y);
    path.Transform(&m);
    SolidBrush brush(c);
    g.FillPath(&brush, &path);
}

void PaintTray(Graphics& g, const Row* rows, int count, IconStyle style, const Palette& p, bool lightTaskbar, int size) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.Clear(Color(0, 0, 0, 0));
    float n = (float)size;

    int active = 0, only = 0;
    for (int i = 0; i < count; i++)
        if (rows[i].headset.level > 0) { active++; only = rows[i].headset.level; }

    if (!active) {
        BYTE v = lightTaskbar ? 60 : 235;
        DrawHeadset(g, RectF(0, -n * 0.02f, n, n), Color(170, v, v, v), false);
        return;
    }

    if (style == ICON_NUMBER && active == 1) {
        Color c = LevelColor(only, p);
        wchar_t num[8];
        wsprintfW(num, L"%d", only);
        FillRound(g, RectF(0, 0, n, n), n * 0.22f, c);
        FitText(g, num, RectF(n * 0.09f, n * 0.2f, n * 0.82f, n * 0.6f), InkOn(c));
        return;
    }

    // A bar, or one for each headset when two are on, since two numbers would not fit.
    // On whole pixels, so the edges stay crisp at 16x16.
    int bars = min(active, 4);
    int gap = max(1, size / 16) * (bars <= 3 ? 2 : 1);
    int w = min((size - gap * (bars - 1)) / bars, size / 2);
    int x = (size - (w * bars + gap * (bars - 1))) / 2;
    for (int i = 0; i < count && bars; i++) {
        int level = rows[i].headset.level;
        if (level <= 0) continue;
        BYTE v = lightTaskbar ? 0 : 255;
        GraphicsPath shape;
        RoundRect(shape, RectF((float)x, 0, (float)w, n), max(1.0f, n / 12));
        SolidBrush track(Color(lightTaskbar ? 60 : 70, v, v, v));
        g.FillPath(&track, &shape);
        int h = max(size / 8, (size * level + 50) / 100);
        g.SetClip(RectF((float)x, (float)(size - h), (float)w, (float)h));
        SolidBrush fill(LevelColor(level, p));
        g.FillPath(&fill, &shape);
        g.ResetClip();
        x += w + gap;
        bars--;
    }
}

}  // namespace

bool DrawInit() {
    GdiplusStartupInput in;
    return GdiplusStartup(&g_gdiplus, &in, nullptr) == Ok;
}

void DrawShutdown() { GdiplusShutdown(g_gdiplus); }

SIZE PanelSize(int count, UINT dpi) {
    float s = dpi / 96.0f;
    return { (LONG)((WIDTH + 2 * SHADOW) * s + 0.5f), (LONG)((HEADER + BodyHeight(count) + GAP + SOUND_ROWS * SOUND + FOOTER + 2 * SHADOW) * s + 0.5f) };
}

int PanelShadow(UINT dpi) { return MulDiv((int)SHADOW, dpi, 96); }

RECT PanelButton(Button b, int count, UINT dpi) {
    RectF r = ButtonRect(b, count, dpi / 96.0f);
    return { (LONG)r.X, (LONG)r.Y, (LONG)r.GetRight(), (LONG)r.GetBottom() };
}

Button PanelHitTest(POINT pt, int count, UINT dpi) {
    for (int i = 0; i < BTN_COUNT; i++)
        if (ButtonRect(i, count, dpi / 96.0f).Contains((REAL)pt.x, (REAL)pt.y)) return (Button)i;
    return BTN_NONE;
}

int PanelVolumeAt(int x, UINT dpi) {
    float at = (x * 96.0f / dpi - SLIDER_LEFT) / (SLIDER_RIGHT - SLIDER_LEFT);
    return (int)(min(1.0f, max(0.0f, at)) * 100 + 0.5f);
}

void PaintPanel(HWND hwnd, const PanelState& st, UINT dpi) {
    SIZE px = PanelSize(st.count, dpi);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = px.cx;
    bi.bmiHeader.biHeight = -px.cy;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib) return;
    {
        Bitmap bmp(px.cx, px.cy, px.cx * 4, PixelFormat32bppPARGB, (BYTE*)bits);
        Graphics g(&bmp);
        PaintAll(g, st, dpi / 96.0f, px);
    }
    HDC dc = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(dc, dib);
    POINT zero = {};
    BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(hwnd, nullptr, nullptr, &px, dc, &zero, 0, &blend, ULW_ALPHA);
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(dib);
}

HICON MakeTrayIcon(const Row* rows, int count, IconStyle style, const Palette& p, bool lightTaskbar, int size) {
    Bitmap bmp(size, size, PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        PaintTray(g, rows, count, style, p, lightTaskbar, size);
    }
    HICON icon = nullptr;
    bmp.GetHICON(&icon);
    return icon;
}

#ifdef DEV_TOOLS
namespace {
bool SavePng(Bitmap& bmp, const wchar_t* file) {
    const CLSID png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    return bmp.Save(file, &png, nullptr) == Ok;
}
}  // namespace

bool SavePanelPng(const PanelState& s, UINT dpi, const wchar_t* file) {
    SIZE px = PanelSize(s.count, dpi);
    Bitmap bmp(px.cx, px.cy, PixelFormat32bppPARGB);
    { Graphics g(&bmp); PaintAll(g, s, dpi / 96.0f, px); }
    return SavePng(bmp, file);
}

bool SaveTrayPng(const Row* rows, int count, IconStyle style, const Palette& p, bool lightTaskbar, int size, const wchar_t* file) {
    Bitmap bmp(size, size, PixelFormat32bppARGB);
    { Graphics g(&bmp); PaintTray(g, rows, count, style, p, lightTaskbar, size); }
    return SavePng(bmp, file);
}

// Source artwork for app.ico: the same gauge the panel shows.
bool SaveAppIconPng(int size, const wchar_t* file) {
    Bitmap bmp(size, size, PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        float n = (float)size;
        FillRound(g, RectF(0, 0, n, n), n * 0.22f, Color(255, 28, 29, 33));
        bool ring = size >= 32;
        if (ring) {
            float w = n * 0.085f;
            RectF r(n * 0.1f + w / 2, n * 0.1f + w / 2, n * 0.8f - w, n * 0.8f - w);
            Pen track(Color(255, 62, 65, 73), w), arc(Color(255, 61, 204, 127), w);
            arc.SetStartCap(LineCapRound);
            arc.SetEndCap(LineCapRound);
            g.DrawEllipse(&track, r);
            g.DrawArc(&arc, r, -90, 270);
        }
        float k = ring ? 0.4f : 0.76f;
        DrawHeadset(g, RectF(n * (1 - k) / 2, n * (1 - k) / 2, n * k, n * k), ring ? Color(255, 242, 243, 245) : Color(255, 61, 204, 127), ring);
    }
    return SavePng(bmp, file);
}
#endif
