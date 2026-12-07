#pragma once

#include <string>
#include <vector>

struct V2ModAPI;

// Installs the topbar/window hooks, resolves the configured German cultures
// and starts the in-game visibility check. Returns true when at least one hook
// was installed; every failure is logged.
bool ComicUiInstall(const V2ModAPI* api, const std::vector<std::string>& germanCultures,
                    int buttonX, int buttonY);

// True when the country's primary culture is one of the configured German
// cultures. Used by the live map for arbitrary province owners.
bool ComicIsGermanCountry(void* country);
