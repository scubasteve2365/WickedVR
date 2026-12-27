// HUD PARTS tab: the pieces of the game's HUD, each moved and sized inside the HUD picture. The game keeps every piece in its
// own transform under its HUD object, so the mod only nudges those (nothing is redrawn or copied) and puts them back when a part
// is reset. With every part at its default the game is not touched and nothing is looked for.
namespace parts {
struct Vec2 { float x, y; }; struct RectF { float x, y, w, h; };
struct Part { const char* name; float ax, ay; const char* tip; };  // ax, ay: the point it grows from, in the game's 1920 x 1080 HUD, middle = 0
static const Part kParts[kPartCount] = {
    {"Health", -940, 500, "Your portrait, health, focus, stamina and status effects."},
    {"Weapons and items", -920, -476, "Your weapons, runes, quick items and the wear warning."},
    {"Money", -570, -513, "Your coins."},
    {"Boss bar", 0, -455, "Only on screen in a boss fight or near the plague."},
    {"Time and place", 960, 520, "Clock, weather, place name and difficulty badge."},
    {"New items", -960, -80, "What you just picked up, and skills that went up. Only on screen for a moment."},
    {"Quests", 970, 255, "Bounties and challenges."},
    {"Tips", 0, 510, "The game's hints at the top. Only on screen for a moment."},
    {"Subtitles", 0, -480, "Subtitles and what people say to you. Only on screen while someone talks."},
};
struct Piece { int part; const char* path; void* t = nullptr; unsigned handle = 0; bool ours = false; Vec2 set{}, off{}; Vec3 setScale{}, scale{}; int moved = 0; };
static Piece g_pieces[] = {
    {0, "playerHealthArea/aspectRatio/playerFrame"}, {0, "playerHealthAreaBackground/aspectRatio/playerFrame"},
    {1, "playerEquipment/aspectRatio/playerEquipment"}, {1, "playerEquipment/aspectRatio/playerEquipmentPC"}, {1, "playerDurability/aspectRatio/GameObject"},
    {2, "playerMoney/aspectRatio/money"}, {2, "playerMoney/aspectRatio/layoutGroup"},
    {3, "bossStatsView/canvas/statsGroup"}, {3, "plagueMeter/canvas/statsGroup"},
    {4, "playerTimeOfDay/Canvas/aspectRatio/GameObject"}, {4, "playerTimeOfDay/Canvas/aspectRatio/realmDifficulty"}, {4, "playerTimeOfDay/playerLocation/apectRatio/GameObject"},
    {5, "playerNotifications/newItemsView/grid"}, {5, "playerNotifications/skillLeveledView/grid"},
    {6, "PlayerActivities/Content"}, {7, "playerNotifications/playerHint"},
    {8, "playerSubtitlesView/cinematicDisplayType"}, {8, "playerSubtitlesView/npcDialogueDisplayType"}, {8, "playerSubtitlesView/hybridDisplayType"},
};
static MethodInfo *mFind, *mLPos, *mAPos, *mSetAPos, *mLScale, *mSetLScale, *mRect, *mPivot, *mChildCount, *mChild, *mActive, *mGo;
static void *kHud, *kRect; static void* g_hud = nullptr; static uintptr_t g_hudHandle = 0;
static bool IsRect(void* t) { return t && ((Il2CppObject*)t)->klass == kRect; }
static bool Bind() {
    static int state = 0; if (state) return state > 0;
    kHud = FindClass(GN_NS_GAME, GN_HUD); void* kT = FindClass("UnityEngine", "Transform"); kRect = FindClass("UnityEngine", "RectTransform"); void* kRes = FindClass("UnityEngine", "Resources");
    mFind = kRes ? FindMethod(kRes, "FindObjectsOfTypeAll", 1, "System.Type") : nullptr;
    mLPos = FindMethod(kT, "get_localPosition", 0); mLScale = FindMethod(kT, "get_localScale", 0); mSetLScale = FindMethod(kT, "set_localScale", 1);
    mAPos = FindMethod(kRect, "get_anchoredPosition", 0); mSetAPos = FindMethod(kRect, "set_anchoredPosition", 1);
    mChildCount = FindMethod(kT, "get_childCount", 0); mChild = FindMethod(kT, "GetChild", 1); mRect = FindMethod(kRect, "get_rect", 0); mPivot = FindMethod(kRect, "get_pivot", 0);
    mGo = FindMethod(FindClass("UnityEngine", "Component"), "get_gameObject", 0); mActive = FindMethod(FindClass("UnityEngine", "GameObject"), "get_activeSelf", 0);
    struct { const char* n; void* p; } all[] = {{GN_HUD, kHud}, {"FindObjectsOfTypeAll", mFind}, {"get_localPosition", mLPos}, {"get_localScale", mLScale}, {"set_localScale", mSetLScale}, {"get_anchoredPosition", mAPos}, {"set_anchoredPosition", mSetAPos}, {"get_childCount", mChildCount}, {"GetChild", mChild}};
    state = 1; for (auto& a : all) if (!a.p) { state = -1; Log("PARTS %s NOT FOUND: the HUD PARTS tab does nothing", a.n); }
    return state > 0;
}
static void* Child(void* t, int i) { return ((void* (*)(void*, int, MethodInfo*))mChild->methodPointer)(t, i, mChild); }
static void* Walk(void* t, const char* path) {
    std::istringstream in(path); std::string want;
    while (t && std::getline(in, want, '/')) { void* hit = nullptr; for (int i = 0, n = Get<int>(mChildCount, t); i < n && !hit; i++) { void* c = Child(t, i); if (NameOf(c) == want) hit = c; } t = hit; }
    return t;
}
// The HUD object of this world: looked for once a second until it is there, and again after a world change. The few objects
// kept are held with a handle, so the garbage collector can't reuse them under us.
static bool FindHud() {
    if (Alive(g_hud)) return true;
    static double next = 0; double now = Now(); if (now < next) return false; next = now + 1;
    if (g_hud) { g_hud = nullptr; for (auto& p : g_pieces) { p.t = nullptr; p.ours = false; } }
    typedef void* (*CT)(void*); static CT classType = (CT)GetProcAddress(g_ga, "il2cpp_class_get_type"), typeObj = (CT)GetProcAddress(g_ga, "il2cpp_type_get_object"); if (!classType || !typeObj) return false;
    Il2CppArray* a = ((Il2CppArray * (*)(void*, MethodInfo*)) mFind->methodPointer)(typeObj(classType(kHud)), mFind);
    for (size_t i = 0; a && i < a->max_length; i++) if (Alive(a->data[i]) && NameOf(a->data[i]).find("(Clone)") != std::string::npos) g_hud = a->data[i];
    if (!g_hud) return false;
    il2cpp_gchandle_new((Il2CppObject*)g_hud, false); void* root = Get<void*>(mCompTransform, g_hud); int found = 0; std::string lost;
    for (auto& p : g_pieces) { p.t = Walk(root, p.path); if (!IsRect(p.t)) p.t = nullptr; p.moved = 0; if (p.t) { il2cpp_gchandle_new((Il2CppObject*)p.t, false); found++; } else lost += std::string(" ") + p.path; }
    Log("PARTS HUD found in %.1f ms, %d of %d pieces%s%s", (Now() - now) * 1000, found, (int)std::size(g_pieces), lost.empty() ? "" : ", missing:", lost.c_str());
    return true;
}
static double g_pulseAt = -9; static int g_pulse = -1;
static void Pulse(int part) { g_pulse = part; g_pulseAt = Now(); }  // the chosen part swells for a moment, so you see which one it is
static bool Same(float a, float b) { return fabsf(a - b) < 0.01f; }
static void Update() {
    static bool touched = false; bool any = false; double now = Now(); float swell = now - g_pulseAt < 0.7 ? 0.18f * sinf((float)(now - g_pulseAt) / 0.7f * 3.14159f) : 0;
    for (auto& s : g_set.part) any = any || s.x != 0 || s.y != 0 || s.size != 1;
    if (!any && !touched && swell == 0) return;
    if (!g_inWorld || !Bind() || !FindHud()) return;
    touched = false;
    for (auto& p : g_pieces) {
        if (!p.t || !Alive(p.t)) continue;
        const PartSet& s = g_set.part[p.part]; float size = s.size * (1 + (p.part == g_pulse ? swell : 0)); bool want = s.x != 0 || s.y != 0 || size != 1;
        if (!want && !p.ours) continue;
        Vec2 at = Get<Vec2>(mAPos, p.t); Vec3 sc = Get<Vec3>(mLScale, p.t), lp = Get<Vec3>(mLPos, p.t);
        // Something other than us moved it: the game's own new place is the one to work from.
        bool stay = p.ours && Same(at.x, p.set.x) && Same(at.y, p.set.y); Vec2 base = stay ? Vec2{at.x - p.off.x, at.y - p.off.y} : at;
        if (p.ours && !stay && p.moved++ < 3) Log("PARTS the game moved %s itself", p.path);
        bool keepScale = p.ours && fabsf(sc.x - p.setScale.x) < 0.0005f && fabsf(sc.y - p.setScale.y) < 0.0005f; if (!keepScale) p.scale = sc;
        float lx = lp.x - (stay ? p.off.x : 0), ly = lp.y - (stay ? p.off.y : 0); const Part& k = kParts[p.part];
        Vec2 off = want ? Vec2{(lx - k.ax) * (size - 1) + s.x * 19.2f, (ly - k.ay) * (size - 1) + s.y * 10.8f} : Vec2{0, 0};
        Vec2 to = {base.x + off.x, base.y + off.y}; Vec3 ts = want ? Vec3{p.scale.x * size, p.scale.y * size, p.scale.z} : p.scale;
        if (!Same(to.x, at.x) || !Same(to.y, at.y)) Set<Vec2>(mSetAPos, p.t, to);
        if (fabsf(ts.x - sc.x) > 0.0005f || fabsf(ts.y - sc.y) > 0.0005f) Set<Vec3>(mSetLScale, p.t, ts);
        p.set = to; p.off = off; p.setScale = ts; p.ours = want; touched = touched || want;
    }
}
// Lab: the HUD's tree with places and sizes.
static void Say(const char* what, void* t, int depth, int most) {
    if (!t || depth > most) return;
    Vec3 p = Get<Vec3>(mLPos, t), s = Get<Vec3>(mLScale, t); RectF r{}; Vec2 v{};
    if (IsRect(t) && mRect && mPivot) { r = Get<RectF>(mRect, t); v = Get<Vec2>(mPivot, t); }
    bool on = mGo && mActive ? Get<bool>(mActive, Get<void*>(mGo, t)) : true;
    Log("PART %*s%s '%s' %s at %.0f %.0f %.0f scale %.2f rect %.0f %.0f %.0f x %.0f pivot %.2f %.2f", depth * 2, "", what, NameOf(t).c_str(), on ? "on" : "off", p.x, p.y, p.z, s.x, r.x, r.y, r.w, r.h, v.x, v.y);
    for (int i = 0, n = Get<int>(mChildCount, t); i < n && i < 24; i++) Say("-", Child(t, i), depth + 1, most);
}
static void Probe(int most) {
    if (!Bind() || !FindHud()) { Log("PARTS no HUD yet"); return; }
    if (most > 0) Say("whole", Get<void*>(mCompTransform, g_hud), 0, most); else for (auto& p : g_pieces) Say(p.path, p.t, 0, 0);
}
}  // namespace parts
