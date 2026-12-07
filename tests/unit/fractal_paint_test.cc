#include "compiler/asset_package.h"
#include "compiler/script_package.h"
#include "core/config.h"
#include "core/objects.h"
#include "engine/fractal_paint.h"
#include "engine/mesh.h"
#include "engine/props_fire.h"
#include "engine/world.h"

#include <catch_amalgamated.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace {
    rune::UObject* newTexture(const std::string& packageName, const std::string& name, const std::string& className)
    {
        rune::engine::initialize(RUNE_GAME_DATA);
        rune::UObject* package = rune::objects::packageObject(rune::Name(packageName));
        std::vector<std::string> log;
        REQUIRE(rune::compiler::runAssetCommand(package, {}, "TEXTURE NEW NAME=" + name + " CLASS=" + className + " PACKAGE=" + packageName + " USIZE=64 VSIZE=64", log));
        rune::UObject* texture = rune::objects::findObject(packageName + "." + name, nullptr);
        REQUIRE(texture != nullptr);
        return texture;
    }

    std::vector<int> sparkBytes(const rune::FireSpark& spark)
    {
        return { spark.type, spark.heat, spark.x, spark.y, spark.a, spark.b, spark.c, spark.d };
    }

    std::vector<int> dropBytes(rune::UObject* texture, int index)
    {
        const uint8_t* drop = rune::watertexture::Drops(texture) + index * 8;
        return std::vector<int>(drop, drop + 8);
    }
}

TEST_CASE("fire painting adds, lines, erases and closes sparks like UnrealEd", "[data]")
{
    rune::UObject* object = newTexture("PaintFireTest", "Torch", "FireTexture");
    rune::UFireTexture* fire = rune::cast<rune::UFireTexture>(object);
    REQUIRE(fire != nullptr);
    REQUIRE(rune::fractalpaint::paintable(fire));
    rune::fractalpaint::PaintState state;
    rune::firetexture::SparkType(fire) = 4;
    rune::fractalpaint::paint(fire, state, 10, 20, true, false);
    rune::fractalpaint::paint(fire, state, 11, 20, true, false);
    rune::fractalpaint::paint(fire, state, 11, 20, false, false);
    REQUIRE(rune::firetexture::NumSparks(fire) == 2);
    CHECK(sparkBytes(fire->sparks[0]) == std::vector<int>({ 4, 255, 10, 20, 0, 0, 0, 0 }));
    CHECK(sparkBytes(fire->sparks[1]) == std::vector<int>({ 4, 255, 11, 20, 0, 0, 0, 0 }));

    rune::firetexture::SparkType(fire) = 0;
    rune::fractalpaint::paint(fire, state, 0, 0, true, false);
    rune::fractalpaint::paint(fire, state, 5, 0, true, false);
    rune::fractalpaint::paint(fire, state, 5, 0, false, false);
    REQUIRE(rune::firetexture::NumSparks(fire) == 8);
    std::vector<int> xs;
    for (size_t i = 2; i < 8; i++) {
        CHECK(fire->sparks[i].y == 0);
        xs.push_back(fire->sparks[i].x);
    }
    CHECK(xs == std::vector<int>({ 0, 0, 1, 2, 3, 4 }));

    rune::fractalpaint::paint(fire, state, 10, 20, false, true);
    rune::fractalpaint::paint(fire, state, 10, 20, false, false);
    CHECK(rune::firetexture::NumSparks(fire) == 6);
    CHECK(fire->sparks.size() == 6);
    for (const rune::FireSpark& spark : fire->sparks) {
        CHECK(spark.y == 0);
    }

    rune::firetexture::SparkType(fire) = 13;
    rune::fractalpaint::addSpark(fire, state, 30, 40);
    CHECK(sparkBytes(fire->sparks[6]) == std::vector<int>({ 13, 255, 30, 40, 2, 241, 0, 2 }));

    rune::firetexture::SparkType(fire) = 23;
    rune::fractalpaint::paint(fire, state, 5, 5, true, false);
    REQUIRE(rune::firetexture::NumSparks(fire) == 8);
    CHECK(sparkBytes(fire->sparks[7]) == std::vector<int>({ 23, 0, 5, 5, 0, 0, 0, 0 }));
    rune::fractalpaint::paint(fire, state, 15, 9, true, false);
    REQUIRE(rune::firetexture::NumSparks(fire) == 8);
    CHECK(sparkBytes(fire->sparks[7]) == std::vector<int>({ 23, 255, 5, 5, 10, 4, 0, 0 }));
    rune::fractalpaint::paint(fire, state, 15, 9, false, false);
    CHECK(fire->sparks[7].d == 16);

    rune::fractalpaint::addSpark(fire, state, 64, 10);
    rune::fractalpaint::addSpark(fire, state, -1, 10);
    CHECK(rune::firetexture::NumSparks(fire) == 8);

    std::filesystem::path file = rune::config::userDirectory() / "paint-test" / "PaintFireTest.utx";
    std::string error;
    REQUIRE(rune::compiler::saveAssetPackage(rune::objects::packageObject(rune::Name("PaintFireTest")), file, &error));
    for (rune::UObject* item : rune::compiler::packageContents(rune::objects::packageObject(rune::Name("PaintFireTest")))) {
        item->destroyed = true;
    }
    rune::Linker* linker = rune::objects::loadPackageFile(rune::Name("PaintFireTest"), file, false);
    rune::UFireTexture* loaded = rune::cast<rune::UFireTexture>(linker->object(linker->findExport(rune::Name("Torch"), rune::Name("FireTexture"), "*")));
    REQUIRE(loaded != nullptr);
    rune::objects::ensureLoaded(loaded);
    rune::objects::flushLoads();
    CHECK(rune::firetexture::NumSparks(loaded) == 8);
    REQUIRE(loaded->sparks.size() == 8);
    CHECK(sparkBytes(loaded->sparks[6]) == std::vector<int>({ 13, 255, 30, 40, 2, 241, 0, 2 }));
    CHECK(sparkBytes(loaded->sparks[7]) == std::vector<int>({ 23, 255, 5, 5, 10, 4, 0, 16 }));
}

TEST_CASE("water painting adds drops with their phase and erases them", "[data]")
{
    rune::UObject* water = newTexture("PaintWaterTest", "Pool", "WaveTexture");
    REQUIRE(rune::fractalpaint::paintable(water));
    rune::fractalpaint::PaintState state;
    rune::watertexture::DropType(water) = 1;
    rune::fractalpaint::paint(water, state, 20, 31, true, false);
    REQUIRE(rune::watertexture::NumDrops(water) == 1);
    CHECK(dropBytes(water, 0) == std::vector<int>({ 1, 8, 10, 15, 0, 0, 0, 8 }));
    rune::fractalpaint::paint(water, state, 22, 31, true, false);
    CHECK(rune::watertexture::NumDrops(water) == 2);
    rune::fractalpaint::paint(water, state, 22, 31, false, false);

    rune::watertexture::DropType(water) = 8;
    rune::fractalpaint::paint(water, state, 50, 50, true, false);
    rune::fractalpaint::paint(water, state, 54, 50, true, false);
    rune::fractalpaint::paint(water, state, 54, 50, false, false);
    REQUIRE(rune::watertexture::NumDrops(water) == 3);
    CHECK(dropBytes(water, 2) == std::vector<int>({ 8, 255, 25, 25, 0, 0, 0, 30 }));

    rune::fractalpaint::paint(water, state, 21, 30, false, true);
    CHECK(rune::watertexture::NumDrops(water) == 1);
    CHECK(dropBytes(water, 0)[0] == 8);
}
