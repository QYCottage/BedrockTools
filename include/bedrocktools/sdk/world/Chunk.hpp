#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <bedrocktools/sdk/offsets/World.hpp>
#include <bedrocktools/sdk/render/Block.hpp>
#include <span>

namespace bedrocktools::sdk {

class SubChunkStorage {
public:
    std::span<const Block* const> palette() const {
        const auto native = virtualCall<Span<const Block* const>>(const_cast<SubChunkStorage*>(this),
            offsets::SubChunkStorage::PaletteVtableIndex);
        return native.view();
    }

    std::span<const std::uint32_t> packedWords() const {
        const auto native = virtualCall<Span<const std::uint32_t>>(const_cast<SubChunkStorage*>(this),
            offsets::SubChunkStorage::PackedWordsVtableIndex);
        return native.view();
    }

    std::size_t bitsPerElement() const {
        return virtualCall<std::size_t>(const_cast<SubChunkStorage*>(this),
            offsets::SubChunkStorage::BitsPerElementVtableIndex);
    }

private:
    template <class Element>
    struct Span {
        std::size_t size;
        Element* data;

        std::span<Element> view() const {
            return data && size <= 4096 ? std::span<Element>{data, size} : std::span<Element>{};
        }
    };
};

class LevelChunk {
public:
    BlockPos min() const { return field<BlockPos>(this, offsets::LevelChunk::mMin); }
    ChunkPos position() const { return field<ChunkPos>(this, offsets::LevelChunk::mPosition); }

    const SubChunkStorage* primaryStorage(int relativeSection) const {
        const auto& storage = field<SubChunks>(this, offsets::LevelChunk::mSubChunks);
        if (relativeSection < 0 || !storage.begin || storage.end < storage.begin) return nullptr;
        const auto size = (storage.end - storage.begin) / offsets::SubChunk::Size;
        if (static_cast<std::size_t>(relativeSection) >= size) return nullptr;
        const auto* section = reinterpret_cast<const void*>(
            storage.begin + relativeSection * offsets::SubChunk::Size);
        return field<const SubChunkStorage*>(section, offsets::SubChunk::mBlocksReadPtr);
    }

private:
    struct SubChunks {
        std::uintptr_t begin;
        std::uintptr_t end;
    };
};

}
