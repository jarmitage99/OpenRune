#include "core/objects.h"
#include "core/vm.h"
#include "engine/actor.h"
#include "engine/console.h"
#include "engine/net.h"
#include "engine/world.h"

#include <catch_amalgamated.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {
    const char* const TestInfoClass = "RuneI.Keg";
    const char* const TestInfoName = "Keg";

    struct SentMessage {
        uint32_t connection = 0;
        std::vector<uint8_t> data;
    };

    class RecordingTransport : public rune::net::Transport {
    public:
        void send(uint32_t connection, const std::vector<uint8_t>& data) override
        {
            sent.push_back({ connection, data });
        }

        void close(uint32_t connection) override
        {
            closed.push_back(connection);
        }

        std::vector<rune::net::Event> poll() override
        {
            std::vector<rune::net::Event> result;
            result.swap(pending);
            return result;
        }

        std::string address(uint32_t) override
        {
            return "10.1.2.3:4567";
        }

        int ping(uint32_t) override
        {
            return 42;
        }

        int loss(uint32_t) override
        {
            return 7;
        }

        void connect(uint32_t connection)
        {
            rune::net::Event event;
            event.kind = rune::net::Event::Kind::Connected;
            event.connection = connection;
            pending.push_back(event);
        }

        void disconnect(uint32_t connection)
        {
            rune::net::Event event;
            event.kind = rune::net::Event::Kind::Disconnected;
            event.connection = connection;
            pending.push_back(event);
        }

        void receive(uint32_t connection, std::vector<uint8_t> data)
        {
            rune::net::Event event;
            event.kind = rune::net::Event::Kind::Message;
            event.connection = connection;
            event.data = std::move(data);
            pending.push_back(event);
        }

        std::vector<SentMessage> sent;
        std::vector<uint32_t> closed;
        std::vector<rune::net::Event> pending;
    };

    std::vector<uint8_t> joinMessage(const std::string& options)
    {
        std::vector<uint8_t> message { 3, static_cast<uint8_t>(options.size()) };
        message.insert(message.end(), options.begin(), options.end());
        return message;
    }

    struct Peer {
        explicit Peer(uint32_t id)
            : connection(id)
        {
        }

        void say(RecordingTransport& transport, std::vector<uint8_t> message)
        {
            REQUIRE(endpoint.queueReliable(std::move(message)));
            flush(transport);
        }

        void flush(RecordingTransport& transport)
        {
            time += 0.05;
            endpoint.update(time, 0.05, 1000000);
            for (std::vector<uint8_t>& packet : endpoint.flush()) {
                transport.receive(connection, std::move(packet));
            }
        }

        std::vector<rune::net::Endpoint::Received> collect(RecordingTransport& transport)
        {
            std::vector<rune::net::Endpoint::Received> packets;
            for (; consumed < transport.sent.size(); consumed++) {
                const SentMessage& sent = transport.sent[consumed];
                if (sent.connection != connection) {
                    continue;
                }
                largest = std::max(largest, sent.data.size());
                rune::net::Endpoint::Received received;
                REQUIRE(endpoint.receive(sent.data.data(), sent.data.size(), received));
                messages.insert(messages.end(), received.messages.begin(), received.messages.end());
                packets.push_back(std::move(received));
            }
            return packets;
        }

        void acceptAll(const std::vector<rune::net::Endpoint::Received>& packets)
        {
            for (const rune::net::Endpoint::Received& packet : packets) {
                if (packet.fresh) {
                    endpoint.accept(packet.sequence);
                    items.insert(items.end(), packet.items.begin(), packet.items.end());
                }
            }
        }

        uint32_t connection;
        rune::net::Endpoint endpoint;
        double time = 0;
        size_t consumed = 0;
        size_t largest = 0;
        std::vector<std::vector<uint8_t>> messages;
        std::vector<std::vector<uint8_t>> items;
    };

    std::vector<rune::UObject*> playerPawns(rune::World& world)
    {
        std::vector<rune::UObject*> pawns;
        for (rune::UObject* a : world.actors) {
            if (a && !a->destroyed && rune::isPlayerPawn(a)) {
                pawns.push_back(a);
            }
        }
        return pawns;
    }

    size_t countType(const std::vector<std::vector<uint8_t>>& messages, uint8_t type)
    {
        size_t count = 0;
        for (const std::vector<uint8_t>& message : messages) {
            if (!message.empty() && message[0] == type) {
                count++;
            }
        }
        return count;
    }
}

TEST_CASE("packets use little endian fields and seven bit variable length integers")
{
    rune::net::Packet packet;
    packet.u8(7);
    packet.varint(300);
    packet.i32(-2);
    packet.f32(1.0f);
    packet.str("ab");
    std::vector<uint8_t> expected { 7, 0xAC, 0x02, 0xFE, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x80, 0x3F, 2, 'a', 'b' };
    REQUIRE(packet.data == expected);

    rune::net::PacketReader reader(packet.data.data(), packet.data.size());
    CHECK(reader.u8() == 7);
    CHECK(reader.varint() == 300);
    CHECK(reader.i32() == -2);
    CHECK(reader.f32() == 1.0f);
    CHECK(reader.str() == "ab");
    CHECK(reader.atEnd());
    CHECK_FALSE(reader.failed);
}

TEST_CASE("reading past the end of a packet fails instead of returning stale bytes")
{
    std::vector<uint8_t> truncated { 5, 'a', 'b' };
    rune::net::PacketReader text(truncated.data(), truncated.size());
    CHECK(text.str().empty());
    CHECK(text.failed);

    std::vector<uint8_t> shortInt { 1, 2, 3 };
    rune::net::PacketReader number(shortInt.data(), shortInt.size());
    CHECK(number.i32() == 0);
    CHECK(number.failed);

    std::vector<uint8_t> endless { 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 };
    rune::net::PacketReader varint(endless.data(), endless.size());
    CHECK(varint.varint() == 0);
    CHECK(varint.failed);
}

TEST_CASE("server welcomes a client, logs it in on join and removes its pawn on disconnect", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    RecordingTransport transport;
    {
        rune::World world;
        world.netMode = rune::NM_DedicatedServer;
        rune::net::Driver driver(transport, true);
        driver.setWorld(&world);
        REQUIRE(world.loadMap("DM-Hel?game=RuneI.RuneMultiPlayer"));
        CHECK(world.player() == nullptr);
        CHECK(playerPawns(world).empty());
        CHECK(*world.levelInfo->propertyAddress(rune::Name("NetMode")) == 1);

        Peer peer(9);
        transport.connect(9);
        peer.say(transport, { 1, 2 });
        world.tick(0.05f);
        driver.tick(0.05f);
        peer.acceptAll(peer.collect(transport));
        REQUIRE(peer.messages.size() == 1);
        std::vector<uint8_t> welcome { 2, 6, 'D', 'M', '-', 'H', 'e', 'l' };
        CHECK(peer.messages[0] == welcome);
        CHECK(peer.items.empty());

        peer.say(transport, joinMessage("?Name=Tester"));
        world.tick(0.05f);
        driver.tick(0.05f);
        peer.acceptAll(peer.collect(transport));
        std::vector<rune::UObject*> pawns = playerPawns(world);
        REQUIRE(pawns.size() == 1);
        rune::UObject* pawn = pawns[0];
        CHECK(rune::playerreplicationinfo::PlayerName(rune::pawn::PlayerReplicationInfo(pawn)) == "Tester");
        CHECK(rune::actor::Role(pawn) == 4);
        CHECK(rune::actor::RemoteRole(pawn) == 3);
        REQUIRE(rune::playerpawn::Player(pawn) != nullptr);
        CHECK(rune::playerpawn::Player(pawn)->cls->name == rune::Name("NetConnection"));
        CHECK(driver.playerAddress(pawn) == "10.1.2.3:4567");
        CHECK(rune::console::execute(pawn, "GETPING") == "42");
        CHECK(rune::console::execute(pawn, "GETLOSS") == "7");
        CHECK(countType(peer.messages, 6) > 0);
        CHECK(countType(peer.messages, 4) == 0);

        transport.disconnect(9);
        world.tick(0.05f);
        driver.tick(0.05f);
        CHECK(playerPawns(world).empty());
        CHECK(driver.connectionCount() == 0);
        driver.setWorld(nullptr);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}

TEST_CASE("server rejects a client that speaks another protocol version", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    RecordingTransport transport;
    {
        rune::World world;
        world.netMode = rune::NM_DedicatedServer;
        rune::net::Driver driver(transport, true);
        driver.setWorld(&world);
        REQUIRE(world.loadMap("DM-Hel?game=RuneI.RuneMultiPlayer"));
        Peer peer(4);
        transport.connect(4);
        peer.say(transport, { 1, 99 });
        peer.say(transport, joinMessage("?Name=Intruder"));
        world.tick(0.05f);
        driver.tick(0.05f);
        peer.collect(transport);
        REQUIRE(peer.messages.size() == 1);
        CHECK(peer.messages[0][0] == 4);
        CHECK(std::string(peer.messages[0].begin() + 2, peer.messages[0].end()) == "Incompatible game version");
        CHECK(playerPawns(world).empty());
        driver.setWorld(nullptr);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}

TEST_CASE("client level keeps only static actors and runs no game", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    RecordingTransport transport;
    {
        rune::World world;
        world.netMode = rune::NM_Client;
        rune::net::Driver driver(transport, false);
        driver.setWorld(&world);
        REQUIRE(world.loadMap("DM-Hel"));
        CHECK(world.gameInfo == nullptr);
        CHECK(world.player() == nullptr);
        CHECK(*world.levelInfo->propertyAddress(rune::Name("NetMode")) == 3);
        size_t movable = 0;
        size_t authoritative = 0;
        for (size_t i = 2; i < world.actors.size(); i++) {
            rune::UObject* a = world.actors[i];
            if (!a || a->destroyed) {
                continue;
            }
            if (!rune::actor::bStatic(a) && !rune::actor::bNoDelete(a)) {
                movable++;
            }
            if (rune::actor::Role(a) == 4 && rune::actor::RemoteRole(a) != 0) {
                authoritative++;
            }
        }
        CHECK(world.actors.size() > 50);
        CHECK(movable == 0);
        CHECK(authoritative == 0);
        driver.setWorld(nullptr);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}

namespace {
    std::map<uint32_t, std::string> definitions(const Peer& peer)
    {
        std::map<uint32_t, std::string> paths;
        for (const std::vector<uint8_t>& message : peer.messages) {
            rune::net::PacketReader in(message.data(), message.size());
            if (in.u8() != 5) {
                continue;
            }
            uint32_t id = in.varint();
            in.u8();
            paths[id] = in.str();
        }
        return paths;
    }

    std::vector<std::pair<uint32_t, std::string>> openedChannels(const Peer& peer)
    {
        std::map<uint32_t, std::string> paths = definitions(peer);
        std::vector<std::pair<uint32_t, std::string>> opened;
        for (const std::vector<uint8_t>& message : peer.messages) {
            rune::net::PacketReader in(message.data(), message.size());
            if (in.u8() != 6) {
                continue;
            }
            uint32_t channel = in.varint();
            uint8_t flags = in.u8();
            if ((flags & 1) && !(flags & 2) && in.u8() == 1) {
                opened.emplace_back(channel, paths[in.varint()]);
            }
        }
        return opened;
    }

    uint32_t channelOf(const Peer& peer, const std::string& path)
    {
        for (const auto& [channel, opened] : openedChannels(peer)) {
            if (opened == path) {
                return channel;
            }
        }
        return 0;
    }

    bool updates(const std::vector<uint8_t>& item, uint32_t channel)
    {
        rune::net::PacketReader in(item.data(), item.size());
        return in.u8() == 6 && in.varint() == channel;
    }

    void joinPeer(rune::World& world, rune::net::Driver& driver, RecordingTransport& transport, Peer& peer, const std::string& name)
    {
        transport.connect(peer.connection);
        peer.say(transport, { 1, 2 });
        world.tick(0.05f);
        driver.tick(0.05f);
        peer.acceptAll(peer.collect(transport));
        peer.say(transport, joinMessage("?Name=" + name));
        world.tick(0.05f);
        driver.tick(0.05f);
        peer.acceptAll(peer.collect(transport));
        peer.flush(transport);
    }

    void play(rune::World& world, rune::net::Driver& driver, RecordingTransport& transport, std::vector<Peer*> peers, int ticks)
    {
        for (int i = 0; i < ticks; i++) {
            world.tick(0.05f);
            driver.tick(0.05f);
            for (Peer* peer : peers) {
                peer->acceptAll(peer->collect(transport));
                peer->flush(transport);
            }
        }
    }

    rune::UObject* pawnNamed(rune::World& world, const std::string& name)
    {
        for (rune::UObject* pawn : playerPawns(world)) {
            if (rune::playerreplicationinfo::PlayerName(rune::pawn::PlayerReplicationInfo(pawn)) == name) {
                return pawn;
            }
        }
        return nullptr;
    }
}

TEST_CASE("state from a lost packet is resent even when it no longer changes", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    RecordingTransport transport;
    {
        rune::World world;
        world.netMode = rune::NM_DedicatedServer;
        rune::net::Driver driver(transport, true);
        driver.setWorld(&world);
        REQUIRE(world.loadMap("DM-Hel?game=RuneI.RuneMultiPlayer"));
        Peer peer(9);
        joinPeer(world, driver, transport, peer, "Tester");
        play(world, driver, transport, { &peer }, 20);
        rune::UObject* pawn = pawnNamed(world, "Tester");
        REQUIRE(pawn != nullptr);
        rune::UObject* info = world.spawn(rune::objects::findClass(TestInfoClass), pawn, rune::Name(), rune::actor::Location(pawn) + rune::Vector { 0, 0, 200 }, rune::Rotator(), nullptr, true);
        REQUIRE(info != nullptr);
        rune::actor::Physics(info) = rune::PHYS_None;
        play(world, driver, transport, { &peer }, 10);
        uint32_t channel = channelOf(peer, TestInfoClass);
        REQUIRE(channel != 0);

        auto step = [&](bool refuse, size_t& refused) {
            world.tick(0.05f);
            driver.tick(0.05f);
            size_t seen = 0;
            for (const rune::net::Endpoint::Received& packet : peer.collect(transport)) {
                bool carries = false;
                for (const std::vector<uint8_t>& item : packet.items) {
                    carries = carries || updates(item, channel);
                }
                if (carries && refuse) {
                    refused++;
                    continue;
                }
                if (packet.fresh) {
                    peer.endpoint.accept(packet.sequence);
                    seen += carries ? 1 : 0;
                }
            }
            peer.flush(transport);
            return seen;
        };
        size_t refused = 0;
        size_t quiet = 0;
        for (int i = 0; i < 20; i++) {
            quiet += step(false, refused);
        }
        REQUIRE(quiet == 0);

        rune::actor::DrawScale(info) = 3.0f;

        SECTION("a delivered update is sent once")
        {
            size_t first = 0;
            for (int i = 0; i < 6 && first == 0; i++) {
                first += step(false, refused);
            }
            REQUIRE(first == 1);
            size_t later = 0;
            for (int i = 0; i < 40; i++) {
                later += step(false, refused);
            }
            CHECK(later == 0);
        }

        SECTION("a refused update is sent again")
        {
            size_t lostRun = 0;
            for (int i = 0; i < 6 && refused == 0; i++) {
                lostRun += step(true, refused);
            }
            REQUIRE(lostRun == 0);
            REQUIRE(refused == 1);
            size_t later = 0;
            for (int i = 0; i < 40; i++) {
                later += step(false, refused);
            }
            CHECK(later == 1);
        }
        driver.setWorld(nullptr);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}

TEST_CASE("garbage from one client never disturbs the server or the other clients", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    RecordingTransport transport;
    {
        rune::World world;
        world.netMode = rune::NM_DedicatedServer;
        rune::net::Driver driver(transport, true);
        driver.setWorld(&world);
        REQUIRE(world.loadMap("DM-Hel?game=RuneI.RuneMultiPlayer"));
        Peer alice(1);
        Peer mallory(2);
        joinPeer(world, driver, transport, alice, "Alice");
        joinPeer(world, driver, transport, mallory, "Mallory");
        play(world, driver, transport, { &alice, &mallory }, 20);
        std::vector<uint32_t> channels;
        for (const auto& [channel, path] : openedChannels(mallory)) {
            channels.push_back(channel);
        }
        REQUIRE_FALSE(channels.empty());
        std::mt19937 random(1234);
        std::uniform_int_distribution<int> byte(0, 255);
        std::uniform_int_distribution<int> length(0, 48);
        std::uniform_int_distribution<size_t> pick(0, channels.size() - 1);
        for (int i = 0; i < 3000; i++) {
            rune::net::Packet message;
            int kind = i % 3;
            if (kind == 0) {
                message.u8(static_cast<uint8_t>(byte(random) % 10));
            } else {
                message.u8(kind == 1 ? 8 : 6);
                message.varint(channels[pick(random)]);
                message.varint(static_cast<uint32_t>(byte(random) % 80));
            }
            int size = length(random);
            for (int j = 0; j < size; j++) {
                message.u8(static_cast<uint8_t>(byte(random)));
            }
            uint16_t sequence = 0;
            if (i % 2 == 0) {
                mallory.endpoint.queueReliable(message.data);
            } else {
                mallory.endpoint.add(message.data, sequence);
            }
            if (i % 20 == 0) {
                mallory.flush(transport);
                world.tick(0.05f);
                driver.tick(0.05f);
                alice.acceptAll(alice.collect(transport));
                alice.flush(transport);
                mallory.acceptAll(mallory.collect(transport));
            }
        }
        REQUIRE(pawnNamed(world, "Alice") != nullptr);
        for (int i = 0; i < 200 && driver.connectionCount() > 1; i++) {
            std::vector<uint8_t> datagram(static_cast<size_t>(length(random)) + 4);
            for (uint8_t& value : datagram) {
                value = static_cast<uint8_t>(byte(random));
            }
            transport.receive(2, datagram);
            world.tick(0.05f);
            driver.tick(0.05f);
            alice.acceptAll(alice.collect(transport));
            alice.flush(transport);
        }
        CHECK(driver.connectionCount() == 1);
        CHECK(pawnNamed(world, "Mallory") == nullptr);
        rune::UObject* survivor = pawnNamed(world, "Alice");
        REQUIRE(survivor != nullptr);
        CHECK(driver.remotePlayers() == std::vector<rune::UObject*> { survivor });
        size_t before = alice.messages.size() + alice.items.size();
        play(world, driver, transport, { &alice }, 40);
        CHECK(alice.messages.size() + alice.items.size() > before);
        driver.setWorld(nullptr);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}

TEST_CASE("a server refuses logins without the password, caps connections and drops clients that never join", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    RecordingTransport transport;
    {
        rune::World world;
        world.netMode = rune::NM_DedicatedServer;
        rune::net::Driver driver(transport, true);
        driver.setWorld(&world);
        REQUIRE(world.loadMap("DM-Hel?game=RuneI.RuneMultiPlayer"));
        *reinterpret_cast<std::string*>(world.gameInfo->propertyAddress(rune::Name("GamePassword"))) = "secret";
        Peer refused(1);
        joinPeer(world, driver, transport, refused, "Refused");
        REQUIRE(countType(refused.messages, 4) == 1);
        CHECK(playerPawns(world).empty());

        for (uint32_t i = 0; i < rune::net::MaxConnections + 5; i++) {
            transport.connect(1000 + i);
        }
        driver.tick(0.05f);
        CHECK(driver.connectionCount() == rune::net::MaxConnections);
        CHECK(transport.closed.size() == 6);

        for (int i = 0; i < static_cast<int>(rune::net::PendingTimeout / 0.5) + 2; i++) {
            driver.tick(0.5f);
        }
        CHECK(driver.connectionCount() == 0);
        driver.setWorld(nullptr);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}

TEST_CASE("a client flooding the server is throttled to its inbound budget", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    RecordingTransport transport;
    {
        rune::World world;
        world.netMode = rune::NM_DedicatedServer;
        rune::net::Driver driver(transport, true);
        driver.setWorld(&world);
        REQUIRE(world.loadMap("DM-Hel?game=RuneI.RuneMultiPlayer"));
        Peer flooder(3);
        joinPeer(world, driver, transport, flooder, "Flooder");
        play(world, driver, transport, { &flooder }, 40);
        const size_t packets = 400;
        for (size_t i = 0; i < packets; i++) {
            uint16_t sequence = 0;
            REQUIRE(flooder.endpoint.add(std::vector<uint8_t>(1000, 0), sequence));
            flooder.flush(transport);
        }
        world.tick(0.05f);
        driver.tick(0.05f);
        std::vector<rune::net::ConnectionStats> stats = driver.stats();
        REQUIRE(stats.size() == 1);
        CHECK(stats[0].packetsDropped >= packets - rune::net::MaxIncomingRate / 1000);
        CHECK(stats[0].packetsDropped <= packets);
        CHECK(static_cast<double>(stats[0].bytesReceived) <= rune::net::MaxIncomingRate * (1.0 + 0.05 * 43));
        play(world, driver, transport, { &flooder }, 20);
        CHECK(driver.connectionCount() == 1);
        CHECK(pawnNamed(world, "Flooder") != nullptr);
        driver.setWorld(nullptr);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}

TEST_CASE("garbage from the server never crashes a client", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    RecordingTransport transport;
    {
        rune::World world;
        world.netMode = rune::NM_Client;
        rune::net::Driver driver(transport, false);
        driver.setWorld(&world);
        REQUIRE(world.loadMap("DM-Hel"));
        Peer server(1);
        transport.connect(1);
        driver.tick(0.05f);
        driver.join("?Name=Victim");
        driver.tick(0.05f);
        server.collect(transport);
        REQUIRE(countType(server.messages, 1) == 1);
        REQUIRE(countType(server.messages, 3) == 1);

        rune::net::Packet define;
        define.u8(5);
        define.varint(1);
        define.u8(1);
        define.str(TestInfoClass);
        server.endpoint.queueReliable(define.data);
        std::mt19937 random(99);
        std::uniform_int_distribution<int> byte(0, 255);
        std::uniform_int_distribution<int> length(0, 48);
        std::uniform_real_distribution<float> coordinate(-4000.0f, 4000.0f);
        for (uint32_t i = 0; i < 3000 && !driver.closed; i++) {
            rune::net::Packet message;
            int kind = static_cast<int>(i % 4);
            if (kind == 0) {
                message.u8(6);
                message.varint(1000 + i);
                message.u8(1);
                message.u8(1);
                message.varint(1);
                message.vector({ coordinate(random), coordinate(random), coordinate(random) });
                message.rotator({ byte(random) << 8, byte(random) << 8, 0 });
            } else if (kind == 1) {
                message.u8(6);
                message.varint(1000 + i - 1);
                message.u8(0);
            } else if (kind == 2) {
                message.u8(8);
                message.varint(1000 + i - 2);
            } else {
                uint8_t type = static_cast<uint8_t>(byte(random) % 10);
                message.u8(type == 2 || type == 4 ? 7 : type);
            }
            int size = length(random);
            for (int j = 0; j < size; j++) {
                message.u8(static_cast<uint8_t>(byte(random)));
            }
            uint16_t sequence = 0;
            if (kind == 0 || i % 2 == 0) {
                server.endpoint.queueReliable(message.data);
            } else {
                server.endpoint.add(message.data, sequence);
            }
            if (i % 20 == 0) {
                server.flush(transport);
                driver.tick(0.05f);
                world.tick(0.05f);
                server.acceptAll(server.collect(transport));
            }
        }
        CHECK_FALSE(driver.closed);
        rune::net::Packet open;
        open.u8(6);
        open.varint(999999);
        open.u8(1);
        open.u8(1);
        open.varint(1);
        open.vector({ 1.0f, 2.0f, 3.0f });
        open.rotator({});
        open.varint(0);
        REQUIRE(server.endpoint.queueReliable(open.data));
        rune::UObject* spawned = nullptr;
        for (int round = 0; round < 400 && !spawned; round++) {
            server.flush(transport);
            driver.tick(0.05f);
            world.tick(0.05f);
            server.acceptAll(server.collect(transport));
            for (rune::UObject* a : world.actors) {
                if (a && !a->destroyed && a->cls->name == rune::Name(TestInfoName) && rune::actor::Location(a).x == 1.0f && rune::actor::Location(a).z == 3.0f) {
                    spawned = a;
                }
            }
        }
        CHECK(spawned != nullptr);
        CHECK(server.endpoint.queuedMessages() == 0);
        driver.setWorld(nullptr);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}

TEST_CASE("NaN and infinite floats a client sends to server functions arrive as zero and never reach the world", "[data]")
{
    rune::engine::initialize(RUNE_GAME_DATA);
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
    RecordingTransport transport;
    {
        rune::World world;
        world.netMode = rune::NM_DedicatedServer;
        rune::net::Driver driver(transport, true);
        driver.setWorld(&world);
        REQUIRE(world.loadMap("DM-Hel?game=RuneI.RuneMultiPlayer"));
        Peer mallory(2);
        joinPeer(world, driver, transport, mallory, "Mallory");
        play(world, driver, transport, { &mallory }, 20);
        rune::UObject* pawn = pawnNamed(world, "Mallory");
        REQUIRE(pawn != nullptr);
        std::vector<uint32_t> pawnChannels;
        for (const auto& [channel, path] : openedChannels(mallory)) {
            if (path == pawn->cls->pathName()) {
                pawnChannels.push_back(channel);
            }
        }
        REQUIRE_FALSE(pawnChannels.empty());
        const float hostile[] = { std::nanf(""), INFINITY, -INFINITY };
        for (float value : hostile) {
            for (uint32_t channel : pawnChannels) {
                for (uint32_t slot = 0; slot < 160; slot++) {
                    rune::net::Packet move;
                    move.u8(8);
                    move.varint(channel);
                    move.varint(slot);
                    move.f32(value);
                    for (int i = 0; i < 6; i++) {
                        move.signedVarint(0);
                    }
                    for (int i = 0; i < 9; i++) {
                        move.u8(0);
                    }
                    move.signedVarint(0);
                    move.u8(0);
                    move.signedVarint(0);
                    uint16_t sequence = 0;
                    mallory.endpoint.add(move.data, sequence);
                    if (slot % 8 == 0) {
                        mallory.flush(transport);
                        world.tick(0.05f);
                        driver.tick(0.05f);
                        mallory.acceptAll(mallory.collect(transport));
                    }
                }
            }
        }
        play(world, driver, transport, { &mallory }, 20);
        REQUIRE(pawnNamed(world, "Mallory") == pawn);
        CHECK(std::isfinite(*reinterpret_cast<float*>(pawn->propertyAddress(rune::Name("CurrentTimeStamp")))));
        for (rune::UObject* a : world.actors) {
            if (!a || a->destroyed) {
                continue;
            }
            INFO(a->name.str());
            const rune::Vector& location = rune::actor::Location(a);
            const rune::Vector& velocity = rune::actor::Velocity(a);
            CHECK(std::isfinite(location.x));
            CHECK(std::isfinite(location.y));
            CHECK(std::isfinite(location.z));
            CHECK(std::isfinite(velocity.x));
            CHECK(std::isfinite(velocity.y));
            CHECK(std::isfinite(velocity.z));
        }
        driver.setWorld(nullptr);
    }
    rune::objects::unloadPackage(rune::Name("DM-Hel"));
}
