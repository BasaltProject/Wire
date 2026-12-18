#include <basalt/wire/io/ByteBuffer.hpp>
#include <basalt/wire/multiversion/java/GameRules.hpp>
#include <basalt/wire/protocol/ProtocolBuffer.hpp>
#include <basalt/wire/protocol/VarInt.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace basalt::wire::multiversion::java::gameRules {
namespace {

namespace varInt = protocol::varInt;

constexpr std::int32_t kMaxEntries = 256;
constexpr std::int32_t kMaxValue = 64;

// parity: the `minecraft:game_rule` registry in protocol id order.
constexpr std::array<std::string_view, 59> kRules{{
    "minecraft:advance_time",
    "minecraft:advance_weather",
    "minecraft:allow_entering_nether_using_portals",
    "minecraft:block_drops",
    "minecraft:block_explosion_drop_decay",
    "minecraft:command_blocks_work",
    "minecraft:command_block_output",
    "minecraft:drowning_damage",
    "minecraft:elytra_movement_check",
    "minecraft:ender_pearls_vanish_on_death",
    "minecraft:entity_drops",
    "minecraft:fall_damage",
    "minecraft:fire_damage",
    "minecraft:fire_spread_radius_around_player",
    "minecraft:forgive_dead_players",
    "minecraft:freeze_damage",
    "minecraft:global_sound_events",
    "minecraft:immediate_respawn",
    "minecraft:keep_inventory",
    "minecraft:lava_source_conversion",
    "minecraft:limited_crafting",
    "minecraft:locator_bar",
    "minecraft:log_admin_commands",
    "minecraft:max_block_modifications",
    "minecraft:max_command_forks",
    "minecraft:max_command_sequence_length",
    "minecraft:max_entity_cramming",
    "minecraft:max_minecart_speed",
    "minecraft:max_snow_accumulation_height",
    "minecraft:mob_drops",
    "minecraft:mob_explosion_drop_decay",
    "minecraft:mob_griefing",
    "minecraft:natural_health_regeneration",
    "minecraft:player_movement_check",
    "minecraft:players_nether_portal_creative_delay",
    "minecraft:players_nether_portal_default_delay",
    "minecraft:players_sleeping_percentage",
    "minecraft:projectiles_can_break_blocks",
    "minecraft:pvp",
    "minecraft:raids",
    "minecraft:random_tick_speed",
    "minecraft:reduced_debug_info",
    "minecraft:respawn_radius",
    "minecraft:send_command_feedback",
    "minecraft:show_advancement_messages",
    "minecraft:show_death_messages",
    "minecraft:spawner_blocks_work",
    "minecraft:spawn_mobs",
    "minecraft:spawn_monsters",
    "minecraft:spawn_patrols",
    "minecraft:spawn_phantoms",
    "minecraft:spawn_wandering_traders",
    "minecraft:spawn_wardens",
    "minecraft:spectators_generate_chunks",
    "minecraft:spread_vines",
    "minecraft:tnt_explodes",
    "minecraft:tnt_explosion_drop_decay",
    "minecraft:universal_anger",
    "minecraft:water_source_conversion",
}};

} // namespace

std::optional<std::vector<std::uint8_t>> numbered(std::span<const std::uint8_t> body) {
    io::ByteBuffer input = io::ByteBuffer::wrap({body.begin(), body.end()});
    const std::int32_t count = varInt::read(input);
    if (input.failed() || count < 0 || count > kMaxEntries) {
        return std::nullopt;
    }
    io::ByteBuffer entries;
    std::int32_t kept = 0;
    for (std::int32_t index = 0; index < count && !input.failed(); ++index) {
        std::string name = protocol::readString(input);
        const std::string value = protocol::readString(input, kMaxValue);
        if (!name.contains(':')) {
            name.insert(0, "minecraft:");
        }
        const auto found = std::ranges::find(kRules, std::string_view{name});
        if (found != kRules.end()) {
            varInt::write(entries, static_cast<std::int32_t>(found - kRules.begin()));
            protocol::writeString(entries, value);
            ++kept;
        }
    }
    if (input.failed() || input.readableBytes() != 0) {
        return std::nullopt;
    }
    io::ByteBuffer out;
    varInt::write(out, kept);
    out.writeBytes(entries.readable());
    return out.toVector();
}

std::optional<std::vector<std::uint8_t>> named(std::span<const std::uint8_t> body) {
    io::ByteBuffer input = io::ByteBuffer::wrap({body.begin(), body.end()});
    const std::int32_t count = varInt::read(input);
    if (input.failed() || count < 0 || count > kMaxEntries) {
        return std::nullopt;
    }
    io::ByteBuffer out;
    varInt::write(out, count);
    for (std::int32_t index = 0; index < count && !input.failed(); ++index) {
        const std::int32_t rule = varInt::read(input);
        const std::string value = protocol::readString(input, kMaxValue);
        if (rule < 0 || std::cmp_greater_equal(rule, kRules.size())) {
            return std::nullopt;
        }
        protocol::writeString(out, kRules.at(static_cast<std::size_t>(rule)));
        protocol::writeString(out, value);
    }
    if (input.failed() || input.readableBytes() != 0) {
        return std::nullopt;
    }
    return out.toVector();
}

} // namespace basalt::wire::multiversion::java::gameRules
