#pragma once

#include <basalt/wire/packs/Pack.hpp>

#include <string>
#include <vector>

namespace basalt::wire::packs {

/// A Java pack in the newest layout made from a Bedrock one.
[[nodiscard]] PackArchive bedrockToJava(const PackArchive& source, std::vector<std::string>& notes);

} // namespace basalt::wire::packs
