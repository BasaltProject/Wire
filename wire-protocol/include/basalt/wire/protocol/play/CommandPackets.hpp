#pragma once

#include <basalt/wire/io/ByteBuffer.hpp>
#include <basalt/wire/nbt/NbtTag.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace basalt::wire::protocol::play {

/// A protocol fact, not content: the client resolves the parser by that number alone.
namespace argumentType {
inline constexpr std::int32_t kAngle = 0;
inline constexpr std::int32_t kBlockPos = 1;
inline constexpr std::int32_t kBlockPredicate = 2;
inline constexpr std::int32_t kBlockState = 3;
inline constexpr std::int32_t kBool = 4;
inline constexpr std::int32_t kColumnPos = 5;
inline constexpr std::int32_t kComponent = 6;
inline constexpr std::int32_t kContextFloatProvider = 7;
inline constexpr std::int32_t kContextIntProvider = 8;
inline constexpr std::int32_t kDialog = 9;
inline constexpr std::int32_t kDimension = 10;
inline constexpr std::int32_t kDouble = 11;
inline constexpr std::int32_t kEntity = 12;
inline constexpr std::int32_t kEntityAnchor = 13;
inline constexpr std::int32_t kFeature = 14;
inline constexpr std::int32_t kFloat = 15;
inline constexpr std::int32_t kFloatRange = 16;
inline constexpr std::int32_t kFunction = 17;
inline constexpr std::int32_t kGameProfile = 18;
inline constexpr std::int32_t kGamemode = 19;
inline constexpr std::int32_t kGreedyString = 20;
inline constexpr std::int32_t kHeightmap = 21;
inline constexpr std::int32_t kHexColor = 22;
inline constexpr std::int32_t kIntRange = 23;
inline constexpr std::int32_t kInteger = 24;
inline constexpr std::int32_t kItemPredicate = 25;
inline constexpr std::int32_t kItemSlot = 26;
inline constexpr std::int32_t kItemSlots = 27;
inline constexpr std::int32_t kItemStack = 28;
inline constexpr std::int32_t kLong = 29;
inline constexpr std::int32_t kLootModifier = 30;
inline constexpr std::int32_t kLootPredicate = 31;
inline constexpr std::int32_t kLootTable = 32;
inline constexpr std::int32_t kMessage = 33;
inline constexpr std::int32_t kNbtCompoundTag = 34;
inline constexpr std::int32_t kNbtPath = 35;
inline constexpr std::int32_t kNbtTag = 36;
inline constexpr std::int32_t kObjective = 37;
inline constexpr std::int32_t kObjectiveCriteria = 38;
inline constexpr std::int32_t kOperation = 39;
inline constexpr std::int32_t kParticle = 40;
inline constexpr std::int32_t kPattern = 41;
inline constexpr std::int32_t kQuotedString = 42;
inline constexpr std::int32_t kResource = 43;
inline constexpr std::int32_t kResourceLocation = 44;
inline constexpr std::int32_t kResourceOrTag = 45;
inline constexpr std::int32_t kResourceSelector = 46;
inline constexpr std::int32_t kRotation = 47;
inline constexpr std::int32_t kScoreHolder = 48;
inline constexpr std::int32_t kScoreboardSlot = 49;
inline constexpr std::int32_t kSlotSource = 50;
inline constexpr std::int32_t kStyle = 51;
inline constexpr std::int32_t kSwingAnimation = 52;
inline constexpr std::int32_t kSwizzle = 53;
inline constexpr std::int32_t kTeam = 54;
inline constexpr std::int32_t kTeamColor = 55;
inline constexpr std::int32_t kTemplateMirror = 56;
inline constexpr std::int32_t kTemplateRotation = 57;
inline constexpr std::int32_t kTime = 58;
inline constexpr std::int32_t kUuid = 59;
inline constexpr std::int32_t kVec2 = 60;
inline constexpr std::int32_t kVec3 = 61;
inline constexpr std::int32_t kWord = 62;
inline constexpr std::int32_t kCount = 63;
} // namespace argumentType

/// parity: the command_suggestion_type registry.
namespace suggestionType {
inline constexpr std::int32_t kAskServer = 0;
inline constexpr std::int32_t kAvailableSounds = 1;
inline constexpr std::int32_t kSummonableEntities = 2;
inline constexpr std::int32_t kPostEffects = 3;
inline constexpr std::int32_t kLiteral = 4;
inline constexpr std::int32_t kCount = 5;
} // namespace suggestionType

/// parity: the context_key_set registry ids that argument types name.
namespace contextKeySet {
inline constexpr std::int32_t kCommandPredicate = 3;
inline constexpr std::int32_t kCommandModifier = 4;
inline constexpr std::int32_t kCommandSlotSource = 5;
inline constexpr std::int32_t kCommandComputeDefault = 6;
inline constexpr std::int32_t kCommandComputePosition = 7;
inline constexpr std::int32_t kCommandComputeEntity = 8;
} // namespace contextKeySet

class ArgumentParser {
public:
    struct None {
        friend bool operator==(const None&, const None&) = default;
    };

    template <typename T>
    struct Bounds {
        std::optional<T> min;
        std::optional<T> max;

        friend bool operator==(const Bounds&, const Bounds&) = default;
    };

    struct EntityProperties {
        bool single = false;
        bool playersOnly = false;

        friend bool operator==(const EntityProperties&, const EntityProperties&) = default;
    };

    struct ScoreHolderProperties {
        bool multiple = false;

        friend bool operator==(const ScoreHolderProperties&, const ScoreHolderProperties&) = default;
    };

    struct VectorProperties {
        bool centerCorrect = true;

        friend bool operator==(const VectorProperties&, const VectorProperties&) = default;
    };

    struct PatternProperties {
        std::string regex;
        std::optional<nbt::NbtTag> message;

        friend bool operator==(const PatternProperties&, const PatternProperties&) = default;
    };

    struct ContextProperties {
        std::int32_t contextKeySet = 0;

        friend bool operator==(const ContextProperties&, const ContextProperties&) = default;
    };

    struct RegistryProperties {
        std::string registry;

        friend bool operator==(const RegistryProperties&, const RegistryProperties&) = default;
    };

    using Properties =
        std::variant<None, Bounds<std::int32_t>, Bounds<std::int64_t>, Bounds<double>, Bounds<float>, EntityProperties,
                     ScoreHolderProperties, VectorProperties, PatternProperties, ContextProperties, RegistryProperties>;

    explicit ArgumentParser(std::int32_t registryId, Properties properties = None{})
        : registryId_(registryId), properties_(std::move(properties)) {}

    [[nodiscard]] std::int32_t registryId() const noexcept { return registryId_; }

    [[nodiscard]] const Properties& properties() const noexcept { return properties_; }

    template <typename T>
    [[nodiscard]] const T* as() const noexcept {
        return std::get_if<T>(&properties_);
    }

    void write(io::ByteBuffer& buffer) const;

    [[nodiscard]] static std::optional<ArgumentParser> read(io::ByteBuffer& buffer);

    friend bool operator==(const ArgumentParser&, const ArgumentParser&) = default;

private:
    std::int32_t registryId_;
    Properties properties_;
};

struct CommandSuggestionProvider {
    std::int32_t type = suggestionType::kAskServer;
    /// Only `literal` carries any.
    std::vector<std::string> literals;

    friend bool operator==(const CommandSuggestionProvider&, const CommandSuggestionProvider&) = default;
};

struct CommandNodeData {
    enum class Kind : std::uint8_t {
        Root,
        Literal,
        Argument,
    };

    Kind kind = Kind::Root;
    bool executable = false;
    std::vector<std::int32_t> children;
    std::optional<std::int32_t> redirect;
    /// Absent only on the root, which has no name.
    std::optional<std::string> name;
    /// Present exactly on an argument node.
    std::optional<ArgumentParser> parser;
    std::optional<CommandSuggestionProvider> suggestion;
    bool restricted = false;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<CommandNodeData> read(io::ByteBuffer& buffer);

    friend bool operator==(const CommandNodeData&, const CommandNodeData&) = default;
};

/// Vanilla sends a per-player tree, already filtered to the commands that player may use.
struct CommandsPacket {
    static constexpr std::int32_t kId = 0x11;
    static constexpr std::int32_t kConfigurationId = 21;

    std::vector<CommandNodeData> nodes;
    std::int32_t rootIndex = 0;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<CommandsPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const CommandsPacket&, const CommandsPacket&) = default;
};

/// Serverbound, id 0x07: a command the player typed, without its leading slash.
struct ChatCommandPacket {
    static constexpr std::int32_t kId = 0x07;

    std::string command;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<ChatCommandPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const ChatCommandPacket&, const ChatCommandPacket&) = default;
};

} // namespace basalt::wire::protocol::play
