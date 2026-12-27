// Draws the mod menu snapshot into a texture on the XR thread with Dear ImGui (ocornut/imgui, MIT), laid out and coloured
// after the game's own settings screen. Its fonts stay in the game: Marcellus SC and Jost (SIL OFL 1.1) stand in for them.
#include "MenuDraw.h"
#include <windows.h>
#include <mutex>
#include <string>
#include "imgui.h"
#include "imgui_impl_dx11.h"

namespace wxr {

static std::mutex g_menuMx;
static MenuSnapshot g_menu;
void SetMenu(const MenuSnapshot& m) { std::lock_guard<std::mutex> lk(g_menuMx); g_menu = m; }

static const int kW = 1400, kH = 787;  // Ori VR's menu proportions
static bool g_init = false, g_failed = false;
static ID3D11Texture2D* g_tex; static ID3D11RenderTargetView* g_rtv; static ID3D11ShaderResourceView* g_srv;
static ImFont *g_fTitle, *g_fTab, *g_fText, *g_fSmall, *g_fTiny;

static std::string FontDir() {
    char p[MAX_PATH]; HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&FontDir, &self);
    GetModuleFileNameA(self, p, MAX_PATH); *(strrchr(p, '\\') + 1) = 0;
    return std::string(p) + "fonts\\";
}

static bool Init(ID3D11Device* dev, ID3D11DeviceContext* ctx, bool srgb, void (*log)(const char*, ...)) {
    D3D11_TEXTURE2D_DESC d{}; d.Width = kW; d.Height = kH; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
    d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &g_tex))) return false;
    D3D11_RENDER_TARGET_VIEW_DESC rv{}; rv.Format = DXGI_FORMAT_R8G8B8A8_UNORM; rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    dev->CreateRenderTargetView(g_tex, &rv, &g_rtv);
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{}; sv.Format = srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels = 1;
    dev->CreateShaderResourceView(g_tex, &sv, &g_srv);
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; io.LogFilename = nullptr;
    io.DisplaySize = ImVec2((float)kW, (float)kH);
    std::string dir = FontDir();
    auto font = [&](const char* n, float px) -> ImFont* { std::string p = dir + n; return GetFileAttributesA(p.c_str()) == INVALID_FILE_ATTRIBUTES ? nullptr : io.Fonts->AddFontFromFileTTF(p.c_str(), px); };
    g_fTitle = font("MarcellusSC-Regular.ttf", 56); g_fTab = font("MarcellusSC-Regular.ttf", 38);
    g_fText = font("Jost.ttf", 38); g_fSmall = font("Jost.ttf", 30); g_fTiny = font("Jost.ttf", 24);
    if (!g_fTitle || !g_fTab || !g_fText || !g_fSmall || !g_fTiny) { log("MENU fonts missing in %s, using the built-in font", dir.c_str()); io.Fonts->Clear(); g_fTitle = g_fTab = g_fText = g_fSmall = g_fTiny = io.Fonts->AddFontDefault(); }
    if (!ImGui_ImplDX11_Init(dev, ctx)) return false;
    log("MENU panel ready %dx%d", kW, kH);
    return g_tex && g_rtv && g_srv;
}

static ImU32 Col(float r, float g, float b, float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)); }

// Fills the texture and returns its view, or nullptr when the menu is hidden or cannot be drawn.
ID3D11ShaderResourceView* DrawMenu(ID3D11Device* dev, ID3D11DeviceContext* ctx, bool srgb, void (*log)(const char*, ...), MenuSnapshot* outPlacement) {
    MenuSnapshot m;
    { std::lock_guard<std::mutex> lk(g_menuMx); m = g_menu; }
    *outPlacement = m;
    if (!m.visible || g_failed) return nullptr;
    if (!g_init) { g_init = true; if (!Init(dev, ctx, srgb, log)) { g_failed = true; log("MENU panel could not be made"); return nullptr; } }
    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    // The layout of the game's own settings screen: tabs across the top, rows on the left, a double line down the middle,
    // the chosen row's name and explanation on the right. Cream capitals, bronze lines, near-black navy.
    const ImU32 cream = Col(0.87f, 0.85f, 0.79f, 1), chosen = Col(0.99f, 0.93f, 0.73f, 1), soft = Col(0.70f, 0.69f, 0.66f, 1), faint = Col(0.48f, 0.48f, 0.48f, 1);
    const ImU32 bronze = Col(0.62f, 0.56f, 0.43f, 0.95f), bronzeDim = Col(0.62f, 0.56f, 0.43f, 0.45f), bronzeOff = Col(0.62f, 0.56f, 0.43f, 0);
    auto size = [](ImFont* f, const char* t) { return f->CalcTextSizeA(f->LegacySize, FLT_MAX, 0, t); };
    auto put = [&](ImFont* f, float x, float y, ImU32 c, const char* t) { dl->AddText(f, f->LegacySize, ImVec2(x, y), c, t); };
    auto fade = [&](float a, float b, float y, float t, ImU32 mid) {  // a line that fades out at both ends
        float m2 = (a + b) * 0.5f;
        dl->AddRectFilledMultiColor(ImVec2(a, y), ImVec2(m2, y + t), bronzeOff, mid, mid, bronzeOff);
        dl->AddRectFilledMultiColor(ImVec2(m2, y), ImVec2(b, y + t), mid, bronzeOff, bronzeOff, mid);
    };
    auto diamond = [&](float x, float y, float r, ImU32 c, bool fill) {
        ImVec2 p[4] = {{x - r, y}, {x, y - r}, {x + r, y}, {x, y + r}};
        if (fill) dl->AddConvexPolyFilled(p, 4, c); else dl->AddPolyline(p, 4, c, 2.f, ImDrawFlags_Closed);
    };
    auto button = [&](float x, float y, const char* t) {  // a pad button as the game draws it: dark, light outline
        ImVec2 z = size(g_fTiny, t); dl->AddRectFilled(ImVec2(x, y), ImVec2(x + z.x + 22, y + 32), Col(0.02f, 0.02f, 0.03f, 1), 9);
        dl->AddRect(ImVec2(x, y), ImVec2(x + z.x + 22, y + 32), cream, 9.f, 2.f); put(g_fTiny, x + 11, y + 16 - z.y * 0.5f, cream, t); return z.x + 22;
    };
    // Panel with soft edges.
    for (int k = 0; k < 6; k++) dl->AddRectFilled(ImVec2(k * 4.f, k * 4.f), ImVec2(kW - k * 4.f, kH - k * 4.f), Col(0.052f, 0.055f, 0.082f, 0.30f + k * 0.12f), 20.0f - k * 2);
    dl->AddRectFilledMultiColor(ImVec2(24, 24), ImVec2(kW - 24, 190), Col(0, 0, 0, 0.45f), Col(0, 0, 0, 0.45f), Col(0, 0, 0, 0), Col(0, 0, 0, 0));
    // Title and version.
    const char* head = m.problem ? "VR did not start" : "VR Settings"; ImVec2 hz = size(g_fTitle, head);
    put(g_fTitle, (kW - hz.x) * 0.5f, 28, m.problem ? Col(1, 0.55f, 0.45f, 1) : cream, head);
    put(g_fTiny, kW - 60 - size(g_fTiny, m.version).x, 36, faint, m.version);
    // Tabs, LB and RB at the ends.
    float tabY = 112, gap = m.tabCount > 4 ? 226.f : m.tabCount > 3 ? 252.f : 290.f, half = (m.tabCount - 1) * 0.5f * gap;
    for (int k = 0; k < m.tabCount; k++) {
        float cx = kW * 0.5f + k * gap - half; ImVec2 z = size(g_fTab, m.tabs[k]); bool on = k == m.tab;
        put(g_fTab, cx - z.x * 0.5f, tabY, on ? chosen : cream, m.tabs[k]);
        if (!on) continue;
        float w = z.x * 0.5f, y = tabY + z.y * 0.5f;
        for (int d = -1; d <= 1; d += 2) { diamond(cx + d * (w + 22), y, 5, bronze, true); if (m.tabCount < 5) dl->AddLine(ImVec2(cx + d * (w + 32), y), ImVec2(cx + d * (w + 58), y), bronze, 2); }
        fade(cx - w - 50, cx + w + 50, tabY + z.y + 8, 2, bronze);
    }
    float side = half + (m.tabCount > 4 ? 150 : 190); button(kW * 0.5f - side - 50, tabY + 2, m.playstation ? "L1" : "LB"); button(kW * 0.5f + side, tabY + 2, m.playstation ? "R1" : "RB");
    // Rows on the left.
    const float x0 = 104, x1 = 770, step = m.rowCount > 7 ? 55.f : 62.f; float ry = 206;
    for (int k = 0; k < m.rowCount; k++, ry += step) {
        bool on = k == m.row; ImVec2 z = size(g_fText, m.rows[k].label); float yc = ry + z.y * 0.5f; ImU32 c = on ? chosen : cream;
        if (on) {  // the game's frame: two thin lines and a pointed end on each side
            float a = x0 - 26, b = x1 + 26, h = 27;
            dl->AddRectFilledMultiColor(ImVec2(a, yc - h), ImVec2(b, yc + h), Col(0.75f, 0.62f, 0.35f, 0.16f), Col(0.75f, 0.62f, 0.35f, 0.03f), Col(0.75f, 0.62f, 0.35f, 0.03f), Col(0.75f, 0.62f, 0.35f, 0.16f));
            dl->AddLine(ImVec2(a, yc - h), ImVec2(b, yc - h), bronze, 2); dl->AddLine(ImVec2(a, yc + h), ImVec2(b, yc + h), bronze, 2);
            ImVec2 l[3] = {{a, yc - h}, {a - 18, yc}, {a, yc + h}}, r[3] = {{b, yc - h}, {b + 18, yc}, {b, yc + h}};
            dl->AddPolyline(l, 3, bronze, 3.f); dl->AddPolyline(r, 3, bronze, 3.f);
        }
        put(g_fText, x0, ry, c, m.rows[k].label);
        if (!m.rows[k].value[0]) continue;
        ImVec2 v = size(g_fText, m.rows[k].value); float right = x1 - 26, vx = right - v.x;
        put(g_fText, vx, ry, c, m.rows[k].value);
        if (on && !m.rows[k].button) {  // arrows: left and right change it
            ImVec2 l[3] = {{vx - 16, yc - 10}, {vx - 26, yc}, {vx - 16, yc + 10}}, r[3] = {{right + 14, yc - 10}, {right + 24, yc}, {right + 14, yc + 10}};
            dl->AddPolyline(l, 3, chosen, 3.f); dl->AddPolyline(r, 3, chosen, 3.f);
        }
    }
    // The double line down the middle, then the explanation.
    dl->AddRectFilledMultiColor(ImVec2(834, 196), ImVec2(837, 420), bronzeDim, bronzeDim, bronze, bronze); dl->AddRectFilledMultiColor(ImVec2(834, 420), ImVec2(837, 652), bronze, bronze, bronzeOff, bronzeOff);
    dl->AddLine(ImVec2(841, 196), ImVec2(841, 640), bronzeDim, 1); diamond(838, 420, 8, bronze, false);
    if (m.row >= 0 && m.row < m.rowCount) put(g_fTab, 880, 202, cream, m.rows[m.row].label);
    dl->AddText(g_fSmall, g_fSmall->LegacySize, ImVec2(880, 262), soft, m.explain, nullptr, kW - 880 - 70.f);
    // Hints and readout.
    fade(70, kW - 70, kH - 118, 2, bronzeDim);
    put(g_fSmall, (kW - size(g_fSmall, m.hint).x) * 0.5f, kH - 102, cream, m.hint);
    put(g_fTiny, (kW - size(g_fTiny, m.readout).x) * 0.5f, kH - 60, faint, m.readout);
    ImGui::Render();
    float clear[4] = {0, 0, 0, 0};
    ctx->ClearRenderTargetView(g_rtv, clear);
    ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
    D3D11_VIEWPORT vp{0, 0, (float)kW, (float)kH, 0, 1}; ctx->RSSetViewports(1, &vp);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    ID3D11RenderTargetView* none = nullptr; ctx->OMSetRenderTargets(1, &none, nullptr);
    return g_srv;
}
ID3D11Texture2D* MenuTexture() { return g_tex; }
float MenuAspect() { return (float)kH / kW; }
int MenuPixelsW() { return kW; }
int MenuPixelsH() { return kH; }

}  // namespace wxr
