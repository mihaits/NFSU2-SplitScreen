// Part of NFSU2SplitScreen.cpp: rendering: rear-view mirrors for every player.
// Included by NFSU2SplitScreen.cpp in a fixed order (one translation unit); not compiled on its own.

// Single player: player +0x1C names the mirror view (3; the 2-player ctor 0x5F1670 sets 0 = none). The HUD state
// 0x600090 sets flag 0x1000 when the Rear View Mirror option (0x83AA18) is on and the player's camera is bumper or hood;
// on a change of that flag 0x4CA090 calls 0x5F1E10(player; on), which creates a RearViewMirrorCameraMover (ctor
// 0x44BA10(view id, car)) at player +0x244 on the camera of view [+0x1C], or deletes it. The mover reads the view's
// camera when it is built, so the view needs its camera first.
// Split: P1 keeps view 3 (camera 0x8718C0); players 2..6 get views 10..14 (unused by the game) with a camera of their
// own. The game's path above then gives each player a mirror camera that follows their camera choice.
#define MIRROR_OPTION      0x83AA18     // byte: Rear View Mirror on
#define PLAYER_MIRROR_VIEW 0x1C         // player: mirror view id (0 = none)
#define PLAYER_MIRROR_MOVER 0x244       // player: RearViewMirrorCameraMover
static const int kMirrorViewId[MAX_LOCAL_PLAYERS] = {3, 10, 11, 12, 13, 14};
static void* g_mirrorCamera[MAX_LOCAL_PLAYERS];   // players 2..6 (P1 uses the game's 0x8718C0)

static void* MirrorCamera(int k) {
    if (k == 0) return reinterpret_cast<void*>(0x8718C0);
    if (!g_mirrorCamera[k]) {
        void* c = reinterpret_cast<void*(__cdecl*)(size_t)>(FN_MALLOC)(0x320);
        if (!c) return nullptr;
        memset(c, 0, 0x320);
        reinterpret_cast<void*(__thiscall*)(void*)>(FN_CAMERA_CTOR)(c);
        g_mirrorCamera[k] = c;
    }
    return g_mirrorCamera[k];
}

// Called for each player of a split race right after it is built, before the attach (which runs the HUD state).
static void AssignMirrorView(int k, uint8_t* player) {
    if (!player || k < 0 || k >= MAX_LOCAL_PLAYERS) return;
    void* cam = MirrorCamera(k);
    if (!cam) { *reinterpret_cast<int*>(player + PLAYER_MIRROR_VIEW) = 0; return; }
    GetView(kMirrorViewId[k]).camera = static_cast<uint8_t*>(cam);
    *reinterpret_cast<int*>(player + PLAYER_MIRROR_VIEW) = kMirrorViewId[k];
}

static void* MirrorMoverOf(int k) {
    auto* player = static_cast<uint8_t*>(g_localPlayers.byIndex[k]);
    return player ? *reinterpret_cast<void**>(player + PLAYER_MIRROR_MOVER) : nullptr;
}

// Render. In the main render 0x5CAAD0, before the player view loop, 0x5CAE52..0x5CAFEC draws view 3 into RT 0x86E7BC
// when view 3 is active: RT begin (call 0x5BA3C0 at 0x5CAE59), world, cars, glows, flush, ending with call 0x5C2430
// (0x5CAFEC). The block keeps esi = view 3 and ebx = 0 and leaves the stack as it found it, so it runs once per player
// with a mirror on: `MirrorTargetBegin` (the RT begin call) points view 3 at that player's mirror camera and texture,
// updates and re-culls it; `MirrorBlockEndHook` (the last call) jumps back to 0x5CAE52 for the next player.
// View 3 is active while any player's mirror is on (`PrepareMirrors`, every frame): 0x5B9C20 then gives it a world
// view table entry (12 entries at 6P, the table's maximum).
#define VIEW_MIRROR         3
#define RT_MIRROR           0x86E7BC
#define MIRROR_CAMERA_P1    0x8718C0
#define MIRROR_TEX_SIZE_W   0x7FEE80
#define MIRROR_TEX_SIZE_H   0x7FEE84
#define MIRROR_TEX_FORMAT   0x7FEE78
#define MIRROR_GAME_TEXTURE 0x8708A4
#define MIRROR_GAME_SURFACE 0x8708A8
#define AT_MIRROR_RT_BEGIN  0x5CAE59     // call 0x5BA3C0(RT 0x86E7BC, 1)
#define AT_MIRROR_BLOCK_END 0x5CAFEC     // call 0x5C2430, last of the view 3 block
#define AT_MIRROR_BLOCK_TOP 0x5CAE52
#define FN_MIRROR_BLOCK_END 0x5C2430
static void* g_mirrorTex[MAX_LOCAL_PLAYERS];
static void* g_mirrorSurf[MAX_LOCAL_PLAYERS];
static int g_mirrorOrder[MAX_LOCAL_PLAYERS];   // players whose mirror is drawn this frame
static int g_mirrorCount = 0;
static int g_mirrorTurn = 0;

static void ReleaseMirrorTextures() {
    for (int k = 0; k < MAX_LOCAL_PLAYERS; ++k) { ComRelease(g_mirrorSurf[k]); ComRelease(g_mirrorTex[k]); }
}

static bool EnsureMirrorTexture(int k) {
    if (g_mirrorSurf[k]) return true;
    void* dev = at<void*>(D3D_DEVICE);
    if (!dev) return false;
    auto create = reinterpret_cast<HRESULT(__stdcall*)(void*, UINT, UINT, UINT, DWORD, DWORD, DWORD, void**, HANDLE*)>(
        (*reinterpret_cast<void***>(dev))[23]);                      // CreateTexture
    if (FAILED(create(dev, at<UINT>(MIRROR_TEX_SIZE_W), at<UINT>(MIRROR_TEX_SIZE_H), 1, 1 /* RENDERTARGET */,
                      at<DWORD>(MIRROR_TEX_FORMAT), 0 /* DEFAULT */, &g_mirrorTex[k], nullptr)))
        return false;
    auto level = reinterpret_cast<HRESULT(__stdcall*)(void*, UINT, void**)>(
        (*reinterpret_cast<void***>(g_mirrorTex[k]))[18]);          // GetSurfaceLevel
    if (FAILED(level(g_mirrorTex[k], 0, &g_mirrorSurf[k]))) { ComRelease(g_mirrorTex[k]); return false; }
    Log("mirror texture for player %d created", k + 1);
    return true;
}

// The game's test (0x5C21E0): no mirror while the first mover of the player's view returns true from vtable +0x24.
static bool ViewHidesMirror(View& v) {
    uint8_t* head = reinterpret_cast<uint8_t*>(&v) + 0x44;
    uint8_t* node = *reinterpret_cast<uint8_t**>(head);
    if (!node || node == head) return false;
    uint8_t* mover = node - 4;
    return reinterpret_cast<bool(__thiscall*)(void*)>((*reinterpret_cast<void***>(mover))[9])(mover);
}

static void RestoreMirrorView() {
    GetView(VIEW_MIRROR).camera = reinterpret_cast<uint8_t*>(MIRROR_CAMERA_P1);
    reinterpret_cast<RenderTarget*>(RT_MIRROR)->surface = at<void*>(MIRROR_GAME_SURFACE);
}

// every frame (ApplySplitLayout): who has a mirror; view 3 on while anyone has
static void PrepareMirrors() {
    g_mirrorCount = 0;
    g_mirrorTurn = 0;
    if (at<uint8_t>(MIRROR_OPTION)) {
        int players = 2 + g_extraPlayers < g_screenViews ? 2 + g_extraPlayers : g_screenViews;
        for (int k = 0; k < players; ++k) {
            auto* player = static_cast<uint8_t*>(g_localPlayers.byIndex[k]);
            if (!player || *reinterpret_cast<int*>(player + PLAYER_MIRROR_VIEW) != kMirrorViewId[k]) continue;
            if (!MirrorMoverOf(k) || ViewHidesMirror(GetView(kPlayerViewId[k])) || !EnsureMirrorTexture(k)) continue;
            g_mirrorOrder[g_mirrorCount++] = k;
        }
    }
    RestoreMirrorView();
    GetView(VIEW_MIRROR).active = g_mirrorCount > 0;
    if (g_mirrorCount > 0) reinterpret_cast<RenderTarget*>(RT_MIRROR)->enabled = 1;   // 0x5B9C20 registers it then
}

static void __cdecl MirrorTargetBegin(RenderTarget* rt, int clear) {
    auto begin = reinterpret_cast<void(__cdecl*)(RenderTarget*, int)>(CallPrev(AT_MIRROR_RT_BEGIN, FN_RT_BEGIN));
    if (!SplitRacing() || g_mirrorTurn >= g_mirrorCount) { begin(rt, clear); return; }
    int k = g_mirrorOrder[g_mirrorTurn];
    View& v = GetView(VIEW_MIRROR);
    v.camera = static_cast<uint8_t*>(MirrorCamera(k));
    rt->surface = g_mirrorSurf[k];
    reinterpret_cast<void(__thiscall*)(void*, View*, int, int, int)>(FN_VIEW_UPDATE)(v.platInfo, &v, 0, 0, 0);
    RecullWorldEntry(v);
    begin(rt, clear);
}

// true when the block runs again for the next player
static bool __cdecl MirrorBlockNext() {
    if (!SplitRacing()) return false;
    if (++g_mirrorTurn < g_mirrorCount) return true;
    RestoreMirrorView();
    return false;
}

static uintptr_t __cdecl MirrorBlockEndFn() { return CallPrev(AT_MIRROR_BLOCK_END, FN_MIRROR_BLOCK_END); }

static __declspec(naked) void MirrorBlockEndHook() {
    __asm {
        call MirrorBlockEndFn
        call eax                            // the replaced call
        call MirrorBlockNext
        test al, al
        jz done
        mov esi, VIEWS + VIEW_MIRROR * 0x70
        add esp, 4                          // drop our return address: the stack as at the block's top
        push AT_MIRROR_BLOCK_TOP
        ret
    done:
        ret
    }
}

// On screen. The frame-end FE pass draws the mirror quad when view 3 is active (0x5CC0D7): 4 vertices of 0x10 bytes
// (x, y at +0/+4) in FE units (0..480·aspect x 0..480; x 306.7..547.3, y 15..95 with WidescreenFix on 16:9), texture
// [0x8708A4] set on the pass's effect ([0x86EB48] +0x20, handle [[0x86EB48] +0x1C] +0x13C), drawn by 0x5C5020 (call at
// 0x5CC1C6). `MirrorQuadDraw` draws it once per player with a mirror: moved into the player's cell, scaled by the
// cell's size against the screen (the smaller of width and height), with that player's texture.
#define AT_MIRROR_QUAD_DRAW 0x5CC1C6
#define FN_QUAD_DRAW        0x5C5020    // void __cdecl (quad, int, int)
#define MIRROR_PASS         0x86EB48
static void SetMirrorPassTexture(void* tex) {
    uint8_t* pass = at<uint8_t*>(MIRROR_PASS);
    if (!pass) return;
    void* effect = *reinterpret_cast<void**>(pass + 0x20);
    void* handle = *reinterpret_cast<void**>(*reinterpret_cast<uint8_t**>(pass + 0x1C) + 0x13C);
    reinterpret_cast<HRESULT(__stdcall*)(void*, void*, void*)>((*reinterpret_cast<void***>(effect))[52])(
        effect, handle, tex);                             // ID3DXEffect::SetTexture
}

static void __cdecl MirrorQuadDraw(float* quad, int a, int b) {
    auto draw = reinterpret_cast<void(__cdecl*)(float*, int, int)>(CallPrev(AT_MIRROR_QUAD_DRAW, FN_QUAD_DRAW));
    if (!SplitRacing() || g_mirrorCount == 0) { draw(quad, a, b); return; }
    int w = at<int>(SCREEN_W), h = at<int>(SCREEN_H);
    float halfW = 240.0f * static_cast<float>(w) / static_cast<float>(h);
    float saved[4][2];
    for (int i = 0; i < 4; ++i) { saved[i][0] = quad[i * 4]; saved[i][1] = quad[i * 4 + 1]; }
    for (int i = 0; i < g_mirrorCount; ++i) {
        int k = g_mirrorOrder[i];
        if (k >= g_screenViews || !g_mirrorTex[k]) continue;
        FeRect r = LayoutFeRect(g_screenViews, k);
        float cw = r.right - r.left, ch = r.bottom - r.top;
        float s = cw / (2.0f * halfW) < ch / 480.0f ? cw / (2.0f * halfW) : ch / 480.0f;
        float cx = (r.left + r.right) * 0.5f + halfW, top = r.top + 240.0f;
        for (int v = 0; v < 4; ++v) {
            quad[v * 4] = cx + (saved[v][0] - halfW) * s;
            quad[v * 4 + 1] = top + saved[v][1] * s;
        }
        SetMirrorPassTexture(g_mirrorTex[k]);
        draw(quad, a, b);
    }
    for (int i = 0; i < 4; ++i) { quad[i * 4] = saved[i][0]; quad[i * 4 + 1] = saved[i][1]; }
    SetMirrorPassTexture(at<void*>(MIRROR_GAME_TEXTURE));
}
