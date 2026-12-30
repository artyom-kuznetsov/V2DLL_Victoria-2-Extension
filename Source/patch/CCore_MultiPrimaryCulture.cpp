#include <windows.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <intrin.h>
#include "CCore_Shared.h"
#include "CCore_CrisisModel.h"

// Transitional multi-primary model. Every entry in the Core array is a primary
// culture. CCountry+0xE64 remains a compatibility projection for unconverted
// engine code. Country flags are used only as a save-compatible persistence
// adapter; the runtime membership model is the array below.
// A PE HIGHLOW operand in a reference-build signature moves with the image.
// Compare the relocated operand as well as every other original byte.
static void AdjustPreferredAddress(unsigned char* signature, unsigned offset)
{
    DWORD value = 0;
    memcpy(&value, signature + offset, sizeof(value));
    value += (DWORD)(g_base - 0x00400000u);
    memcpy(signature + offset, &value, sizeof(value));
}
static const DWORD RVA_COUNTRIES_VECTOR = 0xE587E4;
static const DWORD RVA_CULTURE_MAP = 0xE587E8;
static const DWORD RVA_NAME_MAP_LOOKUP = 0x000A2F70;
static const DWORD RVA_STD_STRING_ASSIGN = 0x00009350;
static const DWORD RVA_COUNTRY_HISTORY_CALLBACK = 0x001E68B0;
static const DWORD RVA_POP_MEMBERSHIP_REFRESH = 0x00557AF0;
static const DWORD RVA_PRIMARY_GUI_CALLBACK_TABLE = 0x00A07478;
static const DWORD RVA_PRIMARY_GUI_CALLBACK = 0x0021CA40;
static const DWORD RVA_PRIMARY_ROW_PANEL_UPDATE = 0x00227580;
static const DWORD RVA_TEXTBOX_SETTER = 0x0065ECC0;
static const DWORD RVA_GAMESTRING_COPY = 0x00008ED0;

static const int TOKEN_SET_COUNTRY_FLAG = 0x40B;
static const int EFFECT_EXECUTE_SLOT = 11;
static const int EFFECT_TOOLTIP_SLOT = 8;
static const int EFFECT_VTABLE_SLOTS = 13;
static const int OFF_COUNTRY_FLAGS = 0x1B0;
static void __cdecl OrderCommit(void* country);
static bool g_focusHookReady = false;
static void __cdecl RefreshNationalFocusCapacity(void* country);
static const int OFF_COUNTRY_PRIMARY = 0xE64;
static const int OFF_CONTEXT_COUNTRY = 0x0C;
static const int OFF_POP_PROVINCE = 0x64;
static const int OFF_POP_CULTURE = 0x6C;
static const int OFF_PROVINCE_OWNER = 0x12C;
static const int OFF_EFFECT_FLAG_NAME = 0x20;
static const int OFF_PARSER_KEY_TEXT = 0x24;
static const int OFF_HISTORY_PROPERTY_TEXT = 0x24;
static const unsigned MAX_EFFECTS = 8192;
static const unsigned MAX_PRIMARY_COUNTRY_SETS = 1024;
static const unsigned MAX_PRIMARY_CULTURES_PER_COUNTRY = 256;
static const char* const PRIMARY_FLAG_PREFIX = "ccore_primary_set_";
static const char* const LEGACY_PRIMARY_FLAG_PREFIX = "ccore_additional_primary_";

struct GameString
{
    union { char buffer[16]; char* pointer; } data;
    unsigned size;
    unsigned capacity;
};

struct CultureTextProxy
{
    unsigned char prefix[0x34];
    GameString name;
};

typedef void* (__thiscall* tStringAssign)(void*, const char*, unsigned);
typedef void (__fastcall* tEffectFactory)(void*, void*, void*, int);
typedef void (__fastcall* tEffectExecute)(void*, void*, void*, int);
typedef void* (__thiscall* tEffectTooltip)(void*, void*, uintptr_t, uintptr_t, uintptr_t,
    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
typedef void* (__fastcall* tFindFlag)(void*, void*, const char*);
typedef void (__thiscall* tCountryHistoryCallback)(void*, void*, void*, int);
typedef void* (__thiscall* tPrimaryGuiCallback)(void*, void*, void*);
typedef void (__stdcall* tDiplomacyPanelUpdate)(void*);

struct EffectMeta
{
    void* effect;
    void* node;
    char cultureId[96];
    void* vtable[EFFECT_VTABLE_SLOTS + 1];
};

struct PrimaryCultureSet
{
    void* country;
    void* compatibilityPrimary;
    unsigned count;
    void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
    unsigned char historyMember[MAX_PRIMARY_CULTURES_PER_COUNTRY];
};

static EffectMeta g_effects[MAX_EFFECTS];
static unsigned g_effectCount = 0;
static PrimaryCultureSet g_primarySets[MAX_PRIMARY_COUNTRY_SETS];
static unsigned g_primarySetCount = 0;
static SRWLOCK g_primarySetLock = SRWLOCK_INIT;
// Keep the unverified add/remove effect factory inactive as in .42.

static bool g_historyParserEnabled = false;
static bool g_primaryUiEnabled = false;
static bool g_primaryDisplayEnabled = false;
static bool g_popMembershipEnabled = false;
static tDiplomacyPanelUpdate g_originalDiplomacyPanelUpdate = 0;
__declspec(align(16)) static unsigned char g_trampDiplomacyPanelUpdate[32];
static tCountryHistoryCallback g_originalCountryHistoryCallback = 0;
static tPrimaryGuiCallback g_originalPrimaryGuiCallback = 0;
__declspec(align(16)) static unsigned char g_trampCountryHistoryCallback[32];
static void* g_originalPopMembershipRefresh = 0;
__declspec(align(16)) static unsigned char g_trampPopMembershipRefresh[32];
__declspec(thread) static bool g_parsingPrimaryCultureHistory = false;
static volatile LONG g_primarySetLimitWarned = 0;

static const char* EngineString(const void* value)
{
    const GameString* s = (const GameString*)value;
    return s->capacity >= 16 ? s->data.pointer : s->data.buffer;
}

static bool ReadEngineString(const void* value, char* out, unsigned cap)
{
    if (!value || !out || cap < 2) return false;
    const GameString* s = (const GameString*)value;
    unsigned n = s->size;
    const char* p = EngineString(value);
    if (!p || n >= cap) return false;
    memcpy(out, p, n);
    out[n] = 0;
    return true;
}

static PrimaryCultureSet* GetPrimarySetLocked(void* country);
static bool ReadEngineStringSafe(const void* value, char* out, unsigned cap)
{
    if (out && cap) out[0] = 0;
    __try { return ReadEngineString(value, out, cap); }
    __except (EXCEPTION_EXECUTE_HANDLER) { if (out && cap) out[0] = 0; return false; }
}

static bool IsNoCultureObject(void* culture)
{
    char id[96] = {};
    return culture && ReadEngineStringSafe((char*)culture + 0x18, id, sizeof(id)) && _stricmp(id, "noculture") == 0;
}

static bool ReadBoundedText(const char* source, char* out, unsigned cap)
{
    if (!source || !out || cap < 2) return false;
    out[0] = 0;
    __try
    {
        unsigned i = 0;
        for (; i + 1 < cap; ++i)
        {
            out[i] = source[i];
            if (!out[i]) return true;
            unsigned char c = (unsigned char)out[i];
            if (c < 0x20 && c != '\t' && c != '\r' && c != '\n') { out[i] = 0; return false; }
        }
        out[cap - 1] = 0;
        return false;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; return false; }
}

static unsigned CountryVectorIndex(void* country)
{
    if (!country || !g_base) return 0xFFFFFFFF;
    __try
    {
        void* manager = *(void**)(g_base + RVA_COUNTRIES_VECTOR);
        if (!manager) return 0xFFFFFFFF;
        void** begin = *(void***)((char*)manager + 4);
        void** end = *(void***)((char*)manager + 8);
        if (!begin || !end || end < begin) return 0xFFFFFFFF;
        unsigned count = (unsigned)(end - begin);
        for (unsigned i = 0; i < count; ++i) if (begin[i] == country) return i;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 0xFFFFFFFF;
}

static bool MakeFlagName(const char* cultureId, char* out, unsigned cap);
static bool MakeFlagNameWithPrefix(const char* prefix, const char* cultureId, char* out, unsigned cap);
static void* FindCountryFlag(void* country, const char* name);
static bool AssignEngineString(void* value, const char* text)
{
    if (!value || !text || !g_base) return false;
    ((tStringAssign)(g_base + RVA_STD_STRING_ASSIGN))(value, text, (unsigned)strlen(text));
    return true;
}

static void* LookupCulture(const char* name)
{
    if (!name || !name[0]) return 0;
    void* map = *(void**)(g_base + RVA_CULTURE_MAP);
    if (!map) return 0;
    GameString key = {};
    key.capacity = 15;
    AssignEngineString(&key, name);
    GameString* keyPtr = &key;
    void* result = 0;
    DWORD fn = g_base + RVA_NAME_MAP_LOOKUP;
    __asm
    {
        push keyPtr
        mov eax, map
        call fn
        mov result, eax
    }
    if (key.capacity >= 16 && key.data.pointer)
        ((void(__cdecl*)(void*))(g_base + 0x006AE91B))(key.data.pointer);
    return result;
}

static void* CountryByIndex(unsigned index)
{
    void* manager = *(void**)(g_base + RVA_COUNTRIES_VECTOR);
    if (!manager) return 0;
    void** begin = *(void***)((char*)manager + 4);
    void** end = *(void***)((char*)manager + 8);
    if (!begin || !end || end < begin || index >= (unsigned)(end - begin)) return 0;
    return begin[index];
}

static bool IsValidCultureId(const char* id)
{
    if (!id || !id[0] || strlen(id) >= 96) return false;
    for (const unsigned char* p = (const unsigned char*)id; *p; ++p)
        if (!( (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
               (*p >= '0' && *p <= '9') || *p == '_' )) return false;
    return true;
}

static bool MakeFlagNameWithPrefix(const char* prefix, const char* cultureId, char* out, unsigned cap)
{
    if (!IsValidCultureId(cultureId) || !out || cap < 40) return false;
    int n = _snprintf_s(out, cap, _TRUNCATE, "%s%s", prefix, cultureId);
    return n > 0 && (unsigned)n < cap;
}

static bool MakeFlagName(const char* cultureId, char* out, unsigned cap)
{
    return MakeFlagNameWithPrefix(PRIMARY_FLAG_PREFIX, cultureId, out, cap);
}

static void* FindCountryFlag(void* country, const char* name)
{
    if (!country || !name) return 0;
    void* container = (char*)country + OFF_COUNTRY_FLAGS;
    void** vt = *(void***)container;
    if (!vt || !vt[2]) return 0;
    return ((tFindFlag)vt[2])(container, 0, name);
}

static bool CountryHasPrimaryFlag(void* country, const char* cultureId)
{
    char name[128];
    if (!MakeFlagName(cultureId, name, sizeof(name))) return false;
    void* entry = FindCountryFlag(country, name);
    if (entry && *(unsigned char*)((char*)entry + 0x1C)) return true;
    if (!MakeFlagNameWithPrefix(LEGACY_PRIMARY_FLAG_PREFIX, cultureId, name, sizeof(name))) return false;
    entry = FindCountryFlag(country, name);
    return entry && *(unsigned char*)((char*)entry + 0x1C) != 0;
}


static const char* const REMOVED_PRIMARY_PREFIX = "ccore_removed_primary_";
static void* g_nativePrimarySetter;
static void* g_afterNativePrimaryEffect;
static void* g_primaryEffectTrampoline;
__declspec(align(16)) static unsigned char g_primaryEffectCode[32];
static bool g_removePrimaryReady;

static bool PrimaryWasRemoved(void* country, const char* cultureId)
{
    char name[128];
    if (!MakeFlagNameWithPrefix(REMOVED_PRIMARY_PREFIX, cultureId, name, sizeof(name))) return false;
    const char* entry = (const char*)FindCountryFlag(country, name);
    return entry && entry[0x1C] != 0;
}

static bool WritePrimaryFlag(void* country, const char* prefix, const char* cultureId, bool value)
{
    char name[128];
    if (!MakeFlagNameWithPrefix(prefix, cultureId, name, sizeof(name))) return false;
    void* entry = FindCountryFlag(country, name);
    if (entry)
    {
        *(unsigned char*)((char*)entry + 0x1C) = value ? 1 : 0;
        return true;
    }
    if (!value) return true;
    void* container = (char*)country + OFF_COUNTRY_FLAGS;
    const char* key = name;
    DWORD insert = g_base + 0x3C3F0;
    // Native country flag insertion: EDI holds the name, ret 4.
    __asm {
        push edi
        mov edi, key
        push container
        call insert
        mov entry, eax
        pop edi
    }
    return entry && *((unsigned char*)entry + 0x1C) != 0;
}

static bool CultureWasRemoved(void* country, void* culture)
{
    char id[96];
    __try
    {
        return ReadEngineString((char*)culture + 0x18, id, sizeof(id)) &&
               PrimaryWasRemoved(country, id);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Use the engine's list erase routine when a culture becomes primary.
static void RemoveAcceptedPrimaryOverlap(void* country, void* culture)
{
    __try
    {
        if (!country || !culture) return;
        void* node = *(void**)((char*)country + 0xE54);
        for (unsigned guard = 0; node && guard < 4096; ++guard)
        {
            if (*(void**)node == culture)
            {
                DWORD fn = g_base + 0x122390;
                __asm {
                    mov eax, country
                    mov edx, culture
                    call fn
                }
                return;
            }
            node = *(void**)((char*)node + 8);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("PrimaryAccepted: overlap removal exception"); }
}
static int __cdecl RejectPrimaryAccepted(void* country, void* culture)
{
    __try
    {
        if (!country || !culture || IsNoCultureObject(culture)) return 0;
        if (!IsPrimaryCultureForCountry(country, culture)) return 0;
        RemoveAcceptedPrimaryOverlap(country, culture);
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
static void* g_nativeAcceptedInsert;
__declspec(align(16)) static unsigned char g_acceptedInsertCode[32];
__declspec(naked) static void AcceptedInsertThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi+40]
        push dword ptr [esi+4]
        call RejectPrimaryAccepted
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        test eax, eax
        jnz reject
        popad
        popfd
        jmp dword ptr [g_nativeAcceptedInsert]
    reject:
        popad
        popfd
        ret 4
    }
}
static bool InstallAcceptedPrimaryGuard()
{
    static const unsigned char expected[] = {0x55,0x8B,0xEC,0x8B,0x86,0x54,0x0E,0x00,0x00};
    static const unsigned char eraseSig[] = {0x56,0x8D,0xB0,0x54,0x0E,0x00,0x00,0x8B,0x06};
    if (memcmp((void*)(g_base + 0x122310), expected, sizeof(expected)) ||
        memcmp((void*)(g_base + 0x122390), eraseSig, sizeof(eraseSig)))
    {
        Log("PrimaryAccepted: insertion/erase signature mismatch");
        return false;
    }
    bool ok = StealToTrampoline(0x122310, sizeof(expected), g_acceptedInsertCode,
        sizeof(g_acceptedInsertCode), expected, (void*)&AcceptedInsertThunk,
        &g_nativeAcceptedInsert, "PrimaryAccepted/insert");
    Log("PrimaryAccepted: insertion guard=%d", ok ? 1 : 0);
    return ok;
}
static int FindCultureInSet(const PrimaryCultureSet* set, void* culture)
{
    if (!set || !culture) return -1;
    for (unsigned i = 0; i < set->count; ++i)
        if (set->cultures[i] == culture) return (int)i;
    return -1;
}

static PrimaryCultureSet* GetPrimarySetLocked(void* country)
{
    if (!country) return 0;
    void* currentPrimary = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
    PrimaryCultureSet* set = 0;
    for (unsigned i = 0; i < g_primarySetCount; ++i)
        if (g_primarySets[i].country == country) { set = &g_primarySets[i]; break; }
    if (!set)
    {
        if (g_primarySetCount >= MAX_PRIMARY_COUNTRY_SETS)
        {
            if (InterlockedCompareExchange(&g_primarySetLimitWarned, 1, 0) == 0)
                Log("MultiPrimaryCulture ERROR: country-set table exhausted count=%u capacity=%u country=%p", g_primarySetCount, MAX_PRIMARY_COUNTRY_SETS, country);
            return 0;
        }
        set = &g_primarySets[g_primarySetCount++];
        memset(set, 0, sizeof(*set));
        set->country = country;
        set->compatibilityPrimary = currentPrimary;
        if (currentPrimary && !IsNoCultureObject(currentPrimary)) set->cultures[set->count++] = currentPrimary;
    }
    else if (set->compatibilityPrimary != currentPrimary)
    {
        set->compatibilityPrimary = currentPrimary;
        int currentAt = FindCultureInSet(set, currentPrimary);
        if (currentPrimary && !IsNoCultureObject(currentPrimary) && currentAt < 0 && set->count < MAX_PRIMARY_CULTURES_PER_COUNTRY)
            set->cultures[set->count++] = currentPrimary;
    }
    return set;
}
static bool AddCultureToSet(void* country, void* culture)
{
    if (!country || !culture) return false;
    bool ok = false; bool inserted = false; unsigned count = 0;
    AcquireSRWLockExclusive(&g_primarySetLock);
    PrimaryCultureSet* set = GetPrimarySetLocked(country);
    int at = FindCultureInSet(set, culture);
    if (set && at >= 0) ok = true;
    else if (set && set->count < MAX_PRIMARY_CULTURES_PER_COUNTRY)
    {
        set->cultures[set->count++] = culture;
        ok = inserted = true;
    }
    if (set) count = set->count;
    ReleaseSRWLockExclusive(&g_primarySetLock);
    if (inserted && !CultureWasRemoved(country, culture))
        RemoveAcceptedPrimaryOverlap(country, culture);
    (void)count;
    return ok;
}

static void __cdecl RecordNativePrimaryEffect(void* country, void* culture)
{
    __try
    {
        if (!country || !culture || IsNoCultureObject(culture)) return;
        char id[96];
        if (!ReadEngineString((char*)culture + 0x18, id, sizeof(id))) return;
        void* previous = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
        if (previous && !IsNoCultureObject(previous)) AddCultureToSet(country, previous);
        if (!WritePrimaryFlag(country, PRIMARY_FLAG_PREFIX, id, true) ||
            !WritePrimaryFlag(country, REMOVED_PRIMARY_PREFIX, id, false))
            Log("MultiPrimaryCulture: could not persist primary culture %s", id);
        AddCultureToSet(country, culture);
        RemoveAcceptedPrimaryOverlap(country, culture);
        *(unsigned char*)((char*)country + 0x94) = 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("MultiPrimaryCulture: primary culture persistence failed");
    }
}

__declspec(naked) static void NativePrimaryEffectThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push eax
        push edi
        call RecordNativePrimaryEffect
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        push eax
        call dword ptr [g_nativePrimarySetter]
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi]
        call OrderCommit
        add esp, 4
        push dword ptr [esi]
        call RefreshNationalFocusCapacity
        add esp, 4
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_afterNativePrimaryEffect]
    }
}

static bool InstallPrimaryEffectPersistence()
{
    static const unsigned char expected[] = {0x50,0xE8,0xED,0xE9,0xC8,0xFF};
    static const unsigned char flagInsert[] = {0x55,0x8B,0xEC,0x53,0x8B,0x5D,0x08,0x56};
    static const unsigned char setter[] = {0x55,0x8B,0xEC,0x64,0xA1,0,0,0,0};
    if (memcmp((void*)(g_base + 0x3C3F0), flagInsert, sizeof(flagInsert)) ||
        memcmp((void*)(g_base + 0x122430), setter, sizeof(setter)))
        return false;
    g_nativePrimarySetter = (void*)(g_base + 0x122430);
    g_afterNativePrimaryEffect = (void*)(g_base + 0x493A43);
    return StealToTrampoline(0x493A3D, sizeof(expected), g_primaryEffectCode,
        sizeof(g_primaryEffectCode), expected, (void*)&NativePrimaryEffectThunk,
        &g_primaryEffectTrampoline, "MultiPrimaryCulture/native primary effect");
}

static bool AddHistoryCultureToSet(void* country, void* culture)
{
    if (!country || !culture) return false;
    AcquireSRWLockExclusive(&g_primarySetLock);
    PrimaryCultureSet* set = GetPrimarySetLocked(country);
    int at = FindCultureInSet(set, culture);
    bool ok = false; bool inserted = false; unsigned count = set ? set->count : 0;
    if (set && at >= 0)
    {
        set->historyMember[at] = 1;
        ok = true;
    }
    else if (set && set->count < MAX_PRIMARY_CULTURES_PER_COUNTRY)
    {
        set->cultures[set->count] = culture;
        set->historyMember[set->count++] = 1;
        ok = inserted = true;
    }
    count = set ? set->count : 0;
    ReleaseSRWLockExclusive(&g_primarySetLock);
    if (ok && !CultureWasRemoved(country, culture))
        RemoveAcceptedPrimaryOverlap(country, culture);
    (void)inserted;
    (void)count;
    return ok;
}
static void* NativeNullCulture()
{
    // FUN_00561180 caches its CNullCulture in DAT_012587EC.
    void* culture = *(void**)(g_base + 0xE587EC);
    if (!culture || *(void**)culture != (void*)(g_base + 0xA0003C)) return 0;
    return culture;
}

static void RemoveCultureFromSet(void* country, void* culture)
{
    AcquireSRWLockExclusive(&g_primarySetLock);
    PrimaryCultureSet* set = GetPrimarySetLocked(country);
    const int at = FindCultureInSet(set, culture);
    if (at >= 0)
    {
        for (unsigned i = (unsigned)at + 1; i < set->count; ++i)
        {
            set->cultures[i - 1] = set->cultures[i];
            set->historyMember[i - 1] = set->historyMember[i];
        }
        set->cultures[--set->count] = 0;
        set->historyMember[set->count] = 0;
    }
    ReleaseSRWLockExclusive(&g_primarySetLock);
}

bool IsAdditionalPrimaryCulture(void* country, void* culture)
{
    if (!V2_MultiplePrimaryCulturesEnabled()) return false;
    if (!country || !culture) return false;
    char cultureId[96] = {};
    __try
    {
        if (!ReadEngineString((char*)culture + 0x18, cultureId, sizeof(cultureId))) return false;
        if (_stricmp(cultureId, "noculture") == 0 || PrimaryWasRemoved(country, cultureId)) return false;
        bool persisted = CountryHasPrimaryFlag(country, cultureId);
        if (persisted)
        {
            AddCultureToSet(country, culture);
            return true;
        }
        AcquireSRWLockExclusive(&g_primarySetLock);
        PrimaryCultureSet* set = GetPrimarySetLocked(country);
        int at = FindCultureInSet(set, culture);
        bool historyMember = set && at >= 0 && set->historyMember[at] != 0 &&
            culture != set->compatibilityPrimary;
        ReleaseSRWLockExclusive(&g_primarySetLock);
        return historyMember;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool IsPrimaryCultureForCountry(void* country, void* culture)
{
    if (!V2_MultiplePrimaryCulturesEnabled()) {
        __try { return country && culture && *(void**)((char*)country + OFF_COUNTRY_PRIMARY) == culture; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    if (!country || !culture) return false;
    AcquireSRWLockExclusive(&g_primarySetLock);
    PrimaryCultureSet* set = GetPrimarySetLocked(country);
    bool inArray = FindCultureInSet(set, culture) >= 0;
    ReleaseSRWLockExclusive(&g_primarySetLock);
    void* scalar = 0;
    __try { scalar = *(void**)((char*)country + OFF_COUNTRY_PRIMARY); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (inArray && culture == scalar)
        return !CultureWasRemoved(country, culture);
    return IsAdditionalPrimaryCulture(country, culture);
}

// Vanilla refreshes CPop+0x4C from accepted cultures and the scalar primary.
// Keep that work intact, then widen the cached bit to every Core primary.
static void __cdecl ExtendPopPrimaryMembership()
{
    void* popObject = 0;
    __asm mov popObject, esi
    __try
    {
        if (!popObject || !g_base) return;
        void* province = *(void**)((char*)popObject + OFF_POP_PROVINCE);
        void* culture = *(void**)((char*)popObject + OFF_POP_CULTURE);
        if (!province || !culture) return;
        unsigned ownerIndex = *(unsigned*)((char*)province + OFF_PROVINCE_OWNER);
        void* owner = CountryByIndex(ownerIndex);
        bool corePrimary = owner && IsPrimaryCultureForCountry(owner, culture);
        if (corePrimary)
            *(unsigned char*)((char*)popObject + 0x4C) = 1;
        (void)ownerIndex;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

__declspec(naked) static void PopMembershipRefreshThunk()
{
    __asm {
        call dword ptr [g_originalPopMembershipRefresh]
        pushfd
        pushad
        call ExtendPopPrimaryMembership
        popad
        popfd
        ret
    }
}

bool IsOwnedPopMembershipRefresh()
{
    const unsigned char* p=(const unsigned char*)(g_base+RVA_POP_MEMBERSHIP_REFRESH);
    const unsigned char suffix[]={0x90,0x8B,0x46,0x64};
    const unsigned char original[]={0x55,0x8B,0xEC,0x83,0xEC,0x0C};
    return g_popMembershipEnabled && g_originalPopMembershipRefresh==g_trampPopMembershipRefresh &&
        p[0]==0xE9 && *(const DWORD*)(p+1)==(DWORD)&PopMembershipRefreshThunk-((DWORD)p+5) &&
        !memcmp(p+5,suffix,sizeof(suffix)) && !memcmp(g_trampPopMembershipRefresh,original,sizeof(original)) &&
        g_trampPopMembershipRefresh[6]==0xE9 &&
        *(const DWORD*)(g_trampPopMembershipRefresh+7)==(DWORD)(p+6)-(DWORD)(g_trampPopMembershipRefresh+11);
}
static bool InstallPopPrimaryMembership()
{
    static const unsigned char expected[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C };
    if (!StealToTrampoline(RVA_POP_MEMBERSHIP_REFRESH, sizeof(expected),
            g_trampPopMembershipRefresh, sizeof(g_trampPopMembershipRefresh),
            expected, (void*)&PopMembershipRefreshThunk,
            &g_originalPopMembershipRefresh, "MultiPrimaryCulture POP membership refresh"))
        return false;
    Log("MultiPrimaryCulture: POP membership extension installed at rva=0x%08X; vanilla refresh preserved", RVA_POP_MEMBERSHIP_REFRESH);
    return true;
}

static EffectMeta* FindEffect(void* effect)
{
    for (unsigned i = 0; i < g_effectCount; ++i)
        if (g_effects[i].effect == effect) return &g_effects[i];
    return 0;
}

static void SetCompatibilityPrimary(void* country, void* culture, int recordHistory)
{
    if (!country || !culture || !g_base) return;
    DWORD setter = g_base + 0x00122430;
    __asm
    {
        push edi
        push recordHistory
        push culture
        mov edi, country
        call setter
        pop edi
    }
}

static void HydrateKnownPrimaryFlags(void* country)
{
    if (!country) return;
    // Effects have already been parsed when the game executes them. Use their
    // culture IDs to restore set members from save-compatible country flags.
    for (unsigned i = 0; i < g_effectCount; ++i)
    {
        if (!g_effects[i].cultureId[0]) continue;
        void* culture = LookupCulture(g_effects[i].cultureId);
        if (culture && CountryHasPrimaryFlag(country, g_effects[i].cultureId))
            AddCultureToSet(country, culture);
    }
}

static void __fastcall CountryHistoryCallbackHook(void* history, void* edx,
    void* callbackArg, void* parserFrame, int propertyToken)
{
    if (!g_originalCountryHistoryCallback) return;

    char key[160] = {};
    const char* propertyText = parserFrame ? (const char*)parserFrame + OFF_HISTORY_PROPERTY_TEXT : 0;
    bool keyReadable = propertyText && ReadBoundedText(propertyText, key, sizeof(key)) && key[0] != 0;
    bool isPrimary = keyReadable && _stricmp(key, "primary_culture") == 0;
    void* country = 0;
    __try { if (history) country = *(void**)((char*)history + 0x20); }
    __except (EXCEPTION_EXECUTE_HANDLER) { country = 0; }

    if (!g_historyParserEnabled || !history || !country || !isPrimary || g_parsingPrimaryCultureHistory)
    {
        g_originalCountryHistoryCallback(history, callbackArg, parserFrame, propertyToken);
        (void)edx;
        return;
    }

    // The value ID is stored in the parser snapshot at parserFrame + 0x22C.
    const char* valueText = parserFrame ? (const char*)parserFrame + 0x22C : 0;
    char cultureId[96] = {};
    bool valueReadable = valueText && ReadBoundedText(valueText, cultureId, sizeof(cultureId)) &&
        IsValidCultureId(cultureId);
    void* culture = 0;
    bool previousNested = g_parsingPrimaryCultureHistory;
    g_parsingPrimaryCultureHistory = true;
    if (valueReadable)
    {
        __try { culture = LookupCulture(cultureId); }
        __except (EXCEPTION_EXECUTE_HANDLER) { culture = 0; }
    }
    g_parsingPrimaryCultureHistory = previousNested;
    if (culture && !IsNoCultureObject(culture)) AddHistoryCultureToSet(country, culture);

    // Preserve the native parser/action for each repeated primary_culture key.
    g_originalCountryHistoryCallback(history, callbackArg, parserFrame, propertyToken);
    (void)edx;
}
static bool ReadGuiDescriptorKey(void* descriptor, char* key, unsigned cap, void** vtableOut, void** keyStringOut, DWORD* errorOut)
{
    if (key && cap) key[0] = 0;
    if (vtableOut) *vtableOut = 0;
    if (keyStringOut) *keyStringOut = 0;
    if (errorOut) *errorOut = 0;
    if (!descriptor || !key || cap < 2) { if (errorOut) *errorOut = 1; return false; }
    __try
    {
        void** vtable = *(void***)descriptor;
        if (vtableOut) *vtableOut = vtable;
        if (!vtable) { if (errorOut) *errorOut = 2; return false; }
        typedef void* (__thiscall* tGetGuiKey)(void*);
        void* keyString = ((tGetGuiKey)vtable[0x44 / sizeof(void*)])(descriptor);
        if (keyStringOut) *keyStringOut = keyString;
        if (!keyString) { if (errorOut) *errorOut = 3; return false; }
        if (!ReadEngineStringSafe(keyString, key, cap)) { if (errorOut) *errorOut = 4; return false; }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { if (errorOut) *errorOut = GetExceptionCode(); return false; }
}
static unsigned CopyPrimarySet(void* country, void** cultures, unsigned capacity)
{
    if (!country || !cultures || !capacity) return 0;
    HydrateKnownPrimaryFlags(country);
    AcquireSRWLockExclusive(&g_primarySetLock);
    PrimaryCultureSet* set = GetPrimarySetLocked(country);
    unsigned count = 0;
    if (set)
    {
        for (unsigned i = 0; i < set->count && count < capacity; ++i)
        {
            void* culture = set->cultures[i];
            if (!culture) continue;
            bool duplicate = false;
            for (unsigned j = 0; j < count; ++j)
                if (cultures[j] == culture) { duplicate = true; break; }
            if (!duplicate) cultures[count++] = culture;
        }
    }
    ReleaseSRWLockExclusive(&g_primarySetLock);
    unsigned kept = 0;
    for (unsigned i = 0; i < count; ++i)
        if (!CultureWasRemoved(country, cultures[i])) cultures[kept++] = cultures[i];
    return kept;
}

#include "PrimaryOrderSync.inl"

// Return -1 on invalid input; zero is a valid empty primary set.
int CountCountryPrimaryCultures(void* country)
{
    if (!country) return -1;
    __try {
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY] = {};
        return (int)CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// Walk the existing CFlags ternary tree without inserting or mutating flags.
static bool CollectCrisisPrimaryFlags(void* country, void** out, unsigned capacity, unsigned* count)
{
    const unsigned maxNodes = 65536;
    void** pending = 0;
    bool ok = false;
    __try {
        void* root = *(void**)((char*)country + OFF_COUNTRY_FLAGS + 4);
        if (!root) return true;
        unsigned pendingCap = 64;
        pending = (void**)HeapAlloc(GetProcessHeap(), 0, pendingCap * sizeof(void*));
        if (!pending) __leave;
        unsigned used = 1, visited = 0;
        pending[0] = root;
        while (used) {
            if (++visited > maxNodes) __leave;
            char* node = (char*)pending[--used];
            void* flag = *(void**)node;
            if (flag && *((unsigned char*)flag + 0x1C)) {
                char name[160];
                if (!ReadEngineStringSafe(flag, name, sizeof(name))) __leave;
                const char* id = 0;
                const size_t a = strlen(PRIMARY_FLAG_PREFIX), b = strlen(LEGACY_PRIMARY_FLAG_PREFIX);
                if (_strnicmp(name, PRIMARY_FLAG_PREFIX, a) == 0) id = name + a;
                else if (_strnicmp(name, LEGACY_PRIMARY_FLAG_PREFIX, b) == 0) id = name + b;
                if (id && *id && !PrimaryWasRemoved(country, id)) {
                    void* culture = LookupCulture(id);
                    if (!culture) __leave;
                    bool found = false;
                    for (unsigned i = 0; i < *count; ++i) if (out[i] == culture) { found = true; break; }
                    if (!found) { if (*count == capacity) __leave; out[(*count)++] = culture; }
                }
            }
            for (unsigned off = 8; off <= 16; off += 4) {
                void* child = *(void**)(node + off);
                if (child) {
                    if (used == pendingCap) {
                        if (pendingCap >= maxNodes) __leave;
                        unsigned nextCap = pendingCap * 2;
                        void** next = (void**)HeapReAlloc(GetProcessHeap(), 0, pending, nextCap * sizeof(void*));
                        if (!next) __leave;
                        pending = next; pendingCap = nextCap;
                    }
                    pending[used++] = child;
                }
            }
        }
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
    if (pending) HeapFree(GetProcessHeap(), 0, pending);
    return ok;
}
// Read-only view for crisis evaluation. Does not hydrate the Core cache or
// erase accepted cultures. Includes flag-backed entries even if no matching
// remove_primary_culture effect was parsed after loading a save.
static int SnapshotCrisisPrimaries(void* country, void** out, unsigned capacity)
{
    if (!country || !out || !capacity || !g_base) return -1;
    unsigned count = 0;
    bool locked = false;
    int result = -1;
    __try {
        void* scalar = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
        AcquireSRWLockShared(&g_primarySetLock);
        locked = true;
        if (g_primarySetCount > MAX_PRIMARY_COUNTRY_SETS) __leave;
        for (unsigned i = 0; i < g_primarySetCount; ++i) {
            PrimaryCultureSet* set = &g_primarySets[i];
            if (set->country != country) continue;
            if (set->count > MAX_PRIMARY_CULTURES_PER_COUNTRY || set->count > capacity) __leave;
            for (unsigned j = 0; j < set->count; ++j) {
                void* culture = set->cultures[j];
                if (!culture) continue;
                bool duplicate = false;
                for (unsigned k = 0; k < count; ++k) if (out[k] == culture) { duplicate = true; break; }
                if (!duplicate) out[count++] = culture;
            }
            break;
        }
        ReleaseSRWLockShared(&g_primarySetLock);
        locked = false;
        if (scalar && !IsNoCultureObject(scalar)) {
            bool found = false;
            for (unsigned i = 0; i < count; ++i) if (out[i] == scalar) { found = true; break; }
            if (!found) { if (count == capacity) __leave; out[count++] = scalar; }
        }
        if (!CollectCrisisPrimaryFlags(country, out, capacity, &count)) __leave;
        unsigned kept = 0;
        for (unsigned i = 0; i < count; ++i)
            if (out[i] && !IsNoCultureObject(out[i]) && !CultureWasRemoved(country, out[i])) out[kept++] = out[i];
        result = (int)kept;
    } __except (EXCEPTION_EXECUTE_HANDLER) { result = -1; }
    if (locked) ReleaseSRWLockShared(&g_primarySetLock);
    return result;
}
static bool BuildPrimaryCultureDisplay(void** cultures, unsigned count,
    char* output, unsigned outputCapacity)
{
    if (!cultures || count < 2 || !output || outputCapacity < 2) return false;
    output[0] = 0;
    size_t used = 0;
    for (unsigned i = 0; i < count; ++i)
    {
        if (!cultures[i]) return false;
        char name[256] = {};
        if (!ReadEngineString((char*)cultures[i] + 0x34, name, sizeof(name)) || !name[0])
            return false;
        size_t nameLength = strlen(name);
        size_t separatorLength = i ? 2 : 0;
        if (used + separatorLength + nameLength >= outputCapacity) return false;
        if (separatorLength)
        {
            memcpy(output + used, ", ", separatorLength);
            used += separatorLength;
        }
        memcpy(output + used, name, nameLength + 1);
        used += nameLength;
    }
    return used != 0;
}

static bool CopyEngineGameString(void* destination, const void* source)
{
    if (!destination || !source || !g_base) return false;
    typedef void* (__thiscall* tGameStringCopy)(void*, const void*, unsigned, int);
    ((tGameStringCopy)(g_base + RVA_GAMESTRING_COPY))(destination, source, 0, -1);
    return true;
}

static void DestroyTemporaryGameString(GameString* value)
{
    if (!value) return;
    __try
    {
        if (value->capacity >= 16 && value->data.pointer)
            ((void(__cdecl*)(void*))(g_base + 0x006AE91B))(value->data.pointer);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    memset(value, 0, sizeof(*value));
    value->capacity = 15;
}

static void* FindNamedGuiChild(void* parent, GameString* key, unsigned vtableByteOffset)
{
    if (!parent || !key) return 0;
    void** vtable = *(void***)parent;
    unsigned slot = vtableByteOffset / sizeof(void*);
    if (!vtable || !vtable[slot]) return 0;
    typedef void* (__thiscall* tFindByName)(void*, void*);
    return ((tFindByName)vtable[slot])(parent, key);
}

// FUN_00A5ECC0 uses ESI for the TextBox object and RET 8 for its two
// stack arguments. Keep that non-standard engine ABI isolated here.
static void SetDiplomacyTextBox(void* widget, GameString* source)
{
    DWORD setter = g_base + RVA_TEXTBOX_SETTER;
    void* sourceValue = source;
    int mode = 0;
    __asm
    {
        push esi
        push mode
        push sourceValue
        mov esi, widget
        call dword ptr [setter]
        pop esi
    }
}

static bool UpdateVisiblePrimaryCultureRow(void* view)
{
    GameString displayString = {};
    GameString windowKey = {};
    GameString rowKey = {};
    displayString.capacity = 15;
    windowKey.capacity = 15;
    rowKey.capacity = 15;
    char* scratchBuffers = 0;
    char* combinedText = 0;
    char* cacheReadback = 0;
    char* widgetReadback = 0;
    void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY] = {};
    unsigned countryIndex = 0xFFFFFFFF;
    unsigned count = 0;
    void* country = 0;
    void* guiManager = 0;
    void* factsWindow = 0;
    void* rowWrapper = 0;
    void* textWidget = 0;
    bool cacheReadable = false;
    bool widgetReadable = false;
    bool verified = false;
    int stage = 0;

    __try
    {
        do
        {
            if (!view) break;
            scratchBuffers = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 32768u * 3u);
            if (!scratchBuffers) { stage = 13; break; }
            combinedText = scratchBuffers;
            cacheReadback = scratchBuffers + 32768u;
            widgetReadback = scratchBuffers + 65536u;
            countryIndex = *(unsigned*)((char*)view + 0x38C);
            country = CountryByIndex(countryIndex);
            if (!country) { stage = 1; break; }
            count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
            if (count < 2) { stage = 2; break; }
            if (!BuildPrimaryCultureDisplay(cultures, count, combinedText, 32768u))
            {
                stage = 3;
                break;
            }
            if (!AssignEngineString(&displayString, combinedText))
            {
                stage = 4;
                break;
            }

            guiManager = *(void**)((char*)view + 0x4C);
            if (!guiManager) { stage = 5; break; }
            if (!AssignEngineString(&windowKey, "diplomacy_country_facts"))
            {
                stage = 6;
                break;
            }
            factsWindow = FindNamedGuiChild(guiManager, &windowKey, 0x6C);
            if (!factsWindow) { stage = 7; break; }
            if (!AssignEngineString(&rowKey, "country_primary_cultures"))
            {
                stage = 8;
                break;
            }
            rowWrapper = FindNamedGuiChild(factsWindow, &rowKey, 0x3C);
            if (!rowWrapper) { stage = 9; break; }
            textWidget = *(void**)((char*)rowWrapper + 0xA0);
            if (!textWidget) { stage = 10; break; }

            if (!CopyEngineGameString((char*)rowWrapper + 0xDC, &displayString))
            {
                stage = 11;
                break;
            }
            SetDiplomacyTextBox(textWidget, &displayString);
            cacheReadable = ReadEngineStringSafe((char*)rowWrapper + 0xDC, cacheReadback, 32768u);
            widgetReadable = ReadEngineStringSafe((char*)textWidget + 0x150, widgetReadback, 32768u);
            verified = cacheReadable && widgetReadable &&
                strcmp(cacheReadback, combinedText) == 0 &&
                strcmp(widgetReadback, combinedText) == 0;
            stage = verified ? 0 : 12;
        } while (false);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        stage = (int)GetExceptionCode();
    }

    if (scratchBuffers) HeapFree(GetProcessHeap(), 0, scratchBuffers);
    DestroyTemporaryGameString(&rowKey);
    DestroyTemporaryGameString(&windowKey);
    DestroyTemporaryGameString(&displayString);
    return verified;
}

static void __stdcall DiplomacyPanelUpdateHook(void* view)
{
    if (g_originalDiplomacyPanelUpdate)
        g_originalDiplomacyPanelUpdate(view);
    if (g_primaryDisplayEnabled && view)
        UpdateVisiblePrimaryCultureRow(view);
}

static bool InstallPrimaryCultureDisplay()
{
    static const unsigned char expected[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
    void* original = 0;
    if (!StealToTrampoline(RVA_PRIMARY_ROW_PANEL_UPDATE, sizeof(expected),
            g_trampDiplomacyPanelUpdate, sizeof(g_trampDiplomacyPanelUpdate),
            expected, (void*)&DiplomacyPanelUpdateHook, &original,
            "MultiPrimaryCulture Diplomacy panel update"))
        return false;
    g_originalDiplomacyPanelUpdate = (tDiplomacyPanelUpdate)original;
    Log("MultiPrimaryCulture: visible primary-culture TextBox hook installed rva=0x%08X signature=55 8B EC 83 E4 F8",
        RVA_PRIMARY_ROW_PANEL_UPDATE);
    return true;
}
static void* __fastcall PrimaryCultureGuiCallbackHook(void* self, void* edx, void* arg1, void* descriptor)
{
    if (!g_originalPrimaryGuiCallback) return 0;

    char key[96] = {};
    if (!ReadGuiDescriptorKey(descriptor, key, sizeof(key), 0, 0, 0))
        return g_originalPrimaryGuiCallback(self, arg1, descriptor);
    bool primaryRow = strcmp(key, "country_primary_cultures") == 0;
    unsigned countryIndex = 0xFFFFFFFF;
    __try { if (self) countryIndex = *(unsigned*)((char*)self + 0x38C); }
    __except (EXCEPTION_EXECUTE_HANDLER) { countryIndex = 0xFFFFFFFE; }
    if (!g_primaryUiEnabled || !self || !primaryRow)
    {
        void* result = g_originalPrimaryGuiCallback(self, arg1, descriptor);
        (void)edx;
        return result;
    }

    void* country = CountryByIndex(countryIndex);
    if (!country)
    {
        void* result = g_originalPrimaryGuiCallback(self, arg1, descriptor);
        (void)edx;
        return result;
    }
    void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY] = {};
    unsigned count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
    if (count < 2)
    {
        void* result = g_originalPrimaryGuiCallback(self, arg1, descriptor);
        (void)edx;
        return result;
    }

    char* guiScratch = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 32768u * 2u);
    if (!guiScratch)
    {
        void* result = g_originalPrimaryGuiCallback(self, arg1, descriptor);
        (void)edx;
        return result;
    }
    char* combinedText = guiScratch;
    char* verifiedText = guiScratch + 32768u;
    if (!BuildPrimaryCultureDisplay(cultures, count, combinedText, 32768u))
    {
        HeapFree(GetProcessHeap(), 0, guiScratch);
        void* result = g_originalPrimaryGuiCallback(self, arg1, descriptor);
        (void)edx;
        return result;
    }

    void* result = 0;
    __try { result = g_originalPrimaryGuiCallback(self, arg1, descriptor); }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        HeapFree(GetProcessHeap(), 0, guiScratch);
        (void)edx;
        return 0;
    }
    if (!arg1 || result != arg1)
    {
        HeapFree(GetProcessHeap(), 0, guiScratch);
        (void)edx;
        return result;
    }

    GameString* outputText = (GameString*)((char*)arg1 + 0x1C);
    char nativeText[4096] = {};
    if (!ReadEngineStringSafe(outputText, nativeText, sizeof(nativeText)))
    {
        HeapFree(GetProcessHeap(), 0, guiScratch);
        (void)edx;
        return result;
    }

    bool assigned = false;
    __try { assigned = AssignEngineString(outputText, combinedText); }
    __except (EXCEPTION_EXECUTE_HANDLER) { assigned = false; }
    bool verifiedReadable = assigned && ReadEngineStringSafe(outputText, verifiedText, 32768u);
    bool verified = verifiedReadable && strcmp(verifiedText, combinedText) == 0;
    if (!verified)
    {
        __try { AssignEngineString(outputText, nativeText); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    HeapFree(GetProcessHeap(), 0, guiScratch);
    (void)edx;
    return result;
}

static void __fastcall ExecuteRemovePrimary(void* self, void*, void* context, int)
{
    EffectMeta* meta = FindEffect(self);
    if (!meta || !meta->cultureId[0] || !context) return;
    __try
    {
        void* country = CountryByIndex(*(unsigned*)((char*)context + OFF_CONTEXT_COUNTRY));
        void* culture = LookupCulture(meta->cultureId);
        if (!IsPrimaryCultureForCountry(country, culture))
        {
            ((void)0);
            return;
        }
        void* members[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country, members, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        void* replacement = 0;
        for (unsigned i = 0; i < count; ++i)
            if (members[i] != culture) { replacement = members[i]; break; }
        const bool lastPrimary = replacement == 0;
        if (lastPrimary)
        {
            replacement = NativeNullCulture();
            if (!replacement)
            {
                Log("MultiPrimaryCulture: CNullCulture unavailable while removing %s", meta->cultureId);
                return;
            }
        }
        if (!WritePrimaryFlag(country, REMOVED_PRIMARY_PREFIX, meta->cultureId, true))
        {
            Log("MultiPrimaryCulture: could not persist removal of %s", meta->cultureId);
            return;
        }
        // Native history parsing rejects CNullCulture as a named culture.
        // Country serialization omits it and restores it as the default.
        if (lastPrimary || culture == *(void**)((char*)country + OFF_COUNTRY_PRIMARY))
            SetCompatibilityPrimary(country, replacement, lastPrimary ? 0 : 1);
        RemoveCultureFromSet(country, culture);
        OrderCommit(country);
        *(unsigned char*)((char*)country + 0x94) = 1;
        RefreshNationalFocusCapacity(country);
        ((void)0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("MultiPrimaryCulture: exception removing %s", meta->cultureId);
    }
}

// Remember the native accepted-effect node so preview can safely account for
// preceding understood primary add/remove effects in the same block.
static void* LookupCultureGroup(const char* id)
{
    __try {
        char* manager = *(char**)(g_base + RVA_CULTURE_MAP);
        if (!manager || !id || !id[0]) return 0;
        void** begin = *(void***)(manager + 0x1C);
        void** end = *(void***)(manager + 0x20);
        if (!begin || !end || end < begin || end - begin > 8192) return 0;
        for (void** p = begin; p < end; ++p) {
            char name[96] = {};
            if (*p && ReadEngineStringSafe((char*)*p + 0x24, name, sizeof(name)) && strcmp(name, id) == 0) return *p;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 0;
}
struct AcceptedPreviewMeta { void* effect; void* node; void* group; };
static AcceptedPreviewMeta g_acceptedPreviews[MAX_EFFECTS];
static unsigned g_acceptedPreviewCount = 0;
static AcceptedPreviewMeta* FindAcceptedPreview(void* effect)
{
    for (unsigned i = g_acceptedPreviewCount; i > 0; --i)
        if (g_acceptedPreviews[i-1].effect == effect) return &g_acceptedPreviews[i-1];
    return 0;
}
bool CaptureAcceptedPrimaryPreview(void* self, void* edx, void* context, int keyId,
    tCoreEffectFactory originalFactory)
{
    if (keyId != 0x28F || !self || !context || !originalFactory) return false;
    char value[96] = {};
    bool readable = ReadBoundedText((const char*)context + 0x22C, value, sizeof(value)) && IsValidCultureId(value);
    void* group = 0;
    __try {
        if (readable && strcmp(value, "union") != 0 && !LookupCulture(value)) group = LookupCultureGroup(value);
    } __except (EXCEPTION_EXECUTE_HANDLER) { group = 0; }
    void* previous = *(void**)((char*)self + 0x0C);
    originalFactory(self, edx, context, keyId);
    __try
    {
        void* node = *(void**)((char*)self + 0x0C);
        void* effect = node && node != previous ? *(void**)node : 0;
        if (effect && g_acceptedPreviewCount < MAX_EFFECTS)
        {
            g_acceptedPreviews[g_acceptedPreviewCount].effect = effect;
            g_acceptedPreviews[g_acceptedPreviewCount].node = node;
            g_acceptedPreviews[g_acceptedPreviewCount++].group = group;
            if (group) ((void)0);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("PrimaryAccepted: preview metadata exception"); }
    return true;
}
static bool PredictAcceptedPrimary(void* effect, uintptr_t contextArg, bool* isPrimary)
{
    __try
    {
        AcceptedPreviewMeta* meta = FindAcceptedPreview(effect);
        if (!meta || !meta->node || !contextArg || !isPrimary || *(unsigned char*)((char*)effect + 0x24)) return false;
        void* culture = *(void**)((char*)effect + 0x20);
        unsigned index = *(unsigned*)((char*)contextArg + OFF_CONTEXT_COUNTRY);
        void* country = index ? CountryByIndex(index) : 0;
        if (!country || !culture) return false;
        void* node = *(void**)((char*)meta->node + 4);
        for (unsigned guard = 0; node && guard < 8192; ++guard)
        {
            void* previous = *(void**)node;
            if (!previous) return false;
            EffectMeta* removed = FindEffect(previous);
            if (removed)
            {
                if (LookupCulture(removed->cultureId) == culture) { *isPrimary = false; return true; }
            }
            else if (*(DWORD*)previous == g_base + 0xA2BA00)
            {
                if (*(unsigned char*)((char*)previous + 0x1C) || *(unsigned char*)((char*)previous + 0x1D)) return false;
                if (*(void**)((char*)previous + 0x20) == culture) { *isPrimary = true; return true; }
            }
            else if (!FindAcceptedPreview(previous)) return false;
            node = *(void**)((char*)node + 4);
        }
        if (node) return false;
        *isPrimary = IsPrimaryCultureForCountry(country, culture);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// union: every distinct group of the current primary set, independently of
// whether that group has a union country tag. Explicit cultures stay native.
static int SnapshotPrimaryGroups(void* country, void** primary, unsigned* primaryCount,
    void** groups, unsigned* groupCount)
{
    if (!country || !primary || !primaryCount || !groups || !groupCount) return -1;
    unsigned n = CopyPrimarySet(country, primary, MAX_PRIMARY_CULTURES_PER_COUNTRY);
    unsigned g = 0;
    for (unsigned i = 0; i < n; ++i)
    {
        char* group = primary[i] ? *(char**)((char*)primary[i] + 0x50) : 0;
        if (!group) return -1;
        bool duplicate = false;
        for (unsigned j = 0; j < g; ++j) if (groups[j] == group) { duplicate = true; break; }
        if (!duplicate) groups[g++] = group;
    }
    *primaryCount = n; *groupCount = g;
    return 0;
}
static void InsertAcceptedUnionCulture(void* country, void* culture)
{
    DWORD fn = g_base + 0x122310;
    __asm {
        push esi
        mov esi, country
        push culture
        call fn
        pop esi
    }
}
static int ApplyAcceptedGroups(void* scope, void* selectedGroup)
{
    static const unsigned limit = 8192;
    void** pending = 0;
    int result = -1;
    __try
    {
        if (!scope) return -1;
        unsigned index = *(unsigned*)((char*)scope + OFF_CONTEXT_COUNTRY);
        void* country = index ? CountryByIndex(index) : 0;
        if (!country) return -1;
        void* primary[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        void* groups[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned primaryCount = 0, groupCount = 0, count = 0;
        if (SnapshotPrimaryGroups(country, primary, &primaryCount, groups, &groupCount) < 0) return -1;
        if (selectedGroup) { groups[0] = selectedGroup; groupCount = 1; }
        pending = (void**)HeapAlloc(GetProcessHeap(), 0, limit * sizeof(void*));
        if (!pending) return -1;
        for (unsigned i = 0; i < groupCount; ++i)
        {
            void* node = *(void**)((char*)groups[i] + 8);
            unsigned visited = 0;
            while (node)
            {
                if (++visited > limit) __leave;
                void* culture = *(void**)node;
                if (!culture) __leave;
                bool skip = false;
                for (unsigned j = 0; j < primaryCount; ++j)
                    if (primary[j] == culture) { skip = true; break; }
                if (!skip)
                {
                    for (unsigned j = 0; j < count; ++j)
                        if (pending[j] == culture) { skip = true; break; }
                    if (!skip)
                    {
                        if (count >= limit) __leave;
                        pending[count++] = culture;
                    }
                }
                node = *(void**)((char*)node + 8);
            }
        }
        // Complete and validate enumeration before making any insertions.
        for (unsigned i = 0; i < count; ++i) InsertAcceptedUnionCulture(country, pending[i]);
        result = 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { result = -1; }
    if (pending) HeapFree(GetProcessHeap(), 0, pending);
    return result;
}
typedef void (__thiscall* tAcceptedUnionExecute)(void*, void*, int);
static tAcceptedUnionExecute g_nativeAcceptedUnionExecute;
static bool g_acceptedUnionGroupsEnabled = false;
__declspec(align(16)) static unsigned char g_acceptedUnionExecuteCode[32];
static void __fastcall AcceptedUnionExecute(void* self, void*, void* scope, int extra)
{
    AcceptedPreviewMeta* meta = self ? FindAcceptedPreview(self) : 0;
    void* selectedGroup = meta ? meta->group : 0;
    if (!self || (!selectedGroup && !*((unsigned char*)self + 0x24)))
    {
        g_nativeAcceptedUnionExecute(self, scope, extra);
        return;
    }
    if (ApplyAcceptedGroups(scope, selectedGroup) < 0)
        Log("AcceptedUnion: group enumeration failed; effect may be incomplete");
}
static bool BuildAcceptedUnionTooltip(void* self, void* out, uintptr_t contextArg)
{
    char* buffer = 0;
    bool result = false;
    __try
    {
        if (!g_acceptedUnionGroupsEnabled || !self || !out || !contextArg) return false;
        AcceptedPreviewMeta* meta = FindAcceptedPreview(self);
        void* selectedGroup = meta ? meta->group : 0;
        if (!selectedGroup && !*((unsigned char*)self + 0x24)) return false;
        unsigned index = *(unsigned*)((char*)contextArg + OFF_CONTEXT_COUNTRY);
        void* country = index ? CountryByIndex(index) : 0;
        if (!country) return false;
        void* primary[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        void* groups[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned primaryCount = 0, groupCount = 0;
        if (SnapshotPrimaryGroups(country, primary, &primaryCount, groups, &groupCount) < 0) return false;
        if (selectedGroup) { groups[0] = selectedGroup; groupCount = 1; }
        buffer = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 32768);
        if (!buffer) return false;
        size_t used = 0;
        for (unsigned i = 0; i < groupCount; ++i)
        {
            char name[1024] = {}, line[4096] = {};
            if (!ReadEngineStringSafe((char*)groups[i] + 0x40, name, sizeof(name)) || !name[0]) __leave;
            if (!CoreFormatLocalizationToBuffer("ADD_ACCEPTED_CULTURE", "CULTURE", name,
                "CORE_UNUSED", "", line, sizeof(line)) || !line[0]) __leave;
            size_t len = strlen(line);
            if (used + len + 2 >= 32768) __leave;
            if (used && buffer[used - 1] != '\n') buffer[used++] = '\n';
            memcpy(buffer + used, line, len); used += len; buffer[used] = 0;
        }
        result = AssignEngineString(out, buffer);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { result = false; }
    if (buffer) HeapFree(GetProcessHeap(), 0, buffer);
    return result;
}
static bool InstallAcceptedUnionGroups()
{
    static const unsigned char expected[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x83,0xEC,0x0C,0x80,0x79,0x24,0x00};
    if (memcmp((void*)(g_base + 0x493490), expected, sizeof(expected)))
    {
        Log("AcceptedUnion: executor signature mismatch");
        return false;
    }
    void* original = 0;
    bool ok = StealToTrampoline(0x493490, 6, g_acceptedUnionExecuteCode,
        sizeof(g_acceptedUnionExecuteCode), expected, (void*)&AcceptedUnionExecute,
        &original, "AcceptedUnion/execute");
    g_nativeAcceptedUnionExecute = (tAcceptedUnionExecute)original;
    g_acceptedUnionGroupsEnabled = ok;
    Log("AcceptedUnion: all primary groups=%d", ok ? 1 : 0);
    return ok;
}
typedef void* (__thiscall* tAcceptedTooltip)(void*, void*, uintptr_t, uintptr_t, uintptr_t,
    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static tAcceptedTooltip g_nativeAcceptedTooltip;
__declspec(align(16)) static unsigned char g_acceptedTooltipCode[32];
static void* __fastcall AcceptedPrimaryTooltip(void* self, void*, void* out,
    uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5,
    uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9)
{
    void* result = g_nativeAcceptedTooltip(self, out, a1,a2,a3,a4,a5,a6,a7,a8,a9);
    if (BuildAcceptedUnionTooltip(self, out, a1)) return result;
    bool primary = false;
    if (out && PredictAcceptedPrimary(self, a1, &primary) && primary)
        __try { AssignEngineString(out, ""); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return result;
}
static bool InstallAcceptedPrimaryTooltip()
{
    static const unsigned char expected[] = {0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    unsigned char* site = (unsigned char*)(g_base + 0x493570);
    DWORD handler = 0; memcpy(&handler, site + sizeof(expected), sizeof(handler));
    if (memcmp(site, expected, sizeof(expected)) || handler != g_base + 0x768F17)
    {
        Log("PrimaryAccepted: tooltip signature mismatch handler=%08X", handler);
        return false;
    }
    void* original = 0;
    bool ok = StealToTrampoline(0x493570, 5, g_acceptedTooltipCode, sizeof(g_acceptedTooltipCode), expected,
        (void*)&AcceptedPrimaryTooltip, &original, "PrimaryAccepted/tooltip");
    g_nativeAcceptedTooltip = (tAcceptedTooltip)original;
    Log("PrimaryAccepted: tooltip=%d", ok ? 1 : 0);
    return ok;
}
// Inspect only preceding siblings whose primary-set effects are understood.
// Unknown effect types or indirect culture selectors retain the original text.
static bool TryPredictRemoveTooltip(EffectMeta* meta, uintptr_t contextArg, bool* applies)
{
    if (!meta || !meta->node || !contextArg || !applies) return false;
    __try
    {
        unsigned index = *(unsigned*)((char*)contextArg + OFF_CONTEXT_COUNTRY);
        void* country = index ? CountryByIndex(index) : 0;
        void* culture = LookupCulture(meta->cultureId);
        if (!country || !culture) return false;
        void* node = *(void**)((char*)meta->node + 4);
        for (unsigned guard = 0; node && guard < 8192; ++guard)
        {
            void* effect = *(void**)node;
            if (!effect) return false;
            EffectMeta* earlier = FindEffect(effect);
            if (earlier)
            {
                if (_stricmp(earlier->cultureId, meta->cultureId) == 0)
                {
                    *applies = false;
                    return true;
                }
            }
            else if (*(DWORD*)effect == g_base + 0xA2BA00)
            {
                if (*(unsigned char*)((char*)effect + 0x1C) ||
                    *(unsigned char*)((char*)effect + 0x1D)) return false;
                void* added = *(void**)((char*)effect + 0x20);
                if (!added) return false;
                if (added == culture)
                {
                    *applies = true;
                    return true;
                }
            }
            else return false;
            node = *(void**)((char*)node + 4);
        }
        if (node) return false;
        *applies = IsPrimaryCultureForCountry(country, culture);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void* __fastcall TooltipRemovePrimary(void* self, void*, void* out,
    uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5,
    uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9, uintptr_t a10)
{
    // The stock formatter initializes out and destroys the by-value
    // engine string among the stack arguments. It returns with ret 0x2C.
    void* result = ((tEffectTooltip)(g_base + 0x47A6C0))(self, out,
        a1, a2, a3, a4, a5, a6, a7, a8, a9, a10);
    EffectMeta* meta = FindEffect(self);
    if (!meta || !out) return result;
    __try
    {
        if (!meta->cultureId[0])
        {
            AssignEngineString(out, "");
            return result;
        }
        bool applies = true;
        if (TryPredictRemoveTooltip(meta, a1, &applies) && !applies)
        {
            AssignEngineString(out, "");
            return result;
        }        char cultureName[128];
        if (!CoreLocalizeKeyToBuffer(meta->cultureId, cultureName, sizeof(cultureName)) || !cultureName[0])
            strcpy_s(cultureName, meta->cultureId);
        char line[512];
        if (!CoreFormatLocalizationToBuffer("REMOVE_PRIMARY_CULTURE_EFFECT",
                "CULTURE", cultureName, "CORE_UNUSED", "", line, sizeof(line)) ||
            strcmp(line, "REMOVE_PRIMARY_CULTURE_EFFECT") == 0)
            _snprintf_s(line, sizeof(line), _TRUNCATE, "%s will be removed from primary cultures", cultureName);
        AssignEngineString(out, line);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("MultiPrimaryCulture: exception formatting remove_primary_culture");
    }
    return result;
}

static bool InstallPrimaryCultureHistoryParser()
{
    static const unsigned char expectedCallback[5] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
    void* original = 0;

    if (!StealToTrampoline(RVA_COUNTRY_HISTORY_CALLBACK, sizeof(expectedCallback),
            g_trampCountryHistoryCallback, sizeof(g_trampCountryHistoryCallback),
            expectedCallback, (void*)&CountryHistoryCallbackHook, &original,
            "MultiPrimaryCulture CCountryHistory callback"))
        return false;

    g_originalCountryHistoryCallback = (tCountryHistoryCallback)original;
    Log("MultiPrimaryCulture: CCountryHistory repeated primary_culture callback installed rva=0x%08X rawCultureTextOffset=0x22C",
        RVA_COUNTRY_HISTORY_CALLBACK);
    return true;
}
static bool InstallPrimaryCultureGui()
{
    void** slot = (void**)(g_base + RVA_PRIMARY_GUI_CALLBACK_TABLE);

    if (*slot != (void*)(g_base + RVA_PRIMARY_GUI_CALLBACK))
    {
        Log("MultiPrimaryCulture: Diplomacy primary-row callback mismatch (%p); UI hook not installed", *slot);
        return false;
    }

    void* originalCallback = 0;
    if (!PatchSlot(RVA_PRIMARY_GUI_CALLBACK_TABLE, 0,
            (void*)&PrimaryCultureGuiCallbackHook, &originalCallback) ||
        originalCallback != (void*)(g_base + RVA_PRIMARY_GUI_CALLBACK))
    {
        Log("MultiPrimaryCulture: failed to install Diplomacy primary-row callback");
        return false;
    }
    g_originalPrimaryGuiCallback = (tPrimaryGuiCallback)originalCallback;
    Log("MultiPrimaryCulture: Diplomacy primary-culture row hook installed (scoped culture-text proxy)");
    return true;
}

bool CaptureMultiPrimaryCultureEffect(void* self, void* edx, void* context, int keyId,
    tCoreEffectFactory originalFactory)
{
    if (!context || !g_removePrimaryReady ||
        _stricmp((const char*)context + OFF_PARSER_KEY_TEXT, "remove_primary_culture") != 0)
        return false;
    if (!self || !originalFactory) return true;
    if (g_effectCount >= MAX_EFFECTS)
    {
        Log("MultiPrimaryCulture: remove_primary_culture effect table full");
        return true;
    }

    void* previousTail = *(void**)((char*)self + 0x0C);
    originalFactory(self, edx, context, TOKEN_SET_COUNTRY_FLAG);
    void* node = *(void**)((char*)self + 0x0C);
    void* effect = node && node != previousTail ? *(void**)node : 0;
    if (!effect)
    {
        Log("MultiPrimaryCulture: remove factory did not append an effect key=%X", keyId);
        return true;
    }

    void** nativeVtable = *(void***)effect;
    void** setFlagVtable = (void**)(g_base + 0xA2AC88);
    void** clearFlagVtable = (void**)(g_base + 0xA2ACC0);
    // Both flag carriers have the same object layout and tooltip ABI.
    // The delegate slots are replaced below, so existing hooks in those
    // slots do not disqualify an otherwise recognized carrier.
    bool knownCarrier = nativeVtable == setFlagVtable || nativeVtable == clearFlagVtable;
    if (!knownCarrier && nativeVtable)
    {
        knownCarrier = nativeVtable[0] == (void*)(g_base + 0x47A330) &&
                       nativeVtable[3] == (void*)(g_base + 0x5A2A90);
    }
    if (!knownCarrier)
    {
        Log("MultiPrimaryCulture: unknown remove carrier key=%X self=%p tail=%p oldTail=%p effect=%p vtable=%p expected=%p",
            keyId, self, node, previousTail, effect, nativeVtable, setFlagVtable);
        return true;
    }

    EffectMeta* meta = &g_effects[g_effectCount];
    memset(meta, 0, sizeof(*meta));
    meta->effect = effect;
    meta->node = node;
    if (!ReadEngineString((char*)effect + OFF_EFFECT_FLAG_NAME, meta->cultureId, sizeof(meta->cultureId)) ||
        !IsValidCultureId(meta->cultureId) || !LookupCulture(meta->cultureId))
    {
        Log("MultiPrimaryCulture: invalid culture in remove_primary_culture");
        meta->cultureId[0] = 0;
    }

    meta->vtable[0] = nativeVtable[-1];
    memcpy(&meta->vtable[1], nativeVtable, sizeof(void*) * EFFECT_VTABLE_SLOTS);
    meta->vtable[1 + EFFECT_EXECUTE_SLOT] = (void*)&ExecuteRemovePrimary;
    meta->vtable[1 + EFFECT_TOOLTIP_SLOT] = (void*)&TooltipRemovePrimary;
    *(void***)effect = &meta->vtable[1];
    ++g_effectCount;
    ((void)0);
    return true;
}

// 3.04 (62D48C20...): intercept only the owner-relative POP comparison.
// The engine has already selected EDX=owner, ESI=POP. It compares CL
// with trigger+1C after this block, preserving both yes and no.
static void* g_afterPopTest;
static void* g_nativePopTest;
static unsigned char g_popTestCode[32];
static bool g_popTestInstalled;

__declspec(naked) static void TestPopPrimary()
{
    __asm {
        mov eax, [edx+0E64h]
        cmp eax, [esi+6Ch]
        je scalarMatch
        push dword ptr [esi+6Ch]
        push edx
        call IsAdditionalPrimaryCulture
        add esp, 8
        mov cl, al
        jmp dword ptr [g_afterPopTest]
    scalarMatch:
        jmp dword ptr [g_nativePopTest]
    }
}

// Both the concrete POP and the empty-scope description can print the
// owner's primary name. Construct the same temporary as 00974C50 using
// the game allocator. Native code copies and destroys it at the join.
static GameString* __cdecl MakePrimaryDescription(void* country, GameString* out)
{
    void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
    unsigned count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
    if (count < 2) return 0;
    unsigned capacity = count * 258;
    char* names = (char*)HeapAlloc(GetProcessHeap(), 0, capacity);
    if (!names) return 0;
    bool ok = BuildPrimaryCultureDisplay(cultures, count, names, capacity);
    if (ok)
    {
        memset(out, 0, sizeof(*out));
        out->capacity = 15;
        ok = AssignEngineString(out, names);
    }
    HeapFree(GetProcessHeap(), 0, names);
    return ok ? out : 0;
}

struct PrimaryDescriptionSite
{
    void* native;
    void* resume;
    unsigned char code[32];
};
static PrimaryDescriptionSite g_popDesc, g_scopeDesc;

__declspec(naked) static void PrimaryDescriptionCommon()
{
    __asm {
        // EDX points at the site, EAX is the resolved country.
        lea ecx, [esp+64h]
        push edx
        push eax
        push ecx
        push eax
        call MakePrimaryDescription
        add esp, 8
        pop ecx
        pop edx
        test eax, eax
        jz single
        mov esi, eax
        jmp dword ptr [edx+4]
    single:
        mov eax, ecx
        jmp dword ptr [edx]
    }
}
__declspec(naked) static void PopDescription()
{
    __asm {
        lea edx, g_popDesc
        jmp PrimaryDescriptionCommon
    }
}
__declspec(naked) static void ScopeDescription()
{
    __asm {
        lea edx, g_scopeDesc
        jmp PrimaryDescriptionCommon
    }
}

static bool InstallDescription(DWORD rva, PrimaryDescriptionSite& site, void* hook)
{
    unsigned char expected[16] = {0x8B,0x80,0x64,0x0E,0,0,0x50,0x8D,0x74,0x24,0x68,0xE8};
    DWORD displacement = 0x574C50 - (rva + sizeof(expected));
    memcpy(expected + 12, &displacement, 4);
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected))) return false;
    site.resume = (void*)(g_base + rva + sizeof(expected));
    // Only steal the first MOV. The relative CALL stays at its original VA.
    return StealToTrampoline(rva, 6, site.code, sizeof(site.code), expected,
        hook, &site.native, "MultiPrimaryCulture trigger description");
}

static bool InstallPrimaryPopTest()
{
    static const DWORD rva = 0x4F86BB;
    static const unsigned char expected[] = {
        0x8B,0x82,0x64,0x0E,0,0,0x3B,0x46,0x6C,0x0F,0x94,0xC1,
        0x33,0xC0,0x3A,0x4B,0x1C,0x0F,0x94,0xC0 };
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected))) return false;
    g_afterPopTest = (void*)(g_base + rva + 12);
    if (!StealToTrampoline(rva, 12, g_popTestCode, sizeof(g_popTestCode), expected,
        (void*)&TestPopPrimary, &g_nativePopTest, "MultiPrimaryCulture POP trigger"))
        return false;
    bool pop = InstallDescription(0x4F89BE, g_popDesc, (void*)&PopDescription);
    bool scope = InstallDescription(0x4F8C1D, g_scopeDesc, (void*)&ScopeDescription);
    Log("MultiPrimaryCulture: POP is_primary_culture installed; descriptions pop=%d scope=%d", pop, scope);
    return true;
}

// Victoria II 3.04, 62D48C20... . Preserve the engine's scope priority.
// A nested location/any_core changes current fields but keeps the saved
// scope at +24. The saved POP must not be reduced to its owner in that case.
struct PrimaryScope
{
    DWORD header[3];
    unsigned country;
    int province;
    void* object;
    int stateProvince;
    DWORD unused[2];
    PrimaryScope* saved;
};
static_assert(offsetof(PrimaryScope, saved) == 0x24, "Win32 scope layout");

static char* ScopeProvince(int id)
{
    char* world = *(char**)(g_base + 0xE588E8);
    if (!world || id <= 0) return 0;
    char** begin = *(char***)(world + 0xACC);
    char** end = *(char***)(world + 0xAD0);
    if (!begin || !end || end <= begin || id >= end - begin) return 0;
    return begin[id];
}

static char* ScopePop(const PrimaryScope* scope)
{
    if (!scope->object) return 0;
    void** table = *(void***)scope->object;
    typedef bool (__thiscall* IsPop)(void*);
    return table && table[8] && ((IsPop)table[8])(scope->object)
        ? (char*)scope->object : 0;
}

// FUN_008A8DC0 resolves THIS in country, province, POP, state order.
static void* SavedCountry(const PrimaryScope* saved)
{
    if (saved->country) return CountryByIndex(saved->country);
    char* province = 0;
    if (saved->province > 0) province = ScopeProvince(saved->province);
    else if (char* pop = ScopePop(saved))
        province = *(char**)(pop + OFF_POP_PROVINCE);
    else province = ScopeProvince(saved->stateProvince);
    unsigned owner = province ? *(unsigned*)(province + OFF_PROVINCE_OWNER) : 0;
    return owner ? CountryByIndex(owner) : 0;
}

// Expand only reference-valued CPrimaryCultureEffect. Literal effects use the native path.
typedef void (__thiscall* tPrimaryReferenceExecute)(void*, void*, int);
static tPrimaryReferenceExecute g_primaryReferenceExecute;
static tAcceptedTooltip g_primaryReferenceTooltip;
static bool g_primaryReferenceEnabled = false;
__declspec(align(16)) static unsigned char g_primaryReferenceExecCode[32], g_primaryReferenceTextCode[32];
static unsigned SnapshotReferencePrimaries(void* effect, const PrimaryScope* scope, void** cultures)
{
    __try {
        if (!effect || !scope || !cultures) return 0;
        const unsigned char* e = (const unsigned char*)effect;
        void* source = 0;
        if (e[0x1C]) source = scope->saved ? SavedCountry(scope->saved) : 0;
        else if (e[0x1D]) {
            unsigned index = *(const unsigned*)((const char*)scope + 0x30);
            source = index ? CountryByIndex(index) : 0;
        } else return 0;
        if (!source) return 0;
        unsigned n = CopyPrimarySet(source, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        if (!g_orderSyncActive) {
            void* scalar = *(void**)((char*)source + OFF_COUNTRY_PRIMARY);
            for (unsigned i=0; i<n; ++i) if (cultures[i] == scalar) {
                void* last = cultures[n-1]; cultures[n-1] = scalar; cultures[i] = last; break;
            }
        }

        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
static void __fastcall PrimaryReferenceExecute(void* self, void*, void* scope, int extra)
{
    void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
    unsigned n = SnapshotReferencePrimaries(self, (const PrimaryScope*)scope, cultures);
    if (!n) { g_primaryReferenceExecute(self, scope, extra); return; }
    unsigned char effect[0x24];
    memcpy(effect, self, sizeof(effect));
    effect[0x1C] = effect[0x1D] = 0;
    for (unsigned i=0; i<n; ++i) {
        *(void**)(effect+0x20) = cultures[i];
        g_primaryReferenceExecute(effect, scope, extra);
    }
}
static void* __fastcall PrimaryReferenceTooltip(void* self, void*, void* out,
    uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5,
    uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9)
{
    void* result = g_primaryReferenceTooltip(self,out,a1,a2,a3,a4,a5,a6,a7,a8,a9);
    if (!g_primaryReferenceEnabled || !out) return result;
    void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
    unsigned n = SnapshotReferencePrimaries(self,(const PrimaryScope*)a1,cultures);
    if (n < 2) return result;
    char* buffer = (char*)HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,32768);
    if (!buffer) return result;
    __try {
        unsigned char effect[0x24]; memcpy(effect,self,sizeof(effect));
        effect[0x1C] = effect[0x1D] = 0;
        size_t used=0; bool good=true;
        for (unsigned i=0; i<n; ++i) {
            *(void**)(effect+0x20)=cultures[i];
            GameString line = {};
            g_primaryReferenceTooltip(effect,&line,a1,a2,a3,a4,a5,a6,a7,a8,a9);
            char text[8192] = {};
            bool readable = ReadEngineStringSafe(&line,text,sizeof(text));
            CoreFreeGameString(&line);
            size_t len = strlen(text);
            if (!readable || !len || used + len + 2 >= 32768) { good=false; break; }
            if (used && buffer[used-1] != '\n') buffer[used++]='\n';
            memcpy(buffer+used,text,len); used+=len; buffer[used]=0;
        }
        if (good) AssignEngineString(out,buffer);
    } __except (EXCEPTION_EXECUTE_HANDLER) { }
    HeapFree(GetProcessHeap(),0,buffer);
    return result;
}
static bool InstallPrimaryReferenceEffects()
{
    const DWORD execRva=0x493A10, textRva=0x493A50;
    static const unsigned char execSig[]={0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x83,0xEC,0x08};
    static const unsigned char textSig[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    unsigned char* text=(unsigned char*)(g_base+textRva); DWORD handler=0;
    memcpy(&handler,text+sizeof(textSig),sizeof(handler));
    if (memcmp((void*)(g_base+execRva),execSig,sizeof(execSig)) ||
        memcmp(text,textSig,sizeof(textSig)) || handler != g_base+0x790B3D) {
        Log("PrimaryReferenceEffects: signature mismatch"); return false;
    }
    void* original=0;
    if (!StealToTrampoline(textRva,5,g_primaryReferenceTextCode,sizeof(g_primaryReferenceTextCode),textSig,
        (void*)&PrimaryReferenceTooltip,&original,"PrimaryReferenceEffects/tooltip")) return false;
    g_primaryReferenceTooltip=(tAcceptedTooltip)original; original=0;
    if (!StealToTrampoline(execRva,6,g_primaryReferenceExecCode,sizeof(g_primaryReferenceExecCode),execSig,
        (void*)&PrimaryReferenceExecute,&original,"PrimaryReferenceEffects/execute")) {
        DWORD old=0; void* site=(void*)(g_base+textRva);
        if (VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old)) {
            memcpy(site,textSig,5); DWORD ignored; VirtualProtect(site,5,old,&ignored);
            FlushInstructionCache(GetCurrentProcess(),site,5);
        } else Log("PrimaryReferenceEffects: tooltip rollback failed");
        return false;
    }
    g_primaryReferenceExecute=(tPrimaryReferenceExecute)original;
    g_primaryReferenceEnabled=true;
    Log("PrimaryReferenceEffects: executor and tooltip installed");
    return true;
}
static bool SharePrimary(void* left, void* right)
{
    if (!left || !right) return false;
    // Snapshot one side before looking up the other. Never nest set locks.
    void* members[MAX_PRIMARY_CULTURES_PER_COUNTRY];
    unsigned n = CopyPrimarySet(left, members, MAX_PRIMARY_CULTURES_PER_COUNTRY);
    for (unsigned i = 0; i < n; ++i)
        if (IsPrimaryCultureForCountry(left, members[i]) &&
            IsPrimaryCultureForCountry(right, members[i])) return true;
    return false;
}

static void* g_dominantCulture;
static void* DominantCulture(char* demographics)
{
    // FUN_009692C0 takes its demographic accumulator in EAX.
    void* result;
    __asm {
        mov eax, demographics
        call dword ptr [g_dominantCulture]
        mov result, eax
    }
    return result;
}

static BOOL __stdcall EvaluatePrimaryThis(const PrimaryScope* current)
{
    if (!current || !current->saved) return FALSE;
    const PrimaryScope* saved = current->saved;
    if (current->country)
    {
        void* country = CountryByIndex(current->country);
        if (!country) return FALSE;
        if (char* pop = ScopePop(saved))
        {
            void* culture = *(void**)(pop + OFF_POP_CULTURE);
            const bool result = IsPrimaryCultureForCountry(country, culture);
            return result;
        }
        return SharePrimary(country, SavedCountry(saved));
    }

    void* target = SavedCountry(saved);
    if (!target) return FALSE;
    void* culture = 0;
    if (current->stateProvince > 0)
    {
        char* anchor = ScopeProvince(current->stateProvince);
        char* state = anchor ? *(char**)(anchor + 0x188) : 0;
        if (!state) return FALSE;
        culture = DominantCulture(state + 0xC8);
    }
    else if (current->province > 0)
    {
        char* province = ScopeProvince(current->province);
        if (!province) return FALSE;
        culture = DominantCulture(province + 0x1A8);
    }
    else
    {
        // Province any_pop effects can mark the cleared province as -1.
        char* pop = ScopePop(current);
        if (!pop) return FALSE;
        culture = *(void**)(pop + OFF_POP_CULTURE);
    }
    // THIS is a positive comparison. The native NOT trigger negates it.
    return IsPrimaryCultureForCountry(target, culture);
}

static void* g_nativePrimaryEvaluator;
static unsigned char g_primaryEntryCode[32];
static bool g_thisInstalled;

__declspec(naked) static void DispatchPrimary()
{
    __asm {
        cmp byte ptr [ecx+18h], 0
        jne useThis
        jmp dword ptr [g_nativePrimaryEvaluator]
    useThis:
        // __thiscall and __stdcall both pop the sole stack argument.
        jmp EvaluatePrimaryThis
    }
}

static PrimaryDescriptionSite g_thisPopDesc, g_thisCountryDesc;
__declspec(naked) static void ThisPopDescription()
{
    __asm {
        lea edx, g_thisPopDesc
        jmp PrimaryDescriptionCommon
    }
}

__declspec(naked) static void ThisCountryDescription()
{
    __asm {
        // Native MOV at 008F87E7 executes after PUSH EDI.
        mov [esp+1Ch], ecx
        lea eax, [esp+64h]
        push ecx
        push eax
        push edi
        call MakePrimaryDescription
        add esp, 8
        pop ecx
        test eax, eax
        jz singleName
        mov esi, eax
        jmp dword ptr [g_thisCountryDesc+4]
    singleName:
        jmp dword ptr [g_thisCountryDesc]
    }
}

static bool InstallThisCountryDescription()
{
    static const unsigned char expected[] = {
        0x8B,0xBF,0x64,0x0E,0,0,0x57,0x8D,0x74,0x24,0x68,
        0x89,0x4C,0x24,0x20,0xE8,0x60,0xC4,0x07,0 };
    const DWORD rva = 0x4F87DC;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected))) return false;
    g_thisCountryDesc.resume = (void*)(g_base + rva + sizeof(expected));
    return StealToTrampoline(rva, 6, g_thisCountryDesc.code, sizeof(g_thisCountryDesc.code),
        expected, (void*)&ThisCountryDescription, &g_thisCountryDesc.native,
        "MultiPrimaryCulture THIS country description");
}

// any_pop can describe the limit before a concrete POP is selected.
// In this branch country, state and province have already been ruled out.
static void* __stdcall PreviewThisCountry(const PrimaryScope* context)
{
    if (!context || !context->saved || ScopePop(context)) return 0;
    void* country = SavedCountry(context->saved);
    return country && *(void**)((char*)country + OFF_COUNTRY_PRIMARY) ? country : 0;
}

static void* g_nativeThisPreview;
static void* g_thisNameSite;
static unsigned char g_thisPreviewCode[32];
__declspec(naked) static void ThisPreview()
{
    __asm {
        push edi
        call PreviewThisCountry
        test eax, eax
        jz nativePreview
        jmp dword ptr [g_thisNameSite]
    nativePreview:
        jmp dword ptr [g_nativeThisPreview]
    }
}

static bool InstallThisPreview()
{
    static const unsigned char expected[] = {
        0x8B,0x4F,0x14,0x8B,0x01,0x8B,0x50,0x20,0xFF,0xD2,0x84,0xC0,0x74,0x53 };
    const DWORD rva = 0x4F88C6;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected))) return false;
    g_thisNameSite = (void*)(g_base + 0x4F88F2);
    return StealToTrampoline(rva, 5, g_thisPreviewCode, sizeof(g_thisPreviewCode),
        expected, (void*)&ThisPreview, &g_nativeThisPreview, "MultiPrimaryCulture THIS preview");
}

static bool MatchDominantReader(const void* reader, DWORD imageBase)
{
    // HIGHLOW at RVA 5692C3 relocates the absolute operand of MOV EBX,[addr].
    unsigned char expected[] = {
        0x53,0x8B,0x1D,0,0,0,0,0x56,0x57,0x8B,0x78,0x48 };
    const DWORD countAddress = imageBase + 0xE58A20;
    memcpy(expected + 3, &countAddress, sizeof(countAddress));
    return memcmp(reader, expected, sizeof(expected)) == 0;
}

static bool InstallPrimaryThis()
{
    static const unsigned char entry[] = {
        0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x83,0xEC,0x1C,0x53,0x8B,0xD9,
        0x80,0x7B,0x18,0,0x56,0x57,0x0F,0x84,0xA0,0x01,0,0 };
    const DWORD rva = 0x4F84D0;
    void* reader = (void*)(g_base + 0x5692C0);
    bool slotOk = *(DWORD*)(g_base + 0xA31E18) == g_base + rva;
    bool entryOk = memcmp((void*)(g_base + rva), entry, sizeof(entry)) == 0;
    bool readerOk = MatchDominantReader(reader, g_base);
    if (!slotOk || !entryOk || !readerOk)
    {
        Log("MultiPrimaryCulture: THIS guard mismatch base=%08X slot=%d entry=%d reader=%d",
            g_base, slotOk, entryOk, readerOk);
        return false;
    }
    g_dominantCulture = reader;
    if (!StealToTrampoline(rva, 6, g_primaryEntryCode, sizeof(g_primaryEntryCode),
        entry, (void*)&DispatchPrimary, &g_nativePrimaryEvaluator,
        "MultiPrimaryCulture THIS evaluator")) return false;
    bool pop = InstallDescription(0x4F88F2, g_thisPopDesc, (void*)&ThisPopDescription);
    bool country = InstallThisCountryDescription();
    bool preview = pop && InstallThisPreview();
    Log("MultiPrimaryCulture: THIS evaluator installed; descriptions pop=%d country=%d preview=%d", pop, country, preview);
    return true;
}


static int __cdecl IsCorePrimaryForRecognition(void* country, void* culture)
{
    return country && culture && IsPrimaryCultureForCountry(country, culture) ? 1 : 0;
}

static void* g_acceptedNativeList;
static void* g_acceptedMatch;
static void* g_acceptedNoScope;
static void* g_minorityNextCulture;
static void* g_minorityCountCulture;
static void* g_minorityUnusedTrampoline;
__declspec(align(16)) static unsigned char g_acceptedRecognitionCode[32];
__declspec(align(16)) static unsigned char g_minorityRecognitionCode[32];

__declspec(naked) static void AcceptedDominantCultureThunk()
{
    __asm {
        pushfd
        test ebx, ebx
        jz noScope
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push edi
        push ebx
        call IsCorePrimaryForRecognition
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        test eax, eax
        jz vanilla
        popad
        popfd
        jmp dword ptr [g_acceptedMatch]
    vanilla:
        popad
        popfd
        jmp dword ptr [g_acceptedNativeList]
    noScope:
        popfd
        xor eax, eax
        jmp dword ptr [g_acceptedNoScope]
    }
}

__declspec(naked) static void MinorityCultureThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push edi
        push eax
        call IsCorePrimaryForRecognition
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        test eax, eax
        jnz accepted
        popad
        popfd
        cmp edi, [eax+0E64h]
        je nextCulture
        jmp dword ptr [g_minorityCountCulture]
    accepted:
        popad
        popfd
    nextCulture:
        jmp dword ptr [g_minorityNextCulture]
    }
}

static bool g_cultureRecognitionInstalled;
static bool InstallCultureRecognition()
{
    constexpr DWORD accepted = 0x4F8E87;
    constexpr DWORD minority = 0x56A24F;
    static const unsigned char acceptedSig[] = {0x8B,0x83,0x54,0x0E,0x00,0x00};
    static const unsigned char minoritySig[] = {0x3B,0xB8,0x64,0x0E,0x00,0x00,0x74,0x03};
    if (memcmp((void*)(g_base + accepted), acceptedSig, sizeof(acceptedSig)) ||
        memcmp((void*)(g_base + minority), minoritySig, sizeof(minoritySig)))
    {
        Log("CultureRecognition: native signature mismatch");
        return false;
    }
    g_acceptedMatch = (void*)(g_base + 0x4F8EBB);
    g_acceptedNoScope = (void*)(g_base + 0x4F8EB2);
    g_minorityCountCulture = (void*)(g_base + 0x56A257);
    g_minorityNextCulture = (void*)(g_base + 0x56A25A);
    const bool triggerOk = StealToTrampoline(accepted, sizeof(acceptedSig), g_acceptedRecognitionCode,
        sizeof(g_acceptedRecognitionCode), acceptedSig, (void*)&AcceptedDominantCultureThunk,
        &g_acceptedNativeList, "CultureRecognition/is_accepted_culture");
    // Its copied instructions contain a relative jump. The thunk uses the
    // resolved branch targets and never executes the copied trampoline.
    const bool minorityOk = StealToTrampoline(minority, sizeof(minoritySig), g_minorityRecognitionCode,
        sizeof(g_minorityRecognitionCode), minoritySig, (void*)&MinorityCultureThunk,
        &g_minorityUnusedTrampoline, "CultureRecognition/non_accepted_share");
    Log("CultureRecognition: trigger=%d minority_share=%d", triggerOk, minorityOk);
    return triggerOk && minorityOk;
}



// Choose a primary culture for native target scoring. Exact matches take
// precedence over same-group matches, matching the native bonus hierarchy.
static void* __cdecl RebelTargetPrimary(void* country, void* culture)
{
    if (!country || !culture) return 0;
    __try
    {
        void* fallback = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
        void* members[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country, members, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        void* group = *(void**)((char*)culture + 0x50);
        void* groupMatch = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            if (members[i] == culture) return culture;
            if (!groupMatch && *(void**)((char*)members[i] + 0x50) == group)
                groupMatch = members[i];
        }
        return groupMatch ? groupMatch : fallback;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static void* g_rebelCoreGroupContinue;
static void* g_rebelType1Continue;
static void* g_rebelCommonContinue;
static void* g_rebelExactMatch;
static void* g_rebelExactMiss;
static void* g_rebelUnused[4];
__declspec(align(16)) static unsigned char g_rebelCultureCode[4][32];

// All thunks preserve flags, general registers, and floating-point state.
// The overwritten scalar load is replaced with the selected primary pointer.
__declspec(naked) static void RebelCoreGroupThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        mov edx, [ebp+14h]
        push dword ptr [edx+6Ch]
        push eax
        call RebelTargetPrimary
        add esp, 8
        mov [esi+28], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_rebelCoreGroupContinue]
    }
}
__declspec(naked) static void RebelType1Thunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [edx+6Ch]
        push ecx
        call RebelTargetPrimary
        add esp, 8
        mov [esi+4], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_rebelType1Continue]
    }
}
__declspec(naked) static void RebelCommonThunk()
{
    __asm {
        pushfd
        pushad
        mov edi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push esi
        push ebx
        call RebelTargetPrimary
        add esp, 8
        mov [edi+28], eax
        fxrstor [esp]
        mov esp, edi
        popad
        popfd
        jmp dword ptr [g_rebelCommonContinue]
    }
}
__declspec(naked) static void RebelExactThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push ecx
        push ebx
        call IsCorePrimaryForRecognition
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        test eax, eax
        jnz primaryMatch
        popad
        popfd
        jmp dword ptr [g_rebelExactMiss]
    primaryMatch:
        popad
        popfd
        jmp dword ptr [g_rebelExactMatch]
    }
}
static bool InstallRebelMultiPrimary()
{
    static const unsigned char a[] = {0x8B,0x80,0x64,0x0E,0,0,0x8B,0x4D,0x14,0x8B,0x51,0x6C,0x8B,0x40,0x50,0x3B,0x42,0x50,0x75,0x8E};
    static const unsigned char b[] = {0x8B,0xB1,0x64,0x0E,0,0,0x8B,0x5A,0x6C,0x3B,0xF3,0x75,0x1D};
    static const unsigned char c[] = {0x8B,0x83,0x64,0x0E,0,0,0x3B,0xC6,0x0F,0x85,0xF8,0,0,0};
    static const unsigned char d[] = {0x39,0x8B,0x64,0x0E,0,0,0x0F,0x85,0xE2,0xFE,0xFF,0xFF};
    const DWORD sites[] = {0x0EAF60,0x0EB2D2,0x0EB35E,0x0EB436};
    const unsigned char* signatures[] = {a,b,c,d};
    const unsigned sizes[] = {sizeof(a),sizeof(b),sizeof(c),sizeof(d)};
    for (unsigned i = 0; i < 4; ++i)
        if (memcmp((void*)(g_base + sites[i]), signatures[i], sizes[i]))
        {
            Log("RebelMultiPrimary: signature mismatch site=%08X", sites[i]);
            return false;
        }
    g_rebelCoreGroupContinue = (void*)(g_base + 0x0EAF66);
    g_rebelType1Continue = (void*)(g_base + 0x0EB2D8);
    g_rebelCommonContinue = (void*)(g_base + 0x0EB364);
    g_rebelExactMatch = (void*)(g_base + 0x0EB442);
    g_rebelExactMiss = (void*)(g_base + 0x0EB324);
    void* thunks[] = {(void*)&RebelCoreGroupThunk,(void*)&RebelType1Thunk,
                      (void*)&RebelCommonThunk,(void*)&RebelExactThunk};
    bool ok = true;
    for (unsigned i = 0; i < 4; ++i)
        ok = StealToTrampoline(sites[i], 6, g_rebelCultureCode[i], sizeof(g_rebelCultureCode[i]),
            signatures[i], thunks[i], &g_rebelUnused[i], "RebelMultiPrimary") && ok;
    Log("RebelMultiPrimary: installed=%d", ok ? 1 : 0);
    return ok;
}

// CCultureUnionTrigger: compare nonzero union tags across all primary cultures.
// This hook is limited to country scope and retains native behavior for
// unsupported contexts and unresolved saved scopes.
typedef unsigned char (__thiscall* tThisCultureUnionEvaluate)(void*, void*);
static tThisCultureUnionEvaluate g_nativeThisCultureUnion;
__declspec(align(16)) static unsigned char g_thisCultureUnionCode[32];
static int __cdecl EvaluateThisCultureUnion(void* self, const PrimaryScope* scope)
{
    __try
    {
        if (!self || !scope || !scope->country) return -1;
        void* current = CountryByIndex(scope->country);
        if (!current) return -1;
        const char* trigger = (const char*)self;
        unsigned wanted = *(const unsigned*)(trigger + 0x20);
        void* thisCountry = 0;
        bool compareCountries = false;
        bool compareSets = false;
        if (*(const unsigned char*)(trigger + 0x18))
        {
            if (!scope->saved || !(thisCountry = SavedCountry(scope->saved))) return -1;
            compareCountries = true;
        }
        if (*(const unsigned char*)(trigger + 0x24))
        {
            if (!scope->saved || !(thisCountry = SavedCountry(scope->saved))) return -1;
            compareCountries = false;
            compareSets = true;
        }
        if (*(const unsigned char*)(trigger + 0x19))
        {
            wanted = *(const unsigned*)((const char*)scope + 0x30);
            compareCountries = false;
            compareSets = false;
        }
        void* otherCultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned otherCount = compareSets ? CopyPrimarySet(thisCountry, otherCultures, MAX_PRIMARY_CULTURES_PER_COUNTRY) : 0;
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(current, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        for (unsigned i = 0; i < count; ++i)
        {
            if (!cultures[i]) return -1;
            char* group = *(char**)((char*)cultures[i] + 0x50);
            if (!group) return -1;
            unsigned index = *(unsigned*)(group + 0x20);
            if (!index) continue;
            if (compareCountries)
            {
                if (CountryByIndex(index) == thisCountry) return 1;
            }
            else if (!compareSets)
            {
                if (index == wanted) return 1;
            }
            else for (unsigned j = 0; j < otherCount; ++j)
            {
                if (!otherCultures[j]) return -1;
                char* otherGroup = *(char**)((char*)otherCultures[j] + 0x50);
                if (!otherGroup) return -1;
                if (*(unsigned*)(otherGroup + 0x20) == index) return 1;
            }
        }
        return 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static unsigned char __fastcall ThisCultureUnionEvaluate(void* self, void*, void* scope)
{
    int answer = EvaluateThisCultureUnion(self, (const PrimaryScope*)scope);
    if (answer >= 0) return (unsigned char)answer;
    return g_nativeThisCultureUnion(self, scope);
}
static bool InstallThisCultureUnion()
{
    static const unsigned char expected[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x83,0xEC,0x1C,0x53,0x8B,0xD9,0x80,0x7B,0x18,0x00};
    const DWORD rva = 0x4F4580;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    {
        Log("ThisCultureUnion: evaluator signature mismatch");
        return false;
    }
    void* original = 0;
    bool ok = StealToTrampoline(rva, 6, g_thisCultureUnionCode, sizeof(g_thisCultureUnionCode), expected,
        (void*)&ThisCultureUnionEvaluate, &original, "ThisCultureUnion/evaluator");
    g_nativeThisCultureUnion = (tThisCultureUnionEvaluate)original;
    Log("ThisCultureUnion: multi-primary evaluator=%d", ok ? 1 : 0);
    return ok;
}
// Native CCultureUnionTrigger description understands literal tags and THIS,
// but not FROM or this_union. Its positive/negative key branch is reversed.
// Preserve the native localized formatter; resolve reference tags in copies.
typedef void* (__thiscall* tThisUnionTooltip)(void*, void*, void*, uintptr_t, uintptr_t);
static tThisUnionTooltip g_nativeThisUnionTooltip;
__declspec(align(16)) static unsigned char g_thisUnionTooltipCode[32];
static bool BuildThisUnionTooltip(void* self, void* out, const PrimaryScope* scope,
    uintptr_t polarity, uintptr_t extra)
{
    char* buffer = 0;
    bool success = false;
    __try
    {
        if (!self || !out || !scope) return false;
        char* source = (char*)self;
        bool from = source[0x19] != 0;
        bool thisUnion = source[0x24] != 0 && !from;
        if (!from && !thisUnion) return false;
        unsigned tags[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned indices[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned total = 0;
        if (from)
        {
            tags[0] = *(const unsigned*)((const char*)scope + 0x2C);
            indices[0] = *(const unsigned*)((const char*)scope + 0x30);
            if (!indices[0]) return false;
            total = 1;
        }
        else
        {
            if (!scope->saved) return false;
            void* country = SavedCountry(scope->saved);
            if (!country) return false;
            void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
            unsigned count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
            for (unsigned i = 0; i < count; ++i)
            {
                char* group = cultures[i] ? *(char**)((char*)cultures[i] + 0x50) : 0;
                if (!group) return false;
                unsigned index = *(unsigned*)(group + 0x20);
                if (!index) continue;
                bool duplicate = false;
                for (unsigned j = 0; j < total; ++j)
                    if (indices[j] == index) { duplicate = true; break; }
                if (!duplicate)
                {
                    tags[total] = *(unsigned*)(group + 0x1C);
                    indices[total++] = index;
                }
            }
        }
        // No resolved union: retain the native description instead of inventing a tag.
        if (!total) return false;
        unsigned char copy[0x28];
        memcpy(copy, self, sizeof(copy));
        copy[0x18] = copy[0x19] = copy[0x24] = 0;
        if (total == 1)
        {
            *(unsigned*)(copy + 0x1C) = tags[0];
            *(unsigned*)(copy + 0x20) = indices[0];
            g_nativeThisUnionTooltip(copy, out, (void*)scope, polarity, extra);
            return true;
        }
        buffer = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 32768);
        if (!buffer) return false;
        char heading[1024] = {};
        const char* key = polarity ? "AND_TRIGGER_STARTS" : "OR_TRIGGER_STARTS";
        if (!CoreLocalizeKeyToBuffer(key, heading, sizeof(heading)) || !heading[0]) __leave;
        size_t used = strlen(heading);
        if (used + 2 >= 32768) __leave;
        memcpy(buffer, heading, used);
        buffer[used++] = '\n'; buffer[used] = 0;
        for (unsigned i = 0; i < total; ++i)
        {
            *(unsigned*)(copy + 0x1C) = tags[i];
            *(unsigned*)(copy + 0x20) = indices[i];
            GameString temporary = {};
            g_nativeThisUnionTooltip(copy, &temporary, (void*)scope, polarity, extra);
            char line[8192] = {};
            bool readable = ReadEngineStringSafe(&temporary, line, sizeof(line));
            CoreFreeGameString(&temporary);
            if (!readable || !line[0]) __leave;
            int answer = EvaluateThisCultureUnion(copy, scope);
            if (answer < 0) __leave;
            const char* mark = (answer != (polarity != 0))
                ? "(\xA7" "G*\xA7" "W)" : "(\xA7" "RX\xA7" "W)";
            size_t markLength = strlen(mark), lineLength = strlen(line);
            if (used + markLength + lineLength + 3 >= 32768) __leave;
            memcpy(buffer + used, mark, markLength); used += markLength;
            memcpy(buffer + used, line, lineLength); used += lineLength;
            if (i + 1 < total && buffer[used-1] != '\n') buffer[used++] = '\n';
            buffer[used] = 0;
        }
        // Initialize the return string with the native constructor before assignment.
        g_nativeThisUnionTooltip(copy, out, (void*)scope, polarity, extra);
        success = AssignEngineString(out, buffer);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { success = false; }
    if (buffer) HeapFree(GetProcessHeap(), 0, buffer);
    return success;
}
static void* __fastcall ThisUnionTooltip(void* self, void*, void* out, void* scope,
    uintptr_t polarity, uintptr_t extra)
{
    if (BuildThisUnionTooltip(self, out, (const PrimaryScope*)scope, polarity, extra)) return out;
    return g_nativeThisUnionTooltip(self, out, scope, polarity, extra);
}
static bool InstallThisUnionTooltip()
{
    const DWORD rva = 0x4F4640, branchRva = 0x4F4695;
    // The push operand is an absolute SEH handler address with a PE HIGHLOW
    // relocation; validate its RVA against the actual loaded image base.
    static const unsigned char expected[] = {0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    static const unsigned char branch[] = {0x38,0x5D,0x10,0x0F,0x84,0xC6,0x02,0x00,0x00};
    unsigned char* entry = (unsigned char*)(g_base + rva);
    unsigned char* site = (unsigned char*)(g_base + branchRva);
    DWORD handler = 0;
    memcpy(&handler, entry + sizeof(expected), sizeof(handler));
    if (memcmp(entry, expected, sizeof(expected)) || handler != g_base + 0x78561D || memcmp(site, branch, sizeof(branch)))
    {
        Log("ThisCultureUnion: tooltip signature mismatch entry=%d handler=%08X expected=%08X branch=%d",
            memcmp(entry, expected, sizeof(expected)), handler, g_base + 0x78561D,
            memcmp(site, branch, sizeof(branch)));
        return false;
    }
    DWORD oldProtect = 0;
    if (!VirtualProtect(site, sizeof(branch), PAGE_EXECUTE_READWRITE, &oldProtect)) return false;
    site[4] = 0x85;
    FlushInstructionCache(GetCurrentProcess(), site, sizeof(branch));
    DWORD ignored = 0;
    VirtualProtect(site, sizeof(branch), oldProtect, &ignored);
    void* original = 0;
    bool ok = StealToTrampoline(rva, 5, g_thisUnionTooltipCode, sizeof(g_thisUnionTooltipCode), expected,
        (void*)&ThisUnionTooltip, &original, "ThisCultureUnion/tooltip");
    g_nativeThisUnionTooltip = (tThisUnionTooltip)original;
    Log("ThisCultureUnion: tooltip polarity fixed; reference tooltip=%d", ok ? 1 : 0);
    return ok;
}
// CIsCulturalUnion: only replace identified country paths. A concrete POP
// in the THIS branch and all unresolved contexts continue through native code.
typedef unsigned char (__thiscall* tIsUnionEval)(void*, void*);
typedef void* (__thiscall* tIsUnionText)(void*, void*, void*, uintptr_t, uintptr_t);
static tIsUnionEval g_nativeIsUnionEval;
static tIsUnionText g_nativeIsUnionText;
__declspec(align(16)) static unsigned char g_isUnionEvalCode[32], g_isUnionTextCode[32];
static int __cdecl IsUnionCountries(void* self, const PrimaryScope* scope)
{
    __try
    {
        if (!self || !scope || !scope->country) return -1;
        char* trigger = (char*)self;
        bool isThis = trigger[0x18] != 0;
        bool booleanMode = !isThis && trigger[0x24] != 0;
        if (isThis && ScopePop(scope)) return -1;
        void* current = CountryByIndex(scope->country);
        if (!current) return -1;
        void* source = 0;
        if (booleanMode) source = current;
        else if (isThis)
        {
            if (!scope->saved || !(source = SavedCountry(scope->saved))) return -1;
        }
        else
        {
            unsigned index = *(unsigned*)(trigger + 0x20);
            if (!index || !(source = CountryByIndex(index))) return -1;
        }
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(source, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        bool matched = false;
        for (unsigned i = 0; i < count; ++i)
        {
            char* group = cultures[i] ? *(char**)((char*)cultures[i] + 0x50) : 0;
            if (!group) return -1;
            unsigned index = *(unsigned*)(group + 0x20);
            if (index && index == scope->country) { matched = true; break; }
        }
        if (booleanMode && !trigger[0x25]) matched = !matched;
        return matched ? 1 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static unsigned char __fastcall IsUnionEval(void* self, void*, void* scope)
{
    int answer = IsUnionCountries(self, (const PrimaryScope*)scope);
    return answer >= 0 ? (unsigned char)answer : g_nativeIsUnionEval(self, scope);
}
// FUN_0055DD40 consumes a tag/index pair via EAX and constructs a GameString
// via ESI. It performs the same localized country-name lookup as the engine.
static bool IsUnionCountryName(unsigned tag, unsigned index, char* out, unsigned cap)
{
    if (!index || !CountryByIndex(index)) return false;
    GameString name = {};
    unsigned pair[2] = {tag, index};
    DWORD fn = g_base + 0x15DD40;
    __asm {
        push esi
        lea eax, pair
        lea esi, name
        call fn
        pop esi
    }
    bool ok = ReadEngineStringSafe(&name, out, cap) && out[0];
    CoreFreeGameString(&name);
    return ok;
}
static bool BuildIsUnionText(void* self, void* out, const PrimaryScope* scope, uintptr_t polarity)
{
    char* buffer = 0;
    bool ok = false;
    __try
    {
        if (!self || !out || !scope || !scope->country) return false;
        char* trigger = (char*)self;
        bool isThis = trigger[0x18] != 0;
        bool booleanMode = !isThis && trigger[0x24] != 0;
        if (isThis && ScopePop(scope)) return false;
        void* current = CountryByIndex(scope->country);
        if (!current) return false;
        void* source = 0;
        if (booleanMode) source = current;
        else if (isThis)
        {
            if (!scope->saved || !(source = SavedCountry(scope->saved))) return false;
        }
        else
        {
            unsigned index = *(unsigned*)(trigger + 0x20);
            if (!index || !(source = CountryByIndex(index))) return false;
        }
        unsigned tags[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned indices[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned total = 0;
        if (booleanMode)
        {
            tags[0] = *(unsigned*)((char*)current + 0x1C);
            indices[0] = scope->country;
            total = 1;
        }
        else
        {
            void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
            unsigned count = CopyPrimarySet(source, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
            for (unsigned i = 0; i < count; ++i)
            {
                char* group = cultures[i] ? *(char**)((char*)cultures[i] + 0x50) : 0;
                if (!group) return false;
                unsigned index = *(unsigned*)(group + 0x20);
                if (!index) continue;
                bool duplicate = false;
                for (unsigned j = 0; j < total; ++j) if (indices[j] == index) { duplicate = true; break; }
                if (!duplicate) { indices[total] = index; tags[total++] = *(unsigned*)(group + 0x1C); }
            }
        }
        bool negative = (polarity != 0) ^ (booleanMode && !trigger[0x25]);
        char phrase[1024] = {};
        if (!CoreLocalizeKeyToBuffer(negative ? "IS_NOT_UNION_CULTURE" : "IS_UNION_CULTURE", phrase, sizeof(phrase)) || !phrase[0]) return false;
        buffer = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 32768);
        if (!buffer) return false;
        size_t used = 0;
        if (total > 1)
        {
            char heading[1024] = {};
            if (!CoreLocalizeKeyToBuffer(negative ? "AND_TRIGGER_STARTS" : "OR_TRIGGER_STARTS", heading, sizeof(heading)) || !heading[0]) __leave;
            used = strlen(heading);
            if (used + 2 >= 32768) __leave;
            memcpy(buffer, heading, used); buffer[used++] = '\n'; buffer[used] = 0;
        }
        // No union tags: retain a meaningful condition without inventing a country.
        unsigned lines = total ? total : 1;
        for (unsigned i = 0; i < lines; ++i)
        {
            char name[1024] = {};
            if (total && !IsUnionCountryName(tags[i], indices[i], name, sizeof(name))) __leave;
            if (!total) strcpy_s(name, sizeof(name), "-");
            const char* mark = "";
            if (total > 1)
            {
                bool match = indices[i] == scope->country;
                mark = (match != negative) ? "(\xA7" "G*\xA7" "W)" : "(\xA7" "RX\xA7" "W)";
            }
            int written = _snprintf_s(buffer + used, 32768 - used, _TRUNCATE, "%s%s\xA7Y%s\xA7W%s",
                mark, phrase, name, i + 1 < lines ? "\n" : "");
            if (written < 0) __leave;
            used += (size_t)written;
        }
        // This virtual method constructs its returned engine string at out.
        GameString* result = (GameString*)out;
        memset(result, 0, sizeof(*result));
        result->capacity = 15;
        ok = AssignEngineString(result, buffer);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
    if (buffer) HeapFree(GetProcessHeap(), 0, buffer);
    return ok;
}
static void* __fastcall IsUnionText(void* self, void*, void* out, void* scope, uintptr_t polarity, uintptr_t extra)
{
    if (BuildIsUnionText(self, out, (const PrimaryScope*)scope, polarity)) return out;
    return g_nativeIsUnionText(self, out, scope, polarity, extra);
}
static bool InstallIsCulturalUnion()
{
    static const unsigned char evalSig[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x83,0xEC,0x14};
    static const unsigned char textSig[] = {0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    const DWORD evalRva = 0x4F68D0, textRva = 0x4F6A60;
    unsigned char* text = (unsigned char*)(g_base + textRva);
    DWORD handler = 0; memcpy(&handler, text + sizeof(textSig), sizeof(handler));
    if (memcmp((void*)(g_base + evalRva), evalSig, sizeof(evalSig)) ||
        memcmp(text, textSig, sizeof(textSig)) || handler != g_base + 0x78550D)
    {
        Log("IsCulturalUnion: evaluator/tooltip signature mismatch handler=%08X", handler);
        return false;
    }
    void* original = 0;
    if (!StealToTrampoline(textRva, 5, g_isUnionTextCode, sizeof(g_isUnionTextCode), textSig,
        (void*)&IsUnionText, &original, "IsCulturalUnion/tooltip")) return false;
    g_nativeIsUnionText = (tIsUnionText)original;
    original = 0;
    bool ok = StealToTrampoline(evalRva, 6, g_isUnionEvalCode, sizeof(g_isUnionEvalCode), evalSig,
        (void*)&IsUnionEval, &original, "IsCulturalUnion/evaluator");
    g_nativeIsUnionEval = (tIsUnionEval)original;
    Log("IsCulturalUnion: multi-primary evaluator=%d tooltip=1", ok ? 1 : 0);
    return ok;
}
// change_tag = culture requires exactly one distinct nonzero union tag.
// Other change_tag operands and the native command/transfer path remain native.
struct UniqueUnionTarget { unsigned tag; unsigned index; };
static int __cdecl ResolveUniqueChangeTag(void* scope, UniqueUnionTarget* target)
{
    __try
    {
        if (!scope || !target) return -1;
        target->tag = 0; target->index = 0;
        unsigned countryIndex = *(unsigned*)((char*)scope + 0x0C);
        void* country = countryIndex ? CountryByIndex(countryIndex) : 0;
        if (!country) return -1;
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        for (unsigned i = 0; i < count; ++i)
        {
            char* group = cultures[i] ? *(char**)((char*)cultures[i] + 0x50) : 0;
            if (!group) return -1;
            unsigned index = *(unsigned*)(group + 0x20);
            if (!index) continue;
            if (target->index && target->index != index) return 0;
            if (!target->index)
            {
                target->tag = *(unsigned*)(group + 0x1C);
                target->index = index;
            }
        }
        return target->index ? 1 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
typedef void (__thiscall* tChangeTagExecute)(void*, void*, int);
typedef void* (__thiscall* tChangeTagTooltip)(void*, void*, uintptr_t, uintptr_t, uintptr_t,
    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static tChangeTagExecute g_nativeChangeTagExecute;
static tChangeTagTooltip g_nativeChangeTagTooltip;
static bool g_uniqueChangeTagReady = false;
__declspec(align(16)) static unsigned char g_changeTagExecuteCode[32], g_changeTagTooltipCode[32];
static void __fastcall UniqueChangeTagExecute(void* self, void*, void* scope, int extra)
{
    if (!self || !*((unsigned char*)self + 0x28))
    {
        g_nativeChangeTagExecute(self, scope, extra);
        return;
    }
    UniqueUnionTarget target = {};
    if (ResolveUniqueChangeTag(scope, &target) != 1) return;
    unsigned char copy[0x2C];
    memcpy(copy, self, sizeof(copy));
    *(unsigned*)(copy + 0x20) = target.tag;
    *(unsigned*)(copy + 0x24) = target.index;
    copy[0x28] = 0;
    g_nativeChangeTagExecute(copy, scope, extra);
}
static void* __fastcall UniqueChangeTagTooltip(void* self, void*, void* out,
    uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5,
    uintptr_t a6, uintptr_t a7, uintptr_t a8, uintptr_t a9)
{
    if (!g_uniqueChangeTagReady || !self || !*((unsigned char*)self + 0x28))
        return g_nativeChangeTagTooltip(self, out, a1,a2,a3,a4,a5,a6,a7,a8,a9);
    UniqueUnionTarget target = {};
    int resolved = ResolveUniqueChangeTag((void*)a1, &target);
    unsigned char copy[0x2C];
    memcpy(copy, self, sizeof(copy));
    if (resolved == 1)
    {
        *(unsigned*)(copy + 0x20) = target.tag;
        *(unsigned*)(copy + 0x24) = target.index;
        copy[0x28] = 0;
    }
    // Native formatter initializes out and consumes the by-value string args.
    void* result = g_nativeChangeTagTooltip(resolved == 1 ? copy : self, out,
        a1,a2,a3,a4,a5,a6,a7,a8,a9);
    if (resolved != 1 && out)
    {
        char message[1024] = {};
        if (!CoreLocalizeKeyToBuffer("NO_EFFECT", message, sizeof(message)) || !message[0])
            message[0] = 0;
        __try { AssignEngineString(out, message); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return result;
}
static bool InstallUniqueChangeTag()
{
    const DWORD execRva = 0x480E70, textRva = 0x480FB0;
    static const unsigned char execSig[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x6A,0xFF,0x68};
    static const unsigned char textSig[] = {0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    unsigned char* exec = (unsigned char*)(g_base + execRva);
    unsigned char* text = (unsigned char*)(g_base + textRva);
    DWORD execHandler = 0, textHandler = 0;
    memcpy(&execHandler, exec + sizeof(execSig), sizeof(execHandler));
    memcpy(&textHandler, text + sizeof(textSig), sizeof(textHandler));
    if (memcmp(exec, execSig, sizeof(execSig)) || execHandler != g_base + 0x76342B ||
        memcmp(text, textSig, sizeof(textSig)) || textHandler != g_base + 0x788617)
    {
        Log("UniqueChangeTag: signature mismatch execHandler=%08X textHandler=%08X", execHandler, textHandler);
        return false;
    }
    void* original = 0;
    if (!StealToTrampoline(textRva, 5, g_changeTagTooltipCode, sizeof(g_changeTagTooltipCode), textSig,
        (void*)&UniqueChangeTagTooltip, &original, "UniqueChangeTag/tooltip")) return false;
    g_nativeChangeTagTooltip = (tChangeTagTooltip)original;
    original = 0;
    bool ok = StealToTrampoline(execRva, 6, g_changeTagExecuteCode, sizeof(g_changeTagExecuteCode), execSig,
        (void*)&UniqueChangeTagExecute, &original, "UniqueChangeTag/execute");
    g_nativeChangeTagExecute = (tChangeTagExecute)original;
    g_uniqueChangeTagReady = ok;
    Log("UniqueChangeTag: execute=%d tooltip=1", ok ? 1 : 0);
    return ok;
}
// CHasCultureUnionTrigger country branch only; native POP dispatch runs first.
// Return -1 on an unreadable/empty set so the unmodified native path remains available.
static int __cdecl EvaluatePrimaryUnionTag(void* country, unsigned wanted)
{
    __try
    {
        if (!country) return -1;
        void* members[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country, members, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        if (!count) return -1;
        bool any = false;
        for (unsigned i = 0; i < count; ++i)
        {
            if (!members[i]) return -1;
            void* group = *(void**)((char*)members[i] + 0x50);
            if (!group) return -1;
            if (*(unsigned*)((char*)group + 0x20)) { any = true; break; }
        }
        return any == (wanted != 0) ? 1 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static void* g_unionTagNativeCountry;
__declspec(align(16)) static unsigned char g_unionTagCode[32];
__declspec(naked) static void UnionTagCountryThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        movzx eax, byte ptr [edi+1Ch]
        push eax
        push ecx
        call EvaluatePrimaryUnionTag
        add esp, 8
        cmp eax, -1
        je useNative
        mov [esi+28], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        pop edi
        pop esi
        mov esp, ebp
        pop ebp
        ret 4
    useNative:
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_unionTagNativeCountry]
    }
}
static bool InstallPrimaryUnionTag()
{
    static const unsigned char expected[] = {
        0x8B,0x91,0x64,0x0E,0x00,0x00,0x8B,0x42,0x50,
        0x83,0x78,0x20,0x00,0x8B,0x48,0x1C };
    const DWORD rva = 0x4F3FDA;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    {
        Log("CultureUnionTag: country evaluator signature mismatch");
        return false;
    }
    bool ok = StealToTrampoline(rva, 6, g_unionTagCode, sizeof(g_unionTagCode),
        expected, (void*)&UnionTagCountryThunk, &g_unionTagNativeCountry,
        "CultureUnionTag/country");
    Log("CultureUnionTag: multi-primary country evaluator=%d", ok ? 1 : 0);
    return ok;
}
// Native formatter reverses the positive/negative localization branch.
// Flip only its conditional jump; the caller's NOT polarity is preserved.
static bool InstallUnionTagTooltipPolarity()
{
    const DWORD rva = 0x4F4043;
    static const unsigned char expected[] = {0x3A,0x41,0x1C,0x0F,0x85,0x30,0x02,0x00,0x00};
    unsigned char* site = (unsigned char*)(g_base + rva);
    if (memcmp(site, expected, sizeof(expected)))
    {
        Log("CultureUnionTag: tooltip polarity signature mismatch");
        return false;
    }
    DWORD oldProtect = 0;
    if (!VirtualProtect(site, sizeof(expected), PAGE_EXECUTE_READWRITE, &oldProtect))
    {
        Log("CultureUnionTag: tooltip polarity protect failed");
        return false;
    }
    site[4] = 0x84;
    FlushInstructionCache(GetCurrentProcess(), site, sizeof(expected));
    DWORD ignored = 0;
    VirtualProtect(site, sizeof(expected), oldProtect, &ignored);
    Log("CultureUnionTag: tooltip polarity corrected");
    return true;
}
// A cultural_union trigger over a country or POP means that one union country
// must satisfy its entire nested trigger list. Other context kinds stay native.
typedef unsigned char (__thiscall* tContextTriggerEvaluate)(void*, void*);
static tContextTriggerEvaluate g_nativeContextTriggerEvaluate;
__declspec(align(16)) static unsigned char g_culturalUnionTriggerCode[32];
static int __cdecl EvaluateAnyCulturalUnion(void* self, void* scope)
{
    __try
    {
        if (!self || !scope) return -1;
        char* context = (char*)scope;
        unsigned countryIndex = *(unsigned*)(context + 0x0C);
        void* selector = *(void**)((char*)self + 0x1C);
        if (!selector) return -1;
        if (*(unsigned*)selector != 0x6A5 || *(unsigned*)((char*)selector + 0x10C)) return -1;
        if (!*(unsigned char*)(context + 0x1C)) return 0;
        void* country = countryIndex ? CountryByIndex(countryIndex) : 0;
        char* pop = countryIndex ? 0 : ScopePop((const PrimaryScope*)scope);
        if (!country && !pop) return -1;
        void** first = *(void***)((char*)self + 8);
        void** last = *(void***)((char*)self + 0x0C);
        if ((!first || !last) && first != last) return -1;
        if (first && (last < first || last - first > 4096)) return -1;
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned seen[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = 0;
        if (country) count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        else
        {
            cultures[0] = *(void**)(pop + OFF_POP_CULTURE);
            if (!cultures[0]) return -1;
            count = 1;
        }
        unsigned seenCount = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            if (!cultures[i]) return -1;
            char* group = *(char**)((char*)cultures[i] + 0x50);
            if (!group) return -1;
            unsigned index = *(unsigned*)(group + 0x20);
            if (!index) continue;
            bool duplicate = false;
            for (unsigned j = 0; j < seenCount; ++j)
                if (seen[j] == index) { duplicate = true; break; }
            if (duplicate) continue;
            seen[seenCount++] = index;
            unsigned char target[0x48];
            // FUN_00504750 copies context fields +4..+44. Keep the
            // CEventScope vtable initialized by FUN_008A8650.
            *(void**)target = (void*)(g_base + 0xA2C904);
            memcpy(target + 4, context + 4, sizeof(target) - 4);
            *(unsigned*)(target + 8) = *(unsigned*)(group + 0x1C);
            *(unsigned*)(target + 0x0C) = index;
            bool all = true;
            for (void** child = first; child && child < last; ++child)
            {
                void* trigger = *child;
                if (!trigger || !*(void***)trigger || !(*(void***)trigger)[6]) return -1;
                tContextTriggerEvaluate evaluate = (tContextTriggerEvaluate)(*(void***)trigger)[6];
                if (!evaluate(trigger, target)) { all = false; break; }
            }
            if (all) return 1;
        }
        return 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static unsigned char __fastcall CulturalUnionContextTrigger(void* self, void*, void* scope)
{
    int answer = EvaluateAnyCulturalUnion(self, scope);
    if (answer >= 0) return (unsigned char)answer;
    return g_nativeContextTriggerEvaluate(self, scope);
}
static bool InstallCulturalUnionContextTrigger()
{
    static const unsigned char expected[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x83,0xEC,0x4C};
    const DWORD rva = 0x4B94B0;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    {
        Log("CulturalUnion: context trigger signature mismatch");
        return false;
    }
    void* original = 0;
    bool ok = StealToTrampoline(rva, 6, g_culturalUnionTriggerCode,
        sizeof(g_culturalUnionTriggerCode), expected,
        (void*)&CulturalUnionContextTrigger, &original, "CulturalUnion/context trigger");
    g_nativeContextTriggerEvaluate = (tContextTriggerEvaluate)original;
    Log("CulturalUnion: multi-primary context trigger=%d", ok ? 1 : 0);
    return ok;
}
// Reuse the game's context formatter on a temporary explicit-tag selector.
// This keeps localization and each nested trigger's formatting intact.
typedef void* (__thiscall* tCulturalUnionTooltip)(void*, void*, void*, uintptr_t, int, int);
static tCulturalUnionTooltip g_nativeCulturalUnionTooltip;
__declspec(align(16)) static unsigned char g_culturalUnionTooltipCode[32];
// A context title and its child may independently print the same country.
// Remove the plain title only when it exactly matches the coloured name.
static void RemoveRepeatedUnionName(char* line)
{
    if (!line) return;
    char* coloured = strstr(line, "\xA7" "Y");
    if (!coloured) return;
    char* endColour = strstr(coloured + 2, "\xA7" "W");
    if (!endColour) return;
    size_t nameLength = (size_t)(endColour - coloured - 2);
    if (!nameLength) return;
    char* plainEnd = coloured;
    while (plainEnd > line && (plainEnd[-1] == ' ' || plainEnd[-1] == '\t')) --plainEnd;
    if ((size_t)(plainEnd - line) < nameLength) return;
    char* start = plainEnd - nameLength;
    if (start > line && start[-1] != ' ' && start[-1] != '\t' && start[-1] != '\n') return;
    if (_strnicmp(start, coloured + 2, nameLength) != 0) return;
    memmove(start, coloured, strlen(coloured) + 1);
}
static bool BuildCulturalUnionTooltip(void* self, void* out, void* scope,
    uintptr_t polarity, int indent, int showChecks)
{
    char* buffer = 0;
    bool success = false;
    __try
    {
        if (!self || !out || !scope) return false;
        char* context = (char*)scope;
        unsigned countryIndex = *(unsigned*)(context + 0x0C);
        void* selector = *(void**)((char*)self + 0x1C);
        if (!selector || *(unsigned*)selector != 0x6A5 ||
            *(unsigned*)((char*)selector + 0x10C)) return false;
        void* country = countryIndex ? CountryByIndex(countryIndex) : 0;
        char* pop = countryIndex ? 0 : ScopePop((const PrimaryScope*)scope);
        if (!country && !pop) return false;
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned indices[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned tags[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = 0;
        if (country) count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        else
        {
            cultures[0] = *(void**)(pop + OFF_POP_CULTURE);
            if (!cultures[0]) return false;
            count = 1;
        }
        unsigned total = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            if (!cultures[i]) return false;
            char* group = *(char**)((char*)cultures[i] + 0x50);
            if (!group) return false;
            unsigned index = *(unsigned*)(group + 0x20);
            if (!index) continue;
            bool duplicate = false;
            for (unsigned j = 0; j < total; ++j)
                if (indices[j] == index) { duplicate = true; break; }
            if (duplicate) continue;
            indices[total] = index;
            tags[total++] = *(unsigned*)(group + 0x1C);
        }
        if (!total) return false;
        buffer = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 32768);
        if (!buffer) return false;
        unsigned used = 0;
        if (total > 1)
        {
            char header[1024] = {};
            const char* headingKey = polarity ? "AND_TRIGGER_STARTS" : "OR_TRIGGER_STARTS";
            if (!CoreLocalizeKeyToBuffer(headingKey, header, sizeof(header)) || !header[0])
                __leave;
            int combined = EvaluateAnyCulturalUnion(self, scope);
            if (combined < 0) __leave;
            const char* mark = (combined != (polarity != 0))
                ? "(\xA7" "G*\xA7" "W)" : "(\xA7" "RX\xA7" "W)";
            size_t markLength = strlen(mark);
            size_t len = strlen(header);
            if (markLength + len + 3 >= 32768) __leave;
            memcpy(buffer, mark, markLength); used = (unsigned)markLength;
            buffer[used++] = ' ';
            memcpy(buffer + used, header, len); used += (unsigned)len;
            buffer[used++] = '\n'; buffer[used] = 0;
        }
        for (unsigned i = 0; i < total; ++i)
        {
            unsigned char selfCopy[0x20];
            unsigned char selectorCopy[0x110];
            memcpy(selfCopy, self, sizeof(selfCopy));
            memcpy(selectorCopy, selector, sizeof(selectorCopy));
            *(unsigned*)(selectorCopy + 0x108) = tags[i];
            *(unsigned*)(selectorCopy + 0x10C) = indices[i];
            *(void**)(selfCopy + 0x1C) = selectorCopy;
            GameString temporary = {};
            g_nativeCulturalUnionTooltip(selfCopy, &temporary, scope, polarity, 0, 1);
            char line[8192] = {};
            bool readable = ReadEngineStringSafe(&temporary, line, sizeof(line));
            CoreFreeGameString(&temporary);
            if (!readable || !line[0]) __leave;
            RemoveRepeatedUnionName(line);
            size_t len = strlen(line);
            if (used + len + 2 >= 32768) __leave;
            if (i && used && buffer[used - 1] != '\n') buffer[used++] = '\n';
            memcpy(buffer + used, line, len); used += (unsigned)len;
            buffer[used] = 0;
        }
        // Initialize the caller's output using the original ABI before assignment.
        g_nativeCulturalUnionTooltip(self, out, scope, polarity, indent, showChecks);
        success = AssignEngineString(out, buffer);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { success = false; }
    if (buffer) HeapFree(GetProcessHeap(), 0, buffer);
    return success;
}
static void* __fastcall CulturalUnionContextTooltip(void* self, void*, void* out,
    void* scope, uintptr_t polarity, int indent, int showChecks)
{
    if (BuildCulturalUnionTooltip(self, out, scope, polarity, indent, showChecks)) return out;
    return g_nativeCulturalUnionTooltip(self, out, scope, polarity, indent, showChecks);
}
static bool InstallCulturalUnionContextTooltip()
{
    static const unsigned char expected[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x6A,0xFF};
    const DWORD rva = 0x4B9530;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    {
        Log("CulturalUnion: context tooltip signature mismatch");
        return false;
    }
    void* original = 0;
    bool ok = StealToTrampoline(rva, 6, g_culturalUnionTooltipCode,
        sizeof(g_culturalUnionTooltipCode), expected,
        (void*)&CulturalUnionContextTooltip, &original, "CulturalUnion/context tooltip");
    g_nativeCulturalUnionTooltip = (tCulturalUnionTooltip)original;
    Log("CulturalUnion: multi-primary context tooltip=%d", ok ? 1 : 0);
    return ok;
}
static bool CountryHasCultureGroup(void* country, void* group)
{
    if (!country || !group) return false;
    void* members[MAX_PRIMARY_CULTURES_PER_COUNTRY];
    unsigned count = CopyPrimarySet(country, members, MAX_PRIMARY_CULTURES_PER_COUNTRY);
    for (unsigned i = 0; i < count; ++i)
        if (members[i] && *(void**)((char*)members[i] + 0x50) == group) return true;
    return false;
}

// CHasCulturalSphereTrigger retains the native world-country loop, existence,
// REB and sphere-owner filters. Replace only the scalar group comparison.
static int __cdecl ShareSpherePrimaryGroup(void* candidate, void* current)
{
    __try
    {
        if (!candidate || !current) return -1;
        void* left[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        void* right[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned n = CopyPrimarySet(candidate, left, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        unsigned m = CopyPrimarySet(current, right, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        for (unsigned i = 0; i < n; ++i)
        {
            void* group = left[i] ? *(void**)((char*)left[i] + 0x50) : 0;
            if (!group) return -1;
            for (unsigned j = 0; j < m; ++j)
            {
                void* other = right[j] ? *(void**)((char*)right[j] + 0x50) : 0;
                if (!other) return -1;
                if (group == other) return 1;
            }
        }
        return 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static void* g_sphereNativeCompare;
static void* g_sphereGroupMatch;
static void* g_sphereGroupMiss;
__declspec(align(16)) static unsigned char g_sphereCompareCode[32];
__declspec(naked) static void CulturalSphereCompareThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push ecx
        push eax
        call ShareSpherePrimaryGroup
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        cmp eax, -1
        je nativeCompare
        test eax, eax
        jnz groupMatch
        popad
        popfd
        jmp dword ptr [g_sphereGroupMiss]
    groupMatch:
        popad
        popfd
        jmp dword ptr [g_sphereGroupMatch]
    nativeCompare:
        popad
        popfd
        jmp dword ptr [g_sphereNativeCompare]
    }
}
static bool InstallCulturalSphereGroups()
{
    static const unsigned char expected[] = {
        0x8B,0x98,0x64,0x0E,0x00,0x00,0x8B,0x89,0x64,0x0E,0x00,0x00,
        0x8B,0x5B,0x50,0x3B,0x59,0x50,0x75,0x92 };
    const DWORD rva = 0x4C1CBA;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    {
        Log("CulturalSphere: group comparison signature mismatch");
        return false;
    }
    g_sphereGroupMatch = (void*)(g_base + 0x4C1CCE);
    g_sphereGroupMiss = (void*)(g_base + 0x4C1C60);
    bool ok = StealToTrampoline(rva, 6, g_sphereCompareCode, sizeof(g_sphereCompareCode),
        expected, (void*)&CulturalSphereCompareThunk, &g_sphereNativeCompare,
        "CulturalSphere/group comparison");
    Log("CulturalSphere: multi-primary group comparison=%d", ok ? 1 : 0);
    return ok;
}
static int __cdecl EvaluateCultureGroupCountries(unsigned targetIndex, const PrimaryScope* context, void* literalGroup)
{
    __try
    {
        void* current = context->country ? CountryByIndex(context->country) : 0;
        void* target = targetIndex ? CountryByIndex(targetIndex) : 0;
        if (targetIndex && !target) return 0;
        if (current && target)
        {
            void* members[MAX_PRIMARY_CULTURES_PER_COUNTRY];
            unsigned count = CopyPrimarySet(current, members, MAX_PRIMARY_CULTURES_PER_COUNTRY);
            for (unsigned i = 0; i < count; ++i)
                if (members[i] && CountryHasCultureGroup(target, *(void**)((char*)members[i] + 0x50)))
                    return 1;
            return 0;
        }
        if (current) return CountryHasCultureGroup(current, literalGroup) ? 1 : 0;
        if (target)
        {
            char* pop = ScopePop(context);
            void* culture = pop ? *(void**)(pop + OFF_POP_CULTURE) : 0;
            return culture && CountryHasCultureGroup(target, *(void**)((char*)culture + 0x50)) ? 1 : 0;
        }
        return 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static void* g_groupNativePopBranch;
static void* g_groupMatchReturn;
static void* g_groupMissReturn;
static void* g_groupUnused;
__declspec(align(16)) static unsigned char g_groupEvalCode[32];
__declspec(naked) static void CultureGroupEvalThunk()
{
    __asm {
        cmp ebx, 0
        jne evaluate
        cmp dword ptr [edi+0Ch], 0
        je nativePop
    evaluate:
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        mov eax, [esi+12]
        push dword ptr [eax+16]
        push edi
        push ebx
        call EvaluateCultureGroupCountries
        add esp, 12
        fxrstor [esp]
        mov esp, esi
        test eax, eax
        jnz yesMatch
        popad
        popfd
        jmp dword ptr [g_groupMissReturn]
    yesMatch:
        popad
        popfd
        jmp dword ptr [g_groupMatchReturn]
    nativePop:
        jmp dword ptr [g_groupNativePopBranch]
    }
}
static bool InstallCultureGroupEvaluator()
{
    static const unsigned char expected[] = {
        0x85,0xDB,0x74,0x6E,0x83,0x7F,0x0C,0x00,0x74,0x3B };
    const DWORD rva = 0x4E2D28;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    {
        Log("CultureGroup: evaluator signature mismatch");
        return false;
    }
    g_groupNativePopBranch = (void*)(g_base + 0x4E2DCF);
    g_groupMatchReturn = (void*)(g_base + 0x4E2D62);
    g_groupMissReturn = (void*)(g_base + 0x4E2DF7);
    bool ok = StealToTrampoline(rva, 8, g_groupEvalCode, sizeof(g_groupEvalCode),
        expected, (void*)&CultureGroupEvalThunk, &g_groupUnused, "CultureGroup/evaluator");
    Log("CultureGroup: multi-primary evaluator=%d", ok ? 1 : 0);
    return ok;
}

// Native formatter seeds ESI from the explicit group but then overwrites it
// with the current country's scalar group. Only THIS/FROM need that lookup.
static void* g_groupTooltipExplicit;
static void* g_groupTooltipThis;
static void* g_groupTooltipFrom;
static void* g_groupTooltipUnused;
__declspec(align(16)) static unsigned char g_groupTooltipCode[32];
__declspec(naked) static void CultureGroupTooltipThunk()
{
    __asm {
        // ECX is still the trigger here. The native THIS resolver later
        // overwrites its saved stack slot with the resolved country index.
        cmp byte ptr [ecx+18h], bl
        jne thisReference
        cmp byte ptr [ecx+19h], bl
        jne fromReference
        jmp dword ptr [g_groupTooltipExplicit]
    thisReference:
        jmp dword ptr [g_groupTooltipThis]
    fromReference:
        jmp dword ptr [g_groupTooltipFrom]
    }
}
static bool InstallCultureGroupTooltip()
{
    static const unsigned char expected[] = {
        0x38,0x59,0x18,0x74,0x15,0x8D,0xB5,0xCC,0xFE,0xFF,0xFF };
    const DWORD rva = 0x4E2E86;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    {
        Log("CultureGroup: tooltip signature mismatch");
        return false;
    }
    g_groupTooltipExplicit = (void*)(g_base + 0x4E2ED2);
    g_groupTooltipThis = (void*)(g_base + 0x4E2E8B);
    g_groupTooltipFrom = (void*)(g_base + 0x4E2EA5);
    bool ok = StealToTrampoline(rva, 5, g_groupTooltipCode, sizeof(g_groupTooltipCode),
        expected, (void*)&CultureGroupTooltipThunk, &g_groupTooltipUnused, "CultureGroup/tooltip");
    Log("CultureGroup: explicit-group tooltip=%d", ok ? 1 : 0);
    return ok;
}

// FUN_00560AA0 reads a culture group's already-localized GameString at +0x40.
// The proxy exists only for this formatter and is kept per thread.
struct GroupTooltipProxy
{
    unsigned char prefix[0x40];
    GameString name;
    char text[32768];
};
__declspec(thread) static GroupTooltipProxy g_groupTooltipProxy = {};

static void* __cdecl GroupTooltipForCountry(void* country)
{
    if (!country) return 0;
    __try
    {
        void* scalar = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
        void* fallback = scalar ? *(void**)((char*)scalar + 0x50) : 0;
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        void* groups[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        unsigned groupCount = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            void* group = cultures[i] ? *(void**)((char*)cultures[i] + 0x50) : 0;
            if (!group) continue;
            bool duplicate = false;
            for (unsigned j = 0; j < groupCount; ++j)
                if (groups[j] == group) { duplicate = true; break; }
            if (!duplicate) groups[groupCount++] = group;
        }
        if (groupCount < 2) return groupCount == 1 ? groups[0] : fallback;
        GroupTooltipProxy* proxy = &g_groupTooltipProxy;
        unsigned used = 0;
        for (unsigned i = 0; i < groupCount; ++i)
        {
            char groupName[1024] = {};
            if (!ReadEngineStringSafe((char*)groups[i] + 0x40, groupName, sizeof(groupName)) || !groupName[0])
                return fallback;
            size_t length = strlen(groupName);
            unsigned separator = i ? 2 : 0;
            if (used + separator + length >= sizeof(proxy->text)) return fallback;
            if (separator) { proxy->text[used++] = ','; proxy->text[used++] = ' '; }
            memcpy(proxy->text + used, groupName, length);
            used += (unsigned)length;
        }
        proxy->text[used] = 0;
        proxy->name.data.pointer = proxy->text;
        proxy->name.size = used;
        proxy->name.capacity = sizeof(proxy->text) - 1;
        return proxy;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static void* g_groupTooltipReferenceContinue;
static void* g_groupTooltipReferenceUnused;
__declspec(align(16)) static unsigned char g_groupTooltipReferenceCode[32];
__declspec(naked) static void CultureGroupTooltipReferenceThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push eax
        call GroupTooltipForCountry
        add esp, 4
        test eax, eax
        jz fallback_native
        mov [esi+28], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_groupTooltipReferenceContinue]
    fallback_native:
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_groupTooltipReferenceUnused]
    }
}
static bool InstallCultureGroupTooltipReference()
{
    static const unsigned char expected[] = {
        0x8B,0x80,0x64,0x0E,0,0,0x8B,0x40,0x50,0x8B,0xF0 };
    const DWORD rva = 0x4E2EC7;
    if (memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    {
        Log("CultureGroup: reference tooltip signature mismatch");
        return false;
    }
    g_groupTooltipReferenceContinue = (void*)(g_base + 0x4E2ED0);
    bool ok = StealToTrampoline(rva, 6, g_groupTooltipReferenceCode, sizeof(g_groupTooltipReferenceCode),
        expected, (void*)&CultureGroupTooltipReferenceThunk, &g_groupTooltipReferenceUnused,
        "CultureGroup/reference tooltip");
    Log("CultureGroup: multi-group reference tooltip=%d", ok ? 1 : 0);
    return ok;
}

// Only dynamic country entries selected for the province-based release path.
// This helper runs immediately after the native assignment of target +0xE64.
static bool IsDynamicDominionTarget(unsigned index)
{
    char* manager = *(char**)(g_base + RVA_COUNTRIES_VECTOR);
    if (!manager || !index) return false;
    unsigned* begin = *(unsigned**)(manager + 0x414);
    unsigned* end = *(unsigned**)(manager + 0x418);
    if (!begin || !end || end < begin || end - begin > 16384 || ((end - begin) & 1)) return false;
    for (unsigned* p = begin; p < end; p += 2) if (p[1] == index) return true;
    return false;
}
static void __cdecl ReconcileDominionCultures(void* target, char* actorPair)
{
    __try
    {
        if (!target || !actorPair || !*(unsigned*)(actorPair + 12)) return;
        unsigned targetIndex = *(unsigned*)(actorPair - 4);
        unsigned actorIndex = *(unsigned*)(actorPair + 4);
        if (!IsDynamicDominionTarget(targetIndex) || CountryByIndex(targetIndex) != target) return;
        void* actor = CountryByIndex(actorIndex);
        void* chosen = *(void**)((char*)target + OFF_COUNTRY_PRIMARY);
        if (!actor || actor == target || !chosen || IsNoCultureObject(chosen)) return;
        void* oldMembers[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        void* actorMembers[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned actorCount = CopyPrimarySet(actor, actorMembers, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        unsigned oldCount = CopyPrimarySet(target, oldMembers, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        char chosenId[96] = {};
        if (!ReadEngineStringSafe((char*)chosen + 0x18, chosenId, sizeof(chosenId)) || !IsValidCultureId(chosenId)) return;
        // Clear all known persisted additions, including any no longer in the cache.
        char* manager = *(char**)(g_base + RVA_CULTURE_MAP);
        void** begin = manager ? *(void***)(manager + 0x0C) : 0;
        void** end = manager ? *(void***)(manager + 0x10) : 0;
        if (!begin || !end || end < begin || end - begin > 8192) return;
        for (void** p = begin; p < end; ++p)
        {
            void* c = *p;
            if (!c || c == chosen || IsNoCultureObject(c)) continue;
            char id[96] = {};
            if (!ReadEngineStringSafe((char*)c + 0x18, id, sizeof(id)) || !IsValidCultureId(id)) continue;
            bool old = CountryHasPrimaryFlag(target, id);
            for (unsigned j = 0; j < oldCount && !old; ++j) old = oldMembers[j] == c;
            if (old && (!WritePrimaryFlag(target, PRIMARY_FLAG_PREFIX, id, false) ||
                        !WritePrimaryFlag(target, LEGACY_PRIMARY_FLAG_PREFIX, id, false) ||
                        !WritePrimaryFlag(target, REMOVED_PRIMARY_PREFIX, id, true)))
                Log("DominionCulture: failed to clear old primary %s", id);
        }
        if (!WritePrimaryFlag(target, REMOVED_PRIMARY_PREFIX, chosenId, false))
            Log("DominionCulture: failed to restore chosen primary %s", chosenId);
        AcquireSRWLockExclusive(&g_primarySetLock);
        PrimaryCultureSet* set = GetPrimarySetLocked(target);
        if (set)
        {
            memset(set->cultures, 0, sizeof(set->cultures));
            memset(set->historyMember, 0, sizeof(set->historyMember));
            set->compatibilityPrimary = chosen;
            set->cultures[0] = chosen;
            set->count = 1;
        }
        ReleaseSRWLockExclusive(&g_primarySetLock);
        if (!set) { Log("DominionCulture: target primary set unavailable"); return; }
        RemoveAcceptedPrimaryOverlap(target, chosen);
        for (unsigned i = 0; i < actorCount; ++i)
            if (actorMembers[i] && actorMembers[i] != chosen)
                InsertAcceptedUnionCulture(target, actorMembers[i]);
        OrderCommit(target);
        ((void)0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("DominionCulture: reconciliation exception"); }
}
static void* g_dominionCultureTrampoline;
__declspec(align(16)) static unsigned char g_dominionCultureCode[32];
__declspec(naked) static void DominionCultureThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi+16]
        push dword ptr [esi+4]
        call ReconcileDominionCultures
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_dominionCultureTrampoline]
    }
}
static bool InstallDominionCultures()
{
    const DWORD rva = 0x17F60F;
    static const unsigned char before[] = {0x89,0x86,0x64,0x0E,0,0};
    static const unsigned char expected[] = {0x8B,0x13,0x8B,0x43,0x04};
    if (memcmp((void*)(g_base + rva - sizeof(before)), before, sizeof(before)) ||
        memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    { Log("DominionCulture: signature mismatch"); return false; }
    bool ok = StealToTrampoline(rva, sizeof(expected), g_dominionCultureCode,
        sizeof(g_dominionCultureCode), expected, (void*)&DominionCultureThunk,
        &g_dominionCultureTrampoline, "DominionCulture/reconcile");
    Log("DominionCulture: reconciliation=%d", ok ? 1 : 0);
    return ok;
}

// Shared province-recipient scoring: preserve native branches and numerical weights.
static int __cdecl RecipientPrimaryMatches(void* country, void* culture)
{
    __try { return country && culture && IsPrimaryCultureForCountry(country, culture) ? 1 : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        __try { return country && *(void**)((char*)country + OFF_COUNTRY_PRIMARY) == culture; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static void* __cdecl RecipientBestPrimary(void* country, void* culture)
{
    void* selected = RebelTargetPrimary(country, culture);
    if (selected) return selected;
    __try { return country ? *(void**)((char*)country + OFF_COUNTRY_PRIMARY) : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
static int CallNativeUnionExclusion(void* candidate)
{
    unsigned pair[2] = {};
    __try { pair[0] = *(unsigned*)((char*)candidate + 0x1C); pair[1] = *(unsigned*)((char*)candidate + 0x20); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    DWORD fn = g_base + 0x15DDA0; int result = 0;
    __asm {
        lea eax, pair
        call fn
        movzx eax, al
        mov result, eax
    }
    return result;
}
static int __cdecl RecipientUnionExclusion(void* candidate, void* faction)
{
    __try
    {
        if (!candidate || !faction) return 0;
        void* members[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned n = CopyPrimarySet(candidate, members, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        if (n < 2) return CallNativeUnionExclusion(candidate);
        void* rebelCulture = *(void**)((char*)faction + 0x4C);
        void* rebelGroup = rebelCulture ? *(void**)((char*)rebelCulture + 0x50) : 0;
        unsigned unionIndex = rebelGroup ? *(unsigned*)((char*)rebelGroup + 0x20) : 0;
        unsigned countryIndex = *(unsigned*)((char*)candidate + 0x20);
        if (!unionIndex || countryIndex != unionIndex) return 0;
        // The native caller has already established that this candidate exists.
        // The native scan includes the candidate itself, so a candidate primary
        // group with this union is sufficient to satisfy the relevant scan.
        for (unsigned i = 0; i < n; ++i)
        {
            void* g = members[i] ? *(void**)((char*)members[i] + 0x50) : 0;
            if (g && *(unsigned*)((char*)g + 0x20) == unionIndex) return 1;
        }
        return 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return candidate ? CallNativeUnionExclusion(candidate) : 0; }
}
static void* g_recipientTramp[8];
static void* g_recipientResume[8];
__declspec(align(16)) static unsigned char g_recipientCode[8][32];
__declspec(naked) static void RecipientEligibilityThunk() { __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]

        mov eax, [esi+4]
        mov eax, [eax+4Ch]
        mov [esi+28], eax
        push eax
        push dword ptr [esi+16]
        call RecipientPrimaryMatches
        add esp, 8
        and dword ptr [esi+32], 0FFFFFFBFh
        test eax, eax
        jz eligibilityDone
        or dword ptr [esi+32], 40h
    eligibilityDone:
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_recipientResume+0]
} }
__declspec(naked) static void RecipientPrimaryThunk1() { __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]

        mov eax, [esi+4]
        push dword ptr [eax+4Ch]
        push dword ptr [esi+16]
        call RecipientBestPrimary
        add esp, 8
        mov [esi+28], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_recipientResume+4]
} }
__declspec(naked) static void RecipientPrimaryThunk2() { __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]

        mov eax, [esi+4]
        push dword ptr [eax+4Ch]
        push dword ptr [esi+16]
        call RecipientBestPrimary
        add esp, 8
        mov [esi+24], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_recipientResume+8]
} }
__declspec(naked) static void RecipientPrimaryThunk3() { __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]

        mov eax, [esi+20]
        push dword ptr [eax+4Ch]
        push dword ptr [esi+16]
        call RecipientBestPrimary
        add esp, 8
        mov [esi+28], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_recipientResume+12]
} }
__declspec(naked) static void RecipientPrimaryThunk4() { __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]

        mov eax, [esi+4]
        push dword ptr [eax+4Ch]
        push dword ptr [esi+16]
        call RecipientBestPrimary
        add esp, 8
        mov [esi+20], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_recipientResume+16]
} }
__declspec(naked) static void RecipientOwnerThunk5() { __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]

        push dword ptr [esi+28]
        push dword ptr [esi+24]
        call RecipientPrimaryMatches
        add esp, 8
        and dword ptr [esi+32], 0FFFFFFBFh
        test eax, eax
        jz ownerDone5
        or dword ptr [esi+32], 40h
    ownerDone5:
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_recipientResume+20]
} }
__declspec(naked) static void RecipientOwnerThunk6() { __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]

        push dword ptr [esi+24]
        push dword ptr [esi+28]
        call RecipientPrimaryMatches
        add esp, 8
        and dword ptr [esi+32], 0FFFFFFBFh
        test eax, eax
        jz ownerDone6
        or dword ptr [esi+32], 40h
    ownerDone6:
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_recipientResume+24]
} }
__declspec(naked) static void RecipientUnionThunk() { __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]

        push dword ptr [esi+4]
        push dword ptr [esi+16]
        call RecipientUnionExclusion
        add esp, 8
        mov [esi+28], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_recipientResume+28]
} }
static bool InstallRecipientPrimary()
{
    static const unsigned char a[] = {0x8B,0x46,0x4C,0x3B,0x83,0x64,0x0E,0,0,0x0F,0x85,0xB5,0x02,0,0};
    static const unsigned char b[] = {0x8B,0x83,0x64,0x0E,0,0,0x8B,0x4E,0x4C};
    static const unsigned char c[] = {0x8B,0x8B,0x64,0x0E,0,0,0x8B,0x46,0x4C};
    static const unsigned char d[] = {0x8B,0x83,0x64,0x0E,0,0,0x8B,0x4A,0x4C};
    static const unsigned char e[] = {0x8B,0x93,0x64,0x0E,0,0,0x8B,0x4E,0x4C};
    static const unsigned char f[] = {0x39,0x81,0x64,0x0E,0,0,0xE9,0xE0,0,0,0};
    static const unsigned char g[] = {0x39,0x88,0x64,0x0E,0,0,0x74,0x06};
    static const unsigned char h[] = {0x8D,0x44,0x24,0x20,0xE8,0x95,0x8D,0x07,0,0x84,0xC0};
    const DWORD rvas[] = {0x0E4E53,0x0E4EC9,0x0E4F26,0x0E4F9B,0x0E5017,0x0E4F5F,0x0E5044,0x0E5002};
    const unsigned char* sigs[] = {a,b,c,d,e,f,g,h};
    const unsigned sizes[] = {sizeof(a),sizeof(b),sizeof(c),sizeof(d),sizeof(e),sizeof(f),sizeof(g),sizeof(h)};
    const unsigned steal[] = {9,6,6,6,6,6,6,9};
    void* thunks[] = {(void*)&RecipientEligibilityThunk,(void*)&RecipientPrimaryThunk1,
      (void*)&RecipientPrimaryThunk2,(void*)&RecipientPrimaryThunk3,(void*)&RecipientPrimaryThunk4,
      (void*)&RecipientOwnerThunk5,(void*)&RecipientOwnerThunk6,(void*)&RecipientUnionThunk};
    for (unsigned i=0; i<8; ++i) if (memcmp((void*)(g_base+rvas[i]), sigs[i], sizes[i]))
    { Log("RecipientPrimary: signature mismatch rva=%08X",rvas[i]); return false; }
    for (unsigned i=0; i<8; ++i) g_recipientResume[i]=(void*)(g_base+rvas[i]+steal[i]);
    for (unsigned i=0; i<8; ++i)
    {
        if (!StealToTrampoline(rvas[i],steal[i],g_recipientCode[i],sizeof(g_recipientCode[i]),
            sigs[i],thunks[i],&g_recipientTramp[i],"RecipientPrimary"))
        {
            for (unsigned j=0; j<i; ++j)
            {
                void* site=(void*)(g_base+rvas[j]); DWORD old=0;
                if (VirtualProtect(site,steal[j],PAGE_EXECUTE_READWRITE,&old))
                { memcpy(site,sigs[j],steal[j]); DWORD ignored=0; VirtualProtect(site,steal[j],old,&ignored);
                  FlushInstructionCache(GetCurrentProcess(),site,steal[j]); }
                else Log("RecipientPrimary: rollback failed rva=%08X",rvas[j]);
            }
            Log("RecipientPrimary: installation failed at rva=%08X",rvas[i]); return false;
        }
    }
    Log("RecipientPrimary: all 8 selector patches installed"); return true;
}

// Keep native owner-change gates and accepted list; extend the POP exemption
// to the groups of every current primary of the new owner.
static int __cdecl ConquestCultureExempt(void* country, void* culture)
{
    __try
    {
        if (!country || !culture) return 0;
        if (*(void**)((char*)country + OFF_COUNTRY_PRIMARY) == culture) return 1;
        void* group = *(void**)((char*)culture + 0x50);
        if (group && CountryHasCultureGroup(country, group)) return 1;
        return 0; // Original scalar-group and accepted checks still run.
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        __try { return country && *(void**)((char*)country + OFF_COUNTRY_PRIMARY) == culture; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static void* g_conquestCultureTrampoline;
static void* g_conquestCultureContinue;
__declspec(align(16)) static unsigned char g_conquestCultureCode[32];
__declspec(naked) static void ConquestCultureThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi+24] // original ECX: POP culture
        push dword ptr [esi+20] // original EDX: new owner
        call ConquestCultureExempt
        add esp, 8
        and dword ptr [esi+32], 0FFFFFFBFh
        test eax, eax
        jz conquestDone
        or dword ptr [esi+32], 40h
    conquestDone:
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_conquestCultureContinue]
    }
}
static bool InstallConquestCultureExemption()
{
    const DWORD rva = 0x0B5472;
    static const unsigned char expected[] = {0x39,0x8A,0x64,0x0E,0,0,0x74,0x5E,0x8B,0x13};
    if (memcmp((void*)(g_base+rva),expected,sizeof(expected)))
    { Log("ConquestCulture: signature mismatch"); return false; }
    g_conquestCultureContinue = (void*)(g_base+rva+6);
    bool ok=StealToTrampoline(rva,6,g_conquestCultureCode,sizeof(g_conquestCultureCode),
        expected,(void*)&ConquestCultureThunk,&g_conquestCultureTrampoline,"ConquestCulture");
    Log("ConquestCulture: all primary groups=%d", ok ? 1 : 0);
    return ok;
}


// Select a representative culture only for the native movement wording check.
// The target country must itself be the union of at least one primary group.
static void* __cdecl MovementUnionPrimary(void* country, unsigned targetIndex)
{
    __try {
        if (!country) return 0;
        void* scalar = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
        if (!targetIndex) return scalar;
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        for (unsigned i = 0; i < count; ++i) {
            void* group = cultures[i] ? *(void**)((char*)cultures[i] + 0x50) : 0;
            if (group && *(unsigned*)((char*)group + 0x20) == targetIndex)
                return cultures[i];
        }
        return scalar;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        __try { return country ? *(void**)((char*)country + OFF_COUNTRY_PRIMARY) : 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static void* g_movementNameTrampoline;
static void* g_movementDescTrampoline;
static void* g_movementNameContinue;
static void* g_movementDescContinue;
__declspec(align(16)) static unsigned char g_movementNameCode[32];
__declspec(align(16)) static unsigned char g_movementDescCode[32];
__declspec(naked) static void MovementUnionNameThunk() { __asm {
    pushfd
    pushad
    mov esi, esp
    and esp, -16
    sub esp, 512
    fxsave [esp]
    mov eax, [esi] // saved EDI: movement
    push dword ptr [eax+14h] // movement target index
    push dword ptr [esi+28] // saved EAX: target country
    call MovementUnionPrimary
    add esp, 8
    mov [esi+28], eax
    fxrstor [esp]
    mov esp, esi
    popad
    popfd
    jmp dword ptr [g_movementNameContinue]
} }
__declspec(naked) static void MovementUnionDescThunk() { __asm {
    pushfd
    pushad
    mov esi, esp
    and esp, -16
    sub esp, 512
    fxsave [esp]
    mov eax, [esi+4] // saved ESI: movement
    push dword ptr [eax+14h] // movement target index
    push dword ptr [esi+24] // saved ECX: target country
    call MovementUnionPrimary
    add esp, 8
    mov [esi+24], eax
    fxrstor [esp]
    mov esp, esi
    popad
    popfd
    jmp dword ptr [g_movementDescContinue]
} }
static bool InstallMovementUnionWording()
{
    const DWORD nameRva = 0x071E7E, descRva = 0x072D53;
    static const unsigned char nameSig[] = {0x8B,0x80,0x64,0x0E,0,0,0x8B,0x40,0x50,0x8B,0x50,0x1C,0x8B,0x40,0x20,0x3B,0x47,0x14};
    static const unsigned char descSig[] = {0x8B,0x89,0x64,0x0E,0,0,0x8B,0x56,0x10,0x8B,0x49,0x50,0x89,0x55,0xEC};
    if (memcmp((void*)(g_base+nameRva),nameSig,sizeof(nameSig)) ||
        memcmp((void*)(g_base+descRva),descSig,sizeof(descSig))) {
        Log("MovementUnionWording: signature mismatch; native wording retained"); return false;
    }
    g_movementNameContinue = (void*)(g_base+nameRva+6);
    g_movementDescContinue = (void*)(g_base+descRva+6);
    if (!StealToTrampoline(nameRva,6,g_movementNameCode,sizeof(g_movementNameCode),
        nameSig,(void*)&MovementUnionNameThunk,&g_movementNameTrampoline,"MovementUnionName")) return false;
    if (!StealToTrampoline(descRva,6,g_movementDescCode,sizeof(g_movementDescCode),
        descSig,(void*)&MovementUnionDescThunk,&g_movementDescTrampoline,"MovementUnionDesc")) {
        void* site=(void*)(g_base+nameRva); DWORD old=0;
        if (VirtualProtect(site,6,PAGE_EXECUTE_READWRITE,&old)) {
            memcpy(site,nameSig,6); DWORD ignored=0; VirtualProtect(site,6,old,&ignored);
            FlushInstructionCache(GetCurrentProcess(),site,6);
        } else Log("MovementUnionWording: name rollback failed");
        Log("MovementUnionWording: description hook failed"); return false;
    }
    Log("MovementUnionWording: name and description hooks installed"); return true;
}


// The two 32-bit culture fields form the game's signed fixed-point value.
// Return the culture with the maximum value, keeping the scalar on ties if it
// is still a member. The native code uses that same object for the tooltip.
static void* __cdecl MovementRadicalismPrimary(void* country)
{
    __try {
        if (!country) return 0;
        void* scalar = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        void* best = 0;
        __int64 value = 0;
        for (unsigned i=0; i<count; ++i) {
            if (!cultures[i]) continue;
            __int64 v; memcpy(&v, (char*)cultures[i]+0x90, sizeof(v));
            if (!best || v > value || (v == value && cultures[i] == scalar)) {
                best = cultures[i]; value = v;
            }
        }
        return best ? best : scalar;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        __try { return country ? *(void**)((char*)country + OFF_COUNTRY_PRIMARY) : 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static void* g_radicalismTrampoline[3];
static void* g_radicalismContinue[3];
__declspec(align(16)) static unsigned char g_radicalismCode[3][32];
__declspec(naked) static void MovementRadicalismCalcThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+24]
    call MovementRadicalismPrimary
    add esp,4
    mov [esi+24],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_radicalismContinue]
} }
__declspec(naked) static void MovementRadicalismValueThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+28]
    call MovementRadicalismPrimary
    add esp,4
    mov [esi+28],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_radicalismContinue+4]
} }
__declspec(naked) static void MovementRadicalismCultureThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+4]
    call MovementRadicalismPrimary
    add esp,4
    mov [esi+4],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_radicalismContinue+8]
} }

static void* g_radicalismRefreshTrampoline;
static void* g_radicalismRefreshContinue;
__declspec(align(16)) static unsigned char g_radicalismRefreshCode[32];
// ECX is the movement target country; the overwritten instruction replaces it
// with that country's primary culture. Use the same representative as the
// existing calculation and tooltip hooks.
__declspec(naked) static void MovementRadicalismRefreshThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi+24]
        call MovementRadicalismPrimary
        add esp, 4
        mov [esi+24], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_radicalismRefreshContinue]
    }
}
static bool InstallMovementRadicalismRefresh()
{
    static const unsigned char expected[] = {
        0x8B,0x89,0x64,0x0E,0,0,
        0x8B,0x91,0x90,0,0,0,
        0x01,0x56,0x20,0x8B,0x89,0x94,0,0,0
    };
    const DWORD rva = 0x140D80;
    if (memcmp((void*)(g_base+rva), expected, sizeof(expected))) {
        Log("MovementRadicalismRefresh: signature mismatch");
        return false;
    }
    g_radicalismRefreshContinue = (void*)(g_base+rva+6);
    bool ok = StealToTrampoline(rva, 6, g_radicalismRefreshCode,
        sizeof(g_radicalismRefreshCode), expected, (void*)&MovementRadicalismRefreshThunk,
        &g_radicalismRefreshTrampoline, "MovementRadicalismRefresh");
    Log("MovementRadicalismRefresh: installed=%d", ok ? 1 : 0);
    return ok;
}


static bool InstallMovementRadicalism()
{
    static const DWORD rvas[3]={0x0724A8,0x072953,0x0729D4};
    static const unsigned char sig0[]={0x8B,0x89,0x64,0x0E,0,0,0x8B,0x91,0x90,0,0,0,0x01,0x56,0x20};
    static const unsigned char sig1[]={0x8B,0x80,0x64,0x0E,0,0,0x8B,0x88,0x90,0,0,0,0x8B,0x80,0x94,0,0,0};
    static const unsigned char sig2[]={0x8B,0xB6,0x64,0x0E,0,0,0x56,0x8D,0xB5,0x18,0xFF,0xFF,0xFF};
    const unsigned char* sigs[3]={sig0,sig1,sig2};
    const unsigned lengths[3]={sizeof(sig0),sizeof(sig1),sizeof(sig2)};
    void* thunks[3]={(void*)&MovementRadicalismCalcThunk,(void*)&MovementRadicalismValueThunk,(void*)&MovementRadicalismCultureThunk};
    for (unsigned i=0;i<3;++i) {
        if (memcmp((void*)(g_base+rvas[i]),sigs[i],lengths[i])) {
            Log("MovementRadicalism: signature mismatch at %08X; native retained",rvas[i]); return false;
        }
        g_radicalismContinue[i]=(void*)(g_base+rvas[i]+6);
    }
    for (unsigned i=0;i<3;++i) {
        if (!StealToTrampoline(rvas[i],6,g_radicalismCode[i],sizeof(g_radicalismCode[i]),sigs[i],thunks[i],&g_radicalismTrampoline[i],"MovementRadicalism")) {
            for (unsigned j=0;j<i;++j) {
                void* site=(void*)(g_base+rvas[j]); DWORD old=0;
                if (VirtualProtect(site,6,PAGE_EXECUTE_READWRITE,&old)) {
                    memcpy(site,sigs[j],6); DWORD ignored=0; VirtualProtect(site,6,old,&ignored);
                    FlushInstructionCache(GetCurrentProcess(),site,6);
                } else Log("MovementRadicalism: rollback failed at %08X",rvas[j]);
            }
            Log("MovementRadicalism: installation failed at %08X",rvas[i]); return false;
        }
    }
    Log("MovementRadicalism: maximum primary culture for calculation and tooltip installed"); return true;
}


// Associate the random name culture only with the leader under construction on
// this thread. Named/scripted and historical paths keep native portrait logic.
struct LeaderCulturePending { void* leader; void* country; void* culture; };
__declspec(thread) static LeaderCulturePending g_leaderCulturePending = {};
static void __cdecl ClearLeaderCulturePending() { g_leaderCulturePending = {}; }
static void* __cdecl LeaderNamePrimary(void* country, void* leader, DWORD caller)
{
    ClearLeaderCulturePending();
    __try {
        if (!country) return 0;
        void* scalar = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        void* selected = scalar;
        if (count == 1) selected = cultures[0];
        else if (count > 1) {
            typedef unsigned (__stdcall* tGameRandom)(const char*, unsigned);
            tGameRandom random = (tGameRandom)(g_base + 0x5B7950);
            const unsigned range = 0x80000000u;
            const unsigned limit = range - range % count;
            unsigned draw;
            do { draw = random(0, 0); } while (draw >= limit);
            selected = cultures[draw % count];
        }
        if (leader && selected && (caller == g_base+0x1DCF3E || caller == g_base+0x0E3992)) {
            g_leaderCulturePending.leader=leader;
            g_leaderCulturePending.country=country;
            g_leaderCulturePending.culture=selected;
        }
        return selected;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ClearLeaderCulturePending();
        __try { return country ? *(void**)((char*)country + OFF_COUNTRY_PRIMARY) : 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static void* __cdecl LeaderPortraitPrimary(void* country, void* leader, DWORD caller)
{
    LeaderCulturePending pending = g_leaderCulturePending;
    ClearLeaderCulturePending();
    __try {
        if (!country) return 0;
        if ((caller == g_base+0x1DCF9E || caller == g_base+0x0E39DB) &&
            pending.leader == leader && pending.country == country && pending.culture)
            return pending.culture;
        return *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        __try { return country ? *(void**)((char*)country + OFF_COUNTRY_PRIMARY) : 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static void* g_leaderPairTrampoline[4];
static void* g_leaderPairContinue[4];
static void* g_leaderNamedRebelContinue;
__declspec(align(16)) static unsigned char g_leaderPairCode[4][32];
__declspec(naked) static void LeaderNamePrimaryThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8]       // name generator frame; caller EDI was saved at EBP-24h
    push dword ptr [eax+4] // name generator return address
    push dword ptr [eax-24h] // caller EDI: leader being constructed
    push dword ptr [esi+4] // name generator ESI: country
    call LeaderNamePrimary
    add esp,12
    mov [esi+16],eax      // name generator EBX: selected culture
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_leaderPairContinue]
} }
__declspec(naked) static void LeaderPortraitGeneralThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8]
    push dword ptr [eax+4] // portrait function return address
    push dword ptr [esi]   // EDI: leader
    push dword ptr [esi+28] // EAX: country
    call LeaderPortraitPrimary
    add esp,12
    mov [esi+28],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_leaderPairContinue+4]
} }
__declspec(naked) static void LeaderPortraitAdmiralThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8]
    push dword ptr [eax+4]
    push dword ptr [esi]
    push dword ptr [esi+28]
    call LeaderPortraitPrimary
    add esp,12
    mov [esi+28],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_leaderPairContinue+8]
} }
// Rebel creation can skip generated names. Clear stale state before that branch.
__declspec(naked) static void LeaderRebelNameGateThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    call ClearLeaderCulturePending
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    cmp dword ptr [ebp+20h],0
    jne named
    jmp dword ptr [g_leaderPairContinue+12]
  named:
    jmp dword ptr [g_leaderNamedRebelContinue]
} }
static bool InstallLeaderNamePrimary()
{
    static const unsigned char a[]={0x8B,0x9E,0x64,0x0E,0,0,0x8B,0x43,0x50,0x8B,0x8E,0xB0,0x14,0,0};
    static const unsigned char b[]={0x8B,0x80,0x64,0x0E,0,0,0x8B,0x48,0x50};
    static const unsigned char c[]={0x8B,0x80,0x64,0x0E,0,0,0x8B,0x40,0x50};
    static const unsigned char d[]={0x83,0x7D,0x20,0,0x75,0x41};
    static const unsigned char namesig[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    static const unsigned char rngsig[]={0x55,0x8B,0xEC,0x83,0xE4,0xF8};
    static const unsigned char caller1[]={0xE8,0xC2,0xA8,0xF5,0xFF};
    static const unsigned char caller2[]={0xE8,0x6E,0x3E,0x05,0};
    static const unsigned char portrait1[]={0xE8,0x92,0xB0,0xFD,0xFF};
    static const unsigned char portrait2[]={0xE8,0x55,0x46,0x0D,0};
    const DWORD rva[]={0x137838,0x1B81A9,0x1B81F9,0x0E3977};
    const unsigned char* sig[]={a,b,c,d};
    const size_t lengths[]={sizeof(a),sizeof(b),sizeof(c),sizeof(d)};
    void* thunks[]={(void*)&LeaderNamePrimaryThunk,(void*)&LeaderPortraitGeneralThunk,
                    (void*)&LeaderPortraitAdmiralThunk,(void*)&LeaderRebelNameGateThunk};
    if (memcmp((void*)(g_base+0x137800),namesig,sizeof(namesig)) ||
        memcmp((void*)(g_base+0x5B7950),rngsig,sizeof(rngsig)) ||
        memcmp((void*)(g_base+0x1DCF39),caller1,sizeof(caller1)) ||
        memcmp((void*)(g_base+0x0E398D),caller2,sizeof(caller2)) ||
        memcmp((void*)(g_base+0x1DCF99),portrait1,sizeof(portrait1)) ||
        memcmp((void*)(g_base+0x0E39D6),portrait2,sizeof(portrait2))) {
        Log("LeaderNamePrimary: caller or RNG signature mismatch; native retained"); return false;
    }
    for (int i=0;i<4;++i) {
        if (memcmp((void*)(g_base+rva[i]),sig[i],lengths[i])) {
            Log("LeaderNamePrimary: signature mismatch site=%d",i); return false;
        }
        g_leaderPairContinue[i]=(void*)(g_base+rva[i]+6);
    }
    g_leaderNamedRebelContinue=(void*)(g_base+0x0E39BE);
    int installed=0;
    for (;installed<4;++installed) {
        if (!StealToTrampoline(rva[installed],6,g_leaderPairCode[installed],
            sizeof(g_leaderPairCode[installed]),sig[installed],thunks[installed],
            &g_leaderPairTrampoline[installed],"LeaderNamePrimary")) break;
    }
    if (installed != 4) {
        while (--installed >= 0) {
            void* site=(void*)(g_base+rva[installed]); DWORD old=0;
            if (VirtualProtect(site,6,PAGE_EXECUTE_READWRITE,&old)) {
                memcpy(site,sig[installed],6); DWORD ignored; VirtualProtect(site,6,old,&ignored);
                FlushInstructionCache(GetCurrentProcess(),site,6);
            } else Log("LeaderNamePrimary: rollback failed site=%d",installed);
        }
        return false;
    }
    Log("LeaderNamePrimary: paired generated leader names and portraits installed");
    return true;
}
// In the release-nation UI, compare only with the union tag of the candidate.
// Return a representative primary whose group has that union, or the native
// scalar; the vanilla instruction sequence still does the final comparison.
static void* __cdecl ReleaseUnionPrimary(void* country, unsigned unionIndex)
{
    __try {
        if (!country) return 0;
        void* scalar=*(void**)((char*)country+OFF_COUNTRY_PRIMARY);
        if (!unionIndex) return scalar;
        void* members[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned n=CopyPrimarySet(country,members,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        for (unsigned i=0;i<n;++i) {
            void* g=members[i] ? *(void**)((char*)members[i]+0x50) : 0;
            if (g && *(unsigned*)((char*)g+0x20)==unionIndex) return members[i];
        }
        return scalar;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        __try { return country ? *(void**)((char*)country+OFF_COUNTRY_PRIMARY) : 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static bool ReleaseHasPrimaryUnion(void* country, unsigned unionIndex)
{
    if (!country || !unionIndex) return false;
    void* culture=ReleaseUnionPrimary(country,unionIndex);
    void* group=culture ? *(void**)((char*)culture+0x50) : 0;
    return group && *(unsigned*)((char*)group+0x20)==unionIndex;
}
static int CallNativeReleaseUnion(void* pair)
{
    DWORD fn=g_base+0x15DDA0; int result=0;
    __asm {
        mov eax,pair
        call fn
        movzx eax,al
        mov result,eax
    }
    return result;
}
static int __cdecl ReleaseExistingUnion(void* pair)
{
    __try {
        if (!pair) return 0;
        unsigned target=*(unsigned*)((char*)pair+4);
        void* manager=*(void**)(g_base+RVA_COUNTRIES_VECTOR);
        if (!manager || !target) return CallNativeReleaseUnion(pair);
        unsigned count=*(unsigned*)manager;
        void** entries=*(void***)((char*)manager+4);
        if (!entries || !count || count>65536 || target>=count || !entries[target])
            return CallNativeReleaseUnion(pair);
        // If this target is not its own cultural union the UI ignores H;
        // retain its exact vanilla behavior and avoid an unnecessary scan.
        if (!ReleaseHasPrimaryUnion(entries[target],target)) return CallNativeReleaseUnion(pair);
        for (unsigned i=0;i<count;++i) {
            void* entry=entries[i];
            if (!entry) return CallNativeReleaseUnion(pair);
            unsigned index=*(unsigned*)((char*)entry+0x20);
            if (index>=count || !entries[index]) return CallNativeReleaseUnion(pair);
            void* existing=entries[index];
            uintptr_t begin=*(uintptr_t*)((char*)existing+0x9D8);
            uintptr_t end=*(uintptr_t*)((char*)existing+0x9DC);
            if (end>begin && ReleaseHasPrimaryUnion(existing,target)) return 1;
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return pair ? CallNativeReleaseUnion(pair) : 0; }
}
static void* g_releaseUnionTramp[4];
static void* g_releaseUnionResume[4];
__declspec(align(16)) static unsigned char g_releaseUnionCode[4][32];
__declspec(naked) static void ReleaseUnionTargetThunk1() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+24] // original ECX: target index
    push dword ptr [esi+28] // original EAX: target country
    call ReleaseUnionPrimary
    add esp,8
    mov [esi+20],eax // original EDX result
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_releaseUnionResume]
} }
__declspec(naked) static void ReleaseUnionExistingThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+28] // original EAX: target tag/index pair
    call ReleaseExistingUnion
    add esp,4
    mov [esi+28],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_releaseUnionResume+4]
} }
__declspec(naked) static void ReleaseUnionTargetThunk2() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+4] // original ESI: target tag/index pair
    push dword ptr [eax+4]
    push dword ptr [esi+24] // original ECX: target country
    call ReleaseUnionPrimary
    add esp,8
    mov [esi+20],eax // original EDX result
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_releaseUnionResume+8]
} }
__declspec(naked) static void ReleaseUnionOwnerThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+4] // original ESI: target tag/index pair
    push dword ptr [eax+4]
    push dword ptr [esi+20] // original EDX: owner country
    call ReleaseUnionPrimary
    add esp,8
    mov [esi+24],eax // original ECX result
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_releaseUnionResume+12]
} }
static bool InstallReleaseUnionFilter()
{
    static const DWORD rvas[4]={0x2DDEB1,0x2DDED0,0x2DDEF5,0x2DDF0D};
    static const unsigned char a[]={0x8B,0x90,0x64,0x0E,0,0,0x8B,0x42,0x50,0x39,0x48,0x20,0x8B,0x50,0x1C};
    static const unsigned char b[]={0xE8,0xCB,0xFE,0xE7,0xFF,0x84,0xC0,0x0F,0x94,0x45,0xEF};
    static const unsigned char c[]={0x8B,0x91,0x64,0x0E,0,0,0x8B,0x42,0x50,0x8B,0x48,0x1C};
    static const unsigned char d[]={0x8B,0x8A,0x64,0x0E,0,0,0x8B,0x51,0x50,0x8B,0x4A,0x1C};
    const unsigned char* sigs[4]={a,b,c,d};
    const unsigned sizes[4]={sizeof(a),sizeof(b),sizeof(c),sizeof(d)};
    const unsigned steals[4]={6,5,6,6};
    void* hooks[4]={(void*)&ReleaseUnionTargetThunk1,(void*)&ReleaseUnionExistingThunk,
        (void*)&ReleaseUnionTargetThunk2,(void*)&ReleaseUnionOwnerThunk};
    for (unsigned i=0;i<4;++i) {
        if (memcmp((void*)(g_base+rvas[i]),sigs[i],sizes[i])) {
            Log("ReleaseUnionFilter: signature mismatch at %08X; native retained",rvas[i]); return false;
        }
        g_releaseUnionResume[i]=(void*)(g_base+rvas[i]+steals[i]);
    }
    for (unsigned i=0;i<4;++i) {
        // The copied CALL trampoline at site 1 is deliberately never executed;
        // the replacement calls the native helper explicitly when appropriate.
        if (!StealToTrampoline(rvas[i],steals[i],g_releaseUnionCode[i],sizeof(g_releaseUnionCode[i]),
            sigs[i],hooks[i],&g_releaseUnionTramp[i],"ReleaseUnionFilter")) {
            for (unsigned j=0;j<i;++j) {
                void* site=(void*)(g_base+rvas[j]); DWORD old=0;
                if (VirtualProtect(site,steals[j],PAGE_EXECUTE_READWRITE,&old)) {
                    memcpy(site,sigs[j],steals[j]); DWORD ignored=0; VirtualProtect(site,steals[j],old,&ignored);
                    FlushInstructionCache(GetCurrentProcess(),site,steals[j]);
                } else Log("ReleaseUnionFilter: rollback failed at %08X",rvas[j]);
            }
            Log("ReleaseUnionFilter: installation failed at %08X",rvas[i]); return false;
        }
    }
    Log("ReleaseUnionFilter: all four local hooks installed"); return true;
}


// Shared cultural-group predicate for the two po_clear_union_sphere paths.
// A country is counted once even when several primary groups overlap.
static int __cdecl HegemonySharePrimaryGroup(void* candidate, void* reference)
{
    __try {
        if (!candidate || !reference) return 0;
        void* a=*(void**)((char*)candidate+OFF_COUNTRY_PRIMARY);
        void* b=*(void**)((char*)reference+OFF_COUNTRY_PRIMARY);
        // Fast path preserves vanilla scalar behavior and avoids set scans
        // for the common case of equal native groups.
        if (a && b && *(void**)((char*)a+0x50)==*(void**)((char*)b+0x50)) return 1;
        void* left[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        void* right[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned n=CopyPrimarySet(candidate,left,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        unsigned m=CopyPrimarySet(reference,right,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        if (!n && a) left[n++]=a;
        if (!m && b) right[m++]=b;
        for (unsigned i=0;i<n;++i) {
            void* g=left[i] ? *(void**)((char*)left[i]+0x50) : 0;
            if (!g) continue;
            for (unsigned j=0;j<m;++j)
                if (right[j] && *(void**)((char*)right[j]+0x50)==g) return 1;
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        __try {
            void* a=candidate ? *(void**)((char*)candidate+OFF_COUNTRY_PRIMARY) : 0;
            void* b=reference ? *(void**)((char*)reference+OFF_COUNTRY_PRIMARY) : 0;
            return a && b && *(void**)((char*)a+0x50)==*(void**)((char*)b+0x50);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static void* g_hegemonyTramp[2];
static void* g_hegemonyResume[2];
__declspec(align(16)) static unsigned char g_hegemonyCode[2][32];
__declspec(naked) static void HegemonyApplyThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+16] // saved EBX: war goal
    mov eax,[eax+1Ch] // reference country index
    mov edx,[esi+24] // saved ECX: country array
    push dword ptr [edx+eax*4]
    mov eax,[esi+4] // saved ESI: candidate index
    push dword ptr [edx+eax*4]
    call HegemonySharePrimaryGroup
    add esp,8
    and dword ptr [esi+32],0FFFFFFBFh
    test eax,eax
    jz hegemonyApplyDone
    or dword ptr [esi+32],40h
hegemonyApplyDone:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    mov [esp+40h],esi // original displaced instruction; preserves flags
    jmp dword ptr [g_hegemonyResume]
} }
__declspec(naked) static void HegemonyCostThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8] // saved EBP
    mov eax,[eax+8] // war goal
    mov eax,[eax+1Ch] // reference country index
    mov edx,[esi+24] // saved ECX: country array
    push dword ptr [edx+eax*4]
    mov eax,[esi] // saved EDI: candidate index
    push dword ptr [edx+eax*4]
    call HegemonySharePrimaryGroup
    add esp,8
    and dword ptr [esi+32],0FFFFFFBFh
    test eax,eax
    jz hegemonyCostDone
    or dword ptr [esi+32],40h
hegemonyCostDone:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    mov ebx,[esp+0Ch] // original displaced instruction; preserves flags
    jmp dword ptr [g_hegemonyResume+4]
} }
static bool InstallHegemonyPrimaryGroups()
{
    static const DWORD rvas[2]={0x54EE73,0x551DA2};
    static const unsigned char applySig[]={0x89,0x74,0x24,0x40,0x3B,0x57,0x50,0x0F,0x85,0xA3,0x01,0,0};
    static const unsigned char costSig[]={0x39,0x5E,0x50,0x8B,0x5C,0x24,0x0C,0x75,0x50};
    const unsigned char* sigs[2]={applySig,costSig};
    const unsigned sizes[2]={sizeof(applySig),sizeof(costSig)};
    void* hooks[2]={(void*)&HegemonyApplyThunk,(void*)&HegemonyCostThunk};
    for (unsigned i=0;i<2;++i) {
        if (memcmp((void*)(g_base+rvas[i]),sigs[i],sizes[i])) {
            Log("HegemonyPrimaryGroups: signature mismatch at %08X; native retained",rvas[i]); return false;
        }
        g_hegemonyResume[i]=(void*)(g_base+rvas[i]+7);
    }
    for (unsigned i=0;i<2;++i) {
        if (!StealToTrampoline(rvas[i],7,g_hegemonyCode[i],sizeof(g_hegemonyCode[i]),
            sigs[i],hooks[i],&g_hegemonyTramp[i],"HegemonyPrimaryGroups")) {
            for (unsigned j=0;j<i;++j) {
                void* site=(void*)(g_base+rvas[j]); DWORD old=0;
                if (VirtualProtect(site,7,PAGE_EXECUTE_READWRITE,&old)) {
                    memcpy(site,sigs[j],7); DWORD ignored=0; VirtualProtect(site,7,old,&ignored);
                    FlushInstructionCache(GetCurrentProcess(),site,7);
                } else Log("HegemonyPrimaryGroups: rollback failed at %08X",rvas[j]);
            }
            Log("HegemonyPrimaryGroups: installation failed at %08X",rvas[i]); return false;
        }
    }
    Log("HegemonyPrimaryGroups: apply and cost hooks installed"); return true;
}


// One crisis score component per directional accepted match and one for any
// common primary culture. Other score components remain in the native caller.
// A negative result falls back to the original native code.
static int __cdecl CrisisPrimaryScore(void* left, void* right)
{
    __try {
        if (!left || !right) return -1;
        void* a[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        void* b[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned na=CopyPrimarySet(left,a,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        unsigned nb=CopyPrimarySet(right,b,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        if (!na) { void* c=*(void**)((char*)left+OFF_COUNTRY_PRIMARY); if (c) a[na++]=c; }
        if (!nb) { void* c=*(void**)((char*)right+OFF_COUNTRY_PRIMARY); if (c) b[nb++]=c; }
        bool rightAcceptedByLeft=false, leftAcceptedByRight=false, common=false;
        void* node=*(void**)((char*)left+0xE54);
        unsigned guard=0;
        while (node) {
            if (++guard>4096) return -1;
            void* c=*(void**)node;
            for (unsigned i=0;i<nb;++i) if (b[i]==c) { rightAcceptedByLeft=true; break; }
            if (rightAcceptedByLeft) break;
            node=*(void**)((char*)node+8);
        }
        node=*(void**)((char*)right+0xE54);
        guard=0;
        while (node) {
            if (++guard>4096) return -1;
            void* c=*(void**)node;
            for (unsigned i=0;i<na;++i) if (a[i]==c) { leftAcceptedByRight=true; break; }
            if (leftAcceptedByRight) break;
            node=*(void**)((char*)node+8);
        }
        for (unsigned i=0;i<na && !common;++i)
            for (unsigned j=0;j<nb;++j)
                if (a[i]==b[j]) { common=true; break; }
        return (rightAcceptedByLeft ? 20000 : 0) + (leftAcceptedByRight ? 20000 : 0)
            + (common ? 40000 : 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static void* g_crisisCultureNative;
static void* g_crisisCultureResume;
__declspec(align(16)) static unsigned char g_crisisCultureCode[32];
__declspec(naked) static void CrisisPrimaryScoreThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8]       // original EBP
    push dword ptr [eax-28h] // second country
    push dword ptr [esi+16]  // original EBX: first country
    call CrisisPrimaryScore
    add esp,8
    test eax,eax
    js crisisNative
    mov edx,[esi]         // original EDI: score pointer
    add dword ptr [edx],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_crisisCultureResume]
crisisNative:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_crisisCultureNative]
} }
static bool InstallCrisisPrimaryScore()
{
    static const unsigned char expected[]={
      0x8b,0x83,0x54,0x0e,0x00,0x00,0x8b,0x55,0xd8,0x8b,0xb2,0x64,0x0e,0x00,0x00,0x85,
      0xc0,0x74,0x1a,0x8d,0xa4,0x24,0x00,0x00,0x00,0x00,0x39,0x30,0x74,0x09,0x8b,0x40,
      0x08,0x85,0xc0,0x75,0xf5,0xeb,0x06,0x81,0x07,0x20,0x4e,0x00,0x00,0x8b,0x82,0x54,
      0x0e,0x00,0x00,0x8b,0x8b,0x64,0x0e,0x00,0x00,0x85,0xc0,0x74,0x13,0x39,0x08,0x74,
      0x09,0x8b,0x40,0x08,0x85,0xc0,0x75,0xf5,0xeb,0x06,0x81,0x07,0x20,0x4e,0x00,0x00,
      0x3b,0xce,0x75,0x06,0x81,0x07,0x40,0x9c,0x00,0x00,0x80,0x7d,0xfb,0x00
    };
    const DWORD rva=0x26426;
    if (memcmp((void*)(g_base+rva),expected,sizeof(expected))) {
        Log("CrisisPrimaryScore: signature mismatch; native retained"); return false;
    }
    g_crisisCultureResume=(void*)(g_base+0x26480);
    bool ok=StealToTrampoline(rva,6,g_crisisCultureCode,sizeof(g_crisisCultureCode),
        expected,(void*)&CrisisPrimaryScoreThunk,&g_crisisCultureNative,"CrisisPrimaryScore");
    Log("CrisisPrimaryScore: hook=%d",ok ? 1 : 0);
    return ok;
}

// AI war-goal cultural weights: add only missing native once-per-category matches.
static int __cdecl AIWarCultureMask(void* actor, void* tag)
{
    __try {
        void* other=tag ? CountryByIndex(*(unsigned*)((char*)tag+4)) : 0;
        if (!actor || !other) return -1;
        void* a[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        void* b[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned n=CopyPrimarySet(actor,a,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        unsigned m=CopyPrimarySet(other,b,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        int result=0;
        for (unsigned i=0;i<n;++i) for (unsigned j=0;j<m;++j) {
            if (a[i]==b[j]) result|=1;
            if (a[i] && b[j] && *(void**)((char*)a[i]+0x50)==*(void**)((char*)b[j]+0x50)) result|=2;
        }
        return result;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static int __cdecl AIWarUnionCore(void* country,void* province)
{
    __try {
        if (!country || !province) return -1;
        unsigned char* begin=*(unsigned char**)((char*)province+0x148);
        unsigned char* end=*(unsigned char**)((char*)province+0x14c);
        if (!begin && !end) return 0;
        if (!begin || !end || end<begin || (unsigned)(end-begin)>0x100000 || ((end-begin)&7)) return -1;
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned n=CopyPrimarySet(country,cultures,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        for (unsigned i=0;i<n;++i) {
            void* g=cultures[i] ? *(void**)((char*)cultures[i]+0x50) : 0;
            unsigned tag=g ? *(unsigned*)((char*)g+0x20) : 0;
            if (!tag) continue;
            for (unsigned char* it=begin;it<end;it+=8) if (*(unsigned*)(it+4)==tag) return 1;
        }
        return 0;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static int __cdecl AIWarDominantPrimary(void* country,void* culture)
{
    __try {
        if (!country || !culture) return -1;
        void* a[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned n=CopyPrimarySet(country,a,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        for (unsigned i=0;i<n;++i) if (a[i]==culture) return 1;
        return 0;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static void* g_aiWarNative[5];
static void* g_aiWarTarget[5];
__declspec(align(16)) static unsigned char g_aiWarCode[5][32];
__declspec(naked) static void AIWarCountryThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8]
    push dword ptr [esi+16]
    push dword ptr [eax+0Ch]
    call AIWarCultureMask
    add esp,8
    mov edx,[esi+8]
    cmp eax,0
    jl aiCountryDone
    test eax,1
    jz aiCountryGroup
    cmp byte ptr [edx+17h],0
    je aiCountryExactAbsent
    mov dword ptr [edx-64h],10000
    jmp aiCountryGroup
aiCountryExactAbsent:
    mov dword ptr [edx-64h],100000
aiCountryGroup:
    cmp eax,0
    jl aiCountryDone
    test eax,2
    jz aiCountryDone
    cmp byte ptr [edx+17h],0
    je aiCountryGroupAbsent
    mov dword ptr [edx-5Ch],5000
    jmp aiCountryDone
aiCountryGroupAbsent:
    mov dword ptr [edx-5Ch],50000
aiCountryDone:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    mov eax,1000
    jmp dword ptr [g_aiWarTarget]
} }
__declspec(naked) static void AIWarCore1Thunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8]
    push dword ptr [esi]
    push dword ptr [eax-44h]
    call AIWarUnionCore
    add esp,8
    cmp eax,1
    je aiCore1Found
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiWarNative+4]
aiCore1Found:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiWarTarget+4]
} }
__declspec(naked) static void AIWarCore2Thunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8]
    push dword ptr [esi+28]
    push dword ptr [eax-44h]
    call AIWarUnionCore
    add esp,8
    cmp eax,1
    je aiCore2Found
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiWarNative+8]
aiCore2Found:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiWarTarget+8]
} }
static int __cdecl AIWarCore3Helper(unsigned index,void* province) { __try { return AIWarUnionCore(CountryByIndex(index),province); } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; } }
__declspec(naked) static void AIWarCore3Thunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+24]
    push dword ptr [esi]
    call AIWarCore3Helper
    add esp,8
    cmp eax,1
    je aiCore3Found
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiWarNative+12]
aiCore3Found:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiWarTarget+12]
} }
__declspec(naked) static void AIWarDominantThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+24]
    push dword ptr [esi+28]
    call AIWarDominantPrimary
    add esp,8
    cmp eax,1
    je aiDominantFound
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiWarNative+16]
aiDominantFound:
    or dword ptr [esi+32],40h
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiWarTarget+16]
} }
static bool InstallAIWarCulture()
{
    static const DWORD rvas[5]={0x446dc5,0x447115,0x44741e,0x447ccf,0x447f42};
    unsigned char sig[5][20]={
      {0xb8,0xe8,0x03,0,0,0x89,0x45,0xf4,0x39,0x7d,0xb0,0x0f,0x84,0x7f,0x0c,0,0,0x8b,0x45,0xb0},
      {0x8b,0x8f,0x4c,0x01,0,0,0x8b,0x87,0x48,0x01,0,0,0x83,0xc6,0x04,0x89,0x75,0xc4,0x3b,0xc1},
      {0x8b,0x88,0x4c,0x01,0,0,0x8b,0x80,0x48,0x01,0,0,0x83,0xc2,0x04,0x3b,0xc1,0x74,0xcf,0x39},
      {0x8b,0x91,0x4c,0x01,0,0,0x8b,0x81,0x48,0x01,0,0,0x3b,0xc2,0x74,0x13,0x8b,0x75,0xb4,0x39},
      {0x3b,0x88,0x64,0x0e,0,0,0x8b,0x0d,0xe8,0x88,0x25,0x01,0x8b,0x91,0xcc,0x0a,0,0,0x8b,0x4d}
    };
    AdjustPreferredAddress(sig[4],8);
    static const unsigned sizes[5]={5,6,6,6,6};
    void* thunks[5]={(void*)&AIWarCountryThunk,(void*)&AIWarCore1Thunk,(void*)&AIWarCore2Thunk,(void*)&AIWarCore3Thunk,(void*)&AIWarDominantThunk};
    for(unsigned i=0;i<5;++i) if(memcmp((void*)(g_base+rvas[i]),sig[i],20)) {
        Log("AIWarCulture: signature mismatch at %08X; native retained",rvas[i]);return false;
    }
    g_aiWarTarget[0]=(void*)(g_base+0x446dca);
    g_aiWarTarget[1]=(void*)(g_base+0x44723f);
    g_aiWarTarget[2]=(void*)(g_base+0x447441);
    g_aiWarTarget[3]=(void*)(g_base+0x447cf8);
    g_aiWarTarget[4]=(void*)(g_base+0x447f48);
    for(unsigned i=0;i<5;++i) if(!StealToTrampoline(rvas[i],sizes[i],g_aiWarCode[i],sizeof(g_aiWarCode[i]),sig[i],thunks[i],&g_aiWarNative[i],"AIWarCulture")) {
        for(unsigned j=0;j<i;++j) {void* site=(void*)(g_base+rvas[j]); DWORD old=0;
            if(VirtualProtect(site,sizes[j],PAGE_EXECUTE_READWRITE,&old)) {memcpy(site,sig[j],sizes[j]);DWORD tmp=0;VirtualProtect(site,sizes[j],old,&tmp);FlushInstructionCache(GetCurrentProcess(),site,sizes[j]);}
            else Log("AIWarCulture: rollback failed at %08X",rvas[j]); }
        Log("AIWarCulture: installation failed at %08X",rvas[i]);return false;
    }
    Log("AIWarCulture: all five hooks installed");return true;
}

// Expand only the AI release candidate's cultural-union predicates. The
// surrounding native AI-specific majority and owner-union polarity remain.
static void* g_aiReleaseTramp[4];
static void* g_aiReleaseResume[4];
__declspec(align(16)) static unsigned char g_aiReleaseCode[4][32];
__declspec(naked) static void AIReleaseTarget1Thunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+16] // EBX candidate index
    push dword ptr [esi+20] // EDX candidate country
    call ReleaseUnionPrimary
    add esp,8
    mov [esi+28],eax // native EAX result
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiReleaseResume]
} }
__declspec(naked) static void AIReleaseExistingThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+28] // EAX candidate tag/index pair
    call ReleaseExistingUnion
    add esp,4
    mov [esi+28],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiReleaseResume+4]
} }
__declspec(naked) static void AIReleaseTarget2Thunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+16] // EBX candidate index
    push dword ptr [esi+20] // EDX candidate country
    call ReleaseUnionPrimary
    add esp,8
    mov [esi+28],eax // native EAX result
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiReleaseResume+8]
} }
__declspec(naked) static void AIReleaseOwnerThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+16] // EBX candidate index
    push dword ptr [esi+20] // EDX owner country
    call ReleaseUnionPrimary
    add esp,8
    mov [esi+24],eax // native ECX result
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiReleaseResume+12]
} }
static bool InstallAIReleaseUnionFilter()
{
    static const DWORD rvas[4]={0x44c77c,0x44c798,0x44c7c4,0x44c7d9};
    static const unsigned char sig[4][20]={
      {0x8b,0x82,0x64,0x0e,0,0,0x8b,0x40,0x50,0x39,0x58,0x20,0x8b,0x48,0x1c,0x8d,0x45,0xa0,0x89,0x5d},
      {0xe8,0x03,0x16,0xd1,0xff,0x84,0xc0,0x0f,0x94,0x45,0xcf,0x80,0x7d,0xf2,0,0xc6,0x45,0xe2,0,0xc6},
      {0x8b,0x82,0x64,0x0e,0,0,0x8b,0x40,0x50,0x8b,0x48,0x1c,0x8b,0x55,0xc8,0x8b,0x40,0x20,0x89,0x4d},
      {0x8b,0x8a,0x64,0x0e,0,0,0x8b,0x49,0x50,0x8b,0x51,0x1c,0x89,0x55,0xbc,0x3b,0x41,0x20,0x74,0x09}
    };
    static const unsigned steals[4]={6,5,6,6};
    void* thunks[4]={(void*)&AIReleaseTarget1Thunk,(void*)&AIReleaseExistingThunk,
        (void*)&AIReleaseTarget2Thunk,(void*)&AIReleaseOwnerThunk};
    for (unsigned i=0;i<4;++i) {
        if(memcmp((void*)(g_base+rvas[i]),sig[i],sizeof(sig[i]))) {
            Log("AIReleaseUnionFilter: signature mismatch at %08X; native retained",rvas[i]);return false;
        }
        g_aiReleaseResume[i]=(void*)(g_base+rvas[i]+steals[i]);
    }
    for (unsigned i=0;i<4;++i) {
        // The copied relative-call trampoline is never executed; the helper
        // invokes the native function itself on its vanilla fallback path.
        if(!StealToTrampoline(rvas[i],steals[i],g_aiReleaseCode[i],sizeof(g_aiReleaseCode[i]),sig[i],thunks[i],&g_aiReleaseTramp[i],"AIReleaseUnionFilter")) {
            for(unsigned j=0;j<i;++j) {void* site=(void*)(g_base+rvas[j]);DWORD old=0;
                if(VirtualProtect(site,steals[j],PAGE_EXECUTE_READWRITE,&old)) {memcpy(site,sig[j],steals[j]);DWORD tmp=0;VirtualProtect(site,steals[j],old,&tmp);FlushInstructionCache(GetCurrentProcess(),site,steals[j]);}
                else Log("AIReleaseUnionFilter: rollback failed at %08X",rvas[j]);}
            Log("AIReleaseUnionFilter: installation failed at %08X",rvas[i]);return false;
        }
    }
    Log("AIReleaseUnionFilter: four local hooks installed");return true;
}

// 0 = no prospective union core, 1 = at least one core but no matching
// primary culture for that union, 2 = a matching core and its own culture.
// A negative result leaves the native implementation unchanged.
static int __cdecl AIProspectiveUnion(void* actor,void* target)
{
    __try {
        if (!actor || !target) return -1;
        void* a[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        void* b[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned n=CopyPrimarySet(actor,a,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        unsigned m=CopyPrimarySet(target,b,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        if (!n) { void* c=*(void**)((char*)actor+OFF_COUNTRY_PRIMARY); if(c) a[n++]=c; }
        if (!m) { void* c=*(void**)((char*)target+OFF_COUNTRY_PRIMARY); if(c) b[m++]=c; }
        unsigned tags[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned char exact[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count=0;
        for (unsigned i=0;i<n;++i) {
            void* g=a[i] ? *(void**)((char*)a[i]+0x50) : 0;
            unsigned tag=g ? *(unsigned*)((char*)g+0x20) : 0;
            if(!tag) continue;
            void* u=CountryByIndex(tag);
            if(!u) return -1;
            uintptr_t ub=*(uintptr_t*)((char*)u+0x9d8), ue=*(uintptr_t*)((char*)u+0x9dc);
            if(ue<ub) return -1;
            if(ue>ub) continue;
            unsigned k=0; for(;k<count && tags[k]!=tag;++k) {}
            if(k==count) {tags[count]=tag;exact[count]=0;++count;}
            for(unsigned j=0;j<m;++j) if(a[i]==b[j]) {exact[k]=1;break;}
        }
        if(!count) return 0;
        unsigned* begin=*(unsigned**)((char*)target+0x9d8);
        unsigned* end=*(unsigned**)((char*)target+0x9dc);
        if(!begin && !end) return 0;
        if(!begin || !end || end<begin || (uintptr_t)end-(uintptr_t)begin>0x100000) return -1;
        char* world=*(char**)(g_base+0xE588E8);
        if(!world) return -1;
        void** provinces=*(void***)(world+0xACC);
        void** provinceEnd=*(void***)(world+0xAD0);
        if(!provinces || !provinceEnd || provinceEnd<provinces) return -1;
        unsigned total=(unsigned)(provinceEnd-provinces);
        bool found=false;
        for(unsigned* p=begin;p<end;++p) {
            if(*p>=total || !provinces[*p]) return -1;
            char* province=(char*)provinces[*p];
            unsigned char* cb=*(unsigned char**)(province+0x148);
            unsigned char* ce=*(unsigned char**)(province+0x14c);
            if(!cb && !ce) continue;
            if(!cb || !ce || ce<cb || (uintptr_t)ce-(uintptr_t)cb>0x100000 || ((ce-cb)&7)) return -1;
            for(unsigned char* it=cb;it<ce;it+=8) {
                unsigned tag=*(unsigned*)(it+4);
                for(unsigned k=0;k<count;++k) if(tags[k]==tag) {
                    if(exact[k]) return 2;
                    found=true;
                }
            }
        }
        return found ? 1 : 0;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static int __cdecl AIProspectiveGroup(void* actor,void* pair)
{
    __try {
        void* target=pair ? CountryByIndex(*(unsigned*)((char*)pair+4)) : 0;
        if(!actor || !target) return 0;
        return HegemonySharePrimaryGroup(actor,target);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
static void* g_aiProspectTramp[3];
static void* g_aiProspectTarget[4];
__declspec(align(16)) static unsigned char g_aiProspectCode[3][32];
__declspec(naked) static void AIProspectUnionThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8] // original EBP
    push dword ptr [eax-14h] // target country
    push dword ptr [eax-0Ch] // investor country
    call AIProspectiveUnion
    add esp,8
    cmp eax,2
    je aiProspectExact
    cmp eax,1
    je aiProspectCore
    test eax,eax
    js aiProspectNative
    mov eax,[esi+8]
    mov byte ptr [eax-5],0 // no prospective core, even if scalar native matched
aiProspectNative:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiProspectTramp]
aiProspectCore:
    mov eax,[esi+8]
    mov eax,[eax-0Ch]
    mov [esi+28],eax // native 398/399 branch expects investor in EAX
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiProspectTarget]
aiProspectExact:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_aiProspectTarget+4]
} }
__declspec(naked) static void AIProspectGroup1Thunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8]
    push dword ptr [esi+4] // original ESI: target pair
    push dword ptr [eax-0Ch] // investor
    call AIProspectiveGroup
    add esp,8
    test eax,eax
    jz aiProspectGroup1Native
    or dword ptr [esi+32],40h
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    mov ecx,[ecx+50h]
    jmp dword ptr [g_aiProspectTarget+8]
aiProspectGroup1Native:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    mov ecx,[ecx+50h]
    cmp ecx,[eax+50h]
    jmp dword ptr [g_aiProspectTarget+8]
} }
__declspec(naked) static void AIProspectGroup2Thunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+8]
    push dword ptr [esi+4] // original ESI: target pair
    push dword ptr [eax-0Ch] // investor
    call AIProspectiveGroup
    add esp,8
    test eax,eax
    jz aiProspectGroup2Native
    or dword ptr [esi+32],40h
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    mov eax,[eax+50h]
    jmp dword ptr [g_aiProspectTarget+12]
aiProspectGroup2Native:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    mov eax,[eax+50h]
    cmp eax,[edx+50h]
    jmp dword ptr [g_aiProspectTarget+12]
} }
static bool InstallAIProspectiveCultures()
{
    static const DWORD rvas[3]={0x45f020,0x45f1f1,0x45f247};
    unsigned char sig[3][20]={
      {0x80,0x7d,0xfb,0,0x8b,0x06,0x74,0x53,0x8b,0x0d,0xe4,0x87,0x25,0x01,0x8b,0x51,0x04,0x89,0x45,0xd4},
      {0x8b,0x49,0x50,0x3b,0x48,0x50,0x75,0x22,0x8b,0x55,0xd8,0x6a,0,0x68,0x40,0x0d,0x03,0,0x52,0x53},
      {0x8b,0x40,0x50,0x3b,0x42,0x50,0x75,0x23,0x8b,0x45,0xf0,0x6a,0,0x99,0x68,0x80,0x38,0x01,0,0x52}
    };
    AdjustPreferredAddress(sig[0],10);
    void* thunks[3]={(void*)&AIProspectUnionThunk,(void*)&AIProspectGroup1Thunk,(void*)&AIProspectGroup2Thunk};
    for(unsigned i=0;i<3;++i) if(memcmp((void*)(g_base+rvas[i]),sig[i],20)) {
        Log("AIProspectiveCultures: signature mismatch at %08X; native retained",rvas[i]);return false;
    }
    g_aiProspectTarget[0]=(void*)(g_base+0x45f059); // 398/399
    g_aiProspectTarget[1]=(void*)(g_base+0x45f04b); // 400
    g_aiProspectTarget[2]=(void*)(g_base+0x45f1f7);
    g_aiProspectTarget[3]=(void*)(g_base+0x45f24d);
    for(unsigned i=0;i<3;++i) if(!StealToTrampoline(rvas[i],6,g_aiProspectCode[i],sizeof(g_aiProspectCode[i]),sig[i],thunks[i],&g_aiProspectTramp[i],"AIProspectiveCultures")) {
        for(unsigned j=0;j<i;++j) {void* site=(void*)(g_base+rvas[j]);DWORD old=0;
            if(VirtualProtect(site,6,PAGE_EXECUTE_READWRITE,&old)) {memcpy(site,sig[j],6);DWORD tmp=0;VirtualProtect(site,6,old,&tmp);FlushInstructionCache(GetCurrentProcess(),site,6);}
            else Log("AIProspectiveCultures: rollback failed at %08X",rvas[j]);}
        Log("AIProspectiveCultures: installation failed at %08X",rvas[i]);return false;
    }
    Log("AIProspectiveCultures: three local hooks installed");return true;
}
// Multi-primary cultural inputs of the remaining AI preference lists.
static int __cdecl AIPreferencePair(void* a, void* b) {
  __try {
    if (!a || !b) return -1;
    void* ac[MAX_PRIMARY_CULTURES_PER_COUNTRY]; void* bc[MAX_PRIMARY_CULTURES_PER_COUNTRY];
    unsigned na=CopyPrimarySet(a,ac,MAX_PRIMARY_CULTURES_PER_COUNTRY), nb=CopyPrimarySet(b,bc,MAX_PRIMARY_CULTURES_PER_COUNTRY);
    if (!na || !nb) return -1;
    int mask=0;
    for (unsigned i=0;i<na;++i) for(unsigned j=0;j<nb;++j) {
      if(ac[i]==bc[j]) mask|=1;
      void* ag=*(void**)((char*)ac[i]+0x50); void* bg=*(void**)((char*)bc[j]+0x50);
      if(ag && ag==bg) mask|=2;
    }
    return mask;
  } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static int __cdecl AIPreferenceProvince(void* country,void* province) {
  __try {
    if(!country || !province) return -1;
    void* cs[MAX_PRIMARY_CULTURES_PER_COUNTRY]; unsigned n=CopyPrimarySet(country,cs,MAX_PRIMARY_CULTURES_PER_COUNTRY);
    unsigned* cultures=*(unsigned**)((char*)province+0x1f0); unsigned* groups=*(unsigned**)((char*)province+0x1f4);
    if(!n || !cultures || !groups) return -1;
    bool c=false,g=false;
    for(unsigned i=0;i<n;++i) { void* group=*(void**)((char*)cs[i]+0x50); if(!group) return -1;
      if(cultures[*(unsigned*)((char*)cs[i]+8)]>0) c=true;
      if(groups[*(unsigned*)((char*)group+0x5c)]!=0) g=true;
    }
    return (g?10000:0)+(c?20000:0);
  } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static int __cdecl AIPreferenceCore(void* country,void* province) {
  __try {
    if (!country || !province) return -1;
    void* cs[MAX_PRIMARY_CULTURES_PER_COUNTRY];
    if (!CopyPrimarySet(country,cs,MAX_PRIMARY_CULTURES_PER_COUNTRY)) return -1;
    return AIWarUnionCore(country,province);
  } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static unsigned __cdecl AIPreferenceNativeUnion(void* pair,void* tag) {
  unsigned resultWord=0; void* fn=(void*)(g_base+0x448540);
  __asm { 
    mov eax,pair 
    push tag 
    call fn 
    movzx eax,al 
    mov resultWord,eax }
  return resultWord;
}
static int __cdecl AIPreferenceUnions(void* actor,void* pair,void* vanillaTag) {
  __try {
    if(!actor || !pair || !vanillaTag) return -1;
    if(AIPreferenceNativeUnion(pair,vanillaTag)) return 1;
    void* cs[MAX_PRIMARY_CULTURES_PER_COUNTRY]; unsigned n=CopyPrimarySet(actor,cs,MAX_PRIMARY_CULTURES_PER_COUNTRY);
    unsigned tags[MAX_PRIMARY_CULTURES_PER_COUNTRY], count=0;
    for(unsigned i=0;i<n;++i) {
      char* group=*(char**)((char*)cs[i]+0x50); if(!group) continue;
      unsigned tag=*(unsigned*)(group+0x20); if(!tag) continue;
      bool duplicate=false; for(unsigned j=0;j<count;++j) if(tags[j]==tag) duplicate=true;
      if(duplicate) continue; tags[count++]=tag;
      unsigned ref[2]={*(unsigned*)(group+0x1c),tag};
      if(AIPreferenceNativeUnion(pair,ref)) return 1;
    }
    return 0;
  } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static void* g_aiPrefTramp[7]; static void* g_aiPrefResume[9];
__declspec(align(16)) static unsigned char g_aiPrefCode[7][32];
__declspec(naked) static void AIPrefProvinceThunk() { __asm {
 
    pushfd 
    pushad 
    mov esi,esp 
    and esp,-16 
    sub esp,512 
    fxsave [esp]
 
    push dword ptr [esi+16] 
    push dword ptr [esi] 
    call AIPreferenceProvince 
    add esp,8
 
    test eax,eax 
    js aippNative
 
    mov edx,[esi+8] 
    mov [edx-4],eax
 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    jmp dword ptr [g_aiPrefResume]
 aippNative: 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    jmp dword ptr [g_aiPrefTramp]
} }
__declspec(naked) static void AIPrefCoreThunk() { __asm {
 
    pushfd 
    pushad 
    mov esi,esp 
    and esp,-16 
    sub esp,512 
    fxsave [esp]
 
    push dword ptr [esi+16] 
    mov eax,[esi+8] 
    push dword ptr [eax-10h] 
    call AIPreferenceCore 
    add esp,8
 
    test eax,eax 
    js aipcoreNative
 
    test eax,eax 
    jz aipcoreDone 
    add dword ptr [esi+4],70000
 aipcoreDone: 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    jmp dword ptr [g_aiPrefResume+4]
 aipcoreNative: 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd
 
    mov ecx,edx 
    cmp eax,ecx 
    je aipcoreSkip 
    jmp dword ptr [g_aiPrefResume+20]
 aipcoreSkip: 
    jmp dword ptr [g_aiPrefResume+4]
} }
__declspec(naked) static void AIPrefCountry1Thunk() { __asm {
 
    pushfd 
    pushad 
    mov esi,esp 
    and esp,-16 
    sub esp,512 
    fxsave [esp]
 
    push dword ptr [esi+16] 
    push dword ptr [esi+24] 
    call AIPreferencePair 
    add esp,8
 
    test eax,eax 
    js aip1Native
 
    mov edx,[esi+28] 
    add [esi],edx
 
    test eax,1 
    jz aip1Group 
    add dword ptr [esi],50000
 aip1Group: 
    test eax,2 
    jz aip1Done 
    add dword ptr [esi],25000
 aip1Done: 
    mov edx,[esi+8] 
    mov eax,[esi] 
    mov [edx-0Ch],eax
 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    jmp dword ptr [g_aiPrefResume+8]
 aip1Native: 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    jmp dword ptr [g_aiPrefTramp+8]
} }
__declspec(naked) static void AIPrefCountry2Thunk() { __asm {
 
    pushfd 
    pushad 
    mov esi,esp 
    and esp,-16 
    sub esp,512 
    fxsave [esp]
 
    push dword ptr [esi] 
    push dword ptr [esi+24] 
    call AIPreferencePair 
    add esp,8
 
    test eax,eax 
    js aip2Native
 
    test eax,1 
    jz aip2Group 
    add dword ptr [esi+4],25000
 aip2Group: 
    test eax,2 
    jz aip2Done 
    add dword ptr [esi+4],25000
 aip2Done: 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    jmp dword ptr [g_aiPrefResume+12]
 aip2Native: 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    jmp dword ptr [g_aiPrefTramp+12]
} }
__declspec(naked) static void AIPrefTierThunk() { __asm {
 
    pushfd 
    pushad 
    mov esi,esp 
    and esp,-16 
    sub esp,512 
    fxsave [esp]
 
    push dword ptr [esi] 
    push dword ptr [esi+20] 
    call AIPreferencePair 
    add esp,8
 
    test eax,eax 
    js aiptNative
 
    mov edx,20000 
    test eax,1 
    jz aiptGroup 
    mov edx,220000 
    jmp aiptDone
 aiptGroup: 
    test eax,2 
    jz aiptDone 
    mov edx,120000
 aiptDone: 
    mov [esi+4],edx 
    mov eax,[esi+8] 
    mov [eax-8],edx
 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    jmp dword ptr [g_aiPrefResume+16]
 aiptNative: 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    jmp dword ptr [g_aiPrefTramp+16]
} }
__declspec(naked) static void AIPrefUnion1Thunk() { __asm {
 
    pushfd 
    pushad 
    mov esi,esp 
    and esp,-16 
    sub esp,512 
    fxsave [esp]
 
    mov eax,[esi+12] 
    push dword ptr [eax+4] 
    push dword ptr [esi+28] 
    push dword ptr [esi+4]
 
    call AIPreferenceUnions 
    add esp,12 
    test eax,eax 
    jns aipunion1Done
 
    mov eax,[esi+12] 
    push dword ptr [eax+4] 
    push dword ptr [esi+28] 
    call AIPreferenceNativeUnion 
    add esp,8
 aipunion1Done: 
    mov [esi+28],eax 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    lea esp,[esp+4] 
    jmp dword ptr [g_aiPrefResume+24]
} }
__declspec(naked) static void AIPrefUnion2Thunk() { __asm {
 
    pushfd 
    pushad 
    mov esi,esp 
    and esp,-16 
    sub esp,512 
    fxsave [esp]
 
    mov eax,[esi+12] 
    push dword ptr [eax+4] 
    push dword ptr [esi+28] 
    push dword ptr [eax+1Ch]
 
    call AIPreferenceUnions 
    add esp,12 
    test eax,eax 
    jns aipunion2Done
 
    mov eax,[esi+12] 
    push dword ptr [eax+4] 
    push dword ptr [esi+28] 
    call AIPreferenceNativeUnion 
    add esp,8
 aipunion2Done: 
    mov [esi+28],eax 
    fxrstor [esp] 
    mov esp,esi 
    popad 
    popfd 
    lea esp,[esp+4] 
    jmp dword ptr [g_aiPrefResume+28]
} }
static bool InstallAIPreferenceCultures() {
 static const DWORD rvas[7]={0x45d9ad,0x45dabc,0x45ddb5,0x45e8a9,0x45f7ba,0x438d05,0x4454b0};
 unsigned char sig[7][20]={
 {0x8b,0x87,0x64,0x0e,0,0,0x8b,0x48,0x50,0x8b,0x51,0x5c,0x8b,0x8b,0xf4,1,0,0,0x83,0x3c},
 {0x8b,0xca,0x3b,0xc1,0x74,0x19,0x8b,0x55,0xec,0x39,0x50,4,0x74,7,0x83,0xc0,8,0x3b,0xc1,0x75},
 {0x8b,0x89,0x64,0x0e,0,0,3,0xf8,0x8b,0x83,0x64,0x0e,0,0,0x89,0x7d,0xf4,0x3b,0xc1,0x75},
 {0x8b,0x81,0x64,0x0e,0,0,0x8b,0x8f,0x64,0x0e,0,0,0x3b,0xc1,0x75,6,0x81,0xc6,0xa8,0x61},
 {0x8b,0x87,0x64,0x0e,0,0,0x8b,0x8a,0x64,0x0e,0,0,0xbe,0x20,0x4e,0,0,0x89,0x75,0xf8},
 {0xe8,0x36,0xf8,0,0,0x84,0xc0,0x74,0x14,0x8b,0x0d,0xdc,0x86,0x25,1,0x8b,0x41,0x40,0x8b,0x50},
 {0xe8,0x8b,0x30,0,0,0xf3,0x0f,0x10,0x4c,0x24,0x6c,0x0f,0x2f,0x0d,0xa0,0xe3,0xde,0,0x8b,0x7c}};
 AdjustPreferredAddress(sig[5],11);
 AdjustPreferredAddress(sig[6],14);
 void* thunks[7]={(void*)&AIPrefProvinceThunk,(void*)&AIPrefCoreThunk,(void*)&AIPrefCountry1Thunk,(void*)&AIPrefCountry2Thunk,(void*)&AIPrefTierThunk,(void*)&AIPrefUnion1Thunk,(void*)&AIPrefUnion2Thunk};
 unsigned steals[7]={6,6,6,6,6,5,5};
 for(unsigned i=0;i<7;++i) if(memcmp((void*)(g_base+rvas[i]),sig[i],20)) {Log("AIPreferenceCultures: signature mismatch %08X",rvas[i]);return false;}
 g_aiPrefResume[0]=(void*)(g_base+0x45d9e9);g_aiPrefResume[1]=(void*)(g_base+0x45dadb);
 g_aiPrefResume[2]=(void*)(g_base+0x45dde4);g_aiPrefResume[3]=(void*)(g_base+0x45e8cd);
 g_aiPrefResume[4]=(void*)(g_base+0x45f7e9);g_aiPrefResume[5]=(void*)(g_base+0x45dac2);
 g_aiPrefResume[6]=(void*)(g_base+0x438d0a);g_aiPrefResume[7]=(void*)(g_base+0x4454b5);
 for(unsigned i=0;i<7;++i) if(!StealToTrampoline(rvas[i],steals[i],g_aiPrefCode[i],32,sig[i],thunks[i],&g_aiPrefTramp[i],"AIPreferenceCultures")) {
   for(unsigned j=0;j<i;++j) {void* site=(void*)(g_base+rvas[j]); DWORD old=0;
    if(VirtualProtect(site,steals[j],PAGE_EXECUTE_READWRITE,&old)) {memcpy(site,sig[j],steals[j]);DWORD tmp=0;VirtualProtect(site,steals[j],old,&tmp);FlushInstructionCache(GetCurrentProcess(),site,steals[j]);} else Log("AIPreferenceCultures: rollback failed %08X",rvas[j]);}
   Log("AIPreferenceCultures: installation failed %08X",rvas[i]);return false;
 }
 Log("AIPreferenceCultures: seven hooks installed");return true;
}

// National focus capacity (FUN_0050B8F0). Native EAX already contains
// scalar-primary plus accepted population. Add only missing Core primaries;
// leave native division, rounding, minimum and technology cap untouched.
static void* g_focusResume;
static DWORD g_focusDefinesAddress;
static void* g_focusTrampoline;
__declspec(align(16)) static unsigned char g_focusCode[32];

static unsigned __cdecl ExtendFocusPopulation(void* country, unsigned nativeSum)
{
    __try
    {
        if (!country) return nativeSum;
        void* primaries[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country, primaries, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        void* scalar = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
        unsigned* population = *(unsigned**)((char*)country + 0x1330);
        if (!population) return nativeSum;
        unsigned result = nativeSum;
        for (unsigned i = 0; i < count; ++i)
        {
            void* culture = primaries[i];
            if (!culture || culture == scalar) continue;
            bool accepted = false;
            void* node = *(void**)((char*)country + 0xE54);
            unsigned guard = 0;
            while (node && guard++ < 4096)
            {
                if (*(void**)node == culture) { accepted = true; break; }
                node = *(void**)((char*)node + 8);
            }
            if (node && !accepted) return nativeSum;
            if (accepted) continue;
            unsigned index = *(unsigned*)((char*)culture + 8);
            if (index >= 65536) return nativeSum;
            result += population[index];
        }
        return result;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nativeSum; }
}

__declspec(naked) static void FocusPopulationThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi+28]
        push dword ptr [esi+4]
        call ExtendFocusPopulation
        add esp, 8
        mov [esi+28], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        cdq
        mov ecx, eax
        mov eax, dword ptr [g_focusDefinesAddress]
        mov eax, [eax]
        jmp dword ptr [g_focusResume]
    }
}


// Called after an in-game primary change. The native focus limit is cached
// in CCountry; changing the Core set alone does not recalculate it.
static void __cdecl RefreshNationalFocusCapacity(void* country)
{
    if (!g_focusHookReady || !country || !g_base) return;
    __try
    {
        if (!*(void**)((char*)country + 0x1330) ||
            !*(void**)((char*)country + 0xBCC) ||
            !*(void**)(g_base + 0xE586DC)) return;
        int previous = *(int*)((char*)country + 0x1488);
        DWORD fn = g_base + 0x10B8F0;
        __asm {
            push esi
            mov esi, country
            call fn
            pop esi
        }
        ((void)0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { ((void)0); }
}



// FUN_00536830 independently formats the population used for focus points.
// Extend its completed scalar-plus-accepted sum before formatting.
static void* g_focusTextTrampoline;
__declspec(align(16)) static unsigned char g_focusTextCode[32];
__declspec(naked) static void FocusTextPopulationThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi]
        push dword ptr [esi+4]
        call ExtendFocusPopulation
        add esp, 8
        mov [esi], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_focusTextTrampoline]
    }
}
static bool InstallFocusTextPopulation()
{
    unsigned char expected[] = {0x6A,0x03,0x68,0,0,0,0};
    DWORD relocated = g_base + 0x9F7E7C;
    memcpy(expected + 3, &relocated, sizeof(relocated));
    bool ok = StealToTrampoline(0x1368E2, sizeof(expected), g_focusTextCode,
        sizeof(g_focusTextCode), expected, (void*)&FocusTextPopulationThunk,
        &g_focusTextTrampoline, "NationalFocusPrimary/tooltip");
    ((void)0);
    return ok;
}

static bool InstallNationalFocusPrimaryPopulation()
{
    const DWORD rva = 0x10B923;
    static const unsigned char prefix[] = {0x99,0x8B,0xC8,0xA1};
    unsigned char expected[8];
    unsigned char* site = (unsigned char*)(g_base + rva);
    g_focusDefinesAddress = g_base + 0xE586DC;
    g_focusResume = (void*)(g_base + 0x10B92B);
    if (memcmp(site, prefix, sizeof(prefix)) ||
        *(DWORD*)(site + 4) != g_focusDefinesAddress)
    {
        ((void)0);
        return false;
    }
    memcpy(expected, site, sizeof(expected));
    bool ok = StealToTrampoline(rva, sizeof(expected), g_focusCode, sizeof(g_focusCode),
        expected, (void*)&FocusPopulationThunk, &g_focusTrampoline, "NationalFocusPrimary");
    g_focusHookReady = ok;
    ((void)0);
    return ok;
}


static void* g_initialPopTrampoline;
static void* g_initialPopPrimary;
static void* g_initialPopOther;
__declspec(align(16)) static unsigned char g_initialPopCode[32];
static int __cdecl InitialPopExtraPrimary(void* country, void* culture)
{
    __try { return IsAdditionalPrimaryCulture(country, culture) ? 1 : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
__declspec(naked) static void InitialPopPrimaryThunk()
{
    __asm {
        cmp ecx, [esi+0E64h]
        je primary
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi+24]
        push dword ptr [esi+4]
        call InitialPopExtraPrimary
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        test eax, eax
        jnz extra
        popad
        popfd
        jmp dword ptr [g_initialPopOther]
    extra:
        popad
        popfd
    primary:
        jmp dword ptr [g_initialPopPrimary]
    }
}
static bool InstallInitialPopPrimary()
{
    static const unsigned char expected[] = {0x3B,0x8E,0x64,0x0E,0,0};
    static const unsigned char branch[] = {0x75,0x2D};
    if (memcmp((void*)(g_base + 0x105586), branch, sizeof(branch))) {
        Log("InitialPopPrimary: branch signature mismatch");
        return false;
    }
    g_initialPopPrimary = (void*)(g_base + 0x105588);
    g_initialPopOther = (void*)(g_base + 0x1055B5);
    bool ok = StealToTrampoline(0x105580, sizeof(expected), g_initialPopCode,
        sizeof(g_initialPopCode), expected, (void*)&InitialPopPrimaryThunk,
        &g_initialPopTrampoline, "InitialPopPrimary");
    Log("InitialPopPrimary: installed=%d", ok ? 1 : 0);
    return ok;
}



static void* g_moveSelectTramp[2];
static void* g_moveSelectMatch[2];
static void* g_moveSelectNext[2];
__declspec(align(16)) static unsigned char g_moveSelectCode[2][32];
static int __cdecl MovementSelectPrimary(void* country, void* culture)
{
    __try { return IsPrimaryCultureForCountry(country, culture) ? 1 : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        __try { return country && *(void**)((char*)country + OFF_COUNTRY_PRIMARY) == culture; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
__declspec(naked) static void MovementOwnerPrimaryThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi+28]
        push dword ptr [esi+24]
        call MovementSelectPrimary
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        test eax, eax
        jnz matched
        popad
        popfd
        jmp dword ptr [g_moveSelectNext]
    matched:
        popad
        popfd
        jmp dword ptr [g_moveSelectMatch]
    }
}
__declspec(naked) static void MovementCorePrimaryThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi+20]
        push dword ptr [esi+16]
        call MovementSelectPrimary
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        test eax, eax
        jnz matched
        popad
        popfd
        jmp dword ptr [g_moveSelectNext+4]
    matched:
        popad
        popfd
        jmp dword ptr [g_moveSelectMatch+4]
    }
}
static bool InstallMovementPrimarySelection()
{
    static const unsigned char a[] = {0x3B,0x81,0x64,0x0E,0,0,0x0F,0x84,0xBC,0x01,0,0};
    static const unsigned char b[] = {0x39,0x93,0x64,0x0E,0,0,0x0F,0x84,0x5E,0x01,0,0};
    const DWORD rva[2] = {0x567CF3,0x567D4B};
    if (memcmp((void*)(g_base+rva[0]),a,sizeof(a)) ||
        memcmp((void*)(g_base+rva[1]),b,sizeof(b))) {
        Log("MovementPrimarySelection: signature mismatch");
        return false;
    }
    g_moveSelectMatch[0]=(void*)(g_base+0x567EBB);
    g_moveSelectNext[0]=(void*)(g_base+0x567CFF);
    g_moveSelectMatch[1]=(void*)(g_base+0x567EB5);
    g_moveSelectNext[1]=(void*)(g_base+0x567D57);
    if (!StealToTrampoline(rva[0],6,g_moveSelectCode[0],32,a,(void*)&MovementOwnerPrimaryThunk,&g_moveSelectTramp[0],"MovementPrimarySelection/owner")) return false;
    if (!StealToTrampoline(rva[1],6,g_moveSelectCode[1],32,b,(void*)&MovementCorePrimaryThunk,&g_moveSelectTramp[1],"MovementPrimarySelection/core")) {
        void* site=(void*)(g_base+rva[0]); DWORD old=0;
        if (VirtualProtect(site,6,PAGE_EXECUTE_READWRITE,&old)) {
            memcpy(site,a,6); DWORD ignored; VirtualProtect(site,6,old,&ignored);
            FlushInstructionCache(GetCurrentProcess(),site,6);
        } else Log("MovementPrimarySelection: rollback failed");
        return false;
    }
    Log("MovementPrimarySelection: owner and core hooks installed");
    return true;
}



static int __cdecl CultureCoreMatches(void* country, void* culture)
{
    __try { return IsPrimaryCultureForCountry(country, culture) ? 1 : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        __try { return country && *(void**)((char*)country+OFF_COUNTRY_PRIMARY)==culture; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static void* __cdecl CultureCoreTriggerCulture(void* country, void* pop)
{
    __try {
        void* culture = *(void**)((char*)pop+0x6C);
        return CultureCoreMatches(country, culture) ? culture :
            *(void**)((char*)country+OFF_COUNTRY_PRIMARY);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
static void* g_cultureCoreTramp[2];
static void* g_cultureCoreContinue[3];
__declspec(align(16)) static unsigned char g_cultureCoreCode[2][32];
__declspec(naked) static void CultureCoreTriggerThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi+4]
        push dword ptr [esi+20]
        call CultureCoreTriggerCulture
        add esp, 8
        mov [esi+24], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_cultureCoreContinue]
    }
}
__declspec(naked) static void CultureCoreAssimilationThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        push dword ptr [esi]
        push dword ptr [esi+28]
        call CultureCoreMatches
        add esp, 8
        fxrstor [esp]
        mov esp, esi
        test eax, eax
        jnz matched
        popad
        popfd
        jmp dword ptr [g_cultureCoreContinue+4]
    matched:
        popad
        popfd
        jmp dword ptr [g_cultureCoreContinue+8]
    }
}
static bool InstallCultureCorePrimary()
{
    const DWORD rvas[2] = {0x5031EB,0x55B0AE};
    static const unsigned char a[] = {0x8B,0x8A,0x64,0x0E,0,0,0x83,0xC0,0x08,0x3B,0x4E,0x6C,0x75,0xD1};
    static const unsigned char b[] = {0x3B,0xB8,0x64,0x0E,0,0,0x75,0xCB,0xB8,0x1F,0x85,0xEB,0x51};
    if (memcmp((void*)(g_base+rvas[0]),a,sizeof(a)) ||
        memcmp((void*)(g_base+rvas[1]),b,sizeof(b))) {
        Log("CultureCorePrimary: signature mismatch");
        return false;
    }
    g_cultureCoreContinue[0]=(void*)(g_base+0x5031F1);
    g_cultureCoreContinue[1]=(void*)(g_base+0x55B081);
    g_cultureCoreContinue[2]=(void*)(g_base+0x55B0B6);
    if (!StealToTrampoline(rvas[0],6,g_cultureCoreCode[0],32,a,(void*)&CultureCoreTriggerThunk,&g_cultureCoreTramp[0],"CultureCorePrimary/trigger")) return false;
    if (!StealToTrampoline(rvas[1],6,g_cultureCoreCode[1],32,b,(void*)&CultureCoreAssimilationThunk,&g_cultureCoreTramp[1],"CultureCorePrimary/assimilation")) {
        void* site=(void*)(g_base+rvas[0]); DWORD old=0;
        if (VirtualProtect(site,6,PAGE_EXECUTE_READWRITE,&old)) {
            memcpy(site,a,6); DWORD ignored; VirtualProtect(site,6,old,&ignored);
            FlushInstructionCache(GetCurrentProcess(),site,6);
        } else Log("CultureCorePrimary: rollback failed");
        return false;
    }
    Log("CultureCorePrimary: trigger and assimilation hooks installed");
    return true;
}



typedef void* (__thiscall* tCultureCoreTooltip)(void*, void*, void*, uintptr_t, uintptr_t);
static tCultureCoreTooltip g_nativeCultureCoreTooltip;
__declspec(align(16)) static unsigned char g_cultureCoreTooltipCode[32];
static void* __fastcall CultureCoreTooltip(void* self, void*, void* out,
    void* scope, uintptr_t polarity, uintptr_t extra)
{
    bool concrete = false;
    __try {
        void* pop = scope ? *(void**)((char*)scope+0x14) : 0;
        concrete = pop && *(void**)((char*)pop+0x64) && *(void**)((char*)pop+0x6C);
    } __except (EXCEPTION_EXECUTE_HANDLER) { concrete = false; }
    if (concrete) return g_nativeCultureCoreTooltip(self,out,scope,polarity,extra);
    bool negative = false;
    __try { negative = self && (*(unsigned char*)((char*)self+0x1C) == (unsigned char)polarity); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    const char* key = negative ? "HAS_NOT_CULTURE_CORE" : "HAS_CULTURE_CORE";
    if (CoreLocalizeKeyWithTwoReplacementsToGameString(key,"CUL","POP culture",
        "WHERE","the province",out)) return out;
    GameString* result = (GameString*)out;
    if (result) {
        memset(result,0,sizeof(*result));
        result->capacity = 15;
        AssignEngineString(result, negative ? "POP culture is not a core culture of the province.\n"
            : "POP culture is a core culture of the province.\n");
    }
    return out;
}
static bool InstallCultureCoreTooltip()
{
    static const unsigned char expected[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8};
    void* original = 0;
    bool ok = StealToTrampoline(0x503230, sizeof(expected), g_cultureCoreTooltipCode,
        sizeof(g_cultureCoreTooltipCode), expected, (void*)&CultureCoreTooltip,
        &original, "CultureCorePrimary/tooltip");
    g_nativeCultureCoreTooltip = (tCultureCoreTooltip)original;
    Log("CultureCorePrimary: tooltip safety installed=%d", ok ? 1 : 0);
    return ok;
}



static void* __cdecl DiplomacyMapUnionPrimary(void* country, void* province)
{
    __try {
        if (!country || !province) return 0;
        void* scalar = *(void**)((char*)country+OFF_COUNTRY_PRIMARY);
        void* members[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        unsigned count = CopyPrimarySet(country,members,MAX_PRIMARY_CULTURES_PER_COUNTRY);
        char* first = *(char**)((char*)province+0x148);
        char* last = *(char**)((char*)province+0x14C);
        if (!first || !last || last < first || (unsigned)(last-first)>0x100000) return scalar;
        for (unsigned i=0;i<count;++i) {
            void* group = members[i] ? *(void**)((char*)members[i]+0x50) : 0;
            unsigned unionIndex = group ? *(unsigned*)((char*)group+0x20) : 0;
            if (!unionIndex) continue;
            for (char* core=first;core+8<=last;core+=8)
                if (*(unsigned*)(core+4)==unionIndex) return members[i];
        }
        return scalar;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        __try { return country ? *(void**)((char*)country+OFF_COUNTRY_PRIMARY) : 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
static void* g_diplomacyMapTrampoline;
static void* g_diplomacyMapContinue;
__declspec(align(16)) static unsigned char g_diplomacyMapCode[32];
__declspec(naked) static void DiplomacyMapUnionThunk()
{
    __asm {
        pushfd
        pushad
        mov esi,esp
        and esp,-16
        sub esp,512
        fxsave [esp]
        push dword ptr [esi+4]
        push dword ptr [esi+24]
        call DiplomacyMapUnionPrimary
        add esp,8
        mov [esi+20],eax
        fxrstor [esp]
        mov esp,esi
        popad
        popfd
        jmp dword ptr [g_diplomacyMapContinue]
    }
}
static bool InstallDiplomacyMapPrimaryUnion()
{
    const DWORD rva=0x3FD2A8;
    static const unsigned char expected[]={
        0x8B,0x91,0x64,0x0E,0,0,0x8B,0x4A,0x50,
        0x8B,0x51,0x1C,0x8B,0x49,0x20,0x89,0x54,0x24,0x2C
    };
    if(memcmp((void*)(g_base+rva),expected,sizeof(expected))) {
        Log("DiplomacyMapPrimaryUnion: signature mismatch"); return false;
    }
    g_diplomacyMapContinue=(void*)(g_base+rva+6);
    bool ok=StealToTrampoline(rva,6,g_diplomacyMapCode,sizeof(g_diplomacyMapCode),
        expected,(void*)&DiplomacyMapUnionThunk,&g_diplomacyMapTrampoline,"DiplomacyMapPrimaryUnion");
    Log("DiplomacyMapPrimaryUnion: installed=%d",ok?1:0);
    return ok;
}


#include "CCore_CrisisInput.inc"

// Culture-based rebel filtering: preserve the native comparison and all surrounding gates.
static void* g_rebelPrimaryTramp[3];
static void* g_rebelPrimaryNext[3];
__declspec(align(16)) static unsigned char g_rebelPrimaryCode[3][32];
static void* __cdecl RebelPrimaryComparable(void* country, void* culture)
{
    __try {
        if (!country) return 0;
        void* native = *(void**)((char*)country + OFF_COUNTRY_PRIMARY);
        return culture && IsPrimaryCultureForCountry(country, culture) ? culture : native;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        __try { return country ? *(void**)((char*)country + OFF_COUNTRY_PRIMARY) : 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
}
__declspec(naked) static void RebelPrimaryPredicateThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        mov eax, [esi+0]
        push dword ptr [eax+4Ch]
        mov eax, [esi+4]
        mov edx, [esi+24]
        push dword ptr [eax+edx*4]
        call RebelPrimaryComparable
        add esp, 8
        mov [esi+4], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_rebelPrimaryNext]
    }
}
__declspec(naked) static void RebelPrimaryArmyThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        mov eax, [esi+24]
        push dword ptr [eax+4Ch]
        mov eax, [esi+20]
        mov edx, [esi+4]
        push dword ptr [eax+edx*4]
        call RebelPrimaryComparable
        add esp, 8
        mov [esi+20], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_rebelPrimaryNext+4]
    }
}
__declspec(naked) static void RebelPrimaryProvinceListThunk()
{
    __asm {
        pushfd
        pushad
        mov esi, esp
        and esp, -16
        sub esp, 512
        fxsave [esp]
        mov eax, [esi+0]
        push dword ptr [eax+4Ch]
        push dword ptr [esi+24]
        call RebelPrimaryComparable
        add esp, 8
        mov [esi+20], eax
        fxrstor [esp]
        mov esp, esi
        popad
        popfd
        jmp dword ptr [g_rebelPrimaryNext+8]
    }
}
static bool InstallRebelPrimaryFiltering()
{
    static const unsigned char a[] = {0x8B,0x34,0x8E,0x8B,0xB6,0x64,0x0E,0,0,0x3B,0x77,0x4C,0x74,0xCB};
    static const unsigned char b[] = {0x8B,0x14,0xB2,0x8B,0x92,0x64,0x0E,0,0,0x3B,0x51,0x4C,0x74,0x22};
    static const unsigned char c[] = {0x8B,0x91,0x64,0x0E,0,0,0x3B,0x57,0x4C,0x0F,0x84,0xC4,0x01,0,0};
    const DWORD rva[] = {0x0E1A0F,0x0E644D,0x14204F};
    const unsigned char* sig[] = {a,b,c};
    const size_t siglen[] = {sizeof(a),sizeof(b),sizeof(c)};
    const size_t stolen[] = {9,9,6};
    void* thunks[] = {(void*)&RebelPrimaryPredicateThunk,(void*)&RebelPrimaryArmyThunk,(void*)&RebelPrimaryProvinceListThunk};
    for (int i=0;i<3;++i) {
        if (memcmp((void*)(g_base+rva[i]),sig[i],siglen[i])) {
            Log("RebelPrimaryFiltering: signature mismatch site=%d",i); return false;
        }
        g_rebelPrimaryNext[i]=(void*)(g_base+rva[i]+stolen[i]);
    }
    int installed=0;
    for (;installed<3;++installed) {
        if (!StealToTrampoline(rva[installed],stolen[installed],g_rebelPrimaryCode[installed],
            sizeof(g_rebelPrimaryCode[installed]),sig[installed],thunks[installed],
            &g_rebelPrimaryTramp[installed],"RebelPrimaryFiltering")) break;
    }
    if (installed != 3) {
        while (--installed >= 0) {
            void* site=(void*)(g_base+rva[installed]); DWORD old=0;
            if (VirtualProtect(site,stolen[installed],PAGE_EXECUTE_READWRITE,&old)) {
                memcpy(site,sig[installed],stolen[installed]); DWORD ignored;
                VirtualProtect(site,stolen[installed],old,&ignored);
                FlushInstructionCache(GetCurrentProcess(),site,stolen[installed]);
            } else Log("RebelPrimaryFiltering: rollback failed site=%d",installed);
        }
        return false;
    }
    Log("RebelPrimaryFiltering: three hooks installed");
    return true;
}
// Literal primary_culture trigger is distinct from is_primary_culture and
// from the effect with the same spelling. Preserve native special arguments.
static void* g_nativeLiteralPrimaryTrigger;
__declspec(align(16)) static unsigned char g_literalPrimaryTriggerCode[32];
typedef unsigned char (__thiscall* tLiteralPrimaryTrigger)(void*, void*);
static unsigned char __fastcall EvaluateLiteralPrimaryTrigger(void* self, void*, void* scope)
{
    __try
    {
        if (self && scope && !*(unsigned char*)((char*)self + 0x18) &&
            !*(unsigned char*)((char*)self + 0x19) &&
            !*(unsigned char*)((char*)self + 0x20) &&
            !*(unsigned char*)((char*)self + 0x21))
        {
            void* culture = *(void**)((char*)self + 0x1C);
            unsigned index = *(unsigned*)((char*)scope + 0x0C);
            void* country = index ? CountryByIndex(index) : 0;
            if (country && culture && !IsNoCultureObject(culture))
                return IsPrimaryCultureForCountry(country, culture) ? 1 : 0;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
    return ((tLiteralPrimaryTrigger)g_nativeLiteralPrimaryTrigger)(self, scope);
}
static bool InstallLiteralPrimaryTrigger()
{
    // Full reference instruction window; the manager operand is relocated.
    unsigned char expected[] = {
        0x55,0x8B,0xEC,0x83,0xEC,0x08,0x8B,0x45,0x08,0x8B,0x50,0x08,
        0x8B,0x40,0x0C,0x89,0x55,0xF8,0x8B,0x15,0xE4,0x87,0x25,0x01,
        0x8B,0x52,0x04,0x8B,0x04,0x82,0x8B,0x90,0x64,0x0E,0x00,0x00,
        0x3B,0x51,0x1C,0x0F,0x94,0xC0,0x8B,0xE5,0x5D,0xC2,0x04,0x00
    };
    const DWORD rva = 0x4E2A70;
    AdjustPreferredAddress(expected, 20);
    if (*(DWORD*)(g_base + 0xA31600) != g_base + rva ||
        memcmp((void*)(g_base + rva), expected, sizeof(expected)))
    {
        Log("LiteralPrimaryTrigger: signature or vtable mismatch; native retained");
        return false;
    }
    bool ok = StealToTrampoline(rva, 6, g_literalPrimaryTriggerCode,
        sizeof(g_literalPrimaryTriggerCode), expected, (void*)&EvaluateLiteralPrimaryTrigger,
        &g_nativeLiteralPrimaryTrigger, "LiteralPrimaryTrigger");
    Log("LiteralPrimaryTrigger: multi-primary evaluator=%d", ok ? 1 : 0);
    return ok;
}
bool InstallMultiPrimaryCulture()
{
    if (g_popTestInstalled && g_thisInstalled && g_cultureRecognitionInstalled) return true;

    // History ingestion and Diplomacy display do not depend on the trigger
    // evaluator vtables. Install those independent paths first so an unrelated
    // or misidentified trigger slot cannot disable the requested UI feature.
    if (!g_historyParserEnabled)
        g_historyParserEnabled = InstallPrimaryCultureHistoryParser();
    if (!g_historyParserEnabled)
        Log("MultiPrimaryCulture: repeated primary_culture history parsing unavailable; Diplomacy display uses vanilla data");

    if (!g_primaryUiEnabled)
        g_primaryUiEnabled = InstallPrimaryCultureGui();

    if (!g_primaryDisplayEnabled)
        g_primaryDisplayEnabled = InstallPrimaryCultureDisplay();
    if (!g_popMembershipEnabled)
        g_popMembershipEnabled = InstallPopPrimaryMembership();
    if (!g_popMembershipEnabled)
        Log("MultiPrimaryCulture: POP primary/accepted classification remains vanilla");
    if (!g_primaryDisplayEnabled)
        Log("MultiPrimaryCulture: visible primary-culture row stays vanilla");
    if (!g_primaryUiEnabled)
        Log("MultiPrimaryCulture: Diplomacy primary-culture row stays vanilla");

    if (!g_removePrimaryReady && InstallEffectFactoryHook(true))
        g_removePrimaryReady = InstallPrimaryEffectPersistence();
    Log("MultiPrimaryCulture: remove_primary_culture enabled=%d", g_removePrimaryReady ? 1 : 0);

    if (!g_cultureRecognitionInstalled) g_cultureRecognitionInstalled = InstallCultureRecognition();
    InstallRebelMultiPrimary();
    InstallRecipientPrimary();
    InstallConquestCultureExemption();
    InstallMovementUnionWording();
    InstallMovementRadicalism();
    InstallMovementRadicalismRefresh();
    InstallLeaderNamePrimary();
    InstallReleaseUnionFilter();
    InstallHegemonyPrimaryGroups();
    InstallCrisisPrimaryScore();
    InstallAIWarCulture();
    InstallAIReleaseUnionFilter();
    InstallAIProspectiveCultures();
    InstallAIPreferenceCultures();
    InstallCultureCoreTooltip();
    InstallDiplomacyMapPrimaryUnion();
    InstallCrisisFlashpointMultiPrimary();
    InstallRebelPrimaryFiltering();
    InstallLiteralPrimaryTrigger();

    if (g_removePrimaryReady) InstallPrimaryReferenceEffects();
    InstallCultureCorePrimary();
    InstallMovementPrimarySelection();
    InstallInitialPopPrimary();
    InstallNationalFocusPrimaryPopulation();
    InstallFocusTextPopulation();
    InstallCulturalUnionContextTrigger();
    InstallCulturalUnionContextTooltip();
    InstallThisCultureUnion();
    InstallIsCulturalUnion();
    InstallCulturalSphereGroups();
    InstallUniqueChangeTag();
    bool acceptedGuardReady = InstallAcceptedPrimaryGuard();
    if (acceptedGuardReady) InstallAcceptedPrimaryTooltip();
    if (acceptedGuardReady && g_removePrimaryReady && g_historyParserEnabled) InstallDominionCultures();
    InstallAcceptedUnionGroups();
    InstallThisUnionTooltip();
    InstallPrimaryUnionTag();
    InstallUnionTagTooltipPolarity();
    InstallCultureGroupEvaluator();
    InstallCultureGroupTooltip();
    InstallCultureGroupTooltipReference();
    if (!g_popTestInstalled) g_popTestInstalled = InstallPrimaryPopTest();
    if (!g_thisInstalled) g_thisInstalled = InstallPrimaryThis();
    if (!g_thisInstalled) Log("MultiPrimaryCulture: THIS evaluator unavailable; native comparisons retained");
    if (!g_popTestInstalled) Log("MultiPrimaryCulture: POP trigger unavailable; vanilla comparison retained");
    if (g_historyParserEnabled && g_removePrimaryReady && !InstallPrimaryOrderSync())
        Log("PrimaryOrder: synchronization unavailable; native scalar retained");
    return g_historyParserEnabled && g_primaryDisplayEnabled && g_popMembershipEnabled && g_popTestInstalled && g_thisInstalled && g_cultureRecognitionInstalled;
}

// Country order was committed at the history/load boundary. Never hydrate
// flags or remove accepted cultures in a preview or POP worker.
bool AssimilationOrderReady() { return g_orderSyncActive && g_popMembershipEnabled; }
bool ReadAssimilationCultures(char* province, void** out, int capacity, int& primary, int& total)
{
    primary=total=0;
    bool ok=false, locked=false;
    __try {
        char* manager=*(char**)(g_base+RVA_COUNTRIES_VECTOR);
        if(!manager || !province || !out || capacity<1) __leave;
        char** begin=*(char***)(manager+4), **end=*(char***)(manager+8);
        int index=*(int*)(province+0x12C);
        if(!begin || !end || end<begin || end-begin>8192 || index<0 || index>=end-begin) __leave;
        char* owner=begin[index];
        if(!owner) __leave;
        void* scalar=*(void**)(owner+OFF_COUNTRY_PRIMARY);
        void* none=*(void**)(g_base+0xE587EC);
        if(scalar==none || IsNoCultureObject(scalar)) scalar=nullptr;
        AcquireSRWLockShared(&g_primarySetLock);
        locked=true;
        if(g_primarySetCount>MAX_PRIMARY_COUNTRY_SETS) __leave;
        for(unsigned i=0;i<g_primarySetCount;++i) {
            const PrimaryCultureSet& set=g_primarySets[i];
            if(set.country!=owner) continue;
            if(set.count>MAX_PRIMARY_CULTURES_PER_COUNTRY || set.count>(unsigned)capacity) __leave;
            for(unsigned k=0;k<set.count;++k) {
                void* c=set.cultures[k];
                if(!c || c==none) __leave;
                int j=0; while(j<total && out[j]!=c) ++j;
                if(j==total) out[total++]=c;
            }
            break;
        }
        ReleaseSRWLockShared(&g_primarySetLock); locked=false;
        if(!total && scalar) out[total++]=scalar;
        int kept=0;
        for(int i=0;i<total;++i)
            if(!CultureWasRemoved(owner,out[i])) out[kept++]=out[i];
        total=kept;
        if((total && out[0]!=scalar) || (!total && scalar)) __leave;
        primary=total;
        int count=*(int*)(owner+0xE5C);
        if(count<0 || count>4096) __leave;
        char* prev=nullptr;
        int seen=0;
        for(char* node=*(char**)(owner+0xE54);node;node=*(char**)(node+8)) {
            if(++seen>count || *(char**)(node+4)!=prev) __leave;
            prev=node;
            if(node[12]) continue;
            void* c=*(void**)node;
            if(!c || c==none || IsNoCultureObject(c)) continue;
            int j=0; while(j<total && out[j]!=c) ++j;
            if(j==total) {
                if(total==capacity) __leave;
                out[total++]=c;
            }
        }
        ok=seen==count && prev==*(char**)(owner+0xE58);
    } __except(EXCEPTION_EXECUTE_HANDLER) {ok=false;}
    if(locked) ReleaseSRWLockShared(&g_primarySetLock);
    return ok;
}
