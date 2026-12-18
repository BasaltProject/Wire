#pragma once

#include <basalt/wire/nbt/NbtTag.hpp>

#include <string_view>

namespace basalt::wire::multiversion::java {

/// Visits the elements of one registry in the codec a login carries below 1.20.2.
template <typename Visit>
void forEachCodecElement(nbt::NbtTag& codec, std::string_view registry, Visit&& visit) {
    nbt::NbtCompound* root = codec.get<nbt::NbtCompound>();
    nbt::NbtTag* holder = root != nullptr ? root->find(registry) : nullptr;
    nbt::NbtCompound* table = holder != nullptr ? holder->get<nbt::NbtCompound>() : nullptr;
    nbt::NbtTag* values = table != nullptr ? table->find("value") : nullptr;
    nbt::NbtList* list = values != nullptr ? values->get<nbt::NbtList>() : nullptr;
    for (std::size_t index = 0; list != nullptr && index < list->size(); ++index) {
        nbt::NbtCompound* entry = (*list)[index].get<nbt::NbtCompound>();
        nbt::NbtTag* element = entry != nullptr ? entry->find("element") : nullptr;
        nbt::NbtCompound* body = element != nullptr ? element->get<nbt::NbtCompound>() : nullptr;
        if (body != nullptr) {
            visit(*entry, *body);
        }
    }
}

} // namespace basalt::wire::multiversion::java
