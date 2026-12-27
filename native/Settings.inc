// ---------------------------------------------------------------- settings (WickedVR\WickedVR.ini), saved at every change
enum { kPartCount = 9 };
struct PartSet { float x = 0, y = 0, size = 1; };  // a piece of the HUD: percent of the HUD's width and height, times its own size (0 = hidden)
struct Settings {
    float worldSize = 1.0f;      // 1 = ten game units to the metre: the hero stands about 18 cm tall
    float worldDistance = 1.3f;  // metres from your eyes to the hero, along the line you look down on them
    float worldHeight = 0.0f;    // metres the whole world is raised or lowered
    float resolution = 1.0f;
    int hudMode = 0;             // 0 fixed in the room, 1 follows the head, 2 hidden
    float hudLean = 999;         // degrees the fixed HUD leans back, 0 upright; 999 = automatic, square to your line to the hero
    float rightStick = 1;        // 0 off, 1 turns the view smoothly, 2 in steps
    float turnSpeed = 90;        // degrees a second
    float picture = 0;           // flat panels: 0 Auto, 1 Steady (drawn into the eye pictures), 2 Panel (quad layers)
    float controller = 0;        // button names: 0 Auto, 1 Xbox, 2 PlayStation (a DualSense then also wins over an Xbox pad)
    float hudSize = 1.0f, hudSide = 0.0f, hudUp = 0.0f, hudDistance = 1.2f;
    float menuSize = 1.0f, menuSide = 0.0f, menuHeight = -0.05f, menuDistance = 0.9f;
    float menuSound = 0.6f;      // volume of the menu sounds, 0 = off
    float windowSet = 0;         // 1 once the first run has put the game in a 1920x1080 window
    PartSet part[kPartCount];
};
static const Settings kDefaults;
static Settings g_set;
static std::map<std::string, float> g_rates;  // highest refresh rate each headset has reported

static std::wstring IniPath() { return g_gameDir + L"WickedVR\\WickedVR.ini"; }
#define SETTINGS_LIST(F) F(worldSize) F(worldDistance) F(worldHeight) F(resolution) F(rightStick) F(turnSpeed) F(picture) F(controller) F(hudLean) F(hudSize) F(hudSide) F(hudUp) F(hudDistance) F(menuSize) F(menuSide) F(menuHeight) F(menuDistance) F(menuSound) F(windowSet)
static void SaveSettings() {
    std::wstring tmp = IniPath() + L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"w"); if (!f) { Log("SETTINGS could not be saved"); return; }
    fprintf(f, "; No Rest for the Wicked VR settings, written by the mod menu\n");
#define F(n) fprintf(f, #n "=%.3f\n", g_set.n);
    SETTINGS_LIST(F)
#undef F
    fprintf(f, "hudMode=%d\n", g_set.hudMode);
    for (int i = 0; i < kPartCount; i++) if (const PartSet& p = g_set.part[i]; p.x != 0 || p.y != 0 || p.size != 1) fprintf(f, "part %d=%.0f %.0f %.2f\n", i, p.x, p.y, p.size);
    for (auto& r : g_rates) fprintf(f, "rate %s=%.2f\n", r.first.c_str(), r.second);
    fclose(f);
    if (!MoveFileExW(tmp.c_str(), IniPath().c_str(), MOVEFILE_REPLACE_EXISTING)) Log("SETTINGS could not be saved");
}
static float Limit(float v, float lo, float hi) { return !(v >= lo) ? lo : v > hi ? hi : v; }
static void LimitSettings() {
    g_set.worldSize = Limit(g_set.worldSize, 0.2f, 5); g_set.worldDistance = Limit(g_set.worldDistance, 0.4f, 6); g_set.worldHeight = Limit(g_set.worldHeight, -1.5f, 1.5f);
    g_set.resolution = Limit(g_set.resolution, 0.5f, 1.5f); g_set.hudMode = g_set.hudMode < 0 || g_set.hudMode > 2 ? 0 : g_set.hudMode;
    g_set.hudSize = Limit(g_set.hudSize, 0.4f, 2.5f); g_set.hudSide = Limit(g_set.hudSide, -1.5f, 1.5f); g_set.hudUp = Limit(g_set.hudUp, -1.5f, 1.5f); g_set.hudDistance = Limit(g_set.hudDistance, 0.4f, 5);
    for (auto& p : g_set.part) { p.x = Limit(p.x, -100, 100); p.y = Limit(p.y, -100, 100); p.size = p.size < 0.35f ? 0 : Limit(p.size, 0.4f, 3); }
    if (g_set.hudLean < 900) g_set.hudLean = Limit(g_set.hudLean, -30, 90);
    g_set.rightStick = roundf(Limit(g_set.rightStick, 0, 2)); g_set.turnSpeed = Limit(g_set.turnSpeed, 30, 240); g_set.picture = roundf(Limit(g_set.picture, 0, 2)); g_set.controller = roundf(Limit(g_set.controller, 0, 2)); g_set.menuSound = Limit(g_set.menuSound, 0, 1);
    g_set.menuSize = Limit(g_set.menuSize, 0.6f, 1.6f); g_set.menuSide = Limit(g_set.menuSide, -1, 1); g_set.menuHeight = Limit(g_set.menuHeight, -0.8f, 0.8f); g_set.menuDistance = Limit(g_set.menuDistance, 0.4f, 2.5f);
}
static void LoadSettings() {
    std::ifstream f(IniPath()); std::string line; int n = 0;
    while (std::getline(f, line)) {
        size_t eq = line.find('='); if (line.empty() || line[0] == ';' || eq == std::string::npos) continue;
        std::string k = line.substr(0, eq); float v = (float)atof(line.c_str() + eq + 1); n++;
        if (k.rfind("part ", 0) == 0) { int i = atoi(k.c_str() + 5); PartSet p; if (i >= 0 && i < kPartCount && sscanf_s(line.c_str() + eq + 1, "%f %f %f", &p.x, &p.y, &p.size) == 3) g_set.part[i] = p; continue; }
        if (k.rfind("rate ", 0) == 0) { if (v >= 30 && v <= 250) g_rates[k.substr(5)] = v; continue; }
#define F(name) if (k == #name) g_set.name = v;
        SETTINGS_LIST(F)
#undef F
        if (k == "hudMode") g_set.hudMode = (int)v;
    }
    LimitSettings();
    Log("SETTINGS %s (%d lines)", n ? "loaded" : "none saved yet, defaults used", n);
}
static void LogSettings(const char* why) {
    Log("SET %s: world size %.2f distance %.2f height %+.2f, resolution %.2f, HUD mode %d size %.2f side %+.2f up %+.2f distance %.2f, menu size %.2f side %+.2f height %+.2f distance %.2f, HUD lean %.0f, right stick %.0f at %.0f, picture %.0f, controller %.0f, menu sound %.1f", why,
        g_set.worldSize, g_set.worldDistance, g_set.worldHeight, g_set.resolution, g_set.hudMode, g_set.hudSize, g_set.hudSide, g_set.hudUp, g_set.hudDistance,
        g_set.menuSize, g_set.menuSide, g_set.menuHeight, g_set.menuDistance, g_set.hudLean, g_set.rightStick, g_set.turnSpeed, g_set.picture, g_set.controller, g_set.menuSound);
    for (int i = 0; i < kPartCount; i++) if (const PartSet& p = g_set.part[i]; p.x != 0 || p.y != 0 || p.size != 1) Log("SET HUD part %d: %+.0f%% %+.0f%% size %.2f", i, p.x, p.y, p.size);
}
