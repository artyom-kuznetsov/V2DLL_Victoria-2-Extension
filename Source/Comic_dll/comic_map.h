#pragma once

struct V2ModAPI;

// Loads comic_map_ids.bin and installs the ordered GUI draw hook. The hook
// paints a live province-colour texture over the congress map icon.
bool ComicMapInstall(const V2ModAPI* api, const char* ownDir);

// Set by the UI when the standalone congress window is created.
void ComicMapSetIcon(void* icon);
