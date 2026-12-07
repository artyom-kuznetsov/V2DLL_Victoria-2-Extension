// comic_dll.cpp - Comic_dll: German Confederation congress.
//
// Build as a Win32 Release DLL. Output: Comic_dll.dll.
// Install it in "<game>\z_CreatineCore\dll_Submods\" (or in the active mod
// folder). CreatineCore calls V2Mod_Init once after its own patches load.
//
// This revision is the loadable skeleton: it validates the plugin API, reads
// Comic_dll.ini next to the DLL, and logs its configuration. The button and
// the congress window are added in the next work units.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string>
#include <vector>

#include "V2ModAPI.h"
#include "comic_config.h"
#include "comic_log.h"
#include "comic_map.h"
#include "comic_ui.h"

#define COMIC_DLL_VERSION "0.2.0"

static HMODULE g_module = nullptr;
static const V2ModAPI* g_api = nullptr;
static comic::Config g_config;
static std::string g_ownDir;

static const char kDefaultIni[] =
    "# Comic_dll - German Confederation congress\r\n"
    "# This file is created on first load. Restart the game after editing.\r\n"
    "\r\n"
    "[Comic]\r\n"
    "# Write to the CreatineCore log.\r\n"
    "log = 1\r\n"
    "# Primary cultures the mod treats as German. Add a mod culture here.\r\n"
    "german_cultures = north_german south_german\r\n"
    "# Default Confederation leader when it is a German Great Power.\r\n"
    "default_leader = AUS\r\n"
    "# Placeholder round button position (top-left, below the flag bar).\r\n"
    "button_x = 8\r\n"
    "button_y = 140\r\n";

static void ComicLog(const char* format, ...) {
    char text[1024];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(text, sizeof(text), _TRUNCATE, format, args);
    va_end(args);
    // The separate comic_log.txt is always written; the CreatineCore log is
    // optional and can be disabled by ENABLE_LOG.
    ComicWriteLog("Comic_dll: %s", text);
    if (g_config.log && g_api && g_api->Log)
        g_api->Log("Comic_dll: %s", text);
}

static bool ReadWholeFile(const std::string& path, std::string* out) {
    HANDLE file = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    char buffer[4096];
    DWORD read = 0;
    out->clear();
    while (ReadFile(file, buffer, sizeof(buffer), &read, nullptr) && read)
        out->append(buffer, read);
    CloseHandle(file);
    return true;
}

static void WriteDefaultIni(const std::string& path) {
    HANDLE file = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    WriteFile(file, kDefaultIni, static_cast<DWORD>(sizeof(kDefaultIni) - 1), &written, nullptr);
    CloseHandle(file);
}

static void ResolveOwnDir() {
    char path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameA(g_module, path, MAX_PATH);
    g_ownDir.clear();
    if (!length || length >= MAX_PATH)
        return;
    for (DWORD i = length; i > 0; --i) {
        if (path[i - 1] == '\\' || path[i - 1] == '/') {
            g_ownDir.assign(path, i - 1);
            return;
        }
    }
}

extern "C" __declspec(dllexport) int __cdecl V2Mod_Init(const V2ModAPI* api) {
    if (!api || api->size < sizeof(V2ModAPI) || api->apiVersion != V2MOD_API_VERSION)
        return 0;
    g_api = api;
    ResolveOwnDir();
    ComicLogOpen(g_ownDir.empty() ? nullptr : g_ownDir.c_str());
    ComicLog("version %s loaded (game base %08X, dir=%s)", COMIC_DLL_VERSION,
             api->gameBase, g_ownDir.c_str());

    if (g_ownDir.empty()) {
        ComicLog("cannot resolve the DLL folder; using built-in configuration");
    } else {
        const std::string iniPath = g_ownDir + "\\Comic_dll.ini";
        std::string text;
        if (!ReadWholeFile(iniPath, &text)) {
            WriteDefaultIni(iniPath);
            if (!ReadWholeFile(iniPath, &text))
                ComicLog("cannot create or read %s; using built-in configuration", iniPath.c_str());
        }
        if (!text.empty()) {
            std::vector<std::string> warnings;
            comic::ParseConfig(text, g_config, &warnings);
            for (const auto& warning : warnings)
                ComicLog("config: %s", warning.c_str());
        }
    }

    ComicLog("config: log=%d default_leader=%s button=%d,%d german_cultures=%u",
             g_config.log ? 1 : 0, g_config.defaultLeaderTag.c_str(),
             g_config.buttonX, g_config.buttonY,
             static_cast<unsigned>(g_config.germanCultures.size()));
    const bool ui = ComicUiInstall(g_api, g_config.germanCultures, g_config.buttonX,
                                   g_config.buttonY);
    ComicLog("UI hooks: %s", ui ? "installed" : "failed");
    const bool map = !g_ownDir.empty() && ComicMapInstall(g_api, g_ownDir.c_str());
    ComicLog("live map: %s", map ? "installed" : "disabled");
    ComicLog("skeleton loaded; congress window is bound when the topbar is built");
    return 1;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
    } else if (reason == DLL_PROCESS_DETACH) {
        ComicLogClose();
    }
    return TRUE;
}
