#include <basalt/wire/multiversion/java/NativeParticles.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace basalt::wire::multiversion::java::nativeParticles {
namespace {

using Shape = protocol::play::ParticleOptionShape;

/// The particle types that carry options, as 26.3 numbers them.
constexpr std::array<std::pair<std::int32_t, Shape>, 22> kParticleShapes = {{
    {1, Shape::BlockState},      {2, Shape::BlockState},   {7, Shape::Geyser},  {8, Shape::GeyserBase},
    {9, Shape::GeyserBase},      {10, Shape::Geyser},      {15, Shape::Number}, {21, Shape::Dust},
    {22, Shape::DustTransition}, {23, Shape::Spell},       {28, Shape::Color},  {36, Shape::BlockState},
    {46, Shape::Color},          {48, Shape::Number},      {52, Shape::Color},  {56, Shape::Spell},
    {57, Shape::Item},           {58, Shape::Vibration},   {59, Shape::Trail},  {115, Shape::Delay},
    {121, Shape::BlockState},    {125, Shape::BlockState},
}};

constexpr std::array<std::pair<std::int32_t, Shape>, 24> kParticleShapes26_4 = {{
    {1, Shape::BlockState},      {2, Shape::BlockState}, {7, Shape::Geyser},       {8, Shape::GeyserBase},
    {9, Shape::GeyserBase},      {10, Shape::Geyser},    {15, Shape::Number},      {21, Shape::Dust},
    {22, Shape::DustTransition}, {23, Shape::Spell},     {28, Shape::Color},       {37, Shape::BlockState},
    {47, Shape::Color},          {49, Shape::Number},    {53, Shape::Color},       {57, Shape::Spell},
    {58, Shape::Item},           {59, Shape::Vibration}, {60, Shape::Trail},       {83, Shape::Number},
    {84, Shape::Number},         {115, Shape::Delay},    {121, Shape::BlockState}, {125, Shape::BlockState},
}};

} // namespace

Shape shape26_4(std::int32_t type) {
    const auto found = std::ranges::find(kParticleShapes26_4, type, &std::pair<std::int32_t, Shape>::first);
    return found == kParticleShapes26_4.end() ? Shape::None : found->second;
}

Shape shapeOf(std::int32_t nativeType) {
    const auto found = std::ranges::find(kParticleShapes, nativeType, &std::pair<std::int32_t, Shape>::first);
    return found == kParticleShapes.end() ? Shape::None : found->second;
}

} // namespace basalt::wire::multiversion::java::nativeParticles
