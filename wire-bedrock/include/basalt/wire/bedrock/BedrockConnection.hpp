#pragma once

#include <basalt/wire/bedrock/BedrockBatch.hpp>
#include <basalt/wire/bedrock/BedrockCipher.hpp>
#include <basalt/wire/bedrock/BedrockGate.hpp>
#include <basalt/wire/bedrock/BedrockKeys.hpp>
#include <basalt/wire/bedrock/BedrockPacketIds.hpp>
#include <basalt/wire/bedrock/BedrockPackets.hpp>
#include <basalt/wire/bedrock/BedrockResourcePacks.hpp>
#include <basalt/wire/bedrock/BedrockTransport.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace basalt::wire::bedrock {

/// Everything before Playing is this class's business; after it, packets belong to whoever owns the connection.
enum class BedrockState : std::uint8_t {
    AwaitingSettings,
    AwaitingLogin,
    AwaitingEncryption,
    ResourcePacks,
    Playing,
    Closed,
};

/// One Bedrock client, from the first packet to the last: batching, compression, encryption and the login.
class BedrockConnection {
public:
    using LoginHandler = std::function<void(const LoginRequest&)>;
    using ReadyHandler = std::function<void()>;
    using PacketHandler = std::function<void(BedrockPacket, io::ByteBuffer&)>;

    BedrockConnection(BedrockTransport& transport, std::shared_ptr<const EcKeyPair> keys, std::string gameVersion,
                      BedrockGate gate = BedrockGate{});

    [[nodiscard]] BedrockState state() const noexcept { return state_; }

    [[nodiscard]] int protocolVersion() const noexcept { return protocolVersion_; }

    [[nodiscard]] const LoginRequest& login() const noexcept { return login_; }

    [[nodiscard]] BedrockTransport& transport() const noexcept { return transport_; }

    void onLogin(LoginHandler handler) { onLogin_ = std::move(handler); }

    /// Called once the client is past the resource packs and is waiting to be told about a world.
    void onReady(ReadyHandler handler) { onReady_ = std::move(handler); }

    /// Must be set before the client reaches the resource pack step; none is offered otherwise.
    void offerPacks(std::shared_ptr<const BedrockResourcePackOffer> offer) { offer_ = std::move(offer); }

    void onPacket(PacketHandler handler) { onPacket_ = std::move(handler); }

    /// The login must be signed by this key (DER), which the wire proved the peer holds.
    void expectIdentity(std::vector<std::uint8_t> publicKeyDer) { expectedIdentity_ = std::move(publicKeyDer); }

    /// Called when a client was turned away at the door, with the protocol it claimed and what it was told.
    void onRefused(std::function<void(int, const std::string&)> handler) { onRefused_ = std::move(handler); }

    /// Called when a client newer than this build was let in anyway.
    void onWarning(std::function<void(int)> handler) { onWarning_ = std::move(handler); }

    void receive(std::span<const std::uint8_t> payload);

    void sendPacket(BedrockPacket packet, std::span<const std::uint8_t> body);

    /// A batch is the unit both compression and encryption work on, so packets are held until here on purpose.
    void flush();

    void disconnect(std::string_view reason);

    void close() { state_ = BedrockState::Closed; }

private:
    void handlePacket(BedrockPacket packet, io::ByteBuffer& body);
    void onRequestNetworkSettings(io::ByteBuffer& body);
    void onLoginPacket(io::ByteBuffer& body);
    void onResourcePackResponse(io::ByteBuffer& body);
    void beginResourcePacks();
    void onResourcePackChunkRequest(io::ByteBuffer& body);
    void sendPackStack();
    void sendRaw(std::span<const std::uint8_t> payload);

    BedrockTransport& transport_;
    std::shared_ptr<const EcKeyPair> keys_;
    std::string gameVersion_;
    BedrockGate gate_;

    BedrockState state_ = BedrockState::AwaitingSettings;
    int protocolVersion_ = 0;
    LoginRequest login_;
    BatchSettings batch_;
    std::unique_ptr<BedrockCipher> cipher_;
    std::vector<std::uint8_t> expectedIdentity_;
    std::shared_ptr<const BedrockResourcePackOffer> offer_;
    BedrockPackDownload download_;

    LoginHandler onLogin_;
    ReadyHandler onReady_;
    PacketHandler onPacket_;
    std::function<void(int, const std::string&)> onRefused_;
    std::function<void(int)> onWarning_;

    std::vector<std::vector<std::uint8_t>> outgoing_;
    std::vector<std::vector<std::uint8_t>> incoming_;
    std::vector<std::uint8_t> decrypted_;
    io::ByteBuffer scratch_;
};

} // namespace basalt::wire::bedrock
