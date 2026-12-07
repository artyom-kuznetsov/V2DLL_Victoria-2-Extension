// comic_ui.cpp - native topbar/window glue for Comic_dll.
//
// The mod-side .gui fragment inserts a small `comic_tab` window with the
// round `comic_open` button and the `comic_congress` window. This file:
//   - hooks the native topbar build (chaining any previous hook) and keeps
//     the topbar window pointer;
//   - finds the tab, the button, the congress window and its close button;
//   - subscribes click handlers using the proven CButtonObserverGlue shape;
//   - hooks the in-game frame pump and opens/closes the congress with
//     Ctrl+Alt+G.
//
// All engine addresses are RVAs from the CreatineCore target (3.x). Every
// vtable dispatch is guarded by the expected function RVA before the call.
#include <windows.h>
#include <float.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <xmmintrin.h>

#include "V2ModAPI.h"
#include "comic_log.h"
#include "comic_map.h"
#include "comic_ui.h"

namespace {

const V2ModAPI* g_api = nullptr;

constexpr uint32_t RVA_TOPBAR_BUILD = 0x3129A0;
constexpr uint32_t RVA_TOPBAR_BUILD_CALL = 0x30D090;
constexpr uint32_t RVA_TOPBAR_BUILD_VSLOT = 0xA113D0;
constexpr uint32_t RVA_FRAME_PUMP = 0x5DF2B0;
constexpr uint32_t RVA_FRAME_PUMP_CALL = 0x285727;

constexpr uint32_t RVA_FIND_WINDOW = 0x5E4A20; // window vtable slot 0x6C
constexpr uint32_t RVA_FIND_BUTTON = 0x5E4C80; // window vtable slot 0x34
constexpr uint32_t RVA_FIND_TEXT = 0x5E4D00;   // window vtable slot 0x3C
constexpr uint32_t RVA_FIND_ICON = 0x5E4D40;   // window vtable slot 0x44
constexpr uint32_t RVA_SHOW = 0x5E4450;        // window vtable slot 8
constexpr uint32_t RVA_HIDE = 0x5E4030;        // window vtable slot 9
constexpr uint32_t RVA_SET_POSITION = 0x5E3BA0; // window vtable slot 6
constexpr uint32_t RVA_PROMOTE = 0x5E2FC0;     // window vtable slot 11

constexpr uint32_t RVA_GLUE_VTABLE = 0xA0E48C;
constexpr uint32_t RVA_STRING_ASSIGN = 0x9350;
constexpr uint32_t RVA_STRING_ASSIGN_POS = 0x8ED0;
constexpr uint32_t RVA_TEXT_SET = 0x65ECC0;
constexpr uint32_t RVA_GAME_OPERATOR_DELETE = 0x6AE91B;
constexpr uint32_t RVA_CULTURE_MAP = 0xE587E8;
constexpr uint32_t RVA_NAME_MAP_LOOKUP = 0xA2F70;
constexpr uint32_t RVA_WORLD_PTR = 0xE588E8;
constexpr uint32_t RVA_COUNTRIES_VECTOR = 0xE587E4;

constexpr int OFF_TOPBAR_WINDOW = 0x20;
constexpr int OFF_TOPBAR_GLUE = 0x218;
constexpr int OFF_WINDOW_VISIBLE = 0x67;
constexpr int OFF_TEXTBOX_STRING = 0xDC;
constexpr int OFF_TEXTBOX_INNER = 0xA0;
constexpr int OFF_OBSERVABLE = 0x54;
constexpr int OFF_WORLD_PLAYER_INDEX = 0xB60;
constexpr int OFF_COUNTRY_PRIMARY_CULTURE = 0xE64;
constexpr int VT_ADD_OBSERVER = 0x04;
constexpr int GLUE_SIZE = 44;
constexpr int OFF_GLUE_HANDLER = 0x08;
constexpr int MAX_GERMAN_CULTURES = 32;

const unsigned char kGlueClickStub[13] = {
    0x8B, 0x41, 0x08, 0x85, 0xC0, 0x74, 0x05,
    0x8B, 0x49, 0x04, 0xFF, 0xE0, 0xC3,
};

// Engine std::string layout (short-string optimised), 24 bytes.
struct EngineString {
    union {
        char buffer[16];
        char* pointer;
    } value;
    uint32_t size;
    uint32_t capacity;
};

struct Glue {
    unsigned char bytes[GLUE_SIZE];
};

void* g_topbar = nullptr;
void* g_topbarWindow = nullptr;
void* g_tab = nullptr;
void* g_openButton = nullptr;
void* g_directButton = nullptr;
void* g_congressWindow = nullptr;
void* g_closeButton = nullptr;
bool g_tabHosted = false;
bool g_congressHosted = false;
bool g_openBound = false;
bool g_closeBound = false;
bool g_directBound = false;
bool g_hotkeyDown = false;
bool g_mouseDown = false;
int g_buttonX = 8;
int g_buttonY = 140;
bool g_frameLogged = false;
bool g_congressOpen = false;
bool g_visibilityKnown = false;
bool g_lastGerman = true;
void* g_germanCultures[MAX_GERMAN_CULTURES] = {};
int g_germanCultureCount = 0;
char g_germanCultureNames[MAX_GERMAN_CULTURES][32] = {};
int g_germanCultureNameCount = 0;
int g_cultureAttempts = 0;
Glue g_openGlue = {};
Glue g_closeGlue = {};
Glue g_directGlue = {};

typedef int(__fastcall* tTopbarBuild)(void* self, void* edx);
typedef void(__cdecl* tFramePump)(void);

tTopbarBuild g_prevTopbarCall = nullptr;
tTopbarBuild g_prevTopbarSlot = nullptr;
tFramePump g_prevFramePump = nullptr;

unsigned char* Base() {
    return g_api ? reinterpret_cast<unsigned char*>(static_cast<uintptr_t>(g_api->gameBase))
                 : nullptr;
}

void UILog(const char* format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(text, sizeof(text), _TRUNCATE, format, args);
    va_end(args);
    ComicWriteLog("UI: %s", text);
    if (g_api && g_api->Log)
        g_api->Log("Comic_dll: UI: %s", text);
}

bool IsExecutable(const void* address) {
    if (!address)
        return false;
    MEMORY_BASIC_INFORMATION info;
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info))
        return false;
    if (info.State != MEM_COMMIT)
        return false;
    const DWORD protect = info.Protect & 0xFF;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
           protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
}

void InitEngineString(EngineString* string, const char* text) {
    memset(string, 0, sizeof(*string));
    string->capacity = 15;
    if (!text)
        return;
    typedef void* (__thiscall* tStdAssign)(void*, const char*, unsigned);
    reinterpret_cast<tStdAssign>(Base() + RVA_STRING_ASSIGN)(
        string, text, static_cast<unsigned>(strlen(text)));
}

void FreeEngineString(EngineString* string) {
    if (string->capacity >= 16 && string->value.pointer)
        reinterpret_cast<void(__cdecl*)(void*)>(Base() + RVA_GAME_OPERATOR_DELETE)(
            string->value.pointer);
}

void* LookupCulture(const char* name) {
    if (!name || !name[0])
        return nullptr;
    void* map = nullptr;
    __try {
        map = *reinterpret_cast<void**>(Base() + RVA_CULTURE_MAP);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    if (!map)
        return nullptr;
    EngineString string;
    InitEngineString(&string, name);
    void* result = nullptr;
    void* function = Base() + RVA_NAME_MAP_LOOKUP;
    EngineString* argument = &string;
    __asm {
        push argument
        mov eax, map
        call function
        mov result, eax
    }
    FreeEngineString(&string);
    return result;
}

void* PlayerCountry() {
    __try {
        void* world = *reinterpret_cast<void**>(Base() + RVA_WORLD_PTR);
        void* manager = *reinterpret_cast<void**>(Base() + RVA_COUNTRIES_VECTOR);
        if (!world || !manager)
            return nullptr;
        const int index = *reinterpret_cast<int*>(
            static_cast<char*>(world) + OFF_WORLD_PLAYER_INDEX);
        if (index < 0)
            return nullptr;
        void** begin = *reinterpret_cast<void***>(static_cast<char*>(manager) + 4);
        void** end = *reinterpret_cast<void***>(static_cast<char*>(manager) + 8);
        if (!begin || !end || index >= (end - begin))
            return nullptr;
        return begin[index];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool IsPlayerGerman() {
    if (g_germanCultureNameCount == 0)
        return true; // visibility disabled: no culture configured
    if (g_germanCultureCount == 0)
        return true; // the culture table is not ready yet: keep the button
    void* country = PlayerCountry();
    if (!country)
        return false;
    void* culture = nullptr;
    __try {
        culture = *reinterpret_cast<void**>(
            static_cast<char*>(country) + OFF_COUNTRY_PRIMARY_CULTURE);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    for (int i = 0; i < g_germanCultureCount; ++i)
        if (g_germanCultures[i] == culture)
            return true;
    return false;
}

void ResolveCultures() {
    if (g_germanCultureNameCount == 0 ||
        g_germanCultureCount >= g_germanCultureNameCount)
        return;
    if (g_cultureAttempts >= 10)
        return;
    static DWORD lastAttempt = 0;
    const DWORD now = GetTickCount();
    if (g_cultureAttempts > 0 && now - lastAttempt < 1000)
        return;
    lastAttempt = now;
    ++g_cultureAttempts;
    const int before = g_germanCultureCount;
    for (int i = 0; i < g_germanCultureNameCount; ++i) {
        void* culture = LookupCulture(g_germanCultureNames[i]);
        if (!culture)
            continue;
        bool seen = false;
        for (int j = 0; j < g_germanCultureCount; ++j) {
            if (g_germanCultures[j] == culture) {
                seen = true;
                break;
            }
        }
        if (!seen && g_germanCultureCount < MAX_GERMAN_CULTURES)
            g_germanCultures[g_germanCultureCount++] = culture;
    }
    if (g_germanCultureCount > before)
        UILog("German cultures resolved: %d/%d", g_germanCultureCount,
              g_germanCultureNameCount);
    if (g_cultureAttempts == 10 && g_germanCultureCount < g_germanCultureNameCount)
        UILog("some German cultures never resolved; check comic_german_cultures");
}

void* FindControl(void* host, int byteSlot, uint32_t expectedRva, const char* name) {
    if (!host || !name || !g_api)
        return nullptr;
    void** vtable = nullptr;
    __try {
        vtable = *reinterpret_cast<void***>(host);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    if (!vtable)
        return nullptr;
    const uintptr_t getter = reinterpret_cast<uintptr_t>(vtable[byteSlot / 4]);
    if (getter != reinterpret_cast<uintptr_t>(Base() + expectedRva)) {
        static int mismatches = 0;
        if (mismatches++ < 8)
            UILog("control '%s': getter %08X != expected %08X", name,
                  static_cast<unsigned>(getter),
                  static_cast<unsigned>(reinterpret_cast<uintptr_t>(Base() + expectedRva)));
        return nullptr;
    }
    EngineString string;
    InitEngineString(&string, name);
    typedef void* (__fastcall* tGetControl)(void*, void*, const EngineString*);
    void* result = nullptr;
    __try {
        result = reinterpret_cast<tGetControl>(getter)(host, nullptr, &string);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result = nullptr;
    }
    FreeEngineString(&string);
    return result;
}

bool WindowVisible(void* window) {
    if (!window)
        return false;
    __try {
        return *reinterpret_cast<unsigned char*>(static_cast<char*>(window) +
                                                   OFF_WINDOW_VISIBLE) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ShowWindowNative(void* window, bool show) {
    if (!window)
        return false;
    void** vtable = nullptr;
    __try {
        vtable = *reinterpret_cast<void***>(window);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!vtable)
        return false;
    const int slot = show ? 8 : 9;
    const uintptr_t expected = reinterpret_cast<uintptr_t>(Base() + (show ? RVA_SHOW : RVA_HIDE));
    if (reinterpret_cast<uintptr_t>(vtable[slot]) != expected) {
        UILog("window %s: slot %d is %08X, expected %08X", show ? "show" : "hide", slot,
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(vtable[slot])),
              static_cast<unsigned>(expected));
        return false;
    }
    __try {
        reinterpret_cast<void(__fastcall*)(void*, void*)>(vtable[slot])(window, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ShowControl(void* control, bool show) {
    if (!control)
        return false;
    void** vtable = nullptr;
    __try {
        vtable = *reinterpret_cast<void***>(control);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!vtable)
        return false;
    const int byteSlot = show ? 0x34 : 0x38;
    const uintptr_t function = reinterpret_cast<uintptr_t>(vtable[byteSlot / 4]);
    if (!IsExecutable(reinterpret_cast<void*>(function)))
        return false;
    __try {
        reinterpret_cast<void(__fastcall*)(void*, void*)>(function)(control, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

typedef void* (__fastcall* tGuiOne)(void*, void*, const void*);

void* CreateWindowFromRoot(void* root, const char* name, unsigned* selectedRoot) {
    if (!root)
        return nullptr;
    void* context = nullptr;
    void* renderer = nullptr;
    __try {
        context = *reinterpret_cast<void**>(static_cast<char*>(root) + 0x4C);
        renderer = *reinterpret_cast<void**>(static_cast<char*>(root) + 0x90);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    if (!context || !renderer)
        return nullptr;
    if (*reinterpret_cast<void**>(context) != Base() + 0xA08A44 ||
        *reinterpret_cast<void**>(static_cast<char*>(context) + 0x30) != renderer) {
        return nullptr;
    }
    void* registry = static_cast<char*>(context) + 0x34;
    void** registryVtable = nullptr;
    __try {
        registryVtable = *reinterpret_cast<void***>(registry);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    if (!registryVtable || !IsExecutable(registryVtable[1]))
        return nullptr;
    EngineString string;
    InitEngineString(&string, name);
    __try {
        reinterpret_cast<tGuiOne>(registryVtable[1])(registry, nullptr, &string);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        FreeEngineString(&string);
        return nullptr;
    }
    void** table = nullptr;
    __try {
        table = *reinterpret_cast<void***>(context);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        FreeEngineString(&string);
        return nullptr;
    }
    if (!table || table[11] != Base() + 0x5A38F0) {
        FreeEngineString(&string);
        return nullptr;
    }
    typedef void* (__fastcall* tMake)(void*, void*, const void*, uintptr_t);
    void* window = nullptr;
    __try {
        window = reinterpret_cast<tMake>(table[11])(context, nullptr, &string, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        window = nullptr;
    }
    FreeEngineString(&string);
    if (!window || *reinterpret_cast<void**>(window) != Base() + 0xA3C0D8) {
        UILog("create '%s': root %08X context %08X window %08X rejected", name,
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(root)),
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(context)),
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(window)));
        return nullptr;
    }
    ShowWindowNative(window, false);
    if (selectedRoot)
        *selectedRoot = 0; // caller logs the root pointer separately
    UILog("create '%s': root=%08X context=%08X window=%08X", name,
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(root)),
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(context)),
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(window)));
    return window;
}

void* CreateComicWindow(const char* name) {
    if (!name)
        return nullptr;
    void* roots[4] = {g_topbarWindow, g_topbar, nullptr, nullptr};
    __try {
        void* world = *reinterpret_cast<void**>(Base() + 0xE588E8);
        if (world) {
            roots[2] = *reinterpret_cast<void**>(static_cast<char*>(world) + 0xB24);
            roots[3] = world;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        roots[2] = nullptr;
        roots[3] = nullptr;
    }
    for (int i = 0; i < 4; ++i) {
        void* window = CreateWindowFromRoot(roots[i], name, nullptr);
        if (window)
            return window;
    }
    UILog("create '%s': no CEU3Gui context in the topbar/idler/app candidates", name);
    return nullptr;
}

bool SetWindowPosition(void* window, int x, int y) {
    if (!window)
        return false;
    void** vtable = nullptr;
    __try {
        vtable = *reinterpret_cast<void***>(window);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!vtable)
        return false;
    const uintptr_t expected = reinterpret_cast<uintptr_t>(Base() + RVA_SET_POSITION);
    if (reinterpret_cast<uintptr_t>(vtable[6]) != expected) {
        UILog("position: slot 6 is %08X, expected %08X",
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(vtable[6])),
              static_cast<unsigned>(expected));
        return false;
    }
    const uint32_t packed = static_cast<uint16_t>(x) |
                            (static_cast<uint32_t>(static_cast<uint16_t>(y)) << 16);
    __try {
        reinterpret_cast<void(__fastcall*)(void*, void*, uint32_t)>(vtable[6])(
            window, nullptr, packed);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool PromoteWindow(void* window) {
    if (!window)
        return false;
    void** vtable = nullptr;
    __try {
        vtable = *reinterpret_cast<void***>(window);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!vtable || reinterpret_cast<uintptr_t>(vtable[11]) !=
                       reinterpret_cast<uintptr_t>(Base() + RVA_PROMOTE)) {
        UILog("promote: slot 11 is %08X, expected %08X",
              static_cast<unsigned>(vtable ? reinterpret_cast<uintptr_t>(vtable[11]) : 0),
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(Base() + RVA_PROMOTE)));
        return false;
    }
    __try {
        reinterpret_cast<void(__fastcall*)(void*, void*)>(vtable[11])(window, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void SetTextNative(void* box, EngineString* string) {
    void* inner = *reinterpret_cast<void**>(static_cast<char*>(box) + OFF_TEXTBOX_INNER);
    if (!inner)
        return;
    void* function = Base() + RVA_TEXT_SET;
    const void* argument = string;
    __asm {
        push esi
        push 0
        push argument
        mov esi, inner
        call function
        pop esi
    }
}

bool SetText(void* window, const char* name, const char* text) {
    void* box = FindControl(window, 0x3C, RVA_FIND_TEXT, name);
    if (!box)
        return false;
    EngineString string;
    InitEngineString(&string, text);
    __try {
        typedef void(__fastcall* tAssignPos)(void*, void*, const void*, unsigned, unsigned);
        reinterpret_cast<tAssignPos>(Base() + RVA_STRING_ASSIGN_POS)(
            static_cast<char*>(box) + OFF_TEXTBOX_STRING, nullptr, &string, 0, 0xFFFFFFFFu);
        SetTextNative(box, &string);
        FreeEngineString(&string);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool Subscribe(void* button, Glue* glue, void* handler, const char* name) {
    if (!button || !glue || !handler)
        return false;
    void* observable = static_cast<char*>(button) + OFF_OBSERVABLE;
    void** observableVtable = nullptr;
    __try {
        observableVtable = *reinterpret_cast<void***>(observable);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!observableVtable || !IsExecutable(observableVtable[VT_ADD_OBSERVER / 4]))
        return false;

    void** glueVtable = nullptr;
    void* glueOwner = g_topbar;
    if (g_topbar) {
        unsigned char* source = static_cast<unsigned char*>(g_topbar) + OFF_TOPBAR_GLUE;
        __try {
            void** candidate = *reinterpret_cast<void***>(source);
            if (candidate && IsExecutable(candidate[2]) &&
                memcmp(candidate[2], kGlueClickStub, sizeof(kGlueClickStub)) == 0) {
                glueVtable = candidate;
                glueOwner = *reinterpret_cast<void**>(source + 4);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            glueVtable = nullptr;
        }
    }
    if (!glueVtable) {
        glueVtable = reinterpret_cast<void**>(Base() + RVA_GLUE_VTABLE);
        glueOwner = g_topbar;
    }

    memset(glue->bytes, 0, sizeof(glue->bytes));
    *reinterpret_cast<void**>(glue->bytes + 0x00) = glueVtable;
    *reinterpret_cast<void**>(glue->bytes + 0x04) = glueOwner;
    *reinterpret_cast<void**>(glue->bytes + OFF_GLUE_HANDLER) = handler;
    __try {
        reinterpret_cast<void(__fastcall*)(void*, void*, void*)>(
            observableVtable[VT_ADD_OBSERVER / 4])(observable, nullptr, glue->bytes);
        UILog("%s: observer bound", name);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        UILog("%s: observer registration faulted", name);
        return false;
    }
}

void OnOpenClicked();
void OnCloseClicked();
bool WindowScreenOrigin(void* window, int* outX, int* outY);

__declspec(naked) void OpenThunk() {
    __asm {
        pushad
        call OnOpenClicked
        popad
        ret
    }
}

__declspec(naked) void CloseThunk() {
    __asm {
        pushad
        call OnCloseClicked
        popad
        ret
    }
}

void OpenCongress() {
    if (!g_congressWindow)
        g_congressWindow = CreateComicWindow("comic_congress");
    if (!g_congressWindow) {
        UILog("cannot open: comic_congress was not created");
        return;
    }
    if (g_congressOpen)
        return;
    const bool text = SetText(g_congressWindow, "comic_status", "Hotkey: Ctrl+Alt+G");
    const bool promoted = g_congressHosted ? true : PromoteWindow(g_congressWindow);
    const bool shown = ShowWindowNative(g_congressWindow, true);
    UILog("open: promote=%d show=%d", promoted ? 1 : 0, shown ? 1 : 0);
    UILog("open: text=%d show=%d", text ? 1 : 0, shown ? 1 : 0);
    if (shown) {
        g_congressOpen = true;
        UILog("congress opened");
    } else {
        UILog("congress show failed");
    }
}

void CloseCongress() {
    if (g_congressWindow && ShowWindowNative(g_congressWindow, false)) {
        g_congressOpen = false;
        UILog("congress closed");
    }
}

void OnOpenClicked() {
    UILog("open click received");
    OpenCongress();
}

void OnCloseClicked() {
    UILog("close click received");
    CloseCongress();
}

void ToggleCongress() {
    if (g_congressOpen)
        CloseCongress();
    else
        OpenCongress();
}

void ApplyVisibility() {
    const bool german = IsPlayerGerman();
    const bool changed = !g_visibilityKnown || german != g_lastGerman;
    static DWORD lastApply = 0;
    const DWORD now = GetTickCount();
    // Re-apply periodically: the native UI can re-show a window subtree.
    if (!changed && now - lastApply < 250)
        return;
    lastApply = now;
    g_visibilityKnown = true;
    g_lastGerman = german;
    if (g_tab) {
        if (german) {
            if (!g_tabHosted && !WindowVisible(g_tab))
                PromoteWindow(g_tab);
            ShowWindowNative(g_tab, true);
        } else {
            ShowWindowNative(g_tab, false);
        }
    }
    if (!german) {
        if (g_congressOpen)
            CloseCongress();
    } else if (g_congressWindow && !g_congressOpen) {
        ShowWindowNative(g_congressWindow, false);
    }
    if (changed)
        UILog("button visible=%d", german ? 1 : 0);
}

void SetupTopbar(void* topbar) {
    if (!topbar)
        return;
    g_topbar = topbar;
    g_topbarWindow = nullptr;
    g_tab = nullptr;
    g_tabHosted = false;
    g_openButton = nullptr;
    g_directButton = nullptr;
    g_congressWindow = nullptr;
    g_congressHosted = false;
    g_closeButton = nullptr;
    g_openBound = false;
    g_closeBound = false;
    g_directBound = false;
    g_congressOpen = false;
    g_visibilityKnown = false;

    void* window = nullptr;
    __try {
        window = *reinterpret_cast<void**>(static_cast<char*>(topbar) + OFF_TOPBAR_WINDOW);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        window = nullptr;
    }
    g_topbarWindow = window;
    if (!window) {
        UILog("topbar has no window");
        return;
    }

    // Prefer the topbar fallback block when the installer injected it: it is
    // the proven host and keeps the button visible even if the standalone
    // CEU3Gui factory context cannot be resolved. If absent, create the
    // standalone windows from interface/Comic_dll.gui.
    void* topbarTab = FindControl(window, 0x6C, RVA_FIND_WINDOW, "comic_tab");
    void* topbarCongress = topbarTab
        ? FindControl(window, 0x6C, RVA_FIND_WINDOW, "comic_congress") : nullptr;
    g_tab = topbarTab ? topbarTab : CreateComicWindow("comic_tab");
    g_congressWindow = topbarCongress ? topbarCongress : CreateComicWindow("comic_congress");
    g_tabHosted = topbarTab != nullptr;
    g_congressHosted = topbarCongress != nullptr;
    UILog("interface host: topbar tab=%08X congress=%08X",
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(topbarTab)),
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(topbarCongress)));
    if (!topbarTab && g_tab) {
        const bool placed = SetWindowPosition(g_tab, g_buttonX, g_buttonY);
        UILog("comic_tab placed=%d at %d,%d", placed ? 1 : 0, g_buttonX, g_buttonY);
    }
    if (!topbarCongress && g_congressWindow) {
        const bool placed = SetWindowPosition(g_congressWindow, 340, 100);
        UILog("comic_congress placed=%d at 340,100", placed ? 1 : 0);
    }
    if (g_tab)
        g_openButton = FindControl(g_tab, 0x34, RVA_FIND_BUTTON, "comic_open");
    if (g_congressWindow)
        g_closeButton = FindControl(g_congressWindow, 0x34, RVA_FIND_BUTTON, "comic_close");
    if (g_congressWindow) {
        void* mapIcon = FindControl(g_congressWindow, 0x44, RVA_FIND_ICON, "comic_map");
        ComicMapSetIcon(mapIcon);
    }

    UILog("topbar=%08X window=%08X tab=%08X open=%08X congress=%08X close=%08X",
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(topbar)),
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(window)),
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_tab)),
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_openButton)),
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_congressWindow)),
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_closeButton)));

    if (!g_congressWindow)
        UILog("comic_congress not created: is interface/Comic_dll.gui installed and loaded?");
    if (g_tab) {
        const bool hidden = ShowWindowNative(g_tab, false);
        UILog("comic_tab initial hide=%d", hidden ? 1 : 0);
    }
    if (g_congressWindow) {
        const bool hidden = ShowWindowNative(g_congressWindow, false);
        UILog("congress initial hide=%d", hidden ? 1 : 0);
    }
    // No native observers for these controls: their observer is shared with
    // other topbar buttons, so any interface click invoked Close. The mouse
    // poll below is scoped to the tab and the close X only.
    int originX = 0, originY = 0;
    const bool originOk = WindowScreenOrigin(g_topbarWindow, &originX, &originY);
    UILog("topbar screen origin %d,%d (chain %s); round button at %d,%d",
          originX, originY, originOk ? "ok" : "unavailable", g_buttonX, g_buttonY);
    ResolveCultures();
    ApplyVisibility();
}

// Screen origin of a root-level window (the topbar). Uses the TGCX root path:
// inner at +0x494, renderer at +0x90, and the owner chain summed up to the
// scene (renderer+0x6B9E0). The round button is positioned relative to the
// topbar in topbar.gui, so its screen rect is this origin plus button_x/y.
bool WindowScreenOrigin(void* window, int* outX, int* outY) {
    if (!window || !outX || !outY)
        return false;
    uintptr_t renderer = 0;
    uintptr_t inner = 0;
    __try {
        renderer = *reinterpret_cast<uintptr_t*>(static_cast<char*>(window) + 0x90);
        inner = *reinterpret_cast<uintptr_t*>(static_cast<char*>(window) + 0x494);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!renderer || !inner)
        return false;
    const uintptr_t scene = renderer + 0x6B9E0;
    float sx = 0.0f, sy = 0.0f;
    for (int level = 0; level < 8; ++level) {
        __try {
            sx += *reinterpret_cast<float*>(inner + 0x84);
            sy -= *reinterpret_cast<float*>(inner + 0x88);
            const uintptr_t owner = *reinterpret_cast<uintptr_t*>(inner + 0xE4);
            if (owner == scene) {
                *outX = static_cast<int>(sx);
                *outY = static_cast<int>(sy);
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

bool ControlScreen(void* control, bool windowRoot, int* outX, int* outY) {
    if (!control || !g_topbarWindow || !outX || !outY)
        return false;
    void* renderer = nullptr;
    uintptr_t inner = 0;
    // Windows injected into topbar.gui are children of the topbar window and
    // share its renderer; standalone roots carry their own at +0x90.
    void* rendererRoot = windowRoot
        ? (g_tabHosted ? g_topbarWindow : g_tab)
        : (g_congressHosted ? g_topbarWindow : g_congressWindow);
    __try {
        renderer = rendererRoot
            ? *reinterpret_cast<void**>(static_cast<char*>(rendererRoot) + 0x90)
            : nullptr;
        inner = windowRoot
            ? *reinterpret_cast<uintptr_t*>(static_cast<char*>(control) + 0x494)
            : *reinterpret_cast<uintptr_t*>(static_cast<char*>(control) + 0x94);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!renderer || !inner)
        return false;
    const uintptr_t scene = reinterpret_cast<uintptr_t>(renderer) + 0x6B9E0;
    float sx = 0.0f, sy = 0.0f;
    for (int level = 0; level < 8; ++level) {
        __try {
            sx += *reinterpret_cast<float*>(inner + 0x84);
            sy -= *reinterpret_cast<float*>(inner + 0x88);
            const uintptr_t owner = *reinterpret_cast<uintptr_t*>(inner + 0xE4);
            if (owner == scene) {
                *outX = static_cast<int>(sx);
                *outY = static_cast<int>(sy);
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

void OnComicFrame() {
    const unsigned int mxcsr = _mm_getcsr();
    const unsigned int fpucw = _controlfp(0, 0);
    __try {
        if (!g_frameLogged) {
            g_frameLogged = true;
            UILog("frame pump active; hotkey Ctrl+Alt+G");
        }
        ResolveCultures();
        ApplyVisibility();
        const bool control = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        const bool key = (GetAsyncKeyState('G') & 0x8000) != 0;
        const bool down = control && alt && key;
        if (down && !g_hotkeyDown) {
            if (g_lastGerman) {
                UILog("hotkey Ctrl+Alt+G");
                ToggleCongress();
            } else {
                UILog("hotkey ignored: not a German country");
            }
        }
        g_hotkeyDown = down;

        // Mouse poll scoped to the round button and the close X only. The
        // native button observer is shared with other topbar controls and
        // used to close the window from any interface click.
        const bool mouse = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (mouse && !g_mouseDown) {
            POINT point = {};
            if (GetCursorPos(&point)) {
                HWND window = GetForegroundWindow();
                DWORD process = 0;
                if (window)
                    GetWindowThreadProcessId(window, &process);
                if (window && process == GetCurrentProcessId() &&
                    ScreenToClient(window, &point)) {
                    // Topbar origin + the .gui position of the round button.
                    // When the chain is unavailable, the topbar is assumed to
                    // sit at the screen origin, as in the stock layout.
                    int originX = 0, originY = 0;
                    if (!WindowScreenOrigin(g_topbarWindow, &originX, &originY)) {
                        originX = 0;
                        originY = 0;
                    }
                    const int tabX = originX + g_buttonX;
                    const int tabY = originY + g_buttonY;
                    const bool haveTab = g_tab != nullptr;
                    UILog("left click at %ld,%ld (round button %d,%d origin %d,%d)",
                          point.x, point.y, tabX, tabY, originX, originY);
                    if (g_lastGerman && haveTab &&
                        point.x >= tabX && point.x < tabX + 48 &&
                        point.y >= tabY && point.y < tabY + 48) {
                        UILog("round button click");
                        ToggleCongress();
                    } else if (g_congressOpen && g_closeButton) {
                        int closeX = 0, closeY = 0;
                        if (ControlScreen(g_closeButton, false, &closeX, &closeY) &&
                            point.x >= closeX && point.x < closeX + 24 &&
                            point.y >= closeY && point.y < closeY + 24) {
                            UILog("close X click");
                            CloseCongress();
                        }
                    }
                }
            }
        }
        g_mouseDown = mouse;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        static bool faultLogged = false;
        if (!faultLogged) {
            faultLogged = true;
            UILog("frame hook faulted; visibility is paused");
        }
    }
    _controlfp(fpucw, 0xFFFFFFFF);
    _mm_setcsr(mxcsr);
}

__declspec(naked) void ComicFrameThunk() {
    __asm {
        pushad
        call OnComicFrame
        popad
        jmp dword ptr [g_prevFramePump]
    }
}

int __fastcall TopbarCallHook(void* self, void* edx) {
    int result = g_prevTopbarCall ? g_prevTopbarCall(self, edx) : 0;
    __try {
        SetupTopbar(self);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        UILog("topbar setup faulted");
    }
    return result;
}

int __fastcall TopbarSlotHook(void* self, void* edx) {
    int result = g_prevTopbarSlot ? g_prevTopbarSlot(self, edx) : 0;
    __try {
        SetupTopbar(self);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        UILog("topbar slot setup faulted");
    }
    return result;
}

bool PatchCall(uint32_t rva, void* replacement, void** previous, const char* tag) {
    unsigned char* site = Base() + rva;
    if (!site || site[0] != 0xE8) {
        UILog("%s: call at %06X not found", tag, rva);
        return false;
    }
    int32_t relative = 0;
    memcpy(&relative, site + 1, sizeof(relative));
    void* target = site + 5 + relative;
    if (!IsExecutable(target)) {
        UILog("%s: call target %08X is not executable", tag,
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(target)));
        return false;
    }
    const intptr_t delta = reinterpret_cast<unsigned char*>(replacement) - (site + 5);
    if (delta < -2147483647 - 1 || delta > 2147483647) {
        UILog("%s: hook is out of call range", tag);
        return false;
    }
    if (previous)
        *previous = target;
    const int32_t newRelative = static_cast<int32_t>(delta);
    DWORD oldProtect = 0;
    if (!VirtualProtect(site + 1, sizeof(newRelative), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        UILog("%s: VirtualProtect failed", tag);
        return false;
    }
    memcpy(site + 1, &newRelative, sizeof(newRelative));
    VirtualProtect(site + 1, sizeof(newRelative), oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    UILog("%s: hook installed at %06X", tag, rva);
    return true;
}

bool PatchVtableSlot(uint32_t rvaSlot, void* replacement, void** previous, const char* tag) {
    void** slot = reinterpret_cast<void**>(Base() + rvaSlot);
    if (!slot || !IsExecutable(*slot)) {
        UILog("%s: slot %06X does not hold executable code", tag, rvaSlot);
        return false;
    }
    if (previous)
        *previous = *slot;
    DWORD oldProtect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
        UILog("%s: VirtualProtect failed", tag);
        return false;
    }
    *slot = replacement;
    VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
    UILog("%s: vtable slot %06X hooked", tag, rvaSlot);
    return true;
}

} // namespace

bool ComicIsGermanCountry(void* country) {
    if (!country)
        return false;
    if (g_germanCultureCount == 0)
        return true; // unresolved/disabled: keep the map coloured
    void* culture = nullptr;
    __try {
        culture = *reinterpret_cast<void**>(
            static_cast<char*>(country) + OFF_COUNTRY_PRIMARY_CULTURE);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    for (int i = 0; i < g_germanCultureCount; ++i)
        if (g_germanCultures[i] == culture)
            return true;
    return false;
}

bool ComicUiInstall(const V2ModAPI* api, const std::vector<std::string>& germanCultures,
                    int buttonX, int buttonY) {
    if (!api)
        return false;
    g_api = api;
    g_buttonX = buttonX;
    g_buttonY = buttonY;
    UILog("installing UI hooks (base %08X, button %d,%d)", api->gameBase, buttonX, buttonY);

    g_germanCultureNameCount = 0;
    g_germanCultureCount = 0;
    g_cultureAttempts = 0;
    for (const auto& name : germanCultures) {
        if (g_germanCultureNameCount >= MAX_GERMAN_CULTURES)
            break;
        strncpy_s(g_germanCultureNames[g_germanCultureNameCount], 32, name.c_str(),
                  _TRUNCATE);
        ++g_germanCultureNameCount;
    }
    ResolveCultures();
    UILog("configured German cultures: %d, resolved: %d", g_germanCultureNameCount,
          g_germanCultureCount);
    if (g_germanCultureNameCount > 0 && g_germanCultureCount == 0)
        UILog("culture table not ready yet; the frame loop will retry");

    void* previousCall = nullptr;
    void* previousSlot = nullptr;
    void* previousFrame = nullptr;
    const bool callHook = PatchCall(RVA_TOPBAR_BUILD_CALL,
                                    reinterpret_cast<void*>(&TopbarCallHook),
                                    &previousCall, "topbar-call");
    const bool slotHook = PatchVtableSlot(RVA_TOPBAR_BUILD_VSLOT,
                                          reinterpret_cast<void*>(&TopbarSlotHook),
                                          &previousSlot, "topbar-slot");
    const bool frameHook = PatchCall(RVA_FRAME_PUMP_CALL,
                                     reinterpret_cast<void*>(&ComicFrameThunk),
                                     &previousFrame, "frame-pump");
    g_prevTopbarCall = reinterpret_cast<tTopbarBuild>(previousCall);
    g_prevTopbarSlot = reinterpret_cast<tTopbarBuild>(previousSlot);
    g_prevFramePump = reinterpret_cast<tFramePump>(previousFrame);
    UILog("hooks: topbar-call=%d topbar-slot=%d frame=%d", callHook ? 1 : 0,
          slotHook ? 1 : 0, frameHook ? 1 : 0);
    return callHook || slotHook || frameHook;
}
