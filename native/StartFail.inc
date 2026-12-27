// ---------------------------------------------------------------- VR did not start: say so on the monitor
// A flat game is never silent: the player gets one window with the reason and one thing to do. It runs on its own
// thread, so the game goes on behind it. Same idea as AI Limit VR (same author).
static void TellPlayer(const char* title, const char* reason, const char* step) {
    static volatile LONG shown = 0; if (InterlockedExchange(&shown, 1)) return;
    static char msg[900];
    sprintf_s(msg, "%s\n\n%s\n\n%s\n\nThe game runs on the monitor for now. The details are in WickedVR.log in the game folder.", title, reason, step);
    Log("%s: %s Told the player: %s", title, reason, step);
    CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD { MessageBoxA(nullptr, msg, "No Rest for the Wicked VR", MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND); Log("START message closed"); return 0; }, nullptr, 0, nullptr));
}
static void TellStartFailure() {
    int err = wxr::LastError(); char reason[200];
    const char* why = "The VR software reported an error"; const char* step = "Restart your VR software (SteamVR or Virtual Desktop), then start the game again.";
    switch (err) {
        case wxr::kNoLoader: why = "A file of the mod is missing or blocked (WickedVR\\openxr_loader.dll)"; step = "Install the mod again. If the file disappears again, your virus scanner removed it."; break;
        case -51: why = "No VR software was found"; step = "Start SteamVR or Virtual Desktop first, with the headset connected, then start the game again."; break;
        case -32: why = "An add-on for OpenXR would not load"; step = "Update or remove OpenXR add-ons such as OpenXR Toolkit or ReShade, then start the game again."; break;
        case -34: case -35: why = "The VR software runs, but it sees no headset"; step = "Turn the headset on and connect it, then start the game again."; break;
    }
    if (err == wxr::kNoLoader || !err) sprintf_s(reason, "%s.", why); else sprintf_s(reason, "%s (OpenXR error %d).", why, err);
    TellPlayer("VR DID NOT START", reason, step);
}
// Once a frame until VR runs, then never again.
static void WatchStart() {
    static bool done = false; static double since = 0; if (done) return;
    int s = wxr::GetState(); if (s == wxr::Off) return; if (!since) since = Now();
    if (s == wxr::Failed) { done = true; TellStartFailure(); }
    else if (s != wxr::Starting) done = true;
    else if (Now() - since > 60) { done = true; TellPlayer("VR IS STILL WAITING FOR THE HEADSET", "The VR software has not switched the headset on for this game after a minute.", "Put the headset on. If it stays dark, restart the VR software and the game."); }
}
