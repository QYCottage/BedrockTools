#pragma once

#include <cstddef>
#include <cstdint>

namespace bedrocktools::sdk::offsets {

namespace EntityContext {
inline constexpr std::size_t mRegistry = 0x8;
inline constexpr std::size_t mEntity = 0x10;
}

namespace EntityRegistry {
inline constexpr std::size_t mBucketsBegin = 0x38;
inline constexpr std::size_t mBucketsEnd = 0x40;
inline constexpr std::size_t mNodesBegin = 0x50;
inline constexpr std::size_t mNodesEnd = 0x58;
}

namespace EntityRegistryNode {
inline constexpr std::size_t Size = 0x20;
inline constexpr std::size_t mNext = 0x0;
inline constexpr std::size_t mComponentId = 0x8;
inline constexpr std::size_t mStorage = 0x10;
}

namespace EntityStorage {
inline constexpr std::size_t mSparseBegin = 0x8;
inline constexpr std::size_t mSparseEnd = 0x10;
inline constexpr std::size_t mPayloadBegin = 0x50;
inline constexpr std::size_t mPayloadEnd = 0x58;
inline constexpr std::size_t SparsePageSize = 2048;
inline constexpr std::size_t PackedPageSize = 128;
inline constexpr std::uint32_t IndexMask = 0x3FFFF;
inline constexpr std::uint32_t GenerationMask = 0xFFFC0000;
}

namespace ActorEquipment {
inline constexpr std::uint32_t ComponentId = 0xB06141A9;
}

namespace MoveInput {
inline constexpr std::uint32_t ComponentId = 0x018B1887;
inline constexpr std::size_t Size = 0x64;
inline constexpr std::size_t mCameraOrientation = 0x54;
inline constexpr std::size_t mFlags = 0x60;
}

}
