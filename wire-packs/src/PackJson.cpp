#include "PackJson.hpp"

namespace basalt::wire::packs::json {
namespace {

std::string relax(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    std::string out;
    out.reserve(text.size());
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c == '\\' && i + 1 < text.size()) {
                out += c;
                out += text[++i];
                continue;
            }
            quoted = c != '"';
            // Lenient readers take raw line breaks and tabs inside strings.
            out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
        } else if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            while (i + 1 < text.size() && text[i + 1] != '\n') {
                ++i;
            }
        } else if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            const std::size_t end = text.find("*/", i + 2);
            i = end == std::string_view::npos ? text.size() : end + 1;
        } else {
            if (c == '}' || c == ']') {
                const std::size_t last = out.find_last_not_of(" \t\r\n");
                if (last != std::string::npos && out[last] == ',') {
                    out[last] = ' ';
                }
            }
            quoted = c == '"';
            out += c;
        }
    }
    return out;
}

} // namespace

std::optional<Value> parse(std::string_view text) {
    auto parsed = common::parseJson(relax(text));
    if (!parsed) {
        return std::nullopt;
    }
    return std::move(*parsed);
}

std::optional<Value> parse(std::span<const std::uint8_t> bytes) {
    return parse(std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

std::vector<std::uint8_t> dump(const Value& value) {
    const std::string text = common::writeJson(value);
    return {text.begin(), text.end()};
}

const Object& object(const Value* value) {
    static const Object kEmpty;
    const Object* found = value == nullptr ? nullptr : value->get<Object>();
    return found == nullptr ? kEmpty : *found;
}

const Array& array(const Value* value) {
    static const Array kEmpty;
    const Array* found = value == nullptr ? nullptr : value->get<Array>();
    return found == nullptr ? kEmpty : *found;
}

std::string string(const Value* value) {
    const std::string* found = value == nullptr ? nullptr : value->get<std::string>();
    return found == nullptr ? std::string{} : *found;
}

std::optional<double> number(const Value* value) {
    if (value == nullptr) {
        return std::nullopt;
    }
    if (const auto* whole = value->get<std::int64_t>()) {
        return static_cast<double>(*whole);
    }
    if (const auto* real = value->get<double>()) {
        return *real;
    }
    return std::nullopt;
}

Value str(std::string value) { return Value::of(std::move(value)); }

Value num(std::int64_t value) { return Value::of(value); }

Value flag(bool value) { return Value::of(value); }

Value arr(Array value) { return Value::ofArray(std::move(value)); }

Value obj(Object value) { return Value::ofObject(std::move(value)); }

Object make(std::initializer_list<std::pair<std::string_view, Value>> members) {
    Object result;
    for (const auto& [key, value] : members) {
        result.set(key, value);
    }
    return result;
}

Object without(const Object& value, std::string_view key) {
    Object result;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value.names()[i] != key) {
            result.set(value.names()[i], value.values()[i]);
        }
    }
    return result;
}

std::string plainText(const Value* component) {
    if (component == nullptr) {
        return {};
    }
    if (const auto* text = component->get<std::string>()) {
        return *text;
    }
    std::string result;
    if (const auto* list = component->get<Array>()) {
        for (const Value& part : *list) {
            result += plainText(&part);
        }
    } else if (const auto* map = component->get<Object>()) {
        result = string(map->find("text"));
        if (result.empty()) {
            result = string(map->find("translate"));
        }
        for (const Value& part : array(map->find("extra"))) {
            result += plainText(&part);
        }
    }
    return result;
}

} // namespace basalt::wire::packs::json
