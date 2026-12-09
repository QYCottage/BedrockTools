#pragma once

#include <bedrocktools/sdk/Functions.hpp>
#include <bedrocktools/sdk/Memory.hpp>
#include <array>
#include <bedrocktools/sdk/Types.hpp>
#include <bedrocktools/sdk/offsets/World.hpp>
#include <bedrocktools/sdk/render/Block.hpp>
#include <span>

namespace bedrocktools::sdk {

class SubChunkStorage {
public:
    std::span<const Block* const> palette() const {
        using GetPalette = Span<const Block* const> (*)(const SubChunkStorage*);
        const auto* shape = storageShape();
        if (!shape) return {};
        const auto target = reinterpret_cast<GetPalette>(shape->palette);
        return target ? target(this).view() : std::span<const Block* const>{};
    }

    std::span<const std::uint32_t> packedWords() const {
        using GetWords = Span<const std::uint32_t> (*)(const SubChunkStorage*);
        const auto* shape = storageShape();
        if (!shape || !shape->bits) return {};
        const auto target = reinterpret_cast<GetWords>(shape->words);
        return target ? target(this).view() : std::span<const std::uint32_t>{};
    }

    std::size_t bitsPerElement() const {
        const auto* shape = storageShape();
        return shape ? shape->bits : 0;
    }

private:
    struct StorageShape {
        std::uintptr_t type;
        std::uintptr_t words;
        std::uintptr_t palette;
        std::size_t bits;
    };

    const StorageShape* storageShape() const {
        const auto* runtime = api::find();
        if (!runtime) return nullptr;
        using Id = memory::SignatureId;
        static const auto shapes = [runtime] {
            const auto shape = [runtime](Id type, Id words, Id palette, std::size_t bits) {
                return StorageShape{resolveArm64Address(api::resolve(type, runtime)),
                                    api::resolve(words, runtime), api::resolve(palette, runtime), bits};
            };
            return std::array{
                shape(Id::SubChunkStorageType0, Id::SubChunkStorageWords0, Id::SubChunkStoragePalette0, 0),
                shape(Id::SubChunkStorageType1, Id::SubChunkStorageWords1, Id::SubChunkStoragePalette1, 1),
                shape(Id::SubChunkStorageType2, Id::SubChunkStorageWords2, Id::SubChunkStoragePalette2, 2),
                shape(Id::SubChunkStorageType3, Id::SubChunkStorageWords3, Id::SubChunkStoragePalette3, 3),
                shape(Id::SubChunkStorageType4, Id::SubChunkStorageWords4, Id::SubChunkStoragePalette4, 4),
                shape(Id::SubChunkStorageType5, Id::SubChunkStorageWords5, Id::SubChunkStoragePalette5, 5),
                shape(Id::SubChunkStorageType6, Id::SubChunkStorageWords6, Id::SubChunkStoragePalette6, 6),
                shape(Id::SubChunkStorageType8, Id::SubChunkStorageWords8, Id::SubChunkStoragePalette8, 8),
                shape(Id::SubChunkStorageType16, Id::SubChunkStorageWords16, Id::SubChunkStoragePalette16, 16),
            };
        }();
        const auto type = field<std::uintptr_t>(this, 0);
        if (!type) return nullptr;
        for (const auto& shape : shapes) {
            if (shape.type == type) return &shape;
        }
        return nullptr;
    }

    template <class Element>
    struct Span {
        Element* data;
        std::size_t size;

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
        const auto bytes = storage.end - storage.begin;
        if (bytes % offsets::SubChunk::Size || bytes / offsets::SubChunk::Size > 256) return nullptr;
        const auto size = bytes / offsets::SubChunk::Size;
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
