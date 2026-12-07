#include "compiler/script_compiler.h"
#include "core/objects.h"
#include "core/vm.h"
#include "engine/actor.h"
#include "engine/props_engine.h"
#include "engine/resources.h"
#include "engine/world.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <string>
#include <unordered_set>

namespace {
    const char* const Village = "RagnarVillage2";

    struct LoadedVillage {
        rune::World world;

        LoadedVillage()
        {
            rune::engine::initialize(RUNE_GAME_DATA);
            rune::objects::unloadPackage(rune::Name(Village));
            REQUIRE(world.loadMap(Village));
            world.tick(1.0f / 30.0f);
        }

        ~LoadedVillage()
        {
            rune::objects::unloadPackage(rune::Name(Village));
        }
    };

    rune::Vector playerSpot(rune::World& world)
    {
        rune::UObject* player = world.player();
        REQUIRE(player != nullptr);
        return rune::actor::Location(player) + rune::Vector { 0, 0, 200 };
    }

    rune::UObject* spawnKeg(rune::World& world)
    {
        rune::UClass* cls = rune::objects::findClass("RuneI.Keg");
        rune::objects::flushLoads();
        REQUIRE(cls != nullptr);
        rune::UObject* keg = world.spawn(cls, nullptr, rune::Name(), playerSpot(world), {}, nullptr, true);
        REQUIRE(keg != nullptr);
        return keg;
    }

    rune::UClass* compileInto(rune::UObject* package, const std::string& className, const std::string& text)
    {
        REQUIRE(rune::objects::findClass("UWindow.UWindowList") != nullptr);
        std::string log;
        rune::compiler::PackageCompiler compiler(package, [&](const std::string& line) {
            log += line + "\n";
        });
        rune::UClass* cls = compiler.importClass(className + ".uc", text);
        REQUIRE(cls != nullptr);
        bool compiled = compiler.compile();
        INFO(log);
        REQUIRE(compiled);
        return cls;
    }

    const std::string churnSource = "class ChurnProbe extends Actor;\r\n"
                                    "\r\n"
                                    "var Object Kept;\r\n"
                                    "var Object Inner;\r\n"
                                    "\r\n"
                                    "function Churn(int Count)\r\n"
                                    "{\r\n"
                                    "    local int i;\r\n"
                                    "    local UWindowList L;\r\n"
                                    "    for (i = 0; i < Count; i++)\r\n"
                                    "        L = new class'UWindowList';\r\n"
                                    "    Kept = new class'UWindowList';\r\n"
                                    "    UWindowList(Kept).Next = new class'UWindowList';\r\n"
                                    "    L = new class'UWindowList';\r\n"
                                    "    Inner = new(L) class'UWindowList';\r\n"
                                    "}\r\n";

    std::unordered_set<rune::UObject*> createdSince(const std::unordered_set<rune::UObject*>& before)
    {
        std::unordered_set<rune::UObject*> created;
        for (rune::UObject* object : rune::objects::all()) {
            if (object && !before.count(object)) {
                created.insert(object);
            }
        }
        return created;
    }
}

TEST_CASE("with CollectGarbage on, a destroyed actor gives up its property data at the next cleanup", "[data]")
{
    LoadedVillage village;
    rune::World& world = village.world;
    world.collectGarbage = true;
    rune::UObject* keg = spawnKeg(world);
    float standard = rune::actor::DrawScale(keg->cls->defaultObject);
    REQUIRE(standard != 7.0f);
    rune::actor::DrawScale(keg) = 7.0f;
    world.destroy(keg);
    CHECK_FALSE(keg->released);
    world.cleanupDestroyed(true);
    CHECK(keg->released);
    CHECK(keg->destroyed);
    CHECK(rune::actor::DrawScale(keg) == standard);
}

TEST_CASE("with CollectGarbage off, a destroyed actor keeps its property data", "[data]")
{
    LoadedVillage village;
    rune::World& world = village.world;
    REQUIRE_FALSE(world.collectGarbage);
    rune::UObject* keg = spawnKeg(world);
    rune::actor::DrawScale(keg) = 7.0f;
    world.destroy(keg);
    world.cleanupDestroyed(true);
    CHECK_FALSE(keg->released);
    CHECK(rune::actor::DrawScale(keg) == 7.0f);
}

TEST_CASE("with CollectGarbage on, objects scripts create and stop referencing are freed once enough of them pile up", "[data]")
{
    LoadedVillage village;
    rune::World& world = village.world;
    world.collectGarbage = true;
    rune::UClass* probeClass = compileInto(world.level->outermost(), "ChurnProbe", churnSource);
    rune::UObject* probe = world.spawn(probeClass, nullptr, rune::Name(), playerSpot(world), {}, nullptr, true);
    REQUIRE(probe != nullptr);
    rune::objects::collectScriptObjects();
    int32_t churn = static_cast<int32_t>(std::max<size_t>(5000, rune::objects::trackedScriptObjects() + 100));
    std::unordered_set<rune::UObject*> before(rune::objects::all().begin(), rune::objects::all().end());
    rune::vm::Call(probe, rune::Name("Churn")).i(churn).run();
    std::unordered_set<rune::UObject*> created = createdSince(before);
    REQUIRE(created.size() == static_cast<size_t>(churn) + 4);
    rune::UObject* kept = *reinterpret_cast<rune::UObject**>(probe->propertyAddress(rune::Name("Kept")));
    rune::UObject* inner = *reinterpret_cast<rune::UObject**>(probe->propertyAddress(rune::Name("Inner")));
    REQUIRE(kept != nullptr);
    REQUIRE(inner != nullptr);
    rune::UObject* next = *reinterpret_cast<rune::UObject**>(kept->propertyAddress(rune::Name("Next")));
    rune::UObject* holder = inner->outer;
    REQUIRE(next != nullptr);
    world.tick(1.0f / 30.0f);
    std::unordered_set<rune::UObject*> survivors;
    for (rune::UObject* object : rune::objects::all()) {
        if (object && created.count(object)) {
            survivors.insert(object);
        }
    }
    CHECK(survivors == std::unordered_set<rune::UObject*> { kept, next, holder, inner });
    CHECK(rune::objects::collectScriptObjects() == 0);
}

TEST_CASE("a world forgets the script objects that were freed while it was running", "[data]")
{
    LoadedVillage village;
    rune::World& world = village.world;
    rune::UClass* probeClass = compileInto(world.level->outermost(), "ChurnProbe", churnSource);
    rune::UObject* probe = world.spawn(probeClass, nullptr, rune::Name(), playerSpot(world), {}, nullptr, true);
    REQUIRE(probe != nullptr);
    rune::objects::collectScriptObjects();
    std::unordered_set<rune::UObject*> before(rune::objects::all().begin(), rune::objects::all().end());
    rune::vm::Call(probe, rune::Name("Churn")).i(500).run();
    std::unordered_set<rune::UObject*> created = createdSince(before);
    world.destroy(spawnKeg(world));
    world.cleanupDestroyed(true);
    size_t cached = 0;
    for (rune::UObject* object : world.runtimeObjects) {
        cached += created.count(object);
    }
    REQUIRE(cached == created.size());
    CHECK(rune::objects::collectScriptObjects() == created.size() - 4);
    size_t stale = 0;
    for (rune::UObject* object : world.runtimeObjects) {
        stale += created.count(object);
    }
    CHECK(stale == 4);
}
