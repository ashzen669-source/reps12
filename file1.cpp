// external_esp.cpp — External ESP overlay for Rob Run
// Compile: cl /EHsc /O2 external_esp.cpp /link user32.lib gdi32.lib
//          g++ -O2 -o esp.exe external_esp.cpp -lgdi32 -luser32
#include <windows.h>
#include <cstdint>
#include <vector>
#include <cmath>

static HWND   hGame   = nullptr;
static HANDLE hProc   = nullptr;
static HDC    hDC     = nullptr;
static HFONT  hFont   = nullptr;
static bool   running = true;

struct Vec3  { float x, y, z; };
struct Vec2  { float x, y; };
struct Bone  { Vec3 pos; };

struct Entity {
    int64_t   ptr;
    Vec3      pos;
    Vec3      head;
    bool      alive;
    float     health;
    int       id;
    bool      dead;
};

// ── helpers ───────────────────────────────────────────────────────
bool ReadMem(uintptr_t addr, void* buf, size_t sz) {
    SIZE_T got = 0;
    return ReadProcessMemory(hProc, ( LPCVOID )addr, buf, sz, &got) && got == sz;
}

template <typename T>
bool ReadPtr(uintptr_t addr, T& out) { return ReadMem(addr, &out, sizeof(T)); }

uintptr_t FindPattern(uintptr_t base, size_t size,
                      const char* sig, const char* mask) {
    std::vector<uint8_t> pat;
    for (const char* m = mask; *m; ++m)
        if (*m != '?') pat.push_back((uint8_t)*m);
    uint8_t* scan = new uint8_t[size];
    if (!ReadMem(base, scan, size)) { delete[] scan; return 0; }
    for (size_t i = 0; i + pat.size() <= size; ++i) {
        bool ok = true;
        for (size_t j = 0; j < pat.size(); ++j) {
            char sm = sig[j];
            if (sm != '?' && scan[i + j] != (uint8_t)sm) { ok = false; break; }
        }
        if (ok) { delete[] scan; return base + i; }
    }
    delete[] scan;
    return 0;
}

// ── world-to-screen (perspective) ─────────────────────────────────
Vec2 W2S(Vec3 world, Vec2 origin, float fov, int sw, int sh) {
    float scale = (float)sh / (2.f * tanf(fov * 0.5f));
    float dz = world.z;
    if (dz < 1.f) dz = 1.f;
    return { (float)(sw / 2 + (world.x - origin.x) * scale / dz),
             (float)(sh / 2 - (world.y - origin.y) * scale / dz) };
}

// ── read entities ─────────────────────────────────────────────────
std::vector<Entity> GetEntities(uintptr_t entityList, int maxEnt) {
    std::vector<Entity> out;
    for (int i = 0; i < maxEnt; ++i) {
        uintptr_t ePtr = 0;
        if (!ReadPtr(entityList + i * 0x18, ePtr) || !ePtr) continue;

        Vec3 pos = {}, head = {};
        int   id = 0;
        float hp = 100.f;
        bool  dead = true;

        ReadPtr(ePtr + 0x90, pos);          // pawn → actor location
        ReadPtr(ePtr + 0x90 + 0x120, head); // head bone approx
        ReadPtr(ePtr + 0x28, id);           // entity id
        ReadPtr(ePtr + 0x250, hp);          // health
        ReadPtr(ePtr + 0x240, dead);        // is dead

        Entity e{};
        e.ptr = ePtr; e.pos = pos; e.head = head;
        e.health = hp; e.id = id; e.dead = dead;
        e.alive = !dead && hp > 0.f;
        if (id > 0) out.push_back(e);
    }
    return out;
}

// ── drawing ───────────────────────────────────────────────────────
void DrawBox(HDC dc, RECT r, COLORREF col) {
    HGDIOBJ old = SelectObject(dc, CreatePen(PS_SOLID, 2, col));
    HGDIOBJ oldB = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Polyline(dc, reinterpret_cast<POINT*>(&r.left), 0, nullptr);
    // use Rectangle for simplicity
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, old);
    SelectObject(dc, oldB);
    DeleteObject(old);
}

void DrawText(HDC dc, const char* txt, int x, int y, COLORREF col) {
    SetTextColor(dc, col);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, hFont);
    TextOutA(dc, x, y, txt, (int)strlen(txt));
}

void Render(HDC winDC) {
    RECT wr; GetClientRect(winDC, &wr);
    int sw = wr.right, sh = wr.bottom;

    // memory HDC for transparency
    HDC mDC = CreateCompatibleDC(winDC);
    HBITMAP bmp = CreateCompatibleBitmap(winDC, sw, sh);
    HGDIOBJ oldBmp = SelectObject(mDC, bmp);
    SelectObject(mDC, hFont);

    if (!hProc) {
        DrawText(mDC, "waiting for process...", sw/2 - 80, sh/2, RGB(255,80,80));
        BitBlt(winDC, 0, 0, sw, sh, mDC, 0, 0, SRCCOPY);
        goto cleanup;
    }

    // read local pawn (simplified — hardcode base scan)
    uintptr_t entList = FindPattern(0x140000000, 0x400000,
        "\x48\x8B\x05", "???");  // sig scan for entity list pointer
    if (!entList) {
        DrawText(mDC, "pattern not found", sw/2 - 60, sh/2, RGB(255,200,0));
        goto cleanup;
    }

    auto ents = GetEntities(entList + 0x10, 64);
    Vec2 origin = {0,0};  // local player pos would go here
    float fov = 1.22f;    // ~70° FOV

    for (auto& e : ents) {
        if (!e.alive) continue;
        Vec2 screen = W2S(e.pos, origin, fov, sw, sh);
        Vec2 headSc = W2S(e.head, origin, fov, sw, sh);
        float boxH = screen.y - headSc.y;
        if (boxH < 10.f || boxH > sh * 3.f) continue;
        float boxW = boxH * 0.4f;

        RECT box = {
            (LONG)(screen.x - boxW / 2), (LONG)headSc.y,
            (LONG)(screen.x + boxW / 2), (LONG)screen.y
        };
        COLORREF col = e.health > 60 ? RGB(0,255,0)
                      : e.health > 25 ? RGB(255,255,0)
                                      : RGB(255,50,50);
        DrawBox(mDC, box, col);

        char hpStr[32];
        sprintf_s(hpStr, "%d", (int)e.health);
        DrawText(mDC, hpStr, box.right + 4, box.top, col);
    }

cleanup:
    BitBlt(winDC, 0, 0, sw, sh, mDC, 0, 0, SRCCOPY);
    SelectObject(mDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mDC);
}

// ── overlay window ────────────────────────────────────────────────
LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        Render(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_END)   { running = false; DestroyWindow(hwnd); }
        if (wp == VK_INSERT) InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    // find game window
    hGame = FindWindowA(nullptr, "Rob Run");
    if (!hGame) hGame = FindWindowA(nullptr, "RobRun");
    if (hGame) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hGame, &pid);
        hProc = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
                            FALSE, pid);
    }

    // register layered overlay
    WNDCLASSEX wc = { sizeof(wc) };
    wc.lpfnWndProc   = OverlayProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = "EspOverlay";
    wc.hbrBackground = nullptr;
    RegisterClassEx(&wc);

    hFont = CreateFont(14, 0, 0, 0, FW_BOLD, 0,0,0,
        DEFAULT_CHARSET, 0,0, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
        DEFAULT_PITCH | "Arial");

    // get game rect to size overlay
    RECT gr = {};
    if (hGame) GetWindowRect(hGame, &gr);
    else { gr = {0, 0, 1280, 720}; }

    HWND hOvl = CreateWindowEx(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW,
        "EspOverlay", "", WS_POPUP,
        gr.left, gr.top, gr.right - gr.left, gr.bottom - gr.top,
        nullptr, nullptr, hInst, nullptr);

    SetLayeredWindowAttributes(hOvl, 0, 180, LWA_ALPHA);
    ShowWindow(hOvl, SW_SHOWNOACTIVATE);

    MSG msg;
    while (running && GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
        // repaint ~30 fps
        Sleep(16);
        InvalidateRect(hOvl, nullptr, FALSE);
    }

    UnregisterClass("EspOverlay", hInst);
    DeleteObject(hFont);
    if (hProc) CloseHandle(hProc);
    return 0;
}