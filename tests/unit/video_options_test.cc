#include "core/config.h"
#include "core/objects.h"
#include "engine/video_options.h"
#include "engine/world.h"

#include <catch_amalgamated.hpp>

#include <random>
#include <string>
#include <vector>

TEST_CASE("a video setting that is not a number or does not fit in an int falls back to its default", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    REQUIRE(rune::videoSection() == "WinDrv.WindowsClient");
    auto [stored, expected] = GENERATE(table<std::string, int32_t>({
        { "3", 3 },
        { " 3", 3 },
        { "+2", 2 },
        { "-1", -1 },
        { "TRUE", 1 },
        { "false", 0 },
        { "2147483647", 2147483647 },
        { "-2147483648", -2147483647 - 1 },
        { "2147483648", 7 },
        { "-2147483649", 7 },
        { "99999999999999999999", 7 },
        { "abc", 7 },
        { "", 7 },
    }));
    INFO("stored '" << stored << "'");
    rune::config::system().set("WinDrv.WindowsClient", "OpenRuneProbe", stored);
    CHECK(rune::videoSetting("OpenRuneProbe", 7) == expected);
    CHECK(rune::videoSetting("OpenRuneMissing", 7) == 7);
}

TEST_CASE("the display mode comes from StartupFullscreen until a display mode is saved", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::Ini& ini = rune::config::system();
    rune::Ini saved = ini;
    ini = rune::Ini();
    ini.set("WinDrv.WindowsClient", "StartupFullscreen", "True");
    CHECK(rune::displayModeSetting() == rune::DisplayMode::Fullscreen);
    ini.set("WinDrv.WindowsClient", "StartupFullscreen", "False");
    CHECK(rune::displayModeSetting() == rune::DisplayMode::Windowed);
    ini.set("WinDrv.WindowsClient", "DisplayMode", "2");
    CHECK(rune::displayModeSetting() == rune::DisplayMode::Borderless);
    ini.set("WinDrv.WindowsClient", "DisplayMode", "9");
    CHECK(rune::displayModeSetting() == rune::DisplayMode::Borderless);
    ini.set("WinDrv.WindowsClient", "DisplayMode", "-4");
    CHECK(rune::displayModeSetting() == rune::DisplayMode::Windowed);
    ini = saved;
}

TEST_CASE("fuzzed display mode values always give one of the three modes", "[data][fuzz]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::Ini& ini = rune::config::system();
    rune::Ini saved = ini;
    std::mt19937 rng(Catch::getSeed());
    const std::vector<std::string> garbage = { "", "-1", "0", "1", "2", "3", "99999999999", "-99999999999", "True", "False", "abc", "2.7", " 1", "0x10", "1e9" };
    for (int round = 0; round < 200; round++) {
        ini = rune::Ini();
        std::string mode = garbage[rng() % garbage.size()];
        std::string startup = garbage[rng() % garbage.size()];
        bool hasMode = rng() % 3 != 0;
        INFO("DisplayMode=" << (hasMode ? mode : std::string("missing")) << " StartupFullscreen=" << startup);
        if (hasMode) {
            ini.set("WinDrv.WindowsClient", "DisplayMode", mode);
        }
        ini.set("WinDrv.WindowsClient", "StartupFullscreen", startup);
        int32_t value = static_cast<int32_t>(rune::displayModeSetting());
        CHECK(value >= 0);
        CHECK(value <= 2);
    }
    ini = saved;
}
