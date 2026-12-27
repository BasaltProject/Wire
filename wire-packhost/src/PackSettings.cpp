#include <basalt/wire/packhost/PackSettings.hpp>

namespace basalt::wire::packhost {

std::expected<PackSettings, std::string> PackSettings::fromToml(const common::toml::TomlTable* table) {
    PackSettings settings;
    if (table == nullptr) {
        return settings;
    }
    settings.folder = std::string{table->string("folder").value_or(settings.folder)};
    if (table->find("packs") != nullptr) {
        settings.packs = table->stringList("packs");
    }
    settings.required = table->boolean("required").value_or(settings.required);
    settings.prompt = std::string{table->string("prompt").value_or(settings.prompt)};
    settings.publicUrl = std::string{table->string("public-url").value_or(settings.publicUrl)};
    settings.convert = table->boolean("convert").value_or(settings.convert);
    const std::int64_t port = table->integer("http-port").value_or(settings.httpPort);
    if (port < 0 || port > 65535) {
        return std::unexpected{"resource-packs.http-port must be between 0 and 65535"};
    }
    settings.httpPort = static_cast<std::int32_t>(port);
    if (settings.folder.empty()) {
        return std::unexpected{"resource-packs.folder must name a folder"};
    }
    if (!settings.publicUrl.empty() && !settings.publicUrl.starts_with("http://") &&
        !settings.publicUrl.starts_with("https://")) {
        return std::unexpected{"resource-packs.public-url must start with http:// or https://"};
    }
    return settings;
}

} // namespace basalt::wire::packhost
