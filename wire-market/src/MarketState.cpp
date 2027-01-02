#include "MarketState.hpp"

#include <basalt/wire/common/json/Json.hpp>
#include <basalt/wire/io/FileIO.hpp>

#include <filesystem>
#include <fstream>
#include <system_error>

namespace basalt::wire::market {
namespace fs = std::filesystem;
using common::JsonObject;
using common::JsonValue;

std::expected<MarketState, std::string> MarketState::load(const std::string& path) {
    MarketState state;
    if (!io::fileIO::exists(path)) {
        return state;
    }
    const auto text = io::fileIO::readText(path);
    const auto parsed = common::parseJson(text.value_or(""));
    const JsonObject* root = parsed.has_value() ? parsed->get<JsonObject>() : nullptr;
    if (root == nullptr) {
        return std::unexpected(path + " is damaged. Delete it to start again: servers then need /plugins login, and "
                                      "plugins from the marketplace have to be installed again.");
    }
    if (const JsonValue* token = root->find("token"); token != nullptr && token->get<std::string>() != nullptr) {
        state.token = *token->get<std::string>();
    }
    const JsonValue* installed = root->find("installed");
    if (const JsonObject* table = installed == nullptr ? nullptr : installed->get<JsonObject>(); table != nullptr) {
        for (std::size_t index = 0; index < table->size(); ++index) {
            if (const auto* version = table->values()[index].get<std::string>(); version != nullptr) {
                state.installed.emplace(table->names()[index], *version);
            }
        }
    }
    return state;
}

bool MarketState::save(const std::string& path) const {
    JsonObject table;
    for (const auto& [id, version] : installed) {
        table.append(id, JsonValue::of(version));
    }
    JsonObject root;
    root.append("token", JsonValue::of(token));
    root.append("installed", JsonValue::ofObject(std::move(table)));

    const fs::path target{path};
    const fs::path partial{path + ".part"};
    std::error_code error;
    if (target.has_parent_path()) {
        fs::create_directories(target.parent_path(), error);
    }
    {
        std::ofstream out{partial, std::ios::binary | std::ios::trunc};
        fs::permissions(partial, fs::perms::owner_read | fs::perms::owner_write, error);
        if (!out || error) {
            return false;
        }
        out << common::writeJson(JsonValue::ofObject(std::move(root)));
        out.close();
        if (!out) {
            return false;
        }
    }
    fs::rename(partial, target, error);
    return !error;
}

} // namespace basalt::wire::market
