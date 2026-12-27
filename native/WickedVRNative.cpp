// No Rest for the Wicked VR, native mod: native stereo and the mod menu.
// Started from Ori and the Will of the Wisps VR (same author, MIT), whose game uses an older MoonRenderPipeline.
// Loaded by the winhttp.dll proxy. Everything in the game is found by name at run time (GameNames.h). The simulation
// is never touched: only the camera's matrices and render target change while drawing, and they are put back.
// MinHook (TsudaKageyu, BSD-2) is compiled in.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <afunix.h>
#include <windows.h>
#include <d3d11.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <map>
#include <atomic>
#include <algorithm>
#include <mutex>
#include <fstream>
#include <sstream>
#include "MinHook.h"
#include "GameNames.h"
#include "../xr/WickedXR.h"

#define MOD_VERSION "0.1.0"
#define MOD_BUILD 10

// ---------------------------------------------------------------- log
static std::wstring g_gameDir;
static std::mutex g_logMx;
static FILE* g_log = nullptr;
static LARGE_INTEGER g_qpf, g_qp0;
static double Now() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return double(t.QuadPart - g_qp0.QuadPart) / g_qpf.QuadPart; }
static void Log(const char* fmt, ...) {
    std::lock_guard<std::mutex> lk(g_logMx);
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(g_log, fmt, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}

// ---------------------------------------------------------------- il2cpp
struct Il2CppObject { void* klass; void* monitor; };
struct Il2CppArray { void* klass; void* monitor; void* bounds; uintptr_t max_length; void* data[1]; };
struct Il2CppString { void* klass; void* monitor; int32_t length; wchar_t chars[1]; };
struct MethodInfo { void* methodPointer; };
struct Mat4 { float m[16]; };  // Unity column-major: element (row r, col c) at m[c*4+r]
static float& M(Mat4& a, int r, int c) { return a.m[c * 4 + r]; }

#define IL2CPP_FN(ret, name, args) typedef ret(*name##_t) args; static name##_t name;
IL2CPP_FN(void*, il2cpp_domain_get, ())
IL2CPP_FN(void**, il2cpp_domain_get_assemblies, (void*, size_t*))
IL2CPP_FN(void*, il2cpp_assembly_get_image, (void*))
IL2CPP_FN(void*, il2cpp_class_from_name, (void*, const char*, const char*))
IL2CPP_FN(MethodInfo*, il2cpp_class_get_methods, (void*, void**))
IL2CPP_FN(const char*, il2cpp_method_get_name, (MethodInfo*))
IL2CPP_FN(uint32_t, il2cpp_method_get_param_count, (MethodInfo*))
IL2CPP_FN(void*, il2cpp_method_get_param, (MethodInfo*, uint32_t))
IL2CPP_FN(char*, il2cpp_type_get_name, (void*))
IL2CPP_FN(void*, il2cpp_resolve_icall, (const char*))
IL2CPP_FN(Il2CppObject*, il2cpp_object_new, (void*))
IL2CPP_FN(void*, il2cpp_class_get_field_from_name, (void*, const char*))
IL2CPP_FN(void, il2cpp_field_static_get_value, (void*, void*))
IL2CPP_FN(void, il2cpp_field_static_set_value, (void*, void*))
IL2CPP_FN(Il2CppObject*, il2cpp_string_new, (const char*))
IL2CPP_FN(uint32_t, il2cpp_gchandle_new, (Il2CppObject*, bool))
IL2CPP_FN(void*, il2cpp_class_get_parent, (void*))
IL2CPP_FN(const char*, il2cpp_class_get_name, (void*))
IL2CPP_FN(void, il2cpp_free, (void*))
IL2CPP_FN(void, il2cpp_format_exception, (Il2CppObject*, char*, int))
IL2CPP_FN(void, il2cpp_format_stack_trace, (Il2CppObject*, char*, int))
// IL2CPP throws managed exceptions as this C++ type; same name, so MSVC's catch matches it across modules.
struct Il2CppExceptionWrapper { Il2CppObject* ex; };

static HMODULE g_ga;
static bool BindIl2cpp() {
#define B(n) n = (n##_t)GetProcAddress(g_ga, #n); if (!n) { Log("IL2CPP export missing: " #n); return false; }
    B(il2cpp_domain_get) B(il2cpp_domain_get_assemblies) B(il2cpp_assembly_get_image) B(il2cpp_class_from_name)
    B(il2cpp_class_get_methods) B(il2cpp_method_get_name) B(il2cpp_method_get_param_count) B(il2cpp_method_get_param)
    B(il2cpp_type_get_name) B(il2cpp_resolve_icall) B(il2cpp_object_new) B(il2cpp_class_get_field_from_name)
    B(il2cpp_field_static_get_value) B(il2cpp_field_static_set_value) B(il2cpp_string_new) B(il2cpp_gchandle_new) B(il2cpp_class_get_parent) B(il2cpp_class_get_name) B(il2cpp_free) B(il2cpp_format_exception) B(il2cpp_format_stack_trace)
#undef B
    return true;
}
static void* FindClass(const char* ns, const char* name) {
    size_t n = 0;
    void** as = il2cpp_domain_get_assemblies(il2cpp_domain_get(), &n);
    for (size_t i = 0; i < n; i++) { void* k = il2cpp_class_from_name(il2cpp_assembly_get_image(as[i]), ns, name); if (k) return k; }
    return nullptr;
}
static MethodInfo* FindMethod(void* klass, const char* name, int argc, const char* types = nullptr) {
    for (void* k = klass; k; k = il2cpp_class_get_parent(k)) {
        void* it = nullptr;
        while (MethodInfo* m = il2cpp_class_get_methods(k, &it)) {
            if (strcmp(il2cpp_method_get_name(m), name) != 0) continue;
            if (argc >= 0 && (int)il2cpp_method_get_param_count(m) != argc) continue;
            if (types) {
                std::string sig;
                for (int i = 0; i < argc; i++) { char* tn = il2cpp_type_get_name(il2cpp_method_get_param(m, i)); if (i) sig += ","; sig += tn; il2cpp_free(tn); }
                if (sig != types) continue;
            }
            return m;
        }
    }
    return nullptr;
}
static int g_missing = 0;
static MethodInfo* Need(void* klass, const char* kname, const char* name, int argc, const char* types = nullptr) {
    MethodInfo* m = klass ? FindMethod(klass, name, argc, types) : nullptr;
    Log("HOOKMAP %s.%s(%d) %s", kname, name, argc, m ? "found" : "NOT FOUND");
    if (!m) g_missing++;
    return m;
}
template <class F> F P(MethodInfo* m) { return (F)m->methodPointer; }
#include "Offline.inc"
// ---------------------------------------------------------------- lab snapshots (render thread readback)
struct Snap { ID3D11Texture2D* tex; std::string name; };
static std::mutex g_snapMx;
static std::vector<Snap> g_snapQueue;
static void WriteSnap(ID3D11Texture2D* src, const std::string& name) {
    ID3D11Device* dev = nullptr; src->GetDevice(&dev);
    ID3D11DeviceContext* ctx = nullptr; dev->GetImmediateContext(&ctx);
    D3D11_TEXTURE2D_DESC d; src->GetDesc(&d);
    D3D11_TEXTURE2D_DESC sd = d;
    sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; sd.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr;
    if (SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, &st))) {
        ctx->CopyResource(st, src);
        D3D11_MAPPED_SUBRESOURCE map;
        if (SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &map))) {
            std::wstring dir = g_gameDir + L"WickedVR\\snaps\\";
            CreateDirectoryW(dir.c_str(), nullptr);
            FILE* f = _wfopen((dir + std::wstring(name.begin(), name.end()) + L".raw").c_str(), L"wb");
            if (f) {
                uint32_t hdr[4] = { d.Width, d.Height, (uint32_t)d.Format, 4 };
                fwrite(hdr, 4, 4, f);
                for (UINT y = 0; y < d.Height; y++) fwrite((uint8_t*)map.pData + y * map.RowPitch, 1, d.Width * 4, f);
                fclose(f);
            }
            ctx->Unmap(st, 0);
            Log("SNAP %s %ux%u format %d written", name.c_str(), d.Width, d.Height, (int)d.Format);
        }
        st->Release();
    }
    ctx->Release(); dev->Release();
}
static void __stdcall OnSnapEvent(int) {
    std::vector<Snap> q;
    { std::lock_guard<std::mutex> lk(g_snapMx); q.swap(g_snapQueue); }
    for (auto& s : q) WriteSnap(s.tex, s.name);
}
#include "GameApi.inc"
#include "Settings.inc"
#include "StartFail.inc"
#include "GameSet.inc"
#include "Render.inc"
#include "Setup.inc"
