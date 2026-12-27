// ---------------------------------------------------------------- offline: no network except this PC
// Every socket the game's process opens to another machine fails at once (connect, ConnectEx, UDP sends, name lookups).
// Loopback stays: the Steam client uses it. Covers the game's backend, telemetry, Photon and crash uploads.
static volatile LONG g_netBlocked = 0;
static void NetLog(const char* what, const char* where) {
    LONG n = InterlockedIncrement(&g_netBlocked);
    if (n <= 40 || (n % 200) == 0) Log("OFFLINE blocked %s %s (%ld so far)", what, where, n);
}
static bool IsLocal(const sockaddr* a) {
    if (!a) return true;
    if (a->sa_family == AF_INET) { uint32_t ip = ntohl(((const sockaddr_in*)a)->sin_addr.s_addr); return (ip >> 24) == 127 || ip == 0; }
    if (a->sa_family == AF_INET6) {
        const uint8_t* b = ((const sockaddr_in6*)a)->sin6_addr.s6_addr;
        static const uint8_t one[16] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1}, any[16] = {}, map[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
        return !memcmp(b, one, 16) || !memcmp(b, any, 16) || (!memcmp(b, map, 12) && b[12] == 127);
    }
    return a->sa_family == AF_UNIX;
}
static std::string AddrText(const sockaddr* a) {
    char h[64] = "unknown family";
    if (a->sa_family == AF_INET) { const uint8_t* b = (const uint8_t*)&((const sockaddr_in*)a)->sin_addr; sprintf_s(h, "%u.%u.%u.%u:%u", b[0], b[1], b[2], b[3], ntohs(((const sockaddr_in*)a)->sin_port)); }
    else if (a->sa_family == AF_INET6) sprintf_s(h, "ipv6 port %u", ntohs(((const sockaddr_in6*)a)->sin6_port));
    return h;
}
static decltype(&connect) oConnect;
static decltype(&WSAConnect) oWSAConnect;
static decltype(&sendto) oSendto;
static decltype(&WSASendTo) oWSASendTo;
static decltype(&WSAIoctl) oWSAIoctl;
static LPFN_CONNECTEX oConnectEx;
static decltype(&GetAddrInfoW) oGetAddrInfoW;
static decltype(&getaddrinfo) oGetaddrinfo;
static decltype(&GetAddrInfoExW) oGetAddrInfoExW;

static int Refuse(const char* what, const sockaddr* a) { NetLog(what, AddrText(a).c_str()); WSASetLastError(WSAENETUNREACH); return SOCKET_ERROR; }
static int WSAAPI hkConnect(SOCKET s, const sockaddr* a, int n) { return IsLocal(a) ? oConnect(s, a, n) : Refuse("connect", a); }
static int WSAAPI hkWSAConnect(SOCKET s, const sockaddr* a, int n, LPWSABUF c, LPWSABUF d, LPQOS q, LPQOS g) { return IsLocal(a) ? oWSAConnect(s, a, n, c, d, q, g) : Refuse("WSAConnect", a); }
static int WSAAPI hkSendto(SOCKET s, const char* b, int l, int f, const sockaddr* a, int n) { return IsLocal(a) ? oSendto(s, b, l, f, a, n) : Refuse("sendto", a); }
static int WSAAPI hkWSASendTo(SOCKET s, LPWSABUF b, DWORD c, LPDWORD o, DWORD f, const sockaddr* a, int n, LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE r) {
    return IsLocal(a) ? oWSASendTo(s, b, c, o, f, a, n, ov, r) : Refuse("WSASendTo", a);
}
static BOOL PASCAL hkConnectEx(SOCKET s, const sockaddr* a, int n, PVOID b, DWORD bl, LPDWORD bs, LPOVERLAPPED ov) {
    if (IsLocal(a)) return oConnectEx(s, a, n, b, bl, bs, ov);
    Refuse("ConnectEx", a); return FALSE;
}
static int WSAAPI hkWSAIoctl(SOCKET s, DWORD code, LPVOID in, DWORD inN, LPVOID out, DWORD outN, LPDWORD ret, LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE r) {
    int e = oWSAIoctl(s, code, in, inN, out, outN, ret, ov, r);
    static const GUID gConnectEx = WSAID_CONNECTEX;
    if (e == 0 && code == SIO_GET_EXTENSION_FUNCTION_POINTER && in && inN >= sizeof(GUID) && out && outN >= sizeof(void*) && !memcmp(in, &gConnectEx, sizeof(GUID))) {
        void** p = (void**)out;
        if (*p != (void*)&hkConnectEx) { oConnectEx = (LPFN_CONNECTEX)*p; *p = (void*)&hkConnectEx; }
    }
    return e;
}
static bool LocalName(const wchar_t* n) {
    if (!n || !*n) return true;
    wchar_t me[256] = L""; DWORD c = 256; GetComputerNameW(me, &c);
    return !_wcsicmp(n, L"localhost") || !wcsncmp(n, L"127.", 4) || !wcscmp(n, L"::1") || !_wcsicmp(n, me);
}
static std::string Narrow(const wchar_t* w) { std::string s; for (; w && *w; w++) s += (char)*w; return s; }
static int NoHost(const wchar_t* n) { NetLog("name lookup", Narrow(n).c_str()); WSASetLastError(WSAHOST_NOT_FOUND); return WSAHOST_NOT_FOUND; }
static int WSAAPI hkGetAddrInfoW(PCWSTR n, PCWSTR sv, const ADDRINFOW* h, PADDRINFOW* r) {
    if (LocalName(n)) return oGetAddrInfoW(n, sv, h, r);
    if (r) *r = nullptr;
    return NoHost(n);
}
static int WSAAPI hkGetaddrinfo(PCSTR n, PCSTR sv, const ADDRINFOA* h, PADDRINFOA* r) {
    std::wstring w; for (const char* p = n; p && *p; p++) w += (wchar_t)*p;
    if (LocalName(w.c_str())) return oGetaddrinfo(n, sv, h, r);
    if (r) *r = nullptr;
    return NoHost(w.c_str());
}
static INT WSAAPI hkGetAddrInfoExW(PCWSTR n, PCWSTR sv, DWORD ns, LPGUID id, const ADDRINFOEXW* h, PADDRINFOEXW* r, timeval* t, LPOVERLAPPED ov, LPLOOKUPSERVICE_COMPLETION_ROUTINE c, LPHANDLE hd) {
    if (LocalName(n)) return oGetAddrInfoExW(n, sv, ns, id, h, r, t, ov, c, hd);
    if (r) *r = nullptr;
    return NoHost(n);
}
static int HookNetwork() {
    HMODULE w = LoadLibraryW(L"ws2_32.dll"); int ok = 0, all = 0;
    auto h = [&](const char* n, void* d, void** o) {
        all++; void* p = (void*)GetProcAddress(w, n);
        if (p && MH_CreateHook(p, d, o) == MH_OK && MH_EnableHook(p) == MH_OK) ok++; else Log("OFFLINE could not hook %s", n);
    };
    h("connect", (void*)&hkConnect, (void**)&oConnect);
    h("WSAConnect", (void*)&hkWSAConnect, (void**)&oWSAConnect);
    h("sendto", (void*)&hkSendto, (void**)&oSendto);
    h("WSASendTo", (void*)&hkWSASendTo, (void**)&oWSASendTo);
    h("WSAIoctl", (void*)&hkWSAIoctl, (void**)&oWSAIoctl);
    h("GetAddrInfoW", (void*)&hkGetAddrInfoW, (void**)&oGetAddrInfoW);
    h("getaddrinfo", (void*)&hkGetaddrinfo, (void**)&oGetaddrinfo);
    h("GetAddrInfoExW", (void*)&hkGetAddrInfoExW, (void**)&oGetAddrInfoExW);
    Log("OFFLINE network blocked for this game: %d of %d hooks in place (this PC stays reachable)", ok, all);
    return all - ok;
}
