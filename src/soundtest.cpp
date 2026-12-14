// The microphone test and the left/right test, on the classic Windows wave functions. Those play and
// record in the background by themselves, so there is no thread here; TickTest() just looks how far
// they are.

#include "soundtest.h"
#include <mmsystem.h>
#include <math.h>
#include <algorithm>

using std::max;
using std::min;

namespace {

constexpr int RATE = 48000;
constexpr int BAR_SAMPLES = RATE / 1000 * RECORD_MS / WAVE_BARS;
constexpr int GRACE_MS = 2000;  // a device that is pulled out never reports that it is done

TestState g_state;
ULONGLONG g_started;
int       g_lengthMs;

HWAVEIN  g_in;
WAVEHDR  g_inHdr[WAVE_BARS];
short*   g_recording;  // one channel
int      g_recorded;   // samples
int      g_peak;

HWAVEOUT g_out;
WAVEHDR  g_outHdr;
short*   g_chime;

WAVEFORMATEX Format(WORD channels) {
    WORD frame = (WORD)(channels * sizeof(short));
    return { WAVE_FORMAT_PCM, channels, RATE, (DWORD)RATE * frame, frame, 16, 0 };
}

bool Done(const WAVEHDR& h) { return (*(const volatile DWORD*)&h.dwFlags & WHDR_DONE) != 0; }

void Begin(SoundTest test, int lengthMs) {
    g_state.running = test;
    g_state.progress = 0;
    g_started = GetTickCount64();
    g_lengthMs = lengthMs;
}

// Takes over the pieces that have been recorded since the last look.
void Collect() {
    while (g_state.bars < WAVE_BARS && Done(g_inHdr[g_state.bars])) {
        const WAVEHDR& h = g_inHdr[g_state.bars];
        int samples = h.dwBytesRecorded / sizeof(short), peak = 0;
        if (!samples) break;
        for (int i = 0; i < samples; i++) peak = max(peak, abs(((const short*)h.lpData)[i]));
        g_state.bar[g_state.bars++] = sqrtf(min(1.0f, peak / 32767.0f));  // the root keeps soft speech visible
        g_recorded += samples;
        g_peak = max(g_peak, peak);
    }
}

void CloseInput() {
    if (!g_in) return;
    waveInReset(g_in);  // hands back the piece it was working on
    Collect();
    for (WAVEHDR& h : g_inHdr) waveInUnprepareHeader(g_in, &h, sizeof(h));
    waveInClose(g_in);
    g_in = nullptr;
    g_state.silent = g_peak < 100;  // -50 dB; a working microphone is never this quiet when spoken into
}

void CloseOutput() {
    if (g_out) {
        waveOutReset(g_out);
        waveOutUnprepareHeader(g_out, &g_outHdr, sizeof(g_outHdr));
        waveOutClose(g_out);
        g_out = nullptr;
    }
    if (g_chime) HeapFree(GetProcessHeap(), 0, g_chime);
    g_chime = nullptr;
}

// WAVE_MAPPER is the default output, the same one the slider controls.
bool Play(WORD channels, short* data, int frames) {
    WAVEFORMATEX f = Format(channels);
    if (waveOutOpen(&g_out, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        g_out = nullptr;
        CloseOutput();
        return false;
    }
    g_outHdr = {};
    g_outHdr.lpData = (LPSTR)data;
    g_outHdr.dwBufferLength = frames * f.nBlockAlign;
    if (waveOutPrepareHeader(g_out, &g_outHdr, sizeof(g_outHdr)) == MMSYSERR_NOERROR &&
        waveOutWrite(g_out, &g_outHdr, sizeof(g_outHdr)) == MMSYSERR_NOERROR) return true;
    CloseOutput();
    return false;
}

}  // namespace

const TestState& TestNow() { return g_state; }

bool StartRecording() {
    DropRecording();
    constexpr int BYTES = BAR_SAMPLES * sizeof(short);
    g_recording = (short*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, BYTES * WAVE_BARS);
    WAVEFORMATEX f = Format(1);
    if (!g_recording || waveInOpen(&g_in, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        g_in = nullptr;
        DropRecording();
        return false;
    }
    bool ok = true;
    for (int i = 0; i < WAVE_BARS; i++) {
        g_inHdr[i] = {};
        g_inHdr[i].lpData = (LPSTR)(g_recording + i * BAR_SAMPLES);
        g_inHdr[i].dwBufferLength = BYTES;
        ok = ok && waveInPrepareHeader(g_in, &g_inHdr[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR &&
             waveInAddBuffer(g_in, &g_inHdr[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR;
    }
    if (!ok || waveInStart(g_in) != MMSYSERR_NOERROR) {
        DropRecording();
        return false;
    }
    Begin(TEST_RECORDING, RECORD_MS);
    return true;
}

bool PlayRecording() {
    StopTest();
    if (!g_recorded || !Play(1, g_recording, g_recorded)) return false;
    Begin(TEST_PLAYING, g_recorded / (RATE / 1000));
    return true;
}

bool PlaySide(bool right) {
    StopTest();
    // Two soft notes. The silence before them gives a wireless headset time to wake up.
    constexpr int LEAD = RATE * 15 / 100, NOTE = RATE * 28 / 100, FRAMES = LEAD + 2 * NOTE;
    g_chime = (short*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, FRAMES * 2 * sizeof(short));
    if (!g_chime) return false;
    for (int i = 0; i < 2 * NOTE; i++) {
        float t = (float)(i % NOTE) / RATE, rest = (float)(NOTE - i % NOTE) / RATE;
        float fade = min(1.0f, t / 0.008f) * min(1.0f, rest / 0.02f) * expf(-7 * t);
        g_chime[(LEAD + i) * 2 + right] = (short)(9000 * fade * sinf(6.2831853f * (i < NOTE ? 587.33f : 880.0f) * t));
    }
    if (!Play(2, g_chime, FRAMES)) return false;
    Begin(right ? TEST_RIGHT : TEST_LEFT, FRAMES / (RATE / 1000));
    return true;
}

SoundTest TickTest() {
    SoundTest was = g_state.running;
    if (was == TEST_NONE) return TEST_NONE;
    int elapsed = (int)(GetTickCount64() - g_started);
    g_state.progress = min(1.0f, (float)elapsed / g_lengthMs);

    bool done;
    if (was == TEST_RECORDING) {
        Collect();
        done = g_state.bars == WAVE_BARS;
    } else {
        done = Done(g_outHdr);
    }
    if (!done && elapsed < g_lengthMs + GRACE_MS) return TEST_NONE;
    StopTest();
    return was;
}

void StopTest() {
    CloseInput();
    CloseOutput();
    g_state.running = TEST_NONE;
    g_state.progress = 0;
}

void DropRecording() {
    StopTest();
    if (g_recording) {
        SecureZeroMemory(g_recording, BAR_SAMPLES * WAVE_BARS * sizeof(short));
        HeapFree(GetProcessHeap(), 0, g_recording);
    }
    g_recording = nullptr;
    g_recorded = g_peak = 0;
    g_state = {};
}
