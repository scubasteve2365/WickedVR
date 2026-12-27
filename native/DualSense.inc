// PS5 DualSense and DualSense Edge, from Cuphead VR and Rift Apart VR (same author, MIT). On PC this game only reads Xbox pads
// (XInput), so the mod reads the DualSense itself over HID, USB or Bluetooth, on its own thread, and shows it to the game in
// an empty Xbox slot. The menu combo, the input blocking and the stick turning all sit behind that, so they work the same.
// Report layouts are the public ones (SDL, Linux hid-playstation). The mod only reads: nothing is ever sent to the pad, because
// some requests switch a Bluetooth pad to another report format for every program. No rumble, lights or trigger effects.
#include <hidsdi.h>
#include <setupapi.h>
#include <cfgmgr32.h>

namespace ds {

struct Pad { uint16_t buttons; uint8_t lt, rt; int16_t lx, ly, rx, ry; };
static std::mutex g_mx; static Pad g_pad = {};
static std::atomic<int> g_bus{0};            // 0 none, 1 USB, 2 Bluetooth
static std::atomic<int> g_slot{-1};          // the Xbox slot it is shown in, -1 not shown
static std::atomic<uint32_t> g_packet{0};
static std::atomic<int> g_told{0};           // first press and report format, logged once for each time a pad connects
static std::atomic<bool> g_lab{false}, g_lastPressPs{false};
static thread_local bool t_probe = false;    // our own look for real pads must not see the DualSense

static int16_t Axis(uint8_t v, bool flip) { int c = (int)v - 128; if (flip) c = -c; return (int16_t)(std::max)(-32768, (std::min)(32767, c * 258)); }
static void Publish(const Pad& p) {
    static uint16_t was = 0; uint16_t pressed;
    { std::lock_guard<std::mutex> lk(g_mx); g_pad = p; pressed = p.buttons & ~was; was = p.buttons; }
    g_packet++;
    if (pressed && !(g_told & 1)) { g_told |= 1; Log("DUALSENSE first press %04x", pressed); }
}
// One input report. USB 0x01 (64 bytes) and full Bluetooth 0x31 (78 bytes) carry the same fields, one byte apart. A Bluetooth
// pad nobody has asked for more sends the simple format: also 0x01, 10 bytes, which Windows may pad to the longest report
// (78). So 0x01 is only USB when it is exactly 64 bytes.
static bool Report(const uint8_t* r, DWORD n) {
    const uint8_t* s; uint8_t b0, b1, b2; Pad p = {}; const char* format;
    if ((r[0] == 0x01 && n == 64) || (r[0] == 0x31 && n >= 64)) { format = r[0] == 0x31 ? "Bluetooth, full" : "USB"; s = r + (r[0] == 0x31 ? 2 : 1); p.lt = s[4]; p.rt = s[5]; b0 = s[7]; b1 = s[8]; b2 = s[9]; }
    else if (r[0] == 0x01 && n >= 10) { format = "Bluetooth, simple"; s = r + 1; b0 = r[5]; b1 = r[6]; b2 = r[7]; p.lt = r[8]; p.rt = r[9]; }
    else return false;
    if (!(g_told & 2)) { g_told |= 2; Log("DUALSENSE report format: %s (%02x, %lu bytes)", format, r[0], n); }
    p.lx = Axis(s[0], false); p.ly = Axis(s[1], true); p.rx = Axis(s[2], false); p.ry = Axis(s[3], true);
    static const uint16_t hat[8] = {1, 1 | 8, 8, 2 | 8, 2, 2 | 4, 4, 1 | 4};
    uint16_t b = (b0 & 15) < 8 ? hat[b0 & 15] : 0;
    static const struct { int byte; uint8_t bit; uint16_t x; } map[] = {{0, 0x10, 0x4000}, {0, 0x20, 0x1000}, {0, 0x40, 0x2000}, {0, 0x80, 0x8000},  // Square X, Cross A, Circle B, Triangle Y
        {1, 0x01, 0x0100}, {1, 0x02, 0x0200}, {1, 0x10, 0x0020}, {1, 0x20, 0x0010}, {1, 0x40, 0x0040}, {1, 0x80, 0x0080}, {2, 0x02, 0x0020}};  // L1 R1 Create Options L3 R3, touchpad click = Back
    const uint8_t raw[3] = {b0, b1, b2}; for (auto& m : map) if (raw[m.byte] & m.bit) b |= m.x;
    p.buttons = b; Publish(p); return true;
}
// Quick look first: Windows' own list of HID paths, without opening anything. Only a Sony device leads to the full look.
static bool SonyThere(GUID hid) {
    ULONG n = 0; if (CM_Get_Device_Interface_List_SizeW(&n, &hid, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || n < 2) return false;
    std::vector<wchar_t> l(n + 64); if (CM_Get_Device_Interface_ListW(&hid, nullptr, l.data(), (ULONG)l.size(), CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) return true;
    for (const wchar_t* p = l.data(); *p; p += wcslen(p) + 1) { std::wstring w = p; for (auto& c : w) c = (wchar_t)towlower(c); if (w.find(L"054c") != std::wstring::npos) return true; }
    return false;
}
static std::wstring Find(int* bus) {
    GUID hid; HidD_GetHidGuid(&hid); std::wstring found; if (!SonyThere(hid)) return found;
    HDEVINFO set = SetupDiGetClassDevsW(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE); if (set == INVALID_HANDLE_VALUE) return found;
    SP_DEVICE_INTERFACE_DATA d{sizeof d}; std::vector<uint8_t> mem;
    for (DWORD i = 0; found.empty() && SetupDiEnumDeviceInterfaces(set, nullptr, &hid, i, &d); i++) {
        DWORD need = 0; SetupDiGetDeviceInterfaceDetailW(set, &d, nullptr, 0, &need, nullptr); if (!need) continue;
        mem.assign(need + 8, 0); auto* det = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)mem.data(); det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &d, det, need, nullptr, nullptr)) continue;
        std::wstring p = det->DevicePath; for (auto& c : p) c = (wchar_t)towlower(c);
        if (p.find(L"054c") == std::wstring::npos) continue;  // Sony only: nothing else is ever opened
        HANDLE h = CreateFileW(det->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr); if (h == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES a{sizeof a}; PHIDP_PREPARSED_DATA pp = nullptr; HIDP_CAPS caps{};
        if (HidD_GetAttributes(h, &a) && a.VendorID == 0x054C && (a.ProductID == 0x0CE6 || a.ProductID == 0x0DF2) && HidD_GetPreparsedData(h, &pp)) {
            HidP_GetCaps(pp, &caps); HidD_FreePreparsedData(pp);
            if (caps.UsagePage == 1 && caps.Usage == 5) { found = det->DevicePath; *bus = caps.InputReportByteLength == 64 ? 1 : 2; Log("DUALSENSE found: product %04x, %s, reports of %u bytes", a.ProductID, *bus == 2 ? "Bluetooth" : "USB", caps.InputReportByteLength); }
        }
        CloseHandle(h);
    }
    SetupDiDestroyDeviceInfoList(set); return found;
}
static int PickSlot();
static void Gone() { g_bus = 0; g_slot = -1; Publish(Pad{}); g_told = 0; }
static DWORD WINAPI Reader(void*) {
    int looks = 0; double cost = 0;
    for (;;) {
        if (g_lab) { g_slot = PickSlot(); Sleep(500); continue; }
        int bus = 0; double t0 = Now(); std::wstring path = Find(&bus); cost += Now() - t0;
        if (++looks == 10) Log("DUALSENSE looking costs %.1f ms every second, off the game's threads", cost * 100);
        if (path.empty()) { Sleep(1000); continue; }
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) { static int told = 0; if (told++ < 3) Log("DUALSENSE could not be opened (%lu)", GetLastError()); Sleep(2000); continue; }
        g_bus = bus; OVERLAPPED ov{}; ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        uint8_t rep[1024]; int idle = 0, unknown = 0; double slotAt = 0;
        while (!g_lab) {
            if (Now() > slotAt) { g_slot = PickSlot(); slotAt = Now() + 2; }
            DWORD got = 0; ResetEvent(ov.hEvent);
            if (!ReadFile(h, rep, sizeof rep, nullptr, &ov) && GetLastError() != ERROR_IO_PENDING) break;
            if (WaitForSingleObject(ov.hEvent, 500) != WAIT_OBJECT_0) { CancelIo(h); GetOverlappedResult(h, &ov, &got, TRUE); if (++idle > 20) break; continue; }
            if (!GetOverlappedResult(h, &ov, &got, FALSE)) break;
            idle = 0; if (!Report(rep, got) && unknown++ < 3) Log("DUALSENSE unknown report %02x, %lu bytes", rep[0], got);
        }
        CancelIo(h); DWORD got = 0; GetOverlappedResult(h, &ov, &got, TRUE); CloseHandle(ov.hEvent); CloseHandle(h);
        Gone(); Log("DUALSENSE gone"); Sleep(500);
    }
}
static void Start() { CloseHandle(CreateThread(nullptr, 0, Reader, nullptr, 0, nullptr)); }

// Called after the real XInputGetState: fills in the DualSense when this is its slot.
template <class S> static DWORD Show(DWORD r, DWORD index, S* st) {
    if (t_probe || !st || g_slot < 0 || (int)index != g_slot) return r;
    Pad p; { std::lock_guard<std::mutex> lk(g_mx); p = g_pad; }
    memset(st, 0, sizeof *st); st->dwPacketNumber = g_packet; st->wButtons = p.buttons; st->lt = p.lt; st->rt = p.rt; st->lx = p.lx; st->ly = p.ly; st->rx = p.rx; st->ry = p.ry;
    return 0;
}
// A press on an Xbox pad: is it the DualSense, seen through Steam Input? Then the same button is down on both.
static void Pressed(uint16_t buttons) {
    static uint16_t was = 0; uint16_t now = buttons & ~was; was = buttons; if (!now) return;
    std::lock_guard<std::mutex> lk(g_mx); g_lastPressPs = g_bus > 0 && (g_slot >= 0 || (g_pad.buttons & now));
}
// Which button names to show, from the Controller row: 0 Auto, 1 Xbox, 2 PlayStation.
static bool Names() { return g_set.controller == 2 || (g_set.controller == 0 && g_bus > 0 && (g_slot >= 0 || g_lastPressPs)); }

// Lab: "ds usb|bt|short|pad78 cross l3 r3 lx=255 ..." feeds a made-up report through the same decoder; "ds off" unplugs it.
static void Lab(std::istream& in) {
    std::string kind; in >> kind; if (kind == "off") { Gone(); g_lab = false; Log("DUALSENSE lab off"); return; }
    uint8_t s[10] = {128, 128, 128, 128, 0, 0, 0, 8, 0, 0}; std::string w;
    static const struct { const char* n; int i; uint8_t bit; } names[] = {{"square", 7, 0x10}, {"cross", 7, 0x20}, {"circle", 7, 0x40}, {"triangle", 7, 0x80}, {"l1", 8, 1}, {"r1", 8, 2}, {"create", 8, 0x10}, {"options", 8, 0x20}, {"l3", 8, 0x40}, {"r3", 8, 0x80}, {"touch", 9, 2}};
    static const char* hats[] = {"up", "", "right", "", "down", "", "left"}; static const char* axes[] = {"lx", "ly", "rx", "ry", "l2", "r2"};
    while (in >> w) {
        for (auto& e : names) if (w == e.n) s[e.i] |= e.bit;
        for (int i = 0; i < 7; i += 2) if (w == hats[i]) s[7] = (s[7] & 0xf0) | i;
        for (int i = 0; i < 6; i++) if (w.rfind(std::string(axes[i]) + "=", 0) == 0) s[i] = (uint8_t)atoi(w.c_str() + 3);
    }
    uint8_t r[78] = {}; DWORD n;
    if (kind == "bt") { r[0] = 0x31; memcpy(r + 2, s, 10); n = 78; }
    else if (kind == "short" || kind == "pad78") { uint8_t q[10] = {1, s[0], s[1], s[2], s[3], s[7], s[8], s[9], s[4], s[5]}; memcpy(r, q, 10); n = kind == "short" ? 10 : 78; }
    else { r[0] = 1; memcpy(r + 1, s, 10); n = 64; }
    g_lab = true; g_bus = kind == "usb" ? 1 : 2; if (g_slot < 0) g_slot = PickSlot(); bool ok = Report(r, n);
    Log("DUALSENSE lab report %s: buttons %04x sticks %d %d %d %d triggers %d %d, slot %d", ok ? "read" : "NOT read", g_pad.buttons, g_pad.lx, g_pad.ly, g_pad.rx, g_pad.ry, g_pad.lt, g_pad.rt, (int)g_slot);
}

// ---------------------------------------------------------------- the game's own PlayStation button pictures
// The game has a setting for them (Xbox or PlayStation). The mod does not change what the player saved: the setting reads its
// value through a small getter it stores, and while the mod has a say that getter answers with the mod's value.
static MethodInfo *mSettings, *mSelect; static size_t offStyle, offGetValue, offInvoke, offInvokeThis, offMethod; static void* kSettings;
static int g_style = 0; static void *g_styleOwner = nullptr, *g_styleReal = nullptr;
static int* StyleRef(void*, void*) { return &g_style; }
static void SetupStyle() {
    mSettings = Need(FindClass(GN_NS_GAME, GN_CORE), GN_CORE, "get_SettingsData", 0);
    mSelect = Need(FindClass(GN_NS_GAME, GN_CONTROLS_TAB), GN_CONTROLS_TAB, "OnGamepadInputStyleSelected", 1);
    void* kD = FindClass("System", "Delegate"); offInvoke = Off(kD, "invoke_impl"); offInvokeThis = Off(kD, "method_code"); offMethod = Off(kD, "method");
}
static void UpdateStyle() {  // main thread, twice a second
    if (!mSettings || !mSelect || !offInvoke || !offInvokeThis || !offMethod) return;
    static int applied = -1; int want = g_set.controller == 1 ? 0 : Names() ? 2 : -1;  // -1: the player's own choice in the game
    if (want < 0 && !g_styleOwner) return;
    uint8_t* sd = (uint8_t*)SGet<void*>(mSettings); if (!sd) return;
    if (!offStyle) { void* k = ((Il2CppObject*)sd)->klass; offStyle = Off(k, GN_PAD_STYLE); void* s = offStyle ? *(void**)(sd + offStyle) : nullptr; if (s) offGetValue = Off(((Il2CppObject*)s)->klass, "m_getValue"); if (!offGetValue) { Log("DUALSENSE the game's button style setting was not found: its pictures stay as they are"); mSelect = nullptr; return; } }
    uint8_t* set = *(uint8_t**)(sd + offStyle); uint8_t* get = set ? *(uint8_t**)(set + offGetValue) : nullptr; if (!get) return;
    if (get == g_styleOwner && want == applied) return;
    typedef int* (*Ref_t)(void*, void*); bool ours = get == g_styleOwner;
    Ref_t real = (Ref_t)(ours ? g_styleReal : *(void**)(get + offInvoke)); int own = *real(*(void**)(get + offInvokeThis), *(void**)(get + offMethod));
    if (!ours) { g_style = own; g_styleReal = (void*)real; g_styleOwner = get; *(void**)(get + offInvoke) = (void*)&StyleRef; }
    int to = want < 0 ? own : want; if (to != g_style) SSet<int>(mSelect, to == 2 ? 1 : 0);
    if (want < 0) { *(void**)(get + offInvoke) = g_styleReal; g_styleOwner = nullptr; }
    applied = want; Log("DUALSENSE game button pictures: %s (the player's own setting is %d)", want < 0 ? "back to the player's setting" : want == 2 ? "PlayStation" : "Xbox", own);
}

}  // namespace ds
