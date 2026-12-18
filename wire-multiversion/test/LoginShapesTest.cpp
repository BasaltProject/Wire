#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

#include <basalt/wire/multiversion/LoginShapes.hpp>
#include <basalt/wire/multiversion/ProtocolVersions.hpp>
#include <basalt/wire/multiversion/java/JavaTranslators.hpp>
#include <basalt/wire/protocol/ProtocolBuffer.hpp>

#include <doctest.h>

using namespace basalt::wire;
namespace shapes = multiversion::loginShapes;
namespace versions = multiversion::protocolVersions;

TEST_CASE("the login of each version before 1.20.2 reads back to the native shape") {
    const common::Uuid id{0x0123456789abcdefULL, 0xfedcba9876543210ULL};
    for (const std::int32_t protocol : {versions::kV1_8, versions::kV1_12_2, versions::kV1_16_2, versions::kV1_18_2,
                                        versions::kV1_19, versions::kV1_19_1, versions::kV1_19_3, versions::kV1_20}) {
        io::ByteBuffer start;
        shapes::writeLoginStart(start, protocol, "Steve", id);
        const auto name = shapes::readClientLoginName(protocol, start);
        REQUIRE(name);
        CHECK(*name == "Steve");

        protocol::login::LoginFinishedPacket finished;
        finished.gameProfile.id = id;
        finished.gameProfile.name = "Steve";
        io::ByteBuffer shaped;
        shapes::writeLoginSuccess(shaped, protocol, finished);
        const auto native = shapes::loginFinishedToNative(protocol, shaped.readable());
        REQUIRE(native);
        io::ByteBuffer again{native->size()};
        again.writeBytes(*native);
        const auto parsed = protocol::login::LoginFinishedPacket::read(again);
        REQUIRE(parsed);
        CHECK(parsed->gameProfile.id == id);
        CHECK(parsed->gameProfile.name == "Steve");
    }
}

TEST_CASE("a 1.19.2 login keeps the profile key and the signature that answers the challenge") {
    basalt::wire::io::ByteBuffer start;
    basalt::wire::protocol::writeString(start, "Steve");
    basalt::wire::protocol::writeBoolean(start, true);
    start.writeLong(42);
    basalt::wire::protocol::writeByteArray(start, std::vector<std::uint8_t>{1, 2});
    basalt::wire::protocol::writeByteArray(start, std::vector<std::uint8_t>{3});
    basalt::wire::protocol::writeBoolean(start, false);
    const auto read = shapes::readClientLoginStart(versions::kV1_19_1, start);
    REQUIRE(read.has_value());
    REQUIRE(read->key.has_value());
    CHECK(read->key->expiresAt == 42);
    CHECK(read->key->publicKey == std::vector<std::uint8_t>{1, 2});

    basalt::wire::io::ByteBuffer reply;
    basalt::wire::protocol::writeByteArray(reply, std::vector<std::uint8_t>{9});
    basalt::wire::protocol::writeBoolean(reply, false);
    reply.writeLong(7);
    basalt::wire::protocol::writeByteArray(reply, std::vector<std::uint8_t>{4, 5});
    const auto signature = shapes::readChallengeSignature(versions::kV1_19_1, reply);
    REQUIRE(signature.has_value());
    CHECK(signature->salt == 7);
    CHECK(signature->signature == std::vector<std::uint8_t>{4, 5});
}

TEST_CASE("a chain reads an old client's login start and writes its login success the way that version shapes them") {
    const common::Uuid id{0x0123456789abcdefULL, 0xfedcba9876543210ULL};
    for (const std::int32_t protocol : {versions::kV1_8, versions::kV1_16_2, versions::kV1_18_2, versions::kV1_20}) {
        const auto chain = multiversion::java::javaTranslators::chainFor(protocol);
        REQUIRE(chain);
        io::ByteBuffer start;
        shapes::writeLoginStart(start, protocol, "Steve", id);
        std::vector<std::uint8_t> native;
        chain->chain().serverbound(
            protocol::ProtocolState::Login, 0, start.readable(),
            [&](std::int32_t, std::span<const std::uint8_t> body) { native.assign(body.begin(), body.end()); });
        io::ByteBuffer view{native.size()};
        view.writeBytes(native);
        const auto read = protocol::login::LoginStartPacket::read(view);
        REQUIRE(read);
        CHECK(read->name == "Steve");

        protocol::login::LoginFinishedPacket finished;
        finished.gameProfile.id = id;
        finished.gameProfile.name = "Steve";
        io::ByteBuffer nativeSuccess;
        finished.write(nativeSuccess);
        std::vector<std::uint8_t> shaped;
        chain->chain().clientbound(
            protocol::ProtocolState::Login, 2, nativeSuccess.readable(),
            [&](std::int32_t, std::span<const std::uint8_t> body) { shaped.assign(body.begin(), body.end()); });
        io::ByteBuffer expected;
        shapes::writeLoginSuccess(expected, protocol, finished);
        CHECK(shaped == std::vector<std::uint8_t>{expected.readable().begin(), expected.readable().end()});
    }
}
