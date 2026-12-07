#include "core/objects.h"
#include "editor/log_capture.h"
#include "engine/actor.h"
#include "engine/actor_search.h"
#include "engine/csg.h"
#include "engine/map_check.h"
#include "engine/property_edit.h"
#include "engine/props_engine.h"
#include "engine/resources.h"
#include "engine/world.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace {
    struct CheckRoom {
        rune::UObject* package = nullptr;
        rune::ULevel* level = nullptr;
        rune::UObject* builder = nullptr;
    };

    rune::UObject* spawn(CheckRoom& room, const char* className, const rune::Vector& location)
    {
        rune::UObject* actor = rune::objects::newObject(rune::objects::findClass(className), room.package, rune::Name(), 0);
        actor->loaded = true;
        rune::actor::Location(actor) = location;
        room.level->actors.push_back(actor);
        return actor;
    }

    CheckRoom makeCheckRoom(const char* packageName)
    {
        rune::engine::initialize(RUNE_GAME_DATA);
        CheckRoom room;
        room.package = rune::objects::packageObject(rune::Name(packageName));
        room.level = rune::cast<rune::ULevel>(rune::objects::newObject(rune::csg::nativeClass("Level"), room.package, rune::Name(), 0));
        room.level->model = rune::cast<rune::UModel>(rune::objects::newObject(rune::csg::nativeClass("Model"), room.package, rune::Name(), 0));
        spawn(room, "Engine.LevelInfo", {});
        room.builder = spawn(room, "Engine.Brush", {});
        rune::UModel* builderModel = rune::cast<rune::UModel>(rune::objects::newObject(rune::csg::nativeClass("Model"), room.package, rune::Name(), 0));
        builderModel->polys = rune::cast<rune::UPolys>(rune::objects::newObject(rune::csg::nativeClass("Polys"), room.package, rune::Name(), 0));
        rune::actor::Brush(room.builder) = builderModel;
        rune::brush::CsgOper(room.builder) = rune::csg::CsgActive;
        rune::csg::buildCube(*builderModel->polys, 512.0f, 512.0f, 256.0f, nullptr);
        rune::csg::addBrush(room.level, room.builder, rune::csg::CsgSubtract);
        return room;
    }

    std::vector<rune::mapcheck::Issue> issuesFor(const std::vector<rune::mapcheck::Issue>& issues, rune::UObject* actor)
    {
        std::vector<rune::mapcheck::Issue> result;
        for (const rune::mapcheck::Issue& issue : issues) {
            if (issue.actor == actor) {
                result.push_back(issue);
            }
        }
        return result;
    }

    bool mentions(const std::vector<rune::mapcheck::Issue>& issues, rune::UObject* actor, const std::string& text)
    {
        for (const rune::mapcheck::Issue& issue : issuesFor(issues, actor)) {
            if (issue.message.find(text) != std::string::npos) {
                return true;
            }
        }
        return false;
    }
}

TEST_CASE("map check reports a level without a PlayerStart as an error", "[data]")
{
    CheckRoom room = makeCheckRoom("MapCheckStartTest");
    rune::csg::rebuild(room.level);
    std::vector<rune::mapcheck::Issue> issues = rune::mapcheck::check(room.level);
    REQUIRE(mentions(issues, nullptr, "No PlayerStart"));
    CHECK(issuesFor(issues, nullptr).front().severity == rune::mapcheck::Severity::Error);
    spawn(room, "Engine.PlayerStart", { 0.0f, 0.0f, 0.0f });
    CHECK(rune::mapcheck::check(room.level).empty());
}

TEST_CASE("map check reports an Event that matches no Tag until an actor carries that Tag", "[data]")
{
    CheckRoom room = makeCheckRoom("MapCheckEventTest");
    spawn(room, "Engine.PlayerStart", {});
    rune::UObject* trigger = spawn(room, "Engine.Trigger", { 64.0f, 0.0f, 0.0f });
    rune::actor::Event(trigger) = rune::Name("OpenVault");
    rune::csg::rebuild(room.level);
    std::vector<rune::mapcheck::Issue> issues = rune::mapcheck::check(room.level);
    REQUIRE(issuesFor(issues, trigger).size() == 1);
    CHECK(issuesFor(issues, trigger)[0].message == "Event OpenVault matches the Tag of no actor");
    CHECK(issuesFor(issues, trigger)[0].severity == rune::mapcheck::Severity::Warning);
    rune::UObject* target = spawn(room, "Engine.Light", { -64.0f, 0.0f, 0.0f });
    rune::actor::Tag(target) = rune::Name("OpenVault");
    CHECK(issuesFor(rune::mapcheck::check(room.level), trigger).empty());
}

TEST_CASE("map check finds actors in solid space, empty brushes, dead lights, zone infos sharing a zone and untouchable triggers", "[data]")
{
    CheckRoom room = makeCheckRoom("MapCheckActorsTest");
    spawn(room, "Engine.PlayerStart", {});
    rune::UObject* inside = spawn(room, "Engine.Light", { 0.0f, 0.0f, 32.0f });
    rune::actor::LightType(inside) = 1;
    rune::actor::LightBrightness(inside) = 64;
    rune::actor::LightRadius(inside) = 16;
    rune::UObject* outside = spawn(room, "Engine.PlayerStart", { 4000.0f, 0.0f, 0.0f });
    rune::UObject* dark = spawn(room, "Engine.Light", { 32.0f, 0.0f, 0.0f });
    rune::actor::LightType(dark) = 1;
    rune::actor::LightBrightness(dark) = 0;
    rune::actor::LightRadius(dark) = 16;
    rune::UObject* zone = spawn(room, "Engine.ZoneInfo", { 0.0f, 32.0f, 0.0f });
    rune::UObject* sameZone = spawn(room, "Engine.ZoneInfo", { 0.0f, 64.0f, 0.0f });
    rune::UObject* trigger = spawn(room, "Engine.Trigger", { 0.0f, -32.0f, 0.0f });
    rune::actor::bCollideActors(trigger) = 0;
    rune::actor::Tag(trigger) = rune::Name("Relay");
    rune::csg::rebuild(room.level);
    rune::UObject* empty = spawn(room, "Engine.Brush", {});
    rune::UModel* emptyModel = rune::cast<rune::UModel>(rune::objects::newObject(rune::csg::nativeClass("Model"), room.package, rune::Name(), 0));
    emptyModel->polys = rune::cast<rune::UPolys>(rune::objects::newObject(rune::csg::nativeClass("Polys"), room.package, rune::Name(), 0));
    rune::actor::Brush(empty) = emptyModel;
    rune::brush::CsgOper(empty) = rune::csg::CsgAdd;
    std::vector<rune::mapcheck::Issue> issues = rune::mapcheck::check(room.level);
    CHECK(issuesFor(issues, inside).empty());
    CHECK(mentions(issues, outside, "outside the world"));
    CHECK(mentions(issues, dark, "LightBrightness is 0"));
    CHECK(issuesFor(issues, zone).empty());
    CHECK(mentions(issues, sameZone, "ZoneInfo has no effect"));
    CHECK(mentions(issues, trigger, "can never fire"));
    CHECK(mentions(issues, empty, "Brush has no polygons"));
    CHECK(issuesFor(issues, empty)[0].severity == rune::mapcheck::Severity::Error);
    CHECK(issuesFor(issues, room.builder).empty());
    CHECK(issuesFor(issues, room.level->actors[0]).empty());
    rune::UObject* relay = spawn(room, "Engine.Light", { 0.0f, 0.0f, -32.0f });
    rune::actor::Event(relay) = rune::Name("Relay");
    CHECK(issuesFor(rune::mapcheck::check(room.level), trigger).empty());
}

TEST_CASE("map check reports duplicate actor names and abstract actor classes", "[data]")
{
    CheckRoom room = makeCheckRoom("MapCheckNamesTest");
    spawn(room, "Engine.PlayerStart", {});
    rune::UObject* first = spawn(room, "Engine.Light", {});
    rune::UObject* second = spawn(room, "Engine.Light", { 16.0f, 0.0f, 0.0f });
    second->name = first->name;
    rune::UClass* info = rune::objects::findClass("Engine.Info");
    REQUIRE((info->classFlags & rune::CLASS_Abstract) != 0);
    rune::UObject* abstract = spawn(room, "Engine.Info", { 0.0f, 16.0f, 0.0f });
    rune::csg::rebuild(room.level);
    std::vector<rune::mapcheck::Issue> issues = rune::mapcheck::check(room.level);
    CHECK(issuesFor(issues, first).empty());
    CHECK(mentions(issues, second, "is used by more than one actor"));
    CHECK(mentions(issues, abstract, "Info is abstract"));
}

TEST_CASE("actor search matches name, class, tag and event and find next cycles through matches", "[data]")
{
    CheckRoom room = makeCheckRoom("ActorSearchTest");
    rune::UObject* lamp = spawn(room, "Engine.Light", {});
    rune::UObject* door = spawn(room, "Engine.Trigger", {});
    rune::UObject* bell = spawn(room, "Engine.Light", {});
    rune::actor::Tag(lamp) = rune::Name("HallLamp");
    rune::actor::Event(door) = rune::Name("OpenHall");
    rune::actor::Tag(bell) = rune::Name("Bell");
    std::vector<rune::UObject*> actors = { lamp, door, bell };
    CHECK(rune::actorsearch::find(actors, { "", "light", "", "" }) == std::vector<rune::UObject*> { lamp, bell });
    CHECK(rune::actorsearch::find(actors, { "", "", "hall", "" }) == std::vector<rune::UObject*> { lamp });
    CHECK(rune::actorsearch::find(actors, { "", "", "", "HALL" }) == std::vector<rune::UObject*> { door });
    CHECK(rune::actorsearch::find(actors, { door->name.str(), "", "", "" }) == std::vector<rune::UObject*> { door });
    CHECK(rune::actorsearch::find(actors, { "", "Light", "Bell", "" }) == std::vector<rune::UObject*> { bell });
    CHECK(rune::actorsearch::find(actors, { "", "Trigger", "Bell", "" }).empty());
    rune::actorsearch::Query lights { "", "Light", "", "" };
    CHECK(rune::actorsearch::findNext(actors, lights, nullptr) == lamp);
    CHECK(rune::actorsearch::findNext(actors, lights, lamp) == bell);
    CHECK(rune::actorsearch::findNext(actors, lights, bell) == lamp);
    CHECK(rune::actorsearch::findNext(actors, lights, door) == bell);
    CHECK(rune::actorsearch::findNext(actors, { "", "Mover", "", "" }, lamp) == nullptr);
}

TEST_CASE("the log capture records lines written to stderr until it stops")
{
    rune::editor::LogCapture capture;
    REQUIRE(capture.start());
    std::fprintf(stderr, "log capture marker one\npartial");
    std::fprintf(stderr, " line\n");
    std::vector<std::string> lines;
    for (int attempt = 0; attempt < 200; attempt++) {
        lines = capture.lines();
        if (lines.size() >= 2) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(lines == std::vector<std::string> { "log capture marker one", "partial line" });
    capture.stop();
    std::fprintf(stderr, "after the capture\n");
    capture.add("> command");
    CHECK(capture.lines() == std::vector<std::string> { "log capture marker one", "partial line", "> command" });
    capture.clear();
    CHECK(capture.lines().empty());
}
