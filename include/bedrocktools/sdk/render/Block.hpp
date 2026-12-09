#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace bedrocktools::sdk {

struct ThinFenceConnections {
    bool north = false;
    bool east = false;
    bool south = false;
    bool west = false;
};

class Block {
public:
    std::uint8_t lightEmission() const { return field<std::uint8_t>(this, offsets::Block::mLightEmission); }
    void* blockType() const { return field<void*>(this, offsets::Block::mBlockType); }

    std::optional<ThinFenceConnections> thinFenceConnections() const {
        using Function = std::uint32_t (*)(const Block*);
        const auto address = memory::resolve(memory::SignatureId::BlockThinFenceConnectionsCall);
        const auto function = reinterpret_cast<Function>(followArm64Call(address));
        if (!function) return std::nullopt;
        const auto value = function(this);
        return ThinFenceConnections{(value & 1u) != 0, (value & 0x100u) != 0,
                                    (value & 0x10000u) != 0, (value & 0x1000000u) != 0};
    }

    std::string_view fullNameView() const {
        const auto* name = hashedName();
        if (!name) return {};
        const auto kind = field<std::uint32_t>(name, offsets::HashedString::mStringKind);
        if (kind == 0) return field<std::string>(name, offsets::HashedString::mString);
        if (kind == 1) return field<std::string_view>(name, offsets::HashedString::mString);
        return {};
    }

    const std::string* fullName() const {
        const auto* name = hashedName();
        if (!name) return nullptr;
        if (field<std::uint32_t>(name, offsets::HashedString::mStringKind) == 0) {
            return &field<std::string>(name, offsets::HashedString::mString);
        }
        if (const auto view = fullNameView(); !view.empty()) {
            thread_local std::string value;
            value.assign(view);
            return &value;
        }
        return nullptr;
    }

private:
    const std::byte* hashedName() const {
        const auto* type = static_cast<const std::byte*>(blockType());
        return type ? type + offsets::BlockType::mNameInfo + offsets::NameInfo::mFullName : nullptr;
    }
};

}
