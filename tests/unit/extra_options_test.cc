#include "core/objects.h"
#include "core/config.h"
#include "core/vm.h"
#include "engine/actor.h"
#include "engine/canvas.h"
#include "engine/canvas_hooks.h"
#include "engine/console.h"
#include "engine/props_engine.h"
#include "engine/package.h"
#include "engine/resources.h"
#include "engine/video_options.h"
#include "engine/world.h"
#include "video_fixture.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <random>
#include <memory>
#include <set>
#include <tuple>
#include <string>
#include <vector>

namespace {
    struct Tile {
        float x = 0;
        float y = 0;
        float w = 0;
        float h = 0;
        float u = 0;
        float v = 0;
        float ul = 0;
        float vl = 0;
        rune::UTexture* texture = nullptr;
    };

    class RecordingCanvas : public rune::Canvas2D {
    public:
        float width() const override
        {
            return 640;
        }

        float height() const override
        {
            return 480;
        }

        void setClip(float, float, float, float) override
        {
        }

        void clearClip() override
        {
        }

        void drawTile(rune::UTexture* texture, float x, float y, float w, float h, float u, float v, float ul, float vl, rune::LinearColor, rune::BlendStyle, bool) override
        {
            tiles.push_back({ x, y, w, h, u, v, ul, vl, texture });
        }

        void drawRect(float, float, float, float, rune::LinearColor, rune::BlendStyle) override
        {
        }

        void drawLine(float, float, float, float, rune::LinearColor) override
        {
        }

        void drawImage(const uint8_t*, int, int, float, float, float, float) override
        {
        }

        std::vector<Tile> tiles;
    };

    float& floatProperty(rune::UObject* object, const char* name)
    {
        uint8_t* address = object->propertyAddress(rune::Name(name));
        REQUIRE(address != nullptr);
        return *reinterpret_cast<float*>(address);
    }

    rune::UObject* objectProperty(rune::UObject* object, const char* name, int index = 0)
    {
        uint8_t* address = object->propertyAddress(rune::Name(name), index);
        REQUIRE(address != nullptr);
        return *reinterpret_cast<rune::UObject**>(address);
    }
}

TEST_CASE("large text draws every glyph at twice its size and measures twice as wide", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::UFont* font = rune::cast<rune::UFont>(rune::objects::loadObject("Engine.SmallFont", nullptr));
    REQUIRE(font != nullptr);
    rune::objects::ensureLoaded(font);
    const rune::FontCharacter* a = font->glyph(static_cast<uint8_t>('A'), nullptr);
    const rune::FontCharacter* b = font->glyph(static_cast<uint8_t>('B'), nullptr);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    float aw = static_cast<float>(a->width);
    float ah = static_cast<float>(a->height);
    float bw = static_cast<float>(b->width);
    REQUIRE(aw == 6);
    REQUIRE(ah == 8);
    REQUIRE(bw == 6);

    CHECK(rune::textWidth(font, "AB", 1) == 14);
    CHECK(rune::textHeight(font) == 8);

    rune::setTextScale(2);
    CHECK(rune::textWidth(font, "AB", 1) == 28);
    CHECK(rune::textHeight(font) == 16);
    RecordingCanvas canvas;
    rune::drawText(canvas, font, "AB", 10, 20, {}, rune::BlendStyle::Normal, 1);
    rune::setTextScale(1);

    REQUIRE(canvas.tiles.size() == 2);
    CHECK(canvas.tiles[0].x == 10);
    CHECK(canvas.tiles[0].y == 20);
    CHECK(canvas.tiles[0].w == 12);
    CHECK(canvas.tiles[0].h == 16);
    CHECK(canvas.tiles[0].u == static_cast<float>(a->u));
    CHECK(canvas.tiles[0].v == static_cast<float>(a->v));
    CHECK(canvas.tiles[0].ul == 6);
    CHECK(canvas.tiles[0].vl == 8);
    CHECK(canvas.tiles[1].x == 24);
    CHECK(canvas.tiles[1].w == 12);
}

TEST_CASE("script New creates the replacement registered for a class", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::UClass* window = rune::objects::findClass("UWindow.UWindowWindow");
    rune::UClass* client = rune::objects::findClass("UWindow.UWindowClientWindow");
    REQUIRE(window != nullptr);
    REQUIRE(client != nullptr);
    REQUIRE(client->isChildOf(window));
    rune::UObject* parent = rune::objects::newObject(window, rune::objects::packageObject(rune::Name("Transient")), rune::Name(), 0);
    REQUIRE(parent != nullptr);

    auto create = [&]() {
        rune::vm::Call call(parent, rune::Name("CreateWindow"));
        REQUIRE(call.valid());
        call.obj(window).f(0).f(0).f(100).f(50).run();
        return *reinterpret_cast<rune::UObject**>(call.returnValue());
    };

    rune::UObject* plain = create();
    REQUIRE(plain != nullptr);
    CHECK(plain->cls == window);

    rune::objects::replaceClass(window, client);
    rune::UObject* replaced = create();
    rune::objects::replaceClass(window, window);
    REQUIRE(replaced != nullptr);
    CHECK(replaced->cls == client);
    CHECK(floatProperty(replaced, "WinWidth") == 100);
}

TEST_CASE("the HUD draws its message text at the large text scale and leaves the scale at one afterwards", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
    auto world = std::make_unique<rune::World>();
    REQUIRE(world->loadMap("RagnarVillage2"));
    rune::UObject* player = world->player();
    REQUIRE(player != nullptr);
    rune::playerpawn::RendMap(player) = 5;
    rune::UClass* hudClass = rune::objects::findClass("RuneI.RuneHUD");
    REQUIRE(hudClass != nullptr);
    rune::UObject* hud = world->spawn(hudClass, player, rune::Name(), rune::actor::Location(player), {}, nullptr, true);
    REQUIRE(hud != nullptr);
    rune::playerpawn::myHUD(player) = hud;
    rune::vm::Call message(hud, rune::Name("Message"));
    REQUIRE(message.valid());
    message.obj(nullptr).s("Hello there").n(rune::Name("Event")).run();
    world->tick(0.1f);

    rune::UObject* canvas = rune::objects::newObject(rune::engineClasses().canvas, rune::objects::packageObject(rune::Name("Transient")), rune::Name(), 0);
    REQUIRE(canvas != nullptr);
    auto draw = [&](float scale) {
        RecordingCanvas target;
        rune::vm::event(canvas, rune::Name("Reset"));
        rune::canvas::SizeX(canvas) = 640;
        rune::canvas::SizeY(canvas) = 480;
        rune::canvas::ClipX(canvas) = 640;
        rune::canvas::ClipY(canvas) = 480;
        rune::canvasHooks().target = &target;
        rune::postRenderHud(player, canvas, scale);
        rune::canvasHooks().target = nullptr;
        return target.tiles;
    };

    std::vector<Tile> unscaled = draw(1);
    std::set<rune::UTexture*> fontPages;
    for (rune::UObject* object : rune::objects::all()) {
        if (rune::UFont* loaded = rune::cast<rune::UFont>(object)) {
            for (const rune::FontPage& page : loaded->pages) {
                fontPages.insert(page.texture);
            }
        }
    }
    std::map<std::tuple<rune::UTexture*, float, float, float, float>, Tile> glyphs;
    for (const Tile& tile : unscaled) {
        if (fontPages.count(tile.texture)) {
            REQUIRE(tile.w == tile.ul);
            glyphs[{ tile.texture, tile.u, tile.v, tile.ul, tile.vl }] = tile;
        }
    }
    REQUIRE(glyphs.size() >= 5);
    int doubled = 0;
    for (const Tile& tile : draw(2)) {
        auto it = glyphs.find({ tile.texture, tile.u, tile.v, tile.ul, tile.vl });
        if (it != glyphs.end()) {
            CHECK(tile.w == 2 * tile.ul);
            CHECK(tile.h == 2 * tile.vl);
            doubled++;
        }
    }
    CHECK(doubled >= 5);

    rune::UFont* font = rune::cast<rune::UFont>(rune::objects::loadObject("Engine.SmallFont", nullptr));
    REQUIRE(font != nullptr);
    rune::objects::ensureLoaded(font);
    CHECK(rune::textHeight(font) == static_cast<float>(font->glyph(static_cast<uint8_t>('A'), nullptr)->height));
    world.reset();
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
}

TEST_CASE("the HUD keeps subtitles above the bloodlust bar only where they would overlap it", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
    auto world = std::make_unique<rune::World>();
    REQUIRE(world->loadMap("RagnarVillage2"));
    rune::UObject* player = world->player();
    REQUIRE(player != nullptr);
    rune::playerpawn::RendMap(player) = 5;
    rune::UClass* hudClass = rune::objects::findClass("RuneI.RuneHUD");
    REQUIRE(hudClass != nullptr);
    rune::UObject* canvas = rune::objects::newObject(rune::engineClasses().canvas, rune::objects::packageObject(rune::Name("Transient")), rune::Name(), 0);
    REQUIRE(canvas != nullptr);

    struct Layout {
        float textBottom = 0;
        float textTop = 1e9f;
        float barTop = 1e9f;
        float clipAfter = 0;
    };

    auto layout = [&](float width, float height) {
        rune::UObject* hud = world->spawn(hudClass, player, rune::Name(), rune::actor::Location(player), {}, nullptr, true);
        REQUIRE(hud != nullptr);
        rune::playerpawn::myHUD(player) = hud;
        rune::vm::Call message(hud, rune::Name("Message"));
        REQUIRE(message.valid());
        message.obj(nullptr).s("Ragnar...It's fair time the village added your sword to our ranks, friend.").n(rune::Name("Subtitle")).run();
        std::vector<Tile> tiles;
        Layout result;
        for (int frame = 0; frame < 20; frame++) {
            RecordingCanvas target;
            rune::vm::event(canvas, rune::Name("Reset"));
            rune::canvas::SizeX(canvas) = static_cast<int32_t>(width);
            rune::canvas::SizeY(canvas) = static_cast<int32_t>(height);
            rune::canvas::ClipX(canvas) = width;
            rune::canvas::ClipY(canvas) = height;
            rune::canvasHooks().target = &target;
            rune::postRenderHud(player, canvas, 1);
            rune::canvasHooks().target = nullptr;
            result.clipAfter = rune::canvas::ClipY(canvas);
            tiles = target.tiles;
            world->tick(0.1f);
        }
        std::set<rune::UTexture*> fontPages;
        for (rune::UObject* object : rune::objects::all()) {
            if (rune::UFont* loaded = rune::cast<rune::UFont>(object)) {
                for (const rune::FontPage& page : loaded->pages) {
                    fontPages.insert(page.texture);
                }
            }
        }
        for (const Tile& tile : tiles) {
            if (fontPages.count(tile.texture)) {
                result.textBottom = std::max(result.textBottom, tile.y + tile.h);
                result.textTop = std::min(result.textTop, tile.y);
            }
            if (tile.texture && (tile.texture->name == rune::Name("BloodEmpty") || tile.texture->name == rune::Name("BloodFull"))) {
                result.barTop = std::min(result.barTop, tile.y);
            }
        }
        world->destroy(hud);
        return result;
    };

    Layout wide = layout(1920, 1080);
    REQUIRE(wide.barTop < 1080);
    CHECK(wide.textTop < 1015);
    CHECK(wide.textBottom <= wide.barTop - 12);
    CHECK(wide.textBottom >= wide.barTop - 13);
    CHECK(wide.clipAfter == 1080);

    Layout small = layout(1024, 768);
    CHECK(small.textTop == 703);
    CHECK(small.clipAfter == 768);

    world.reset();
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
}

namespace {
    struct VideoPage {
        rune::World world;
        rune::Ini previous;
        const std::string section = "RuneGraphicsTest.Client";

        VideoPage()
        {
            rune::engine::initialize(RUNE_GAME_DATA);
            REQUIRE(world.loadMap("DM-Hel"));
            previous = rune::config::system();
            rune::config::system().set("Engine.Engine", "ViewportManager", section);
        }

        ~VideoPage()
        {
            rune::config::system() = previous;
            rune::config::system().save();
        }

        rune::UObject* create(float width = 440, float height = 600)
        {
            auto* rootClass = rune::objects::findClass("UWindow.UWindowRootWindow");
            REQUIRE(rootClass != nullptr);
            auto* root = rune::objects::newObject(rootClass, rune::objects::packageObject(rune::Name("Transient")), rune::Name(), 0);
            rune::vm::Call(root, rune::Name("BeginPlay")).run();
            *reinterpret_cast<rune::UObject**>(root->propertyAddress(rune::Name("Console"))) = rune::player::Console(world.viewport);
            rune::vm::Call look(root, rune::Name("GetLookAndFeel"));
            look.s("RMenu.RuneLookAndFeel").run();
            *reinterpret_cast<rune::UObject**>(root->propertyAddress(rune::Name("LookAndFeel"))) = *reinterpret_cast<rune::UObject**>(look.returnValue());
            rune::vm::Call call(root, rune::Name("CreateWindow"));
            call.obj(rune::objects::findClass("RMenu.RuneMenuVideoOptionsClientWindow")).f(0).f(0).f(width).f(height).run();
            auto* page = *reinterpret_cast<rune::UObject**>(call.returnValue());
            REQUIRE(page != nullptr);
            return page;
        }

        std::string setting(const char* key) const
        {
            return rune::config::system().get(section, key).value_or("");
        }
    };

    rune::UObject* controlWithText(rune::UObject* window, const std::string& text)
    {
        for (rune::UObject* child = objectProperty(window, "FirstChildWindow"); child; child = objectProperty(child, "NextSiblingWindow")) {
            uint8_t* caption = child->propertyAddress(rune::Name("Text"));
            if (child->isA(rune::Name("UWindowDialogControl")) && caption && *reinterpret_cast<std::string*>(caption) == text) {
                return child;
            }
        }
        return nullptr;
    }

    std::string comboValue(rune::UObject* combo)
    {
        REQUIRE(combo != nullptr);
        rune::vm::Call value(combo, rune::Name("GetValue"));
        value.run();
        return *reinterpret_cast<std::string*>(value.returnValue());
    }

    uint32_t checked(rune::UObject* check)
    {
        REQUIRE(check != nullptr);
        return *reinterpret_cast<uint32_t*>(check->propertyAddress(rune::Name("bChecked")));
    }

    struct ComboTable {
        const char* caption;
        const char* key;
        std::vector<std::pair<std::string, std::string>> values;
    };

    const std::vector<ComboTable>& comboTables()
    {
        static const std::vector<ComboTable> tables = {
            { "Anti-Aliasing", "Multisampling", { { "0", "Off" }, { "1", "2x" }, { "2", "4x" }, { "3", "8x" } } },
            { "Anisotropic Filtering", "Anisotropy", { { "0", "Off" }, { "1", "2x" }, { "2", "4x" }, { "3", "8x" }, { "4", "16x" } } },
            { "Detail Distance", "DetailDistance", { { "0", "Normal" }, { "1", "Far" }, { "2", "Very Far" } } },
            { "Vertical Sync", "VSync", { { "0", "Off" }, { "1", "On" }, { "2", "Adaptive" } } },
            { "Frame Rate Limit", "FrameRateLimit", { { "0", "Off" }, { "1", "30" }, { "2", "60" }, { "3", "75" }, { "4", "120" }, { "5", "144" }, { "6", "165" }, { "7", "240" } } },
            { "Ambient Occlusion", "AmbientOcclusion", { { "0", "Off" }, { "1", "Low" }, { "2", "Medium" }, { "3", "High" } } },
            { "UI Scale", "UIScale", { { "0", "Auto" }, { "1", "Off" }, { "2", "2x" }, { "3", "3x" }, { "4", "4x" } } },
        };
        return tables;
    }

    const std::vector<std::pair<const char*, const char*>>& checkTables()
    {
        static const std::vector<std::pair<const char*, const char*>> tables = {
            { "Raw Mouse Input", "RawMouseInput" },
            { "Trilinear Filtering", "UseTrilinear" },
            { "FXAA", "FXAA" },
            { "Smooth Lighting", "SmoothLightmaps" },
            { "Soft Particles", "SoftParticles" },
            { "High Detail Textures", "UseS3TC" },
            { "Large Text", "LargeText" },
        };
        return tables;
    }
}

TEST_CASE("the video options add the graphics settings and large text below the stock controls without changing settings", "[data]")
{
    VideoPage fixture;
    REQUIRE(rune::config::system().section(fixture.section).empty());
    rune::UObject* page = fixture.create();
    const char* defaults[] = { "Off", "Off", "Normal", "On", "Off", "Off", "Auto" };
    for (size_t i = 0; i < comboTables().size(); i++) {
        CAPTURE(comboTables()[i].caption);
        CHECK(comboValue(controlWithText(page, comboTables()[i].caption)) == defaults[i]);
    }
    for (const auto& [caption, key] : checkTables()) {
        CAPTURE(caption);
        CHECK(checked(controlWithText(page, caption)) == 0);
    }
    CHECK(comboValue(controlWithText(page, "Display Mode")) == "Windowed");
    CHECK(checked(controlWithText(page, "Limit Texture Animation")) == 1);
    rune::UObject* lastStock = objectProperty(page, "DynamicLightsCheck");
    REQUIRE(lastStock != nullptr);
    CHECK(floatProperty(controlWithText(page, "Display Mode"), "WinTop") > floatProperty(lastStock, "WinTop"));
    CHECK(floatProperty(page, "DesiredHeight") > floatProperty(controlWithText(page, "Large Text"), "WinTop"));
    for (const ComboTable& table : comboTables()) {
        CHECK_FALSE(rune::config::system().get(fixture.section, table.key));
    }
    for (const auto& [caption, key] : checkTables()) {
        CHECK_FALSE(rune::config::system().get(fixture.section, key));
    }
    CHECK_FALSE(rune::config::system().get(fixture.section, "DisplayMode"));
}

TEST_CASE("every graphics control saves its setting and shows it again when reopened", "[data]")
{
    VideoPage fixture;
    rune::UObject* page = fixture.create();
    for (const ComboTable& table : comboTables()) {
        CAPTURE(table.caption);
        rune::vm::Call(controlWithText(page, table.caption), rune::Name("SetSelectedIndex")).i(static_cast<int32_t>(table.values.size() - 1)).run();
        CHECK(fixture.setting(table.key) == table.values.back().first);
    }
    for (const auto& [caption, key] : checkTables()) {
        CAPTURE(caption);
        rune::vm::Call(controlWithText(page, caption), rune::Name("LMouseUp")).f(1).f(1).run();
        CHECK(fixture.setting(key) == "True");
    }
    rune::Ini saved;
    REQUIRE(saved.load(rune::config::system().path));
    for (const ComboTable& table : comboTables()) {
        CHECK(saved.get(fixture.section, table.key) == table.values.back().first);
    }
    rune::UObject* reopened = fixture.create();
    for (const ComboTable& table : comboTables()) {
        CHECK(comboValue(controlWithText(reopened, table.caption)) == table.values.back().second);
    }
    for (const auto& [caption, key] : checkTables()) {
        CHECK(checked(controlWithText(reopened, caption)) == 1);
    }
}

TEST_CASE("the display mode selector switches the mode and shows the active mode again when a switch fails", "[data]")
{
    VideoPage fixture;
    auto previousHook = rune::setDisplayModeHook;
    auto previousRes = rune::console::currentResHook;
    auto previousResolutions = rune::console::resolutionsHook;
    VideoFixture video;
    bool fail = false;
    std::vector<rune::DisplayMode> requested;
    rune::setDisplayModeHook = [&](rune::DisplayMode mode) {
        requested.push_back(mode);
        if (fail || !video.video.setWindowMode(mode, 800, 600)) {
            return;
        }
        rune::config::system().set(fixture.section, "DisplayMode", std::to_string(static_cast<int>(mode)));
    };
    rune::console::currentResHook = [&]() {
        return std::string("800x600");
    };
    rune::console::resolutionsHook = [&]() {
        return video.video.windowMode() == rune::DisplayMode::Borderless ? std::string("800x600") : std::string("640x480 800x600");
    };
    rune::UObject* page = fixture.create();
    rune::UObject* combo = controlWithText(page, "Display Mode");
    REQUIRE(combo != nullptr);
    auto resolutionCount = [&]() {
        rune::UObject* items = objectProperty(objectProperty(objectProperty(page, "ResolutionCombo"), "List"), "Items");
        rune::vm::Call count(items, rune::Name("Count"));
        count.run();
        return *reinterpret_cast<int32_t*>(count.returnValue());
    };
    CHECK(comboValue(combo) == "Windowed");
    CHECK(resolutionCount() == 2);
    rune::vm::Call(combo, rune::Name("SetSelectedIndex")).i(2).run();
    CHECK(comboValue(combo) == "Borderless");
    CHECK(video.video.windowMode() == rune::DisplayMode::Borderless);
    CHECK(resolutionCount() == 1);
    rune::vm::Call(combo, rune::Name("SetSelectedIndex")).i(1).run();
    CHECK(comboValue(combo) == "Fullscreen");
    CHECK(video.video.windowMode() == rune::DisplayMode::Fullscreen);
    CHECK(resolutionCount() == 2);
    rune::vm::Call(combo, rune::Name("SetSelectedIndex")).i(0).run();
    CHECK(comboValue(combo) == "Windowed");
    CHECK(video.video.windowMode() == rune::DisplayMode::Windowed);
    fail = true;
    size_t before = requested.size();
    rune::vm::Call(combo, rune::Name("SetSelectedIndex")).i(2).run();
    CHECK(requested.size() == before + 1);
    CHECK(comboValue(combo) == "Windowed");
    CHECK(video.video.windowMode() == rune::DisplayMode::Windowed);
    rune::setDisplayModeHook = previousHook;
    rune::console::currentResHook = previousRes;
    rune::console::resolutionsHook = previousResolutions;
}

TEST_CASE("fuzzed ini values, clicks and resizes never break the video options", "[data][fuzz]")
{
    VideoPage fixture;
    std::mt19937 rng(Catch::getSeed());
    const std::vector<std::string> garbage = { "", "-1", "0", "1", "2", "3", "4", "5", "99999999999", "-99999999999", "True", "False", "true", "TRUE", "abc", "2.7", " 3", "0x10", "1e9" };
    for (int round = 0; round < 15; round++) {
        INFO("round " << round);
        for (const ComboTable& table : comboTables()) {
            rune::config::system().set(fixture.section, table.key, garbage[rng() % garbage.size()]);
        }
        for (const auto& [caption, key] : checkTables()) {
            rune::config::system().set(fixture.section, key, garbage[rng() % garbage.size()]);
        }
        rune::UObject* page = fixture.create(static_cast<float>(rng() % 1600), static_cast<float>(rng() % 1200));
        for (const ComboTable& table : comboTables()) {
            std::string shown = comboValue(controlWithText(page, table.caption));
            bool known = std::any_of(table.values.begin(), table.values.end(), [&](const auto& value) {
                return value.second == shown;
            });
            CHECK(known);
        }
        for (const auto& [caption, key] : checkTables()) {
            CHECK(checked(controlWithText(page, caption)) <= 1);
        }
        rune::UObject* stockCombo = objectProperty(page, "ResolutionCombo");
        rune::UObject* stockCheck = objectProperty(page, "DynamicLightsCheck");
        rune::UObject* canvas = rune::objects::newObject(rune::engineClasses().canvas, rune::objects::packageObject(rune::Name("Transient")), rune::Name(), 0);
        for (int action = 0; action < 30; action++) {
            int kind = static_cast<int>(rng() % 3);
            if (kind == 0) {
                const ComboTable& table = comboTables()[rng() % comboTables().size()];
                size_t index = rng() % table.values.size();
                rune::vm::Call(controlWithText(page, table.caption), rune::Name("SetSelectedIndex")).i(static_cast<int32_t>(index)).run();
                CHECK(comboValue(controlWithText(page, table.caption)) == table.values[index].second);
                CHECK(fixture.setting(table.key) == table.values[index].first);
            } else if (kind == 1) {
                const auto& [caption, key] = checkTables()[rng() % checkTables().size()];
                rune::UObject* check = controlWithText(page, caption);
                uint32_t before = checked(check);
                rune::vm::Call(check, rune::Name("LMouseUp")).f(1).f(1).run();
                CHECK(checked(check) == (before ? 0u : 1u));
                CHECK(fixture.setting(key) == (checked(check) ? "True" : "False"));
            } else {
                rune::vm::Call(page, rune::Name("SetSize")).f(static_cast<float>(rng() % 2000)).f(static_cast<float>(rng() % 1500)).run();
                rune::vm::Call(page, rune::Name("BeforePaint")).obj(canvas).f(0).f(0).run();
                for (const ComboTable& table : comboTables()) {
                    rune::UObject* combo = controlWithText(page, table.caption);
                    CHECK(floatProperty(combo, "WinLeft") == floatProperty(stockCombo, "WinLeft"));
                    CHECK(floatProperty(combo, "WinWidth") == floatProperty(stockCombo, "WinWidth"));
                }
                for (const auto& [caption, key] : checkTables()) {
                    rune::UObject* check = controlWithText(page, caption);
                    CHECK(floatProperty(check, "WinLeft") == floatProperty(stockCheck, "WinLeft"));
                    CHECK(floatProperty(check, "WinWidth") == floatProperty(stockCheck, "WinWidth"));
                }
            }
        }
    }
}
