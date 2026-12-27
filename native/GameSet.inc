// The game's own graphics settings, changed through the game's own settings classes and saved by the game's own save step:
// never by writing its files. Used by the two buttons on the PERFORMANCE tab, and once on the first run for the window.
// Main thread only.
static size_t offHdr, offDrs, offDlssAsset, offDlssMode, offPreset;
static std::vector<size_t> offUpscaleOn, offUpscaleNum;

namespace gameset {

static MethodInfo *mGet, *mSave, *mDefUpscale, *mSetRes; static bool g_ok = false;
struct Res { int w, h; double hz; };

static void Setup() {
    mGet = Need(FindClass(GN_NS_GAME, GN_CORE), GN_CORE, "get_SettingsData", 0);
    mSave = Need(FindClass(GN_NS_GAME, GN_CORE), GN_CORE, "TrySaveSettings", 0);
    mDefUpscale = Need(FindClass(GN_NS_GAME, GN_SETTING_DEFAULTS), GN_SETTING_DEFAULTS, "GetDefaultUpscaleMethod", 0);
    mSetRes = Need(FindClass("UnityEngine", "Screen"), "Screen", "SetResolution", 4);
    g_ok = mGet && mSave && mDefUpscale && mSetRes; if (!g_ok) Log("GAMESET buttons are off: this game version is missing something they need");
}
static uint8_t* Data() { return g_ok ? (uint8_t*)SGet<void*>(mGet) : nullptr; }
static void* Find(const char* name) {  // one setting object, by its field name
    uint8_t* sd = Data(); if (!sd) return nullptr;
    void* f = il2cpp_class_get_field_from_name(((Il2CppObject*)sd)->klass, name); void* s = f ? *(void**)(sd + fieldOffset(f)) : nullptr;
    if (!s) Log("GAMESET %s NOT FOUND", name); return s;
}
static MethodInfo* Method(void* s, const char* n, int args) { return s ? FindMethod(((Il2CppObject*)s)->klass, n, args) : nullptr; }
template <class T> static T Read(const char* name, T none) { void* s = Find(name); MethodInfo* m = Method(s, "GetValue", 0); return m ? Get<T>(m, s) : none; }
template <class T> static bool Write(const char* name, T v) {
    void* s = Find(name); MethodInfo *g = Method(s, "GetValue", 0), *m = Method(s, "SetValue", 1); if (!g || !m) return false;
    T was = Get<T>(g, s); if (was == v) return false;
    Set<T>(m, s, v); T now = Get<T>(g, s); Log("GAMESET %s %g -> %g%s", name, (double)was, (double)v, now == v ? "" : " NOT TAKEN"); return true;
}
static void Preset(int q) {  // the game reads the picked preset once a frame and sets everything that belongs to it
    Write<int>("QualityPreset", q); uint8_t* a = (uint8_t*)Asset(); if (a && offPreset) *(int*)(a + offPreset) = q;
}

// A normal window with a title bar, its picture 1920x1080, smaller at 16:9 when the monitor can't fit that.
static bool Window(bool force) {
    HWND h = nullptr; struct F { static BOOL CALLBACK One(HWND w, LPARAM p) { DWORD pid = 0; GetWindowThreadProcessId(w, &pid); wchar_t c[64] = L""; GetClassNameW(w, c, 64);
        if (pid == GetCurrentProcessId() && !wcscmp(c, L"UnityWndClass")) { *(HWND*)p = w; return FALSE; } return TRUE; } }; EnumWindows(&F::One, (LPARAM)&h);
    MONITORINFO mi{sizeof mi}; int w = 1920; if (h && GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
        int fw = mi.rcMonitor.right - mi.rcMonitor.left, fh = mi.rcMonitor.bottom - mi.rcMonitor.top;
        while (w > 1280 && (w > fw || w * 9 / 16 > fh)) w -= 64;
    }
    int ht = w * 9 / 16; void* r = Find("Resolution"); MethodInfo *rs = Method(r, "SetValue", 1), *rg = Method(r, "GetValue", 0); if (!rs || !rg) return false;
    Res now{}; ((Res*(*)(Res*, void*, MethodInfo*))rg->methodPointer)(&now, r, rg); int mode = Read<int>("FullScreenMode", 3);
    if (!force && mode == 3 && SGet<int>(mScreenW) == w && SGet<int>(mScreenH) == ht) return false;
    Res to{w, ht, now.hz}; Set<Res*>(rs, r, &to); Write<int>("FullScreenMode", 3);
    ((void (*)(int, int, int, uint64_t, MethodInfo*))mSetRes->methodPointer)(w, ht, 3, 0, mSetRes);
    Log("GAMESET window %dx%d mode %d -> %dx%d in a window", now.w, now.h, mode, w, ht); return true;
}
static void Save() { uint8_t* sd = Data(); if (!sd) return; ((void (*)(MethodInfo*))mSave->methodPointer)(mSave); }

// What gets in the way of VR: the monitor pacing the game, HDR, a picture size that changes by itself, motion blur.
static void Common() {
    Window(true); Write<bool>("VSyncEnabled", false); Write<bool>("HdrEnabled", false); Write<bool>("DRSEnabled", false); Write<bool>("MotionBlurEnabled", false);
}
static void Upscaler(int mode) { Write<int>("UpscaleMethod", SGet<int>(mDefUpscale)); if (Read<int>("UpscaleMethod", 0)) Write<int>("UpscaleQualityMode", mode); }
static void FirstRun() {  // once per install; after that the window is the player's own business
    if (g_set.windowSet || !Data()) return; if (Window(false)) Save(); g_set.windowSet = 1; SaveSettings();
}
static const char* kPreset[] = {"Custom", "Low", "Medium", "High", "Ultra"};
static const char* kMode[] = {"Quality", "Balanced", "Performance", "Ultra Performance", "Custom", "DLAA"};
static void Now(char* out, size_t n) {
    if (!Data()) { strcpy_s(out, n, "Not available with this game version."); return; }
    int q = Read<int>("QualityPreset", 0), u = Read<int>("UpscaleMethod", 0), m = Read<int>("UpscaleQualityMode", 0);
    sprintf_s(out, n, "Now: graphics %s, %s%s%s.", q >= 0 && q < 5 ? kPreset[q] : "?", u == 1 ? "DLSS " : u >= 2 ? "FSR " : "no upscaler", "", u && m >= 0 && m < 6 ? kMode[m] : "");
}
static void Baseline() { if (!Data()) return; Log("GAMESET Load VR baseline settings"); Common(); Preset(3); Upscaler(2); Save(); }
static void Fastest() { if (!Data()) return; Log("GAMESET Load best VR performance"); Common(); Preset(1); Upscaler(3); Save(); }

static void List() {  // lab: every saved setting of this PC
    uint8_t* sd = Data(); if (!sd) return; size_t od = Off(((Il2CppObject*)sd)->klass, "Device"); uint8_t* d = od ? *(uint8_t**)(sd + od) : nullptr; if (!d) return;
    void* it = nullptr; while (void* f = classFields(((Il2CppObject*)d)->klass, &it)) {
        if (fieldFlags(f) & 0x10) continue; char* tn = il2cpp_type_get_name(fieldType(f)); std::string t = tn; il2cpp_free(tn); uint8_t* p = d + fieldOffset(f);
        if (t == "System.Boolean") Log("GSET %s = %d", fieldName(f), *p); else if (t == "System.Single") Log("GSET %s = %g", fieldName(f), *(float*)p); else Log("GSET %s = %d %d (%s)", fieldName(f), *(int*)p, ((int*)p)[1], t.c_str());
    }
    uint8_t* a = (uint8_t*)Asset(); if (a && offPreset) Log("GSET asset preset %d", *(int*)(a + offPreset)); 
}
static void Lab(std::istringstream& ls) {
    std::string c; int v = 0; ls >> c; if (c == "list") { List(); return; } if (c == "baseline") { Baseline(); return; } if (c == "fast") { Fastest(); return; }
    ls >> v; if (c == "preset") Preset(v); else if (c == "mode") Upscaler(v); else if (c == "window") Window(true); else if (c == "full") { Write<int>("FullScreenMode", v); ((void (*)(int, int, int, uint64_t, MethodInfo*))mSetRes->methodPointer)(2560, 1440, v, 0, mSetRes); }
    else if (c == "bool") { std::string n; ls >> n; Write<bool>(n.c_str(), v != 0); }
}

}  // namespace gameset
