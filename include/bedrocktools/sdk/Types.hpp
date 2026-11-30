#pragma once

#include <cstdint>

namespace bedrocktools::sdk {

struct Vec2 { float x; float y; };
struct Vec3 { float x; float y; float z; };
struct BlockPos {
    int x;
    int y;
    int z;

    friend constexpr BlockPos operator+(BlockPos left, BlockPos right) {
        return {left.x + right.x, left.y + right.y, left.z + right.z};
    }
};
struct ChunkPos { int x; int z; };
struct AABB { Vec3 min; Vec3 max; };
struct Color { float r; float g; float b; float a; };

}
