// OpenXR side of No Rest for the Wicked VR (64-bit, D3D11).
// The game never waits for the headset: OpenXR runs on its own thread with its own D3D11 device. The game's render
// thread copies each finished frame into a ring of shared textures (keyed mutexes, never waited on: a busy slot is
// skipped and counted). The XR thread sends each game frame once and only new ones; when the game is late it waits,
// so the headset software sees and counts the miss.
#pragma once
#include <cstdint>
struct ID3D11Texture2D; struct IDXGISwapChain;

namespace wxr {

enum State { Off = 0, Starting = 1, Running = 2, Failed = 3, Stopped = 4 };

struct Views {
    bool valid = false, focused = false;
    int sessionState = 0;
    double periodSec = 0;      // the runtime's display period
    double tickAt = 0;         // QueryPerformanceCounter seconds when xrWaitFrame came back
    float local[2][3] = {};    // each eye from the recenter point, in the recenter frame (metres; x right, y up, z back)
    float turn[2][4] = {};     // each eye's rotation in the recenter frame (xyzw)
    float pose[2][7] = {};     // each eye in the room: position xyz, orientation xyzw (as located)
    float fov[2][4] = {};      // angles left, right, up, down (radians)
    int64_t displayTime = 0;
    uint32_t recenters = 0;
};

// A flat panel in the recenter frame: centre, rotation, width in metres (height follows the picture).
struct PanelPose { float at[3] = {0, 0, -1}; float turn[4] = {0, 0, 0, 1}; float width = 1; };
// The HUD picture is wider than the screen: a side on the left, the screen in the middle, a gap, and the label area on the right,
// where names, damage numbers and prompts are drawn for a panel of their own. Wider and not taller, because Unity scales the
// overlay canvases (dialogue, prompts) by the picture's height and centres them in its width. In screen widths.
// The edge on the right keeps the version number the game shows in the corner off the label panel.
static const float kLabelGap = 0.25f, kLabelEdge = 0.2f, kHudLeft = 1 + kLabelGap + kLabelEdge, kLabelLeft = kHudLeft + 1 + kLabelGap, kHudWide = kLabelLeft + 1 + kLabelEdge;
struct Panels {
    PanelPose hud, window;
    int hudMode = 0;           // 0 fixed in the room, 1 follows the head, 2 hidden
};

void SetLogger(void (*log)(const char* fmt, ...));
void Configure(float resolution, int screenW, int screenH);   // before Start
void Start();
int GetState();
int LastError();
static const int kNoLoader = -1000001;   // LastError when openxr_loader.dll could not be loaded
bool LabFail(const char* what);     // lab: WickedVR\lab_fail.txt names the start failure to act out
const char* RuntimeName();
const char* HeadsetName();
int EyeWidth();                     // 0 until the ring is ready
int EyeHeight();
int RecommendedWidth();
int RecommendedHeight();
void SetPicture(int choice);          // flat panels: 0 Auto (by VR software), 1 Steady (in the eye pictures), 2 Panel (own quad layers); any time
int LayerInUse();                   // panels: 1 drawn into the eye pictures, 0 own quad layers, -1 not known yet
bool GetViews(Views* out);
void LabHead(const float h[5]);      // lab: a pretend head offset, x y z in metres, yaw pitch in degrees; the world and every panel see it
void Recenter(const char* why);
void SetPanels(const Panels& p);
// Game main thread: hand over this frame's textures (native pointers), then GL.IssuePluginEvent(RenderEventFunc(), 1).
// hudBlack and hudWhite are the HUD drawn over black and over white; the difference gives its transparency.
struct Frame { void* eye[2] = {}; void* hudBlack = nullptr; void* hudWhite = nullptr; bool solidHud = false; bool labels = false; PanelPose labelsAt; Views views; uint32_t frameNo = 0; };
void QueueFrame(const Frame& f);
void* RenderEventFunc();
// Game render thread, from the Present hook, before the game's own Present. A frame without eye pictures goes to the
// video window; a frame with them gets a copy of the left eye on the monitor.
void OnPresent(IDXGISwapChain* sc);
void RequestSnapshot(const char* folder, const char* name);   // both eyes as sent, side by side, plus the flat panel
void Shutdown();

struct Stats {
    uint32_t queued, copied, windows, skippedBusy, skippedNoSlots, dropped, xrFrames, xrLate, layersSent;
    double waitMsAvg, waitMsMax, endMsAvg, endMsMax, copyMsMax, gapMsMax;
};
void TakeStats(Stats* out);         // counters since the last call

// ------------------------------------------------------------------------------------------------ mod menu panel
// The menu's content is built on the game's main thread (native\Menu.inc) and handed over as a snapshot; the XR thread
// draws it with Dear ImGui into its own texture.
struct MenuRow { char label[48]; char value[48]; bool button; };
struct MenuSnapshot {
    bool visible = false;
    bool playstation = false;   // L1 and R1 instead of LB and RB
    bool problem = false;       // title reads VR DID NOT START
    int tabCount = 0, tab = 0;
    char tabs[6][24] = {};
    int rowCount = 0, row = 0;
    MenuRow rows[8] = {};
    char explain[400] = "";
    char hint[160] = "";
    char readout[200] = "";
    char version[48] = "";
    float size = 1.0f, height = 0.0f, distance = 0.8f, side = 0.0f;
    uint32_t placement = 0;     // counts opens and placement changes: the panel only moves when this or the recenter does
    const char* cause = "";
};
void SetMenu(const MenuSnapshot& m);
}  // namespace wxr
