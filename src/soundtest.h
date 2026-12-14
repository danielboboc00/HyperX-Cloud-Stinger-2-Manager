#pragma once
#include <windows.h>

// The microphone test and the left/right test. A recording is kept in memory only, never on disk.
// All of these belong to the UI thread. While a test runs, call TickTest() every few milliseconds.

enum SoundTest { TEST_NONE, TEST_RECORDING, TEST_PLAYING, TEST_LEFT, TEST_RIGHT };

constexpr int RECORD_MS = 3000;
constexpr int WAVE_BARS = 20;  // the recording is drawn as this many bars

struct TestState {
    SoundTest running;
    float     progress;         // 0..1 of what is running
    int       bars;             // how many bars are filled; 0 = nothing recorded
    float     bar[WAVE_BARS];   // loudness of each, 0..1
    bool      silent;           // the recording has no sound in it
};
const TestState& TestNow();

// These use the default microphone and the default output.
bool StartRecording();
bool PlayRecording();
bool PlaySide(bool right);  // a short chime on one side

SoundTest TickTest();   // returns the test that has just ended by itself, if any
void StopTest();        // what was recorded so far stays
void DropRecording();   // stops, and wipes the recording
