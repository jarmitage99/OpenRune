#include "compiler/exporter.h"
#include "core/objects.h"
#include "engine/world.h"

#include <catch_amalgamated.hpp>

#include <string>

TEST_CASE("exported string defaults escape backslashes so they import unchanged", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::UClass* setup = rune::objects::findClass("UBrowser.UBrowserIRCSetupClient");
    REQUIRE(setup != nullptr);
    rune::UClass* parent = setup->superClass();
    std::string text = rune::compiler::exportProperties(setup, setup->defaultObject->data, parent, parent->defaultObject->data, 4);
    CHECK(text.find("     WarningText=\"The Chat facility will connect you to the Internet Relay Chat (IRC) network.\\\\n\\\\nEpic Games") != std::string::npos);
}

TEST_CASE("finding an object by path skips same named objects of another class", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    REQUIRE(rune::objects::loadPackage(rune::Name("RuneFX")) != nullptr);
    rune::UClass* texture = rune::objects::findClass("Engine.Texture");
    rune::UClass* palette = rune::objects::findClass("Engine.Palette");
    REQUIRE(texture != nullptr);
    REQUIRE(palette != nullptr);
    rune::UObject* found = rune::objects::findObject("RuneFX.Flame", texture);
    REQUIRE(found != nullptr);
    CHECK(found->isA(texture));
    CHECK(found->pathName() == "RuneFX.Flame");
    rune::UObject* other = rune::objects::findObject("RuneFX.Flame", palette);
    REQUIRE(other != nullptr);
    CHECK(other->isA(palette));
    CHECK(other != found);
}
