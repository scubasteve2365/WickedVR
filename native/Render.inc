// ---------------------------------------------------------------- the open world view
// The world is a miniature that stands upright in the room. Its fixed point is the hero (what the game's camera looks
// at, smoothed): that point sits a set distance from your eyes, a little below them. The game camera's own tilt, shake
// and zoom never reach your eyes. Only the camera's matrices change, and only while an eye is drawn; the simulation,
// the player camera and its Transform are never touched.
static MethodInfo *mPcTargetPos, *mPcGameplay, *mPcCineWeight, *mPcRigWeight, *mLoadShowing, *mWhiteTex, *mBlackTex;
static void *kPlayerCamera, *fPcAll; static size_t offPcCamera, offPcTarget;
static std::vector<size_t> g_eyeOffSwitches;   // asset switches held off while an eye is drawn


static const float kUnitsPerMetre = 10.0f, kLookDown = 43.0f * 0.01745329f;  // the hero is 43 degrees below eye level, like the game's own camera
static bool g_vr = true, g_fx = false, g_ownCull = true, g_hudOn = true, g_remap = true, g_same = false;  // lab switches
static float g_cullPad = 1.1f, g_bend = 0; static int g_forceMode = 0;  // 1 world, 2 window
static float g_head[5] = {};       // lab: extra head offset x y z in metres, yaw pitch in degrees
static bool g_wantSnap = false, g_wantInfo = false, g_wantShot = false, g_fresh = false; static char g_shotName[80];
static Il2CppObject *g_eyeView[4], *g_eyeRT[4];  // left, right, HUD over black, HUD over white
static int g_eyeW = 0, g_eyeH = 0, g_hudW = 0, g_hudH = 0, g_scrW = 0, g_scrH = 0;
static int g_lastFrame = -1; static uint32_t g_frames = 0, g_pairs = 0, g_fails = 0;
static double g_eyeCpu = 0, g_eyeCpuMax = 0, g_hudCpu = 0, g_retryAt = 0; static uint64_t g_snapNo = 0;
static const char* g_step = "";
static void* g_playerCam = nullptr; static void* g_loadApi = nullptr;
static bool g_inWorld = false; static const char* g_modeWhy = "start";
static float g_yaw = 0, g_turn = 0, g_camYaw = 0; static Vec3 g_focus{};  // the area's facing, the player's own turn on top, the game camera's facing now
static bool g_eyeFade = true;       // lab: things fade for your eyes instead of the game's camera
 static bool g_haveFocus = false;
static wxr::Views g_now;           // the headset pose this frame is drawn with

static Mat4 Mul(const Mat4& a, const Mat4& b) {
    Mat4 r; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { float s = 0; for (int k = 0; k < 4; k++) s += a.m[k * 4 + i] * b.m[j * 4 + k]; r.m[j * 4 + i] = s; }
    return r;
}
static Mat4 Ident() { Mat4 r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1; return r; }
static Vec3 Turn(const float* q, Vec3 v) {
    Vec3 t{2 * (q[1] * v.z - q[2] * v.y), 2 * (q[2] * v.x - q[0] * v.z), 2 * (q[0] * v.y - q[1] * v.x)};
    return {v.x + q[3] * t.x + (q[1] * t.z - q[2] * t.y), v.y + q[3] * t.y + (q[2] * t.x - q[0] * t.z), v.z + q[3] * t.z + (q[0] * t.y - q[1] * t.x)};
}
static void TurnMul(const float* a, const float* b, float* o) {
    float r[4] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                  a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    memcpy(o, r, sizeof r);
}
static float UnitsPerMetre() { return kUnitsPerMetre / g_set.worldSize; }
static Vec3 HeroSpot() { return {0, -sinf(kLookDown) * g_set.worldDistance + g_set.worldHeight, -cosf(kLookDown) * g_set.worldDistance}; }
// World to room, in game units: the hero's point goes to its spot in the recenter frame (x right, y up, z back).
static Mat4 WorldToRoom() {
    float s = sinf(g_yaw + g_turn), c = cosf(g_yaw + g_turn), u = UnitsPerMetre(); Vec3 h = HeroSpot(); Mat4 m = Ident();
    M(m, 0, 0) = c; M(m, 0, 2) = -s; M(m, 0, 3) = -(c * g_focus.x - s * g_focus.z) + h.x * u;
    M(m, 1, 3) = -g_focus.y + h.y * u;
    M(m, 2, 0) = -s; M(m, 2, 2) = -c; M(m, 2, 3) = (s * g_focus.x + c * g_focus.z) + h.z * u;
    return m;
}
static Vec3 HeadMid() { return {(g_now.local[0][0] + g_now.local[1][0]) / 2, (g_now.local[0][1] + g_now.local[1][1]) / 2, (g_now.local[0][2] + g_now.local[1][2]) / 2}; }
static Vec3 RoomToWorld(Vec3 p) {  // metres in the recenter frame to the game's world
    float s = sinf(g_yaw + g_turn), c = cosf(g_yaw + g_turn), u = UnitsPerMetre(); Mat4 w = WorldToRoom();
    float a = p.x * u - M(w, 0, 3), b = p.z * u - M(w, 2, 3); return {c * a - s * b, p.y * u - M(w, 1, 3), -s * a - c * b};
}
static Mat4 RoomToEye(int e, const wxr::Views& v) {
    float u = UnitsPerMetre(); Vec3 p{v.local[e][0], v.local[e][1], v.local[e][2]}; float q[4]; memcpy(q, v.turn[e], sizeof q);
    float inv[4] = {-q[0], -q[1], -q[2], q[3]}; Mat4 m = Ident();
    for (int c = 0; c < 3; c++) { Vec3 a = Turn(inv, {c == 0 ? 1.f : 0.f, c == 1 ? 1.f : 0.f, c == 2 ? 1.f : 0.f}); M(m, 0, c) = a.x; M(m, 1, c) = a.y; M(m, 2, c) = a.z; }
    Vec3 t = Turn(inv, {-p.x * u, -p.y * u, -p.z * u}); M(m, 0, 3) = t.x; M(m, 1, 3) = t.y; M(m, 2, 3) = t.z;
    return m;
}

// ---- flat panels in the recenter frame
static const float kPanelTan = 0.9326f;  // 50 degrees wide: 2 x tan 25
static wxr::PanelPose HudPose() {
    Vec3 h = HeroSpot(); float len = sqrtf(h.x * h.x + h.y * h.y + h.z * h.z), down = asinf(Limit(-h.y / len, -0.98f, 0.98f)), d = g_set.hudDistance;
    wxr::PanelPose p; float t = -down / 2; p.turn[0] = sinf(t); p.turn[3] = cosf(t);  // faces you, on the line to the hero
    Vec3 up = Turn(p.turn, {0, 1, 0});
    if (g_set.hudLean < 900) { t = -g_set.hudLean * 0.00872665f; p.turn[0] = sinf(t); p.turn[3] = cosf(t); }  // your own lean, around the panel's middle
    p.at[0] = h.x / len * d + g_set.hudSide; p.at[1] = h.y / len * d + up.y * g_set.hudUp; p.at[2] = h.z / len * d + up.z * g_set.hudUp;
    p.width = kPanelTan * d * g_set.hudSize;
    if (g_set.hudMode == 1 && g_now.valid) {  // follows the head: where it is now, for the labels
        Vec3 f = Turn(g_now.turn[0], {0, 0, -1}); float yaw = atan2f(-f.x, -f.z), pitch = asinf(Limit(f.y, -1, 1));
        float qy[4] = {0, sinf(yaw / 2), 0, cosf(yaw / 2)}, qx[4] = {sinf(pitch / 2), 0, 0, cosf(pitch / 2)}; TurnMul(qy, qx, p.turn);
        Vec3 at = Turn(p.turn, {0, 0, -d}); for (int i = 0; i < 3; i++) p.at[i] = (g_now.local[0][i] + g_now.local[1][i]) / 2 + (i == 0 ? at.x : i == 1 ? at.y : at.z);
    }
    return p;
}
static float AutoLean() { Vec3 h = HeroSpot(); return asinf(Limit(-h.y / sqrtf(h.x * h.x + h.y * h.y + h.z * h.z), -0.98f, 0.98f)) * 57.29578f; }
// Names and prompts: a panel through the hero that always faces your head, so nothing near the hero can fall off its edge.
static wxr::PanelPose LabelPose() {
    Vec3 h = HeadMid(), s = HeroSpot(), d{s.x - h.x, s.y - h.y, s.z - h.z}; float len = fmaxf(sqrtf(d.x * d.x + d.y * d.y + d.z * d.z), 0.15f);
    float yaw = atan2f(-d.x, -d.z), pitch = asinf(Limit(d.y / len, -0.995f, 0.995f));
    float qy[4] = {0, sinf(yaw / 2), 0, cosf(yaw / 2)}, qx[4] = {sinf(pitch / 2), 0, 0, cosf(pitch / 2)};
    wxr::PanelPose p; TurnMul(qy, qx, p.turn); p.at[0] = s.x; p.at[1] = s.y; p.at[2] = s.z; p.width = kPanelTan * len * g_set.hudSize; return p;
}
// The game's own menus (inventory, map, settings, shops) come up on the eye-level window instead of down at the hero.
typedef void (*Plain_t)(void*, MethodInfo*); static Plain_t oMenuOn; static void* kPlayerMenu = nullptr; static void* g_playerMenu = nullptr;
static MethodInfo *mPmOpen = nullptr, *mPmState = nullptr; static size_t offPmSelector = 0; static bool g_gameMenu = false, g_anyMenu = false;
static void hkMenuOn(void* s, MethodInfo* m) { oMenuOn(s, m); if (s && *(void**)s == kPlayerMenu) g_playerMenu = s; }
static void WatchGameMenu() {
    static void* last = nullptr; if (!g_playerMenu || !mPmOpen || !mPmState) return;
    if (!Alive(g_playerMenu)) { g_playerMenu = nullptr; g_gameMenu = g_anyMenu = false; last = nullptr; return; }
    bool open = Get<bool>(mPmOpen, g_playerMenu); void* st = open ? Get<void*>(mPmState, g_playerMenu) : nullptr;
    if (st == last) return;
    last = st; g_anyMenu = st != nullptr; g_gameMenu = st && st != *(void**)((uint8_t*)g_playerMenu + offPmSelector);
    Log("GAMEMENU %s: %s", st ? il2cpp_class_get_name(*(void**)st) : "closed", g_gameMenu ? "on the window at eye level" : "HUD at the hero");
}
static void PushPanels() {
    wxr::Panels p; p.hudMode = g_set.hudMode; p.hud = HudPose();
    if (p.hudMode == 1) { p.hud.at[0] = p.hud.at[1] = 0; p.hud.at[2] = -g_set.hudDistance; }
    p.window.at[2] = -2.2f; p.window.width = kPanelTan * 2.2f;
    if (g_gameMenu && g_inWorld) { p.hudMode = 0; p.hud = p.window; }
    wxr::SetPanels(p); wxr::SetPicture((int)g_set.picture);
}

// ---- labels at their place in the world
// The game puts names, health bars, damage numbers and prompts where its flat camera sees the thing. While one of those
// functions runs, the screen position is answered with the spot on the HUD panel that covers the thing from your eyes.
typedef void (*WorldToScreen_t)(void* cam, Vec3* pos, int eye, Vec3* out); static WorldToScreen_t oWorldToScreen;
static int g_labelDepth = 0; static void* g_worldCamNative = nullptr; static uint32_t g_labels = 0;
static bool g_labelKeep = false;   // prompts stay on the panel's edge instead of leaving it
static void hkWorldToScreen(void* cam, Vec3* pos, int eye, Vec3* out) {
    oWorldToScreen(cam, pos, eye, out);
    if (!g_labelDepth || !g_inWorld || !g_remap || cam != g_worldCamNative || !g_now.valid || !g_scrW) return;
    float u = UnitsPerMetre(); Mat4 w = WorldToRoom(); Vec3 q = *pos;
    Vec3 p{(M(w, 0, 0) * q.x + M(w, 0, 2) * q.z + M(w, 0, 3)) / u, (q.y + M(w, 1, 3)) / u, (M(w, 2, 0) * q.x + M(w, 2, 2) * q.z + M(w, 2, 3)) / u};
    Vec3 h = HeadMid(); wxr::PanelPose pp = LabelPose(); Vec3 n = Turn(pp.turn, {0, 0, 1}), r = Turn(pp.turn, {1, 0, 0}), up = Turn(pp.turn, {0, 1, 0});
    auto dot = [](Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    Vec3 d{p.x - h.x, p.y - h.y, p.z - h.z}, c{pp.at[0] - h.x, pp.at[1] - h.y, pp.at[2] - h.z}; float dn = dot(d, n), t = fabsf(dn) < 1e-4f ? -1 : dot(c, n) / dn;
    float x = -9, y = -9;  // 0 to 1 across the label area; far outside when it is behind you
    if (t > 0) { Vec3 o{d.x * t - c.x, d.y * t - c.y, d.z * t - c.z}; x = dot(o, r) / pp.width + 0.5f; y = dot(o, up) / (pp.width * g_scrH / g_scrW) + 0.5f; }
    if (g_labelKeep) { x = Limit(x, 0.08f, 0.92f); y = Limit(y, 0.05f, 0.95f); }
    else if (x < -0.05f || x > 1.05f || y < -0.02f || y > 1) x = -9;
    out->x = (wxr::kLabelLeft + x) * g_scrW; out->y = y * g_scrH;  // the label area of the wide HUD picture
    g_labels++;
}
struct LabelScope { LabelScope(bool keep = false) { g_labelDepth++; g_labelKeep = keep; } ~LabelScope() { g_labelDepth--; } };
typedef void (*Name_t)(void*, void*, Vec3*, Vec3*, MethodInfo*); static Name_t oNamePos;
static void hkNamePos(void* s, void* f, Vec3* a, Vec3* b, MethodInfo* m) { LabelScope l; oNamePos(s, f, a, b, m); }
typedef void (*Float_t)(void*, float, MethodInfo*); static Float_t oFloatPos;
static void hkFloatPos(void* s, float t, MethodInfo* m) { LabelScope l; oFloatPos(s, t, m); }
typedef void (*At_t)(void*, Vec3*, MethodInfo*); static At_t oInteractPos, oApproach;
static void hkInteractPos(void* s, Vec3* p, MethodInfo* m) { LabelScope l(true); oInteractPos(s, p, m); }
static void hkApproach(void* s, Vec3* p, MethodInfo* m) { LabelScope l(true); oApproach(s, p, m); }
typedef void* (*Spatial_t)(void* ret, Vec3* p, void* cam, void* canvas, MethodInfo* m); static Spatial_t oSpatial;
static void* hkSpatial(void* ret, Vec3* p, void* cam, void* canvas, MethodInfo* m) { LabelScope l(true); return oSpatial(ret, p, cam, canvas, m); }

// ---- world or video window
// The loading screen object is learned from its own calls, then asked every frame.
typedef void (*ShowLoad_t)(void*, int, bool, MethodInfo*); static ShowLoad_t oShowLoad;
static void hkShowLoad(void* s, int mode, bool bar, MethodInfo* m) {
    if (s != g_loadApi) { g_loadApi = s; il2cpp_gchandle_new((Il2CppObject*)s, false); }
    oShowLoad(s, mode, bar, m);
}
static void* FindPlayerCamera(void* cam) {
    if (g_playerCam && Alive(g_playerCam) && *(void**)((uint8_t*)g_playerCam + offPcCamera) == cam) return g_playerCam;
    g_playerCam = nullptr; Il2CppObject* list = nullptr; il2cpp_field_static_get_value(fPcAll, &list); if (!list) return nullptr;
    Il2CppArray* items = *(Il2CppArray**)((uint8_t*)list + 0x10); int n = *(int*)((uint8_t*)list + 0x18);  // List<T>: _items, _size
    for (int i = 0; items && i < n && i < (int)items->max_length; i++) { void* p = items->data[i]; if (Alive(p) && *(void**)((uint8_t*)p + offPcCamera) == cam) { g_playerCam = p; Log("CAMERA the player camera drives '%s'", NameOf(cam).c_str()); break; } }
    return g_playerCam;
}
static bool WantWorld(void* cam, const char** why) {
    if (g_forceMode) { *why = "lab"; return g_forceMode == 1; }
    void* pc = FindPlayerCamera(cam); if (!pc) { *why = "no player camera (title or menu scene)"; return false; }
    if (!Alive(*(void**)((uint8_t*)pc + offPcTarget))) { *why = "the camera has no hero yet"; return false; }
    if (Get<float>(mPcCineWeight, pc) > 0.02f || Get<float>(mPcRigWeight, pc) > 0.02f) { *why = "cutscene camera"; return false; }
    if (!Get<bool>(mPcGameplay, pc)) { *why = "camera not in play mode"; return false; }
    if (g_loadApi && Get<bool>(mLoadShowing, g_loadApi)) { *why = "loading screen"; return false; }
    *why = "play"; return true;
}
static void UpdateMode(void* cam) {
    static double since = 0; const char* why; bool want = WantWorld(cam, &why); double now = Now();
    if (!want) since = now;
    bool in = want && (now - since > 0.3 || g_forceMode);  // into the window at once, back to the world after a moment
    if (in != g_inWorld) { g_inWorld = in; g_modeWhy = why; g_haveFocus = false; Log("VIEW %s (%s)", in ? "open world" : "video window", why); }
}
static void UpdateFocus(void* cam) {
    Vec3 t = Get<Vec3>(mPcTargetPos, g_playerCam); if (!std::isfinite(t.x + t.y + t.z)) return;
    Mat4 v = Get<Mat4>(mCamGetW2C, cam); float fx = -M(v, 2, 0), fz = -M(v, 2, 2), yaw = atan2f(fx, fz);
    static double last = 0, turned = 0; double now = Now(); float dt = Limit((float)(now - last), 0.001f, 0.1f); last = now;
    float dx = t.x - g_focus.x, dy = t.y - g_focus.y, dz = t.z - g_focus.z;
    if (!g_haveFocus || dx * dx + dy * dy + dz * dz > 225) { if (g_haveFocus) Log("WORLD the hero jumped %.1f units: the world follows at once", sqrtf(dx * dx + dy * dy + dz * dz)); else { g_yaw = yaw; Log("WORLD faces %.1f deg, hero at %.1f %.1f %.1f, game camera looks down %.1f deg", yaw * 57.29578f, t.x, t.y, t.z, asinf(Limit(M(v, 2, 1), -1, 1)) * 57.29578f); } g_focus = t; g_haveFocus = true; }  // the player's turn stays
    else { float k = 1 - expf(-dt / 0.10f), ky = 1 - expf(-dt / 0.30f); g_focus.x += dx * k; g_focus.z += dz * k; g_focus.y += dy * ky; }
    // The world never turns with the camera. Only when an area's camera faces another way for good does it turn, in one step,
    // so that the stick directions still match what you see.
    g_camYaw = yaw;
    float off = yaw - g_yaw; while (off > 3.14159265f) off -= 6.2831853f; while (off < -3.14159265f) off += 6.2831853f;
    if (fabsf(off) < 0.44f) turned = now; else if (now - turned > 0.7) { Log("WORLD turned in one step from %.1f to %.1f deg: the game's camera faces another way here", g_yaw * 57.29578f, yaw * 57.29578f); g_yaw = yaw; turned = now; }
}

// ---- the right stick turns the view around the hero
// Only the picture turns: the game's camera stays where it is. So that "up" on the left stick still means "away from you",
// the pad the game reads gets its left stick turned by the difference between your view and the game camera (Menu.inc).
// While a target is locked the right stick belongs to the game, which switches targets with it.
typedef void (*Aim_t)(void*, float, MethodInfo*); static Aim_t oAim; static size_t offAimStates, offAimHard, offStatesNow;
static volatile bool g_locked = false, g_stickOurs = false; static volatile float g_stickTurn = 0; static double g_aimSeen = -1;
static void hkAim(void* s, float dt, MethodInfo* m) {
    oAim(s, dt, m); if (!offAimStates || !offAimHard || !offStatesNow) return;
    void *sm = *(void**)((uint8_t*)s + offAimStates), *hard = *(void**)((uint8_t*)s + offAimHard); bool l = sm && hard && *(void**)((uint8_t*)sm + offStatesNow) == hard;
    if (l != g_locked) { g_locked = l; Log("LOCK target %s: the right stick %s", l ? "locked" : "free", l ? "switches targets" : "turns the view"); }
    g_aimSeen = Now();
}
static float WrapTurn(float a) { while (a > 3.14159265f) a -= 6.2831853f; while (a < -3.14159265f) a += 6.2831853f; return a; }
static void TurnView(double now, float rx) {
    static double last = 0; static bool armed = true; static uint32_t seen = 0; float dt = Limit((float)(now - last), 0, 0.05f); last = now;
    if (g_now.recenters != seen) { seen = g_now.recenters; if (g_turn != 0) Log("TURN back to the front (recenter)"); g_turn = 0; }
    if (g_locked && now - g_aimSeen > 1) g_locked = false;
    bool play = g_inWorld && !g_anyMenu; g_stickOurs = play && g_set.rightStick > 0 && !g_locked;
    if (g_set.rightStick == 0) g_turn = 0;
    if (g_stickOurs) {
        float a = fabsf(rx);
        if (g_set.rightStick == 1) { if (a > 0.24f) g_turn = WrapTurn(g_turn + (rx > 0 ? 1 : -1) * (a - 0.24f) / 0.76f * g_set.turnSpeed * 0.01745329f * dt); }
        else if (a < 0.35f) armed = true;
        else if (armed && a > 0.65f) { armed = false; g_turn = WrapTurn(g_turn + (rx > 0 ? 1 : -1) * 0.78539816f); }
    } else armed = false;
    g_stickTurn = play && g_haveFocus ? WrapTurn(g_yaw + g_turn - g_camYaw) : 0;
}
// ---- what stands between your eyes and a character fades, as the game does it for its own camera
typedef void (*Capsule_t)(void*, Vec3*, Vec3*, bool, Vec3*, Vec3*, float*, MethodInfo*); static Capsule_t oCapsule;
typedef void (*Capsule2_t)(void*, Vec3*, Vec3*, Vec3*, Vec3*, float*, MethodInfo*); static Capsule2_t oCapsuleP, oCapsuleB;
static Vec3* FadeFrom(Vec3* cam, Vec3& own) { if (!g_eyeFade || !g_inWorld || !g_haveFocus || !g_now.valid) return cam; own = RoomToWorld(HeadMid()); return &own; }
static void hkCapsule(void* s, Vec3* c, Vec3* cam, bool pl, Vec3* a, Vec3* b, float* r, MethodInfo* m) { Vec3 o; oCapsule(s, c, FadeFrom(cam, o), pl, a, b, r, m); }
static void hkCapsuleP(void* s, Vec3* c, Vec3* cam, Vec3* a, Vec3* b, float* r, MethodInfo* m) { Vec3 o; oCapsuleP(s, c, FadeFrom(cam, o), a, b, r, m); }
static void hkCapsuleB(void* s, Vec3* c, Vec3* cam, Vec3* a, Vec3* b, float* r, MethodInfo* m) { Vec3 o; oCapsuleB(s, c, FadeFrom(cam, o), a, b, r, m); }

// ---------------------------------------------------------------- engine answers while an eye is drawn
// The renderer resets the camera's projection at the start of every view draw, and reads its field of view again later.
// While an eye is drawn, both answer with the eye's own values; at all other times the engine's functions run untouched.
typedef void (*ResetProjIcall_t)(void*); static ResetProjIcall_t oResetProj;
typedef float (*GetFovIcall_t)(void*); static GetFovIcall_t oGetFov;
static void* g_eyeCam = nullptr; static float g_eyeFov = 0; static bool g_drawingEye = false;
static void hkResetProj(void* c) { if (c && c == g_eyeCam) return; oResetProj(c); }
static float hkGetFov(void* c) { if (c && c == g_eyeCam && g_eyeFov > 0) return g_eyeFov; return oGetFov(c); }
// Post effects that don't belong in a headset answer "not enabled" while an eye is drawn.
typedef bool (*FxOn_t)(void*, void*, MethodInfo*); static FxOn_t oFx[8];
template <int I> static bool hkFx(void* s, void* c, MethodInfo* m) { return g_drawingEye && !g_fx ? false : oFx[I](s, c, m); }
// HUD alone: the HUD is drawn straight onto the scene picture, and the call that aims at that picture can clear it first.
// Our two HUD passes have it cleared, once to black and once to white.
struct ClearSettings { int flags; float color[4]; float depth; };
typedef void (*SetTarget_t)(void*, void*, void*, void*, ClearSettings*, MethodInfo*); static SetTarget_t oSetTarget;
typedef bool (*DrawUI_t)(void*, MethodInfo*); static DrawUI_t oDrawUI;
static void* g_hudCam = nullptr; static float g_hudUnder = -1; static int g_hudTargets = -1, g_hudClears = 0;  // -1: not inside a HUD pass
static bool hkDrawUI(void* view, MethodInfo* m) {
    if (g_hudUnder < 0) return oDrawUI(view, m);
    // The HUD camera sees more than the screen: the areas left and right of it too. Its canvases were laid out before, so nothing moves.
    Mat4 p = Get<Mat4>(mCamGetProj, g_hudCam), t = p;
    for (int c = 0; c < 4; c++) M(t, 0, c) = M(p, 0, c) / wxr::kHudWide;
    Set<Mat4>(mCamSetProj, g_hudCam, t);
    g_hudTargets = 0; bool r = oDrawUI(view, m); g_hudTargets = -1;
    Get<void*>(mCamResetProj, g_hudCam); return r;
}
static void hkSetTarget(void* self, void* color, void* depth, void* viewport, ClearSettings* clear, MethodInfo* m) {
    if (g_hudTargets >= 0 && g_hudTargets++ == 0 && clear) {
        ClearSettings c = *clear; c.flags |= 1; c.color[0] = c.color[1] = c.color[2] = g_hudUnder; c.color[3] = 1; g_hudClears++;
        oSetTarget(self, color, depth, viewport, &c, m); return;
    }
    oSetTarget(self, color, depth, viewport, clear, m);
}
// Shader settings held at our own value while the eyes are drawn (lab: glob <name> <value>).
// The game darkens what is nearer than the hero (its near fog, 2.5 to 10 units in front of the hero): that is where a headset
// is, so it starts far behind the player instead. The distance haze stays.
static std::map<std::string, float> g_globals = {{GN_GLOBAL_NEAR_FOG_START, -900.f}, {GN_GLOBAL_NEAR_FOG_END, -1000.f}}; static MethodInfo *mSetGlobal = nullptr, *mGetGlobal = nullptr;
static float GetGlobal(const char* n) { return mGetGlobal ? ((float (*)(void*, MethodInfo*))mGetGlobal->methodPointer)(il2cpp_string_new(n), mGetGlobal) : 0; }
static void SetGlobal(const char* n, float v) { if (mSetGlobal) ((void (*)(void*, float, MethodInfo*))mSetGlobal->methodPointer)(il2cpp_string_new(n), v, mSetGlobal); }
typedef float (*GetAmount_t)(void*, MethodInfo*); static GetAmount_t oGetAmount;  // lab only: force the curved world amount
static float hkGetAmount(void* v, MethodInfo* m) { return g_bend > 0 ? g_bend : oGetAmount(v, m); }
typedef void (*ViewRender_t)(void*, void*, void*, void*, MethodInfo*); static ViewRender_t oViewRender;

static void DropViews(const char* why) {
    for (auto& v : g_eyeView) if (v) { try { ((void (*)(void*, MethodInfo*))mViewDispose->methodPointer)(v, mViewDispose); } catch (...) { Log("EYES dispose failed"); } v = nullptr; }
    for (auto& r : g_eyeRT) r = nullptr;
    Log("EYES eye views dropped: %s", why);
}
static void LogView(const char* who, void* v) {
    float* p = (float*)((uint8_t*)v + offCurveParams); float* q = (float*)((uint8_t*)v + offCurvePivot);
    Log("CURVE %s: on %d, amount %.8f start %.3f z %.6f, pivot %.4f %.4f %.4f, DLSS on %d object %p, GPU culling %d", who, Get<bool>(mCurveOn, v), p[0], p[1], p[2],
        q[0], q[1], q[2], Get<bool>(mDlssOn, v), *(void**)((uint8_t*)v + offDlss), Get<bool>(mGpuCullOn, v));
}
static void QueueSnap(int i, const char* tag, int frame) {
    if (!g_eyeRT[i]) return;
    char nm[64]; sprintf_s(nm, "s%llu_f%d_%s", (unsigned long long)g_snapNo, frame, tag);
    std::lock_guard<std::mutex> lk(g_snapMx); g_snapQueue.push_back({(ID3D11Texture2D*)Get<void*>(mTexNative, g_eyeRT[i]), nm});
}
struct Held { uint8_t* at; uint8_t was; };
static std::vector<Held> g_held;
static void Hold(uint8_t* at, uint8_t v) { g_held.push_back({at, *at}); *at = v; }
static void LetGo() { for (size_t i = g_held.size(); i-- > 0;) *g_held[i].at = g_held[i].was; g_held.clear(); g_eyeCam = nullptr; g_drawingEye = false; g_hudUnder = -1; g_hudCam = nullptr; }

static bool RenderEyes(void* ctx, void* cam, void* camUI, int frame) {
    static void* forAsset = nullptr; uint8_t* asset = (uint8_t*)Asset();
    bool dead = false; if (g_eyeView[0]) for (auto& r : g_eyeRT) dead = dead || !Alive(r);
    if (g_eyeView[0] && (g_fresh || forAsset != asset || dead || g_scrW != SGet<int>(mScreenW) || g_scrH != SGet<int>(mScreenH))) DropViews(g_fresh ? "asked" : "asset, textures or window size changed");
    // The eye views keep an upscaler made for the picture size they started with. When the player picks another DLSS mode the
    // eyes go nearly black (for example from Performance to Quality), so the views are made again for the new one.
    static std::vector<uint32_t> upWas; std::vector<uint32_t> up;
    for (size_t o : offUpscaleOn) up.push_back(o ? asset[o] : 0); for (size_t o : offUpscaleNum) up.push_back(o ? *(uint32_t*)(asset + o) : 0);
    if (g_eyeView[0] && up != upWas) DropViews("the upscaler changed");
    upWas = up; g_fresh = false;
    if (!g_eyeView[0]) {
        g_step = "making views"; forAsset = asset; g_eyeW = wxr::EyeWidth(); g_eyeH = wxr::EyeHeight(); g_scrW = SGet<int>(mScreenW); g_scrH = SGet<int>(mScreenH); g_hudW = (int)(g_scrW * wxr::kHudWide + 0.5f); g_hudH = g_scrH;
        for (int i = 0; i < 4; i++) {
            g_eyeView[i] = il2cpp_object_new(kView); il2cpp_gchandle_new(g_eyeView[i], true);
            ((void (*)(void*, int, void*, MethodInfo*))mViewCtor->methodPointer)(g_eyeView[i], 0, asset, mViewCtor);
            g_eyeRT[i] = i < 2 ? MakeRT(g_eyeW, g_eyeH) : MakeRT(g_hudW, g_hudH);
        }
        Log("EYES views made: eyes %dx%d, HUD %dx%d", g_eyeW, g_eyeH, g_hudW, g_hudH);
    }
    double t0 = Now(); const wxr::Views& xv = g_now; Mat4 world = WorldToRoom(), gameView = Get<Mat4>(mCamGetW2C, cam), proj = Get<Mat4>(mCamGetProj, cam);
    for (auto& g : g_globals) SetGlobal(g.first.c_str(), g.second);
    for (int e = 0; e < 2; e++) {
        Mat4 ve = g_same ? gameView : Mul(RoomToEye(e, xv), world), pe = proj;
        if (!g_same) {
            float l = tanf(xv.fov[e][0]), r = tanf(xv.fov[e][1]), u = tanf(xv.fov[e][2]), d = tanf(xv.fov[e][3]);
            M(pe, 0, 0) = 2 / (r - l); M(pe, 0, 2) = (r + l) / (r - l); M(pe, 1, 1) = 2 / (u - d); M(pe, 1, 2) = (u + d) / (u - d);
            if (g_ownCull) {  // culling gets an even, slightly wider view that covers the eye's uneven one: no extra pixels
                float w = fmaxf(-l, r) * g_cullPad, h = fmaxf(u, -d) * g_cullPad; Mat4 pc = pe; M(pc, 0, 0) = 1 / w; M(pc, 0, 2) = 0; M(pc, 1, 1) = 1 / h; M(pc, 1, 2) = 0;
                Hold(asset + offCullCurved, 1); Set<Mat4>(mCamSetCull, cam, Mul(pc, ve));
            }
        }
        for (size_t o : g_eyeOffSwitches) if (!g_fx) Hold(asset + o, 0);
        Set<Mat4>(mCamSetW2C, cam, ve); Set<Mat4>(mCamSetProj, cam, pe); Set<void*>(mCamSetTarget, cam, g_eyeRT[e]);
        g_eyeCam = *(void**)((uint8_t*)cam + 0x10); g_eyeFov = g_same ? 0 : 2 * atanf(1 / M(pe, 1, 1)) * 57.29578f; g_drawingEye = true;
        g_step = e ? "drawing the right eye" : "drawing the left eye";
        oViewRender(g_eyeView[e], ctx, cam, nullptr, mViewRender);
        LetGo();
    }
    Get<void*>(mCamResetW2C, cam); Get<void*>(mCamResetProj, cam); if (g_ownCull) Get<void*>(mCamResetCull, cam);
    double t1 = Now(); bool hud = g_hudOn && camUI && (g_set.hudMode != 2 || g_gameMenu);
    if (hud) {
        // The HUD's canvases are drawn from the scene's culling result, not from the HUD camera's. So a HUD pass draws no
        // scene and borrows the culling the right eye did a moment ago in this same frame. Once over black, once over
        // white: the difference is the HUD's own transparency.
        for (int i = 2; i < 4; i++) {
            g_step = "drawing the HUD"; memcpy((uint8_t*)g_eyeView[i] + offCullResults, (uint8_t*)g_eyeView[1] + offCullResults, 16);
            Hold(asset + offAnyRender, 0); g_hudUnder = i == 2 ? 0.f : 1.f; g_hudCam = camUI;
            Set<void*>(mCamSetTarget, cam, g_eyeRT[i]);
            oViewRender(g_eyeView[i], ctx, cam, camUI, mViewRender);
            LetGo();
        }
    }
    Set<void*>(mCamSetTarget, cam, nullptr);
    double t2 = Now();
    wxr::Frame f; f.eye[0] = Get<void*>(mTexNative, g_eyeRT[0]); f.eye[1] = Get<void*>(mTexNative, g_eyeRT[1]); f.views = xv; f.frameNo = (uint32_t)frame;
    if (hud) { f.hudBlack = Get<void*>(mTexNative, g_eyeRT[2]); f.hudWhite = Get<void*>(mTexNative, g_eyeRT[3]); }
    f.solidHud = g_gameMenu; f.labels = hud && !g_gameMenu; if (f.labels) f.labelsAt = LabelPose();
    wxr::QueueFrame(f); g_issue(wxr::RenderEventFunc(), 1);
    if (g_wantSnap) {
        g_wantSnap = false; g_snapNo++;
        Log("SNAP %llu frame %d (both eyes drawn in this frame): same %d, units per metre %.2f, head %.2f %.2f %.2f yaw %.1f pitch %.1f", (unsigned long long)g_snapNo, frame, g_same, UnitsPerMetre(), g_head[0], g_head[1], g_head[2], g_head[3], g_head[4]);
        LogView("left", g_eyeView[0]); LogView("right", g_eyeView[1]); LogView("game", nullptr == g_eyeView[0] ? nullptr : g_eyeView[0]);
        QueueSnap(0, "L", frame); QueueSnap(1, "R", frame); if (hud) { QueueSnap(2, "UI", frame); QueueSnap(3, "UW", frame); }
        g_issue((void*)&OnSnapEvent, 2);
    }
    double ms = (t1 - t0) * 1000; g_eyeCpu += ms; if (ms > g_eyeCpuMax) g_eyeCpuMax = ms; g_hudCpu += (t2 - t1) * 1000; g_pairs++;
    return true;
}

// ---------------------------------------------------------------- frame cap at the headset's rate (the mod paces, not vsync)
static uint32_t g_kept = 0;  // times the game wanted a character or thing near you switched off, since the last SPEED line
static double g_capHz = 0, g_capNext = 0, g_labCap = -1, g_capWait = 0, g_capWaitMax = 0; static uint32_t g_capLate = 0;
static void PickRate() {
    if (g_labCap >= 0) { g_capHz = g_labCap; return; }
    if (wxr::GetState() != wxr::Running || g_now.periodSec <= 0) { g_capHz = 0; return; }
    double hz = 1 / g_now.periodSec; if (hz < 30 || hz > 250) return;
    static std::string who; if (who.empty()) who = wxr::HeadsetName()[0] ? wxr::HeadsetName() : "headset";
    float& best = g_rates[who]; static double lowSince = 0, lowHz = 0;
    if (hz > best + 0.5) { best = (float)hz; SaveSettings(); Log("RATE %s reports %.2f Hz: the cap follows it", who.c_str(), hz); }
    else if (hz < best - 0.5) {
        // Half, two thirds or a third of the known rate is the headset software filling in frames: keep the full rate.
        double k = hz / best; bool smoothing = fabs(k - 0.5) < 0.02 || fabs(k - 2.0 / 3) < 0.02 || fabs(k - 1.0 / 3) < 0.02;
        if (fabs(hz - lowHz) > 0.5) { lowHz = hz; lowSince = Now(); static float said = 0; if (fabs(hz - said) > 0.5) said = hz, Log("RATE %s now reports %.2f Hz, known %.2f: %s", who.c_str(), hz, best, smoothing ? "taken as smoothing, the cap stays" : "followed if it stays for 20 s"); }
        else if (!smoothing && Now() - lowSince > 20) { best = (float)hz; SaveSettings(); Log("RATE lowered to %.2f Hz", hz); }
    } else lowHz = 0;
    g_capHz = best;
}
static void Cap() {
    PickRate(); if (g_capHz <= 0) { g_capNext = 0; return; }
    double per = 1.0 / g_capHz, now = Now();
    if (g_capNext == 0 || now - g_capNext > per) { if (g_capNext) g_capLate++; g_capNext = now; }
    double t0 = now; while (Now() < g_capNext) { if (g_capNext - Now() > 0.0015) Sleep(1); else YieldProcessor(); }
    double w = (Now() - t0) * 1000; g_capWait += w; if (w > g_capWaitMax) g_capWaitMax = w;
    g_capNext += per;
}

// ---------------------------------------------------------------- Present: monitor copy, video window, timing
typedef HRESULT(WINAPI* Present_t)(IDXGISwapChain*, UINT, UINT); static Present_t oPresent;
static std::atomic<double> g_presentSum{0}, g_presentMax{0}; static std::atomic<uint32_t> g_presents{0};
static HRESULT WINAPI hkPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (flags & DXGI_PRESENT_TEST) return oPresent(sc, sync, flags);
    static bool said = false; if (!said) { said = true; DXGI_SWAP_CHAIN_DESC d; sc->GetDesc(&d); Log("PRESENT window %ux%u format %d, sync %u, swap effect %d, flags 0x%X", d.BufferDesc.Width, d.BufferDesc.Height, (int)d.BufferDesc.Format, sync, (int)d.SwapEffect, d.Flags); }
    wxr::OnPresent(sc);
    double t = Now(); HRESULT r = oPresent(sc, sync, flags); double ms = (Now() - t) * 1000;
    g_presentSum = g_presentSum + ms; if (ms > g_presentMax) g_presentMax = ms; g_presents++;
    return r;
}
static void HookPresent() {
    WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"WickedVRProbe"; RegisterClassW(&wc);
    HWND w = CreateWindowW(wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    DXGI_SWAP_CHAIN_DESC d{}; d.BufferCount = 2; d.BufferDesc.Width = d.BufferDesc.Height = 64; d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.OutputWindow = w; d.SampleDesc.Count = 1; d.Windowed = TRUE;
    IDXGISwapChain* sc = nullptr; ID3D11Device* dev = nullptr; ID3D11DeviceContext* c = nullptr;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, &sc, &dev, nullptr, &c);
    if (SUCCEEDED(hr)) { void* f = (*(void***)sc)[8]; MH_STATUS a = MH_CreateHook(f, (void*)&hkPresent, (void**)&oPresent), b = MH_EnableHook(f); Log("HOOK IDXGISwapChain.Present %s", a == MH_OK && b == MH_OK ? "in place" : "FAILED"); }
    else Log("HOOK Present FAILED: probe swap chain %08lx", (unsigned long)hr);
    if (sc) sc->Release(); if (c) c->Release(); if (dev) dev->Release(); DestroyWindow(w); UnregisterClassW(wc.lpszClassName, wc.hInstance);
}

// ---------------------------------------------------------------- once a frame
static void KeepGameSettings() {  // the monitor never paces the game; no HDR, no dynamic resolution
    if (wxr::GetState() != wxr::Running) return;
    int vs = SGet<int>(mVSync), tf = SGet<int>(mTargetFps); static int said = 0;
    if (vs != 0) SSet<int>(mSetVSync, 0); if (tf > 0) SSet<int>(mSetTargetFps, -1);
    uint8_t* a = (uint8_t*)Asset(); if (!a) return;
    bool hdr = a[offHdr], drs = a[offDrs]; a[offHdr] = 0; a[offDrs] = 0;
    if ((vs || tf > 0 || hdr || drs) && said++ < 6) Log("GAMESET switched off: VSync %d, frame limit %d, HDR %d, dynamic resolution %d", vs, tf, hdr, drs);
}
static void Periodic() {
    static double t0 = -1; static float game0; static int f0; double t = Now(); float g = SGet<float>(mTimeTime); int f = SGet<int>(mTimeFrame);
    if (t0 >= 0 && t - t0 < 5) return;
    if (t0 >= 0) {
        double dt = t - t0; uint32_t pn = g_presents.exchange(0); double ps = g_presentSum.exchange(0), pm = g_presentMax.exchange(0); int n = f - f0 > 0 ? f - f0 : 1;
        Log("SPEED %.1f s: game time runs at %.3f of real time, %.1f frames/s, cap %.1f Hz, late starts %u; %s; eye pairs %u, eyes CPU avg %.2f max %.2f ms, HUD CPU %.2f ms, cap wait avg %.2f max %.2f ms, Present avg %.2f max %.2f ms, labels %u, kept on %u, failures %u, network calls blocked %ld",
            dt, (g - game0) / dt, (f - f0) / dt, g_capHz, g_capLate, g_inWorld ? "open world" : "video window", g_pairs, g_pairs ? g_eyeCpu / g_pairs : 0, g_eyeCpuMax, g_pairs ? g_hudCpu / g_pairs : 0,
            g_capWait / n, g_capWaitMax, pn ? ps / pn : 0, pm, g_labels, g_kept, g_fails, g_netBlocked);
        if (wxr::GetState() > wxr::Off) {
            wxr::Stats s; wxr::TakeStats(&s);
            Log("XRSTAT state %d session %d, headset %.1f Hz, frames sent %u with picture %u, periods missed %u, world %u window %u, skipped busy %u no slot %u, passed over %u, xrWait avg %.2f max %.2f, xrEnd avg %.2f max %.2f, copy max %.2f, longest gap %.1f ms",
                wxr::GetState(), g_now.sessionState, g_now.periodSec > 0 ? 1 / g_now.periodSec : 0, s.xrFrames, s.layersSent, s.xrLate, s.copied, s.windows, s.skippedBusy, s.skippedNoSlots, s.dropped, s.waitMsAvg, s.waitMsMax, s.endMsAvg, s.endMsMax, s.copyMsMax, s.gapMsMax);
        }
    }
    g_pairs = 0; g_eyeCpu = g_eyeCpuMax = g_hudCpu = g_capWait = g_capWaitMax = 0; g_capLate = 0; g_labels = 0; g_kept = 0; t0 = t; game0 = g; f0 = f;
}
static void ListCharacters();
static void TakeSnapshot(const char* name) {
    std::string dir; for (wchar_t c : g_gameDir) dir += (char)c; dir += "vrlab_snaps"; char nm[80];
    SYSTEMTIME t; GetLocalTime(&t); if (name && name[0]) strcpy_s(nm, name); else sprintf_s(nm, "wicked_%04d%02d%02d_%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    if (wxr::GetState() != wxr::Running) { Log("SNAPSHOT not taken: VR is not running"); return; }
    wxr::RequestSnapshot(dir.c_str(), nm); if (g_inWorld) ListCharacters();  // so a picture with someone missing says why
}
#include "Parts.inc"
#include "Menu.inc"
static void ListCanvases();
#include "Culling.inc"
static void PollCommands() {
    std::wstring path = g_gameDir + L"vrlab_command.txt";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::ifstream f(path); std::stringstream ss; ss << f.rdbuf(); f.close(); DeleteFileW(path.c_str());
    std::string line;
    while (std::getline(ss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) continue;
        Log("CMD %s", line.c_str());
        std::istringstream ls(line); std::string c; ls >> c;
        auto b = [&] { int n = 0; ls >> n; return n != 0; };
        if (c == "vr") g_vr = b(); else if (c == "same") { g_same = b(); g_fresh = true; }
        else if (c == "fx") g_fx = b(); else if (c == "cull") g_ownCull = b(); else if (c == "cullpad") ls >> g_cullPad;
        else if (c == "hud") g_hudOn = b(); else if (c == "remap") g_remap = b(); else if (c == "eyefade") g_eyeFade = b(); else if (c == "keep") { g_keep = b(); ls >> g_keepRange; if (g_keepRange < 1) g_keepRange = 60; Log("KEEP %d within %.0f units", g_keep, g_keepRange); } else if (c == "chars") ListCharacters(); else if (c == "turn") { float d = 0; ls >> d; g_turn = WrapTurn(d * 0.01745329f); Log("TURN set to %.0f deg, stick turned by %.1f", d, g_stickTurn * 57.29578f); } else if (c == "bend") ls >> g_bend; else if (c == "mode") ls >> g_forceMode;
        else if (c == "head") { for (auto& h : g_head) { h = 0; ls >> h; } wxr::LabHead(g_head); }
        else if (c == "fresh") g_fresh = true; else if (c == "snap") g_wantSnap = true; else if (c == "info") g_wantInfo = true;
        else if (c == "shot") { std::string n; ls >> n; TakeSnapshot(n.c_str()); }
        else if (c == "cap") ls >> g_labCap;
        else if (c == "ds") ds::Lab(ls); else if (c == "savesounds") sound::Save(g_gameDir + L"WickedVR\\");
        else if (c == "canvases") ListCanvases(); else if (c == "parts") { int d = 0; ls >> d; parts::Probe(d); } else if (c == "part") { int i = -1; PartSet p; ls >> i >> p.x >> p.y >> p.size; if (i >= 0 && i < kPartCount) { g_set.part[i] = p; LimitSettings(); LogSettings("lab part"); } }
        else if (c == "glob") { std::string n; float v; ls >> n; float now = GetGlobal(n.c_str()); if (ls >> v) g_globals[n] = v; else g_globals.erase(n); Log("GLOBAL %s is %.4f in the game, eyes get %s", n.c_str(), now, g_globals.count(n) ? std::to_string(g_globals[n]).c_str() : "the same"); }
        else if (c == "asset") { std::string n, v; ls >> n; if (ls >> v) AssetField(n, &v); else AssetField(n, nullptr); }
        else if (c == "gset") gameset::Lab(ls); else if (c == "recenter") wxr::Recenter("lab");
        else if (c == "menu") menu::LabKey(line.size() > 5 ? line.substr(5) : "");
        else if (c == "set") {
            std::string n; float v = 0; ls >> n >> v; bool hit = false;
#define F(name) if (n == #name) { g_set.name = v; hit = true; }
            SETTINGS_LIST(F)
#undef F
            if (n == "hudMode") { g_set.hudMode = (int)v; hit = true; }
            LimitSettings(); LogSettings(hit ? n.c_str() : "unknown name"); menu::Moved("lab");
        }
        else Log("CMD unknown");
    }
}
// Lab: every live UI canvas, for finding what belongs to the world and what to the screen.
static void ListCanvases() {
    static MethodInfo *all, *order, *layerId, *enabled, *mode; static void* kCanvas = FindClass("UnityEngine", "Canvas");
    if (!all) {
        void* kRes = FindClass("UnityEngine", "Resources"); all = kRes ? FindMethod(kRes, "FindObjectsOfTypeAll", 1, "System.Type") : nullptr;
        order = FindMethod(kCanvas, "get_sortingOrder", 0); layerId = FindMethod(kCanvas, "get_sortingLayerID", 0); mode = FindMethod(kCanvas, "get_renderMode", 0); enabled = FindMethod(kCanvas, "get_isActiveAndEnabled", 0);
    }
    typedef void* (*CT)(void*); static CT classType = (CT)GetProcAddress(g_ga, "il2cpp_class_get_type"), typeObj = (CT)GetProcAddress(g_ga, "il2cpp_type_get_object");
    if (!all || !order || !layerId || !mode || !enabled || !classType || !typeObj) { Log("CANVASES not available"); return; }
    Il2CppArray* a = ((Il2CppArray * (*)(void*, MethodInfo*)) all->methodPointer)(typeObj(classType(kCanvas)), all);
    std::map<std::string, int> count;
    for (size_t i = 0; a && i < a->max_length; i++) { void* c = a->data[i]; if (!Alive(c) || !Get<bool>(enabled, c)) continue; char t[200]; sprintf_s(t, "%s: order %d, sorting layer %d, render mode %d", NameOf(c).c_str(), Get<int>(order, c), Get<int>(layerId, c), Get<int>(mode, c)); count[t]++; }
    for (auto& c : count) Log("CANVAS %dx %s", c.second, c.first.c_str());
}

static void StartVr() {
    static bool started = false; if (started) return; started = true;
    wxr::Configure(g_set.resolution, SGet<int>(mScreenW), SGet<int>(mScreenH)); PushPanels(); wxr::Start();
}
static void hkViewRender(void* self, void* ctx, void* cam, void* camUI, MethodInfo* m) {
    int frame = SGet<int>(mTimeFrame), type = *(int*)((uint8_t*)self + offViewType);
    void* target = cam ? Get<void*>(mCamGetTarget, cam) : nullptr;
    if (frame != g_lastFrame) {
        g_lastFrame = frame; g_frames++; StartVr(); WatchStart();
        if ((g_frames % 15) == 0) PollCommands();
        HookXInputDlls(); menu::Update(Now()); KeepGameSettings(); Periodic(); Cap();
        wxr::GetViews(&g_now); WatchGameMenu(); KeepCharacters(); parts::Update(); TurnView(Now(), menu::g_open || Now() - menu::g_padSeen > 0.5 ? 0 : menu::g_padRX / 32767.f); PushPanels();
        if (g_frames % 30 == 0) ds::UpdateStyle();
        if (g_frames % 60 == 0) {  // the game's own upscaler rows, whenever they change
            static int was = -99; uint8_t* a = (uint8_t*)Asset(); int now = a ? a[offDlssAsset] * 100 + *(int*)(a + offDlssMode) : was;
            if (now != was) { if (was != -99) Log("GAMESET DLSS now %d mode %d", now / 100, now % 100); was = now; }
        }
        if (g_frames % 60 == 0) { static bool once = false; if (!once && wxr::GetState() == wxr::Running) { once = true; gameset::FirstRun(); uint8_t* a = (uint8_t*)Asset(); if (a) Log("GAMESET window %dx%d, DLSS %d mode %d, VSync %d, frame limit %d", SGet<int>(mScreenW), SGet<int>(mScreenH), a[offDlssAsset], *(int*)(a + offDlssMode), SGet<int>(mVSync), SGet<int>(mTargetFps)); } }
    }
    static std::vector<std::pair<void*, void*>> seen; bool known = false; for (auto& s : seen) known = known || (s.first == cam && s.second == camUI);
    if (!known && seen.size() < 60) { seen.push_back({cam, camUI}); Log("VIEW new: type %d camera '%s' HUD camera '%s' target '%s' %dx%d, frame %d", type, NameOf(cam).c_str(), NameOf(camUI).c_str(), target ? NameOf(target).c_str() : "screen", Get<int>(mCamPixW, cam), Get<int>(mCamPixH, cam), frame); }
    bool main = type == 0 && !target && cam && cam != camUI;
    if (main) {
        bool ready = g_vr && wxr::GetState() == wxr::Running && wxr::EyeWidth() > 0 && g_now.valid && g_now.recenters;
        if (ready) UpdateMode(cam); else g_inWorld = false;
        if (g_wantInfo) {
            g_wantInfo = false; Mat4 v = Get<Mat4>(mCamGetW2C, cam); Vec3 pos = Get<Vec3>(mTrPos, Get<void*>(mCompTransform, cam)); void* pc = FindPlayerCamera(cam); Vec3 t{}; if (pc && Alive(*(void**)((uint8_t*)pc + offPcTarget))) t = Get<Vec3>(mPcTargetPos, pc);
            Log("INFO frame %d camera %s at %.2f %.2f %.2f, fov %.2f, near %.3f far %.1f, forward %.3f %.3f %.3f, player camera %d, hero %.2f %.2f %.2f (%.2f units away), cutscene weight %.2f %.2f, play mode %d, loading object %d showing %d, view %s", frame, NameOf(cam).c_str(), pos.x, pos.y, pos.z,
                Get<float>(mCamFov, cam), Get<float>(mCamNear, cam), Get<float>(mCamFar, cam), -M(v, 2, 0), -M(v, 2, 1), -M(v, 2, 2), pc != nullptr, t.x, t.y, t.z, sqrtf((t.x - pos.x) * (t.x - pos.x) + (t.y - pos.y) * (t.y - pos.y) + (t.z - pos.z) * (t.z - pos.z)),
                pc ? Get<float>(mPcCineWeight, pc) : -1, pc ? Get<float>(mPcRigWeight, pc) : -1, pc ? Get<bool>(mPcGameplay, pc) : -1, g_loadApi != nullptr, g_loadApi ? Get<bool>(mLoadShowing, g_loadApi) : -1, g_inWorld ? "open world" : "video window");
        }
        if (ready && g_inWorld && Now() > g_retryAt) {
            bool ok = false;
            try { g_worldCamNative = *(void**)((uint8_t*)cam + 0x10); if (g_playerCam) UpdateFocus(cam); ok = g_haveFocus && RenderEyes(ctx, cam, camUI, frame); }
            catch (Il2CppExceptionWrapper& w) {
                LetGo(); static char msg[1024], st[4096]; msg[0] = st[0] = 0;
                if (w.ex && g_fails < 5) { il2cpp_format_exception(w.ex, msg, sizeof msg); il2cpp_format_stack_trace(w.ex, st, sizeof st); Log("EYES game exception while %s: %s | %s", g_step, msg, st); }
                g_fails++; g_retryAt = Now() + 2; Set<void*>(mCamSetTarget, cam, nullptr); if (camUI) Set<void*>(mCamSetTarget, camUI, nullptr);
                Get<void*>(mCamResetW2C, cam); Get<void*>(mCamResetProj, cam); Get<void*>(mCamResetCull, cam); DropViews("a draw failed");
            }
            if (ok) return;  // the monitor gets a copy of the left eye at Present
        }
    }
    oViewRender(self, ctx, cam, camUI, m);
}
