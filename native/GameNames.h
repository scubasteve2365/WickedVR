// Every class, method and field name the mod uses from No Rest for the Wicked (Steam build 22928553).
// Names only, no addresses: offsets are asked from the game at run time. A name that is missing switches that part off.
#pragma once
#define GN_PIPELINE "MoonRenderPipeline"
#define GN_VIEW "MoonRenderPipelineView"
#define GN_ASSET "MoonRenderPipelineAsset"
#define GN_VIEW_RENDER "Render"            // (ScriptableRenderContext, Camera camera, Camera cameraUI)
#define GN_VIEW_TYPE "ViewType"            // 0 Game, 1 Scene, 2 Preview, 3 Reflection, 4 RTT
#define GN_VIEW_CURVE_PARAMS "m_curvedWorldParams"
#define GN_VIEW_CURVE_PIVOT "m_curvedWorldPivot"
#define GN_VIEW_DLSS "m_DLSS"
#define GN_CURRENT_ASSET "get_currentAsset"
#define GN_ASSET_CULL_CURVED "CurvedWorldCullCurved"
#define GN_NS_PLAYMODE "Moon.Playmode"
#define GN_BACKTRACE "InitializeBacktrace"
#define GN_CONTEXT "MoonRenderContext"
#define GN_CONTEXT_TARGET "SetRenderTarget"  // (RenderTargetIdentifier, Nullable depth, Nullable viewport, ClearSettings): the overload with one colour target
#define GN_VIEW_DRAW_UI "DrawUI"
#define GN_ASSET_ANY_RENDER "AnyRenderingEnabled"
#define GN_VIEW_CULL_RESULTS "m_cullingResults"
#define GN_ASSET_HDR "HDREnabled"
#define GN_ASSET_DRS "DRSEnabled"
#define GN_ASSET_DLSS "DLSSEnabled"
#define GN_ASSET_DLSS_MODE "DLSSMode"
// Whatever sets how big a picture the upscaler starts from, and with which model: on/off switches first, then numbers.
#define GN_ASSET_UPSCALE_ON {"DLSSEnabled", "FSR2Enabled", "FSR3Enabled"}
#define GN_ASSET_UPSCALE_NUM {"DLSSMode", "DLSSModel", "FSR2Mode", "FSR3Mode", "ResolutionScale"}
#define GN_ASSET_MOTION_BLUR "MotionBlurEnabled"
#define GN_ASSET_MOTION_BLUR2 "FrameIndependentMotionBlurEnabled"
#define GN_ASSET_SSR "SSREnabled"
#define GN_NS_GAME "Moon.Forsaken"
#define GN_NS_OVERLAY "Moon.Forsaken.PlayerOverlayUI"
#define GN_NS_POST "UnityEngine.Rendering.PostProcessing"
#define GN_PLAYER_CAMERA "PlayerCamera"
#define GN_PC_ALL "All"
#define GN_PC_CAMERA "m_camera"
#define GN_PC_TARGET "m_target"
#define GN_NS_LOADING "Moon.LoadingScreen"
#define GN_LOADING "LoadingScreenAPI"
#define GN_LOADING_SHOW "ShowLoadingScreen" // (LoadingScreenMode mode, bool showLoadingBar)
#define GN_GLOBAL_NEAR_FOG_START "_distanceFogNearStart"  // shader settings, units relative to the hero, negative = towards the camera
#define GN_GLOBAL_NEAR_FOG_END "_distanceFogNearEnd"
#define GN_KEYBOARD "RevisedKeyboardInput"     // the game's own keyboard reader: PollInputs(dt, inFocus)
#define GN_MOUSE "RevisedMouseInput"           // the same for the mouse: PollInput(dt, inFocus)
#define GN_FADER "ObjectFaderSystem"           // fades what stands between the camera and a character
#define GN_AIM "PlayerAimView"                 // the lock-on marker: its state machine says whether a target is locked
#define GN_AIM_STATES "m_stackedStateMachine"
#define GN_AIM_HARD "m_enemyHardLockState"
#define GN_NS_FSM "Moon.FSM"
#define GN_STATES "StackedStateMachine"
#define GN_STATES_NOW "<CurrentState>k__BackingField"
#define GN_PLAYER_MENU "PlayerMenu"            // holds every screen the player can open
#define GN_PM_SELECTOR "MenuSelector"          // the small ribbon the pause button opens: stays with the HUD
#define GN_HUD "PlayerHUD"                   // the live one is "playerHUD(Clone)"; its pieces are listed by path in Parts.inc
#define GN_CORE "Core"
#define GN_CONTROLS_TAB "ControlsSettingsTab"  // the game's own settings page: its button style row calls OnGamepadInputStyleSelected(0 Xbox, 1 PlayStation)
#define GN_PAD_STYLE "GamepadInputStyle"
#define GN_SETTING_DEFAULTS "PlayerSettingsDefaultsAPI"  // the game's own first choices, by graphics card
#define GN_ASSET_PRESET "SelectedQualityPreset"          // Low 1 to Ultra 4: the game applies a change once a frame
#define GN_NS_CULLING "Moon.Culling"
#define GN_CULL_ENTITIES "CullEntities"        // switches characters and things off when the game's own camera can't see them
#define GN_CULL_OUT "IsOutOfFrustum"           // (Frame, EntityViewState, in EntityCullingData)
#define GN_CULL_ROOT "GetCullingRootTransform" // (Frame, EntityViewState): where the thing stands
#define GN_CULL_STATE "CullingState"
#define GN_CULL_GPU "GPUEntityViewCulling"
#define GN_CULL_GPU_STATE "GPUEntityViewCullingState"
#define GN_CULL_NEAR "ProximityOverride"       // units squared around the hero where characters always count as seen
#define GN_CULL_NEAR_ON "UseProximityOverride"
#define GN_NS_LOOP "Moon.TheLoop"
#define GN_VIEW_FRAME "ViewFrame"
#define GN_VIEW_FRAME_NOW "s_activeViewFrame"
#define GN_VIEW_FRAME_CULLING "Culling"
#define GN_CHARACTER "CharacterView"
#define GN_CHARACTER_BIND "BindToFaderGroup"   // ties a character to the floor it stands on: when that fades, so does the character
