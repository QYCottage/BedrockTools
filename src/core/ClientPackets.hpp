#pragma once

#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/network/Packet.hpp>
#include <bedrocktools/sdk/world/Actor.hpp>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace bedrocktools::core::clientpackets {

inline std::string stripColorCodes(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == 0xC2 && i + 2 < text.size() && static_cast<unsigned char>(text[i + 1]) == 0xA7) {
            i += 3;
            continue;
        }
        if (c == 0xA7 && i + 1 < text.size()) {
            i += 2;
            continue;
        }
        out.push_back(text[i]);
        ++i;
    }
    return out;
}

inline sdk::Player* localPlayer(void* client) {
    using GetLocalPlayer = sdk::Player* (*)(void*);
    const auto get = reinterpret_cast<GetLocalPlayer>(memory::resolve(memory::SignatureId::ClientInstanceGetLocalPlayer));
    return client && get ? get(client) : nullptr;
}

inline std::shared_ptr<sdk::Packet> create(int id) {
    using CreatePacket = std::shared_ptr<sdk::Packet> (*)(int);
    const auto factory = reinterpret_cast<CreatePacket>(memory::resolve(memory::SignatureId::MinecraftPacketsCreatePacket));
    return factory ? factory(id) : nullptr;
}

inline bool send(void* client, const std::shared_ptr<sdk::Packet>& packet) {
    using GetPacketSender = void* (*)(void*);
    using SendToServer = void (*)(void*, sdk::Packet*);
    const auto getSender = reinterpret_cast<GetPacketSender>(memory::resolve(memory::SignatureId::ClientInstanceGetPacketSender));
    if (!client || !packet || !getSender) return false;
    void* sender = getSender(client);
    if (!sender) return false;
    const auto sendToServer = sdk::field<SendToServer*>(sender, 0)[sdk::offsets::PacketSender::SendToServerSlot];
    if (!sendToServer) return false;
    sendToServer(sender, packet.get());
    return true;
}

inline bool sendChat(void* client, const std::string& message) {
    using namespace sdk::offsets::TextPacketPayload;
    const auto* player = localPlayer(client);
    if (!player || message.empty()) return false;
    auto packet = create(0x09);
    if (!packet) return false;
    auto* text = static_cast<sdk::TextPacket*>(packet.get());
    if (text->variantIndex() != sdk::TextPacket::MessageOnly) return false;
    std::string author = sdk::field<std::string>(player, sdk::offsets::Player::mName);
    std::string content = message;
    auto* payload = static_cast<std::byte*>(text->payload());
    std::destroy_at(&sdk::field<std::string>(payload, MessageOnly::mMessage));
    sdk::field<std::uint8_t>(payload, AuthorAndMessage::mType) = sdk::TextPacket::ChatType;
    new (payload + AuthorAndMessage::mAuthor) std::string(std::move(author));
    new (payload + AuthorAndMessage::mMessage) std::string(std::move(content));
    sdk::field<std::uint32_t>(payload, mVariantIndex) = sdk::TextPacket::AuthorAndMessage;
    return send(client, packet);
}

inline bool sendCommand(void* client, const std::string& command) {
    using namespace sdk::offsets;
    if (!localPlayer(client) || command.empty()) return false;
    auto packet = create(0x4D);
    if (!packet) return false;
    void* payload = packet->payload();
    sdk::field<std::string>(payload, CommandRequestPacketPayload::mCommand) = command;
    sdk::field<std::uint8_t>(payload, CommandRequestPacketPayload::mOrigin + CommandOriginData::mType) = 0;
    return send(client, packet);
}

}
