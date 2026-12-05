// comic_config.cpp - INI parsing for Comic_dll.
#include "comic_config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace comic {
namespace {

std::string Trim(const std::string& value) {
    size_t first = 0;
    while (first < value.size() && std::isspace(static_cast<unsigned char>(value[first])))
        ++first;
    size_t last = value.size();
    while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1])))
        --last;
    return value.substr(first, last - first);
}

std::string Lower(std::string value) {
    for (char& c : value)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

std::string Upper(std::string value) {
    for (char& c : value)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return value;
}

void Warn(std::vector<std::string>* warnings, const std::string& message) {
    if (warnings)
        warnings->push_back(message);
}

bool ParseBool(const std::string& value, bool* out) {
    const std::string lower = Lower(value);
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on") {
        *out = true;
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off") {
        *out = false;
        return true;
    }
    return false;
}

bool ParseInt(const std::string& value, int minimum, int maximum, int* out) {
    if (value.empty())
        return false;
    char* end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (!end || *end != '\0' || parsed < minimum || parsed > maximum)
        return false;
    *out = static_cast<int>(parsed);
    return true;
}

std::vector<std::string> ParseCultureList(const std::string& value) {
    std::vector<std::string> cultures;
    std::string current;
    for (char c : value) {
        if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
            if (!current.empty()) {
                cultures.push_back(Lower(current));
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty())
        cultures.push_back(Lower(current));
    return cultures;
}

} // namespace

void ParseConfig(const std::string& text, Config& config,
                 std::vector<std::string>* warnings) {
    size_t start = 0;
    int lineNumber = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        const std::string raw = text.substr(start, end == std::string::npos ? std::string::npos
                                                                           : end - start);
        start = (end == std::string::npos) ? text.size() + 1 : end + 1;
        ++lineNumber;

        const std::string line = Trim(raw);
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;
        if (line.front() == '[' && line.back() == ']')
            continue; // sections are documentation only

        const size_t equals = line.find('=');
        if (equals == std::string::npos) {
            Warn(warnings, "line " + std::to_string(lineNumber) + ": missing '='");
            continue;
        }
        const std::string key = Lower(Trim(line.substr(0, equals)));
        const std::string value = Trim(line.substr(equals + 1));
        if (key.empty()) {
            Warn(warnings, "line " + std::to_string(lineNumber) + ": empty key");
            continue;
        }

        if (key == "log") {
            bool parsed = false;
            if (ParseBool(value, &parsed))
                config.log = parsed;
            else
                Warn(warnings, "line " + std::to_string(lineNumber) + ": invalid log value");
        } else if (key == "german_cultures") {
            std::vector<std::string> cultures = ParseCultureList(value);
            if (cultures.empty())
                Warn(warnings, "line " + std::to_string(lineNumber) + ": empty german_cultures");
            else
                config.germanCultures = cultures;
        } else if (key == "default_leader") {
            const std::string tag = Upper(value);
            if (tag.size() == 3)
                config.defaultLeaderTag = tag;
            else
                Warn(warnings, "line " + std::to_string(lineNumber) + ": default_leader must be a 3-letter tag");
        } else if (key == "button_x") {
            if (!ParseInt(value, 0, 4096, &config.buttonX))
                Warn(warnings, "line " + std::to_string(lineNumber) + ": invalid button_x");
        } else if (key == "button_y") {
            if (!ParseInt(value, 0, 4096, &config.buttonY))
                Warn(warnings, "line " + std::to_string(lineNumber) + ": invalid button_y");
        } else {
            Warn(warnings, "line " + std::to_string(lineNumber) + ": unknown key '" + key + "'");
        }
    }
}

bool IsGermanCulture(const Config& config, const std::string& culture) {
    const std::string lower = Lower(culture);
    for (const auto& entry : config.germanCultures)
        if (entry == lower)
            return true;
    return false;
}

} // namespace comic
