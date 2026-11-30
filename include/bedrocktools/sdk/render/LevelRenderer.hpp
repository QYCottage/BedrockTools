#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/sdk/render/ChunkMesh.hpp>
#include <bedrocktools/sdk/render/LevelRendererPlayer.hpp>

namespace bedrocktools::sdk {

class LevelRenderer {
public:
    void* renderChunkCoordinatorTable() {
        return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(this) + offsets::LevelRenderer::mRenderChunkCoordinators);
    }

    LevelRendererPlayer* playerRenderer() { return field<LevelRendererPlayer*>(this, offsets::LevelRenderer::mLevelRendererPlayer); }

    template <class Fn>
    bool forEachChunkCoordinator(Fn&& visit) {
        void* node = field<void*>(renderChunkCoordinatorTable(), offsets::HashTable::mFirstNode);
        bool visited = false;
        for (std::size_t count = 0; node && count < offsets::RenderChunkCoordinator::MaxNodes; ++count) {
            auto* next = field<void*>(node, offsets::HashNode::mNext);
            auto* coordinator = field<RenderChunkCoordinator*>(node, offsets::HashNode::mValuePointer);
            if (coordinator) {
                visit(*coordinator);
                visited = true;
            }
            node = next;
        }
        return visited;
    }
};

}
