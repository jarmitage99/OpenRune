#include "audio/audio.h"
#include "core/config.h"
#include "core/objects.h"
#include "core/url.h"
#include "core/vm.h"
#include "engine/actor.h"
#include "engine/canvas_hooks.h"
#include "engine/console.h"
#include "engine/icon.h"
#include "engine/input.h"
#include "engine/movie.h"
#include "engine/net.h"
#include "engine/resources.h"
#include "engine/savegame.h"
#include "engine/video_options.h"
#include "engine/world.h"
#include "game/video.h"
#include "render/lighting.h"
#include "render/scene_renderer.h"
#ifdef RUNE_NETWORKING
#include "net/gns_transport.h"
#endif

#include <SDL.h>

#ifndef _WIN32
#include <sys/select.h>
#include <unistd.h>
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>

EM_JS(void, showPageError, (const char* text), { Module.showError(UTF8ToString(text)); });
#endif

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
#ifdef __EMSCRIPTEN__
    constexpr bool browser = true;
#else
    constexpr bool browser = false;
#endif

    uint8_t translateKey(SDL_Keycode key)
    {
        if (key >= SDLK_a && key <= SDLK_z) {
            return static_cast<uint8_t>(rune::IK_A + (key - SDLK_a));
        }
        if (key >= SDLK_0 && key <= SDLK_9) {
            return static_cast<uint8_t>(rune::IK_0 + (key - SDLK_0));
        }
        if (key >= SDLK_F1 && key <= SDLK_F12) {
            return static_cast<uint8_t>(rune::IK_F1 + (key - SDLK_F1));
        }
        if (key >= SDLK_KP_1 && key <= SDLK_KP_9) {
            return static_cast<uint8_t>(rune::IK_NumPad0 + 1 + (key - SDLK_KP_1));
        }
        switch (key) {
        case SDLK_KP_0:
            return rune::IK_NumPad0;
        case SDLK_BACKSPACE:
            return rune::IK_Backspace;
        case SDLK_TAB:
            return rune::IK_Tab;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            return rune::IK_Enter;
        case SDLK_LSHIFT:
        case SDLK_RSHIFT:
            return rune::IK_Shift;
        case SDLK_LCTRL:
        case SDLK_RCTRL:
            return rune::IK_Ctrl;
        case SDLK_LALT:
        case SDLK_RALT:
            return rune::IK_Alt;
        case SDLK_PAUSE:
            return rune::IK_Pause;
        case SDLK_CAPSLOCK:
            return rune::IK_CapsLock;
        case SDLK_ESCAPE:
            return rune::IK_Escape;
        case SDLK_SPACE:
            return rune::IK_Space;
        case SDLK_PAGEUP:
            return rune::IK_PageUp;
        case SDLK_PAGEDOWN:
            return rune::IK_PageDown;
        case SDLK_END:
            return rune::IK_End;
        case SDLK_HOME:
            return rune::IK_Home;
        case SDLK_LEFT:
            return rune::IK_Left;
        case SDLK_UP:
            return rune::IK_Up;
        case SDLK_RIGHT:
            return rune::IK_Right;
        case SDLK_DOWN:
            return rune::IK_Down;
        case SDLK_INSERT:
            return rune::IK_Insert;
        case SDLK_DELETE:
            return rune::IK_Delete;
        case SDLK_KP_MULTIPLY:
            return rune::IK_GreyStar;
        case SDLK_KP_PLUS:
            return rune::IK_GreyPlus;
        case SDLK_KP_MINUS:
            return rune::IK_GreyMinus;
        case SDLK_KP_PERIOD:
            return rune::IK_NumPadPeriod;
        case SDLK_KP_DIVIDE:
            return rune::IK_GreySlash;
        case SDLK_NUMLOCKCLEAR:
            return rune::IK_NumLock;
        case SDLK_SCROLLLOCK:
            return rune::IK_ScrollLock;
        case SDLK_SEMICOLON:
            return rune::IK_Semicolon;
        case SDLK_EQUALS:
            return rune::IK_Equals;
        case SDLK_COMMA:
            return rune::IK_Comma;
        case SDLK_MINUS:
            return rune::IK_Minus;
        case SDLK_PERIOD:
            return rune::IK_Period;
        case SDLK_SLASH:
            return rune::IK_Slash;
        case SDLK_BACKQUOTE:
            return rune::IK_Tilde;
        case SDLK_LEFTBRACKET:
            return rune::IK_LeftBracket;
        case SDLK_BACKSLASH:
            return rune::IK_Backslash;
        case SDLK_RIGHTBRACKET:
            return rune::IK_RightBracket;
        case SDLK_QUOTE:
            return rune::IK_SingleQuote;
        default:
            return rune::IK_None;
        }
    }

    uint8_t translateButton(uint8_t button)
    {
        switch (button) {
        case SDL_BUTTON_LEFT:
            return rune::IK_LeftMouse;
        case SDL_BUTTON_RIGHT:
            return rune::IK_RightMouse;
        case SDL_BUTTON_MIDDLE:
            return rune::IK_MiddleMouse;
        default:
            return rune::IK_None;
        }
    }

    struct Options {
        std::string map;
        std::string screenshot;
        int frames = -1;
        int width = 1280;
        int height = 720;
        int port = 0;
        bool dedicated = false;
        bool headless = false;
        bool control = false;
        bool sizeGiven = false;
        std::vector<std::string> commands;
        std::vector<std::pair<int, std::string>> actions;
        std::string renderer;
    };

    Options parseOptions(int argc, char** argv)
    {
        Options options;
        for (int i = 1; i < argc; i++) {
            std::string arg = argv[i];
            if (arg == "--screenshot" && i + 1 < argc) {
                options.screenshot = argv[++i];
            } else if (arg == "--frames" && i + 1 < argc) {
                options.frames = std::atoi(argv[++i]);
            } else if (arg == "--width" && i + 1 < argc) {
                options.width = std::atoi(argv[++i]);
                options.sizeGiven = true;
            } else if (arg == "--height" && i + 1 < argc) {
                options.height = std::atoi(argv[++i]);
                options.sizeGiven = true;
            } else if (arg == "--port" && i + 1 < argc) {
                options.port = std::atoi(argv[++i]);
            } else if (arg == "--headless") {
                options.headless = true;
            } else if (arg == "--control") {
                options.control = true;
            } else if (arg == "--server" || arg == "-server") {
                options.dedicated = true;
            } else if (arg == "--renderer" && i + 1 < argc) {
                options.renderer = argv[++i];
            } else if (arg == "--exec" && i + 1 < argc) {
                options.commands.push_back(argv[++i]);
            } else if (arg == "--at" && i + 1 < argc) {
                std::string spec = argv[++i];
                size_t colon = spec.find(':');
                if (colon != std::string::npos) {
                    options.actions.emplace_back(std::atoi(spec.substr(0, colon).c_str()), spec.substr(colon + 1));
                }
            } else if (arg == "-alladmin") {
                rune::World::allAdmin = true;
            } else {
                options.map = rune::stripProtocol(arg);
            }
        }
        return options;
    }

    void saveBmp(const std::string& path, const std::vector<uint8_t>& rgba, int width, int height)
    {
        std::vector<uint8_t> pixels = rgba;
        SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormatFrom(pixels.data(), width, height, 32, width * 4, SDL_PIXELFORMAT_ABGR8888);
        SDL_SaveBMP(surface, path.c_str());
        SDL_FreeSurface(surface);
    }

    int listenPort(const Options& options, const std::string& url)
    {
        if (options.port > 0) {
            return options.port;
        }
        std::string port = rune::urlOption(url, "port");
        if (!port.empty()) {
            return std::atoi(port.c_str());
        }
        return std::atoi(rune::config::system().get("URL", "Port").value_or(std::to_string(rune::net::DefaultPort)).c_str());
    }

    std::unique_ptr<rune::net::Transport> listenOn(int port)
    {
#ifdef RUNE_NETWORKING
        return rune::net::listenTransport(port);
#else
        static_cast<void>(port);
        return nullptr;
#endif
    }

    std::unique_ptr<rune::net::Transport> connectTo(const std::string& address)
    {
#ifdef RUNE_NETWORKING
        return rune::net::connectTransport(address);
#else
        static_cast<void>(address);
        return nullptr;
#endif
    }

    bool hasOption(const std::string& url, std::string_view key)
    {
        size_t mark = url.find('?');
        while (mark != std::string::npos) {
            size_t next = url.find('?', mark + 1);
            std::string item = url.substr(mark + 1, next == std::string::npos ? std::string::npos : next - mark - 1);
            if (rune::iequals(item.substr(0, item.find('=')), key)) {
                return true;
            }
            mark = next;
        }
        return false;
    }

    std::string joinOptionsFor(const std::string& url)
    {
        size_t question = url.find('?');
        std::string joinOptions = question == std::string::npos ? std::string() : url.substr(question);
        for (const auto& [key, value] : rune::config::user().section("DefaultPlayer")) {
            if (!hasOption(joinOptions, key)) {
                joinOptions += "?" + key + "=" + value;
            }
        }
        return joinOptions;
    }

    bool isServerAddress(const std::string& url)
    {
        std::string host = url.substr(0, url.find_first_of("?/"));
        if (host.empty()) {
            return false;
        }
        if (host.find(':') != std::string::npos || rune::iequals(host, "localhost")) {
            return true;
        }
        return host.find('.') != std::string::npos && host.find_first_not_of("0123456789.") == std::string::npos;
    }

    bool collectGarbage()
    {
        std::string section = rune::config::system().get("Engine.Engine", "GameEngine").value_or("Engine.GameEngine");
        return rune::iequals(rune::config::system().get(section, "CollectGarbage").value_or("False"), "True");
    }

    bool isLocalMap(const std::string& url)
    {
        std::string map = std::filesystem::path(url.substr(0, url.find('?'))).stem().string();
        std::string localMap = std::filesystem::path(rune::config::system().get("URL", "LocalMap").value_or("Entry")).stem().string();
        return rune::iequals(map, "Entry") || rune::iequals(map, localMap);
    }

    void printPlayers(rune::World& world)
    {
        for (rune::UObject* a : world.actors) {
            if (a && !a->destroyed && rune::isPlayerPawn(a)) {
                rune::Vector location = rune::actor::Location(a);
                rune::UObject* info = rune::pawn::PlayerReplicationInfo(a);
                std::string name = info ? rune::playerreplicationinfo::PlayerName(info) : std::string("?");
                std::printf("pawn %s name %s role %d at %.1f %.1f %.1f health %d state %s\n", a->cls->name.c_str(), name.c_str(), rune::actor::Role(a), static_cast<double>(location.x), static_cast<double>(location.y), static_cast<double>(location.z), rune::pawn::Health(a), rune::vm::stateName(a).c_str());
            }
        }
    }

    rune::UObject* findPlayer(rune::World& world, const std::string& name)
    {
        for (rune::UObject* a : world.actors) {
            if (a && !a->destroyed && rune::isPlayerPawn(a) && rune::pawn::PlayerReplicationInfo(a) && rune::playerreplicationinfo::PlayerName(rune::pawn::PlayerReplicationInfo(a)) == name) {
                return a;
            }
        }
        return nullptr;
    }

    std::vector<rune::UObject*> actorsOfClass(rune::World& world, const std::string& className)
    {
        std::vector<rune::UObject*> found;
        for (rune::UObject* a : world.actors) {
            if (a && !a->destroyed && a->isA(rune::Name(className))) {
                found.push_back(a);
            }
        }
        return found;
    }

    void dumpActors(rune::World& world, const std::string& rest)
    {
        std::istringstream words(rest);
        std::string className;
        words >> className;
        std::vector<std::string> names;
        for (std::string name; words >> name;) {
            names.push_back(name);
        }
        for (rune::UObject* a : actorsOfClass(world, className)) {
            std::string line = "actor " + a->cls->name.str();
            for (const std::string& name : names) {
                rune::UProperty* property = a->cls->findProperty(rune::Name(name));
                if (property) {
                    line += " " + name + "=" + property->toText(a->data + property->offset);
                }
            }
            std::printf("%s\n", line.c_str());
        }
    }

    void facePlayer(rune::UObject* pawn, const rune::Vector& target)
    {
        rune::Vector delta = target - (rune::actor::Location(pawn) + rune::Vector { 0, 0, rune::pawn::BaseEyeHeight(pawn) });
        rune::Rotator facing;
        facing.yaw = static_cast<int32_t>(std::atan2(delta.y, delta.x) * 32768.0f / rune::Pi);
        facing.pitch = static_cast<int32_t>(std::atan2(delta.z, std::sqrt(delta.x * delta.x + delta.y * delta.y)) * 32768.0f / rune::Pi) & 65535;
        rune::pawn::ViewRotation(pawn) = facing;
        rune::actor::Velocity(pawn) = {};
        rune::vm::Call(pawn, rune::Name("ClientSetLocation")).v(rune::actor::Location(pawn)).r(facing).run();
        rune::Vector location = rune::actor::Location(pawn);
        std::printf("placed at %.1f %.1f %.1f\n", static_cast<double>(location.x), static_cast<double>(location.y), static_cast<double>(location.z));
    }

    void placePlayer(rune::World& world, const std::string& rest, bool move)
    {
        std::istringstream words(rest);
        std::string playerName;
        std::string className;
        size_t index = 0;
        float distance = 70.0f;
        float raise = 0.0f;
        words >> playerName >> className >> index >> distance >> raise;
        rune::UObject* pawn = findPlayer(world, playerName);
        std::vector<rune::UObject*> targets = actorsOfClass(world, className);
        if (!pawn || index >= targets.size()) {
            std::printf("place failed\n");
            return;
        }
        rune::Vector target = rune::actor::Location(targets[index]);
        if (!move) {
            facePlayer(pawn, target + rune::Vector { 0, 0, raise });
            return;
        }
        for (int step = 0; step < 24; step++) {
            float angle = static_cast<float>(step % 8) * rune::Pi / 4.0f;
            float lift = static_cast<float>(step / 8) * 40.0f;
            rune::Vector spot = target + rune::Vector { std::cos(angle) * distance, std::sin(angle) * distance, lift };
            if (!world.fastLineCheck(spot, target) || !world.farMoveActor(pawn, spot, true, false)) {
                continue;
            }
            world.farMoveActor(pawn, spot, false, false);
            facePlayer(pawn, target + rune::Vector { 0, 0, raise });
            return;
        }
        std::printf("place failed\n");
    }

    void giveItem(rune::World& world, const std::string& rest)
    {
        std::istringstream words(rest);
        std::string playerName;
        std::string className;
        words >> playerName >> className;
        rune::UObject* pawn = findPlayer(world, playerName);
        rune::UClass* cls = rune::objects::findClass(className);
        rune::UObject* item = pawn && cls ? world.spawn(cls, nullptr, rune::Name(), rune::actor::Location(pawn), {}, nullptr, true) : nullptr;
        if (!item) {
            std::printf("give failed\n");
            return;
        }
        rune::vm::Call(item, rune::Name("Touch")).obj(pawn).run();
        if (!item->destroyed) {
            world.destroy(item);
        }
        std::printf("gave %s %s\n", playerName.c_str(), className.c_str());
    }

    bool worldAction(rune::World& world, const std::string& verb, const std::string& rest)
    {
        if (verb == "players") {
            printPlayers(world);
        } else if (verb == "dump") {
            dumpActors(world, rest);
        } else if (verb == "place") {
            placePlayer(world, rest, true);
        } else if (verb == "face") {
            placePlayer(world, rest, false);
        } else if (verb == "give") {
            giveItem(world, rest);
        } else {
            return false;
        }
        return true;
    }

    std::vector<std::string> controlLines()
    {
        std::vector<std::string> lines;
#ifndef _WIN32
        static std::string buffer;
        static bool open = true;
        while (open) {
            fd_set ready;
            FD_ZERO(&ready);
            FD_SET(0, &ready);
            timeval none {};
            if (select(1, &ready, nullptr, nullptr, &none) <= 0) {
                break;
            }
            char chunk[512];
            ssize_t count = read(0, chunk, sizeof(chunk));
            if (count <= 0) {
                open = false;
                break;
            }
            buffer.append(chunk, static_cast<size_t>(count));
        }
        size_t end = 0;
        while ((end = buffer.find('\n')) != std::string::npos) {
            lines.push_back(buffer.substr(0, end));
            buffer.erase(0, end + 1);
        }
#endif
        return lines;
    }

    class Game {
    public:
        explicit Game(const Options& settings)
            : options(settings)
        {
        }

        static bool isWindowed(rune::DisplayMode mode)
        {
            return mode == rune::DisplayMode::Windowed;
        }

        std::pair<int, int> desktopSize() const
        {
            SDL_DisplayMode desktop {};
            if (SDL_GetDesktopDisplayMode(std::max(SDL_GetWindowDisplayIndex(window), 0), &desktop) != 0) {
                return { options.width, options.height };
            }
            return { desktop.w, desktop.h };
        }

        void saveVideoMode(rune::DisplayMode mode, int width, int height)
        {
            rune::Ini& ini = rune::config::system();
            std::string section = rune::videoSection();
            if (mode == rune::DisplayMode::Windowed) {
                ini.set(section, "WindowedViewportX", std::to_string(width));
                ini.set(section, "WindowedViewportY", std::to_string(height));
            } else if (mode == rune::DisplayMode::Fullscreen) {
                ini.set(section, "FullscreenViewportX", std::to_string(width));
                ini.set(section, "FullscreenViewportY", std::to_string(height));
            }
            ini.set(section, "DisplayMode", std::to_string(static_cast<int>(mode)));
            ini.set(section, "StartupFullscreen", isWindowed(mode) ? "False" : "True");
            ini.save();
        }

        std::pair<int, int> savedSize(rune::DisplayMode mode) const
        {
            if (mode == rune::DisplayMode::Borderless) {
                return desktopSize();
            }
            if (mode == rune::DisplayMode::Fullscreen) {
                auto [desktopWidth, desktopHeight] = desktopSize();
                return { rune::videoSetting("FullscreenViewportX", desktopWidth), rune::videoSetting("FullscreenViewportY", desktopHeight) };
            }
            return { rune::videoSetting("WindowedViewportX", options.width), rune::videoSetting("WindowedViewportY", options.height) };
        }

        bool applyVideoMode(rune::DisplayMode mode, int width, int height)
        {
            if (browser && mode == rune::DisplayMode::Fullscreen) {
                mode = rune::DisplayMode::Borderless;
            }
            if (!video.setWindowMode(mode, width, height)) {
                std::fprintf(stderr, "cannot change display mode: %s\n", SDL_GetError());
                return false;
            }
            displayMode = mode;
            if (!isWindowed(mode)) {
                lastFullscreenMode = mode;
            }
            return true;
        }

        void switchDisplayMode(rune::DisplayMode mode)
        {
            auto [width, height] = savedSize(mode);
            if (applyVideoMode(mode, width, height)) {
                saveVideoMode(displayMode, width, height);
            }
        }

        std::string availableResolutions()
        {
            std::pair<int, int> current;
            SDL_GetWindowSize(window, &current.first, &current.second);
            if (displayMode == rune::DisplayMode::Borderless) {
                return std::to_string(current.first) + "x" + std::to_string(current.second);
            }
            int display = std::max(SDL_GetWindowDisplayIndex(window), 0);
            std::vector<std::pair<int, int>> sizes;
            for (int i = 0; i < SDL_GetNumDisplayModes(display); i++) {
                SDL_DisplayMode mode {};
                if (SDL_GetDisplayMode(display, i, &mode) == 0 && mode.w >= 640 && mode.h >= 480) {
                    sizes.emplace_back(mode.w, mode.h);
                }
            }
            if (displayMode == rune::DisplayMode::Windowed) {
                static const std::pair<int, int> common[] = {
                    { 640, 480 },
                    { 800, 600 },
                    { 1024, 768 },
                    { 1152, 864 },
                    { 1280, 720 },
                    { 1280, 800 },
                    { 1280, 960 },
                    { 1280, 1024 },
                    { 1366, 768 },
                    { 1440, 900 },
                    { 1600, 900 },
                    { 1600, 1200 },
                    { 1680, 1050 },
                    { 1920, 1080 },
                    { 1920, 1200 },
                    { 2560, 1080 },
                    { 2560, 1440 },
                    { 2560, 1600 },
                    { 3440, 1440 },
                    { 3840, 2160 },
                };
                SDL_Rect usable {};
                auto [desktopWidth, desktopHeight] = desktopSize();
                if (SDL_GetDisplayUsableBounds(display, &usable) != 0) {
                    usable = { 0, 0, desktopWidth, desktopHeight };
                }
                sizes.erase(std::remove_if(sizes.begin(), sizes.end(), [&](const std::pair<int, int>& size) {
                    return size.first > desktopWidth || size.second > desktopHeight;
                }),
                    sizes.end());
                for (const auto& size : common) {
                    if (size.first <= usable.w && size.second <= usable.h) {
                        sizes.push_back(size);
                    }
                }
            }
            sizes.push_back(current);
            std::sort(sizes.begin(), sizes.end());
            sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
            std::string text;
            for (const auto& [width, height] : sizes) {
                if (!text.empty()) {
                    text += " ";
                }
                text += std::to_string(width) + "x" + std::to_string(height);
            }
            return text;
        }

        float displayFov(float fov, int width, int height)
        {
            int index = std::clamp(rune::videoSetting("FieldOfViewIndex", 3), 0, 12);
            float wanted = 60.0f + 5.0f * static_cast<float>(index);
            float adjusted = fov + (wanted - 75.0f) * std::clamp((fov - 25.0f) / 50.0f, 0.0f, 1.0f);
            float aspect = static_cast<float>(width) / static_cast<float>(height) * 0.75f;
            return std::atan(std::tan(adjusted * rune::Pi / 360.0f) * aspect) * 360.0f / rune::Pi;
        }

        void applyRenderOptions()
        {
            rune::RenderOptions render;
            render.anisotropy = static_cast<float>(1 << std::clamp(rune::videoSetting("Anisotropy", 0), 0, 4));
            render.trilinear = rune::videoSetting("UseTrilinear", 0) != 0;
            int multisample = std::clamp(rune::videoSetting("Multisampling", 0), 0, 3);
            render.multisample = multisample > 0 ? 1 << multisample : 0;
            render.fxaa = rune::videoSetting("FXAA", 0) != 0;
            render.smoothLightmaps = rune::videoSetting("SmoothLightmaps", 0) != 0;
            const float detailDistances[] = { 380.0f, 1024.0f, 2048.0f };
            render.detailDistance = detailDistances[std::clamp(rune::videoSetting("DetailDistance", 0), 0, 2)];
            render.fogDistance = static_cast<float>(std::atof(rune::config::system().get(rune::videoSection(), "FogDistPercentage").value_or("1").c_str()));
            render.lodPercentage = static_cast<float>(std::atof(rune::config::system().get(rune::videoSection(), "LodPercentage").value_or("1").c_str()));
            render.playerShadows = rune::videoSetting("PlayerShadows", 0);
            render.actorShadows = rune::videoSetting("ActorShadows", 0);
            render.highDetailTextures = rune::videoSetting("UseS3TC", 0) != 0;
            render.textureRate = rune::videoSetting("LimitTextureAnimation", 1) != 0 ? 60.0f : 0.0f;
            render.ambientOcclusion = static_cast<rune::OcclusionQuality>(std::clamp(rune::videoSetting("AmbientOcclusion", 0), 0, 3));
            render.softParticles = rune::videoSetting("SoftParticles", 0) != 0;
            renderer->setOptions(render);
            if (browser || options.frames >= 0) {
                return;
            }
            int rawMouse = rune::videoSetting("RawMouseInput", 0) != 0 ? 1 : 0;
            if (rawMouse != appliedRawMouse) {
                appliedRawMouse = rawMouse;
                SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_MODE_WARP, rawMouse ? "0" : "1");
                SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, rawMouse ? "0" : "1");
                if (SDL_GetRelativeMouseMode()) {
                    SDL_SetRelativeMouseMode(SDL_FALSE);
                    SDL_SetRelativeMouseMode(SDL_TRUE);
                }
            }
            int vsync = std::clamp(rune::videoSetting("VSync", 1), 0, 2);
            if (vsync != appliedVSync) {
                appliedVSync = vsync;
                if (vsync != 2 || !video.setSwapInterval(-1)) {
                    video.setSwapInterval(std::min(vsync, 1));
                }
            }
        }

        void limitFrameRate()
        {
            const int limits[] = { 0, 30, 60, 75, 120, 144, 165, 240 };
            int limit = limits[std::clamp(rune::videoSetting("FrameRateLimit", 0), 0, 7)];
            if (browser || limit == 0 || options.frames >= 0) {
                return;
            }
            uint64_t frequency = SDL_GetPerformanceFrequency();
            uint64_t deadline = frameDeadline + frequency / static_cast<uint64_t>(limit);
            uint64_t now = SDL_GetPerformanceCounter();
            if (now >= deadline) {
                frameDeadline = now;
                return;
            }
            while (now < deadline) {
                uint64_t remaining = (deadline - now) * 1000 / frequency;
                if (remaining > 1) {
                    SDL_Delay(static_cast<uint32_t>(remaining - 1));
                }
                now = SDL_GetPerformanceCounter();
            }
            frameDeadline = deadline;
        }

        bool start()
        {
            rune::engine::initialize(rune::config::findGameRoot(RUNE_GAME_DATA).string());
            rune::audio::initialize();
            rune::audio::setLightRandom(rune::lightRandomBase);
            if (!openVideo()) {
                return false;
            }
            rune::console::openMapHook = [this](const std::string& url, int32_t travelType) {
                pendingMap = url;
                pendingTravelType = travelType;
            };
            rune::console::quitHook = [this]() {
                running = false;
            };
            rune::console::currentResHook = [this]() {
                int width = 0;
                int height = 0;
                SDL_GetWindowSize(window, &width, &height);
                return std::to_string(width) + "x" + std::to_string(height);
            };
            rune::console::resolutionsHook = [this]() {
                return availableResolutions();
            };
            rune::console::setResHook = [this](int width, int height) {
                if (displayMode == rune::DisplayMode::Borderless) {
                    return;
                }
                if (!applyVideoMode(displayMode, width, height)) {
                    return;
                }
                int actualWidth = width;
                int actualHeight = height;
                SDL_GetWindowSize(window, &actualWidth, &actualHeight);
                saveVideoMode(displayMode, actualWidth, actualHeight);
            };
            rune::setDisplayModeHook = [this](rune::DisplayMode mode) {
                switchDisplayMode(mode);
            };
            rune::console::toggleFullscreenHook = [this]() {
                switchDisplayMode(isWindowed(displayMode) ? lastFullscreenMode : rune::DisplayMode::Windowed);
            };
            rune::console::endFullscreenHook = [this]() {
                if (!isWindowed(displayMode)) {
                    switchDisplayMode(rune::DisplayMode::Windowed);
                }
            };
            rune::console::reconnectHook = [this]() {
                if (!lastUrl.empty()) {
                    pendingMap = lastUrl;
                    pendingTravelType = rune::TRAVEL_Absolute;
                }
            };
            rune::console::paintProgressHook = [this]() {
                paintProgress();
            };
            rune::console::screenshotHook = [this]() {
                std::filesystem::path directory = rune::config::system().path.parent_path() / "Screenshots";
                std::filesystem::create_directories(directory);
                int index = 0;
                std::filesystem::path file;
                do {
                    char name[32];
                    std::snprintf(name, sizeof(name), "Shot%04d.bmp", index++);
                    file = directory / name;
                } while (std::filesystem::exists(file));
                pendingShot = file.string();
            };
            rune::console::playVideoHook = [this](const std::string& name) {
                if (world) {
                    movies.play(*world, name);
                }
            };
            rune::console::stopVideoHook = [this]() {
                if (world) {
                    movies.stop(*world);
                }
            };
            if (options.map.empty()) {
                movies.request(rune::config::system().get("URL", "Video").value_or(""));
            }
            rune::console::applyAudioSettings();
            if (options.frames < 0 && !options.sizeGiven) {
                rune::DisplayMode mode = rune::displayModeSetting();
                auto [width, height] = savedSize(mode);
                applyVideoMode(mode, width, height);
            }
            rune::CanvasHooks& hooks = rune::canvasHooks();
            hooks.drawActor = [this](rune::UObject* actor, bool wireframe, bool clearZ, const rune::ActorFrame& region) {
                if (region.clipped) {
                    renderer->drawActorOverlay(actor, {}, {}, region.fov, wireframe, clearZ, region.x, region.y, region.width, region.height);
                } else {
                    renderer->drawActorOverlay(actor, viewLocation, viewRotation, viewFov, wireframe, clearZ, 0, 0, 0, 0);
                }
            };
            hooks.drawPortal = [this](int x, int y, int width, int height, rune::UObject* camera, const rune::Vector& location, const rune::Rotator& rotation, float fov, bool clearZ) {
                if (world && world->level) {
                    renderer->drawPortal(world->level, world->actors, location, rotation, fov, camera, x, y, width, height, clearZ);
                }
            };
            hooks.clipboardCopy = [](const std::string& text) {
                SDL_SetClipboardText(text.c_str());
            };
            hooks.clipboardPaste = []() {
                char* text = SDL_GetClipboardText();
                std::string result = text ? text : "";
                SDL_free(text);
                return result;
            };
            std::string map = options.map;
            std::filesystem::path mapFile = map;
            if (mapFile.has_parent_path() && std::filesystem::is_regular_file(mapFile)) {
                map = mapFile.stem().string();
                rune::objects::loadPackageFile(rune::Name(map), mapFile, false);
            }
            if (map.empty()) {
                auto local = rune::config::system().get("URL", "LocalMap");
                map = local ? *local : "Entry";
            }
            entryWorld = std::make_unique<rune::World>();
            entryWorld->loginPlayer = false;
            if (entryWorld->loadMap("Entry")) {
                rune::World::entryLevel = entryWorld.get();
            } else {
                entryWorld.reset();
            }
            rune::World::current = nullptr;
            return openMap(map);
        }

        bool openMap(const std::string& requested, bool carryItems = false, bool serverTravel = false)
        {
            std::string url = rune::stripProtocol(requested);
            if (isServerAddress(url)) {
                return connect(url);
            }
            std::vector<rune::TravelActor> travel;
            std::vector<std::pair<std::string, std::string>> travelInfo;
            if (carryItems && world) {
                travel = world->collectTravel();
                rune::UObject* player = world->player();
                if (player) {
                    rune::UObject* replication = rune::pawn::PlayerReplicationInfo(player);
                    std::string key = replication ? rune::playerreplicationinfo::PlayerName(replication) : std::string("Player");
                    travelInfo.emplace_back(key, world->travelString(player));
                }
            }
            std::string urlMovie = rune::urlOption(url, "video");
            if (!urlMovie.empty()) {
                movies.request(urlMovie);
            }
            std::string target = url;
            if (world && !target.empty() && target[0] == '?') {
                target = world->url.substr(0, world->url.find('?')) + target;
            }
            int32_t loadIndex = 0;
            bool loading = rune::savegame::loadRequested(target, loadIndex);
            if (loading && !rune::savegame::prepareLoad(loadIndex)) {
                std::fprintf(stderr, "cannot load saved game %d\n", loadIndex);
                rune::World::releaseTravel(travel);
                return false;
            }
            if (world && world->levelInfo && world->viewport) {
                rune::levelinfo::LevelAction(world->levelInfo) = 1;
                rune::levelinfo::Pauser(world->levelInfo).clear();
                if (rune::UObject* player = world->player()) {
                    rune::playerpawn::bShowMenu(player) = 0;
                }
                paintProgress();
                rune::levelinfo::LevelAction(world->levelInfo) = 0;
            }
            renderer->flushLevel();
            std::vector<std::pair<std::string, std::string>> previousTravelInfo;
            if (world && world->level) {
                previousTravelInfo = world->level->travelInfo;
            }
            rune::UObject* viewport = world ? world->viewport : nullptr;
            if (rune::UObject* console = scriptConsole()) {
                rune::vm::event(console, rune::Name("NotifyLevelChange"));
            }
            if (driver) {
                driver->setWorld(nullptr);
            }
            rune::Name previousPackage;
            if (world && world->level) {
                previousPackage = world->level->outermost()->name;
                rune::objects::unloadPackage(previousPackage);
            }
            bool restart = !loading && (target.find("?restart") != std::string::npos || target.find("?RESTART") != std::string::npos);
            if (loading || restart) {
                rune::World::releaseTravel(travel);
            }
            if (restart && world) {
                travel = std::move(world->arrivalTravel);
                world->arrivalTravel.clear();
            }
            world.reset();
            canvasObject = nullptr;
            if (collectGarbage()) {
                rune::objects::collectPackage(previousPackage);
            }
            world = std::make_unique<rune::World>();
            world->viewport = viewport;
            world->incomingTravel = std::move(travel);
            if (!loading) {
                if (restart) {
                    travelInfo = previousTravelInfo;
                }
                world->arrivalTravelInfo = std::move(travelInfo);
                world->replaceTravelInfo = true;
            }
            world->inputHook = [](rune::UObject* player, float delta) {
                rune::console::readInput(player, delta);
            };
            bool hosting = hasOption(target, "listen") || (serverTravel && driver && driver->server);
            if (driver && (!hosting || !driver->server)) {
                closeNet();
            }
            if (hosting && !driver) {
                transport = listenOn(listenPort(options, target));
                if (transport) {
                    driver = std::make_unique<rune::net::Driver>(*transport, true);
                } else {
                    std::fprintf(stderr, "cannot listen on port %d\n", listenPort(options, target));
                }
            }
            if (hosting && driver) {
                world->netMode = rune::net::NM_ListenServer;
                world->netPort = listenPort(options, target);
                driver->setWorld(world.get());
            }
            if (!world->loadMap(target)) {
                return false;
            }
            if (hosting && driver) {
                world->spawnServerActors(rune::config::system().getAll("Engine.GameEngine", "ServerActors"));
            }
            if (loading) {
                world->url = world->level->url;
            } else if (!isLocalMap(target)) {
                lastUrl = target;
            }
            rune::console::resetInput(world->player());
            precacheOnFlip = video.device() == rune::RendererKind::Hardware && rune::config::system().get(hardwareDevice, "UsePrecache").value_or("False") == "True";
            return true;
        }

        void paintProgress()
        {
            int width = 0;
            int height = 0;
            video.drawableSize(width, height);
            render(width, height);
            renderer->applyBrightness(static_cast<float>(std::atof(rune::config::system().get(rune::videoSection(), "Brightness").value_or("0.5").c_str())));
            video.present();
        }

        rune::UObject* canvas(int width, int height)
        {
            if (!canvasObject) {
                canvasObject = rune::objects::newObject(rune::engineClasses().canvas, rune::objects::packageObject(rune::Name("Transient")), rune::Name("Canvas0"), 0);
                rune::canvas::Viewport(canvasObject) = world->viewport;
            }
            rune::vm::event(canvasObject, rune::Name("Reset"));
            rune::canvas::SizeX(canvasObject) = width;
            rune::canvas::SizeY(canvasObject) = height;
            rune::canvas::ClipX(canvasObject) = static_cast<float>(width);
            rune::canvas::ClipY(canvasObject) = static_cast<float>(height);
            return canvasObject;
        }

        void drawScreenFlash(rune::UObject* player, int width, int height)
        {
            rune::LinearColor color;
            if (rune::screenFlash(player, color)) {
                renderer->canvas().drawRect(0, 0, static_cast<float>(width), static_cast<float>(height), color, rune::BlendStyle::Highlighted);
            }
        }

        rune::UObject* scriptConsole()
        {
            if (!world || !world->viewport || !world->player()) {
                return nullptr;
            }
            return rune::player::Console(world->viewport);
        }

        bool consoleKeyEvent(uint8_t key, uint8_t action, float delta)
        {
            rune::UObject* console = scriptConsole();
            if (!console) {
                return false;
            }
            rune::vm::Call call(console, rune::Name("KeyEvent"));
            if (!call.valid()) {
                return false;
            }
            call.byte(key).byte(action).f(delta).run();
            return call.returnValue() && *reinterpret_cast<uint32_t*>(call.returnValue());
        }

        void charEvent(char c)
        {
            rune::UObject* console = scriptConsole();
            if (console) {
                rune::vm::Call call(console, rune::Name("KeyType"));
                if (call.valid()) {
                    call.byte(static_cast<uint8_t>(c)).run();
                    if (call.returnValue() && *reinterpret_cast<uint32_t*>(call.returnValue())) {
                        return;
                    }
                }
            }
        }

        void handleKey(uint8_t key, bool pressed)
        {
            if (key == rune::IK_None) {
                return;
            }
            uint8_t action = pressed ? rune::IST_Press : rune::IST_Release;
            if (consoleKeyEvent(key, action, 0)) {
                return;
            }
            rune::console::key(key, action, 0);
        }

        void mouseAxis(uint8_t key, float delta)
        {
            if (!consoleKeyEvent(key, rune::IST_Axis, delta)) {
                rune::console::key(key, rune::IST_Axis, delta);
            }
        }

        void processEvents()
        {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                case SDL_QUIT:
                    running = false;
                    break;
                case SDL_KEYDOWN:
                    if (!event.key.repeat) {
                        handleKey(translateKey(event.key.keysym.sym), true);
                    } else {
                        consoleKeyEvent(translateKey(event.key.keysym.sym), rune::IST_Hold, 0);
                    }
                    break;
                case SDL_KEYUP:
                    handleKey(translateKey(event.key.keysym.sym), false);
                    break;
                case SDL_TEXTINPUT:
                    for (const char* c = event.text.text; *c; c++) {
                        charEvent(*c);
                    }
                    break;
                case SDL_MOUSEMOTION:
                    mouseAxis(rune::IK_MouseX, static_cast<float>(event.motion.xrel));
                    mouseAxis(rune::IK_MouseY, static_cast<float>(-event.motion.yrel));
                    break;
                case SDL_MOUSEBUTTONDOWN:
                case SDL_MOUSEBUTTONUP:
                    handleKey(translateButton(event.button.button), event.type == SDL_MOUSEBUTTONDOWN);
                    break;
                case SDL_MOUSEWHEEL: {
                    uint8_t key = event.wheel.y > 0 ? rune::IK_MouseWheelUp : rune::IK_MouseWheelDown;
                    if (event.wheel.y != 0) {
                        mouseAxis(rune::IK_MouseW, static_cast<float>(event.wheel.y * 120));
                        handleKey(key, true);
                        handleKey(key, false);
                    }
                    break;
                }
                default:
                    break;
                }
            }
        }

        void handleTravel()
        {
            if (!pendingMap.empty()) {
                std::string url = isServerAddress(pendingMap) ? pendingMap : rune::travelUrl(world ? world->url : std::string(), pendingMap, pendingTravelType);
                pendingMap.clear();
                openMap(url);
                return;
            }
            if (world && world->travelPending) {
                std::string url = rune::travelUrl(world->url, world->travelUrl, world->travelType);
                bool items = world->travelItems;
                world->travelPending = false;
                bool following = driver && !driver->server && world->travelType == rune::TRAVEL_Relative && !isServerAddress(world->travelUrl);
                if (following) {
                    return;
                }
                openMap(url, items, true);
            }
        }

        void pollNetwork(float delta)
        {
            if (!driver) {
                return;
            }
            driver->tick(delta);
            if (driver->closed) {
                std::string reason = driver->failure;
                std::fprintf(stderr, "disconnected: %s\n", reason.c_str());
                bool inGame = world && world->netMode == rune::net::NM_Client;
                closeNet();
                if (inGame || !world) {
                    openMap(rune::config::system().get("URL", "LocalMap").value_or("Entry"));
                }
                if (rune::UObject* console = scriptConsole()) {
                    rune::vm::Call failure(console, rune::Name("ConnectFailure"));
                    if (failure.valid()) {
                        failure.s(reason).s(serverUrl).run();
                    }
                }
                return;
            }
            if (!driver->welcomeUrl.empty()) {
                std::string url = driver->welcomeUrl;
                driver->welcomeUrl.clear();
                startClientWorld(url);
            }
        }

        void closeNet()
        {
            driver.reset();
            transport.reset();
        }

        bool connect(const std::string& url)
        {
            closeNet();
            transport = connectTo(url.substr(0, url.find_first_of("?/")));
            if (!transport) {
                std::fprintf(stderr, "cannot connect to %s\n", url.c_str());
                return false;
            }
            driver = std::make_unique<rune::net::Driver>(*transport, false);
            joinOptions = joinOptionsFor(url);
            serverUrl = url;
            lastUrl = url;
            return true;
        }

        bool startClientWorld(const std::string& map)
        {
            if (!replaceWorld()) {
                return false;
            }
            world->netMode = rune::net::NM_Client;
            driver->setWorld(world.get());
            if (!world->loadMap(map)) {
                closeNet();
                return false;
            }
            rune::console::resetInput(world->player());
            driver->join(joinOptions);
            return true;
        }

        bool replaceWorld()
        {
            renderer->flushLevel();
            rune::UObject* viewport = world ? world->viewport : nullptr;
            if (rune::UObject* console = scriptConsole()) {
                rune::vm::event(console, rune::Name("NotifyLevelChange"));
            }
            if (driver) {
                driver->setWorld(nullptr);
            }
            rune::Name previousPackage;
            if (world && world->level) {
                previousPackage = world->level->outermost()->name;
                rune::objects::unloadPackage(previousPackage);
            }
            world.reset();
            canvasObject = nullptr;
            if (collectGarbage()) {
                rune::objects::collectPackage(previousPackage);
            }
            world = std::make_unique<rune::World>();
            world->viewport = viewport;
            world->inputHook = [](rune::UObject* player, float delta) {
                rune::console::readInput(player, delta);
            };
            return true;
        }

        void render(int width, int height)
        {
            uint8_t levelAction = 0;
            bool precaching = precacheOnFlip && world && world->levelInfo;
            if (precaching) {
                levelAction = rune::levelinfo::LevelAction(world->levelInfo);
                rune::levelinfo::LevelAction(world->levelInfo) = 4;
            }
            drawFrame(width, height);
            if (precaching) {
                rune::levelinfo::LevelAction(world->levelInfo) = levelAction;
                precacheOnFlip = false;
            }
        }

        void drawFrame(int width, int height)
        {
            if (world) {
                renderer->setTime(world->timeSeconds);
            }
            renderer->setViewportTime(viewportTime);
            renderer->beginFrame(width, height);
            if (movies.playing()) {
                movies.draw(renderer->canvas(), width, height);
                renderer->endFrame();
                return;
            }
            viewLocation = {};
            viewRotation = {};
            viewFov = 90;
            if (world && world->calcView(viewLocation, viewRotation, viewFov)) {
                viewFov = displayFov(viewFov, width, height);
                rune::UObject* player = world->player();
                rune::UObject* viewActor = nullptr;
                if (player && !rune::pawn::bBehindView(player)) {
                    viewActor = rune::playerpawn::ViewTarget(player) ? rune::playerpawn::ViewTarget(player) : player;
                }
                bool drawWorld = !player || rune::playerpawn::RendMap(player) != 0;
                rune::UObject* canvasActor = canvas(width, height);
                rune::CanvasHooks& hooks = rune::canvasHooks();
                hooks.hasView = true;
                hooks.viewLocation = viewLocation;
                hooks.viewRotation = viewRotation;
                hooks.viewFov = viewFov;
                if (player && !player->destroyed) {
                    rune::vm::Call(player, rune::Name("PreRender")).obj(canvasActor).run();
                }
                if (drawWorld) {
                    renderer->drawScene(world->level, world->actors, viewLocation, viewRotation, viewFov, viewActor);
                }
                if (player && !player->destroyed) {
                    if (viewActor && drawWorld) {
                        rune::vm::Call(viewActor, rune::Name("RenderOverlays")).obj(canvasActor).run();
                    }
                    if (drawWorld) {
                        drawScreenFlash(player, width, height);
                    }
                    rune::postRenderHud(player, canvasActor, rune::videoSetting("LargeText", 0) != 0 ? 2.0f : 1.0f);
                    rune::UObject* console = scriptConsole();
                    if (console) {
                        float scale = static_cast<float>(rune::uiScale(height));
                        rune::ScaledCanvas scaled(renderer->canvas(), scale);
                        hooks.target = &scaled;
                        rune::canvas::ClipX(canvasActor) = static_cast<float>(width) / scale;
                        rune::canvas::ClipY(canvasActor) = static_cast<float>(height) / scale;
                        rune::console::FrameX(console) = static_cast<float>(width) / scale;
                        rune::console::FrameY(console) = static_cast<float>(height) / scale;
                        rune::vm::Call(console, rune::Name("PostRender")).obj(canvasActor).run();
                        hooks.target = &renderer->canvas();
                    }
                }
                hooks.hasView = false;
            }
            renderer->endFrame();
        }

        void scriptedAction(const std::string& action)
        {
            size_t space = action.find(' ');
            std::string verb = action.substr(0, space);
            std::string rest = space == std::string::npos ? std::string() : action.substr(space + 1);
            if (verb == "press" || verb == "release") {
                handleKey(rune::console::keyFromName(rest), verb == "press");
            } else if (verb == "type") {
                for (char c : rest) {
                    charEvent(c);
                }
            } else if (verb == "mouse") {
                float dx = 0;
                float dy = 0;
                std::sscanf(rest.c_str(), "%f %f", &dx, &dy);
                mouseAxis(rune::IK_MouseX, dx);
                mouseAxis(rune::IK_MouseY, -dy);
            } else if (verb == "exec") {
                std::string output = rune::console::execute(world ? world->player() : nullptr, rest);
                if (!output.empty()) {
                    std::printf("%s\n", output.c_str());
                }
            } else if (verb == "shot") {
                pendingShot = rest;
            } else if (verb == "state") {
                rune::UObject* player = world ? world->player() : nullptr;
                if (player) {
                    rune::Vector location = rune::actor::Location(player);
                    std::printf("player at %.1f %.1f %.1f yaw %d state %s health %d\n", static_cast<double>(location.x), static_cast<double>(location.y), static_cast<double>(location.z), rune::actor::Rotation(player).yaw & 65535, rune::vm::stateName(player).c_str(), rune::pawn::Health(player));
                }
            } else if (world) {
                worldAction(*world, verb, rest);
            }
            std::fflush(stdout);
        }

        void begin()
        {
            for (const std::string& command : options.commands) {
                rune::console::execute(world ? world->player() : nullptr, command);
            }
            last = SDL_GetPerformanceCounter();
        }

        int run()
        {
            begin();
            while (running) {
                step();
            }
            return 0;
        }

        void step()
        {
            processEvents();
            applyRenderDevice();
            uint64_t frequency = SDL_GetPerformanceFrequency();
            uint64_t now = SDL_GetPerformanceCounter();
            while (options.frames < 0 && now - last < frequency / 1000) {
                SDL_Delay(0);
                now = SDL_GetPerformanceCounter();
            }
            float delta = static_cast<float>(now - last) / static_cast<float>(frequency);
            last = now;
            if (options.frames >= 0) {
                delta = 1.0f / 30.0f;
            }
            viewportTime += static_cast<double>(delta);
            applyRenderOptions();
            if (world) {
                world->tick(delta);
            }
            if (entryWorld && world && world.get() != entryWorld.get()) {
                entryWorld->tick(delta);
            }
            pollNetwork(delta);
            if (world) {
                movies.tick(*world, delta);
            }
            rune::UObject* console = scriptConsole();
            if (console) {
                rune::vm::Call(console, rune::Name("Tick")).f(delta).run();
                int height = 0;
                int width = 0;
                video.drawableSize(width, height);
                rune::console::ConsoleLines(console) = static_cast<int32_t>(std::min(rune::console::ConsolePos(console) * static_cast<float>(height), static_cast<float>(height)));
            }
            handleTravel();
            int width = 0;
            int height = 0;
            video.drawableSize(width, height);
            render(width, height);
            renderer->applyBrightness(static_cast<float>(std::atof(rune::config::system().get(rune::videoSection(), "Brightness").value_or("0.5").c_str())));
            rune::audio::update(viewLocation, viewRotation, delta);
            if (!pendingShot.empty()) {
                std::vector<uint8_t> pixels;
                int shotWidth = 0;
                int shotHeight = 0;
                renderer->readPixels(pixels, shotWidth, shotHeight);
                saveBmp(pendingShot, pixels, shotWidth, shotHeight);
                pendingShot.clear();
            }
            frame++;
            for (const auto& [actionFrame, action] : options.actions) {
                if (actionFrame == frame) {
                    scriptedAction(action);
                }
            }
            if (options.control) {
                for (const std::string& line : controlLines()) {
                    scriptedAction(line);
                    std::printf("done\n");
                    std::fflush(stdout);
                }
            }
            if (options.frames >= 0 && frame >= options.frames) {
                if (!options.screenshot.empty()) {
                    std::vector<uint8_t> pixels;
                    int shotWidth = 0;
                    int shotHeight = 0;
                    renderer->readPixels(pixels, shotWidth, shotHeight);
                    saveBmp(options.screenshot, pixels, shotWidth, shotHeight);
                }
                running = false;
            }
            video.present();
            limitFrameRate();
        }

        bool isRunning() const
        {
            return running;
        }

        void pressEscape()
        {
            rune::UObject* console = scriptConsole();
            if (!movies.playing() && console && rune::vm::stateName(console) == rune::Name("UWindow")) {
                return;
            }
            handleKey(rune::IK_Escape, true);
            handleKey(rune::IK_Escape, false);
        }

    private:
        rune::RendererKind requestedDevice() const
        {
            if (options.renderer == "soft" || options.renderer == "software") {
                return rune::RendererKind::Software;
            }
            if (options.renderer == "gl" || options.renderer == "opengl") {
                return rune::RendererKind::Hardware;
            }
            return rune::rendererKindOf(rune::config::system().get("Engine.Engine", "GameRenderDevice").value_or(""));
        }

        bool openVideo()
        {
            std::string configured = rune::config::system().get("Engine.Engine", "GameRenderDevice").value_or("");
            if (rune::rendererKindOf(configured) == rune::RendererKind::Hardware && !configured.empty()) {
                hardwareDevice = configured;
            }
            if (!video.open(requestedDevice(), options.width, options.height)) {
                return false;
            }
            attachVideo();
            rune::vm::setCriticalHandler([this](const std::string& message) {
                std::fprintf(stderr, "Critical Error: %s\n", message.c_str());
                std::fflush(stderr);
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Critical Error", message.c_str(), window);
                std::_Exit(1);
            });
            rune::console::changeVideoHook = [this]() {
                pendingDevice = video.device() == rune::RendererKind::Software ? rune::RendererKind::Hardware : rune::RendererKind::Software;
            };
            return true;
        }

        void attachVideo()
        {
            window = video.window();
            rune::icon::applyToWindow(window, rune::config::findGameRoot(RUNE_GAME_DATA) / "Help" / "Rune.ico");
            renderer = &video.renderer();
            rune::canvasHooks().target = &renderer->canvas();
            appliedVSync = -1;
            if (options.frames >= 0) {
                video.setSwapInterval(0);
            }
            SDL_ShowCursor(SDL_DISABLE);
            SDL_SetRelativeMouseMode(SDL_TRUE);
        }

        void applyRenderDevice()
        {
            if (!pendingDevice) {
                return;
            }
            rune::RendererKind device = *pendingDevice;
            pendingDevice.reset();
            if (device == video.device()) {
                return;
            }
            rune::DisplayMode mode = displayMode;
            int width = 0;
            int height = 0;
            SDL_GetWindowSize(window, &width, &height);
            if (!video.reopen(device)) {
                std::fprintf(stderr, "cannot switch to %s\n", rune::rendererClass(device));
            }
            attachVideo();
            applyVideoMode(mode, width, height);
            if (video.device() == device) {
                rune::config::system().set("Engine.Engine", "GameRenderDevice", device == rune::RendererKind::Software ? std::string(rune::rendererClass(device)) : hardwareDevice);
                rune::config::system().save();
            }
        }

        SDL_Window* window = nullptr;
        Options options;
        rune::Video video;
        rune::Renderer* renderer = nullptr;
        std::optional<rune::RendererKind> pendingDevice;
        std::string hardwareDevice = rune::rendererClass(rune::RendererKind::Hardware);
        bool precacheOnFlip = false;
        std::unique_ptr<rune::World> entryWorld;
        std::unique_ptr<rune::World> world;
        std::unique_ptr<rune::net::Transport> transport;
        std::unique_ptr<rune::net::Driver> driver;
        std::string joinOptions;
        std::string serverUrl;
        std::string lastUrl;
        rune::UObject* canvasObject = nullptr;
        rune::MoviePlayer movies;
        std::string pendingMap;
        int32_t pendingTravelType = rune::TRAVEL_Partial;
        std::string pendingShot;
        rune::Vector viewLocation;
        rune::Rotator viewRotation;
        float viewFov = 90;
        double viewportTime = 0;
        bool running = true;
        uint64_t last = 0;
        int frame = 0;
        int appliedVSync = -1;
        int appliedRawMouse = -1;
        rune::DisplayMode displayMode = rune::DisplayMode::Windowed;
        rune::DisplayMode lastFullscreenMode = rune::DisplayMode::Borderless;
        uint64_t frameDeadline = 0;
    };
}

namespace {
    constexpr float MaxFrameSeconds = 0.25f;
    constexpr int MaxSteps = 4;

    volatile std::sig_atomic_t stopRequested = 0;

    void requestStop(int)
    {
        stopRequested = 1;
    }

    int runHeadless(const Options& options)
    {
        SDL_Init(SDL_INIT_TIMER);
        rune::engine::initialize(rune::config::findGameRoot(RUNE_GAME_DATA).string());
        bool server = options.dedicated;
        std::string startMap = options.map.empty() ? std::string("DM-Hel?game=RuneI.RuneMultiPlayer") : options.map;
        int port = listenPort(options, startMap);
        std::unique_ptr<rune::net::Transport> transport = server ? listenOn(port) : connectTo(options.map.substr(0, options.map.find_first_of("?/")));
        if (!transport) {
            std::fprintf(stderr, server ? "cannot listen on port %d\n" : "cannot connect\n", port);
            return 1;
        }
        std::signal(SIGINT, requestStop);
        std::signal(SIGTERM, requestStop);
        rune::net::Driver driver(*transport, server);
        std::unique_ptr<rune::World> world;
        std::string pendingMap;
        if (server) {
            pendingMap = startMap;
        }
        int32_t pendingTravelType = rune::TRAVEL_Absolute;
        bool running = true;
        rune::console::openMapHook = [&](const std::string& url, int32_t travelType) {
            if (server) {
                pendingMap = url;
                pendingTravelType = travelType;
            }
        };
        rune::console::quitHook = [&]() {
            running = false;
        };
        uint64_t last = SDL_GetPerformanceCounter();
        float step = 1.0f / driver.tickRate;
        float accumulated = 0;
        while (running && !stopRequested) {
            if (world && world->travelPending) {
                world->travelPending = false;
                if (server) {
                    pendingMap = world->travelUrl;
                    pendingTravelType = world->travelType;
                }
            }
            if (!server && !driver.welcomeUrl.empty()) {
                pendingMap = driver.welcomeUrl;
                pendingTravelType = rune::TRAVEL_Absolute;
                driver.welcomeUrl.clear();
            }
            if (!pendingMap.empty()) {
                std::string url = rune::travelUrl(world ? world->url : std::string(), pendingMap, pendingTravelType);
                pendingMap.clear();
                driver.setWorld(nullptr);
                rune::Name previousPackage;
                if (world && world->level) {
                    previousPackage = world->level->outermost()->name;
                    rune::objects::unloadPackage(previousPackage);
                }
                world.reset();
                if (collectGarbage()) {
                    rune::objects::collectPackage(previousPackage);
                }
                world = std::make_unique<rune::World>();
                world->netMode = server ? rune::NM_DedicatedServer : rune::NM_Client;
                world->netPort = server ? port : 0;
                world->inputHook = [](rune::UObject* player, float delta) {
                    rune::console::readInput(player, delta);
                };
                driver.setWorld(world.get());
                if (!world->loadMap(url)) {
                    std::fprintf(stderr, "cannot load %s\n", url.c_str());
                    return 1;
                }
                if (server) {
                    world->spawnServerActors(rune::config::system().getAll("Engine.GameEngine", "ServerActors"));
                    std::printf("server running %s on port %d\n", world->url.c_str(), port);
                    std::fflush(stdout);
                } else {
                    driver.join(joinOptionsFor(options.map));
                }
                for (const std::string& command : options.commands) {
                    rune::console::execute(nullptr, command);
                }
            }
            uint64_t now = SDL_GetPerformanceCounter();
            float delta = std::min(static_cast<float>(now - last) / static_cast<float>(SDL_GetPerformanceFrequency()), MaxFrameSeconds);
            last = now;
            if (server) {
                accumulated += delta;
                int steps = 0;
                while (accumulated >= step && steps < MaxSteps) {
                    if (world) {
                        world->tick(step);
                    }
                    driver.tick(step);
                    accumulated -= step;
                    steps++;
                }
                accumulated = std::min(accumulated, step);
            } else {
                if (world) {
                    world->tick(delta);
                }
                driver.tick(delta);
            }
            if (driver.closed) {
                std::printf("disconnected: %s\n", driver.failure.c_str());
                return 1;
            }
            if (options.control && world) {
                for (const std::string& line : controlLines()) {
                    size_t space = line.find(' ');
                    std::string verb = line.substr(0, space);
                    std::string rest = space == std::string::npos ? std::string() : line.substr(space + 1);
                    if (verb == "exec") {
                        rune::console::execute(world->player(), rest);
                    } else if (verb == "press" || verb == "release") {
                        rune::console::key(rune::console::keyFromName(rest), verb == "press" ? rune::IST_Press : rune::IST_Release, 0);
                    } else {
                        worldAction(*world, verb, rest);
                    }
                    std::printf("done\n");
                    std::fflush(stdout);
                }
            }
            if (server) {
                SDL_Delay(static_cast<uint32_t>(std::max((step - accumulated) * 1000.0f, 1.0f)));
            } else {
                SDL_Delay(20);
            }
        }
        driver.setWorld(nullptr);
        return 0;
    }

    int startupFailure(const std::string& message, SDL_Window* window)
    {
        std::fprintf(stderr, "%s\n", message.c_str());
#ifdef __EMSCRIPTEN__
        (void)window;
        showPageError(message.c_str());
#else
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Rune", message.c_str(), window);
#endif
        return 1;
    }
}

int main(int argc, char** argv)
{
    Options options = parseOptions(argc, argv);
    if (options.dedicated || options.headless) {
        return runHeadless(options);
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        return startupFailure(std::string("Could not initialize the video system: ") + SDL_GetError(), nullptr);
    }
    SDL_StartTextInput();
    rune::vm::setCriticalHandler([](const std::string& message) {
        std::fprintf(stderr, "Critical Error: %s\n", message.c_str());
        std::fflush(stderr);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Critical Error", message.c_str(), nullptr);
        std::_Exit(1);
    });
#ifdef __EMSCRIPTEN__
    try {
        Game* game = new Game(options);
        if (!game->start()) {
            return startupFailure("The starting map could not be loaded.", nullptr);
        }
        game->begin();
        emscripten_set_pointerlockchange_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, game, true, [](int, const EmscriptenPointerlockChangeEvent* event, void* data) -> EM_BOOL {
            if (!event->isActive) {
                static_cast<Game*>(data)->pressEscape();
            }
            return false;
        });
        emscripten_set_click_callback("#fullscreen", nullptr, true, [](int, const EmscriptenMouseEvent*, void*) -> EM_BOOL {
            rune::console::toggleFullscreenHook();
            return true;
        });
        emscripten_set_main_loop_arg(
            [](void* argument) {
                Game* running = static_cast<Game*>(argument);
                try {
                    running->step();
                } catch (const std::exception& error) {
                    startupFailure(error.what(), nullptr);
                    emscripten_cancel_main_loop();
                    return;
                }
                if (!running->isRunning()) {
                    emscripten_cancel_main_loop();
                }
            },
            game, 0, true);
    } catch (const std::exception& error) {
        return startupFailure(error.what(), nullptr);
    }
    return 0;
#else
    int result = 0;
    try {
        Game game(options);
        if (!game.start()) {
            result = startupFailure("The starting map could not be loaded.", nullptr);
        } else {
            result = game.run();
        }
    } catch (const std::exception& error) {
        result = startupFailure(error.what(), nullptr);
    }
    rune::audio::shutdown();
    SDL_Quit();
    return result;
#endif
}
