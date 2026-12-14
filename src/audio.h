#pragma once
#include <windows.h>

constexpr int MAX_AUDIO_DEVICES = 24;

enum AudioFlow { AUDIO_OUTPUT, AUDIO_INPUT, AUDIO_FLOW_COUNT };

struct AudioDevice {
    wchar_t id[128];
    wchar_t name[96];   // as Windows shows it, e.g. "Speakers (HyperX Cloud Stinger 2 Wireless)"
    bool    isDefault;
};

// All of these belong to the UI thread, which must have COM initialized.
int  ListAudioDevices(AudioFlow flow, AudioDevice* out, int max);
bool SetAudioDefault(const wchar_t* id);  // leaves Windows' separate default for calls alone

struct Volume {
    int  percent;  // -1 = there is none
    bool muted;
};

// Picks the volumes to keep an eye on: number 0 is the Windows volume, which is that of the default
// output. After it come the outputs that carry the given product names. Call again after any change
// of devices.
constexpr int MAX_VOLUMES = 9;
void   FollowVolumes(const wchar_t* const* products, int count);
Volume GetVolume(int number = 0);
void   SetVolume(int percent);  // also unmutes, like the slider in Windows
void   SetMuted(bool muted);

// From now on, posts devicesMsg when devices or defaults change and volumeMsg when the volume does,
// also when that happens outside the app.
void WatchAudio(HWND hwnd, UINT devicesMsg, UINT volumeMsg);
void StopAudio();
