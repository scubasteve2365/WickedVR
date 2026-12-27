// OpenXR side of No Rest for the Wicked VR. See WickedXR.h for the threading.
// Grown from Ori WotW VR's XR side (same author, MIT): runtime and add-on logging, the -32 retry without add-ons, the
// shared ring, panels drawn into the eye pictures or sent as quad layers.
#include "WickedXR.h"
#include "MenuDraw.h"
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#define XR_NO_PROTOTYPES
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

namespace wxr {

static void NoLog(const char*, ...) {}
static void (*Log)(const char*, ...) = NoLog;
void SetLogger(void (*log)(const char*, ...)) { Log = log ? log : NoLog; }

// ------------------------------------------------------------------------------------------------ settings and state
static std::atomic<int> g_state{Off};
static std::atomic<bool> g_slotsReady{false};
static std::atomic<int> g_lastError{0};
static std::atomic<int> g_layerInUse{-1};
static int g_eyeW = 0, g_eyeH = 0, g_panelW = 1920, g_panelH = 1080, g_labelH = 1350;
static float g_resolution = 1;
static char g_runtime[XR_MAX_RUNTIME_NAME_SIZE] = "", g_headset[XR_MAX_SYSTEM_NAME_SIZE] = "";
static std::atomic<int> g_recW{0}, g_recH{0};
static int g_maxW = 8192, g_maxH = 8192;
static std::atomic<bool> g_quit{false}, g_threadDone{false}, g_wantRecenter{true};
static std::atomic<const char*> g_recenterWhy{"start"};
static bool g_isVD = false; static std::atomic<int> g_picture{0}; static std::atomic<bool> g_runtimeKnown{false};
static std::mutex g_panelMx; static Panels g_panels;

void Configure(float resolution, int screenW, int screenH) {
    g_resolution = resolution;
    if (screenW > 0 && screenH > 0) {  // the flat panel keeps the game window's shape, at most 2560 wide
        g_panelW = screenW > 2560 ? 2560 : screenW & ~1; g_panelH = (int)((double)g_panelW * screenH / screenW) & ~1; g_labelH = g_panelH;
    }
}
int EyeWidth() { return g_slotsReady ? g_eyeW : 0; }
int EyeHeight() { return g_slotsReady ? g_eyeH : 0; }
int GetState() { return g_state; }
const char* RuntimeName() { return g_runtime; }
const char* HeadsetName() { return g_headset; }
int RecommendedWidth() { return g_recW; }
int RecommendedHeight() { return g_recH; }
int LayerInUse() { return g_layerInUse; }
int LastError() { return g_lastError; }
bool LabFail(const char* what) {
    static std::string mode; static bool read = false;
    if (!read) {
        read = true; char path[MAX_PATH]; HMODULE self = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&LabFail, &self);
        GetModuleFileNameA(self, path, MAX_PATH); *(strrchr(path, '\\') + 1) = 0; strcat_s(path, "lab_fail.txt");
        if (FILE* f = fopen(path, "r")) { char b[40] = ""; if (fscanf(f, "%39s", b) == 1) mode = b; fclose(f); Log("LAB acting out a start failure: %s", mode.c_str()); }
    }
    return mode == what;
}
void Recenter(const char* why) { g_recenterWhy = why; g_wantRecenter = true; }
void SetPanels(const Panels& p) { std::lock_guard<std::mutex> lk(g_panelMx); g_panels = p; }

static std::mutex g_viewsMx;
static Views g_views;
static float g_labHead[5] = {};
void LabHead(const float h[5]) { std::lock_guard<std::mutex> lk(g_viewsMx); memcpy(g_labHead, h, sizeof g_labHead); }
bool GetViews(Views* out) { std::lock_guard<std::mutex> lk(g_viewsMx); *out = g_views; return out->valid; }

// ------------------------------------------------------------------------------------------------ stats
static std::mutex g_statMx;
static Stats g_stats{};
static double g_waitSum = 0, g_endSum = 0; static uint32_t g_timed = 0;
void TakeStats(Stats* out) {
    std::lock_guard<std::mutex> lk(g_statMx);
    *out = g_stats;
    out->waitMsAvg = g_timed ? g_waitSum / g_timed : 0;
    out->endMsAvg = g_timed ? g_endSum / g_timed : 0;
    g_stats = Stats{}; g_waitSum = g_endSum = 0; g_timed = 0;
}
static LARGE_INTEGER g_qpf;
static double Ms() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart * 1000.0 / g_qpf.QuadPart; }

// ------------------------------------------------------------------------------------------------ OpenXR functions
static HMODULE g_loader;
static PFN_xrGetInstanceProcAddr g_gipa;
static XrInstance g_inst = XR_NULL_HANDLE;
static XrSystemId g_sys = 0;
static XrSession g_sess = XR_NULL_HANDLE;
static XrSpace g_space = XR_NULL_HANDLE;
static int64_t g_format = 0;
template <class T> static bool GetFn(const char* name, T& fn) {
    fn = nullptr;
    if (XR_FAILED(g_gipa(g_inst, name, (PFN_xrVoidFunction*)&fn)) || !fn) { Log("XR missing function %s", name); return false; }
    return true;
}
#define XRCHECK(x) do { XrResult r_ = (x); if (XR_FAILED(r_)) { Log("XR %s failed: %d", #x, (int)r_); g_lastError = (int)r_; return false; } } while (0)
static PFN_xrPollEvent p_poll; static PFN_xrBeginSession p_beginSession; static PFN_xrEndSession p_endSession;
static PFN_xrWaitFrame p_waitFrame; static PFN_xrBeginFrame p_beginFrame; static PFN_xrEndFrame p_endFrame;
static PFN_xrLocateViews p_locate; static PFN_xrLocateSpace p_locateSpace; static PFN_xrCreateReferenceSpace p_createSpace;
static PFN_xrCreateSwapchain p_createSwap; static PFN_xrEnumerateSwapchainImages p_enumImages; static PFN_xrDestroySwapchain p_destroySwap;
static PFN_xrAcquireSwapchainImage p_acquire; static PFN_xrWaitSwapchainImage p_waitImage; static PFN_xrReleaseSwapchainImage p_release;
static PFN_xrDestroySession p_destroySession; static PFN_xrDestroyInstance p_destroyInstance;

// ------------------------------------------------------------------------------------------------ D3D11 (XR side)
static ID3D11Device* g_dev; static ID3D11DeviceContext* g_ctx;
static ID3D11VertexShader* g_vs; static ID3D11PixelShader* g_ps; static ID3D11Buffer* g_cb;
static ID3D11SamplerState* g_linear; static ID3D11RasterizerState* g_noCull;
static ID3D11BlendState *g_straight, *g_premul;   // menu: straight alpha; HUD: colour already multiplied by its alpha
static ID3DBlob *g_fullVs, *g_fullPs;             // for the game's device, compiled here at start so play never waits
struct Swap { XrSwapchain handle = XR_NULL_HANDLE; std::vector<XrSwapchainImageD3D11KHR> images; std::vector<ID3D11RenderTargetView*> rtv; int w = 0, h = 0; };
static Swap g_proj[2], g_panelSwap, g_labelSwap, g_menuSwap;

// Ring of shared frames: left eye, right eye, flat panel (the HUD, or the whole video window picture).
// Key 0: free for the game side to write. Key 1: written, for the XR side. All three always move together.
static const int kSlots = 4, kTex = 4;  // left, right, HUD, labels
struct Slot {
    ID3D11Texture2D* xrTex[kTex] = {}; IDXGIKeyedMutex* xrMx[kTex] = {}; ID3D11ShaderResourceView* srv[kTex] = {};
    HANDLE share[kTex] = {};
    ID3D11Texture2D* gameTex[kTex] = {}; IDXGIKeyedMutex* gameMx[kTex] = {}; ID3D11RenderTargetView* gameRtv[kTex] = {};
    std::atomic<uint64_t> seq{0};   // frame order written by the game side, 0 = never written
    Views views; bool world = false, hud = false, labels = false; PanelPose labelsAt; uint32_t frame = 0;
    std::atomic<bool> xrHolds{false};
};
static Slot g_slots[kSlots];
static std::atomic<uint64_t> g_seq{0};
static HANDLE g_frameReady;
static bool TakeAll(IDXGIKeyedMutex** m, UINT64 key) {
    for (int i = 0; i < kTex; i++) if (m[i]->AcquireSync(key, 0) != S_OK) { while (--i >= 0) m[i]->ReleaseSync(key); return false; }
    return true;
}
static void GiveAll(IDXGIKeyedMutex** m, UINT64 key) { for (int i = 0; i < kTex; i++) m[i]->ReleaseSync(key); }

static bool CreateDeviceForRuntime(const LUID& want) {
    IDXGIFactory1* f = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f))) return false;
    IDXGIAdapter1* chosen = nullptr; IDXGIAdapter1* a = nullptr;
    bool zero = want.HighPart == 0 && want.LowPart == 0;  // SteamVR's null driver reports zero
    for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d);
        bool match = !zero && d.AdapterLuid.HighPart == want.HighPart && d.AdapterLuid.LowPart == want.LowPart;
        if (!chosen && (match || (zero && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)))) { chosen = a; Log("XR device on %ls (%s)", d.Description, match ? "runtime's adapter" : "first adapter, runtime gave no adapter"); continue; }
        a->Release();
    }
    f->Release();
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(chosen, chosen ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx);
    if (chosen) chosen->Release();
    if (FAILED(hr)) { Log("XR device creation failed %08lx", (unsigned long)hr); return false; }
    return true;
}

static const char* kPanelShader = R"(
Texture2D src : register(t0);
SamplerState linearClamp : register(s0);
cbuffer Panel : register(b0) { float4 corner[4]; };
void vs(uint id : SV_VertexID, out float4 pos : SV_Position, out float2 uv : TEXCOORD0) { uv = float2(id & 1, id >> 1); pos = corner[id]; }
float4 ps(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target { return src.Sample(linearClamp, uv); }
)";
// Runs on the game's device. mode 0: HUD over black and over white in, HUD with its own transparency out (colour already
// multiplied by it, linear light). mode 1: opaque picture. mode 2: picture as stored, for the monitor.
static const char* kFullShader = R"(
Texture2D a : register(t0);
Texture2D b : register(t1);
SamplerState linearClamp : register(s0);
cbuffer Params : register(b0) { float4 uvScaleOffset; float mode; float3 pad; };
void vs(uint id : SV_VertexID, out float4 pos : SV_Position, out float2 uv : TEXCOORD0) {
    uv = float2((id << 1) & 2, id & 2); pos = float4(uv.x * 2 - 1, 1 - uv.y * 2, 0, 1);
}
float3 Lin(float3 c) { c = saturate(c); return c <= 0.04045 ? c / 12.92 : pow(abs(c + 0.055) / 1.055, 2.4); }
float4 ps(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    uv = uv * uvScaleOffset.xy + uvScaleOffset.zw;
    float3 c = a.Sample(linearClamp, uv).rgb;
    if (mode > 1.5) return float4(c, 1);
    if (mode > 0.5) return float4(Lin(c), 1);
    float3 w = b.Sample(linearClamp, uv).rgb;
    c = Lin(c); w = Lin(w);  // the game blends in linear light, so the difference has to be taken there
    float3 d = w - c;
    float alpha = saturate(1 - min(d.r, min(d.g, d.b)));
    if (mode > 0.1) alpha = saturate(alpha * 1.15);  // a full-screen game menu: its nearly solid background becomes solid
    if (alpha < 0.012) return 0;
    return float4(min(c, alpha), alpha);
}
)";
static bool CompileShaders() {
    HMODULE dc = LoadLibraryA("d3dcompiler_47.dll");
    pD3DCompile compile = dc ? (pD3DCompile)GetProcAddress(dc, "D3DCompile") : nullptr;
    if (!compile) { Log("XR no shader compiler (d3dcompiler_47.dll)"); return false; }
    auto build = [&](const char* text, const char* entry, const char* target) -> ID3DBlob* {
        ID3DBlob *out = nullptr, *err = nullptr;
        if (FAILED(compile(text, strlen(text), entry, nullptr, nullptr, entry, target, 0, 0, &out, &err))) { Log("XR shader error %s", err ? (const char*)err->GetBufferPointer() : "?"); return nullptr; }
        return out;
    };
    ID3DBlob *v = build(kPanelShader, "vs", "vs_5_0"), *p = build(kPanelShader, "ps", "ps_5_0");
    g_fullVs = build(kFullShader, "vs", "vs_5_0"); g_fullPs = build(kFullShader, "ps", "ps_5_0");
    if (!v || !p || !g_fullVs || !g_fullPs) return false;
    g_dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g_vs);
    g_dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g_ps);
    v->Release(); p->Release();
    D3D11_BUFFER_DESC cb{}; cb.ByteWidth = 64; cb.Usage = D3D11_USAGE_DEFAULT; cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    g_dev->CreateBuffer(&cb, nullptr, &g_cb);
    D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
    g_dev->CreateSamplerState(&sd, &g_linear);
    D3D11_RASTERIZER_DESC rd{}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    g_dev->CreateRasterizerState(&rd, &g_noCull);
    D3D11_BLEND_DESC bd{}; auto& rt = bd.RenderTarget[0];
    rt.BlendEnable = TRUE; rt.SrcBlend = D3D11_BLEND_SRC_ALPHA; rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA; rt.BlendOp = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ONE; rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; rt.BlendOpAlpha = D3D11_BLEND_OP_ADD; rt.RenderTargetWriteMask = 15;
    g_dev->CreateBlendState(&bd, &g_straight);
    rt.SrcBlend = D3D11_BLEND_ONE; g_dev->CreateBlendState(&bd, &g_premul);
    return g_vs && g_ps && g_cb && g_linear && g_noCull && g_straight && g_premul;
}

static bool MakeSwap(Swap& s, int w, int h, uint64_t usage) {
    XrSwapchainCreateInfo c{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    c.usageFlags = usage; c.format = g_format; c.sampleCount = 1; c.width = w; c.height = h;
    c.faceCount = c.arraySize = c.mipCount = 1;
    XRCHECK(p_createSwap(g_sess, &c, &s.handle));
    uint32_t ic = 0;
    XRCHECK(p_enumImages(s.handle, 0, &ic, nullptr));
    s.images.assign(ic, XrSwapchainImageD3D11KHR{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
    XRCHECK(p_enumImages(s.handle, ic, &ic, (XrSwapchainImageBaseHeader*)s.images.data()));
    s.rtv.assign(ic, nullptr); s.w = w; s.h = h;
    return true;
}

static bool CreateSlots() {
    for (auto& s : g_slots) for (int e = 0; e < kTex; e++) {
        D3D11_TEXTURE2D_DESC d{}; d.Width = e < 2 ? g_eyeW : g_panelW; d.Height = e < 2 ? g_eyeH : e == 2 ? g_panelH : g_labelH; d.MipLevels = 1; d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; d.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &s.xrTex[e]))) { Log("XR slot texture failed"); return false; }
        s.xrTex[e]->QueryInterface(__uuidof(IDXGIKeyedMutex), (void**)&s.xrMx[e]);
        IDXGIResource* r = nullptr; s.xrTex[e]->QueryInterface(__uuidof(IDXGIResource), (void**)&r);
        if (r) { r->GetSharedHandle(&s.share[e]); r->Release(); }
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{}; sv.Format = g_format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels = 1;
        g_dev->CreateShaderResourceView(s.xrTex[e], &sv, &s.srv[e]);
        if (!s.xrMx[e] || !s.share[e] || !s.srv[e]) { Log("XR slot setup failed"); return false; }
    }
    g_slotsReady = true;
    Log("XR ring of %d shared frames ready: eyes %dx%d, flat panel %dx%d", kSlots, g_eyeW, g_eyeH, g_panelW, g_panelH);
    return true;
}

// ------------------------------------------------------------------------------------------------ add-ons and runtime
static std::string ReadText(const char* path) {
    std::string t; FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") == 0 && f) { char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) t.append(b, n); fclose(f); }
    return t;
}
static std::string JsonString(const std::string& text, const char* key) {
    std::string k = std::string("\"") + key + "\"";
    size_t at = text.find(k); if (at == std::string::npos) return "";
    at = text.find(':', at + k.size()); if (at == std::string::npos) return "";
    at = text.find('"', at); if (at == std::string::npos) return "";
    std::string out;
    for (size_t i = at + 1; i < text.size(); i++) { char c = text[i]; if (c == '\\' && i + 1 < text.size()) { out += text[++i]; continue; } if (c == '"') return out; out += c; }
    return "";
}
static std::vector<std::string> g_offSwitches; static std::string g_offNames, g_stuckNames;
static void ListLayers(HKEY root, const char* rootName) {
    HKEY key;
    if (RegOpenKeyExA(root, "SOFTWARE\\Khronos\\OpenXR\\1\\ApiLayers\\Implicit", 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) return;
    for (DWORD i = 0;; i++) {
        char manifest[1024]; DWORD nl = sizeof manifest, type = 0, data = 0, dl = sizeof data;
        LONG r = RegEnumValueA(key, i, manifest, &nl, nullptr, &type, (BYTE*)&data, &dl);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) continue;
        if (type == REG_DWORD && data != 0) { Log("XR add-on %s (%s): switched off in Windows", manifest, rootName); continue; }
        std::string text = ReadText(manifest);
        std::string name = JsonString(text, "name"), lib = JsonString(text, "library_path"), off = JsonString(text, "disable_environment");
        Log("XR add-on %s (%s): %s, off switch %s", name.c_str(), rootName, lib.c_str(), off.empty() ? "none" : off.c_str());
        if (!off.empty()) { g_offSwitches.push_back(off); g_offNames += (g_offNames.empty() ? "" : ", ") + name; }
        else g_stuckNames += (g_stuckNames.empty() ? "" : ", ") + name;
    }
    RegCloseKey(key);
}

// Which way the flat panels go out. Auto: Virtual Desktop draws them into the eye pictures, all else quads.
static void PickLayer() {
    if (!g_runtimeKnown) return;
    int pic = g_picture, use = pic == 1 ? 1 : pic == 2 ? 0 : g_isVD ? 1 : 0;
    if (g_layerInUse.exchange(use) != use) Log("XR PANELS picture %s: flat panels are %s", pic == 1 ? "Steady" : pic == 2 ? "Panel" : "Auto", use ? "drawn into the eye pictures (projection layer)" : "quad layers");
}
void SetPicture(int choice) { if (g_picture.exchange(choice) != choice) PickLayer(); }

static bool StartXr() {
    g_offSwitches.clear(); g_offNames.clear(); g_stuckNames.clear();
    ListLayers(HKEY_LOCAL_MACHINE, "HKLM"); ListLayers(HKEY_CURRENT_USER, "HKCU");
    char rt[1024]; DWORD rs = sizeof rt;
    if (GetEnvironmentVariableA("XR_RUNTIME_JSON", rt, sizeof rt) > 0) Log("XR runtime manifest (XR_RUNTIME_JSON) %s", rt);
    else if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Khronos\\OpenXR\\1", "ActiveRuntime", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, rt, &rs) == ERROR_SUCCESS) Log("XR runtime manifest %s", rt);
    else Log("XR no active OpenXR runtime set in Windows");

    char path[MAX_PATH]; HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&StartXr, &self);
    GetModuleFileNameA(self, path, MAX_PATH);
    *(strrchr(path, '\\') + 1) = 0; strcat_s(path, LabFail("loader") ? "openxr_loader_missing.dll" : "openxr_loader.dll");
    if (LabFail("runtime") || LabFail("rescue")) SetEnvironmentVariableA("XR_RUNTIME_JSON", "C:\\no_such_runtime.json");
    g_loader = LoadLibraryA(path);
    if (!g_loader) { Log("XR could not load %s, error %lu", path, GetLastError()); g_lastError = kNoLoader; return false; }
    g_gipa = (PFN_xrGetInstanceProcAddr)GetProcAddress(g_loader, "xrGetInstanceProcAddr");
    if (!g_gipa) return false;

    PFN_xrCreateInstance createInstance; if (!GetFn("xrCreateInstance", createInstance)) return false;
    const char* exts[] = {XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
    XrInstanceCreateInfo ici{XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy_s(ici.applicationInfo.applicationName, "No Rest for the Wicked VR");
    ici.applicationInfo.applicationVersion = 1;
    strcpy_s(ici.applicationInfo.engineName, "WickedVR");
    ici.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    ici.enabledExtensionCount = 1; ici.enabledExtensionNames = exts;
    XrResult created = createInstance(&ici, &g_inst);
    if (created == XR_ERROR_RUNTIME_UNAVAILABLE) {
        // -51: no OpenXR runtime set, or a broken one. Use SteamVR's for this game only, if it is installed (Ori VR 1.2).
        // Nothing in Windows changes; a runtime that starts normally is never overridden.
        char base[MAX_PATH]; DWORD sz = sizeof base; std::string steam;
        if (RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath", RRF_RT_REG_SZ, nullptr, base, &sz) == ERROR_SUCCESS) {
            steam = std::string(base) + "\\steamapps\\common\\SteamVR\\steamxr_win64.json";
            for (auto& c : steam) if (c == '/') c = '\\';
        }
        if (!LabFail("runtime") && !steam.empty() && GetFileAttributesA(steam.c_str()) != INVALID_FILE_ATTRIBUTES) {
            Log("XR runtime unavailable (-51): using SteamVR for this game only: %s", steam.c_str());
            SetEnvironmentVariableA("XR_RUNTIME_JSON", steam.c_str());
            created = createInstance(&ici, &g_inst);
        } else Log("XR runtime unavailable (-51) and no SteamVR runtime found to use instead");
    }
    if (created == XR_ERROR_FILE_ACCESS_ERROR && !g_offSwitches.empty()) {
        // -32: an add-on (API layer) refused to load. Try once more with every add-on that has an off switch switched
        // off for this game only (as in Ori VR 1.2.2).
        Log("XR could not load an add-on (-32). Trying again with these switched off for this game only: %s", g_offNames.c_str());
        for (auto& v : g_offSwitches) SetEnvironmentVariableA(v.c_str(), "1");
        created = createInstance(&ici, &g_inst);
        Log(XR_SUCCEEDED(created) ? "XR started with those add-ons switched off" : "XR still failing with those add-ons off: %d", (int)created);
    }
    XRCHECK(created);
    PFN_xrGetInstanceProperties props;
    if (GetFn("xrGetInstanceProperties", props)) {
        XrInstanceProperties ip{XR_TYPE_INSTANCE_PROPERTIES};
        if (XR_SUCCEEDED(props(g_inst, &ip))) { strcpy_s(g_runtime, ip.runtimeName); Log("XR runtime %s %u.%u.%u", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion), XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion)); }
    }
    PFN_xrGetSystem getSystem; if (!GetFn("xrGetSystem", getSystem)) return false;
    XrSystemGetInfo sgi{XR_TYPE_SYSTEM_GET_INFO}; sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (LabFail("headset")) { g_lastError = XR_ERROR_FORM_FACTOR_UNAVAILABLE; return false; }
    XRCHECK(getSystem(g_inst, &sgi, &g_sys));
    PFN_xrGetSystemProperties sysProps;
    if (GetFn("xrGetSystemProperties", sysProps)) {
        XrSystemProperties sp{XR_TYPE_SYSTEM_PROPERTIES};
        if (XR_SUCCEEDED(sysProps(g_inst, g_sys, &sp))) { strcpy_s(g_headset, sp.systemName); Log("XR headset %s, vendor %u", sp.systemName, sp.vendorId); }
    }
    PFN_xrEnumerateViewConfigurationViews enumViews;
    if (GetFn("xrEnumerateViewConfigurationViews", enumViews)) {
        XrViewConfigurationView v[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
        uint32_t vc = 0;
        if (XR_SUCCEEDED(enumViews(g_inst, g_sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &vc, v))) {
            g_recW = (int)v[0].recommendedImageRectWidth; g_recH = (int)v[0].recommendedImageRectHeight;
            g_maxW = (int)v[0].maxImageRectWidth; g_maxH = (int)v[0].maxImageRectHeight;
            Log("XR headset recommends %dx%d per eye (largest %ux%u)", (int)g_recW, (int)g_recH, v[0].maxImageRectWidth, v[0].maxImageRectHeight);
        }
    }
    {   // Exactly the headset's recommended eye picture times the Resolution setting, even numbers, within its limits.
        float k = g_resolution, big = (float)max((int)g_recW, (int)g_recH);
        if (big * k > 8192) k = 8192 / big;
        g_eyeW = min((int)(g_recW * k + 0.5f), g_maxW) & ~1; g_eyeH = min((int)(g_recH * k + 0.5f), g_maxH) & ~1;
        Log("RENDERSIZE eye picture %dx%d, headset asks %dx%d x resolution %.2f: ratio %.3f of the wanted pixels", g_eyeW, g_eyeH, (int)g_recW, (int)g_recH, g_resolution,
            (double)g_eyeW * g_eyeH / ((double)g_recW * g_recH * g_resolution * g_resolution));
    }
    PFN_xrGetD3D11GraphicsRequirementsKHR req11; if (!GetFn("xrGetD3D11GraphicsRequirementsKHR", req11)) return false;
    XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
    XRCHECK(req11(g_inst, g_sys, &req));
    if (!CreateDeviceForRuntime(req.adapterLuid)) return false;
    PFN_xrCreateSession createSession; if (!GetFn("xrCreateSession", createSession)) return false;
    XrGraphicsBindingD3D11KHR bind{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR}; bind.device = g_dev;
    XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO}; sci.next = &bind; sci.systemId = g_sys;
    XRCHECK(createSession(g_inst, &sci, &g_sess));
    if (!GetFn("xrCreateReferenceSpace", p_createSpace)) return false;
    XrReferenceSpaceCreateInfo rsci{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL; rsci.poseInReferenceSpace.orientation.w = 1;
    XRCHECK(p_createSpace(g_sess, &rsci, &g_space));
    PFN_xrEnumerateSwapchainFormats enumFormats; if (!GetFn("xrEnumerateSwapchainFormats", enumFormats)) return false;
    uint32_t n = 0; XRCHECK(enumFormats(g_sess, 0, &n, nullptr));
    std::vector<int64_t> formats(n); XRCHECK(enumFormats(g_sess, n, &n, formats.data()));
    for (auto f : formats) if (f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) g_format = f;
    if (!g_format) for (auto f : formats) if (f == DXGI_FORMAT_R8G8B8A8_UNORM) g_format = f;
    if (!g_format) { Log("XR the runtime offers no RGBA8 swapchain format"); return false; }
    if (!GetFn("xrCreateSwapchain", p_createSwap) || !GetFn("xrEnumerateSwapchainImages", p_enumImages) || !GetFn("xrDestroySwapchain", p_destroySwap) ||
        !GetFn("xrPollEvent", p_poll) || !GetFn("xrBeginSession", p_beginSession) || !GetFn("xrEndSession", p_endSession) ||
        !GetFn("xrWaitFrame", p_waitFrame) || !GetFn("xrBeginFrame", p_beginFrame) || !GetFn("xrEndFrame", p_endFrame) ||
        !GetFn("xrLocateViews", p_locate) || !GetFn("xrLocateSpace", p_locateSpace) || !GetFn("xrAcquireSwapchainImage", p_acquire) ||
        !GetFn("xrWaitSwapchainImage", p_waitImage) || !GetFn("xrReleaseSwapchainImage", p_release) ||
        !GetFn("xrDestroySession", p_destroySession) || !GetFn("xrDestroyInstance", p_destroyInstance)) return false;
    const uint64_t use = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    if (!CompileShaders()) return false;
    for (auto& s : g_proj) if (!MakeSwap(s, g_eyeW, g_eyeH, use)) return false;
    if (!MakeSwap(g_panelSwap, g_panelW, g_panelH, use) || !MakeSwap(g_labelSwap, g_panelW, g_labelH, use) || !MakeSwap(g_menuSwap, MenuPixelsW(), MenuPixelsH(), use)) return false;
    g_isVD = strstr(g_runtime, "VirtualDesktop") || strstr(g_runtime, "Virtual Desktop");
    g_runtimeKnown = true; Log("XR PANELS runtime \"%s\", headset \"%s\": Auto means %s, swapchain format %d", g_runtime, g_headset, g_isVD ? "Steady" : "Panel", (int)g_format);
    PickLayer();
    return CreateSlots();
}

// ------------------------------------------------------------------------------------------------ maths
struct V3 { float x, y, z; };
static V3 Rotate(const float q[4], V3 v) {
    V3 t{2 * (q[1] * v.z - q[2] * v.y), 2 * (q[2] * v.x - q[0] * v.z), 2 * (q[0] * v.y - q[1] * v.x)};
    return {v.x + q[3] * t.x + (q[1] * t.z - q[2] * t.y), v.y + q[3] * t.y + (q[2] * t.x - q[0] * t.z), v.z + q[3] * t.z + (q[0] * t.y - q[1] * t.x)};
}
static void QMul(const float a[4], const float b[4], float o[4]) {
    float r[4] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                  a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    memcpy(o, r, sizeof r);
}
static float g_viewPoint[3] = {0, 0, 0}, g_viewTurn[4] = {0, 0, 0, 1};  // recenter point and yaw (xyzw)
static uint32_t g_recenters = 0;

static void DoRecenter(const XrView* v) {
    float p[3] = {(v[0].pose.position.x + v[1].pose.position.x) * 0.5f, (v[0].pose.position.y + v[1].pose.position.y) * 0.5f, (v[0].pose.position.z + v[1].pose.position.z) * 0.5f};
    const XrQuaternionf& q = v[0].pose.orientation;
    float qq[4] = {q.x, q.y, q.z, q.w};
    V3 fwd = Rotate(qq, {0, 0, -1});
    if (fwd.x * fwd.x + fwd.z * fwd.z < 0.01f) { V3 up = Rotate(qq, {0, 1, 0}); fwd = fwd.y < 0 ? up : V3{-up.x, 0, -up.z}; }  // looking straight down or up
    float yaw = atan2f(-fwd.x, -fwd.z);
    g_viewTurn[0] = 0; g_viewTurn[1] = sinf(yaw * 0.5f); g_viewTurn[2] = 0; g_viewTurn[3] = cosf(yaw * 0.5f);
    memcpy(g_viewPoint, p, sizeof p);
    g_recenters++;
    Log("RECENTER (%s) head at (%.3f, %.3f, %.3f) facing %.1f deg", g_recenterWhy.load(), p[0], p[1], p[2], yaw * 57.2958f);
}
struct RoomRect { float pose[7]; float size[2]; };
static RoomRect ToRoom(const PanelPose& p, float aspect) {
    RoomRect r; V3 w = Rotate(g_viewTurn, {p.at[0], p.at[1], p.at[2]});
    r.pose[0] = g_viewPoint[0] + w.x; r.pose[1] = g_viewPoint[1] + w.y; r.pose[2] = g_viewPoint[2] + w.z;
    QMul(g_viewTurn, p.turn, r.pose + 3);
    r.size[0] = p.width; r.size[1] = p.width * aspect;
    return r;
}
// A room rectangle's corners in the eye's clip space: room -> eye -> lens.
static void Corners(const RoomRect& rr, const float* eye, const float* fov, float out[16]) {
    float inv[4] = {-eye[3], -eye[4], -eye[5], eye[6]};
    float hw = rr.size[0] * 0.5f, hh = rr.size[1] * 0.5f;
    const V3 local[4] = {{-hw, hh, 0}, {hw, hh, 0}, {-hw, -hh, 0}, {hw, -hh, 0}};
    float l = tanf(fov[0]), r = tanf(fov[1]), u = tanf(fov[2]), d = tanf(fov[3]);
    const float n = 0.05f, f = 100.0f;
    for (int i = 0; i < 4; i++) {
        V3 w = Rotate(rr.pose + 3, local[i]);
        V3 v = Rotate(inv, {rr.pose[0] + w.x - eye[0], rr.pose[1] + w.y - eye[1], rr.pose[2] + w.z - eye[2]});
        out[i * 4 + 0] = (2 * v.x + (l + r) * v.z) / (r - l);
        out[i * 4 + 1] = (2 * v.y + (u + d) * v.z) / (u - d);
        out[i * 4 + 2] = (f / (f - n)) * -v.z - f * n / (f - n);
        out[i * 4 + 3] = -v.z;
    }
}

// ------------------------------------------------------------------------------------------------ game side (render thread)
static std::mutex g_pendMx;
static std::deque<Frame> g_pending;
void QueueFrame(const Frame& f) {
    { std::lock_guard<std::mutex> lk(g_pendMx); if (g_pending.size() > 4) g_pending.pop_front(); g_pending.push_back(f); }
    std::lock_guard<std::mutex> sl(g_statMx); g_stats.queued++;
}
static ID3D11Device* g_gameDev; static ID3D11DeviceContext* g_gameCtx; static ID3D11DeviceContext1* g_gameCtx1;
static ID3DDeviceContextState* g_ownState; static bool g_gameBad = false;
static ID3D11VertexShader* g_gVs; static ID3D11PixelShader* g_gPs; static ID3D11Buffer* g_gCb; static ID3D11SamplerState* g_gLinear; static ID3D11RasterizerState* g_gNoCull;
static bool g_eyesSincePresent = false; static ID3D11Texture2D* g_lastEye;

static bool GameSide(ID3D11DeviceChild* any) {
    if (g_gameDev) return !g_gameBad;
    any->GetDevice(&g_gameDev); g_gameDev->GetImmediateContext(&g_gameCtx); g_gameBad = true;
    for (auto& s : g_slots) for (int e = 0; e < kTex; e++) {
        if (FAILED(g_gameDev->OpenSharedResource(s.share[e], __uuidof(ID3D11Texture2D), (void**)&s.gameTex[e]))) { Log("XR game side could not open a shared slot"); return false; }
        s.gameTex[e]->QueryInterface(__uuidof(IDXGIKeyedMutex), (void**)&s.gameMx[e]);
        D3D11_RENDER_TARGET_VIEW_DESC rv{}; rv.Format = e >= 2 ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM; rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        if (FAILED(g_gameDev->CreateRenderTargetView(s.gameTex[e], &rv, &s.gameRtv[e]))) { Log("XR game side slot target failed"); return false; }
    }
    g_gameDev->CreateVertexShader(g_fullVs->GetBufferPointer(), g_fullVs->GetBufferSize(), nullptr, &g_gVs);
    g_gameDev->CreatePixelShader(g_fullPs->GetBufferPointer(), g_fullPs->GetBufferSize(), nullptr, &g_gPs);
    D3D11_BUFFER_DESC cb{}; cb.ByteWidth = 32; cb.Usage = D3D11_USAGE_DEFAULT; cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER; g_gameDev->CreateBuffer(&cb, nullptr, &g_gCb);
    D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
    g_gameDev->CreateSamplerState(&sd, &g_gLinear);
    D3D11_RASTERIZER_DESC rd{}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; g_gameDev->CreateRasterizerState(&rd, &g_gNoCull);
    // Our draws run in their own D3D11 state block, so the engine's state is exactly as it left it.
    ID3D11Device1* d1 = nullptr; g_gameDev->QueryInterface(__uuidof(ID3D11Device1), (void**)&d1); g_gameCtx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&g_gameCtx1);
    if (d1) {
        D3D_FEATURE_LEVEL fl = g_gameDev->GetFeatureLevel(), got;
        UINT flags = (g_gameDev->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0;
        d1->CreateDeviceContextState(flags, &fl, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device1), &got, &g_ownState); d1->Release();
    }
    g_gameBad = !g_gVs || !g_gPs || !g_gCb || !g_gLinear || !g_gNoCull || !g_gameCtx1 || !g_ownState;
    Log("XR game side %s", g_gameBad ? "FAILED: drawing helpers missing" : "opened the shared ring on the game's device");
    return !g_gameBad;
}
// Shader views of the game's textures, by texture; each entry keeps its texture alive until it is replaced.
static ID3D11ShaderResourceView* ViewOf(ID3D11Texture2D* t) {
    static struct { ID3D11Texture2D* t; ID3D11ShaderResourceView* v; } cache[8]; static int next = 0;
    for (auto& c : cache) if (c.t == t) return c.v;
    D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{}; sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels = 1;
    sv.Format = d.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS ? DXGI_FORMAT_R8G8B8A8_UNORM : d.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS ? DXGI_FORMAT_B8G8R8A8_UNORM : d.Format;
    ID3D11ShaderResourceView* v = nullptr; HRESULT hr = g_gameDev->CreateShaderResourceView(t, &sv, &v);
    static int said = 0; if (said++ < 8) Log("XR game texture %ux%u format %d view %s", d.Width, d.Height, (int)d.Format, SUCCEEDED(hr) ? "ok" : "FAILED");
    if (FAILED(hr)) return nullptr;
    auto& c = cache[next++ % 8]; if (c.v) c.v->Release(); if (c.t) c.t->Release();
    c.t = t; t->AddRef(); c.v = v; return v;
}
static void GameDraw(ID3D11RenderTargetView* out, int w, int h, ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b, float mode, const float* uv) {
    ID3DDeviceContextState* was = nullptr; g_gameCtx1->SwapDeviceContextState(g_ownState, &was);
    float p[8] = {uv ? uv[0] : 1, uv ? uv[1] : 1, uv ? uv[2] : 0, uv ? uv[3] : 0, mode, 0, 0, 0};
    g_gameCtx->UpdateSubresource(g_gCb, 0, nullptr, p, 0, 0);
    D3D11_VIEWPORT vp{0, 0, (float)w, (float)h, 0, 1}; g_gameCtx->RSSetViewports(1, &vp); g_gameCtx->RSSetState(g_gNoCull);
    g_gameCtx->OMSetRenderTargets(1, &out, nullptr); g_gameCtx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    g_gameCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); g_gameCtx->IASetInputLayout(nullptr);
    g_gameCtx->VSSetShader(g_gVs, nullptr, 0); g_gameCtx->PSSetShader(g_gPs, nullptr, 0); g_gameCtx->PSSetConstantBuffers(0, 1, &g_gCb);
    g_gameCtx->PSSetSamplers(0, 1, &g_gLinear); ID3D11ShaderResourceView* s[2] = {a, b}; g_gameCtx->PSSetShaderResources(0, 2, s);
    g_gameCtx->Draw(3, 0);
    ID3D11ShaderResourceView* no[2] = {}; g_gameCtx->PSSetShaderResources(0, 2, no); ID3D11RenderTargetView* none = nullptr; g_gameCtx->OMSetRenderTargets(1, &none, nullptr);
    g_gameCtx1->SwapDeviceContextState(was, nullptr); if (was) was->Release();
}
// A slot for the game side to write, oldest first. Never waits: tries each free one in turn.
static Slot* GameSlot() {
    Slot* order[kSlots]; int n = 0;
    for (auto& s : g_slots) if (!s.xrHolds) order[n++] = &s;
    std::sort(order, order + n, [](Slot* a, Slot* b) { return a->seq < b->seq; });
    static uint32_t stuck = 0;
    for (int i = 0; i < n; i++) if (TakeAll(order[i]->gameMx, 0)) { if (stuck >= 240) Log("XR RING moving again after %u frames", stuck); stuck = 0; return order[i]; }
    if (++stuck == 240) { Log("XR RING STUCK: no free slot for 240 frames (%d not held by the XR side)", n); for (int i = 0; i < kSlots; i++) Log("XR RING slot %d seq %llu xr holds %d", i, (unsigned long long)g_slots[i].seq.load(), (int)g_slots[i].xrHolds.load()); }
    std::lock_guard<std::mutex> sl(g_statMx); if (n) g_stats.skippedBusy++; else g_stats.skippedNoSlots++;
    return nullptr;
}
static void GameDone(Slot* s, double t0) {
    s->seq = ++g_seq; GiveAll(s->gameMx, 1);
    SetEvent(g_frameReady);
    double ms = Ms() - t0; std::lock_guard<std::mutex> sl(g_statMx); if (s->world) g_stats.copied++; else g_stats.windows++; if (ms > g_stats.copyMsMax) g_stats.copyMsMax = ms;
}
static void __stdcall OnRenderEvent(int) {
    Frame p;
    { std::lock_guard<std::mutex> lk(g_pendMx); if (g_pending.empty()) return; p = g_pending.front(); g_pending.pop_front(); }
    if (!g_slotsReady || !p.eye[0] || !p.eye[1]) return;
    double t0 = Ms();
    if (!GameSide((ID3D11Texture2D*)p.eye[0])) return;
    g_eyesSincePresent = true;
    ID3D11Texture2D* e0 = (ID3D11Texture2D*)p.eye[0]; if (g_lastEye != e0) { if (g_lastEye) g_lastEye->Release(); g_lastEye = e0; e0->AddRef(); }
    // Unity keeps its own textures upside down: every picture is turned over on its way into the ring.
    static const float flip[4] = {1, -1, 0, 1};
    ID3D11ShaderResourceView* ev[2] = {ViewOf((ID3D11Texture2D*)p.eye[0]), ViewOf((ID3D11Texture2D*)p.eye[1])}; if (!ev[0] || !ev[1]) return;
    Slot* s = GameSlot(); if (!s) return;
    for (int e = 0; e < 2; e++) GameDraw(s->gameRtv[e], g_eyeW, g_eyeH, ev[e], nullptr, 2, flip);
    s->hud = s->labels = false;
    if (p.hudBlack && p.hudWhite) {
        ID3D11ShaderResourceView *b = ViewOf((ID3D11Texture2D*)p.hudBlack), *w = ViewOf((ID3D11Texture2D*)p.hudWhite);
        if (b && w) { 
            static const float middle[4] = {1 / kHudWide, -1, kHudLeft / kHudWide, 1}, right[4] = {1 / kHudWide, -1, kLabelLeft / kHudWide, 1};
            GameDraw(s->gameRtv[2], g_panelW, g_panelH, b, w, p.solidHud ? 0.25f : 0.f, middle); s->hud = true;
            if (p.labels) { GameDraw(s->gameRtv[3], g_panelW, g_labelH, b, w, 0, right); s->labels = true; s->labelsAt = p.labelsAt; }
        }
    }
    s->world = true; s->views = p.views; s->frame = p.frameNo;
    GameDone(s, t0);
}
void* RenderEventFunc() { return (void*)&OnRenderEvent; }

void OnPresent(IDXGISwapChain* sc) {
    bool eyes = g_eyesSincePresent; g_eyesSincePresent = false;
    if (!g_slotsReady || g_state != Running) return;
    ID3D11Texture2D* bb = nullptr; if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb)) || !bb) return;
    if (GameSide(bb)) {
        D3D11_TEXTURE2D_DESC d; bb->GetDesc(&d);
        if (eyes) {  // the monitor shows the left eye, cropped to the window's shape
            D3D11_RENDER_TARGET_VIEW_DESC rv{}; rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            rv.Format = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || d.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS ? DXGI_FORMAT_R8G8B8A8_UNORM : d.Format;
            ID3D11RenderTargetView* out = nullptr; if (FAILED(g_gameDev->CreateRenderTargetView(bb, &rv, &out))) { rv.Format = d.Format; g_gameDev->CreateRenderTargetView(bb, &rv, &out); }
            ID3D11ShaderResourceView* v = g_lastEye ? ViewOf(g_lastEye) : nullptr;
            if (out && v) {
                float eyeA = (float)g_eyeW / g_eyeH, winA = (float)d.Width / d.Height, uv[4] = {1, 1, 0, 0};
                if (winA > eyeA) { uv[1] = eyeA / winA; uv[3] = (1 - uv[1]) * 0.5f; } else { uv[0] = winA / eyeA; uv[2] = (1 - uv[0]) * 0.5f; }
                uv[3] = 1 - uv[3]; uv[1] = -uv[1];
                GameDraw(out, d.Width, d.Height, v, nullptr, 2, uv);
            }
            if (out) out->Release();
        } else {
            double t0 = Ms(); static ID3D11Texture2D* copy; static D3D11_TEXTURE2D_DESC was;
            if (!copy || was.Width != d.Width || was.Height != d.Height || was.Format != d.Format) {
                if (copy) { copy->Release(); copy = nullptr; }
                was = d; D3D11_TEXTURE2D_DESC c = d; c.BindFlags = D3D11_BIND_SHADER_RESOURCE; c.MiscFlags = 0; c.CPUAccessFlags = 0; c.Usage = D3D11_USAGE_DEFAULT; c.MipLevels = c.ArraySize = 1; c.SampleDesc = {1, 0};
                if (c.Format == DXGI_FORMAT_R8G8B8A8_UNORM || c.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) c.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
                g_gameDev->CreateTexture2D(&c, nullptr, &copy);
                Log("XR video window source %ux%u format %d", d.Width, d.Height, (int)d.Format);
            }
            ID3D11ShaderResourceView* v = copy ? ViewOf(copy) : nullptr; Slot* s = v ? GameSlot() : nullptr;
            if (s) {
                if (d.SampleDesc.Count > 1) g_gameCtx->ResolveSubresource(copy, 0, bb, 0, d.Format); else g_gameCtx->CopyResource(copy, bb);
                GameDraw(s->gameRtv[2], g_panelW, g_panelH, v, nullptr, 1, nullptr);
                s->world = false; s->hud = true; s->labels = false; GetViews(&s->views); GameDone(s, t0);
            }
        }
    }
    bb->Release();
}

// ------------------------------------------------------------------------------------------------ XR thread
static Slot* g_shown = nullptr;
// The newest written slot; older ones go straight back to the game side.
static bool TakeNewest() {
    Slot* newest = nullptr;
    for (auto& s : g_slots) if (s.seq && !s.xrHolds && (!g_shown || s.seq > g_shown->seq) && (!newest || s.seq > newest->seq)) newest = &s;
    for (auto& s : g_slots) {
        if (&s == newest || &s == g_shown || !s.seq || s.xrHolds) continue;
        if (TakeAll(s.xrMx, 1)) { s.seq = 0; GiveAll(s.xrMx, 0); std::lock_guard<std::mutex> sl(g_statMx); g_stats.dropped++; }
    }
    if (!newest || !TakeAll(newest->xrMx, 1)) return false;
    newest->xrHolds = true;
    if (g_shown) { GiveAll(g_shown->xrMx, 0); g_shown->xrHolds = false; }
    g_shown = newest;
    return true;
}
static void DrawRect(ID3D11ShaderResourceView* srv, const RoomRect& r, int e, const Views& v, ID3D11BlendState* blend) {
    float c[16]; Corners(r, v.pose[e], v.fov[e], c);
    g_ctx->UpdateSubresource(g_cb, 0, nullptr, c, 0, 0);
    g_ctx->OMSetBlendState(blend, nullptr, 0xffffffff);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    g_ctx->VSSetShader(g_vs, nullptr, 0); g_ctx->VSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetShader(g_ps, nullptr, 0); g_ctx->PSSetSamplers(0, 1, &g_linear); g_ctx->PSSetShaderResources(0, 1, &srv);
    g_ctx->Draw(4, 0);
    ID3D11ShaderResourceView* no = nullptr; g_ctx->PSSetShaderResources(0, 1, &no);
}
struct Scene { bool panel = false, labels = false, menu = false; RoomRect panelAt{}, labelsAt{}, menuAt{}; ID3D11ShaderResourceView* menuSrv = nullptr; };
static void DrawPanels(ID3D11RenderTargetView* rtv, int e, const Views& v, const Scene& sc) {
    D3D11_VIEWPORT vp{0, 0, (float)g_eyeW, (float)g_eyeH, 0, 1};
    g_ctx->RSSetViewports(1, &vp); g_ctx->RSSetState(g_noCull); g_ctx->IASetInputLayout(nullptr);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr); g_ctx->OMSetDepthStencilState(nullptr, 0);
    if (sc.labels) DrawRect(g_shown->srv[3], sc.labelsAt, e, v, g_premul);
    if (sc.panel) DrawRect(g_shown->srv[2], sc.panelAt, e, v, g_premul);
    if (sc.menu) DrawRect(sc.menuSrv, sc.menuAt, e, v, g_straight);
    ID3D11RenderTargetView* none = nullptr; g_ctx->OMSetRenderTargets(1, &none, nullptr); g_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
}
static ID3D11RenderTargetView* MakeRtv(ID3D11Texture2D* t) {
    D3D11_RENDER_TARGET_VIEW_DESC rv{}; rv.Format = (DXGI_FORMAT)g_format; rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    ID3D11RenderTargetView* o = nullptr; g_dev->CreateRenderTargetView(t, &rv, &o); return o;
}
static bool Acquire(Swap& s, uint32_t& idx) {
    if (XR_FAILED(p_acquire(s.handle, nullptr, &idx))) return false;
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout = 100000000;
    if (XR_FAILED(p_waitImage(s.handle, &wi))) { p_release(s.handle, nullptr); return false; }
    return true;
}
static bool SendEye(int e, const Scene& sc, bool drawPanels, XrCompositionLayerProjectionView& out) {
    Swap& s = g_proj[e]; uint32_t idx = 0; if (!Acquire(s, idx)) return false;
    const Views& v = g_shown->views;
    if (!s.rtv[idx]) s.rtv[idx] = MakeRtv(s.images[idx].texture);
    if (g_shown->world) g_ctx->CopyResource(s.images[idx].texture, g_shown->xrTex[e]);
    else { float black[4] = {0, 0, 0, 1}; g_ctx->ClearRenderTargetView(s.rtv[idx], black); }
    if (drawPanels) DrawPanels(s.rtv[idx], e, v, sc);
    p_release(s.handle, nullptr);
    out = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};  // the pose and lens this picture was drawn with
    out.pose.position = {v.pose[e][0], v.pose[e][1], v.pose[e][2]}; out.pose.orientation = {v.pose[e][3], v.pose[e][4], v.pose[e][5], v.pose[e][6]};
    out.fov = {v.fov[e][0], v.fov[e][1], v.fov[e][2], v.fov[e][3]};
    out.subImage.swapchain = s.handle; out.subImage.imageRect.extent = {s.w, s.h};
    return true;
}
static bool SendQuad(Swap& s, ID3D11Texture2D* tex, const RoomRect& r, bool straight, XrCompositionLayerQuad& q) {
    uint32_t idx = 0; if (!tex || !Acquire(s, idx)) return false;
    g_ctx->CopyResource(s.images[idx].texture, tex);
    p_release(s.handle, nullptr);
    q = {XR_TYPE_COMPOSITION_LAYER_QUAD};
    q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | (straight ? XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT : 0);
    q.space = g_space; q.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    q.subImage.swapchain = s.handle; q.subImage.imageRect.extent = {s.w, s.h};
    q.pose.position = {r.pose[0], r.pose[1], r.pose[2]}; q.pose.orientation = {r.pose[3], r.pose[4], r.pose[5], r.pose[6]};
    q.size = {r.size[0], r.size[1]};
    return true;
}

// ---- snapshots: what the headset gets, panels included, as JPG. Read back here, written on a worker thread.
static std::mutex g_shotMx; static std::string g_shotDir, g_shotName;
void RequestSnapshot(const char* folder, const char* name) { std::lock_guard<std::mutex> lk(g_shotMx); g_shotDir = folder; g_shotName = name; }
struct Pixels { int w = 0, h = 0; std::vector<uint8_t> bgr; };
static bool ReadBack(ID3D11Texture2D* t, int w, int h, Pixels& p, int x0, int fullW, int y0 = 0, int fullH = 0) {
    D3D11_TEXTURE2D_DESC d; t->GetDesc(&d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr; if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &st))) return false;
    g_ctx->CopyResource(st, t); D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) { st->Release(); return false; }
    if (p.bgr.empty()) { p.w = fullW; p.h = fullH ? fullH : h; p.bgr.resize((size_t)fullW * p.h * 3); }
    for (int y = 0; y < h; y++) { const uint8_t* s = (uint8_t*)m.pData + (size_t)y * m.RowPitch; uint8_t* o = &p.bgr[((size_t)(y + y0) * fullW + x0) * 3]; for (int x = 0; x < w; x++, s += 4, o += 3) { o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; } }
    g_ctx->Unmap(st, 0); st->Release(); return true;
}
static bool WriteJpg(const std::wstring& path, Pixels& p) {
    bool ok = false; HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* f = nullptr; IWICStream* st = nullptr; IWICBitmapEncoder* en = nullptr; IWICBitmapFrameEncode* fr = nullptr; IPropertyBag2* pb = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), (void**)&f)) && SUCCEEDED(f->CreateStream(&st)) &&
        SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) && SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &en)) &&
        SUCCEEDED(en->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(en->CreateNewFrame(&fr, &pb))) {
        PROPBAG2 o{}; o.pstrName = (LPOLESTR)L"ImageQuality"; VARIANT v{}; v.vt = VT_R4; v.fltVal = 0.92f; pb->Write(1, &o, &v);
        WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
        ok = SUCCEEDED(fr->Initialize(pb)) && SUCCEEDED(fr->SetSize(p.w, p.h)) && SUCCEEDED(fr->SetPixelFormat(&pf)) && SUCCEEDED(fr->WritePixels(p.h, p.w * 3, (UINT)p.bgr.size(), p.bgr.data())) && SUCCEEDED(fr->Commit()) && SUCCEEDED(en->Commit());
    }
    if (pb) pb->Release(); if (fr) fr->Release(); if (en) en->Release(); if (st) st->Release(); if (f) f->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}
static void TakeShot(const Scene& sc) {
    std::string dir, name; { std::lock_guard<std::mutex> lk(g_shotMx); if (g_shotName.empty()) return; dir = g_shotDir; name = g_shotName; g_shotName.clear(); }
    static ID3D11Texture2D* tmp; static ID3D11RenderTargetView* rtv;
    if (!tmp) { D3D11_TEXTURE2D_DESC d; g_shown->xrTex[0]->GetDesc(&d); d.MiscFlags = 0; g_dev->CreateTexture2D(&d, nullptr, &tmp); if (tmp) rtv = MakeRtv(tmp); }
    if (!rtv) { Log("SNAPSHOT failed: no texture"); return; }
    auto* eyes = new Pixels; auto* ui = new Pixels;
    for (int e = 0; e < 2; e++) {
        if (g_shown->world) g_ctx->CopyResource(tmp, g_shown->xrTex[e]); else { float black[4] = {0, 0, 0, 1}; g_ctx->ClearRenderTargetView(rtv, black); }
        DrawPanels(rtv, e, g_shown->views, sc); ReadBack(tmp, g_eyeW, g_eyeH, *eyes, e * g_eyeW, g_eyeW * 2);
    }
    if (g_shown->hud) ReadBack(g_shown->xrTex[2], g_panelW, g_panelH, *ui, 0, g_panelW, 0, g_panelH + (sc.labels ? g_labelH : 0));
    if (g_shown->hud && sc.labels) ReadBack(g_shown->xrTex[3], g_panelW, g_labelH, *ui, 0, g_panelW, g_panelH);
    uint32_t frame = g_shown->frame; bool world = g_shown->world;
    std::thread([=] {
        std::wstring d(dir.begin(), dir.end()), n(name.begin(), name.end()); CreateDirectoryW(d.c_str(), nullptr);
        bool a = !eyes->bgr.empty() && WriteJpg(d + L"\\" + n + L".jpg", *eyes), b = !ui->bgr.empty() && WriteJpg(d + L"\\" + n + L"_ui.jpg", *ui);
        Log("SNAPSHOT %s.jpg %s, panel picture %s, %s, both eyes from game frame %u", name.c_str(), a ? "written" : "FAILED", b ? "written" : "none", world ? "open world" : "video window", frame);
        if (a) { FILE* f = _wfopen((d + L"\\index.txt").c_str(), L"a"); if (f) { fprintf(f, "%s.jpg\n", name.c_str()); if (b) fprintf(f, "%s_ui.jpg\n", name.c_str()); fclose(f); } }
        delete eyes; delete ui;
    }).detach();
}

// ---- where the panels are this frame
static RoomRect HudRect(const Panels& p, float dt) {
    RoomRect r = ToRoom(p.hud, (float)g_panelH / g_panelW);
    if (p.hudMode != 1) return r;
    // Follows the head: the same distance, eased toward where the head points (yaw and pitch, never roll).
    const Views& v = g_shown->views; static float yaw = 0, pitch = 0; static bool has = false;
    V3 f = Rotate(v.pose[0] + 3, {0, 0, -1}); float y = atan2f(-f.x, -f.z), t = asinf(f.y < -1 ? -1 : f.y > 1 ? 1 : f.y);
    float dy = y - yaw; while (dy > 3.14159265f) dy -= 6.2831853f; while (dy < -3.14159265f) dy += 6.2831853f;
    float k = has ? 1 - expf(-dt / 0.12f) : 1; has = true; yaw += dy * k; pitch += (t - pitch) * k;
    float qy[4] = {0, sinf(yaw / 2), 0, cosf(yaw / 2)}, qx[4] = {sinf(pitch / 2), 0, 0, cosf(pitch / 2)}, q[4]; QMul(qy, qx, q);
    float dist = sqrtf(p.hud.at[0] * p.hud.at[0] + p.hud.at[1] * p.hud.at[1] + p.hud.at[2] * p.hud.at[2]);
    V3 at = Rotate(q, {0, 0, -dist});
    for (int i = 0; i < 3; i++) r.pose[i] = (v.pose[0][i] + v.pose[1][i]) * 0.5f + (i == 0 ? at.x : i == 1 ? at.y : at.z);
    memcpy(r.pose + 3, q, sizeof q);
    return r;
}
static RoomRect g_menuRect; static uint32_t g_menuPlaced = 0, g_menuRecenter = 0;
static void PlaceMenu(const MenuSnapshot& m) {
    if (g_menuPlaced == m.placement && g_menuRecenter == g_recenters) return;
    const char* why = g_menuPlaced != m.placement ? m.cause : "recenter";
    g_menuPlaced = m.placement; g_menuRecenter = g_recenters;
    PanelPose p; p.at[0] = m.side; p.at[1] = m.height; p.at[2] = -m.distance; p.width = 0.95f * m.size;
    g_menuRect = ToRoom(p, MenuAspect());
    Log("MENU placed (%s): %.2f m away, %+.2f m up, %+.2f m sideways, %.2f m wide", why, m.distance, m.height, m.side, p.width);
}

static void XrThread() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    QueryPerformanceFrequency(&g_qpf);
    g_frameReady = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_state = Starting;
    if (!StartXr()) { g_slotsReady = false; g_state = Failed; Log("XR VR DID NOT START, error %d. The game runs flat.", (int)g_lastError); return; }
    bool running = false;
    XrSessionState sstate = XR_SESSION_STATE_UNKNOWN;
    double focusedAt = -1, startedAt = 0, lastEnd = 0;
    auto poll = [&] {
        XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
        while (p_poll(g_inst, &ev) == XR_SUCCESS) {
            if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                sstate = ((XrEventDataSessionStateChanged&)ev).state;
                Log("XR session state %d", (int)sstate);
                if (sstate == XR_SESSION_STATE_READY && !LabFail("wait")) {
                    XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO}; bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    XrResult r = p_beginSession(g_sess, &bi); running = XR_SUCCEEDED(r); if (running) g_state = Running;
                    startedAt = Ms(); Log("XR session begun: %d", (int)r);
                } else if (sstate == XR_SESSION_STATE_STOPPING) { p_endSession(g_sess); running = false; g_state = Stopped; }
                else if (sstate == XR_SESSION_STATE_EXITING || sstate == XR_SESSION_STATE_LOSS_PENDING) { running = false; g_state = Stopped; g_quit = true; }
                else if (sstate == XR_SESSION_STATE_FOCUSED && focusedAt < 0) focusedAt = Ms();
            } else if (ev.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) Recenter("the headset software recentred");
            else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) g_quit = true;
            ev = {XR_TYPE_EVENT_DATA_BUFFER};
        }
    };
    while (!g_quit) {
        poll();
        if (!running) { Sleep(10); continue; }
        double t0 = Ms();
        XrFrameState fs{XR_TYPE_FRAME_STATE};
        if (XR_FAILED(p_waitFrame(g_sess, nullptr, &fs))) { Sleep(1); continue; }
        double t1 = Ms();
        XrView views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
        XrViewState vs{XR_TYPE_VIEW_STATE};
        XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO}; li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        li.displayTime = fs.predictedDisplayTime; li.space = g_space;
        uint32_t vc = 0;
        bool valid = XR_SUCCEEDED(p_locate(g_sess, &li, &vs, 2, &vc, views)) &&
                     (vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT) && (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT);
        // Recenter once the session is FOCUSED: Virtual Desktop reports a stand-in head pose before that (Ori VR).
        // A session that never gets focus still recentres after 20 s.
        bool focused = sstate == XR_SESSION_STATE_FOCUSED;
        if (valid && g_wantRecenter && ((focused && Ms() - focusedAt > 500) || Ms() - startedAt > 20000)) { g_wantRecenter = false; DoRecenter(views); }
        {
            std::lock_guard<std::mutex> lk(g_viewsMx);
            Views& o = g_views;
            o.valid = valid; o.focused = focused; o.sessionState = (int)sstate; o.periodSec = fs.predictedDisplayPeriod / 1e9;
            o.displayTime = fs.predictedDisplayTime; o.recenters = g_recenters; o.tickAt = t1 / 1000;
            float inv[4] = {-g_viewTurn[0], -g_viewTurn[1], -g_viewTurn[2], g_viewTurn[3]};
            for (int e = 0; valid && e < 2; e++) {
                const XrPosef& p = views[e].pose;
                float pp[7] = {p.position.x, p.position.y, p.position.z, p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w};
                memcpy(o.pose[e], pp, sizeof pp);
                V3 l = Rotate(inv, {p.position.x - g_viewPoint[0], p.position.y - g_viewPoint[1], p.position.z - g_viewPoint[2]});
                o.local[e][0] = l.x; o.local[e][1] = l.y; o.local[e][2] = l.z;
                QMul(inv, pp + 3, o.turn[e]);
                o.fov[e][0] = views[e].fov.angleLeft; o.fov[e][1] = views[e].fov.angleRight; o.fov[e][2] = views[e].fov.angleUp; o.fov[e][3] = views[e].fov.angleDown;
            }
            const float* h = g_labHead;
            if (valid && (h[0] || h[1] || h[2] || h[3] || h[4])) {
                float y = -h[3] * 0.00872665f, t = h[4] * 0.00872665f, qy[4] = {0, sinf(y), 0, cosf(y)}, qx[4] = {sinf(t), 0, 0, cosf(t)}, a[4], mid[3], q[4]; QMul(qy, qx, a);
                for (int i = 0; i < 3; i++) mid[i] = (o.local[0][i] + o.local[1][i]) / 2;
                for (int e = 0; e < 2; e++) {
                    V3 l = Rotate(a, {o.local[e][0] - mid[0], o.local[e][1] - mid[1], o.local[e][2] - mid[2]});
                    l = {l.x + mid[0] + h[0], l.y + mid[1] + h[1], l.z + mid[2] + h[2]}; o.local[e][0] = l.x; o.local[e][1] = l.y; o.local[e][2] = l.z;
                    memcpy(q, o.turn[e], sizeof q); QMul(a, q, o.turn[e]);
                    V3 w = Rotate(g_viewTurn, l); o.pose[e][0] = g_viewPoint[0] + w.x; o.pose[e][1] = g_viewPoint[1] + w.y; o.pose[e][2] = g_viewPoint[2] + w.z;
                    QMul(g_viewTurn, o.turn[e], o.pose[e] + 3);
                }
            }
        }
        // Only new game frames go to the headset, each one once. None yet: wait here (the game never waits for us) and
        // send it late when it comes, so the headset software counts the miss.
        double period = fs.predictedDisplayPeriod / 1e6;
        while (!g_quit && running && !TakeNewest()) if (WaitForSingleObject(g_frameReady, 50) == WAIT_TIMEOUT) poll();
        if (g_quit || !running) continue;
        double t2 = Ms(); uint32_t late = period > 1 && t2 - t1 > period ? (uint32_t)((t2 - t1) / period) : 0;
        if (XR_FAILED(p_beginFrame(g_sess, nullptr))) continue;
        Panels pn; { std::lock_guard<std::mutex> lk(g_panelMx); pn = g_panels; }
        Scene sc; MenuSnapshot place;
        bool haveViews = g_shown->views.valid && g_recenters;
        sc.panel = g_shown->hud && (!g_shown->world || pn.hudMode != 2);
        sc.panelAt = g_shown->world ? HudRect(pn, (float)(lastEnd ? t2 - lastEnd : 0) / 1000) : ToRoom(pn.window, (float)g_panelH / g_panelW);
        sc.labels = sc.panel && g_shown->world && g_shown->labels;
        if (sc.labels) sc.labelsAt = ToRoom(g_shown->labelsAt, (float)g_labelH / g_panelW);
        sc.menuSrv = g_recenters ? DrawMenu(g_dev, g_ctx, g_format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, Log, &place) : nullptr;
        sc.menu = sc.menuSrv != nullptr;
        if (sc.menu) { PlaceMenu(place); sc.menuAt = g_menuRect; }
        XrFrameEndInfo fe{XR_TYPE_FRAME_END_INFO};
        fe.displayTime = fs.predictedDisplayTime; fe.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        XrCompositionLayerProjection proj{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        XrCompositionLayerProjectionView pv[2]; XrCompositionLayerQuad quads[3];
        const XrCompositionLayerBaseHeader* layers[4]; uint32_t nl = 0;
        if (fs.shouldRender && haveViews) {
            bool draw = g_layerInUse == 1;
            if (SendEye(0, sc, draw, pv[0]) && SendEye(1, sc, draw, pv[1])) { proj.space = g_space; proj.viewCount = 2; proj.views = pv; layers[nl++] = (XrCompositionLayerBaseHeader*)&proj; }
            if (!draw && sc.labels && SendQuad(g_labelSwap, g_shown->xrTex[3], sc.labelsAt, false, quads[2])) layers[nl++] = (XrCompositionLayerBaseHeader*)&quads[2];
            if (!draw && sc.panel && SendQuad(g_panelSwap, g_shown->xrTex[2], sc.panelAt, false, quads[0])) layers[nl++] = (XrCompositionLayerBaseHeader*)&quads[0];
            if (!draw && sc.menu && SendQuad(g_menuSwap, MenuTexture(), sc.menuAt, true, quads[1])) layers[nl++] = (XrCompositionLayerBaseHeader*)&quads[1];
        }
        if (haveViews) TakeShot(sc);
        fe.layerCount = nl; fe.layers = layers;
        double t3 = Ms();
        p_endFrame(g_sess, &fe);
        double t4 = Ms();
        std::lock_guard<std::mutex> sl(g_statMx);
        g_stats.xrFrames++; g_stats.xrLate += late; if (nl) g_stats.layersSent++;
        double w = t1 - t0, en = t4 - t3, gap = lastEnd ? t4 - lastEnd : 0; lastEnd = t4;
        g_waitSum += w; g_endSum += en; g_timed++;
        if (w > g_stats.waitMsMax) g_stats.waitMsMax = w; if (en > g_stats.endMsMax) g_stats.endMsMax = en; if (gap > g_stats.gapMsMax) g_stats.gapMsMax = gap;
    }
    if (g_sess) { p_endSession(g_sess); p_destroySession(g_sess); g_sess = XR_NULL_HANDLE; }
    if (g_inst) { p_destroyInstance(g_inst); g_inst = XR_NULL_HANDLE; }
    g_threadDone = true;
    g_state = Stopped;
    Log("XR thread ended");
}

void Start() {
    int expected = Off;
    if (!g_state.compare_exchange_strong(expected, Starting)) return;
    std::thread(XrThread).detach();
}
// Called when the game closes: stop the XR thread and let it end the session, waiting at most 1 s.
void Shutdown() {
    if (g_state == Off || g_state == Failed || g_threadDone) return;
    g_quit = true;
    for (int i = 0; i < 100 && !g_threadDone; i++) Sleep(10);
    Log("XR shut down for exit (%s)", g_threadDone ? "thread ended" : "thread still busy after 1 s");
}

}  // namespace wxr

