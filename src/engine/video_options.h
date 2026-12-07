#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace rune {
    enum class DisplayMode : int32_t {
        Windowed = 0,
        Fullscreen = 1,
        Borderless = 2,
    };

    std::string videoSection();
    int32_t videoSetting(const char* key, int32_t fallback);
    int32_t uiScale(int32_t screenHeight);
    DisplayMode displayModeSetting();

    extern std::function<void(DisplayMode)> setDisplayModeHook;

    void registerVideoOptionsHooks();
}
