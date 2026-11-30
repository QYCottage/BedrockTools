#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/sdk/Types.hpp>

namespace bedrocktools::sdk {

class LevelChunk;

class BlockSource {
public:
    int dimensionId() {
        return virtualCall<int>(this, offsets::VTable::BlockSource_getDimensionId);
    }

    int minHeight() const { return field<std::int16_t>(this, offsets::BlockSource::mMinHeight); }
    int maxHeight() const { return field<std::int16_t>(this, offsets::BlockSource::mMaxHeight); }

    LevelChunk* chunk(const ChunkPos& position) {
        return virtualCall<LevelChunk*>(this, offsets::BlockSource::GetChunkVtableIndex, position);
    }
};

}
