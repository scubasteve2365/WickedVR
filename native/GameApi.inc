// ---------------------------------------------------------------- game API
static MethodInfo *mCamGetW2C, *mCamSetW2C, *mCamGetProj, *mCamSetProj, *mCamResetW2C, *mCamResetProj, *mCamGetTarget, *mCamSetTarget,
    *mCamPixW, *mCamPixH, *mCamSetCull, *mCamResetCull, *mCamFov, *mCamNear, *mCamFar, *mCompTransform, *mTrPos, *mObjName, *mSetHideFlags,
    *mObjAlive, *mRTCtor, *mRTCreate, *mTexNative, *mTimeTime, *mTimeScale, *mTimeFrame, *mTimeMaxDelta, *mVSync, *mSetVSync, *mTargetFps,
    *mSetTargetFps, *mGfxType, *mScreenW, *mScreenH, *mViewRender, *mViewCtor, *mViewDispose, *mCurAsset, *mDlssOn, *mCurveOn, *mGpuCullOn;
struct Vec3 { float x, y, z; };
typedef size_t (*FieldOff_t)(void*);          static FieldOff_t fieldOffset;
typedef void* (*FieldType_t)(void*);          static FieldType_t fieldType;
typedef void* (*ClassFields_t)(void*, void**); static ClassFields_t classFields;
typedef const char* (*FieldName_t)(void*);    static FieldName_t fieldName;
typedef int (*FieldFlags_t)(void*);           static FieldFlags_t fieldFlags;
static void *kView, *kAsset;
typedef void (*IssuePluginEvent_t)(void* cb, int id); static IssuePluginEvent_t g_issue;
static MethodInfo *mSetTargetRT, *mDrawUI; static size_t offAnyRender, offCullResults;
static size_t offViewType, offCurveParams, offCurvePivot, offDlss, offCullCurved;

template <class R> static R Get(MethodInfo* m, void* o) { return ((R(*)(void*, MethodInfo*))m->methodPointer)(o, m); }
template <class A> static void Set(MethodInfo* m, void* o, A a) { ((void (*)(void*, A, MethodInfo*))m->methodPointer)(o, a, m); }
template <class R> static R SGet(MethodInfo* m) { return ((R(*)(MethodInfo*))m->methodPointer)(m); }
template <class A> static void SSet(MethodInfo* m, A a) { ((void (*)(A, MethodInfo*))m->methodPointer)(a, m); }
static size_t Off(void* k, const char* f) {
    void* x = k ? il2cpp_class_get_field_from_name(k, f) : nullptr; size_t o = x ? fieldOffset(x) : 0;
    Log("HOOKMAP field %s %s (0x%zX)", f, o ? "found" : "NOT FOUND", o); return o;
}
static std::string NameOf(void* o) {
    std::string n; if (!o) return "none";
    Il2CppString* s = Get<Il2CppString*>(mObjName, o);
    for (int i = 0; s && i < s->length && i < 80; i++) n += (char)s->chars[i];
    return n;
}
static bool Alive(void* o) { return o && ((bool (*)(void*, MethodInfo*))mObjAlive->methodPointer)(o, mObjAlive); }
static Il2CppObject* MakeRT(int w, int h) {
    Il2CppObject* rt = il2cpp_object_new(FindClass("UnityEngine", "RenderTexture"));
    il2cpp_gchandle_new(rt, true);
    ((void (*)(void*, int, int, int, int, MethodInfo*))mRTCtor->methodPointer)(rt, w, h, 24, 0, mRTCtor);  // ARGB32
    Get<bool>(mRTCreate, rt);
    Set<int>(mSetHideFlags, rt, 32);  // DontUnloadUnusedAsset: the game's own clean-up would destroy it
    return rt;
}

static void* Asset() { return SGet<void*>(mCurAsset); }

// ---------------------------------------------------------------- pipeline asset switches, by name
static void AssetField(const std::string& name, const std::string* val) {
    uint8_t* a = (uint8_t*)Asset(); if (!a) { Log("ASSET none"); return; }
    void* it = nullptr; int n = 0;
    while (void* f = classFields(kAsset, &it)) {
        if (fieldFlags(f) & 0x10) continue;  // static
        const char* fn = fieldName(f);
        if (val ? strcmp(fn, name.c_str()) != 0 : (name != "*" && !strstr(fn, name.c_str()))) continue;
        char* tn = il2cpp_type_get_name(fieldType(f)); std::string t = tn; il2cpp_free(tn);
        uint8_t* p = a + fieldOffset(f);
        if (val) {
            if (t == "System.Boolean") *p = atoi(val->c_str()) != 0;
            else if (t == "System.Single") *(float*)p = (float)atof(val->c_str());
            else if (t == "System.Int32" || t.find('.') != std::string::npos && t.find("Mode") != std::string::npos || t.find("Model") != std::string::npos) *(int*)p = atoi(val->c_str());
            else { Log("ASSET %s has type %s: not set", fn, t.c_str()); return; }
        }
        if (t == "System.Boolean") Log("ASSET %s = %d", fn, *p);
        else if (t == "System.Single") Log("ASSET %s = %g", fn, *(float*)p);
        else if (t == "System.Int32" || t.find("Mode") != std::string::npos) Log("ASSET %s = %d (%s)", fn, *(int*)p, t.c_str());
        n++;
    }
    if (!n) Log("ASSET %s NOT FOUND", name.c_str());
}
