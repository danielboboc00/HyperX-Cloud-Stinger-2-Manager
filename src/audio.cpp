// The sound devices: listing them, switching the default ones, and the volume.

#include "audio.h"
#include <initguid.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>

// Windows has no public call for changing the default device. This is the interface its own sound
// settings use. It is undocumented, but unchanged since Windows 7 and what other switchers rely on.
// Keep it out of the unnamed namespace: there the compiler concludes that nobody implements it and
// turns every call into a crash.
struct IPolicyConfig : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, INT64*, INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR id, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

namespace {

const GUID IID_PolicyConfig    = { 0xf8679f50, 0x850a, 0x41cf, { 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8 } };
const GUID CLSID_PolicyConfig  = { 0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 } };
const GUID CLSID_Enumerator    = { 0xbcde0395, 0xe52f, 0x467c, { 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e } };
const GUID IID_Enumerator      = { 0xa95664d2, 0x9614, 0x4f35, { 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6 } };
const GUID IID_Notifications   = { 0x7991eec9, 0x7e89, 0x4d85, { 0x83, 0x90, 0x6c, 0x70, 0x3c, 0xec, 0x60, 0xc0 } };

const GUID IID_Volume          = { 0x5cdf2c82, 0x841e, 0x4546, { 0x97, 0x22, 0x0c, 0xf7, 0x40, 0x78, 0x22, 0x9a } };
const GUID IID_VolumeCallback  = { 0x657804fa, 0xd6ad, 0x4496, { 0x8a, 0x60, 0x35, 0x27, 0x52, 0xaf, 0x4f, 0x89 } };

IMMDeviceEnumerator*  g_enum;
IAudioEndpointVolume* g_volumes[MAX_VOLUMES];
HWND g_watcher;
UINT g_devicesMsg, g_volumeMsg;
LONG g_volumeTold;  // a volume message is already on its way

IMMDeviceEnumerator* Enumerator() {
    if (!g_enum) CoCreateInstance(CLSID_Enumerator, nullptr, CLSCTX_INPROC_SERVER, IID_Enumerator, (void**)&g_enum);
    return g_enum;
}

// Windows calls these two on its own threads, so they only pass the word on.
struct Watcher : IMMNotificationClient {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (IsEqualGUID(iid, IID_IUnknown) || IsEqualGUID(iid, IID_Notifications)) {
            *out = this;
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }  // lives as long as the program
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT Tell() { PostMessageW(g_watcher, g_devicesMsg, 0, 0); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return Tell(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return Tell(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return Tell(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return Tell(); }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
} g_client;

struct VolumeWatcher : IAudioEndpointVolumeCallback {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (IsEqualGUID(iid, IID_IUnknown) || IsEqualGUID(iid, IID_VolumeCallback)) {
            *out = this;
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override {
        if (!InterlockedExchange(&g_volumeTold, 1)) PostMessageW(g_watcher, g_volumeMsg, 0, 0);
        return S_OK;
    }
} g_volumeClient;

void DropVolumes() {
    for (IAudioEndpointVolume*& v : g_volumes) {
        if (!v) continue;
        if (g_watcher) v->UnregisterControlChangeNotify(&g_volumeClient);
        v->Release();
        v = nullptr;
    }
}

void Follow(int number, IMMDevice* dev) {
    if (SUCCEEDED(dev->Activate(IID_Volume, CLSCTX_INPROC_SERVER, nullptr, (void**)&g_volumes[number])) && g_watcher)
        g_volumes[number]->RegisterControlChangeNotify(&g_volumeClient);
}

EDataFlow Native(AudioFlow flow) { return flow == AUDIO_INPUT ? eCapture : eRender; }

bool DefaultId(AudioFlow flow, wchar_t* out, int cap) {
    out[0] = 0;
    IMMDevice* dev = nullptr;
    LPWSTR id = nullptr;
    if (!Enumerator() || FAILED(g_enum->GetDefaultAudioEndpoint(Native(flow), eConsole, &dev))) return false;
    if (SUCCEEDED(dev->GetId(&id))) lstrcpynW(out, id, cap);
    CoTaskMemFree(id);
    dev->Release();
    return out[0] != 0;
}

}  // namespace

int ListAudioDevices(AudioFlow flow, AudioDevice* out, int max) {
    IMMDeviceCollection* all = nullptr;
    UINT total = 0;
    int n = 0;
    if (!Enumerator() || FAILED(g_enum->EnumAudioEndpoints(Native(flow), DEVICE_STATE_ACTIVE, &all))) return 0;

    wchar_t main[128];
    DefaultId(flow, main, 128);
    all->GetCount(&total);
    for (UINT i = 0; i < total && n < max; i++) {
        IMMDevice* dev = nullptr;
        if (FAILED(all->Item(i, &dev))) continue;
        LPWSTR id = nullptr;
        IPropertyStore* props = nullptr;
        if (SUCCEEDED(dev->GetId(&id)) && lstrlenW(id) < 128 && SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props))) {
            AudioDevice& d = out[n++];
            PROPVARIANT name;
            PropVariantInit(&name);
            props->GetValue(PKEY_Device_FriendlyName, &name);
            lstrcpynW(d.name, name.vt == VT_LPWSTR && name.pwszVal ? name.pwszVal : L"Unnamed device", 96);
            PropVariantClear(&name);
            lstrcpynW(d.id, id, 128);
            d.isDefault = lstrcmpW(id, main) == 0;
            props->Release();
        }
        CoTaskMemFree(id);
        dev->Release();
    }
    all->Release();
    return n;
}

bool SetAudioDefault(const wchar_t* id) {
    IPolicyConfig* policy = nullptr;
    if (FAILED(CoCreateInstance(CLSID_PolicyConfig, nullptr, CLSCTX_INPROC_SERVER, IID_PolicyConfig, (void**)&policy))) return false;
    bool ok = SUCCEEDED(policy->SetDefaultEndpoint(id, eConsole)) && SUCCEEDED(policy->SetDefaultEndpoint(id, eMultimedia));
    policy->Release();
    return ok;
}

void FollowVolumes(const wchar_t* const* products, int count) {
    DropVolumes();
    IMMDevice* dev = nullptr;
    if (!Enumerator()) return;
    if (SUCCEEDED(g_enum->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) {
        Follow(0, dev);
        dev->Release();
    }

    static AudioDevice outputs[MAX_AUDIO_DEVICES];
    int n = ListAudioDevices(AUDIO_OUTPUT, outputs, MAX_AUDIO_DEVICES);
    for (int p = 0; p < count && p + 1 < MAX_VOLUMES; p++) {
        // Two identical headsets cannot be told apart by name, so then show neither.
        const AudioDevice* match = nullptr;
        int matches = 0;
        for (int i = 0; i < n && products[p][0]; i++)
            if (wcsstr(outputs[i].name, products[p])) { match = &outputs[i]; matches++; }
        if (matches != 1 || FAILED(g_enum->GetDevice(match->id, &dev))) continue;
        Follow(p + 1, dev);
        dev->Release();
    }
}

Volume GetVolume(int number) {
    InterlockedExchange(&g_volumeTold, 0);
    IAudioEndpointVolume* v = number >= 0 && number < MAX_VOLUMES ? g_volumes[number] : nullptr;
    float level = 0;
    BOOL muted = FALSE;
    if (!v || FAILED(v->GetMasterVolumeLevelScalar(&level))) return { -1, false };
    v->GetMute(&muted);
    return { (int)(level * 100 + 0.5f), muted != FALSE };
}

void SetVolume(int percent) {
    if (!g_volumes[0]) return;
    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    g_volumes[0]->SetMasterVolumeLevelScalar(percent / 100.0f, nullptr);
    BOOL muted = FALSE;
    if (percent && SUCCEEDED(g_volumes[0]->GetMute(&muted)) && muted) SetMuted(false);
}

void SetMuted(bool muted) {
    if (g_volumes[0]) g_volumes[0]->SetMute(muted, nullptr);
}

void WatchAudio(HWND hwnd, UINT devicesMsg, UINT volumeMsg) {
    if (g_watcher || !Enumerator()) return;
    DropVolumes();
    g_watcher = hwnd;
    g_devicesMsg = devicesMsg;
    g_volumeMsg = volumeMsg;
    g_enum->RegisterEndpointNotificationCallback(&g_client);
}

void StopAudio() {
    DropVolumes();
    if (!g_enum) return;
    if (g_watcher) g_enum->UnregisterEndpointNotificationCallback(&g_client);
    g_enum->Release();
    g_enum = nullptr;
}
