#define SDL_MAIN_HANDLED

#include "core/objects.h"
#include "engine/particles.h"
#include "engine/props_engine.h"
#include "engine/world.h"
#include "render/gl_device.h"
#include "render/scene_renderer.h"

#include "offscreen_context.h"

#include <catch_amalgamated.hpp>
#include <glad/gl.h>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <vector>

namespace {
    constexpr int frameWidth = 320;
    constexpr int frameHeight = 240;
    constexpr int formatRounding = 2;

    std::vector<uint8_t> render(rune::SceneRenderer& renderer, rune::World& world, const rune::Vector& eye, bool softParticles, int multisample = 0)
    {
        rune::RenderOptions options;
        options.softParticles = softParticles;
        options.multisample = multisample;
        renderer.setOptions(options);
        renderer.setTime(1.0);
        renderer.beginFrame(frameWidth, frameHeight);
        renderer.drawScene(world.level, world.actors, eye, rune::Rotator { -16384, 0, 0 }, 90.0f, world.player());
        renderer.endFrame();
        std::vector<uint8_t> rgba;
        int width = 0;
        int height = 0;
        renderer.readPixels(rgba, width, height);
        CHECK(glGetError() == GL_NO_ERROR);
        return rgba;
    }

    void steadyLights(rune::World& world)
    {
        for (rune::UObject* a : world.actors) {
            if (a && !a->destroyed && rune::actor::LightType(a) != 0) {
                rune::actor::LightType(a) = 1;
            }
        }
    }

    long added(const std::vector<uint8_t>& with, const std::vector<uint8_t>& without)
    {
        long total = 0;
        for (size_t i = 0; i < with.size(); i++) {
            if (i % 4 != 3) {
                total += static_cast<long>(with[i]) - static_cast<long>(without[i]);
            }
        }
        return total;
    }

    long changed(const std::vector<uint8_t>& with, const std::vector<uint8_t>& without)
    {
        long total = 0;
        for (size_t i = 0; i < with.size(); i++) {
            if (i % 4 != 3) {
                total += std::abs(static_cast<long>(with[i]) - static_cast<long>(without[i]));
            }
        }
        return total;
    }

    int largestDifference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b)
    {
        int largest = 0;
        for (size_t i = 0; i < a.size(); i++) {
            largest = std::max(largest, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
        }
        return largest;
    }
}

TEST_CASE("soft particles fade translucent and modulated sprites that touch the floor and leave them unchanged away from geometry", "[data]")
{
    testgl::OffscreenContext gl(frameWidth, frameHeight);
    REQUIRE(gl.context != nullptr);
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
    rune::World world;
    REQUIRE(world.loadMap("RagnarVillage2"));
    rune::UObject* player = world.player();
    REQUIRE(player != nullptr);
    rune::actor::bHidden(player) = 1;
    steadyLights(world);
    rune::Vector floor = rune::actor::Location(player) - rune::Vector { 0, 0, rune::actor::CollisionHeight(player) };
    rune::Vector eye = floor + rune::Vector { 0, 0, 220 };

    rune::UClass* kegClass = rune::objects::findClass("RuneI.Keg");
    rune::objects::flushLoads();
    REQUIRE(kegClass != nullptr);
    rune::UObject* sprite = world.spawn(kegClass, nullptr, rune::Name(), floor + rune::Vector { 0, 0, 64 }, {}, nullptr, true);
    REQUIRE(sprite != nullptr);
    rune::UObject* texture = rune::objects::loadObject("Engine.DefaultTexture", nullptr);
    REQUIRE(texture != nullptr);
    rune::actor::DrawType(sprite) = 1;
    rune::actor::Style(sprite) = 3;
    rune::actor::Texture(sprite) = texture;
    rune::actor::DrawScale(sprite) = 1.0f;
    rune::actor::SpriteProjForward(sprite) = 0.0f;
    rune::actor::bUnlit(sprite) = 1;

    rune::SceneRenderer renderer(std::make_unique<rune::GLRenderDevice>());
    rune::actor::bHidden(sprite) = 1;
    std::vector<uint8_t> empty = render(renderer, world, eye, false);
    std::vector<uint8_t> emptySoft = render(renderer, world, eye, true);
    std::vector<uint8_t> emptySoftMultisampled = render(renderer, world, eye, true, 4);
    std::vector<uint8_t> emptyMultisampled = render(renderer, world, eye, false, 4);
    rune::actor::bHidden(sprite) = 0;

    rune::actor::Location(sprite) = floor + rune::Vector { 0, 0, 120 };
    std::vector<uint8_t> highHard = render(renderer, world, eye, false);
    std::vector<uint8_t> highSoft = render(renderer, world, eye, true);

    rune::actor::Location(sprite) = floor + rune::Vector { 0, 0, 2 };
    std::vector<uint8_t> lowHard = render(renderer, world, eye, false);
    std::vector<uint8_t> lowSoft = render(renderer, world, eye, true);
    std::vector<uint8_t> lowSoftMultisampled = render(renderer, world, eye, true, 4);
    std::vector<uint8_t> lowHardAgain = render(renderer, world, eye, false);

    CHECK(largestDifference(emptySoft, empty) <= formatRounding);
    CHECK(largestDifference(emptySoftMultisampled, emptyMultisampled) <= 1);

    long highHardAdded = added(highHard, empty);
    long lowHardAdded = added(lowHard, empty);
    REQUIRE(highHardAdded > 20000);
    REQUIRE(lowHardAdded > 5000);
    CHECK(largestDifference(highSoft, highHard) <= formatRounding);

    long lowSoftAdded = added(lowSoft, empty);
    CHECK(lowSoftAdded >= 0);
    CHECK(lowSoftAdded * 5 < lowHardAdded);
    CHECK(added(lowSoftMultisampled, emptyMultisampled) * 5 < added(lowHard, empty));
    CHECK(largestDifference(lowHardAgain, lowHard) == 0);

    rune::actor::Style(sprite) = 4;
    std::vector<uint8_t> modulatedHard = render(renderer, world, eye, false);
    std::vector<uint8_t> modulatedSoft = render(renderer, world, eye, true);
    long modulatedHardChange = changed(modulatedHard, empty);
    REQUIRE(modulatedHardChange > 5000);
    CHECK(changed(modulatedSoft, empty) * 5 < modulatedHardChange);
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
}

TEST_CASE("soft particles also fade the particles of a particle system that touch the floor", "[data]")
{
    testgl::OffscreenContext gl(frameWidth, frameHeight);
    REQUIRE(gl.context != nullptr);
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
    rune::World world;
    REQUIRE(world.loadMap("RagnarVillage2"));
    rune::UObject* player = world.player();
    REQUIRE(player != nullptr);
    rune::actor::bHidden(player) = 1;
    steadyLights(world);
    rune::Vector floor = rune::actor::Location(player) - rune::Vector { 0, 0, rune::actor::CollisionHeight(player) };
    rune::Vector eye = floor + rune::Vector { 0, 0, 220 };

    rune::UClass* systemClass = rune::objects::findClass("Engine.ParticleSystem");
    rune::objects::flushLoads();
    REQUIRE(systemClass != nullptr);
    rune::UObject* system = world.spawn(systemClass, nullptr, rune::Name(), floor + rune::Vector { 0, 0, 120 }, {}, nullptr, true);
    REQUIRE(system != nullptr);
    rune::UObject* texture = rune::objects::loadObject("Engine.DefaultTexture", nullptr);
    REQUIRE(texture != nullptr);
    rune::particlesystem::ParticleCount(system) = 1;
    rune::particlesystem::ParticleType(system) = rune::particles::PART_Emitter;
    rune::particlesystem::ParticleSpriteType(system) = rune::particles::PSPRITE_Normal;
    rune::particlesystem::ShapeVector(system) = {};
    rune::particlesystem::VelocityMin(system) = {};
    rune::particlesystem::VelocityMax(system) = {};
    rune::particlesystem::ScaleMin(system) = 1;
    rune::particlesystem::ScaleMax(system) = 1;
    rune::particlesystem::LifeSpanMin(system) = 100;
    rune::particlesystem::LifeSpanMax(system) = 100;
    rune::particlesystem::AlphaStart(system) = 255;
    rune::particlesystem::AlphaEnd(system) = 255;
    rune::particlesystem::ParticleTexture(system, 0) = texture;
    rune::actor::Style(system) = 3;
    rune::actor::bHidden(system) = 1;
    rune::SceneRenderer renderer(std::make_unique<rune::GLRenderDevice>());
    std::vector<uint8_t> empty = render(renderer, world, eye, false);
    rune::actor::bHidden(system) = 0;

    rune::particles::tick(world, system, 0.01f);
    std::vector<uint8_t> highHard = render(renderer, world, eye, false);
    std::vector<uint8_t> highSoft = render(renderer, world, eye, true);

    rune::actor::Location(system) = floor + rune::Vector { 0, 0, 2 };
    rune::particles::particlesOf(system)[0].location = floor + rune::Vector { 0, 0, 2 };
    std::vector<uint8_t> lowHard = render(renderer, world, eye, false);
    std::vector<uint8_t> lowSoft = render(renderer, world, eye, true);

    long highHardAdded = added(highHard, empty);
    long lowHardAdded = added(lowHard, empty);
    REQUIRE(highHardAdded > 20000);
    REQUIRE(lowHardAdded > 5000);
    CHECK(largestDifference(highSoft, highHard) <= formatRounding);
    long lowSoftAdded = added(lowSoft, empty);
    CHECK(lowSoftAdded >= 0);
    CHECK(lowSoftAdded * 5 < lowHardAdded);
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
}
