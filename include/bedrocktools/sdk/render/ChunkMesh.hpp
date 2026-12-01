#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <bedrocktools/sdk/offsets/Render.hpp>
#include <bedrocktools/sdk/world/BlockSource.hpp>
#include <span>
#include <vector>

namespace bedrocktools::sdk {

class MeshData {
public:
    std::span<const Vec3> positions() const {
        return field<std::vector<Vec3>>(this, offsets::MeshData::mPositions);
    }

    std::span<Vec3> mutablePositions() {
        return field<std::vector<Vec3>>(this, offsets::MeshData::mPositions);
    }

    std::span<std::uint32_t> colors() {
        return field<std::vector<std::uint32_t>>(this, offsets::MeshData::mColors);
    }

    std::span<Vec2> textureUVs() {
        return field<std::vector<Vec2>>(this, offsets::MeshData::mTextureUVs);
    }
};

class Tessellator {
public:
    MeshData& meshData() {
        auto* base = reinterpret_cast<std::byte*>(this);
        return *reinterpret_cast<MeshData*>(base + offsets::Tessellator::mMeshData);
    }
};

class RenderChunkBuilder {
public:
    BlockSource* region() const {
        const auto* blockTessellator = field<const void*>(this, offsets::RenderChunkBuilder::mBlockTessellator);
        return blockTessellator
            ? field<BlockSource*>(blockTessellator, offsets::BlockTessellator::mRegion)
            : nullptr;
    }

    Tessellator* tessellator() const {
        return field<Tessellator*>(this, offsets::RenderChunkBuilder::mTessellator);
    }
};

class RenderChunkGeometry {
public:
    BlockPos position() const { return field<BlockPos>(this, offsets::RenderChunkGeometry::mPosition); }
};

class RenderChunkCoordinator {
public:
    int dimensionId() const { return field<int>(this, offsets::RenderChunkCoordinator::mDimensionId); }
};

}
