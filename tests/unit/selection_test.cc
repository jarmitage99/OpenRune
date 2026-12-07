#include "core/objects.h"
#include "engine/actor.h"
#include "engine/actor_selection.h"
#include "engine/csg.h"
#include "engine/editor_history.h"
#include "engine/props_engine.h"
#include "engine/resources.h"
#include "engine/t3d.h"
#include "engine/world.h"

#include <catch_amalgamated.hpp>

#include <cstdlib>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
    rune::UObject* spawn(const char* className, rune::ULevel* level, const rune::Vector& location)
    {
        rune::UObject* actor = rune::objects::newObject(rune::objects::findClass(className), level->outermost(), rune::Name(), rune::RF_Transactional);
        actor->loaded = true;
        rune::actor::Location(actor) = location;
        level->actors.push_back(actor);
        return actor;
    }

    rune::ULevel* emptyLevel(const char* packageName)
    {
        rune::engine::initialize(RUNE_GAME_DATA);
        rune::UObject* package = rune::objects::packageObject(rune::Name(packageName));
        rune::ULevel* level = rune::cast<rune::ULevel>(rune::objects::newObject(rune::csg::nativeClass("Level"), package, rune::Name("MyLevel"), 0));
        level->loaded = true;
        level->model = rune::cast<rune::UModel>(rune::objects::newObject(rune::csg::nativeClass("Model"), package, rune::Name(), 0));
        level->model->loaded = true;
        return level;
    }

    rune::UObject* brushActor(rune::ULevel* level, const rune::Vector& location)
    {
        rune::UObject* brush = spawn("Engine.Brush", level, location);
        rune::UModel* model = rune::cast<rune::UModel>(rune::objects::newObject(rune::csg::nativeClass("Model"), level->outermost(), rune::Name(), 0));
        model->loaded = true;
        model->polys = rune::cast<rune::UPolys>(rune::objects::newObject(rune::csg::nativeClass("Polys"), level->outermost(), rune::Name(), 0));
        model->polys->loaded = true;
        rune::csg::buildCube(*model->polys, 128.0f, 64.0f, 32.0f, nullptr);
        rune::csg::updateBounds(*model);
        rune::actor::Brush(brush) = model;
        rune::brush::CsgOper(brush) = rune::csg::CsgSubtract;
        return brush;
    }

    size_t countOf(const std::string& text, const std::string& needle)
    {
        size_t count = 0;
        for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1)) {
            count++;
        }
        return count;
    }
}

TEST_CASE("actors export as UnrealEd T3D text with changed properties and brush polygons", "[data]")
{
    rune::ULevel* level = emptyLevel("T3DExportTest");
    rune::UObject* light = spawn("Engine.Light", level, { 16.0f, -32.0f, 48.0f });
    rune::actor::LightBrightness(light) = 200;
    rune::actor::Tag(light) = rune::Name("Lamp");
    rune::UObject* brush = brushActor(level, { 0.0f, 0.0f, 0.0f });
    std::string text = rune::t3d::exportActors({ light, brush });
    CHECK(text.rfind("Begin Map\r\nBegin Actor Class=Light Name=" + light->name.str() + "\r\n", 0) == 0);
    CHECK(text.find("    LightBrightness=200\r\n") != std::string::npos);
    CHECK(text.find("    Tag=Lamp\r\n") != std::string::npos);
    CHECK(text.find("    Location=(X=16.000000,Y=-32.000000,Z=48.000000)\r\n") != std::string::npos);
    CHECK(text.find("LightRadius=") == std::string::npos);
    CHECK(text.find("Begin Actor Class=Brush Name=" + brush->name.str() + "\r\n") != std::string::npos);
    CHECK(text.find("    CsgOper=CSG_Subtract\r\n") != std::string::npos);
    CHECK(text.find("    Begin Brush Name=" + rune::actor::Brush(brush)->name.str() + "\r\n       Begin PolyList\r\n") != std::string::npos);
    CHECK(countOf(text, "Begin Polygon") == 6);
    CHECK(countOf(text, "End Actor\r\n") == 2);
    CHECK(text.size() > 10);
    CHECK(text.substr(text.size() - 9) == "End Map\r\n");
}

TEST_CASE("pasting T3D text creates new actors with the copied properties and brush", "[data]")
{
    rune::ULevel* level = emptyLevel("T3DPasteTest");
    rune::UObject* info = spawn("Engine.LevelInfo", level, {});
    rune::UObject* light = spawn("Engine.Light", level, { 16.0f, -32.0f, 48.0f });
    rune::actor::LightBrightness(light) = 200;
    rune::actor::Tag(light) = rune::Name("Lamp");
    rune::UObject* brush = brushActor(level, { 64.0f, 0.0f, 0.0f });
    rune::UModel* source = rune::cast<rune::UModel>(rune::actor::Brush(brush));
    std::string text = rune::t3d::exportActors({ info, light, brush });
    std::vector<rune::UObject*> pasted = rune::t3d::importActors(level, text, false);
    REQUIRE(pasted.size() == 2);
    CHECK(level->actors.size() == 5);
    rune::UObject* lightCopy = pasted[0];
    rune::UObject* brushCopy = pasted[1];
    CHECK(lightCopy != light);
    CHECK(lightCopy->name != light->name);
    CHECK(lightCopy->cls == light->cls);
    CHECK(rune::actor::LightBrightness(lightCopy) == 200);
    CHECK(rune::actor::Tag(lightCopy) == rune::Name("Lamp"));
    CHECK(rune::actor::Location(lightCopy).x == 16.0f);
    CHECK(rune::actor::Location(lightCopy).y == -32.0f);
    CHECK(rune::actor::Location(lightCopy).z == 48.0f);
    CHECK(rune::actor::Level(lightCopy) == info);
    CHECK(rune::brush::CsgOper(brushCopy) == rune::csg::CsgSubtract);
    rune::UModel* model = rune::cast<rune::UModel>(rune::actor::Brush(brushCopy));
    REQUIRE(model != nullptr);
    CHECK(model != source);
    REQUIRE(model->polys != nullptr);
    REQUIRE(model->polys->polys.size() == 6);
    for (size_t i = 0; i < 6; i++) {
        const rune::Poly& a = source->polys->polys[i];
        const rune::Poly& b = model->polys->polys[i];
        REQUIRE(a.vertices.size() == b.vertices.size());
        for (size_t v = 0; v < a.vertices.size(); v++) {
            CHECK(a.vertices[v].x == b.vertices[v].x);
            CHECK(a.vertices[v].y == b.vertices[v].y);
            CHECK(a.vertices[v].z == b.vertices[v].z);
        }
    }
    CHECK(model->bounds.max.x == 64.0f);
}

TEST_CASE("pasted actor references point at pasted copies or at the existing actors", "[data]")
{
    rune::ULevel* level = emptyLevel("T3DReferenceTest");
    spawn("Engine.LevelInfo", level, {});
    rune::UObject* owner = spawn("Engine.Light", level, { 0.0f, 0.0f, 0.0f });
    rune::UObject* owned = spawn("Engine.Light", level, { 32.0f, 0.0f, 0.0f });
    rune::actor::Owner(owned) = owner;
    std::vector<rune::UObject*> both = rune::t3d::importActors(level, rune::t3d::exportActors({ owner, owned }), false);
    REQUIRE(both.size() == 2);
    CHECK(rune::actor::Owner(both[1]) == both[0]);
    std::vector<rune::UObject*> single = rune::t3d::importActors(level, rune::t3d::exportActors({ owned }), false);
    REQUIRE(single.size() == 1);
    CHECK(rune::actor::Owner(single[0]) == owner);
}

TEST_CASE("a whole level exports to T3D and imports into a new level with the same actors", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
    rune::objects::setEditorMode(true);
    rune::Linker* linker = rune::objects::loadPackage(rune::Name("RagnarVillage2"));
    REQUIRE(linker != nullptr);
    rune::ULevel* source = rune::cast<rune::ULevel>(linker->object(linker->findExport(rune::Name("MyLevel"), rune::Name("Level"), "*")));
    rune::objects::ensureLoaded(source);
    rune::objects::flushLoads();
    std::vector<rune::UObject*> originals;
    for (rune::UObject* actor : source->actors) {
        if (actor) {
            rune::objects::ensureLoaded(actor);
            originals.push_back(actor);
        }
    }
    rune::objects::flushLoads();
    std::string text = rune::t3d::exportActors(originals);
    CHECK(text.find("\n    Name=") == std::string::npos);
    rune::ULevel* target = emptyLevel("T3DLevelImport");
    std::vector<rune::UObject*> imported = rune::t3d::importActors(target, text, true);
    REQUIRE(imported.size() == originals.size());
    REQUIRE(target->actors.size() == originals.size());
    std::unordered_map<rune::UObject*, rune::UObject*> copies;
    for (size_t i = 0; i < originals.size(); i++) {
        copies[originals[i]] = target->actors[i];
    }
    CHECK(target->actors[0]->cls->name == rune::Name("LevelInfo"));
    CHECK(target->actors[1]->cls->name == rune::Name("Brush"));
    size_t brushes = 0;
    size_t mismatches = 0;
    std::string report;
    for (size_t i = 0; i < originals.size(); i++) {
        rune::UObject* original = originals[i];
        rune::UObject* copy = target->actors[i];
        REQUIRE(copy->cls == original->cls);
        for (rune::UProperty* property : original->cls->fieldOrder()) {
            if (property->name == rune::Name("Name") || property->name == rune::Name("Level") || property->name == rune::Name("XLevel") || property->name == rune::Name("Region") || property->name == rune::Name("Brush")) {
                continue;
            }
            if ((property->propertyFlags & (rune::CPF_Transient | rune::CPF_Native)) && property->category.none()) {
                continue;
            }
            if (property->type == rune::PropType::Array || property->type == rune::PropType::Map || property->type == rune::PropType::FixedArray || property->type == rune::PropType::Pointer) {
                continue;
            }
            for (int32_t index = 0; index < property->arrayDim; index++) {
                size_t at = property->offset + static_cast<size_t>(index) * property->elementSize();
                if (property->type == rune::PropType::Object) {
                    rune::UObject* before = *reinterpret_cast<rune::UObject**>(original->data + at);
                    rune::UObject* after = *reinterpret_cast<rune::UObject**>(copy->data + at);
                    auto mapped = copies.find(before);
                    rune::UObject* expected = mapped != copies.end() ? mapped->second : before;
                    if (expected != after) {
                        mismatches++;
                        report += original->name.str() + "." + property->name.str() + "\n";
                    }
                    continue;
                }
                if (property->toText(original->data + at) != property->toText(copy->data + at)) {
                    mismatches++;
                    report += original->name.str() + "." + property->name.str() + " " + property->toText(original->data + at) + " vs " + property->toText(copy->data + at) + "\n";
                }
            }
        }
        rune::UModel* originalBrush = rune::cast<rune::UModel>(rune::actor::Brush(original));
        if (originalBrush && originalBrush->polys) {
            rune::UModel* copyBrush = rune::cast<rune::UModel>(rune::actor::Brush(copy));
            REQUIRE(copyBrush != nullptr);
            REQUIRE(copyBrush->polys != nullptr);
            CHECK(copyBrush->polys->polys.size() == originalBrush->polys->polys.size());
            brushes++;
        }
    }
    INFO(report.substr(0, 4000));
    CHECK(mismatches == 0);
    CHECK(brushes > 100);
    rune::objects::unloadPackage(rune::Name("RagnarVillage2"));
    rune::objects::setEditorMode(false);
}

TEST_CASE("selection helpers pick actors by class, box, inversion and hidden state", "[data]")
{
    rune::ULevel* level = emptyLevel("SelectionHelpersTest");
    rune::UObject* builder = brushActor(level, { 0.0f, 0.0f, 0.0f });
    rune::UObject* a = spawn("Engine.Light", level, { 0.0f, 0.0f, 0.0f });
    rune::UObject* b = spawn("Engine.Light", level, { 100.0f, 50.0f, 500.0f });
    rune::UObject* c = spawn("Engine.PlayerStart", level, { 300.0f, 0.0f, 0.0f });
    rune::UObject* d = spawn("Engine.Light", level, { -200.0f, 0.0f, 0.0f });
    rune::actor::bHiddenEd(d) = 1;
    std::vector<rune::UObject*> actors = { builder, a, b, c, d };
    CHECK(rune::actorselect::ofClass(actors, a->cls) == std::vector<rune::UObject*> { a, b });
    CHECK(rune::actorselect::visible(actors) == std::vector<rune::UObject*> { builder, a, b, c });
    CHECK(rune::actorselect::inBox(actors, 0, 1, 150.0f, 60.0f, 50.0f, -10.0f) == std::vector<rune::UObject*> { b });
    CHECK(rune::actorselect::inBox(actors, 0, 2, -300.0f, -10.0f, 400.0f, 10.0f) == std::vector<rune::UObject*> { builder, a, c });
    CHECK(rune::actorselect::inverted(actors, { a }, builder) == std::vector<rune::UObject*> { b, c });
    CHECK(rune::actorselect::toUnhide(actors) == std::vector<rune::UObject*> { d });
    CHECK(rune::actorselect::commonClass({ a, b }) == a->cls);
    CHECK(rune::actorselect::commonClass({ a, c })->name == rune::Name("Actor"));
    CHECK(rune::actorselect::commonClass({ c, b, builder })->name == rune::Name("Actor"));
}

TEST_CASE("editing a property on several actors shows the common value and undoes in one step", "[data]")
{
    rune::ULevel* level = emptyLevel("MultiEditTest");
    rune::UObject* a = spawn("Engine.Light", level, {});
    rune::UObject* b = spawn("Engine.Light", level, {});
    rune::actor::LightBrightness(a) = 10;
    rune::actor::LightBrightness(b) = 20;
    rune::UProperty* property = a->cls->findProperty(rune::Name("LightBrightness"));
    REQUIRE(property != nullptr);
    std::string text = "unset";
    CHECK_FALSE(rune::actorselect::commonText({ a, b }, property, 0, text));
    CHECK(text.empty());
    rune::EditorHistory history;
    history.begin(level, { a, b }, "Set LightBrightness");
    CHECK(rune::actorselect::setText({ a, b }, property, 0, "77"));
    history.commit();
    CHECK(rune::actor::LightBrightness(a) == 77);
    CHECK(rune::actor::LightBrightness(b) == 77);
    CHECK(rune::actorselect::commonText({ a, b }, property, 0, text));
    CHECK(text == "77");
    REQUIRE(history.undo());
    CHECK(rune::actor::LightBrightness(a) == 10);
    CHECK(rune::actor::LightBrightness(b) == 20);
    CHECK(history.undoCount() == 0);
}

TEST_CASE("z clipping keeps the part of a segment inside the slab")
{
    rune::Vector a { 0.0f, 0.0f, -100.0f };
    rune::Vector b { 100.0f, 0.0f, 100.0f };
    REQUIRE(rune::actorselect::clipZ(a, b, 0.0f, 50.0f));
    CHECK(a.x == 50.0f);
    CHECK(a.z == 0.0f);
    CHECK(b.x == 75.0f);
    CHECK(b.z == 50.0f);
    rune::Vector c { 0.0f, 0.0f, 60.0f };
    rune::Vector d { 10.0f, 0.0f, 90.0f };
    CHECK_FALSE(rune::actorselect::clipZ(c, d, 0.0f, 50.0f));
    rune::Vector e { 0.0f, 5.0f, 10.0f };
    rune::Vector f { 0.0f, 9.0f, 10.0f };
    REQUIRE(rune::actorselect::clipZ(e, f, 0.0f, 50.0f));
    CHECK(e.y == 5.0f);
    CHECK(f.y == 9.0f);
}

TEST_CASE("gizmo rotation axes convert back to the actor rotator")
{
    const rune::Rotator rotations[] = { { 0, 0, 0 }, { 4096, 8192, 0 }, { -3000, 30000, 2000 }, { 0, -16384, -8000 }, { 12000, 100, 30000 } };
    for (const rune::Rotator& rotation : rotations) {
        rune::Rotator back = rune::actorselect::rotatorFromAxes(rune::rotationAxes(rotation));
        CHECK(std::abs(back.pitch - rotation.pitch) <= 1);
        CHECK(std::abs(back.yaw - rotation.yaw) <= 1);
        CHECK(std::abs(back.roll - rotation.roll) <= 1);
    }
    CHECK(rune::actorselect::rotationDelta({ 0, 65000, 0 }, { 0, 100, 0 }) == rune::Rotator { 0, 636, 0 });
    CHECK(rune::actorselect::rotationDelta({ 0, 0, 0 }, { 0, 40000, 0 }) == rune::Rotator { 0, -25536, 0 });
    CHECK(rune::actorselect::rotationDelta({ 100, 0, -50 }, { 300, 0, 50 }) == rune::Rotator { 200, 0, 100 });
}
