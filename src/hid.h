#pragma once
#include <windows.h>

constexpr int MAX_HEADSETS = 8;

// What the app needs to know about one physical headset (= one USB dongle).
struct Headset {
    wchar_t id[200];   // USB instance path, unique per dongle
    wchar_t name[48];  // "Cloud Stinger 2", numbered by the app if there are two
    wchar_t product[64];  // full name as the device reports it; its sound device carries the same one
    int     level;     // 1..100, or one of the values below

    static constexpr int OFF = 0;          // dongle present, headset switched off / out of range
    static constexpr int UNREADABLE = -1;  // dongle present, but Windows would not let us open it
};

// Finds every Cloud Stinger 2 Wireless dongle and asks for the battery level.
// Blocks for up to a second or two per headset, so call it from a worker thread.
int ReadHeadsets(Headset* out, int max);

#ifdef DEV_TOOLS
extern void (*g_hidLog)(const wchar_t* line);
#endif
