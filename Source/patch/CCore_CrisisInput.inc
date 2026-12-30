// Experimental engine adapter for the crisis model. Not installed as a hook.
static bool CrisisCountryLanded(void* country) {
    uintptr_t begin = *(uintptr_t*)((char*)country + 0x9D8);
    uintptr_t end = *(uintptr_t*)((char*)country + 0x9DC);
    return end > begin && ((end - begin) & ~uintptr_t(3)) != 0;
}
static bool CrisisContainsCulture(void** values, unsigned count, void* needle) {
    for (unsigned i = 0; i < count; ++i) if (values[i] == needle) return true;
    return false;
}
static bool CrisisCollectSnapshotInner(void* state, crisis_model::Input* result) {
    if (!state || !result || !g_base) return false;
    char* manager = *(char**)(g_base + RVA_COUNTRIES_VECTOR);
    char* world = *(char**)(g_base + 0xE588E8);
    unsigned cultureCount = *(unsigned*)(g_base + 0xE58A20);
    if (!manager || !world || !cultureCount || cultureCount > 65536) return false;
    unsigned countryCount = *(unsigned*)manager;
    void** countries = *(void***)(manager + 4);
    if (!countries || !countryCount || countryCount > 65536) return false;
    unsigned ownerIndex = *(unsigned*)((char*)state + 0x5C);
    if (!ownerIndex || ownerIndex >= countryCount || !countries[ownerIndex]) return false;
    char* owner = (char*)countries[ownerIndex];
    void* ownerPrimary[MAX_PRIMARY_CULTURES_PER_COUNTRY];
    int ownerCount = SnapshotCrisisPrimaries(owner, ownerPrimary, MAX_PRIMARY_CULTURES_PER_COUNTRY);
    if (ownerCount < 0) return false;
    for (int i = 0; i < ownerCount; ++i) {
        char* group = *(char**)((char*)ownerPrimary[i] + 0x50);
        unsigned tag = group ? *(unsigned*)(group + 0x20) : 0;
        if (tag && !crisis_model::contains(result->owner_unions, tag)) result->owner_unions.push_back(tag);
    }
    void* accepted[4096]; unsigned acceptedCount = 0;
    for (char* node = *(char**)(owner + 0xE54); node; node = *(char**)(node + 8)) {
        if (acceptedCount >= _countof(accepted)) return false;
        accepted[acceptedCount++] = *(void**)node;
    }
    unsigned* provinces = *(unsigned**)((char*)state + 0x48);
    unsigned* provincesEnd = *(unsigned**)((char*)state + 0x4C);
    if (!provinces || !provincesEnd || provincesEnd < provinces || provincesEnd - provinces > 65536) return false;
    void** provinceTable = *(void***)(world + 0xACC);
    int* population = *(int**)((char*)state + 0x110);
    if (!provinceTable || !population) return false;
    std::vector<unsigned> needed;
    for (unsigned* pp = provinces; pp < provincesEnd; ++pp) {
        char* province = (char*)provinceTable[*pp];
        if (!province) return false;
        unsigned* cores = *(unsigned**)(province + 0x148);
        unsigned* coresEnd = *(unsigned**)(province + 0x14C);
        if (!cores && !coresEnd) continue;
        if (!cores || !coresEnd || coresEnd < cores || ((coresEnd - cores) & 1) || coresEnd - cores > 131072) return false;
        for (unsigned* core = cores; core < coresEnd; core += 2) {
            unsigned index = core[1];
            if (index == ownerIndex) continue;
            if (!index || index >= countryCount || !countries[index]) return false;
            char* candidate = (char*)countries[index];
            if (!*(unsigned char*)(candidate + 0x1544)) continue;
            bool exists = false;
            for (const auto& c : result->countries) if (c.country == index) { exists = true; break; }
            if (exists) continue;
            void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
            int n = SnapshotCrisisPrimaries(candidate, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
            if (n < 0) return false;
            crisis_model::Candidate c = {}; c.country = index; c.tag = core[0]; c.landed = CrisisCountryLanded(candidate);
            bool anyUnrecognized = false;
            for (int j = 0; j < n; ++j) {
                char* culture = (char*)cultures[j];
                unsigned id = *(unsigned*)(culture + 8);
                if (id >= cultureCount || population[id] < 0) return false;
                char* group = *(char**)(culture + 0x50);
                unsigned tag = group ? *(unsigned*)(group + 0x20) : 0;
                bool recognized = CrisisContainsCulture(ownerPrimary, (unsigned)ownerCount, culture) ||
                    CrisisContainsCulture(accepted, acceptedCount, culture);
                if (!recognized) {
                    anyUnrecognized = true;
                    if (tag && !crisis_model::contains(needed, tag)) needed.push_back(tag);
                }
                crisis_model::Culture x = { id, tag, population[id], recognized, false };
                c.cultures.push_back(x);
            }
            if (anyUnrecognized) result->countries.push_back(c);
        }
    }
    // Native union-existence scan includes every landed country, including the candidate itself.
    for (unsigned i = 0; i < countryCount && result->landed_unions.size() < needed.size(); ++i) {
        char* identity = (char*)countries[i];
        if (!identity) return false;
        unsigned index = *(unsigned*)(identity + 0x20);
        if (index >= countryCount || !countries[index]) return false;
        char* candidate = (char*)countries[index];
        if (!CrisisCountryLanded(candidate)) continue;
        void* cultures[MAX_PRIMARY_CULTURES_PER_COUNTRY];
        int n = SnapshotCrisisPrimaries(candidate, cultures, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        if (n < 0) return false;
        for (int j = 0; j < n; ++j) {
            char* group = *(char**)((char*)cultures[j] + 0x50);
            unsigned tag = group ? *(unsigned*)(group + 0x20) : 0;
            if (tag && crisis_model::contains(needed, tag) && !crisis_model::contains(result->landed_unions, tag))
                result->landed_unions.push_back(tag);
        }
    }
    crisis_model::filter(*result);
    return true;
}
static bool CrisisCollectSnapshotCatch(void* state, crisis_model::Input* result) {
    try { return CrisisCollectSnapshotInner(state, result); } catch (...) { return false; }
}
static bool CrisisCollectSnapshot(void* state, crisis_model::Input* result) {
    __try { return CrisisCollectSnapshotCatch(state, result); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Experimental calculation only. Callers must not use this as a runtime hook
// until byte signatures, ABI, ordering and synchronization are verified.
struct CrisisSelectionResult { unsigned tag; unsigned country; bool eligible; int ratio; };
static bool CrisisCalculateSelectionInner(void* state, CrisisSelectionResult* selection) {
    crisis_model::Input input;
    if (!CrisisCollectSnapshotInner(state, &input)) return false;
    struct Scored { const crisis_model::Candidate* candidate; std::int64_t value; };
    std::vector<Scored> ranking;
    for (const auto& candidate : input.countries) {
        bool active = false;
        for (const auto& culture : candidate.cultures) if (culture.active) { active = true; break; }
        ranking.push_back({ &candidate, active ? crisis_model::score(candidate) : -1 });
    }
    std::sort(ranking.begin(), ranking.end(), [](const Scored& a, const Scored& b) { return a.value > b.value; });
    const crisis_model::Candidate* best = !ranking.empty() && ranking[0].value >= 0 ? ranking[0].candidate : 0;
    selection->eligible = best != 0;
    selection->tag = best ? best->tag : 0x2D2D2D;
    selection->country = best ? best->country : 0;
    selection->ratio = 0;
    if (!best) return true;
    const int total = *(int*)((char*)state + 0xC8);
    std::int64_t initialRatio = total > 0 ? crisis_model::ratio(ranking[0].value, total) : 0;
    if (initialRatio < 0 || initialRatio > INT_MAX) return false;
    selection->ratio = (int)initialRatio;
    char* world = *(char**)(g_base + 0xE588E8);
    char* manager = *(char**)(g_base + RVA_COUNTRIES_VECTOR);
    if (!world || !manager) return false;
    unsigned* provinces = *(unsigned**)((char*)state + 0x48);
    unsigned* provincesEnd = *(unsigned**)((char*)state + 0x4C);
    if (!provinces || provinces == provincesEnd || !*provinces) return true;
    void** provinceTable = *(void***)(world + 0xACC);
    if (!provinceTable) return false;
    char* province = (char*)provinceTable[*provinces];
    if (!province || !*(unsigned*)(province + 0x164)) return true;
    void** regionNode = *(void***)(province + 0x15C);
    if (!regionNode || !*regionNode) return true;
    unsigned regionIndex = *(unsigned*)((char*)*regionNode + 0x6C);
    char* focusTable = *(char**)(world + 0xBF0);
    unsigned count = *(unsigned*)manager;
    void** countries = *(void***)(manager + 4);
    if (!focusTable || !countries || count > 65536) return false;
    unsigned owner = *(unsigned*)((char*)state + 0x5C);
    for (unsigned i = 0; i < count; ++i) {
        char* country = (char*)countries[i];
        if (!country) return false;
        unsigned tag = *(unsigned*)(country + 0x1C);
        unsigned index = *(unsigned*)(country + 0x20);
        if (!index || index == owner || (tag & 0xFFFFFF) == 0x424552) continue;
        if (index >= count) return false;
        void** byRegion = *(void***)(focusTable + index * 0x10);
        if (!byRegion) return false;
        char* focus = (char*)byRegion[regionIndex];
        if (!focus) return false;
        if (*(int*)(focus + 0xEC) > 0) {
            selection->tag = tag;
            selection->country = index;
            std::int64_t amount = 0;
            for (const auto& candidate : input.countries)
                if (candidate.country == index) { amount = crisis_model::score(candidate); break; }
            const std::int64_t overrideRatio = total > 0 ? crisis_model::ratio(amount, total) : 0;
            if (overrideRatio < 0 || overrideRatio > INT_MAX) return false;
            selection->ratio = (int)overrideRatio;
            break;
        }
    }
    return true;
}
static bool CrisisCalculateSelectionCatch(void* state, CrisisSelectionResult* selection) {
    try { return CrisisCalculateSelectionInner(state, selection); } catch (...) { return false; }
}
static bool CrisisCalculateSelection(void* state, CrisisSelectionResult* selection) {
    __try { return CrisisCalculateSelectionCatch(state, selection); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static int CrisisCalculateRatioInner(void* state, unsigned target) {
    crisis_model::Input input;
    if (!CrisisCollectSnapshotInner(state, &input)) return -1;
    std::int64_t amount = 0;
    for (const auto& candidate : input.countries)
        if (candidate.country == target) { amount = crisis_model::score(candidate); break; }
    int total = *(int*)((char*)state + 0xC8);
    if (total <= 0) return 0;
    const std::int64_t r = crisis_model::ratio(amount, total);
    return r < 0 || r > INT_MAX ? -1 : (int)r;
}
static int CrisisCalculateRatioCatch(void* state, unsigned target) {
    try { return CrisisCalculateRatioInner(state, target); } catch (...) { return -1; }
}
static int CrisisCalculateRatio(void* state, unsigned target) {
    __try { return CrisisCalculateRatioCatch(state, target); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
#ifndef CRISIS_UNIT_TEST
struct CrisisRuntimeSnapshot { void* state; unsigned target; int ratio; bool valid; };
__declspec(thread) static CrisisRuntimeSnapshot g_crisisRuntime = {};
static volatile LONG g_crisisFlashpointEnabled = 0;
static void* g_crisisNativeSelector = 0;
static void* g_crisisUpdateTrampoline = 0;
static void* g_crisisTooltipTrampoline = 0;
static void* g_crisisUpdateResume = 0;
static void* g_crisisTooltipResume = 0;
__declspec(align(16)) static unsigned char g_crisisUpdateCode[32];
__declspec(align(16)) static unsigned char g_crisisTooltipCode[32];
static void __cdecl CrisisApplySelection(void* state, int oldTension) {
    g_crisisRuntime.valid = false;
    if (!g_crisisFlashpointEnabled || !state) return;
    __try {
        unsigned ownerIndex = *(unsigned*)((char*)state + 0x5C);
        char* owner = (char*)CountryByIndex(ownerIndex);
        if (!owner || *(unsigned char*)(owner + 0xCF4)) return;
        unsigned* begin = *(unsigned**)((char*)state + 0x48);
        unsigned* end = *(unsigned**)((char*)state + 0x4C);
        if (!begin || !end || end < begin || end - begin > 65536) return;
        unsigned capital = *(unsigned*)(owner + 0xBE4);
        for (unsigned* p = begin; p < end; ++p) if (*p == capital) return;
        CrisisSelectionResult selection = {};
        if (!CrisisCalculateSelection(state, &selection)) return;
        bool nativeEligible = *(unsigned char*)((char*)state + 0x27C) != 0;
        if (selection.eligible) {
            if (!nativeEligible) *(int*)((char*)state + 0x280) = oldTension;
            *(unsigned*)((char*)state + 0x284) = selection.tag;
            *(unsigned*)((char*)state + 0x288) = selection.country;
            *(unsigned char*)((char*)state + 0x27C) = 1;
            g_crisisRuntime.state = state;
            g_crisisRuntime.target = selection.country;
            g_crisisRuntime.ratio = selection.ratio;
            g_crisisRuntime.valid = true;
        } else {
            *(unsigned char*)((char*)state + 0x27C) = 0;
            *(int*)((char*)state + 0x280) = 0;
            *(unsigned*)((char*)state + 0x284) = 0x2D2D2D;
            *(unsigned*)((char*)state + 0x288) = 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_crisisRuntime.valid = false; }
}
static int __cdecl CrisisUpdateRatio(void* state, unsigned target) {
    return g_crisisFlashpointEnabled && g_crisisRuntime.valid && g_crisisRuntime.state == state &&
        g_crisisRuntime.target == target ? g_crisisRuntime.ratio : -1;
}
static int __cdecl CrisisTooltipRatio(void* state, unsigned target) {
    return g_crisisFlashpointEnabled ? CrisisCalculateRatio(state, target) : -1;
}
__declspec(naked) static void CrisisSelectionThunk() { __asm {
    push dword ptr [esi+280h]
    call dword ptr [g_crisisNativeSelector]
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push dword ptr [esi+36]
    push dword ptr [esi+4]
    call CrisisApplySelection
    add esp,8
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    lea esp,[esp+4]
    ret
} }
__declspec(naked) static void CrisisUpdateRatioThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi+4]
    push dword ptr [eax+288h]
    push eax
    call CrisisUpdateRatio
    add esp,8
    test eax,eax
    js updateNative
    mov [esi+28],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_crisisUpdateResume]
updateNative:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_crisisUpdateTrampoline]
} }
__declspec(naked) static void CrisisTooltipRatioThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    mov eax,[esi]
    push dword ptr [eax+288h]
    push eax
    call CrisisTooltipRatio
    add esp,8
    test eax,eax
    js tooltipNative
    mov [esi+4],eax
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_crisisTooltipResume]
tooltipNative:
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_crisisTooltipTrampoline]
} }
static bool CrisisWriteBytes(DWORD rva, const void* bytes, unsigned length) {
    void* addr = (void*)(g_base + rva); DWORD oldProtect = 0;
    if (!VirtualProtect(addr, length, PAGE_EXECUTE_READWRITE, &oldProtect)) return false;
    memcpy(addr, bytes, length);
    FlushInstructionCache(GetCurrentProcess(), addr, length);
    DWORD ignored = 0;
    return VirtualProtect(addr, length, oldProtect, &ignored) != FALSE;
}
static bool InstallCrisisFlashpointMultiPrimary() {
    static const unsigned char selectSig[] = {0xE8,0x3D,0xFB,0xFF,0xFF};
    unsigned char updateSig[] = {0x8B,0x15,0xE4,0x87,0x25,0x01};
    AdjustPreferredAddress(updateSig,2);
    static const unsigned char tooltipSig[] = {0x8B,0x0C,0x8A,0x8B,0x89,0x64,0x0E,0x00,0x00};
    const DWORD selectRva = 0xD3BBE, updateRva = 0xD3D92, tooltipRva = 0xD4537;
    if (memcmp((void*)(g_base+selectRva),selectSig,sizeof(selectSig)) ||
        memcmp((void*)(g_base+updateRva),updateSig,sizeof(updateSig)) ||
        memcmp((void*)(g_base+tooltipRva),tooltipSig,sizeof(tooltipSig))) {
        Log("CrisisFlashpoint: signature mismatch; native retained"); return false;
    }
    g_crisisNativeSelector = (void*)(g_base+0xD3700);
    g_crisisUpdateResume = (void*)(g_base+0xD3DFF);
    g_crisisTooltipResume = (void*)(g_base+0xD45B0);
    if (!StealToTrampoline(updateRva,sizeof(updateSig),g_crisisUpdateCode,sizeof(g_crisisUpdateCode),
        updateSig,(void*)&CrisisUpdateRatioThunk,&g_crisisUpdateTrampoline,"CrisisFlashpoint/update")) return false;
    if (!StealToTrampoline(tooltipRva,sizeof(tooltipSig),g_crisisTooltipCode,sizeof(g_crisisTooltipCode),
        tooltipSig,(void*)&CrisisTooltipRatioThunk,&g_crisisTooltipTrampoline,"CrisisFlashpoint/tooltip")) {
        CrisisWriteBytes(updateRva,updateSig,sizeof(updateSig)); return false;
    }
    unsigned char patch[5] = {0xE8,0,0,0,0};
    intptr_t displacement = (intptr_t)(void*)&CrisisSelectionThunk - (intptr_t)(g_base+selectRva+5);
    memcpy(patch+1,&displacement,4);
    if (!CrisisWriteBytes(selectRva,patch,sizeof(patch))) {
        CrisisWriteBytes(selectRva,selectSig,sizeof(selectSig));
        CrisisWriteBytes(tooltipRva,tooltipSig,sizeof(tooltipSig));
        CrisisWriteBytes(updateRva,updateSig,sizeof(updateSig)); return false;
    }
    InterlockedExchange(&g_crisisFlashpointEnabled,1);
    Log("CrisisFlashpoint: multi-primary selection and ratios installed");
    return true;
}
#endif
