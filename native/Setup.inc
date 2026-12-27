// The crash uploader never starts: a modded game must not send Moon crash reports.
static void hkNoTick(void*, MethodInfo*) { static bool once; if (!once) { once = true; Log("OFFLINE the Backtrace crash uploader was kept from starting"); } }

// ---------------------------------------------------------------- setup
static void Hook(MethodInfo* m, void* detour, void** orig, const char* name) {
    if (!m) { Log("HOOK %s NOT FOUND", name); return; }
    MH_STATUS a = MH_CreateHook(m->methodPointer, detour, orig), b = MH_EnableHook(m->methodPointer);
    Log("HOOK %s %s", name, (a == MH_OK && b == MH_OK) ? "in place" : "FAILED");
}
// ---------------------------------------------------------------- clean exit
// Without this, the game ended in heap corruption (c0000374) inside UnityPlayer as it closed. On exit
// the mod now ends its OpenXR session and switches its hooks off before the process goes.
typedef void(WINAPI* ExitProcess_t)(UINT);
static ExitProcess_t oExitProcess;
static volatile LONG g_exiting = 0;
static void ShutdownForExit(const char* how) {
    if (InterlockedExchange(&g_exiting, 1)) return;
    Log("EXIT %s: shutting VR down", how);
    g_vr = false;
    wxr::Shutdown();
    MH_DisableHook(MH_ALL_HOOKS);
    Log("EXIT hooks off");
}
static void WINAPI hkExitProcess(UINT code) { ShutdownForExit("ExitProcess"); oExitProcess(code); }
typedef BOOL(WINAPI* TerminateProcess_t)(HANDLE, UINT);
static TerminateProcess_t oTerminateProcess;
static BOOL WINAPI hkTerminateProcess(HANDLE h, UINT code) {
    if (h == GetCurrentProcess() || GetProcessId(h) == GetCurrentProcessId()) ShutdownForExit("TerminateProcess");
    return oTerminateProcess(h, code);
}
static void HookExit() {
    void* ep = (void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "ExitProcess");
    MH_STATUS a = MH_CreateHook(ep, (void*)&hkExitProcess, (void**)&oExitProcess), b = MH_EnableHook(ep);
    Log("HOOK ExitProcess (clean VR shutdown) %s", (a == MH_OK && b == MH_OK) ? "in place" : "FAILED");
    void* tp = (void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "TerminateProcess");
    MH_STATUS c = MH_CreateHook(tp, (void*)&hkTerminateProcess, (void**)&oTerminateProcess), d = MH_EnableHook(tp);
    Log("HOOK TerminateProcess (clean VR shutdown) %s", (c == MH_OK && d == MH_OK) ? "in place" : "FAILED");
}

static double g_setupT0;
static void Setup() {
    Log("IL2CPP ready, setup on the main thread after %.2f s", Now() - g_setupT0);
    fieldOffset = (FieldOff_t)GetProcAddress(g_ga, "il2cpp_field_get_offset"); fieldType = (FieldType_t)GetProcAddress(g_ga, "il2cpp_field_get_type");
    classFields = (ClassFields_t)GetProcAddress(g_ga, "il2cpp_class_get_fields"); fieldName = (FieldName_t)GetProcAddress(g_ga, "il2cpp_field_get_name");
    fieldFlags = (FieldFlags_t)GetProcAddress(g_ga, "il2cpp_field_get_flags");
    if (!fieldOffset || !fieldType || !classFields || !fieldName || !fieldFlags) { Log("HOOKMAP IL2CPP field functions missing: mod stays off"); return; }
    void* q = FindClass("UnityEngine", "Camera"); const char* n = "Camera";
    mCamGetW2C = Need(q, n, "get_worldToCameraMatrix", 0); mCamSetW2C = Need(q, n, "set_worldToCameraMatrix", 1);
    mCamGetProj = Need(q, n, "get_projectionMatrix", 0); mCamSetProj = Need(q, n, "set_projectionMatrix", 1);
    mCamResetW2C = Need(q, n, "ResetWorldToCameraMatrix", 0); mCamResetProj = Need(q, n, "ResetProjectionMatrix", 0);
    mCamGetTarget = Need(q, n, "get_targetTexture", 0); mCamSetTarget = Need(q, n, "set_targetTexture", 1);
    mCamPixW = Need(q, n, "get_pixelWidth", 0); mCamPixH = Need(q, n, "get_pixelHeight", 0);
    mCamSetCull = Need(q, n, "set_cullingMatrix", 1); mCamResetCull = Need(q, n, "ResetCullingMatrix", 0);
    mCamFov = Need(q, n, "get_fieldOfView", 0); mCamNear = Need(q, n, "get_nearClipPlane", 0); mCamFar = Need(q, n, "get_farClipPlane", 0);
    mCompTransform = Need(FindClass("UnityEngine", "Component"), "Component", "get_transform", 0);
    mTrPos = Need(FindClass("UnityEngine", "Transform"), "Transform", "get_position", 0);
    q = FindClass("UnityEngine", "Object"); mObjName = Need(q, "Object", "get_name", 0); mSetHideFlags = Need(q, "Object", "set_hideFlags", 1); mObjAlive = Need(q, "Object", "op_Implicit", 1);
    q = FindClass("UnityEngine", "RenderTexture");
    mRTCtor = Need(q, "RenderTexture", ".ctor", 4, "System.Int32,System.Int32,System.Int32,UnityEngine.RenderTextureFormat"); mRTCreate = Need(q, "RenderTexture", "Create", 0);
    mTexNative = Need(FindClass("UnityEngine", "Texture"), "Texture", "GetNativeTexturePtr", 0);
    q = FindClass("UnityEngine", "Time"); mTimeTime = Need(q, "Time", "get_time", 0); mTimeScale = Need(q, "Time", "get_timeScale", 0);
    mTimeFrame = Need(q, "Time", "get_frameCount", 0); mTimeMaxDelta = Need(q, "Time", "get_maximumDeltaTime", 0);
    q = FindClass("UnityEngine", "QualitySettings"); mVSync = Need(q, "QualitySettings", "get_vSyncCount", 0); mSetVSync = Need(q, "QualitySettings", "set_vSyncCount", 1);
    q = FindClass("UnityEngine", "Application"); mTargetFps = Need(q, "Application", "get_targetFrameRate", 0); mSetTargetFps = Need(q, "Application", "set_targetFrameRate", 1);
    typedef void (*RunBg_t)(bool); RunBg_t runBg = (RunBg_t)il2cpp_resolve_icall("UnityEngine.Application::set_runInBackground"); Log("HOOKMAP Application::set_runInBackground %s", runBg ? "found" : "NOT FOUND");
    q = FindClass("UnityEngine", "Screen"); mScreenW = Need(q, "Screen", "get_width", 0); mScreenH = Need(q, "Screen", "get_height", 0);
    mGfxType = Need(FindClass("UnityEngine", "SystemInfo"), "SystemInfo", "get_graphicsDeviceType", 0);
    kView = FindClass("", GN_VIEW); kAsset = FindClass("", GN_ASSET); void* kPipe = FindClass("", GN_PIPELINE);
    mCurAsset = Need(kPipe, GN_PIPELINE, GN_CURRENT_ASSET, 0);
    mViewRender = Need(kView, GN_VIEW, GN_VIEW_RENDER, 3); mViewCtor = Need(kView, GN_VIEW, ".ctor", 2); mViewDispose = Need(kView, GN_VIEW, "Dispose", 0);
    mDlssOn = Need(kView, GN_VIEW, "DLSSEnabled", 0); mCurveOn = Need(kView, GN_VIEW, "CurvedWorldEnabled", 0); mGpuCullOn = Need(kView, GN_VIEW, "IsGPUCullingEnabled", 0);
    offViewType = Off(kView, GN_VIEW_TYPE); offCurveParams = Off(kView, GN_VIEW_CURVE_PARAMS); offCurvePivot = Off(kView, GN_VIEW_CURVE_PIVOT);
    offDlss = Off(kView, GN_VIEW_DLSS); offCullCurved = Off(kAsset, GN_ASSET_CULL_CURVED);
    offAnyRender = Off(kAsset, GN_ASSET_ANY_RENDER); offCullResults = Off(kView, GN_VIEW_CULL_RESULTS); mDrawUI = Need(kView, GN_VIEW, GN_VIEW_DRAW_UI, 0);
    q = FindClass("", GN_CONTEXT); for (void* it = nullptr; MethodInfo* m = q ? il2cpp_class_get_methods(q, &it) : nullptr;) {
        if (strcmp(il2cpp_method_get_name(m), GN_CONTEXT_TARGET) || il2cpp_method_get_param_count(m) != 4) continue;
        char* tn = il2cpp_type_get_name(il2cpp_method_get_param(m, 0)); if (!strstr(tn, "[]")) mSetTargetRT = m; il2cpp_free(tn);
    }
    Log("HOOKMAP %s.%s (one colour target) %s", GN_CONTEXT, GN_CONTEXT_TARGET, mSetTargetRT ? "found" : "NOT FOUND"); if (!mSetTargetRT) g_missing++;
    q = FindClass("UnityEngine", "Shader"); mSetGlobal = Need(q, "Shader", "SetGlobalFloat", 2, "System.String,System.Single"); mGetGlobal = Need(q, "Shader", "GetGlobalFloat", 1, "System.String");
    offHdr = Off(kAsset, GN_ASSET_HDR); offDrs = Off(kAsset, GN_ASSET_DRS); offDlssAsset = Off(kAsset, GN_ASSET_DLSS); offDlssMode = Off(kAsset, GN_ASSET_DLSS_MODE); offPreset = Off(kAsset, GN_ASSET_PRESET); for (const char* f : GN_ASSET_UPSCALE_ON) offUpscaleOn.push_back(Off(kAsset, f)); for (const char* f : GN_ASSET_UPSCALE_NUM) offUpscaleNum.push_back(Off(kAsset, f));
    for (const char* f : {GN_ASSET_MOTION_BLUR, GN_ASSET_MOTION_BLUR2, GN_ASSET_SSR}) if (size_t o = Off(kAsset, f)) g_eyeOffSwitches.push_back(o);
    q = FindClass("UnityEngine", "Texture2D"); mWhiteTex = Need(q, "Texture2D", "get_whiteTexture", 0); mBlackTex = Need(q, "Texture2D", "get_blackTexture", 0);
    kPlayerCamera = FindClass(GN_NS_GAME, GN_PLAYER_CAMERA); q = kPlayerCamera; n = GN_PLAYER_CAMERA;
    mPcTargetPos = Need(q, n, "get_TargetPosition", 0); mPcGameplay = Need(q, n, "get_IsInGameplayMode", 0); mPcCineWeight = Need(q, n, "get_CinematicWeight", 0); mPcRigWeight = Need(q, n, "get_CinematicRigWeight", 0);
    offPcCamera = Off(q, GN_PC_CAMERA); offPcTarget = Off(q, GN_PC_TARGET); fPcAll = q ? il2cpp_class_get_field_from_name(q, GN_PC_ALL) : nullptr;
    void* kLoad = FindClass(GN_NS_LOADING, GN_LOADING); mLoadShowing = Need(kLoad, GN_LOADING, "IsShowingAnyScreen", 0);
    void* icW2S = (void*)il2cpp_resolve_icall("UnityEngine.Camera::WorldToScreenPoint_Injected(System.IntPtr,UnityEngine.Vector3&,UnityEngine.Camera/MonoOrStereoscopicEye,UnityEngine.Vector3&)");
    if (!icW2S) icW2S = (void*)il2cpp_resolve_icall("UnityEngine.Camera::WorldToScreenPoint_Injected");
    Log("HOOKMAP Camera icall WorldToScreenPoint %s", icW2S ? "found" : "NOT FOUND");
    void* icReset = (void*)il2cpp_resolve_icall("UnityEngine.Camera::ResetProjectionMatrix_Injected(System.IntPtr)"); void* icFov = (void*)il2cpp_resolve_icall("UnityEngine.Camera::get_fieldOfView_Injected(System.IntPtr)");
    Log("HOOKMAP Camera icalls ResetProjectionMatrix %s, get_fieldOfView %s", icReset ? "found" : "NOT FOUND", icFov ? "found" : "NOT FOUND");
    g_issue = (IssuePluginEvent_t)il2cpp_resolve_icall("UnityEngine.GL::GLIssuePluginEvent"); Log("HOOKMAP GL::GLIssuePluginEvent %s", g_issue ? "found" : "NOT FOUND");
    static void* oTick;
    Hook(Need(FindClass(GN_NS_PLAYMODE, GN_BACKTRACE), GN_BACKTRACE, "Tick", 1), (void*)&hkNoTick, &oTick, "InitializeBacktrace.Tick");
    if (wxr::LabFail("names")) g_missing++;
    if (g_missing || !g_issue || !offViewType || !offCurveParams || !offCurvePivot || !offDlss || !offCullCurved || !offAnyRender || !offCullResults || !offHdr || !offDrs || !offDlssAsset || !offDlssMode || !offPcCamera || !offPcTarget || !fPcAll || !icReset || !icFov) { Log("HOOKMAP something is missing (%d methods): VR stays off", g_missing); TellPlayer("VR DID NOT START", "This version of the game is not the one the mod was made for.", "Look for a newer version of the mod. Until then the game plays normally on the monitor."); return; }
    int gfx = SGet<int>(mGfxType);
    Log("GRAPHICS device type %d (2 = Direct3D 11, 18 = Direct3D 12, 21 = Vulkan)", gfx);
    if (runBg) runBg(true);
    if (gfx != 2 || wxr::LabFail("graphics")) { Log("GRAPHICS not Direct3D 11: VR stays off. Start the game without a graphics API option"); TellPlayer("VR DID NOT START", "The game is not running in Direct3D 11, which the mod needs.", "Remove options such as -force-d3d12 or -force-vulkan from the game's launch options in Steam, then start it again."); return; }
    LoadSettings(); LogSettings("start");
    auto hookRaw = [](void* t, void* d, void** o, const char* n) { MH_STATUS a = MH_CreateHook(t, d, o), b = MH_EnableHook(t); Log("HOOK %s %s", n, a == MH_OK && b == MH_OK ? "in place" : "FAILED"); };
    hookRaw(icReset, (void*)&hkResetProj, (void**)&oResetProj, "Camera.ResetProjectionMatrix (engine)"); hookRaw(icFov, (void*)&hkGetFov, (void**)&oGetFov, "Camera.get_fieldOfView (engine)");
    Hook(mSetTargetRT, (void*)&hkSetTarget, (void**)&oSetTarget, "MoonRenderContext.SetRenderTarget");
    Hook(mDrawUI, (void*)&hkDrawUI, (void**)&oDrawUI, "MoonRenderPipelineView.DrawUI");
    Hook(Need(kView, GN_VIEW, "CurvedWorldScaledAmount", 0), (void*)&hkGetAmount, (void**)&oGetAmount, "CurvedWorldScaledAmount");
    Hook(FindMethod(kLoad, GN_LOADING_SHOW, 2), (void*)&hkShowLoad, (void**)&oShowLoad, "LoadingScreenAPI.ShowLoadingScreen");
    // Post effects that don't belong in a headset.
    static const char* fx[8] = {"DepthOfField", "MotionBlur", "Bloom", "ChromaticAberration", "Grain", "AmbientOcclusion", "ScreenSpaceReflections", "Vignette"};
    static void* det[8] = {(void*)&hkFx<0>, (void*)&hkFx<1>, (void*)&hkFx<2>, (void*)&hkFx<3>, (void*)&hkFx<4>, (void*)&hkFx<5>, (void*)&hkFx<6>, (void*)&hkFx<7>};
    std::vector<void*> bodies;
    for (int i = 0; i < 8; i++) {
        MethodInfo* f = FindMethod(FindClass(GN_NS_POST, fx[i]), "IsEnabledAndSupported", 1);
        if (f && std::find(bodies.begin(), bodies.end(), f->methodPointer) != bodies.end()) { Log("HOOK %s off in the eyes: shares a function already hooked", fx[i]); continue; }
        if (f) bodies.push_back(f->methodPointer);
        Hook(f, det[i], (void**)&oFx[i], fx[i]);
    }
    if (icW2S) {
        hookRaw(icW2S, (void*)&hkWorldToScreen, (void**)&oWorldToScreen, "Camera.WorldToScreenPoint (engine)");
        Hook(FindMethod(FindClass(GN_NS_GAME, "EntityNameView"), "UpdatePosition", 3), (void*)&hkNamePos, (void**)&oNamePos, "EntityNameView.UpdatePosition");
        Hook(FindMethod(FindClass(GN_NS_GAME, "FloatingTextView"), "UpdatePosition", 1), (void*)&hkFloatPos, (void**)&oFloatPos, "FloatingTextView.UpdatePosition");
        void* kI = FindClass(GN_NS_GAME, "PlayerInteractionView");
        Hook(FindMethod(kI, "UpdateInteractionVisualPosition", 1), (void*)&hkInteractPos, (void**)&oInteractPos, "PlayerInteractionView.UpdateInteractionVisualPosition");
        Hook(FindMethod(kI, "ShowApproachIcon", 1), (void*)&hkApproach, (void**)&oApproach, "PlayerInteractionView.ShowApproachIcon");
        Hook(FindMethod(FindClass(GN_NS_OVERLAY, "RequestSpatialPrompt"), "TranslatePosition", 3), (void*)&hkSpatial, (void**)&oSpatial, "RequestSpatialPrompt.TranslatePosition");
    }
    Hook(FindMethod(FindClass(GN_NS_GAME, GN_KEYBOARD), "PollInputs", 2), (void*)&hkPollKeys, (void**)&oPollKeys, GN_KEYBOARD ".PollInputs");
    Hook(FindMethod(FindClass(GN_NS_GAME, GN_MOUSE), "PollInput", 2), (void*)&hkPollMouse, (void**)&oPollMouse, GN_MOUSE ".PollInput");
    void* kF = FindClass(GN_NS_GAME, GN_FADER);
    Hook(FindMethod(kF, "ConstructCapsule", 6), (void*)&hkCapsule, (void**)&oCapsule, GN_FADER ".ConstructCapsule");
    Hook(FindMethod(kF, "ConstructPredictionCapsule", 5), (void*)&hkCapsuleP, (void**)&oCapsuleP, GN_FADER ".ConstructPredictionCapsule");
    Hook(FindMethod(kF, "ConstructBlockerCapsule", 5), (void*)&hkCapsuleB, (void**)&oCapsuleB, GN_FADER ".ConstructBlockerCapsule");
    void *kA = FindClass(GN_NS_GAME, GN_AIM), *kS = nullptr; for (const char* ns : {GN_NS_FSM, "Moon", "", GN_NS_GAME}) if (!kS) kS = FindClass(ns, GN_STATES);
    offAimStates = Off(kA, GN_AIM_STATES); offAimHard = Off(kA, GN_AIM_HARD); offStatesNow = Off(kS, GN_STATES_NOW);
    if (offAimStates && offAimHard && offStatesNow) Hook(FindMethod(kA, "OnUpdate", 1), (void*)&hkAim, (void**)&oAim, GN_AIM ".OnUpdate");
    kPlayerMenu = nullptr; for (const char* ns : {"", GN_NS_GAME}) if (!kPlayerMenu) kPlayerMenu = FindClass(ns, GN_PLAYER_MENU);
    mPmOpen = Need(kPlayerMenu, GN_PLAYER_MENU, "get_IsOpen", 0); mPmState = Need(kPlayerMenu, GN_PLAYER_MENU, "get_CurrentState", 0); offPmSelector = Off(kPlayerMenu, GN_PM_SELECTOR);
    if (mPmOpen && mPmState && offPmSelector) Hook(FindMethod(kPlayerMenu, "OnEnable", 0), (void*)&hkMenuOn, (void**)&oMenuOn, "PlayerMenu.OnEnable");
    HookInputIcalls();
    Hook(FindMethod(FindClass("J2i.Net.XInputWrapper", "XInput"), "XInputGetState", 2), (void*)&hkXInputGetState, (void**)&oXInputGetState, "XInput.XInputGetState (pad for the menu)");
    SetupKeep(); gameset::Setup(); ds::SetupStyle(); ds::Start();
    HookExit();
    Hook(mViewRender, (void*)&hkViewRender, (void**)&oViewRender, "MoonRenderPipelineView.Render");
}
typedef void* (*RuntimeInvoke_t)(MethodInfo*, void*, void**, void**);
static RuntimeInvoke_t oRuntimeInvoke; static bool g_setupDone = false;
static void* hkRuntimeInvoke(MethodInfo* m, void* obj, void** params, void** exc) {
    if (!g_setupDone) { g_setupDone = true; if (FindClass("", GN_PIPELINE)) Setup(); else g_setupDone = false; }
    return oRuntimeInvoke(m, obj, params, exc);
}
static DWORD WINAPI InitThread(void*) {
    g_setupT0 = Now();
    MH_Initialize();
    HookNetwork();
    while (!(g_ga = GetModuleHandleW(L"GameAssembly.dll"))) Sleep(1);
    if (!BindIl2cpp()) return 0;
    void* ri = GetProcAddress(g_ga, "il2cpp_runtime_invoke");
    MH_STATUS a = MH_CreateHook(ri, (void*)&hkRuntimeInvoke, (void**)&oRuntimeInvoke), b = MH_EnableHook(ri);
    Log("HOOK il2cpp_runtime_invoke %s, GameAssembly seen after %.3f s", (a == MH_OK && b == MH_OK) ? "in place" : "FAILED", Now() - g_setupT0);
    HookPresent();
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        QueryPerformanceFrequency(&g_qpf); QueryPerformanceCounter(&g_qp0); timeBeginPeriod(1);
        wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
        g_gameDir = p; g_gameDir = g_gameDir.substr(0, g_gameDir.find_last_of(L"\\/") + 1);
        g_log = _wfopen((g_gameDir + L"WickedVR.log").c_str(), L"w");
        Log("WickedVR %s (build %d), built " __DATE__ " " __TIME__, MOD_VERSION, MOD_BUILD);
        wxr::SetLogger(&Log);
        CloseHandle(CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr));
    }
    return TRUE;
}
