// Mod menu, from Ori WotW VR (same author, MIT). Runs on the game's main thread; the XR thread draws
// the snapshot (xr\MenuDraw.cpp). Opens with both sticks held 0.5 s on an Xbox pad, or Insert. While it is open the
// game gets no pad or keyboard input, and after closing nothing reaches the game until every key and button is up.
// The game itself keeps running: the mod never stops the simulation.

#include "DualSense.inc"
#include "MenuSound.inc"

namespace menu {

enum Kind { Button, Value };
struct Row { const char* label; Kind kind; };
struct Tab { const char* name; std::vector<Row> rows; };
static std::vector<Tab> g_tabs;
static bool g_open = false, g_block = false;
static int g_tab = 0, g_row = 0;
static int g_rowPerTab[5] = {};
static std::string g_armed; static double g_armedAt = 0;  // a button that asks for a second press
static int g_part = 0;  // the HUD part the HUD PARTS tab works on
static double g_bothSticksSince = -1;
static bool g_comboUsed = false;
static bool g_lastKeyboard = false;

// Pad state as the game last read it (any slot), from the XInputGetState hooks.
static volatile uint16_t g_padButtons = 0;
static volatile int16_t g_padLY = 0, g_padLX = 0, g_padRX = 0;
static volatile double g_padSeen = -1;
enum { PadUp = 0x0001, PadDown = 0x0002, PadLeft = 0x0004, PadRight = 0x0008, PadStart = 0x0010, PadBack = 0x0020,
       PadL3 = 0x0040, PadR3 = 0x0080, PadLB = 0x0100, PadRB = 0x0200, PadA = 0x1000, PadB = 0x2000 };

static void Build() {
    g_tabs = {
        {"GENERAL", {{"Recenter", Button}, {"World size", Value}, {"World distance", Value}, {"World height", Value}, {"Right stick", Value}, {"Turn speed", Value}, {"Take snapshot", Button}}},
        {"PERFORMANCE", {{"Resolution", Value}, {"Load VR baseline settings", Button}, {"Load best VR performance", Button}}},
        {"HUD", {{"HUD", Value}, {"HUD tilt", Value}, {"HUD size", Value}, {"HUD left and right", Value}, {"HUD up and down", Value}, {"HUD distance", Value}, {"Picture", Value}}},
        {"HUD PARTS", {{"Part", Value}, {"Left and right", Value}, {"Up and down", Value}, {"Size", Value}, {"Reset this part", Button}, {"Reset all parts", Button}}},
        {"MOD MENU", {{"Menu size", Value}, {"Menu left and right", Value}, {"Menu up and down", Value}, {"Menu distance", Value}, {"Menu sounds", Value}, {"Controller", Value}, {"Reset to defaults", Button}, {"Close", Button}}},
    };
}
static const char* HudName(int m) { return m == 1 ? "Follows head" : m == 2 ? "Hidden" : "Fixed"; }
static void ValueText(const std::string& l, char* out, size_t n) {
    out[0] = 0;
    if (l == g_armed && Now() - g_armedAt < 5) strcpy_s(out, n, "Press again");
    else if (l == "World size") sprintf_s(out, n, "%d%%", (int)lroundf(g_set.worldSize * 100));
    else if (l == "World distance") sprintf_s(out, n, "%.2f m", g_set.worldDistance);
    else if (l == "World height") sprintf_s(out, n, "%+.2f m", g_set.worldHeight);
    else if (l == "Resolution") sprintf_s(out, n, "%d%%", (int)lroundf(g_set.resolution * 100));
    else if (l == "HUD") strcpy_s(out, n, HudName(g_set.hudMode));
    else if (l == "Right stick") strcpy_s(out, n, g_set.rightStick == 0 ? "Off" : g_set.rightStick == 1 ? "Turns the view" : "Turns in steps");
    else if (l == "Turn speed") sprintf_s(out, n, "%.0f\xC2\xB0 a second", g_set.turnSpeed);
    else if (l == "HUD tilt") { if (g_set.hudLean > 900) sprintf_s(out, n, "Auto (%.0f\xC2\xB0)", AutoLean()); else sprintf_s(out, n, "%.0f\xC2\xB0", g_set.hudLean); }
    else if (l == "Picture") { int u = wxr::LayerInUse(); strcpy_s(out, n, g_set.picture == 1 ? "Steady" : g_set.picture == 2 ? "Panel" : u == 1 ? "Auto (Steady)" : u == 0 ? "Auto (Panel)" : "Auto"); }
    else if (l == "Menu sounds") { if (g_set.menuSound < 0.01f) strcpy_s(out, n, "Off"); else sprintf_s(out, n, "%d%%", (int)lroundf(g_set.menuSound * 100)); }
    else if (l == "Controller") strcpy_s(out, n, g_set.controller == 1 ? "Xbox" : g_set.controller == 2 ? "PlayStation" : ds::Names() ? "Auto (PlayStation)" : "Auto (Xbox)");
    else if (l == "Part") strcpy_s(out, n, parts::kParts[g_part].name);
    else if (l == "Left and right") sprintf_s(out, n, "%+.0f%%", g_set.part[g_part].x);
    else if (l == "Up and down") sprintf_s(out, n, "%+.0f%%", g_set.part[g_part].y);
    else if (l == "Size") { if (g_set.part[g_part].size == 0) strcpy_s(out, n, "Hidden"); else sprintf_s(out, n, "%d%%", (int)lroundf(g_set.part[g_part].size * 100)); }
    else if (l == "HUD size") sprintf_s(out, n, "%d%%", (int)lroundf(g_set.hudSize * 100));
    else if (l == "HUD left and right") sprintf_s(out, n, "%+.2f m", g_set.hudSide);
    else if (l == "HUD up and down") sprintf_s(out, n, "%+.2f m", g_set.hudUp);
    else if (l == "HUD distance") sprintf_s(out, n, "%.2f m", g_set.hudDistance);
    else if (l == "Menu size") sprintf_s(out, n, "%d%%", (int)lroundf(g_set.menuSize * 100));
    else if (l == "Menu left and right") sprintf_s(out, n, "%+.2f m", g_set.menuSide);
    else if (l == "Menu up and down") sprintf_s(out, n, "%+.2f m", g_set.menuHeight);
    else if (l == "Menu distance") sprintf_s(out, n, "%.2f m", g_set.menuDistance);
}
static void Tip(const std::string& l, char* out, size_t n) {
    out[0] = 0;
    if (l == "Recenter") strcpy_s(out, n, "Puts the world, the HUD and this menu straight in front of where you are looking now. Sit comfortably and look ahead first.");
    else if (l == "World size") sprintf_s(out, n, "How big the miniature world is. At this size your hero stands about %d cm tall. Bigger also makes the 3D gentler.", (int)lroundf(18 * g_set.worldSize));
    else if (l == "World distance") strcpy_s(out, n, "How far your hero is from your eyes. Closer shows more detail, further shows more of the land around you.");
    else if (l == "World height") strcpy_s(out, n, "Raises or lowers the whole world. Raise it if you have to bend your neck too far down.");
    else if (l == "Resolution") {
        float k = g_set.resolution; int w = (int)(wxr::RecommendedWidth() * k + 0.5f) & ~1, h = (int)(wxr::RecommendedHeight() * k + 0.5f) & ~1;
        sprintf_s(out, n, "Sharpness of the picture. 100%% is exactly what your headset asks for. Lower it if the game can't keep up. Running now: %d x %d per eye. Next launch: %d x %d.", wxr::EyeWidth(), wxr::EyeHeight(), w, h);
    }
    else if (l == "Load VR baseline settings" || l == "Load best VR performance") {
        char now[96]; gameset::Now(now, sizeof now);
        sprintf_s(out, n, l == "Load VR baseline settings" ? "Puts the game's own graphics settings back to the mod's starting point: a 1920x1080 window, VSync, HDR and motion blur off, graphics High, DLSS Performance. Press twice. %s"
                                                          : "Sets the game's own graphics settings for the highest frame rate: graphics Low, DLSS Ultra Performance (softer), and everything the baseline turns off. Press twice. %s", now);
    }
    else if (l == "Take snapshot") strcpy_s(out, n, "Developer tool. Saves what both eyes see as a picture in the vrlab_snaps folder inside the game's folder. This menu closes first.");
    else if (l == "HUD") strcpy_s(out, n, "Fixed keeps the game's HUD in one place in the room. Follows head keeps it in front of you. Hidden turns it off, button prompts too. The game's full-screen menus still show.");
    else if (l == "Right stick") strcpy_s(out, n, g_set.rightStick == 0 ? "The view never turns by itself. The right stick only does what the game uses it for." : g_set.rightStick == 1 ? "The right stick swings the view around your hero. Walking still follows what you see. While you are locked on to an enemy, the stick switches targets as usual. Recenter brings the view back to the front." : "Each push of the right stick turns the view 45 degrees around your hero. While you are locked on to an enemy, the stick switches targets as usual. Recenter brings the view back to the front.");
    else if (l == "Turn speed") strcpy_s(out, n, "How fast the view swings around when the right stick is pushed all the way. Not used when it turns in steps.");
    else if (l == "HUD tilt") strcpy_s(out, n, "How far the HUD leans back. 0 is straight up like a TV, 90 is flat like a table. Auto leans it to face you along your line to the hero. Used when the HUD is Fixed.");
    else if (l == "Picture") strcpy_s(out, n, "How the HUD, this menu and the video window reach your headset. Panel is the sharpest. Pick Steady if they bend or shear when you turn your head. Auto uses Steady with Virtual Desktop and Panel with everything else.");
    else if (l == "Menu sounds") strcpy_s(out, n, "How loud this menu's own sounds are. Turn it all the way down for Off. The game's sounds are not touched.");
    else if (l == "Controller") strcpy_s(out, n, "Which button names this menu and the game show. Auto spots a PS5 DualSense by itself, on a cable or Bluetooth. Pick PlayStation if it guesses wrong, or if an Xbox pad is connected too and you want to play with the DualSense.");
    else if (l == "Part") sprintf_s(out, n, "Which piece of the game's HUD the rows below change. It swells for a moment when you pick it. %s: %s", parts::kParts[g_part].name, parts::kParts[g_part].tip);
    else if (l == "Left and right") sprintf_s(out, n, "Moves this part sideways: %s. A part that goes past the edge of the HUD is cut off there.", parts::kParts[g_part].name);
    else if (l == "Up and down") sprintf_s(out, n, "Moves this part up or down: %s. A part that goes past the edge of the HUD is cut off there.", parts::kParts[g_part].name);
    else if (l == "Size") sprintf_s(out, n, "Makes this part bigger or smaller: %s. All the way down hides it.", parts::kParts[g_part].name);
    else if (l == "Reset this part") sprintf_s(out, n, "Puts this part back where the game has it: %s.", parts::kParts[g_part].name);
    else if (l == "Reset all parts") strcpy_s(out, n, "Puts every part of the HUD back where the game has it.");
    else if (l == "HUD size") strcpy_s(out, n, "Makes the HUD bigger or smaller.");
    else if (l == "HUD left and right") strcpy_s(out, n, "Moves the HUD sideways. Used when the HUD is Fixed.");
    else if (l == "HUD up and down") strcpy_s(out, n, "Moves the HUD up or down. Used when the HUD is Fixed.");
    else if (l == "HUD distance") strcpy_s(out, n, "How far away the HUD floats. It keeps the same size in your view.");
    else if (l == "Menu size") strcpy_s(out, n, "Makes this menu bigger or smaller.");
    else if (l == "Menu left and right") strcpy_s(out, n, "Moves this menu sideways.");
    else if (l == "Menu up and down") strcpy_s(out, n, "Moves this menu up or down from eye height.");
    else if (l == "Menu distance") strcpy_s(out, n, "How far this menu floats in front of you.");
    else if (l == "Reset to defaults") strcpy_s(out, n, "Puts every setting on all tabs back to how it started.");
    else if (l == "Close") strcpy_s(out, n, "Closes this menu. Holding both sticks in for half a second, or pressing Insert, also opens and closes it. The game keeps running while this menu is open.");
}
static bool Step(float& f, float d, float lo, float hi) { float v = Limit(roundf((f + d) * 100) / 100, lo, hi); if (fabsf(v - f) < 0.0001f) return false; f = v; return true; }
static uint32_t g_placement = 0; static const char* g_cause = "opened";
static void Moved(const char* cause) { g_placement++; g_cause = cause; }
static bool Change(const std::string& l, int d) {
    bool c = false, m = false;
    if (l == "World size") c = Step(g_set.worldSize, d * 0.05f, 0.2f, 5);
    else if (l == "World distance") c = Step(g_set.worldDistance, d * 0.05f, 0.4f, 6);
    else if (l == "World height") c = Step(g_set.worldHeight, d * 0.05f, -1.5f, 1.5f);
    else if (l == "Resolution") c = Step(g_set.resolution, d * 0.05f, 0.5f, 1.5f);
    else if (l == "HUD") { g_set.hudMode = (g_set.hudMode + 3 + d) % 3; c = true; }
    else if (l == "Right stick") { g_set.rightStick = (float)(((int)g_set.rightStick + 3 + d) % 3); c = true; }
    else if (l == "Turn speed") c = Step(g_set.turnSpeed, d * 15.f, 30, 240);
    else if (l == "HUD tilt") { if (g_set.hudLean > 900) g_set.hudLean = roundf(AutoLean()); c = Step(g_set.hudLean, d * 1.f, -30, 90); }
    else if (l == "Picture") { g_set.picture = (float)(((int)g_set.picture + 3 + d) % 3); c = true; }
    else if (l == "Menu sounds") c = Step(g_set.menuSound, d * 0.2f, 0, 1);
    else if (l == "Controller") { g_set.controller = (float)(((int)g_set.controller + 3 + d) % 3); c = true; }
    else if (l == "Part") { g_part = (g_part + kPartCount + d) % kPartCount; parts::Pulse(g_part); return true; }
    else if (l == "Left and right") c = Step(g_set.part[g_part].x, d * 2.f, -100, 100);
    else if (l == "Up and down") c = Step(g_set.part[g_part].y, d * 2.f, -100, 100);
    else if (l == "Size") { float& z = g_set.part[g_part].size; if (z == 0) { if (d > 0) { z = 0.4f; c = true; } } else if (d < 0 && z < 0.42f) { z = 0; c = true; } else c = Step(z, d * 0.05f, 0.4f, 3); }
    else if (l == "HUD size") c = Step(g_set.hudSize, d * 0.05f, 0.4f, 2.5f);
    else if (l == "HUD left and right") c = Step(g_set.hudSide, d * 0.05f, -1.5f, 1.5f);
    else if (l == "HUD up and down") c = Step(g_set.hudUp, d * 0.05f, -1.5f, 1.5f);
    else if (l == "HUD distance") c = Step(g_set.hudDistance, d * 0.05f, 0.4f, 5);
    else if (l == "Menu size") c = m = Step(g_set.menuSize, d * 0.05f, 0.6f, 1.6f);
    else if (l == "Menu left and right") c = m = Step(g_set.menuSide, d * 0.05f, -1, 1);
    else if (l == "Menu up and down") c = m = Step(g_set.menuHeight, d * 0.05f, -0.8f, 0.8f);
    else if (l == "Menu distance") c = m = Step(g_set.menuDistance, d * 0.05f, 0.4f, 2.5f);
    if (c) { SaveSettings(); LogSettings(l.c_str()); }
    if (m) Moved("placement row");
    return c;
}
static void SetOpen(bool open, const char* how) {
    if (open == g_open) return;
    g_open = open; if (open) Moved("opened");
    sound::Play(open ? sound::Open : sound::Close);
    Log("MENU %s (%s)", open ? "opened" : "closed", how);
}
static double g_shotAt = 0;
static void Press(const std::string& l) {
    if (l.rfind("Load ", 0) == 0) {
        if (l != g_armed || Now() - g_armedAt > 5) { g_armed = l; g_armedAt = Now(); return; }
        g_armed.clear(); if (l == "Load VR baseline settings") gameset::Baseline(); else gameset::Fastest();
    }
    else if (l == "Recenter") wxr::Recenter("mod menu");
    else if (l == "Take snapshot") { SetOpen(false, "snapshot"); g_shotAt = Now() + 0.3; }
    else if (l == "Reset to defaults") { float w = g_set.windowSet; g_set = kDefaults; g_set.windowSet = w; SaveSettings(); LogSettings("reset to defaults"); Moved("reset to defaults"); }
    else if (l == "Reset this part") { g_set.part[g_part] = PartSet(); SaveSettings(); LogSettings("reset one HUD part"); }
    else if (l == "Reset all parts") { for (auto& p : g_set.part) p = PartSet(); SaveSettings(); LogSettings("reset all HUD parts"); }
    else if (l == "Close") SetOpen(false, "Close row");
}
static void Snapshot() {
    static bool was = false; if (!g_open && !was) return;  // nothing to draw
    was = g_open; wxr::MenuSnapshot s; s.visible = g_open; s.problem = wxr::GetState() == wxr::Failed;
    s.tabCount = (int)g_tabs.size(); s.tab = g_tab;
    for (int i = 0; i < s.tabCount; i++) strcpy_s(s.tabs[i], g_tabs[i].name);
    const Tab& t = g_tabs[g_tab];
    s.rowCount = (int)t.rows.size(); s.row = g_row;
    for (int i = 0; i < s.rowCount; i++) {
        strcpy_s(s.rows[i].label, t.rows[i].label);
        ValueText(t.rows[i].label, s.rows[i].value, sizeof s.rows[i].value);
        s.rows[i].button = t.rows[i].kind == Button;
    }
    Tip(t.rows[g_row].label, s.explain, sizeof s.explain);
    strcpy_s(s.hint, g_lastKeyboard ? "Page Up Down: tabs     Arrow keys: choose and change     Enter: select     Insert or Esc: close"
                                    : ds::Names() ? "L1 R1: tabs     Up Down: choose     Left Right: change     Cross: select     Circle: close"
                                    : "LB RB: tabs     Up Down: choose     Left Right: change     A: select     B: close");
    sprintf_s(s.readout, "Headset %.0f Hz  \xC2\xB7  %d x %d per eye  \xC2\xB7  %s", g_capHz, wxr::EyeWidth(), wxr::EyeHeight(), wxr::RuntimeName()[0] ? wxr::RuntimeName() : "no OpenXR");
    sprintf_s(s.version, "%s, build %d", MOD_VERSION, MOD_BUILD);
    s.playstation = ds::Names() && !g_lastKeyboard;
    s.size = g_set.menuSize; s.height = g_set.menuHeight; s.distance = g_set.menuDistance; s.side = g_set.menuSide; s.placement = g_placement; s.cause = g_cause;
    wxr::SetMenu(s);
}

// Repeat for held directions: first step at once, then after 0.4 s every 0.12 s.
struct Repeat { double since = -1, last = 0; bool Step(bool held, double now) {
    if (!held) { since = -1; return false; }
    if (since < 0) { since = now; last = now; return true; }
    if (now - since > 0.4 && now - last > 0.12) { last = now; return true; }
    return false; } };
static Repeat g_rUp, g_rDown, g_rLeft, g_rRight;
static bool g_prevA, g_prevB, g_prevLB, g_prevRB, g_prevIns, g_prevEnter, g_prevEsc, g_prevPgUp, g_prevPgDn;

static bool OurWindowFocused() {
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
static bool Key(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

static uint16_t g_labPad = 0; static double g_labUntil = 0;
static void LabKey(const std::string& k) {  // lab: press menu buttons from the command file
    static const struct { const char* n; uint16_t b; } keys[] = {{"up", PadUp}, {"down", PadDown}, {"left", PadLeft}, {"right", PadRight}, {"a", PadA}, {"b", PadB}, {"lb", PadLB}, {"rb", PadRB}};
    if (k == "open") { SetOpen(!g_open, "lab"); return; }
    for (auto& e : keys) if (k == e.n) { g_labPad = e.b; g_labUntil = Now() + 0.08; }
}

static void Update(double now) {
    if (g_tabs.empty()) Build();
    if (g_shotAt > 0 && now > g_shotAt) { g_shotAt = 0; TakeSnapshot(nullptr); }
    bool kb = OurWindowFocused();
    uint16_t b = (now - g_padSeen < 0.5) ? g_padButtons : 0; if (now < g_labUntil) b |= g_labPad;
    int16_t ly = (now - g_padSeen < 0.5) ? g_padLY : 0, lx = (now - g_padSeen < 0.5) ? g_padLX : 0;
    bool ins = kb && Key(VK_INSERT);
    // Open or close: both sticks held 0.5 s, or Insert (one press, one toggle).
    bool both = (b & PadL3) && (b & PadR3);
    if (both) { if (g_bothSticksSince < 0) g_bothSticksSince = now; if (!g_comboUsed && now - g_bothSticksSince > 0.5) { g_comboUsed = true; g_lastKeyboard = false; SetOpen(!g_open, "both sticks"); } }
    else { g_bothSticksSince = -1; g_comboUsed = false; }
    if (ins && !g_prevIns) { g_lastKeyboard = true; SetOpen(!g_open, "Insert"); }
    g_prevIns = ins;
    bool keys = kb && (Key(VK_UP) || Key(VK_DOWN) || Key(VK_LEFT) || Key(VK_RIGHT) || Key(VK_RETURN) || Key(VK_ESCAPE) || Key(VK_BACK) || Key(VK_PRIOR) || Key(VK_NEXT) || ins);
    bool anyHeld = b != 0 || abs(ly) > 8000 || abs(lx) > 8000 || keys;
    // After closing, the game gets input back only once every key and button has been up for 0.15 s, so the release
    // itself (Unity's GetKeyUp, for example Esc opening the game's pause menu) never reaches the game.
    static double releasedSince = -1;
    if (g_open) { g_block = true; releasedSince = -1; }
    else if (g_block) {
        if (anyHeld) releasedSince = -1;
        else if (releasedSince < 0) releasedSince = now;
        else if (now - releasedSince > 0.15) { g_block = false; Log("MENU input back to the game"); }
    }
    if (g_open) {
        if (keys) g_lastKeyboard = true; else if (b || abs(ly) > 8000 || abs(lx) > 8000) g_lastKeyboard = false;
        const Tab& t = g_tabs[g_tab];
        bool up = (b & PadUp) || ly > 16000 || (kb && Key(VK_UP));
        bool down = (b & PadDown) || ly < -16000 || (kb && Key(VK_DOWN));
        bool left = (b & PadLeft) || lx < -16000 || (kb && Key(VK_LEFT));
        bool right = (b & PadRight) || lx > 16000 || (kb && Key(VK_RIGHT));
        bool a = (b & PadA) || (kb && Key(VK_RETURN));
        bool back = (b & PadB) || (kb && (Key(VK_ESCAPE) || Key(VK_BACK)));
        bool lb = (b & PadLB) || (kb && Key(VK_PRIOR)), rb = (b & PadRB) || (kb && Key(VK_NEXT));
        int rows = (int)t.rows.size();
        if (g_rUp.Step(up, now)) { g_row = (g_row + rows - 1) % rows; g_armed.clear(); sound::Play(sound::Move); }
        if (g_rDown.Step(down, now)) { g_row = (g_row + 1) % rows; g_armed.clear(); sound::Play(sound::Move); }
        const Row& r = t.rows[g_row];
        if (r.kind == Value) {
            auto change = [&](Repeat& rep, bool held, int d) {  // at the end of a row: one low note, not one per repeat
                if (!rep.Step(held, now)) return; bool c = Change(r.label, d);
                if (c || rep.since == now) sound::Play(c ? sound::Change : sound::Refused);
            };
            change(g_rLeft, left, -1); change(g_rRight, right, +1);
        } else { g_rLeft.Step(false, now); g_rRight.Step(false, now); }
        if (a && !g_prevA && r.kind == Button) { sound::Play(sound::Change); Press(r.label); }
        if (back && !g_prevB) SetOpen(false, "back");
        if ((lb && !g_prevLB) || (rb && !g_prevRB)) {
            g_rowPerTab[g_tab] = g_row;
            g_tab = (g_tab + (int)g_tabs.size() + (rb && !g_prevRB ? 1 : -1)) % (int)g_tabs.size();
            g_row = g_rowPerTab[g_tab]; sound::Play(sound::Tab);
        }
        g_prevA = a; g_prevB = back; g_prevLB = lb; g_prevRB = rb;
    } else {
        g_prevA = (b & PadA) || (kb && Key(VK_RETURN)); g_prevB = (b & PadB) || (kb && (Key(VK_ESCAPE) || Key(VK_BACK)));
        g_prevLB = (b & PadLB) || (kb && Key(VK_PRIOR)); g_prevRB = (b & PadRB) || (kb && Key(VK_NEXT));
    }
    Snapshot();
}

}  // namespace menu

// ---------------------------------------------------------------- input hooks: the game gets nothing while the menu blocks
struct XInputStateGame { int PacketNumber; uint16_t wButtons; uint8_t lt, rt; int16_t lx, ly, rx, ry; };
typedef int (*XInputGetState_t)(int, XInputStateGame*, MethodInfo*);
static XInputGetState_t oXInputGetState;
static uint32_t g_xinputCalls = 0;
// The game's reader calls the DLL's function, and one DLL can call another: only the outermost hook reads and blanks the pad,
// or the outer one would record the inner one's blank.
static thread_local int t_padDepth = 0;
// In play the left stick is turned to match the view, and the right stick is ours unless the game needs it for lock-on.
template <class S> static void TurnSticks(S* st) {
    float a = g_stickTurn;
    if (fabsf(a) > 0.002f && (st->lx || st->ly)) {
        float x = st->lx, y = st->ly, c = cosf(a), s = sinf(a);
        st->lx = (int16_t)Limit(roundf(x * c + y * s), -32767, 32767); st->ly = (int16_t)Limit(roundf(y * c - x * s), -32767, 32767);
    }
    if (g_stickOurs) st->rx = st->ry = 0;
}
static int hkXInputGetState(int idx, XInputStateGame* st, MethodInfo* m) {
    t_padDepth++; int r = oXInputGetState(idx, st, m); t_padDepth--;
    g_xinputCalls++;
    if (r == 0 && st) {
        ds::Pressed(st->wButtons);
        if (st->wButtons || st->lx || st->ly || st->rx || Now() - menu::g_padSeen > 0.05) {
            menu::g_padButtons = st->wButtons; menu::g_padLX = st->lx; menu::g_padLY = st->ly; menu::g_padRX = st->rx; menu::g_padSeen = Now();
        }
        if (menu::g_block) { int pn = st->PacketNumber; memset(st, 0, sizeof *st); st->PacketNumber = pn; } else TurnSticks(st);
    }
    return r;
}
// The game's pad reads did not go through J2i's XInputGetState in testing (0 calls), so the exported
// XInputGetState of every loaded XInput DLL (xinput1_3, xinput1_4, xinput9_1_0 are all loaded) is hooked as well.
struct XInputStateNative { DWORD dwPacketNumber; uint16_t wButtons; uint8_t lt, rt; int16_t lx, ly, rx, ry; };
typedef DWORD(WINAPI* XGetState_t)(DWORD, XInputStateNative*);
static XGetState_t oXGet[4];
static uint32_t g_xinputNativeCalls = 0;
static DWORD FilterNative(DWORD r, XInputStateNative* st) {
    g_xinputNativeCalls++;
    if (t_padDepth > 0) return r;
    if (r == 0 && st) {
        ds::Pressed(st->wButtons);
        if (st->wButtons || st->lx || st->ly || st->rx || Now() - menu::g_padSeen > 0.05) {
            menu::g_padButtons = st->wButtons; menu::g_padLX = st->lx; menu::g_padLY = st->ly; menu::g_padRX = st->rx; menu::g_padSeen = Now();
        }
        if (menu::g_block) { DWORD pn = st->dwPacketNumber; memset(st, 0, sizeof *st); st->dwPacketNumber = pn; } else TurnSticks(st);
    }
    return r;
}
static DWORD WINAPI hkXGet0(DWORD i, XInputStateNative* s) { t_padDepth++; DWORD r = oXGet[0](i, s); t_padDepth--; return FilterNative(ds::Show(r, i, s), s); }
static DWORD WINAPI hkXGet1(DWORD i, XInputStateNative* s) { t_padDepth++; DWORD r = oXGet[1](i, s); t_padDepth--; return FilterNative(ds::Show(r, i, s), s); }
static DWORD WINAPI hkXGet2(DWORD i, XInputStateNative* s) { t_padDepth++; DWORD r = oXGet[2](i, s); t_padDepth--; return FilterNative(ds::Show(r, i, s), s); }
static DWORD WINAPI hkXGet3(DWORD i, XInputStateNative* s) { t_padDepth++; DWORD r = oXGet[3](i, s); t_padDepth--; return FilterNative(ds::Show(r, i, s), s); }
// The slot to show the DualSense in: the first empty one, but only while no real pad is connected, so a DualSense that Steam
// already turns into an Xbox pad is never there twice. With the Controller row on PlayStation it always gets slot 0.
static int ds::PickSlot() {
    if (g_set.controller == 2) return 0;
    XGetState_t f = oXGet[0] ? oXGet[0] : oXGet[1] ? oXGet[1] : oXGet[2] ? oXGet[2] : oXGet[3]; if (!f) return -1;
    XInputStateNative s; int slot = -1, real = -1; t_probe = true; t_padDepth++;
    for (int i = 0; i < 4; i++) { if (f(i, &s) == 0) { if (real < 0) real = i; } else if (slot < 0) slot = i; }
    t_probe = false; t_padDepth--;
    static int was = -9; int now = real >= 0 ? -2 - real : slot;
    if (now != was) { was = now; if (real >= 0) Log("DUALSENSE not shown to the game: an Xbox pad is in slot %d (Steam Input or a second pad)", real); else Log("DUALSENSE shown to the game as Xbox pad %d", slot); }
    return real >= 0 ? -1 : slot;
}
static bool g_xHooked[4];
static void HookXInputDlls() {
    static const wchar_t* dlls[4] = {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll", L"xinput1_2.dll"};
    static void* det[4] = {(void*)&hkXGet0, (void*)&hkXGet1, (void*)&hkXGet2, (void*)&hkXGet3};
    for (int i = 0; i < 4; i++) {
        if (g_xHooked[i]) continue;
        HMODULE h = GetModuleHandleW(dlls[i]);
        if (!h) continue;
        void* f = (void*)GetProcAddress(h, "XInputGetState");
        g_xHooked[i] = true;
        if (!f) continue;
        MH_STATUS a = MH_CreateHook(f, det[i], (void**)&oXGet[i]), b = MH_EnableHook(f);
        Log("HOOK %ls XInputGetState %s", dlls[i], (a == MH_OK && b == MH_OK) ? "in place" : "FAILED");
    }
}
// IL2CPP calls Unity's input icalls directly from each caller, so hooking the managed wrappers (below) misses most
// reads: the game's Esc still opened its pause menu after the mod menu closed. The icalls themselves
// (UnityPlayer functions found with il2cpp_resolve_icall) are hooked too.
typedef bool (*IcallKey_t)(int);
typedef bool (*IcallKeyStr_t)(void*);
typedef bool (*IcallAny_t)();
static IcallKey_t oIK[3]; static IcallKeyStr_t oIKS[3]; static IcallAny_t oIA[2];
static uint32_t g_keyBlocked = 0;
static bool hkIK0(int k) { if (menu::g_block) { g_keyBlocked++; return false; } return oIK[0](k); }
static bool hkIK1(int k) { if (menu::g_block) { g_keyBlocked++; return false; } return oIK[1](k); }
static bool hkIK2(int k) { if (menu::g_block) { g_keyBlocked++; return false; } return oIK[2](k); }
static bool hkIKS0(void* s) { return menu::g_block ? false : oIKS[0](s); }
static bool hkIKS1(void* s) { return menu::g_block ? false : oIKS[1](s); }
static bool hkIKS2(void* s) { return menu::g_block ? false : oIKS[2](s); }
static bool hkIA0() { return menu::g_block ? false : oIA[0](); }
static bool hkIA1() { return menu::g_block ? false : oIA[1](); }
static void HookInputIcalls() {
    struct { const char* name; void* det; void** orig; } list[] = {
        {"UnityEngine.Input::GetKeyInt", (void*)&hkIK0, (void**)&oIK[0]}, {"UnityEngine.Input::GetKeyDownInt", (void*)&hkIK1, (void**)&oIK[1]},
        {"UnityEngine.Input::GetKeyUpInt", (void*)&hkIK2, (void**)&oIK[2]}, {"UnityEngine.Input::GetKeyString", (void*)&hkIKS0, (void**)&oIKS[0]},
        {"UnityEngine.Input::GetKeyDownString", (void*)&hkIKS1, (void**)&oIKS[1]}, {"UnityEngine.Input::GetKeyUpString", (void*)&hkIKS2, (void**)&oIKS[2]},
        {"UnityEngine.Input::get_anyKey", (void*)&hkIA0, (void**)&oIA[0]}, {"UnityEngine.Input::get_anyKeyDown", (void*)&hkIA1, (void**)&oIA[1]},
    };
    for (auto& e : list) {
        void* f = il2cpp_resolve_icall(e.name);
        MH_STATUS a = f ? MH_CreateHook(f, e.det, e.orig) : MH_ERROR_NOT_EXECUTABLE, b = f ? MH_EnableHook(f) : a;
        Log("HOOK icall %s %s", e.name, (f && a == MH_OK && b == MH_OK) ? "in place" : "FAILED");
    }
}
// This game reads the keyboard and mouse buttons through Windows itself, in its own two classes. Their "in focus" flag is
// what it clears when you alt-tab away: while the menu blocks, they are told the window has no focus.
typedef bool (*PollKeys_t)(void*, float, bool, MethodInfo*);
static PollKeys_t oPollKeys, oPollMouse;
static bool hkPollKeys(void* self, float dt, bool focus, MethodInfo* m) { return oPollKeys(self, dt, focus && !menu::g_block, m); }
static bool hkPollMouse(void* self, float dt, bool focus, MethodInfo* m) { return oPollMouse(self, dt, focus && !menu::g_block, m); }
typedef bool (*GetKey_t)(int, MethodInfo*);
static GetKey_t oGetKeyInt, oGetKeyDownInt, oGetKeyUpInt;
static bool hkGetKeyInt(int k, MethodInfo* m) { return menu::g_block ? false : oGetKeyInt(k, m); }
static bool hkGetKeyDownInt(int k, MethodInfo* m) { return menu::g_block ? false : oGetKeyDownInt(k, m); }
static bool hkGetKeyUpInt(int k, MethodInfo* m) { return menu::g_block ? false : oGetKeyUpInt(k, m); }
typedef bool (*AnyKey_t)(MethodInfo*);
static AnyKey_t oAnyKey, oAnyKeyDown;
static bool hkAnyKey(MethodInfo* m) { return menu::g_block ? false : oAnyKey(m); }
static bool hkAnyKeyDown(MethodInfo* m) { return menu::g_block ? false : oAnyKeyDown(m); }
