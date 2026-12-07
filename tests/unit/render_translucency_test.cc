#define SDL_MAIN_HANDLED

#include "core/math.h"
#include "core/objects.h"
#include "engine/world.h"
#include "render/gl_device.h"
#include "render/scene_renderer.h"

#include "offscreen_context.h"

#include <catch_amalgamated.hpp>

#include <memory>
#include <vector>

TEST_CASE("a lit translucent surface adds its lit texture and keeps the colours behind it", "[data]")
{
    testgl::OffscreenContext gl;
    REQUIRE(gl.context != nullptr);
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-ChAoS"));
    {
        rune::World world;
        REQUIRE(world.loadMap("DM-ChAoS"));
        rune::SceneRenderer renderer(std::make_unique<rune::GLRenderDevice>());
        rune::Vector eye { 260, -10, 200 };
        renderer.setTime(2.0);
        renderer.beginFrame(640, 480);
        renderer.drawScene(world.level, world.actors, eye, rune::vectorRotation(rune::Vector { 0, 0, 150 } - eye), 90.0f, nullptr);
        renderer.endFrame();
        renderer.applyBrightness(0.5f);
        std::vector<uint8_t> rgba;
        int width = 0;
        int height = 0;
        renderer.readPixels(rgba, width, height);
        REQUIRE(width == 640);
        REQUIRE(height == 480);

        int brightestGreen = 0;
        int brightestRed = 0;
        for (int y = 20; y < 200; y++) {
            for (int x = 270; x < 370; x++) {
                size_t at = static_cast<size_t>(y * width + x) * 4;
                brightestRed = std::max<int>(brightestRed, rgba[at]);
                brightestGreen = std::max<int>(brightestGreen, rgba[at + 1]);
            }
        }
        CHECK(brightestRed > 200);
        CHECK(brightestGreen > 30);
    }
    rune::objects::unloadPackage(rune::Name("DM-ChAoS"));
}
