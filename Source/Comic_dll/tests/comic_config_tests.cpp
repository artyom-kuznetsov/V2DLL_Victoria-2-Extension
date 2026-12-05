// Host tests for Comic_dll configuration parsing.
#include "../comic_config.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                                 \
    do {                                                                                 \
        if (!(condition)) {                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);             \
            ++g_failures;                                                                \
        }                                                                                \
    } while (0)

void TestDefaults() {
    comic::Config config;
    std::vector<std::string> warnings;
    comic::ParseConfig("", config, &warnings);
    CHECK(warnings.empty());
    CHECK(config.log);
    CHECK(config.germanCultures.size() == 2);
    CHECK(config.germanCultures[0] == "north_german");
    CHECK(config.germanCultures[1] == "south_german");
    CHECK(config.defaultLeaderTag == "AUS");
    CHECK(config.buttonX == 8);
    CHECK(config.buttonY == 101);
}

void TestOverrides() {
    comic::Config config;
    std::vector<std::string> warnings;
    const std::string text =
        "[Comic]\n"
        "log = 0\n"
        "german_cultures = north_german, south_german bavarian\n"
        "default_leader = pru\n"
        "button_x = 12\n"
        "button_y = 140\n";
    comic::ParseConfig(text, config, &warnings);
    CHECK(warnings.empty());
    CHECK(!config.log);
    CHECK(config.germanCultures.size() == 3);
    CHECK(config.germanCultures[2] == "bavarian");
    CHECK(config.defaultLeaderTag == "PRU");
    CHECK(config.buttonX == 12);
    CHECK(config.buttonY == 140);
}

void TestInvalidValuesKeepDefaults() {
    comic::Config config;
    std::vector<std::string> warnings;
    const std::string text =
        "log = maybe\n"
        "german_cultures =\n"
        "default_leader = AUST\n"
        "button_x = -4\n"
        "button_y = 99999\n";
    comic::ParseConfig(text, config, &warnings);
    CHECK(warnings.size() == 5);
    CHECK(config.log);
    CHECK(config.germanCultures.size() == 2);
    CHECK(config.defaultLeaderTag == "AUS");
    CHECK(config.buttonX == 8);
    CHECK(config.buttonY == 101);
}

void TestUnknownKeyAndMalformedLineWarn() {
    comic::Config config;
    std::vector<std::string> warnings;
    comic::ParseConfig("wat = 1\nno equals here\n", config, &warnings);
    CHECK(warnings.size() == 2);
}

void TestCommentsSectionsAndWhitespace() {
    comic::Config config;
    std::vector<std::string> warnings;
    const std::string text =
        "# comment\n"
        "; another\n"
        "  [Comic]  \n"
        "  log   =   true  \n";
    comic::ParseConfig(text, config, &warnings);
    CHECK(warnings.empty());
    CHECK(config.log);
}

void TestCultureLookup() {
    comic::Config config;
    CHECK(comic::IsGermanCulture(config, "north_german"));
    CHECK(comic::IsGermanCulture(config, "SOUTH_GERMAN"));
    CHECK(!comic::IsGermanCulture(config, "ashkenazi"));
    CHECK(!comic::IsGermanCulture(config, "dutch"));
}

} // namespace

int main() {
    TestDefaults();
    TestOverrides();
    TestInvalidValuesKeepDefaults();
    TestUnknownKeyAndMalformedLineWarn();
    TestCommentsSectionsAndWhitespace();
    TestCultureLookup();
    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("comic_config_tests: ALL OK\n");
    return 0;
}
