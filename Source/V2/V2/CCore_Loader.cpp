// CCore_Loader.cpp - minimal creatinecore.dll.
//
// The built-in game patches moved to patch.dll (see patch.vcxproj). What
// remains here is the loader:
//   - reads LOAD_DLL_FROM_MOD_FOLDER (and the logging/local-config plumbing)
//     from z_CreatineCore\creatinecore_settings.ini;
//   - loads z_CreatineCore\patch.dll if present (the patch module);
//   - loads plugin DLLs from the active mod folders (LOAD_DLL_FROM_MOD_FOLDER)
//     and from z_CreatineCore\dll_Submods\;
//   - exposes the V2ModAPI helpers (Log, PatchSlot, StealToTrampoline).
//
// The tiny dinput8.dll proxy still loads this DLL as
// "<game>\z_CreatineCore\creatinecore.dll" when the game starts.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "CCore_Shared.h"

#define CCORE_LOADER_VERSION "6.45"

// Keep these in sync with V2TechButton.cpp (patch.dll keeps the full version).
DWORD g_base = 0;

struct LoaderSettings
{
    bool log = false;
    bool debugLog = false;
    bool loadDllFromModFolder = true;
};

static LoaderSettings g_loaderSettings;
static HMODULE g_selfModule = 0;
static CRITICAL_SECTION g_logCs;
static bool g_logCsInit = false;

static wchar_t g_ccoreDirW[MAX_PATH];
static char    g_ccoreDirA[MAX_PATH];
static bool    g_ccoreDirReady = false;

static wchar_t g_logsDir[MAX_PATH];
static wchar_t g_logFile[MAX_PATH];
static bool    g_logDirReady = false;

static void InitOwnDir()
{
    if (g_ccoreDirReady)
        return;

    wchar_t path[MAX_PATH];
    path[0] = 0;
    HMODULE m = 0;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            (LPCWSTR)&InitOwnDir, &m))
    {
        DWORD n = GetModuleFileNameW(m, path, MAX_PATH);
        if (!n || n >= MAX_PATH)
            path[0] = 0;
    }
    wchar_t* slash = path[0] ? wcsrchr(path, L'\\') : 0;
    if (slash)
    {
        *slash = 0;
        wcscpy_s(g_ccoreDirW, path);
    }
    else
    {
        DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
        slash = (n && n < MAX_PATH) ? wcsrchr(path, L'\\') : 0;
        if (slash)
        {
            *slash = 0;
            swprintf_s(g_ccoreDirW, L"%s\\z_CreatineCore", path);
        }
        else
            wcscpy_s(g_ccoreDirW, L"z_CreatineCore");
    }
    WideCharToMultiByte(CP_ACP, 0, g_ccoreDirW, -1, g_ccoreDirA, MAX_PATH, 0, 0);
    g_ccoreDirA[MAX_PATH - 1] = 0;
    g_ccoreDirReady = true;
}

const char* V2_OwnDir()
{
    InitOwnDir();
    return g_ccoreDirA;
}

static void InitLogDir()
{
    if (g_logDirReady)
        return;

    InitOwnDir();
    swprintf_s(g_logsDir, L"%s\\Logs", g_ccoreDirW);
    if (!CreateDirectoryW(g_logsDir, NULL))
    {
        DWORD err = GetLastError();
        if (err != ERROR_ALREADY_EXISTS)
            wcscpy_s(g_logsDir, L"Logs");
        CreateDirectoryW(g_logsDir, NULL);
    }
    swprintf_s(g_logFile, L"%s\\v2dll.log", g_logsDir);
    g_logDirReady = true;
}

// Appends to the same Logs\v2dll.log as patch.dll. The named mutex makes the
// first logger in the process truncate the previous run's file and the other
// one append to it.
void Log(const char* fmt, ...)
{
    if (!g_loaderSettings.log)
        return;

    InitLogDir();
    if (g_logCsInit)
        EnterCriticalSection(&g_logCs);

    static bool s_modeKnown = false;
    static bool s_truncate = false;
    if (!s_modeKnown)
    {
        s_modeKnown = true;
        HANDLE owner = CreateMutexW(NULL, FALSE, L"Local\\CreatineCore_v2dll_log_owner");
        s_truncate = owner && GetLastError() != ERROR_ALREADY_EXISTS;
    }

    FILE* f = 0;
    if (_wfopen_s(&f, g_logFile, s_truncate ? L"w" : L"a") != 0 || !f)
    {
        if (g_logCsInit)
            LeaveCriticalSection(&g_logCs);
        return;
    }
    s_truncate = false;

    fprintf(f, "[%u] ", GetCurrentProcessId());
    va_list ap;
    va_start(ap, fmt);
    __try
    {
        vfprintf(f, fmt, ap);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        fprintf(f, "<bad log argument>");
    }
    va_end(ap);
    fprintf(f, "\n");
    fclose(f);

    if (g_logCsInit)
        LeaveCriticalSection(&g_logCs);
}

bool V2_DebugLogEnabled()
{
    return g_loaderSettings.debugLog;
}

double ConsParseNumber(const char* s)
{
    while (*s == ' ' || *s == '\t')
        ++s;
    bool neg = false;
    if (*s == '-')
    {
        neg = true;
        ++s;
    }
    double v = 0.0;
    while (*s >= '0' && *s <= '9')
        v = v * 10.0 + (*s++ - '0');
    if (*s == '.')
    {
        ++s;
        double scale = 0.1;
        while (*s >= '0' && *s <= '9')
        {
            v += (*s++ - '0') * scale;
            scale *= 0.1;
        }
    }
    return neg ? -v : v;
}

bool PatchSlot(DWORD rvaVtable, int slotIndex, void* replacement, void** outOriginal)
{
    void** slot = (void**)(g_base + rvaVtable) + slotIndex;

    DWORD oldProtect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;

    if (outOriginal)
        *outOriginal = *slot;

    *slot = replacement;

    VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
    return true;
}

bool StealToTrampoline(DWORD rva, unsigned steal, unsigned char* tramp, int trampSize,
    const unsigned char* expect, void* hook, void** orig, const char* tag, bool quietFailure)
{
    unsigned char* src = (unsigned char*)(g_base + rva);
    if (steal < 5 || steal > 16 || trampSize < (int)(steal + 5))
        return false;
    if (expect && memcmp(src, expect, steal) != 0)
    {
        if (!quietFailure)
            Log("%s: signature mismatch rva %06X (%02X %02X %02X %02X)",
                tag, rva, src[0], src[1], src[2], src[3]);
        return false;
    }

    DWORD old = 0;
    if (!VirtualProtect(tramp, trampSize, PAGE_EXECUTE_READWRITE, &old))
        return false;
    memcpy(tramp, src, steal);
    tramp[steal] = 0xE9;
    *(DWORD*)(tramp + steal + 1) = (DWORD)(src + steal) - ((DWORD)(tramp + steal + 5));
    *orig = tramp;

    if (!VirtualProtect(src, steal, PAGE_EXECUTE_READWRITE, &old))
        return false;
    unsigned char jmp[16];
    memset(jmp, 0x90, steal);
    jmp[0] = 0xE9;
    *(DWORD*)(jmp + 1) = (DWORD)(DWORD_PTR)hook - ((DWORD)src + 5);
    memcpy(src, jmp, steal);
    VirtualProtect(src, steal, old, &old);
    FlushInstructionCache(GetCurrentProcess(), src, steal);
    FlushInstructionCache(GetCurrentProcess(), tramp, trampSize);
    if (!quietFailure && g_loaderSettings.debugLog)
        Log("%s: hook rva %06X", tag, rva);
    return true;
}

static void GetGameDirectory(char* outDir, size_t outSize)
{
    outDir[0] = 0;
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, path, sizeof(path));
    if (!n || n >= sizeof(path))
        return;
    char* lastSlash = strrchr(path, '\\');
    if (!lastSlash)
        return;
    *lastSlash = 0;
    strncpy_s(outDir, outSize, path, _TRUNCATE);
}

static const char* FindModArg(const char* from)
{
    if (!from)
        return 0;
    for (const char* p = from; *p; ++p)
    {
        if (p[0] == '-' && (p[1] == 'm' || p[1] == 'M') && (p[2] == 'o' || p[2] == 'O') &&
            (p[3] == 'd' || p[3] == 'D') &&
            (p[4] == '=' || p[4] == ' ' || p[4] == '\t'))
            return p;
    }
    return 0;
}

static bool OpenModFileCandidate(const char* modFile, FILE** outFile)
{
    *outFile = 0;
    if (!modFile || !modFile[0])
        return false;
    if (fopen_s(outFile, modFile, "r") == 0 && *outFile)
        return true;
    char gameDir[MAX_PATH];
    GetGameDirectory(gameDir, sizeof(gameDir));
    if (!gameDir[0])
        return false;
    char alt[MAX_PATH * 2];
    if (_snprintf_s(alt, sizeof(alt), _TRUNCATE, "%s\\%s", gameDir, modFile) > 0 &&
        fopen_s(outFile, alt, "r") == 0 && *outFile)
        return true;
    const size_t length = strlen(modFile);
    const bool hasModExtension = length > 4 && _stricmp(modFile + length - 4, ".mod") == 0;
    const bool hasPrefix = _strnicmp(modFile, "mod\\", 4) == 0 || _strnicmp(modFile, "mod/", 4) == 0;
    if (!hasModExtension && !hasPrefix)
    {
        if (_snprintf_s(alt, sizeof(alt), _TRUNCATE, "%s\\mod\\%s.mod", gameDir, modFile) > 0 &&
            fopen_s(outFile, alt, "r") == 0 && *outFile)
            return true;
        if (_snprintf_s(alt, sizeof(alt), _TRUNCATE, "%s\\mod\\%s", gameDir, modFile) > 0 &&
            fopen_s(outFile, alt, "r") == 0 && *outFile)
            return true;
    }
    return false;
}

static bool ResolveModFolderAt(const char* modArg, char* outFolder, size_t outSize)
{
    if (!modArg)
        return false;
    while (*modArg == ' ' || *modArg == '\t')
        ++modArg;

    char modFile[MAX_PATH] = { 0 };
    size_t i = 0;
    if (*modArg == '"')
    {
        ++modArg;
        while (*modArg && *modArg != '"' && i < sizeof(modFile) - 1)
            modFile[i++] = *modArg++;
    }
    else
    {
        while (*modArg && i < sizeof(modFile) - 1)
        {
            if (modArg[0] == ' ' && modArg[1] == '-')
                break;
            modFile[i++] = *modArg++;
        }
        while (i > 0 && (modFile[i - 1] == ' ' || modFile[i - 1] == '"'))
            --i;
    }
    modFile[i] = '\0';
    if (modFile[0] == '\0')
        return false;

    FILE* f = 0;
    if (!OpenModFileCandidate(modFile, &f))
    {
        Log("ResolveModFolder: cannot open %s (command line)", modFile);
        return false;
    }

    bool found = false;
    char line[512];
    while (fgets(line, sizeof(line), f))
    {
        char* p = line;
        while (*p == ' ' || *p == '\t')
            ++p;
        if (_strnicmp(p, "path", 4) != 0)
            continue;
        char* cursor = p + 4;
        if (*cursor != ' ' && *cursor != '\t' && *cursor != '=')
            continue;
        while (*cursor == ' ' || *cursor == '\t')
            ++cursor;
        if (*cursor != '=')
            continue;
        ++cursor;
        while (*cursor == ' ' || *cursor == '\t')
            ++cursor;
        bool quoted = (*cursor == '"');
        if (quoted)
            ++cursor;
        size_t len = 0;
        while (*cursor && *cursor != '\r' && *cursor != '\n' &&
               (quoted ? *cursor != '"' : (*cursor != ' ' && *cursor != '\t' && *cursor != '#')))
        {
            if (len + 1 < outSize)
                outFolder[len++] = *cursor;
            ++cursor;
        }
        outFolder[len] = '\0';
        if (len > 0)
        {
            found = true;
            break;
        }
    }
    fclose(f);
    return found;
}

static void ApplyLoaderSetting(const char* key, const char* value)
{
    int v = atoi(value) != 0;
    if (_stricmp(key, "ENABLE_LOG") == 0)
        g_loaderSettings.log = v;
    else if (_stricmp(key, "DEBUG_LOG") == 0)
        g_loaderSettings.debugLog = v;
    else if (_stricmp(key, "LOAD_DLL_FROM_MOD_FOLDER") == 0)
        g_loaderSettings.loadDllFromModFolder = v;
}

static void LoadLoaderSettingsFrom(const char* path)
{
    FILE* f = 0;
    if (fopen_s(&f, path, "r") != 0 || !f)
    {
        Log("LoadSettingsFrom: '%s' not found (loader defaults)", path);
        return;
    }
    Log("LoadSettingsFrom: reading '%s'", path);
    char line[4096];
    while (fgets(line, sizeof(line), f))
    {
        char* eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        const char* value = eq + 1;
        char key[64];
        size_t klen = strlen(line);
        if (klen >= sizeof(key))
            klen = sizeof(key) - 1;
        memcpy(key, line, klen);
        key[klen] = '\0';
        while (klen > 0 && (key[klen - 1] == ' ' || key[klen - 1] == '\t'))
            key[--klen] = '\0';
        ApplyLoaderSetting(key, value);
    }
    fclose(f);
}

static void WriteDefaultLoaderSettings(const char* path)
{
    FILE* f = 0;
    if (fopen_s(&f, path, "w") != 0 || !f)
        return;
    fprintf(f,
        "; CreatineCore loader settings (creatinecore.dll).\n"
        "; Built-in patches and script extensions live in patch.dll and read patch.ini.\n"
        "; This file only controls the loader (mod/plugin DLL loading and logging).\n"
        "LOAD_DLL_FROM_MOD_FOLDER=%d\n"
        "ENABLE_LOG=%d\n"
        "DEBUG_LOG=%d\n",
        g_loaderSettings.loadDllFromModFolder ? 1 : 0,
        g_loaderSettings.log ? 1 : 0,
        g_loaderSettings.debugLog ? 1 : 0);
    fclose(f);
}

static void LoadLoaderSettings()
{
    char rootPath[MAX_PATH];
    _snprintf_s(rootPath, sizeof(rootPath), _TRUNCATE, "%s\\creatinecore_settings.ini", V2_OwnDir());
    if (GetFileAttributesA(rootPath) == INVALID_FILE_ATTRIBUTES)
        WriteDefaultLoaderSettings(rootPath);
    LoadLoaderSettingsFrom(rootPath);
}

// Built-in patches live in patch.dll next to creatinecore.dll (a copy in
// dll_Submods\ is accepted as a fallback). Without patch.dll the core only
// loads plugins/submods.
static void LoadPatchDllIfPresent()
{
    InitOwnDir();
    wchar_t path[MAX_PATH];
    swprintf_s(path, L"%s\\patch.dll", g_ccoreDirW);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
    {
        swprintf_s(path, L"%s\\dll_Submods\\patch.dll", g_ccoreDirW);
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
        {
            Log("Core: patch.dll not found - creatinecore runs as loader only (no built-in patches)");
            return;
        }
    }
    char pathA[MAX_PATH];
    WideCharToMultiByte(CP_ACP, 0, path, -1, pathA, (int)sizeof(pathA), 0, 0);
    pathA[sizeof(pathA) - 1] = 0;
    HMODULE m = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m)
    {
        Log("Core: cannot load %s (error %lu)", pathA, GetLastError());
        return;
    }
    Log("Core: %s loaded", pathA);
}

// patch.dll defers its config fingerprint until plugins and submods are loaded.
static void CallPatchConfigFingerprint()
{
    HMODULE patch = GetModuleHandleA("patch.dll");
    if (!patch)
        return;
    typedef void (__cdecl* tFingerprint)();
    tFingerprint fn = (tFingerprint)GetProcAddress(patch, "CCore_PatchLogConfigFingerprint");
    if (!fn)
        fn = (tFingerprint)GetProcAddress(patch, "_CCore_PatchLogConfigFingerprint");
    if (!fn)
        return;
    __try
    {
        fn();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("Core: CCore_PatchLogConfigFingerprint failed");
    }
}

static bool InstallLoader()
{
    g_base = (DWORD)GetModuleHandleA(NULL);
    if (!g_base)
        return false;

    LoadLoaderSettings();
    Log("---- CreatineCore loader ---- version %s pid=%u tid=%u",
        CCORE_LOADER_VERSION, GetCurrentProcessId(), GetCurrentThreadId());
    Log("base = %08X", g_base);
    Log("loadDllFromModFolder=%d",
        (int)g_loaderSettings.loadDllFromModFolder);

    // Built-in patches first, so plugins see a patched game.
    LoadPatchDllIfPresent();

    if (g_loaderSettings.loadDllFromModFolder)
    {
        const char* cmd = GetCommandLineA();
        int modsSeen = 0;
        for (const char* p = FindModArg(cmd); p; p = FindModArg(p + 5))
        {
            char modDir[MAX_PATH];
            if (ResolveModFolderAt(p + 5, modDir, sizeof(modDir)))
            {
                ++modsSeen;
                LoadV2Mods(modDir);
            }
        }
        Log("ModLoader: %d active mod(s) on the command line", modsSeen);
    }
    else
    {
        Log("ModLoader: LOAD_DLL_FROM_MOD_FOLDER=0 (mod folder DLLs are not loaded)");
    }

    LoadV2Submods();
    CallPatchConfigFingerprint();

    Log("Loader: done");
    return true;
}

// Exports also used by patch.dll (bridge) and by diagnostics tools.
extern "C" __declspec(dllexport) const char* __cdecl V2DLL_CoreVersion()
{
    return CCORE_LOADER_VERSION;
}

extern "C" __declspec(dllexport) const char* __cdecl CCore_CoreVersion()
{
    return CCORE_LOADER_VERSION;
}

extern "C" __declspec(dllexport) int __cdecl CCore_GetRunningPlugins(char names[][64], int maxCount)
{
    return V2_GetRunningPlugins(names, maxCount);
}

extern "C" __declspec(dllexport) int __cdecl CCore_AddrInPlugin(DWORD addr)
{
    return V2_AddrInPlugin(addr) ? 1 : 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        g_selfModule = hModule;
        InitOwnDir();
        InitLogDir();
        InitializeCriticalSection(&g_logCs);
        g_logCsInit = true;
        bool ok = false;
        __try
        {
            ok = InstallLoader();
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            ok = false;
        }
        Log("Core: attach, Install = %d", (int)ok);
    }
    return TRUE;
}
