// ---------------------------------------------------------------- characters stay visible
// The game hides characters in three ways that only suit its own fixed camera:
//  1. everything outside that camera's view is switched off (CullEntities);
//  2. characters no camera has seen for a few frames are switched off and later removed. The game has its own
//     "always seen near the hero" radius for this, which only has to be switched on;
//  3. a character is tied to the floor it stands on, and fades away together with it.
// Drawing side only: positions are read, nothing in the simulation is written.
static bool g_keep = true; static float g_keepRange = 60;   // lab: keep 0|1 [range in game units]
static void* fViewFrame = nullptr; static size_t offVfCulling, offCsGpu, offNear, offNearOn; static MethodInfo* mCullRoot = nullptr;
static uint8_t* g_gpuCull = nullptr; static int g_nearWas = 0; static bool g_nearOnWas = false;
static uint8_t* GpuCullState() {
    if (!fViewFrame || !offVfCulling || !offCsGpu || !offNear || !offNearOn) return nullptr;
    uint8_t* vf = nullptr; il2cpp_field_static_get_value(fViewFrame, &vf); if (!vf) return nullptr;
    uint8_t* cs = *(uint8_t**)(vf + offVfCulling); return cs ? *(uint8_t**)(cs + offCsGpu) : nullptr;  // first half of the pair
}
static void KeepCharacters() {
    uint8_t* s = GpuCullState(); if (!s) { g_gpuCull = nullptr; return; }
    if (s != g_gpuCull) { g_gpuCull = s; g_nearWas = *(int*)(s + offNear); g_nearOnWas = s[offNearOn] != 0; Log("KEEP the game's own near-the-hero rule: %s, %d units squared", g_nearOnWas ? "on" : "off", g_nearWas); }
    bool on = g_keep && g_inWorld; int want = on ? (int)(g_keepRange * g_keepRange) : g_nearWas; if (on && g_nearOnWas && g_nearWas > want) want = g_nearWas;
    *(int*)(s + offNear) = want; s[offNearOn] = on || g_nearOnWas;
}
typedef bool (*OutOf_t)(void*, void*, void*, MethodInfo*); static OutOf_t oOutOf;
static bool hkOutOf(void* frame, void* view, void* culling, MethodInfo* m) {
    bool out = oOutOf(frame, view, culling, m); if (!out || !g_keep || !g_inWorld || !g_haveFocus || !mCullRoot) return out;
    Vec3 p{}; ((void* (*)(Vec3*, void*, void*, MethodInfo*))mCullRoot->methodPointer)(&p, frame, view, mCullRoot);
    float x = p.x - g_focus.x, y = p.y - g_focus.y, z = p.z - g_focus.z; if (!(x * x + y * y + z * z < g_keepRange * g_keepRange)) return true;
    g_kept++; return false;
}
typedef void (*Bind_t)(void*, void*, MethodInfo*); static Bind_t oBind;
static void hkBind(void* s, void* group, MethodInfo* m) {
    static int said = 0; if (group && said < 5) { said++; Log("KEEP %s stands on something that can fade: %s", NameOf(s).c_str(), g_keep ? "not tied to it" : "tied to it"); }
    if (!g_keep) oBind(s, group, m);
}
static void Hook(MethodInfo* m, void* detour, void** orig, const char* name);  // Setup.inc
static void SetupKeep() {
    void *vf = FindClass(GN_NS_LOOP, GN_VIEW_FRAME), *cs = FindClass(GN_NS_CULLING, GN_CULL_STATE), *gs = FindClass(GN_NS_CULLING, GN_CULL_GPU_STATE), *ce = FindClass(GN_NS_CULLING, GN_CULL_ENTITIES);
    fViewFrame = vf ? il2cpp_class_get_field_from_name(vf, GN_VIEW_FRAME_NOW) : nullptr; Log("HOOKMAP field %s %s", GN_VIEW_FRAME_NOW, fViewFrame ? "found" : "NOT FOUND");
    offVfCulling = Off(vf, GN_VIEW_FRAME_CULLING); offCsGpu = Off(cs, GN_CULL_GPU); offNear = Off(gs, GN_CULL_NEAR); offNearOn = Off(gs, GN_CULL_NEAR_ON);
    mCullRoot = ce ? FindMethod(ce, GN_CULL_ROOT, 2) : nullptr; Log("HOOKMAP %s %s", GN_CULL_ROOT, mCullRoot ? "found" : "NOT FOUND");
    Hook(ce ? FindMethod(ce, GN_CULL_OUT, 3) : nullptr, (void*)&hkOutOf, (void**)&oOutOf, GN_CULL_ENTITIES "." GN_CULL_OUT);
    void* cv = FindClass(GN_NS_GAME, GN_CHARACTER); Hook(cv ? FindMethod(cv, GN_CHARACTER_BIND, 1) : nullptr, (void*)&hkBind, (void**)&oBind, GN_CHARACTER "." GN_CHARACTER_BIND);
}
// Lab: every character the game holds, and whether it can be seen.
static void ListCharacters() {
    static MethodInfo *all, *inKids, *getGo, *active, *enabled, *visible, *fading, *fader;
    if (!all) {
        void *r = FindClass("UnityEngine", "Resources"), *c = FindClass("UnityEngine", "Component"), *g = FindClass("UnityEngine", "GameObject"), *n = FindClass("UnityEngine", "Renderer"), *f = FindClass(GN_NS_GAME, GN_FADER);
        all = FindMethod(r, "FindObjectsOfTypeAll", 1, "System.Type"); inKids = FindMethod(g, "GetComponentsInChildren", 2, "System.Type,System.Boolean"); getGo = FindMethod(c, "get_gameObject", 0);
        active = FindMethod(FindClass("UnityEngine", "Behaviour"), "get_isActiveAndEnabled", 0); enabled = FindMethod(n, "get_enabled", 0); visible = FindMethod(n, "get_isVisible", 0); fading = FindMethod(f, "IsRendererFading", 1); fader = FindMethod(f, "get_Instance", 0);
    }
    typedef void* (*CT)(void*); static CT classType = (CT)GetProcAddress(g_ga, "il2cpp_class_get_type"), typeObj = (CT)GetProcAddress(g_ga, "il2cpp_type_get_object");
    if (!all || !inKids || !getGo || !active || !enabled || !visible || !fading || !fader || !classType || !typeObj) { Log("CHARS not available: %d %d %d %d %d %d %d %d", !!all, !!inKids, !!getGo, !!active, !!enabled, !!visible, !!fading, !!fader); return; }
    void* fs = SGet<void*>(fader); void* rt = typeObj(classType(FindClass("UnityEngine", "Renderer")));
    Il2CppArray* a = ((Il2CppArray * (*)(void*, MethodInfo*)) all->methodPointer)(typeObj(classType(FindClass(GN_NS_GAME, GN_CHARACTER))), all); int n = 0, on = 0, seen = 0, faded = 0;
    for (size_t i = 0; a && i < a->max_length; i++) {
        void* c = a->data[i]; if (!Alive(c)) continue;
        Vec3 p = Get<Vec3>(mTrPos, Get<void*>(mCompTransform, c)); float x = p.x - g_focus.x, y = p.y - g_focus.y, z = p.z - g_focus.z, d = sqrtf(x * x + y * y + z * z); if (d > 300) continue;
        void* go = Get<void*>(getGo, c); bool act = Get<bool>(active, c); int rn = 0, re = 0, rv = 0, rf = 0;
        Il2CppArray* k = ((Il2CppArray * (*)(void*, void*, bool, MethodInfo*)) inKids->methodPointer)(go, rt, true, inKids);
        for (size_t j = 0; k && j < k->max_length; j++) { void* r = k->data[j]; if (!r) continue; rn++; re += Get<bool>(enabled, r); rv += Get<bool>(visible, r); rf += ((bool (*)(void*, void*, MethodInfo*))fading->methodPointer)(fs, r, fading); }
        n++; on += act; seen += rv > 0; faded += rf > 0;
        Log("CHAR %s at %.1f %.1f %.1f, %.1f units from the hero, %s, renderers %d enabled %d drawn %d fading %d", NameOf(c).c_str(), p.x, p.y, p.z, d, act ? "on" : "OFF", rn, re, rv, rf);
    }
    Log("CHARS %d within 300 units: %d on, %d drawn, %d fading; keep %d", n, on, seen, faded, g_keep);
}
