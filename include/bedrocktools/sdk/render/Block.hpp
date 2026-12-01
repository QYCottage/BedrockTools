#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <optional>
#include <string>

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

    const std::string* fullName() const {
        auto type = reinterpret_cast<std::uintptr_t>(blockType());
        if (!type) return nullptr;
        auto hashed = type + offsets::BlockType::mNameInfo + offsets::NameInfo::mFullName;
        return reinterpret_cast<const std::string*>(hashed + offsets::HashedString::mString);
    }
};

}
