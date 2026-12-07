#include "core/objects.h"
#include "engine/net.h"
#include "engine/net_socket.h"
#include "engine/resources.h"
#include "engine/world.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>

#include <unistd.h>

namespace {
    rune::UObject* firstActor(rune::World& world, const char* className)
    {
        for (rune::UObject* a : world.actors) {
            if (a && !a->destroyed && a->isA(rune::Name(className))) {
                return a;
            }
        }
        return nullptr;
    }

    void drain(rune::net::Socket& socket, size_t& replies, size_t& replyBytes, size_t& largest)
    {
        char buffer[4096];
        rune::net::Address from;
        int64_t count = socket.receiveFrom(buffer, sizeof(buffer), from);
        while (count > 0) {
            replies++;
            replyBytes += static_cast<size_t>(count);
            largest = std::max(largest, static_cast<size_t>(count));
            count = socket.receiveFrom(buffer, sizeof(buffer), from);
        }
    }
}

TEST_CASE("the query port stops answering an address that asks for more than its reply allowance", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    {
        rune::World world;
        world.netMode = rune::NM_DedicatedServer;
        world.netPort = static_cast<int32_t>(20000 + (getpid() % 2000) * 2);
        REQUIRE(world.loadMap("DM-Hel?game=RuneI.RuneMultiPlayer"));
        world.spawnServerActors({ "IpServer.UdpServerQuery" });
        rune::UObject* query = firstActor(world, "UdpServerQuery");
        REQUIRE(query != nullptr);
        int32_t queryPort = *reinterpret_cast<int32_t*>(query->propertyAddress(rune::Name("Port")));
        REQUIRE(queryPort > 0);
        rune::net::Socket client;
        REQUIRE(client.open(rune::net::Socket::Kind::Udp));
        REQUIRE(client.bind(0));
        rune::net::Address target { 0x7f000001, static_cast<uint16_t>(queryPort) };
        auto started = std::chrono::steady_clock::now();
        size_t replies = 0;
        size_t replyBytes = 0;
        size_t largest = 0;
        const size_t queries = 400;
        for (size_t i = 0; i < queries; i++) {
            std::string request = "\\status\\";
            client.sendTo(request.data(), request.size(), target);
            if (i % 20 == 19) {
                world.tick(0.02f);
            }
            drain(client, replies, replyBytes, largest);
        }
        world.tick(0.02f);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        drain(client, replies, replyBytes, largest);
        double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        REQUIRE(largest > 0);
        CHECK(replyBytes > 8000);
        CHECK(static_cast<double>(replyBytes) <= 16384.0 + 4096.0 * elapsed + static_cast<double>(largest));
        CHECK(replies < queries);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}
