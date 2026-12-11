#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <cstddef>
#include <cstdint>
#include <string>

namespace bedrocktools::sdk {

class Packet {
public:
    void* payload() { return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(this) + offsets::Packet::Size); }
    const void* payload() const { return reinterpret_cast<const void*>(reinterpret_cast<std::uintptr_t>(this) + offsets::Packet::Size); }
};

class TextPacket : public Packet {
public:
    enum Variant : std::uint32_t { MessageOnly, AuthorAndMessage, MessageAndParameters };
    static constexpr std::uint8_t ChatType = 1;

    std::uint32_t variantIndex() const {
        return field<std::uint32_t>(payload(), offsets::TextPacketPayload::mVariantIndex);
    }

    const std::string& message() const {
        switch (variantIndex()) {
        case AuthorAndMessage:
            return field<std::string>(payload(), offsets::TextPacketPayload::AuthorAndMessage::mMessage);
        case MessageOnly:
        case MessageAndParameters:
            return field<std::string>(payload(), offsets::TextPacketPayload::MessageOnly::mMessage);
        default:
            return emptyString();
        }
    }

    const std::string& author() const {
        if (variantIndex() != AuthorAndMessage) return emptyString();
        return field<std::string>(payload(), offsets::TextPacketPayload::AuthorAndMessage::mAuthor);
    }

    bool isPlayerChat() const {
        return !author().empty() &&
            field<std::uint8_t>(payload(), offsets::TextPacketPayload::AuthorAndMessage::mType) == ChatType;
    }

private:
    static const std::string& emptyString() {
        static const std::string empty;
        return empty;
    }
};

class SetTitlePacket : public Packet {
public:
    bool isPlainTitle() const {
        const auto type = field<std::int32_t>(payload(), offsets::SetTitlePacketPayload::mType);
        return type == 2 || type == 3;
    }

    const std::string& text() const {
        return field<std::string>(payload(), offsets::SetTitlePacketPayload::mTitleText);
    }
};

}
