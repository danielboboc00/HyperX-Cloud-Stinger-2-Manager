// Talks to the headset through the HID stack that ships with Windows, so no hidapi.dll is needed.
//
// The request bytes, reply offset and interface rule come from the original
// HyperX-Cloud-2-Battery-Monitor by auto94 and contributors (MIT).

#include "hid.h"
#include <setupapi.h>
#include <cfgmgr32.h>
extern "C" {  // the mingw version of this header forgets to say so itself
#include <hidsdi.h>
}
#include <wchar.h>
#include <algorithm>

#ifdef DEV_TOOLS
#include <stdio.h>
void (*g_hidLog)(const wchar_t*) = nullptr;
#define LOG(...) do { if (g_hidLog) { wchar_t l_[700]; _snwprintf(l_, 699, __VA_ARGS__); l_[699] = 0; g_hidLog(l_); } } while (0)
#else
#define LOG(...) do {} while (0)
#endif

using std::max;
using std::min;

namespace {

constexpr USHORT  VID_HP = 0x03F0;
constexpr USHORT  PID_STINGER2 = 0x0D93;
constexpr wchar_t PRODUCT[] = L"Cloud Stinger 2 Wireless";  // part of the USB product string
constexpr wchar_t SHORT_NAME[] = L"Cloud Stinger 2";

const BYTE REQUEST[] = { 0x06, 0xff, 0xbb, 0x02 };  // "battery level?"; the reply starts with the same bytes
constexpr DWORD LEVEL_OFFSET = 7;                   // where the percentage sits in the reply

// One dongle exposes several HID collections; this is the best one seen so far for each dongle.
struct Candidate {
    wchar_t id[200];
    wchar_t path[300];
    wchar_t product[64];
    USHORT  usage, usagePage;
    USHORT  inLen, outLen;
};

// Walks up from a HID collection to the USB device it belongs to. Every collection of one dongle
// ends at the same place, and two identical dongles end at different ones.
void PhysicalId(DEVINST node, USHORT vid, USHORT pid, wchar_t* out, size_t cap) {
    wchar_t id[200];
    for (int i = 0; i < 6; i++) {
        if (CM_Get_Device_IDW(node, id, 200, 0) != CR_SUCCESS) break;
        if (_wcsnicmp(id, L"USB\\VID_", 8) == 0 && !wcsstr(id, L"&MI_")) {
            lstrcpynW(out, id, (int)cap);
            return;
        }
        if (CM_Get_Parent(&node, node, 0) != CR_SUCCESS) break;
    }
    wsprintfW(out, L"%04X:%04X", vid, pid);
}

// The dongle answers on the collection with the highest usage.
bool IsBetter(const Candidate& a, const Candidate& b) {
    if (a.usage != b.usage) return a.usage > b.usage;
    return a.usagePage >= b.usagePage;
}

bool Inspect(const wchar_t* path, DEVINST node, Candidate* c) {
    // Access 0 is enough to read the descriptors, and works even while another app uses the device.
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    bool ok = false;
    HIDD_ATTRIBUTES attr = { sizeof(attr) };
    PHIDP_PREPARSED_DATA data = nullptr;
    if (HidD_GetAttributes(h, &attr) && attr.VendorID == VID_HP) {
        wchar_t product[128] = L"";
        HidD_GetProductString(h, product, sizeof(product) - sizeof(wchar_t));
        bool stinger2 = attr.ProductID == PID_STINGER2 || wcsstr(product, PRODUCT);

        HIDP_CAPS caps;
        if (stinger2 && HidD_GetPreparsedData(h, &data)) {
            if (HidP_GetCaps(data, &caps) == HIDP_STATUS_SUCCESS) {
                c->usage = caps.Usage;
                c->usagePage = caps.UsagePage;
                c->inLen = caps.InputReportByteLength;
                c->outLen = caps.OutputReportByteLength;
                lstrcpynW(c->path, path, 300);
                lstrcpynW(c->product, product, 64);
                PhysicalId(node, attr.VendorID, attr.ProductID, c->id, 200);
                LOG(L"  %04X:%04X '%s' usage %04X:%04X in %u out %u  %s", attr.VendorID, attr.ProductID,
                    product, caps.UsagePage, caps.Usage, caps.InputReportByteLength, caps.OutputReportByteLength, c->id);
                ok = true;
            }
            HidD_FreePreparsedData(data);
        }
    }
    CloseHandle(h);
    return ok;
}

// Waits for an overlapped call. Never returns while the kernel can still write to the caller's buffer.
bool Finish(HANDLE h, OVERLAPPED* ov, BOOL started, DWORD timeout, DWORD* got) {
    if (!started && GetLastError() != ERROR_IO_PENDING) return false;
    if (WaitForSingleObject(ov->hEvent, timeout) != WAIT_OBJECT_0) CancelIoEx(h, ov);
    return GetOverlappedResult(h, ov, got, TRUE) != 0;
}

int LevelFrom(const BYTE* reply, DWORD len) {
    BYTE v = LEVEL_OFFSET < len ? reply[LEVEL_OFFSET] : 0;
    return v > 100 ? Headset::OFF : v;
}

int QueryLevel(const Candidate& c) {
    HANDLE h = CreateFileW(c.path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        LOG(L"  open failed: %lu", GetLastError());
        return Headset::UNREADABLE;
    }

    OVERLAPPED ov = {};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    int level = Headset::OFF;
    DWORD got = 0;

    BYTE out[1024] = {};
    BYTE in[1024] = {};
    memcpy(out, REQUEST, sizeof(REQUEST));
    DWORD outLen = min(max((DWORD)c.outLen, (DWORD)52), (DWORD)sizeof(out));
    DWORD inLen = min((DWORD)c.inLen, (DWORD)sizeof(in));

    BOOL ok = WriteFile(h, out, outLen, nullptr, &ov);
    [[maybe_unused]] bool sent = Finish(h, &ov, ok, 1000, &got);
    LOG(L"  write %lu bytes: %s (%lu)", outLen, sent ? L"ok" : L"failed", sent ? 0 : GetLastError());

    // The dongle also sends reports nobody asked for (volume wheel, mic mute). Prefer the one that
    // answers our request, and settle for the first report if none of them repeats it.
    ULONGLONG deadline = GetTickCount64() + 1000;
    bool haveAny = false;
    while (inLen) {
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) break;
        ResetEvent(ov.hEvent);
        ok = ReadFile(h, in, inLen, nullptr, &ov);
        if (!Finish(h, &ov, ok, (DWORD)(deadline - now), &got) || got == 0) break;

        // Report number 0 means "unnumbered"; the byte is not part of the data.
        const BYTE* reply = in[0] ? in : in + 1;
        DWORD len = in[0] ? got : got - 1;
#ifdef DEV_TOOLS
        wchar_t hex[80] = L"";
        for (DWORD i = 0; i < len && i < 20; i++) wsprintfW(hex + i * 3, L"%02X ", reply[i]);
        LOG(L"  reply %lu bytes: %s", len, hex);
#endif
        bool answers = len >= sizeof(REQUEST) && memcmp(reply, REQUEST, sizeof(REQUEST)) == 0;
        if (answers || !haveAny) level = LevelFrom(reply, len);
        haveAny = true;
        if (answers) break;
    }

    CloseHandle(ov.hEvent);
    CloseHandle(h);
    return level;
}

}  // namespace

int ReadHeadsets(Headset* out, int max) {
    Candidate* found = (Candidate*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Candidate) * MAX_HEADSETS);
    if (!found) return 0;
    int count = 0;

    GUID hid;
    HidD_GetHidGuid(&hid);
    HDEVINFO set = SetupDiGetClassDevsW(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set != INVALID_HANDLE_VALUE) {
        SP_DEVICE_INTERFACE_DATA itf = { sizeof(itf) };
        for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hid, i, &itf); i++) {
            alignas(8) BYTE raw[1024];
            auto* detail = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)raw;
            detail->cbSize = sizeof(*detail);
            SP_DEVINFO_DATA dev = { sizeof(dev) };
            if (!SetupDiGetDeviceInterfaceDetailW(set, &itf, detail, sizeof(raw), nullptr, &dev)) continue;

            Candidate c = {};
            if (!Inspect(detail->DevicePath, dev.DevInst, &c)) continue;
            int slot = 0;
            while (slot < count && lstrcmpW(found[slot].id, c.id) != 0) slot++;
            if (slot == count) {
                if (count < MAX_HEADSETS) found[count++] = c;
            } else if (IsBetter(c, found[slot])) {
                found[slot] = c;
            }
        }
        SetupDiDestroyDeviceInfoList(set);
    }

    if (count > max) count = max;
    for (int i = 0; i < count; i++) {
        LOG(L"query (usage %04X:%04X)", found[i].usagePage, found[i].usage);
        lstrcpynW(out[i].id, found[i].id, 200);
        lstrcpynW(out[i].name, SHORT_NAME, 48);
        lstrcpynW(out[i].product, found[i].product, 64);
        out[i].level = QueryLevel(found[i]);
        LOG(L"  => level %d", out[i].level);
    }
    HeapFree(GetProcessHeap(), 0, found);
    return count;
}
