#pragma once

struct V2ModAPI;

// Installs the topbar/window hooks and the in-game hotkey. Returns true when
// at least one hook was installed; every failure is logged.
bool ComicUiInstall(const V2ModAPI* api);
