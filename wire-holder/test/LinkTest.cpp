#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <basalt/wire/holder/Link.hpp>

#include <doctest.h>

namespace holder = basalt::wire::holder;

TEST_CASE("a hold survives the trip through the stream and waits for its last byte") {
    const holder::Hold hold{
        .reconfigure = {1, 2}, .acknowledged = {2, 0, 16}, .keepAlive = {}, .keepAliveReply = {4}, .resume = {9, 9, 9}};
    const std::vector<std::uint8_t> stream = holder::encodeHold(hold);
    CHECK_FALSE(holder::nextUnit(std::span{stream}.first(stream.size() - 1)).has_value());
    const std::optional<holder::Unit> unit = holder::nextUnit(stream);
    REQUIRE(unit.has_value());
    REQUIRE(unit->message.has_value());
    const std::optional<holder::Hold> read = holder::decodeHold(unit->message->payload);
    REQUIRE(read.has_value());
    CHECK(read->acknowledged == hold.acknowledged);
    CHECK(read->resume == hold.resume);
}
