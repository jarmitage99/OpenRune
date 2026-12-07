#pragma once

#include "engine/resources.h"

#include <atomic>
#include <cstddef>
#include <unordered_set>

namespace rune {
    namespace lightbuild {
        struct Stats {
            size_t surfaces = 0;
            size_t lights = 0;
            size_t texels = 0;
            size_t lightLinks = 0;
            bool cancelled = false;
        };

        Stats rebuild(ULevel* level, const std::unordered_set<UObject*>* selected = nullptr, const std::atomic<bool>* cancel = nullptr);
    }
}
