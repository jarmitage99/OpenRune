#include "core/objects.h"
#include "engine/actor.h"
#include "engine/csg.h"
#include "engine/props_engine.h"
#include "engine/resources.h"
#include "engine/surface_select.h"
#include "engine/world.h"

#include <catch_amalgamated.hpp>

#include <set>
#include <string>
#include <vector>

namespace {
    template <typename T>
    T* make(const char* className, rune::UObject* outer)
    {
        rune::UObject* object = rune::objects::newObject(rune::csg::nativeClass(className), outer, rune::Name(), 0);
        object->loaded = true;
        return rune::cast<T>(object);
    }

    struct Rooms {
        rune::ULevel* level = nullptr;
        rune::UObject* builder = nullptr;
        rune::UObject* roomA = nullptr;
        rune::UObject* roomB = nullptr;
        rune::UObject* roomC = nullptr;
        rune::UObject* block = nullptr;
    };

    rune::UObject* addCube(Rooms& rooms, float width, float depth, float height, const rune::Vector& location, const rune::Rotator& rotation, uint8_t csgOper)
    {
        rune::UPolys& polys = *rune::cast<rune::UModel>(rune::actor::Brush(rooms.builder))->polys;
        rune::csg::buildCube(polys, width, depth, height, nullptr);
        for (size_t i = 0; i < polys.polys.size(); i++) {
            polys.polys[i].itemName = rune::Name(i < 4 ? "Side" : "Cap");
        }
        rune::actor::Location(rooms.builder) = location;
        rune::actor::Rotation(rooms.builder) = rotation;
        return rune::csg::addBrush(rooms.level, rooms.builder, csgOper);
    }

    Rooms makeRooms(const char* packageName)
    {
        rune::engine::initialize(RUNE_GAME_DATA);
        rune::UObject* package = rune::objects::packageObject(rune::Name(packageName));
        Rooms rooms;
        rooms.level = make<rune::ULevel>("Level", package);
        rooms.level->model = make<rune::UModel>("Model", package);
        rooms.builder = make<rune::UObject>("Brush", package);
        rune::UModel* builderModel = make<rune::UModel>("Model", package);
        builderModel->polys = make<rune::UPolys>("Polys", package);
        rune::actor::Brush(rooms.builder) = builderModel;
        rooms.level->actors.push_back(nullptr);
        rooms.level->actors.push_back(rooms.builder);
        rooms.roomA = addCube(rooms, 512.0f, 512.0f, 256.0f, { 0, 0, 0 }, { 0, 0, 0 }, rune::csg::CsgSubtract);
        rooms.roomB = addCube(rooms, 256.0f, 512.0f, 256.0f, { 384, 0, 0 }, { 0, 0, 0 }, rune::csg::CsgSubtract);
        rooms.roomC = addCube(rooms, 512.0f, 512.0f, 256.0f, { 1536, 0, 0 }, { 0, 0, 0 }, rune::csg::CsgSubtract);
        rooms.block = addCube(rooms, 64.0f, 64.0f, 64.0f, { 0, 0, 0 }, { 8192, 0, 0 }, rune::csg::CsgAdd);
        rune::actor::Group(rooms.roomA) = rune::Name("East");
        rune::actor::Group(rooms.roomB) = rune::Name("West");
        rune::actor::Group(rooms.roomC) = rune::Name("East");
        rune::actor::Group(rooms.block) = rune::Name("Props");
        rune::csg::rebuild(rooms.level);
        return rooms;
    }

    int32_t surfOf(const rune::UModel& model, const rune::UObject* owner, const rune::Vector& normal)
    {
        for (size_t i = 0; i < model.surfs.size(); i++) {
            if (model.surfs[i].actor == owner && model.vectors[static_cast<size_t>(model.surfs[i].vNormal)].dot(normal) > 0.99f) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    std::set<const rune::UObject*> ownersOf(const rune::UModel& model, const std::set<int32_t>& selection)
    {
        std::set<const rune::UObject*> owners;
        for (int32_t index : selection) {
            owners.insert(model.surfs[static_cast<size_t>(index)].actor);
        }
        return owners;
    }

    size_t surfCount(const rune::UModel& model, const rune::UObject* owner)
    {
        size_t count = 0;
        for (const rune::BspSurf& surf : model.surfs) {
            if (surf.actor == owner) {
                count++;
            }
        }
        return count;
    }
}

TEST_CASE("adjacent wall floor and all selections follow shared vertices of the room", "[data]")
{
    Rooms rooms = makeRooms("SurfSelectAdjacentTest");
    const rune::UModel& model = *rooms.level->model;
    int32_t floorA = surfOf(model, rooms.roomA, { 0, 0, 1 });
    int32_t ceilingA = surfOf(model, rooms.roomA, { 0, 0, -1 });
    int32_t ceilingB = surfOf(model, rooms.roomB, { 0, 0, -1 });
    int32_t floorB = surfOf(model, rooms.roomB, { 0, 0, 1 });
    int32_t floorC = surfOf(model, rooms.roomC, { 0, 0, 1 });
    int32_t wallA = surfOf(model, rooms.roomA, { 1, 0, 0 });
    REQUIRE(floorA >= 0);
    REQUIRE(ceilingA >= 0);
    REQUIRE(floorB >= 0);
    REQUIRE(floorC >= 0);
    REQUIRE(wallA >= 0);

    std::set<int32_t> walls { floorA };
    rune::editorops::selectAdjacent(model, walls, rune::editorops::Adjacent::Walls);
    CHECK(walls.count(floorA) == 1);
    CHECK(walls.count(ceilingA) == 0);
    CHECK(walls.count(floorB) == 0);
    CHECK(walls.count(surfOf(model, rooms.roomA, { 0, 1, 0 })) == 1);
    CHECK(walls.count(surfOf(model, rooms.roomA, { 0, -1, 0 })) == 1);
    CHECK(walls.count(wallA) == 1);
    CHECK(surfOf(model, rooms.roomA, { -1, 0, 0 }) == -1);
    CHECK(walls.count(surfOf(model, rooms.roomB, { -1, 0, 0 })) == 1);
    CHECK(walls.count(surfOf(model, rooms.roomC, { 1, 0, 0 })) == 0);
    CHECK(ownersOf(model, walls) == std::set<const rune::UObject*> { rooms.roomA, rooms.roomB });

    std::set<int32_t> floors { floorA };
    rune::editorops::selectAdjacent(model, floors, rune::editorops::Adjacent::Floors);
    CHECK(floors == std::set<int32_t> { floorA, floorB });

    std::set<int32_t> floorsAndCeilings { floorA, surfOf(model, rooms.roomA, { 0, 1, 0 }) };
    rune::editorops::selectAdjacent(model, floorsAndCeilings, rune::editorops::Adjacent::Floors);
    CHECK(floorsAndCeilings.count(ceilingA) == 1);
    CHECK(floorsAndCeilings.count(ceilingB) == 1);
    CHECK(floorsAndCeilings.count(floorC) == 0);

    std::set<int32_t> all { floorA };
    rune::editorops::selectAdjacent(model, all, rune::editorops::Adjacent::All);
    CHECK(all.size() == surfCount(model, rooms.roomA) + surfCount(model, rooms.roomB));
    CHECK(ownersOf(model, all) == std::set<const rune::UObject*> { rooms.roomA, rooms.roomB });
}

TEST_CASE("adjacent slants and coplanars select only the matching connected surfaces", "[data]")
{
    Rooms rooms = makeRooms("SurfSelectSlantTest");
    const rune::UModel& model = *rooms.level->model;
    REQUIRE(surfCount(model, rooms.block) == 6);
    int32_t side = surfOf(model, rooms.block, { 0, 1, 0 });
    int32_t otherSide = surfOf(model, rooms.block, { 0, -1, 0 });
    REQUIRE(side >= 0);
    REQUIRE(otherSide >= 0);
    std::set<int32_t> slantStart;
    for (size_t i = 0; i < model.surfs.size(); i++) {
        float z = model.vectors[static_cast<size_t>(model.surfs[i].vNormal)].z;
        if (model.surfs[i].actor == rooms.block && z > 0.7f && z < 0.72f) {
            slantStart.insert(static_cast<int32_t>(i));
            break;
        }
    }
    REQUIRE(slantStart.size() == 1);

    std::set<int32_t> slants = slantStart;
    rune::editorops::selectAdjacent(model, slants, rune::editorops::Adjacent::Slants);
    CHECK(slants.size() == 4);
    CHECK(slants.count(side) == 0);
    CHECK(slants.count(otherSide) == 0);
    CHECK(ownersOf(model, slants) == std::set<const rune::UObject*> { rooms.block });

    std::set<int32_t> sideWalls { side };
    rune::editorops::selectAdjacent(model, sideWalls, rune::editorops::Adjacent::Walls);
    CHECK(sideWalls == std::set<int32_t> { side });

    std::set<int32_t> blockAll { side };
    rune::editorops::selectAdjacent(model, blockAll, rune::editorops::Adjacent::All);
    CHECK(blockAll.size() == 6);
    CHECK(ownersOf(model, blockAll) == std::set<const rune::UObject*> { rooms.block });

    int32_t floorA = surfOf(model, rooms.roomA, { 0, 0, 1 });
    int32_t floorB = surfOf(model, rooms.roomB, { 0, 0, 1 });
    int32_t floorC = surfOf(model, rooms.roomC, { 0, 0, 1 });
    std::set<int32_t> coplanars { floorA };
    rune::editorops::selectAdjacent(model, coplanars, rune::editorops::Adjacent::Coplanars);
    CHECK(coplanars == std::set<int32_t> { floorA, floorB });
    CHECK(coplanars.count(floorC) == 0);
}

TEST_CASE("matching group brush item and texture selections", "[data]")
{
    Rooms rooms = makeRooms("SurfSelectMatchingTest");
    rune::UModel& model = *rooms.level->model;
    int32_t floorA = surfOf(model, rooms.roomA, { 0, 0, 1 });
    int32_t ceilingA = surfOf(model, rooms.roomA, { 0, 0, -1 });
    int32_t floorB = surfOf(model, rooms.roomB, { 0, 0, 1 });
    int32_t ceilingB = surfOf(model, rooms.roomB, { 0, 0, -1 });
    REQUIRE(floorA >= 0);
    REQUIRE(ceilingB >= 0);

    std::set<int32_t> groups { floorA };
    rune::editorops::selectMatchingGroups(model, groups);
    CHECK(groups.size() == surfCount(model, rooms.roomA) + surfCount(model, rooms.roomC));
    CHECK(ownersOf(model, groups) == std::set<const rune::UObject*> { rooms.roomA, rooms.roomC });

    std::set<int32_t> brush { floorA };
    rune::editorops::selectMatchingBrush(model, brush);
    CHECK(brush.size() == surfCount(model, rooms.roomA));
    CHECK(ownersOf(model, brush) == std::set<const rune::UObject*> { rooms.roomA });

    std::set<int32_t> items { floorA };
    rune::editorops::selectMatchingItems(model, items);
    CHECK(items == std::set<int32_t> { floorA, ceilingA });

    std::set<int32_t> twoItems { floorA, floorB };
    rune::editorops::selectMatchingItems(model, twoItems);
    CHECK(twoItems == std::set<int32_t> { floorA, ceilingA, floorB, ceilingB });

    rune::UObject* brick = rune::objects::loadObject("Palettes.Misc.Crayon", nullptr);
    rune::objects::flushLoads();
    REQUIRE(brick != nullptr);
    model.surfs[static_cast<size_t>(floorA)].texture = brick;
    model.surfs[static_cast<size_t>(ceilingB)].texture = brick;
    std::set<int32_t> textures { floorA };
    rune::editorops::selectMatchingTexture(model, textures);
    CHECK(textures == std::set<int32_t> { floorA, ceilingB });
    CHECK(rune::editorops::surfsUsingTexture(model, brick) == std::set<int32_t> { floorA, ceilingB });
    std::set<int32_t> blank { ceilingA };
    rune::editorops::selectMatchingTexture(model, blank);
    CHECK(blank.size() == model.surfs.size() - 2);
    CHECK(blank.count(floorA) == 0);
}

TEST_CASE("select all reverse and memory combinations", "[data]")
{
    Rooms rooms = makeRooms("SurfSelectMemoryTest");
    const rune::UModel& model = *rooms.level->model;
    REQUIRE(model.surfs.size() > 6);
    std::set<int32_t> all;
    rune::editorops::selectAllSurfs(model, all);
    CHECK(all.size() == model.surfs.size());
    std::set<int32_t> reversed { 0, 2 };
    rune::editorops::selectReverse(model, reversed);
    CHECK(reversed.size() == model.surfs.size() - 2);
    CHECK(reversed.count(0) == 0);
    CHECK(reversed.count(1) == 1);
    CHECK(reversed.count(2) == 0);
    std::set<int32_t> memory { 1, 2, 3 };
    std::set<int32_t> orSet { 3, 4 };
    rune::editorops::combineWithMemory(orSet, memory, rune::editorops::MemoryOp::Or);
    CHECK(orSet == std::set<int32_t> { 1, 2, 3, 4 });
    std::set<int32_t> andSet { 3, 4 };
    rune::editorops::combineWithMemory(andSet, memory, rune::editorops::MemoryOp::And);
    CHECK(andSet == std::set<int32_t> { 3 });
    std::set<int32_t> xorSet { 3, 4 };
    rune::editorops::combineWithMemory(xorSet, memory, rune::editorops::MemoryOp::Xor);
    CHECK(xorSet == std::set<int32_t> { 1, 2, 4 });
}

TEST_CASE("textures report their group inside the package and their format", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::UObject* brick = rune::objects::loadObject("Palettes.Misc.Crayon", nullptr);
    rune::objects::flushLoads();
    REQUIRE(brick != nullptr);
    CHECK(rune::editorops::textureGroup(brick) == "Misc");
    rune::UTexture* texture = rune::cast<rune::UTexture>(brick);
    REQUIRE(texture != nullptr);
    CHECK(rune::editorops::textureFormatName(texture->format()) == "P8");
    CHECK(rune::editorops::textureFormatName(3) == "DXT1");
    rune::Linker* linker = rune::objects::loadPackage(rune::Name("Palettes"));
    REQUIRE(linker != nullptr);
    std::vector<rune::UObject*> textures;
    for (size_t i = 0; i < linker->file().exports().size(); i++) {
        rune::UObject* object = linker->object(static_cast<int32_t>(i + 1));
        if (object && object->cls && object->isA(rune::Name("Texture"))) {
            textures.push_back(object);
        }
    }
    REQUIRE(textures.size() > 1);
    std::vector<std::string> groups = rune::editorops::textureGroups(textures);
    CHECK(groups == std::vector<std::string> { "", "Blue", "Green", "Grey", "Misc", "Purple", "Realistic", "Red", "Yellow" });
}
