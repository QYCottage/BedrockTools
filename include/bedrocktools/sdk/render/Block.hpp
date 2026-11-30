#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <string>

namespace bedrocktools::sdk {

class Block {
public:
    std::uint8_t lightEmission() const { return field<std::uint8_t>(this, offsets::Block::mLightEmission); }
    void* blockType() const { return field<void*>(this, offsets::Block::mBlockType); }

    const std::string* fullName() const {
        auto type = reinterpret_cast<std::uintptr_t>(blockType());
        if (!type) return nullptr;
        auto hashed = type + offsets::BlockType::mNameInfo + offsets::NameInfo::mFullName;
        return reinterpret_cast<const std::string*>(hashed + offsets::HashedString::mString);
    }
};

}
