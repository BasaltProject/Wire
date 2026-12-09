
#include <basalt/wire/bedrock/BedrockSounds.hpp>

#include <algorithm>
#include <array>
#include <string_view>

namespace basalt::wire::bedrock {
namespace {

/// Every event a Java sound points at, and its number in each of the numberings this window holds, oldest first.
struct NumberedEvent {
    std::string_view java;
    std::array<std::int32_t, 2> numbers;
};

constexpr std::array<NumberedEvent, 52> kEvents{{
    {"ambient.underwater.loop.additions", {12, 12}},
    {"ambient.underwater.loop.additions.rare", {12, 12}},
    {"ambient.underwater.loop.additions.ultra_rare", {12, 12}},
    {"block.anvil.fall", {9, 9}},
    {"block.cobweb.place", {6, 6}},
    {"block.lily_pad.place", {6, 6}},
    {"block.polished_tuff.place", {6, 6}},
    {"block.shelf.place", {6, 6}},
    {"block.spawner.place", {6, 6}},
    {"block.trial_spawner.place", {6, 6}},
    {"block.vault.place", {6, 6}},
    {"entity.baby_wolf.ambient", {11, 11}},
    {"entity.chicken.death", {14, 14}},
    {"entity.cod.ambient", {10, 10}},
    {"entity.ender_eye.death", {14, 14}},
    {"entity.illusioner.cast_spell", {129, 129}},
    {"entity.parrot.imitate.blaze", {145, 145}},
    {"entity.parrot.imitate.bogged", {510, 510}},
    {"entity.parrot.imitate.breeze", {494, 494}},
    {"entity.parrot.imitate.creaking", {532, 532}},
    {"entity.parrot.imitate.creeper", {147, 147}},
    {"entity.parrot.imitate.elder_guardian", {148, 148}},
    {"entity.parrot.imitate.ender_dragon", {149, 149}},
    {"entity.parrot.imitate.evoker", {152, 152}},
    {"entity.parrot.imitate.ghast", {153, 153}},
    {"entity.parrot.imitate.husk", {154, 154}},
    {"entity.parrot.imitate.illusioner", {155, 155}},
    {"entity.parrot.imitate.magma_cube", {156, 156}},
    {"entity.parrot.imitate.shulker", {158, 158}},
    {"entity.parrot.imitate.silverfish", {159, 159}},
    {"entity.parrot.imitate.skeleton", {160, 160}},
    {"entity.parrot.imitate.slime", {161, 161}},
    {"entity.parrot.imitate.spider", {162, 162}},
    {"entity.parrot.imitate.stray", {163, 163}},
    {"entity.parrot.imitate.vex", {164, 164}},
    {"entity.parrot.imitate.vindicator", {165, 165}},
    {"entity.parrot.imitate.witch", {166, 166}},
    {"entity.parrot.imitate.wither", {167, 167}},
    {"entity.parrot.imitate.wither_skeleton", {168, 168}},
    {"entity.parrot.imitate.zombie", {170, 170}},
    {"entity.parrot.imitate.zombie_villager", {172, 172}},
    {"entity.player.attack.knockback", {41, 41}},
    {"entity.player.attack.sweep", {41, 41}},
    {"entity.player.attack.weak", {41, 41}},
    {"entity.player.breath", {13, 13}},
    {"entity.salmon.death", {14, 14}},
    {"entity.snow_golem.ambient", {10, 10}},
    {"entity.strider.happy", {298, 298}},
    {"item.chorus_fruit.teleport", {118, 118}},
    {"item.hoe.till", {2, 2}},
    {"item.nether_wart.plant", {6, 6}},
    {"item.shovel.flatten", {0, 0}},
}};

} // namespace

std::string_view bedrockSoundEventName(std::string_view javaSound) {
    if (javaSound.starts_with("minecraft:")) {
        javaSound.remove_prefix(std::string_view{"minecraft:"}.size());
    }

    struct Named {
        std::string_view java;
        std::string_view name;
    };

    static constexpr std::array<Named, 46> kNames{{
        {"ambient.underwater.loop.additions", "ambient.in.water"},
        {"ambient.underwater.loop.additions.rare", "ambient.in.water"},
        {"ambient.underwater.loop.additions.ultra_rare", "ambient.in.water"},
        {"block.anvil.fall", "fall"},
        {"entity.baby_wolf.ambient", "ambient.baby"},
        {"entity.chicken.death", "death"},
        {"entity.ender_eye.death", "death"},
        {"entity.salmon.death", "death"},
        {"entity.cod.ambient", "ambient"},
        {"entity.snow_golem.ambient", "ambient"},
        {"entity.illusioner.cast_spell", "cast.spell"},
        {"entity.player.attack.knockback", "attack"},
        {"entity.player.attack.sweep", "attack"},
        {"entity.player.attack.weak", "attack"},
        {"entity.player.breath", "breathe"},
        {"item.chorus_fruit.teleport", "teleport"},
        {"item.hoe.till", "item.use.on"},
        {"item.shovel.flatten", "item.use.on"},
        {"item.nether_wart.plant", "place"},
        {"entity.parrot.imitate.blaze", "imitate.blaze"},
        {"entity.parrot.imitate.bogged", "imitate.bogged"},
        {"entity.parrot.imitate.breeze", "imitate.breeze"},
        {"entity.parrot.imitate.creaking", "imitate.creaking"},
        {"entity.parrot.imitate.creeper", "imitate.creeper"},
        {"entity.parrot.imitate.elder_guardian", "imitate.elder_guardian"},
        {"entity.parrot.imitate.ender_dragon", "imitate.ender_dragon"},
        {"entity.parrot.imitate.evoker", "imitate.evocation_illager"},
        {"entity.parrot.imitate.frostbite", "imitate.frostbite"},
        {"entity.parrot.imitate.ghast", "imitate.ghast"},
        {"entity.parrot.imitate.husk", "imitate.husk"},
        {"entity.parrot.imitate.magma_cube", "imitate.magma_cube"},
        {"entity.parrot.imitate.shulker", "imitate.shulker"},
        {"entity.parrot.imitate.silverfish", "imitate.silverfish"},
        {"entity.parrot.imitate.skeleton", "imitate.skeleton"},
        {"entity.parrot.imitate.slime", "imitate.slime"},
        {"entity.parrot.imitate.spider", "imitate.spider"},
        {"entity.parrot.imitate.stray", "imitate.stray"},
        {"entity.parrot.imitate.vex", "imitate.vex"},
        {"entity.parrot.imitate.vindicator", "imitate.vindication_illager"},
        {"entity.parrot.imitate.witch", "imitate.witch"},
        {"entity.parrot.imitate.wither", "imitate.wither"},
        {"entity.parrot.imitate.wither_skeleton", "imitate.wither_skeleton"},
        {"entity.parrot.imitate.zombie", "imitate.zombie"},
        {"entity.parrot.imitate.zombie_villager", "imitate.zombie_villager"},
        {"block.cobweb.place", "place"},
        {"block.lily_pad.place", "place"},
    }};
    for (const Named& entry : kNames) {
        if (entry.java == javaSound) {
            return entry.name;
        }
    }
    if (javaSound.starts_with("block.") && javaSound.ends_with(".place")) {
        return "place";
    }
    return {};
}

std::int32_t bedrockSoundEvent(std::string_view javaSound, const int protocol) {
    if (javaSound.starts_with("minecraft:")) {
        javaSound.remove_prefix(std::string_view{"minecraft:"}.size());
    }
    const auto found = std::ranges::lower_bound(kEvents, javaSound, {}, &NumberedEvent::java);
    if (found == kEvents.end() || found->java != javaSound) {
        return -1;
    }
    std::size_t at = 0;
    for (const int since : {2168}) {
        at += protocol >= since ? 1 : 0;
    }
    return found->numbers[at];
}

} // namespace basalt::wire::bedrock
