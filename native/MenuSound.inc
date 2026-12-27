// The mod menu's sounds: a few soft plucked strings in D minor, made here in code, never the game's own audio files.
// Played with PlaySound from memory on a small thread of their own, because opening the sound device can take a while and
// must not hold up a frame. With the volume Off nothing is made, started or played.
#include <mmsystem.h>
namespace sound {
enum Kind { Move, Change, Tab, Open, Close, Refused, Count };
static std::vector<uint8_t> g_wav[Count]; static HANDLE g_wake = nullptr; static std::atomic<int> g_next{-1};
static const int kRate = 44100;
// One plucked string: upper partials die sooner than the note itself, plus a tiny tick of the finger.
static void Pluck(std::vector<float>& d, float at, float hz, float amp, float seconds) {
    int s = (int)(at * kRate), n = (int)(seconds * kRate); if ((int)d.size() < s + n) d.resize(s + n, 0);
    static const float part[4] = {1.0f, 0.42f, 0.20f, 0.08f}; uint32_t r = 1;
    for (int i = 0; i < n; i++) {
        float t = (float)i / kRate, v = 0, end = (float)(n - i) / (0.015f * kRate);
        for (int k = 0; k < 4; k++) v += part[k] * expf(-(4.5f + 5.f * k) * t / seconds) * sinf(6.2831853f * hz * (k + 1) * t);
        r = r * 1664525u + 1013904223u; v += ((r >> 16) / 32768.f - 1) * 0.10f * expf(-t * 500);
        d[s + i] += v * amp * (t < 0.003f ? t / 0.003f : 1) * (end < 1 ? end : 1);
    }
}
static void Build(float vol) {
    const float D3 = 146.8f, D4 = 293.7f, F4 = 349.2f, A4 = 440.f, D5 = 587.3f;
    for (int k = 0; k < Count; k++) {
        std::vector<float> d;
        switch (k) {
            case Move: Pluck(d, 0, A4, 0.45f, 0.11f); break;
            case Change: Pluck(d, 0, D5, 0.45f, 0.13f); break;
            case Tab: Pluck(d, 0, F4, 0.40f, 0.20f); Pluck(d, 0.03f, A4, 0.35f, 0.20f); break;
            case Open: Pluck(d, 0, D4, 0.45f, 0.42f); Pluck(d, 0.07f, A4, 0.38f, 0.38f); Pluck(d, 0.14f, D5, 0.34f, 0.36f); break;
            case Close: Pluck(d, 0, D5, 0.36f, 0.30f); Pluck(d, 0.07f, A4, 0.38f, 0.32f); Pluck(d, 0.14f, D4, 0.45f, 0.36f); break;
            case Refused: Pluck(d, 0, D3, 0.50f, 0.16f); break;
        }
        uint32_t data = (uint32_t)d.size() * 2; auto& w = g_wav[k]; w.assign(44 + data, 0);
        auto u32 = [&](int o, uint32_t v) { memcpy(&w[o], &v, 4); }; auto u16 = [&](int o, uint16_t v) { memcpy(&w[o], &v, 2); };
        memcpy(&w[0], "RIFF", 4); u32(4, 36 + data); memcpy(&w[8], "WAVEfmt ", 8); u32(16, 16); u16(20, 1); u16(22, 1);
        u32(24, kRate); u32(28, kRate * 2); u16(32, 2); u16(34, 16); memcpy(&w[36], "data", 4); u32(40, data);
        for (size_t i = 0; i < d.size(); i++) { float v = d[i] * vol; int16_t q = (int16_t)(32767 * (v > 1 ? 1 : v < -1 ? -1 : v)); memcpy(&w[44 + i * 2], &q, 2); }
    }
}
static DWORD WINAPI Worker(void*) {
    float built = -1; bool told = false;
    for (;;) {
        WaitForSingleObject(g_wake, INFINITE); int k = g_next.exchange(-1); float vol = g_set.menuSound; if (k < 0 || vol <= 0) continue;
        if (vol != built) { PlaySoundW(nullptr, nullptr, 0); Build(vol * vol * 0.7f); built = vol; }  // stop first: the old data is about to go
        double t0 = Now(); BOOL ok = PlaySoundW((LPCWSTR)g_wav[k].data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
        if (!told) { told = true; Log("SOUND menu sounds at %.0f%%: %s, first one took %.1f ms on its own thread", vol * 100, ok ? "playing" : "Windows could not play them", (Now() - t0) * 1000); }
    }
}
static void Play(Kind k) {
    if (g_set.menuSound <= 0) return;
    if (!g_wake) { g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr); CloseHandle(CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr)); }
    g_next = k; SetEvent(g_wake);
}
static void Save(const std::wstring& dir) {  // lab: write the sounds out as they are played, to listen to and measure
    if (g_wake) { Log("SOUND save them before the first one plays"); return; }
    Build(g_set.menuSound * g_set.menuSound * 0.7f); static const wchar_t* n[Count] = {L"move", L"change", L"tab", L"open", L"close", L"refused"};
    for (int k = 0; k < Count; k++) if (FILE* f = _wfopen((dir + L"menu_" + n[k] + L".wav").c_str(), L"wb")) { fwrite(g_wav[k].data(), 1, g_wav[k].size(), f); fclose(f); }
}
}  // namespace sound
