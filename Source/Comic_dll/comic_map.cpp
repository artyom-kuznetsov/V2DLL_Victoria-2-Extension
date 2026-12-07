// comic_map.cpp - live political map over the congress map icon.
//
// The static TGA is only the parchment/sea/background. This file loads a
// 250x230 uint16 province-ID raster, reads live province owners and their
// country tags every 500 ms, and paints an A8R8G8B8 texture over the map icon
// after the native ordered GUI draw. It uses the same ordered-entity hook
// shape as the TGCX renderer (RVA 0x599F22, resume 0x599F29).
#include "comic_map.h"

#include <windows.h>
#include <d3d9.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "V2ModAPI.h"
#include "comic_log.h"

extern bool ComicIsGermanCountry(void* country);

namespace {

const V2ModAPI* g_api = nullptr;
constexpr int MAP_W = 250;
constexpr int MAP_H = 230;
constexpr int MAP_PIXELS = MAP_W * MAP_H;

uint16_t g_ids[MAP_PIXELS] = {};
uint32_t g_pixels[MAP_PIXELS] = {};
bool g_idsLoaded = false;
void* g_mapIcon = nullptr;
void* g_mapEntity = nullptr;

IDirect3DTexture9* g_texture = nullptr;
IDirect3DDevice9* g_textureDevice = nullptr;
uint32_t g_lastUpdate = 0;
uint32_t g_mapResume = 0;
bool g_hookInstalled = false;
bool g_faultLogged = false;
uint32_t g_drawCount = 0;

unsigned char* Base() {
    return g_api ? reinterpret_cast<unsigned char*>(static_cast<uintptr_t>(g_api->gameBase))
                 : nullptr;
}

bool IsExecutableAddress(uintptr_t value) {
    if (!value)
        return false;
    MEMORY_BASIC_INFORMATION info;
    if (VirtualQuery(reinterpret_cast<void*>(value), &info, sizeof(info)) != sizeof(info))
        return false;
    if (info.State != MEM_COMMIT)
        return false;
    const DWORD protect = info.Protect & 0xFF;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
           protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
}

void MapLog(const char* format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(text, sizeof(text), _TRUNCATE, format, args);
    va_end(args);
    ComicWriteLog("map: %s", text);
}

uint32_t Tag(char a, char b, char c) {
    return static_cast<uint32_t>(static_cast<unsigned char>(a)) |
           (static_cast<uint32_t>(static_cast<unsigned char>(b)) << 8) |
           (static_cast<uint32_t>(static_cast<unsigned char>(c)) << 16);
}

uint32_t Rgb(unsigned r, unsigned g, unsigned b) {
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

uint32_t ColorForTag(uint32_t tag) {
    const uint32_t t = tag & 0xFFFFFFu;
    if (t == Tag('A', 'U', 'S')) return Rgb(228, 196, 92);
    if (t == Tag('P', 'R', 'U')) return Rgb(74, 104, 160);
    if (t == Tag('B', 'A', 'V')) return Rgb(128, 172, 198);
    if (t == Tag('S', 'A', 'X')) return Rgb(112, 158, 108);
    if (t == Tag('H', 'A', 'N')) return Rgb(214, 182, 96);
    if (t == Tag('W', 'U', 'R')) return Rgb(176, 92, 88);
    if (t == Tag('B', 'A', 'D')) return Rgb(206, 168, 88);
    if (t == Tag('H', 'E', 'S')) return Rgb(148, 120, 168);
    if (t == Tag('M', 'E', 'I')) return Rgb(168, 128, 100);
    if (t == Tag('O', 'L', 'D')) return Rgb(120, 144, 168);
    if (t == Tag('B', 'R', 'A')) return Rgb(150, 110, 90);
    if (t == Tag('L', 'U', 'X')) return Rgb(140, 160, 120);
    if (t == Tag('H', 'O', 'L')) return Rgb(110, 140, 170);
    if (t == Tag('C', 'O', 'B')) return Rgb(170, 140, 120);
    if (t == Tag('N', 'A', 'S')) return Rgb(130, 150, 120);
    if (t == Tag('W', 'E', 'I')) return Rgb(150, 130, 160);
    if (t == Tag('A', 'N', 'H')) return Rgb(160, 150, 110);
    if (t == Tag('L', 'I', 'P')) return Rgb(180, 140, 130);
    if (t == Tag('M', 'E', 'C')) return Rgb(120, 130, 150);
    if (t == Tag('F', 'R', 'M')) return Rgb(140, 120, 140);
    if (t == Tag('H', 'A', 'M')) return Rgb(120, 150, 160);
    if (t == Tag('B', 'R', 'E')) return Rgb(150, 130, 100);
    if (t == Tag('L', 'U', 'B')) return Rgb(170, 120, 110);
    if (t == Tag('D', 'Z', 'G')) return Rgb(130, 140, 110);
    if (t == Tag('H', 'E', 'K')) return Rgb(150, 140, 130);
    // Stable fallback for a German tag not in the main palette.
    static const uint32_t fallback[] = {
        Rgb(196, 160, 120), Rgb(150, 176, 160), Rgb(176, 148, 176),
        Rgb(204, 176, 140), Rgb(140, 164, 196), Rgb(184, 140, 144),
        Rgb(160, 184, 140), Rgb(180, 160, 180),
    };
    const uint32_t hash = (t * 2654435761u) >> 24;
    return fallback[hash % (sizeof(fallback) / sizeof(fallback[0]))];
}

const uint32_t NEUTRAL = Rgb(232, 224, 202);
const uint32_t BORDER = Rgb(68, 46, 34);
const uint32_t SEA_COLOR = Rgb(206, 221, 232);
const uint32_t PARCHMENT_COLOR = Rgb(238, 228, 204);
int g_contentX = 0, g_contentY = 0, g_contentW = MAP_W, g_contentH = MAP_H;

bool ReadProvinceOwner(int id, int* ownerIndex) {
    if (!g_api || id <= 0)
        return false;
    __try {
        unsigned char* table = *reinterpret_cast<unsigned char**>(Base() + 0xE5870C);
        if (!table)
            return false;
        uint32_t begin = 0, end = 0;
        memcpy(&begin, table + 0x2238, sizeof(begin));
        memcpy(&end, table + 0x223C, sizeof(end));
        if (!begin || !end || end < begin)
            return false;
        const uint32_t count = (end - begin) / sizeof(void*);
        if (static_cast<uint32_t>(id) >= count)
            return false;
        unsigned char* province = nullptr;
        memcpy(&province, reinterpret_cast<void*>(begin + static_cast<uint32_t>(id) * 4),
               sizeof(province));
        if (!province)
            return false;
        int owner = -1, controller = -1;
        memcpy(&owner, province + 0x12C, sizeof(owner));
        memcpy(&controller, province + 0x134, sizeof(controller));
        // The panel follows control: an occupied province shows the occupier;
        // if the controller slot is invalid, fall back to the owner.
        *ownerIndex = controller >= 0 ? controller : owner;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadCountry(int ownerIndex, uint32_t* tag, bool* german) {
    if (!g_api || ownerIndex < 0)
        return false;
    __try {
        unsigned char* manager = *reinterpret_cast<unsigned char**>(Base() + 0xE587E4);
        if (!manager)
            return false;
        void** begin = *reinterpret_cast<void***>(manager + 4);
        void** end = *reinterpret_cast<void***>(manager + 8);
        if (!begin || !end || ownerIndex >= (end - begin))
            return false;
        unsigned char* country = static_cast<unsigned char*>(begin[ownerIndex]);
        if (!country)
            return false;
        uint32_t value = 0;
        memcpy(&value, country + 0x1C, sizeof(value));
        *tag = value & 0xFFFFFFu;
        *german = ComicIsGermanCountry(country);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void BuildPixels() {
    static const int dx[4] = {1, -1, 0, 0};
    static const int dy[4] = {0, 0, 1, -1};
    for (int y = 0; y < MAP_H; ++y) {
        for (int x = 0; x < MAP_W; ++x) {
            const int index = y * MAP_W + x;
            const uint16_t id = g_ids[index];
            if (!id) {
                const bool inside = x >= g_contentX && x < g_contentX + g_contentW &&
                                    y >= g_contentY && y < g_contentY + g_contentH;
                g_pixels[index] = inside ? SEA_COLOR : PARCHMENT_COLOR;
                continue;
            }
            bool border = false;
            for (int n = 0; n < 4; ++n) {
                const int nx = x + dx[n];
                const int ny = y + dy[n];
                if (nx < 0 || nx >= MAP_W || ny < 0 || ny >= MAP_H)
                    continue;
                if (g_ids[ny * MAP_W + nx] != id) {
                    border = true;
                    break;
                }
            }
            if (border) {
                g_pixels[index] = BORDER;
                continue;
            }
            int owner = -1;
            uint32_t tag = 0;
            bool german = false;
            if (ReadProvinceOwner(id, &owner) && ReadCountry(owner, &tag, &german) && german)
                g_pixels[index] = ColorForTag(tag);
            else
                g_pixels[index] = NEUTRAL;
        }
    }
}

bool EnsureTexture(IDirect3DDevice9* device) {
    if (!device)
        return false;
    if (g_texture && g_textureDevice == device)
        return true;
    if (g_texture) {
        g_texture->Release();
        g_texture = nullptr;
    }
    g_textureDevice = device;
    const HRESULT result = device->CreateTexture(MAP_W, MAP_H, 1, 0, D3DFMT_A8R8G8B8,
                                                 D3DPOOL_MANAGED, &g_texture, nullptr);
    if (FAILED(result)) {
        g_texture = nullptr;
        MapLog("CreateTexture failed HRESULT=%08X", static_cast<unsigned>(result));
        return false;
    }
    return true;
}

bool UploadTexture() {
    if (!g_texture)
        return false;
    D3DLOCKED_RECT locked = {};
    if (FAILED(g_texture->LockRect(0, &locked, nullptr, 0)))
        return false;
    for (int y = 0; y < MAP_H; ++y)
        memcpy(static_cast<char*>(locked.pBits) + y * locked.Pitch,
               &g_pixels[y * MAP_W], MAP_W * sizeof(uint32_t));
    g_texture->UnlockRect(0);
    return true;
}

bool RootScreen(uintptr_t inner, uintptr_t scene, float* outX, float* outY) {
    float sx = 0.0f, sy = 0.0f;
    for (int level = 0; level < 8; ++level) {
        if (!inner)
            return false;
        __try {
            sx += *reinterpret_cast<float*>(inner + 0x84);
            sy -= *reinterpret_cast<float*>(inner + 0x88);
            const uintptr_t owner = *reinterpret_cast<uintptr_t*>(inner + 0xE4);
            if (owner == scene) {
                *outX = sx;
                *outY = sy;
                return true;
            }
            if (!owner)
                return false;
            inner = owner;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }
    return false;
}

struct MapVertex {
    float x, y, z, rhw;
    DWORD color;
    float u, v;
};
constexpr DWORD MAP_FVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

HRESULT DrawMap(IDirect3DDevice9* device, float x, float y, float width, float height) {
    if (!device || !g_texture)
        return S_FALSE;
    IDirect3DStateBlock9* state = nullptr;
    HRESULT result = device->CreateStateBlock(D3DSBT_ALL, &state);
    if (FAILED(result) || !state)
        return result;
    result = state->Capture();
    if (FAILED(result)) {
        state->Release();
        return result;
    }
    D3DVIEWPORT9 viewport = {};
    viewport.Width = static_cast<DWORD>(GetSystemMetrics(SM_CXSCREEN));
    viewport.Height = static_cast<DWORD>(GetSystemMetrics(SM_CYSCREEN));
    viewport.MaxZ = 1.0f;
    RECT clip = {static_cast<LONG>(x), static_cast<LONG>(y),
                 static_cast<LONG>(x + width), static_cast<LONG>(y + height)};
    D3DCOLOR white = 0xFFFFFFFF;
    MapVertex vertices[4] = {
        {x - 0.5f, y - 0.5f, 0.0f, 1.0f, white, 0.0f, 0.0f},
        {x + width - 0.5f, y - 0.5f, 0.0f, 1.0f, white, 1.0f, 0.0f},
        {x - 0.5f, y + height - 0.5f, 0.0f, 1.0f, white, 0.0f, 1.0f},
        {x + width - 0.5f, y + height - 0.5f, 0.0f, 1.0f, white, 1.0f, 1.0f},
    };
#define MAP_SET(call) if (SUCCEEDED(result)) result = (call)
    MAP_SET(device->SetViewport(&viewport));
    MAP_SET(device->SetVertexShader(nullptr));
    MAP_SET(device->SetPixelShader(nullptr));
    MAP_SET(device->SetFVF(MAP_FVF));
    MAP_SET(device->SetTexture(0, g_texture));
    MAP_SET(device->SetRenderState(D3DRS_ZENABLE, FALSE));
    MAP_SET(device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE));
    MAP_SET(device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE));
    MAP_SET(device->SetRenderState(D3DRS_LIGHTING, FALSE));
    MAP_SET(device->SetRenderState(D3DRS_FOGENABLE, FALSE));
    MAP_SET(device->SetRenderState(D3DRS_STENCILENABLE, FALSE));
    MAP_SET(device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE));
    MAP_SET(device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE));
    MAP_SET(device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA));
    MAP_SET(device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA));
    MAP_SET(device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE));
    MAP_SET(device->SetScissorRect(&clip));
    MAP_SET(device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT));
    MAP_SET(device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT));
    MAP_SET(device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE));
    MAP_SET(device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE));
    MAP_SET(device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
    MAP_SET(device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE));
    MAP_SET(device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE));
    MAP_SET(device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE));
    MAP_SET(device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE));
    MAP_SET(device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE));
    MAP_SET(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(MapVertex)));
#undef MAP_SET
    HRESULT restore = state->Apply();
    state->Release();
    if (FAILED(restore))
        return restore;
    return result;
}

void __cdecl ComicMapAfterEntity(uintptr_t renderer, uintptr_t entity) {
    if (!g_mapEntity || entity != reinterpret_cast<uintptr_t>(g_mapEntity))
        return;
    __try {
        if (!renderer)
            return;
        static bool identityLogged = false, deviceLogged = false;
        const uintptr_t rendererVtable = *reinterpret_cast<uintptr_t*>(renderer);
        if (rendererVtable != reinterpret_cast<uintptr_t>(Base() + 0xA38324) &&
            rendererVtable != reinterpret_cast<uintptr_t>(Base() + 0xA19B8C)) {
            if (!identityLogged) {
                identityLogged = true;
                MapLog("entity matched but renderer identity is %08X",
                       static_cast<unsigned>(rendererVtable));
            }
            return;
        }
        if (!*reinterpret_cast<unsigned char*>(renderer + 0x6BCA0)) {
            if (!identityLogged) {
                identityLogged = true;
                MapLog("entity matched but GUI is not ready");
            }
            return;
        }
        IDirect3DDevice9* device =
            *reinterpret_cast<IDirect3DDevice9**>(renderer + 0x64);
        if (!device) {
            if (!deviceLogged) {
                deviceLogged = true;
                MapLog("entity matched but no D3D device");
            }
            return;
        }
        float x = 0.0f, y = 0.0f;
        const uintptr_t inner = reinterpret_cast<uintptr_t>(g_mapEntity);
        if (!RootScreen(inner, renderer + 0x6B9E0, &x, &y)) {
            static bool rootLogged = false;
            if (!rootLogged) {
                rootLogged = true;
                MapLog("entity matched but root-screen chain failed (entity=%08X)",
                       static_cast<unsigned>(inner));
            }
            return;
        }
        const uint32_t now = GetTickCount();
        if (!g_texture || g_textureDevice != device || now - g_lastUpdate >= 500) {
            if (!EnsureTexture(device))
                return;
            BuildPixels();
            UploadTexture();
            g_lastUpdate = now;
        }
        const HRESULT result = DrawMap(device, x, y, static_cast<float>(MAP_W),
                                       static_cast<float>(MAP_H));
        if (SUCCEEDED(result) && g_drawCount == 0) {
            g_drawCount = 1;
            MapLog("first ordered draw rect=%.0f,%.0f", x, y);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (!g_faultLogged) {
            g_faultLogged = true;
            MapLog("ordered draw fault; live map paused");
        }
    }
}

__declspec(naked) void ComicMapEntityThunk() {
    __asm {
        pushfd
        pushad
        mov ebx, esp
        sub esp, 528
        and esp, -16
        fxsave [esp]
        cld
        push esi
        push dword ptr [ebx + 16]
        call ComicMapAfterEntity
        add esp, 8
        fxrstor [esp]
        mov esp, ebx
        popad
        popfd
        cmp byte ptr [esi + 0xF0], 0
        jmp dword ptr [g_mapResume]
    }
}

bool InstallMapHook() {
    if (g_hookInstalled)
        return true;
    unsigned char* site = Base() + 0x599F22;
    static const unsigned char expected[7] = {0x80, 0xBE, 0xF0, 0x00, 0x00, 0x00, 0x00};
    if (memcmp(site, expected, sizeof(expected)) != 0) {
        MapLog("ordered draw signature mismatch at 599F22; live map disabled");
        return false;
    }
    if (!IsExecutableAddress(reinterpret_cast<uintptr_t>(&ComicMapEntityThunk))) {
        MapLog("map thunk is not executable; live map disabled");
        return false;
    }
    g_mapResume = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Base() + 0x599F29));
    unsigned char patch[7] = {0xE9, 0, 0, 0, 0, 0x90, 0x90};
    const intptr_t delta = reinterpret_cast<unsigned char*>(&ComicMapEntityThunk) -
                           (site + 5);
    if (delta < -2147483647 - 1 || delta > 2147483647) {
        MapLog("map hook out of range");
        return false;
    }
    const int32_t relative = static_cast<int32_t>(delta);
    memcpy(patch + 1, &relative, sizeof(relative));
    DWORD protection = 0;
    if (!VirtualProtect(site, sizeof(patch), PAGE_EXECUTE_READWRITE, &protection)) {
        MapLog("map hook VirtualProtect failed");
        return false;
    }
    memcpy(site, patch, sizeof(patch));
    VirtualProtect(site, sizeof(patch), protection, &protection);
    FlushInstructionCache(GetCurrentProcess(), site, sizeof(patch));
    g_hookInstalled = true;
    MapLog("ordered draw hook installed at 599F22");
    return true;
}

bool LoadIds(const char* ownDir) {
    if (g_idsLoaded)
        return true;
    char path[MAX_PATH] = {};
    if (ownDir && ownDir[0])
        _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\comic_map_ids.bin", ownDir);
    else
        strncpy_s(path, sizeof(path), "comic_map_ids.bin", _TRUNCATE);
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        MapLog("comic_map_ids.bin not found at %s", path);
        return false;
    }
    unsigned char header[16] = {};
    DWORD read = 0;
    const DWORD expected = MAP_PIXELS * sizeof(uint16_t);
    bool ok = ReadFile(file, header, sizeof(header), &read, nullptr) &&
              read == sizeof(header) && memcmp(header, "CMID", 4) == 0;
    uint16_t width = 0, height = 0, cx = 0, cy = 0, cw = 0, ch = 0;
    if (ok) {
        memcpy(&width, header + 4, sizeof(width));
        memcpy(&height, header + 6, sizeof(height));
        memcpy(&cx, header + 8, sizeof(cx));
        memcpy(&cy, header + 10, sizeof(cy));
        memcpy(&cw, header + 12, sizeof(cw));
        memcpy(&ch, header + 14, sizeof(ch));
        ok = width == MAP_W && height == MAP_H && cw > 0 && ch > 0 &&
             static_cast<int>(cx) + cw <= MAP_W && static_cast<int>(cy) + ch <= MAP_H;
    }
    if (ok) {
        ok = ReadFile(file, g_ids, expected, &read, nullptr) && read == expected;
        if (!ok)
            MapLog("comic_map_ids.bin has the wrong pixel payload");
    }
    CloseHandle(file);
    if (!ok) {
        MapLog("comic_map_ids.bin invalid or missing header at %s", path);
        return false;
    }
    g_contentX = cx;
    g_contentY = cy;
    g_contentW = cw;
    g_contentH = ch;
    g_idsLoaded = true;
    MapLog("province ids loaded from %s (content %d,%d %dx%d)", path, g_contentX,
           g_contentY, g_contentW, g_contentH);
    return true;
}

} // namespace

bool ComicMapInstall(const V2ModAPI* api, const char* ownDir) {
    g_api = api;
    if (!g_api)
        return false;
    if (!LoadIds(ownDir))
        return false;
    return InstallMapHook();
}

void ComicMapSetIcon(void* icon) {
    g_mapIcon = icon;
    g_mapEntity = nullptr;
    if (icon) {
        __try {
            g_mapEntity = *reinterpret_cast<void**>(static_cast<char*>(icon) + 0x94);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_mapEntity = nullptr;
        }
    }
    g_lastUpdate = 0;
    g_drawCount = 0;
    MapLog("map icon=%08X entity=%08X",
           static_cast<unsigned>(reinterpret_cast<uintptr_t>(icon)),
           static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_mapEntity)));
}
