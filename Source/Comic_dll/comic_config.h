// comic_config.h - configuration for Comic_dll. Pure text parsing so the
// same code is host-testable without Windows headers.
#pragma once

#include <string>
#include <vector>

namespace comic {

struct Config {
    bool log = true;
    // Default German sub-cultures. The engine's group is `germanic`, but the
    // group also contains `ashkenazi`; the default membership is the two
    // German sub-cultures. A mod may add its own by editing the INI.
    std::vector<std::string> germanCultures = {"north_german", "south_german"};
    std::string defaultLeaderTag = "AUS";
    int buttonX = 8;
    int buttonY = 101;
};

// Parse INI-style text. Unknown keys, malformed lines and invalid values are
// ignored and reported in `warnings`; the previous value stays in place.
void ParseConfig(const std::string& text, Config& config,
                 std::vector<std::string>* warnings);

// True when `culture` is in the configured German list (exact match).
bool IsGermanCulture(const Config& config, const std::string& culture);

} // namespace comic
