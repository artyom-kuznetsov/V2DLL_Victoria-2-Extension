// Ordered primary-culture persistence for Core. Included after CopyPrimarySet.
// This code is task-local until all hook and lifecycle checks pass.
static bool g_orderSyncActive = false;
static void* g_orderTramp[4] = {};
__declspec(align(16)) static unsigned char g_orderCode[4][32] = {};
static const char* const ORDER_VERSION_FLAG = "ccore_primary_order_v1";
static const char* const ORDER_BANK_FLAG = "ccore_primary_order_bank1";

static bool OrderFlagActive(void* country, const char* name)
{
    void* flag = FindCountryFlag(country, name);
    return flag && *((unsigned char*)flag + 0x1C) != 0;
}

// Collect a bank from native CFlags. Flag names encode position and culture.
// All active entries must be unique and dense. Empty banks are valid.
static bool OrderReadBank(void* country, unsigned bank, void** cultures, unsigned* count, bool clear)
{
    void** pending = 0;
    bool result = false;
    __try {
        void* slots[MAX_PRIMARY_CULTURES_PER_COUNTRY] = {};
        unsigned used = 0, visited = 0, highest = 0, found = 0;
        char prefix[32] = {};
        _snprintf_s(prefix, sizeof(prefix), _TRUNCATE, "ccore_order%u_", bank);
        const unsigned plen = (unsigned)strlen(prefix);
        void* root = *(void**)((char*)country + OFF_COUNTRY_FLAGS + 4);
        if (root) {
            pending = (void**)HeapAlloc(GetProcessHeap(), 0, 65536u * sizeof(void*));
            if (!pending) __leave;
            pending[used++] = root;
        }
        while (used) {
            if (++visited > 65536) __leave;
            char* node = (char*)pending[--used];
            void* flag = *(void**)node;
            if (flag && *((unsigned char*)flag + 0x1C)) {
                char name[160] = {};
                if (!ReadEngineStringSafe(flag, name, sizeof(name))) __leave;
                if (_strnicmp(name, prefix, plen) == 0) {
                    const char* s = name + plen;
                    if (strlen(s) < 5 || s[0] < '0' || s[0] > '9' || s[1] < '0' || s[1] > '9' ||
                        s[2] < '0' || s[2] > '9' || s[3] != '_') __leave;
                    unsigned i = (s[0]-'0')*100 + (s[1]-'0')*10 + s[2]-'0';
                    if (i >= MAX_PRIMARY_CULTURES_PER_COUNTRY || !IsValidCultureId(s+4)) __leave;
                    if (clear) *((unsigned char*)flag + 0x1C) = 0;
                    else {
                        if (slots[i]) __leave;
                        void* culture = LookupCulture(s+4);
                        if (!culture || IsNoCultureObject(culture)) __leave;
                        slots[i] = culture;
                        if (i+1 > highest) highest = i+1;
                        ++found;
                    }
                }
            }
            for (unsigned off=8; off<=16; off+=4) {
                void* child = *(void**)(node+off);
                if (child) { if (used == 65536) __leave; pending[used++] = child; }
            }
        }
        if (!clear) {
            if (found != highest) __leave;
            for (unsigned i=0; i<highest; ++i) {
                if (!slots[i]) __leave;
                for (unsigned j=0; j<i; ++j) if (slots[j] == slots[i]) __leave;
                cultures[i] = slots[i];
            }
            *count = highest;
        }
        result = true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { result = false; }
    if (pending) HeapFree(GetProcessHeap(), 0, pending);
    return result;
}

// Two banks keep the previous complete snapshot if building the next fails.
static bool OrderWrite(void* country, void** cultures, unsigned count)
{
    if (!country || count > MAX_PRIMARY_CULTURES_PER_COUNTRY) return false;
    bool exists = OrderFlagActive(country, ORDER_VERSION_FLAG);
    if (exists) {
        void* previous[MAX_PRIMARY_CULTURES_PER_COUNTRY] = {};
        unsigned previousCount = 0;
        unsigned active = OrderFlagActive(country, ORDER_BANK_FLAG) ? 1u : 0u;
        if (OrderReadBank(country, active, previous, &previousCount, false) && previousCount == count) {
            bool same = true;
            for (unsigned i=0; i<count; ++i) if (previous[i] != cultures[i]) { same = false; break; }
            if (same) return true;
        }
    }
    unsigned next = exists && !OrderFlagActive(country, ORDER_BANK_FLAG) ? 1u : 0u;
    if (!OrderReadBank(country, next, 0, 0, true)) return false;
    for (unsigned i=0; i<count; ++i) {
        char id[96] = {}, prefix[32] = {};
        if (!cultures[i] || !ReadEngineStringSafe((char*)cultures[i]+0x18, id, sizeof(id)) || !IsValidCultureId(id)) return false;
        _snprintf_s(prefix, sizeof(prefix), _TRUNCATE, "ccore_order%u_%03u_", next, i);
        if (!WritePrimaryFlag(country, prefix, id, true)) return false;
    }
    if (!WritePrimaryFlag(country, "", ORDER_BANK_FLAG, next != 0)) return false;
    return WritePrimaryFlag(country, "", ORDER_VERSION_FLAG, true);
}

static void __cdecl OrderCommit(void* country)
{
    if (!g_orderSyncActive || !country) return;
    bool locked = false;
    __try {
        void* list[MAX_PRIMARY_CULTURES_PER_COUNTRY] = {};
        unsigned count = CopyPrimarySet(country, list, MAX_PRIMARY_CULTURES_PER_COUNTRY);
        if (!OrderWrite(country, list, count)) { Log("PrimaryOrder: persistence failed country=%p", country); return; }
        void* first = count ? list[0] : NativeNullCulture();
        if (!first) return;
        AcquireSRWLockExclusive(&g_primarySetLock);
        locked = true;
        PrimaryCultureSet* set = GetPrimarySetLocked(country);
        if (set) { *(void**)((char*)country+OFF_COUNTRY_PRIMARY) = first; set->compatibilityPrimary = first; }
        ReleaseSRWLockExclusive(&g_primarySetLock);
        locked = false;
        *(unsigned char*)((char*)country+0x94) = 1;
    } __except(EXCEPTION_EXECUTE_HANDLER) { Log("PrimaryOrder: commit failed country=%p", country); }
    if (locked) ReleaseSRWLockExclusive(&g_primarySetLock);
}

static void __cdecl OrderClearCache()
{
    if (!g_orderSyncActive) return;
    AcquireSRWLockExclusive(&g_primarySetLock);
    memset(g_primarySets, 0, sizeof(g_primarySets));
    g_primarySetCount = 0;
    ReleaseSRWLockExclusive(&g_primarySetLock);
}

static void __cdecl OrderCommitAll()
{
    if (!g_orderSyncActive) return;
    void* countries[MAX_PRIMARY_COUNTRY_SETS] = {};
    AcquireSRWLockShared(&g_primarySetLock);
    unsigned count = g_primarySetCount;
    if (count > MAX_PRIMARY_COUNTRY_SETS) count = MAX_PRIMARY_COUNTRY_SETS;
    for (unsigned i=0; i<count; ++i) countries[i] = g_primarySets[i].country;
    ReleaseSRWLockShared(&g_primarySetLock);
    for (unsigned i=0; i<count; ++i) OrderCommit(countries[i]);
}

static void __cdecl OrderRestoreAll()
{
    if (!g_orderSyncActive) return;
    bool locked = false;
    __try {
        OrderClearCache();
        char* manager = *(char**)(g_base + RVA_COUNTRIES_VECTOR);
        void** begin = manager ? *(void***)(manager+4) : 0;
        void** end = manager ? *(void***)(manager+8) : 0;
        if (!begin || !end || end < begin || end-begin > 8192) return;
        for (void** p=begin; p<end; ++p) {
            void* country = *p;
            if (!country || !OrderFlagActive(country, ORDER_VERSION_FLAG)) continue;
            void* list[MAX_PRIMARY_CULTURES_PER_COUNTRY] = {};
            unsigned count = 0, bank = OrderFlagActive(country, ORDER_BANK_FLAG) ? 1u : 0u;
            if (!OrderReadBank(country, bank, list, &count, false)) { Log("PrimaryOrder: invalid saved order country=%p", country); continue; }
            void* first = count ? list[0] : NativeNullCulture();
            if (!first) continue;
            AcquireSRWLockExclusive(&g_primarySetLock);
            locked = true;
            PrimaryCultureSet* set = GetPrimarySetLocked(country);
            if (set) {
                memset(set->cultures, 0, sizeof(set->cultures));
                memset(set->historyMember, 0, sizeof(set->historyMember));
                set->count = count;
                for (unsigned i=0; i<count; ++i) { set->cultures[i]=list[i]; set->historyMember[i]=1; }
                set->compatibilityPrimary = first;
                *(void**)((char*)country+OFF_COUNTRY_PRIMARY) = first;
            }
            ReleaseSRWLockExclusive(&g_primarySetLock);
            locked = false;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { Log("PrimaryOrder: restore failed"); }
    if (locked) ReleaseSRWLockExclusive(&g_primarySetLock);
}

__declspec(naked) static void OrderHistoryBeginThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    call OrderClearCache
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_orderTramp]
} }
__declspec(naked) static void OrderHistoryEndThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    call OrderCommitAll
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_orderTramp+4]
} }
__declspec(naked) static void OrderLoadEndThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    call OrderRestoreAll
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_orderTramp+8]
} }
__declspec(naked) static void OrderWorldRefreshThunk() { __asm {
    pushfd
    pushad
    mov esi,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    call OrderCommitAll
    fxrstor [esp]
    mov esp,esi
    popad
    popfd
    jmp dword ptr [g_orderTramp+12]
} }

static bool InstallPrimaryOrderSync()
{
    const DWORD rvas[4] = {0x23EFA4,0x23F047,0x27F63B,0x288050};
    unsigned char a[] = {0x8B,0x15,0xD4,0x88,0x25,0x01};
    unsigned char b[] = {0x8B,0x1D,0xE8,0x88,0x25,0x01};
    unsigned char c[] = {0xC7,0x45,0xFC,0xFF,0xFF,0xFF,0xFF};
    unsigned char d[] = {0x55,0x8B,0xEC,0x83,0xE4,0xF8};
    AdjustPreferredAddress(a,2); AdjustPreferredAddress(b,2);
    unsigned char* sigs[4] = {a,b,c,d};
    unsigned lens[4] = {sizeof(a),sizeof(b),sizeof(c),sizeof(d)};
    void* hooks[4] = {(void*)&OrderHistoryBeginThunk,(void*)&OrderHistoryEndThunk,(void*)&OrderLoadEndThunk,(void*)&OrderWorldRefreshThunk};
    for (unsigned i=0; i<4; ++i) if (memcmp((void*)(g_base+rvas[i]),sigs[i],lens[i])) { Log("PrimaryOrder: signature mismatch rva=%08X", rvas[i]); return false; }
    for (unsigned i=0; i<4; ++i) {
        if (!StealToTrampoline(rvas[i],lens[i],g_orderCode[i],sizeof(g_orderCode[i]),sigs[i],hooks[i],&g_orderTramp[i],"PrimaryOrder")) {
            for (unsigned j=0; j<i; ++j) { DWORD old=0; void* site=(void*)(g_base+rvas[j]); if (VirtualProtect(site,lens[j],PAGE_EXECUTE_READWRITE,&old)) { memcpy(site,sigs[j],lens[j]); DWORD ignored; VirtualProtect(site,lens[j],old,&ignored); FlushInstructionCache(GetCurrentProcess(),site,lens[j]); } }
            return false;
        }
    }
    g_orderSyncActive = true;
    Log("PrimaryOrder: lifecycle hooks installed");
    return true;
}
