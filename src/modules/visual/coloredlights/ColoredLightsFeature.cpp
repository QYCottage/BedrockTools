#include "ColoredLightsFeature.hpp"

#include "core/TerrainBuild.hpp"
#include "core/memory/Hooks.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/world/Chunk.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <new>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace bedrocktools::feature::coloredlights {
namespace {

using sdk::Block;
using sdk::BlockPos;
using sdk::BlockSource;
using sdk::Vec3;
using memory::SignatureId;

enum class LightColor : std::uint8_t { Redstone, Soul, Sea, Warm, Purple, Green, Pale, Count };
constexpr auto colorCount = static_cast<std::size_t>(LightColor::Count);
constexpr std::array<std::uint32_t, colorCount - 1> defaultColors{
    0xFF321F, 0x438DFF, 0x59D7FF, 0xFFB45C, 0xB970FF, 0x72F29A
};

constexpr int sectionSize = 16;
constexpr int gridStep = 2;
constexpr int gridSide = sectionSize / gridStep + 1;
constexpr int gridSize = gridSide * gridSide * gridSide;

struct Lighting {
    float strength;
    float radiusScale;
    bool throughWalls;
    std::array<Vec3, colorCount> colors;

    bool operator==(const Lighting& other) const {
        return strength == other.strength && radiusScale == other.radiusScale && throughWalls == other.throughWalls
            && std::equal(colors.begin(), colors.end(), other.colors.begin(), [](Vec3 left, Vec3 right) {
                return left.x == right.x && left.y == right.y && left.z == right.z;
            });
    }
};

struct Emitter {
    int emission = 0;
    LightColor color = LightColor::Warm;

    bool operator==(const Emitter&) const = default;
};

struct LightSource {
    BlockPos min{};
    BlockPos max{};
    Emitter emitter{};
};

struct Blend {
    float r;
    float g;
    float b;
    float amount;
};

struct LightSample {
    float r = 0;
    float g = 0;
    float b = 0;
    float weight = 0;
    float saturation = 0;

    void add(Vec3 color, float remaining, int emission, float transmission) {
        const float contribution = remaining * transmission;
        r += color.x * contribution;
        g += color.y * contribution;
        b += color.z * contribution;
        weight += contribution;
        saturation = std::max(saturation, contribution / static_cast<float>(emission));
    }

    Blend blend(float strength) const {
        if (weight < 0.015f) return {};
        const float amount = std::min(1.0f, saturation * strength);
        const float scale = amount / weight;
        return {r * scale, g * scale, b * scale, amount};
    }
};

struct WallLight {
    BlockPos position{};
    Emitter emitter{};
    float remaining = 0;
};

struct WallSamples {
    std::array<WallLight, 8> lights{};
    std::size_t count = 0;
    std::size_t weakest = 0;

    void add(BlockPos source, Emitter emitter, float remaining) {
        if (count < lights.size()) {
            lights[count++] = {source, emitter, remaining};
            if (remaining < lights[weakest].remaining) weakest = count - 1;
            return;
        }
        if (remaining <= lights[weakest].remaining) return;

        lights[weakest] = {source, emitter, remaining};
        weakest = 0;
        for (std::size_t index = 1; index < count; ++index) {
            if (lights[index].remaining < lights[weakest].remaining) weakest = index;
        }
    }
};

using OffsetFn = void (*)(sdk::Tessellator*, float, float, float);
using BlockChangedFn = void (*)(sdk::RenderChunkCoordinator*, BlockSource*, const BlockPos*, unsigned,
                               const Block*, const Block*, int, const void*, std::uint8_t, void*);
using SubChunkLoadedFn = void (*)(sdk::RenderChunkCoordinator*, void*, const sdk::LevelChunk*, std::int16_t, bool);
using SetDirtyFn = void (*)(sdk::RenderChunkCoordinator*, const BlockPos*, const BlockPos*, bool, bool, bool);
using IsSolidAtFn = bool (*)(BlockSource*, const BlockPos*);
using IsSolidBlockFn = bool (*)(const Block*);
using GetChunkFn = sdk::LevelChunk* (*)(BlockSource*, const sdk::ChunkPos&);

OffsetFn originalOffset = nullptr;
BlockChangedFn originalBlockChanged = nullptr;
SubChunkLoadedFn originalSubChunkLoaded = nullptr;
SetDirtyFn setDirty = nullptr;
IsSolidAtFn isSolidAt = nullptr;
IsSolidBlockFn isSolidBlock = nullptr;
GetChunkFn getChunk = nullptr;
hooks::Handle offsetHook = nullptr;
hooks::Handle blockChangeHook = nullptr;
hooks::Handle subChunkLoadHook = nullptr;
std::atomic_bool active{false};
std::shared_ptr<const Lighting> settings;

std::uint32_t parseColor(std::string_view text, std::uint32_t fallback) {
    if (text.starts_with('#')) text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 8) return fallback;
    std::uint32_t result = 0;
    for (const char ch : text) {
        result <<= 4;
        if (ch >= '0' && ch <= '9') result |= ch - '0';
        else if (ch >= 'a' && ch <= 'f') result |= ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') result |= ch - 'A' + 10;
        else return fallback;
    }
    return text.size() == 8 ? result >> 8 : result;
}

Vec3 unpackColor(std::uint32_t color) {
    return {((color >> 16) & 0xFF) / 255.0f, ((color >> 8) & 0xFF) / 255.0f, (color & 0xFF) / 255.0f};
}

std::shared_ptr<const Lighting> currentLighting() {
    if (!active.load(std::memory_order_acquire)) return {};
    auto lighting = std::atomic_load_explicit(&settings, std::memory_order_acquire);
    return lighting && lighting->strength > 0.001f ? lighting : nullptr;
}

Emitter getEmitter(const Block* block) {
    if (!block) return {};
    const int emission = block->lightEmission();
    if (emission <= 0 || emission > 15) return {};
    auto name = block->fullNameView();
    if (name.empty() || name.size() > 256) return {};
    const auto separator = name.find(':');
    if (separator != std::string_view::npos) name.remove_prefix(separator + 1);

    const auto has = [name](std::string_view part) { return name.find(part) != std::string_view::npos; };
    if (name == "light_block") return {};
    if (has("redstone_torch") || has("redstone_lamp") || has("redstone_ore"))
        return {emission, LightColor::Redstone};
    if (has("soul_torch") || has("soul_lantern") || has("soul_campfire") || name == "soul_fire")
        return {emission, LightColor::Soul};
    if (name == "sea_lantern" || name == "conduit" || has("sea_pickle"))
        return {emission, LightColor::Sea};
    if (has("copper_torch") || has("copper_lantern") || has("verdant_froglight") || name == "glow_lichen"
        || has("cave_vines") || has("end_portal_frame"))
        return {emission, LightColor::Green};
    if (has("pearlescent_froglight") || has("amethyst") || has("portal") || has("respawn_anchor") || has("sculk"))
        return {emission, LightColor::Purple};
    if (name == "end_rod" || name == "beacon") return {emission, LightColor::Pale};
    return {emission, LightColor::Warm};
}

int gap(int position, int minimum, int maximum) {
    return std::max({minimum - position, position - maximum, 0});
}

std::size_t gridIndex(int x, int y, int z) {
    return (y * gridSide + z) * gridSide + x;
}

class WallOcclusion {
public:
    WallOcclusion(BlockSource* region, BlockPos origin) : region(region), origin(origin) {}

    bool solidAt(BlockPos position) {
        constexpr unsigned bias = 24;
        const auto x = static_cast<unsigned>(position.x - origin.x) + bias;
        const auto y = static_cast<unsigned>(position.y - origin.y) + bias;
        const auto z = static_cast<unsigned>(position.z - origin.z) + bias;
        if ((x | y | z) >= 64) return isSolidAt(region, &position);

        const std::uint32_t key = ((x << 12) | (y << 6) | z) + 1;
        auto& slot = samples[(key * 2654435761u) >> 20];
        if ((slot >> 1) != key) {
            slot = (key << 1) | static_cast<std::uint32_t>(isSolidAt(region, &position));
        }
        return (slot & 1u) != 0;
    }

private:
    BlockSource* region;
    BlockPos origin;
    std::array<std::uint32_t, 4096> samples{};
};

float wallTransmission(WallOcclusion& walls, BlockPos target, BlockPos light) {
    const Vec3 end{light.x + 0.5f, light.y + 0.5f, light.z + 0.5f};
    Vec3 delta{end.x - target.x, end.y - target.y, end.z - target.z};
    const float distance = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
    if (distance <= 1.0f) return 1.0f;
    const int steps = static_cast<int>(std::ceil(distance * 1.25f));
    delta = {delta.x / steps, delta.y / steps, delta.z / steps};
    BlockPos previous = target;
    float transmission = 1.0f;
    for (int step = 1; step < steps; ++step) {
        const BlockPos position{
            static_cast<int>(std::floor(target.x + delta.x * step)),
            static_cast<int>(std::floor(target.y + delta.y * step)),
            static_cast<int>(std::floor(target.z + delta.z * step))
        };
        if ((position.x == previous.x && position.y == previous.y && position.z == previous.z)
            || (position.x == light.x && position.y == light.y && position.z == light.z)) continue;
        previous = position;
        if (walls.solidAt(position)) {
            transmission *= 0.3f;
            if (transmission <= 0.1f) return 0.1f;
        }
    }
    return transmission;
}

class LightField {
public:
    LightField(BlockSource* region, BlockPos origin, const Lighting& settings)
        : region(region), origin(origin), settings(settings) {}

    void add(const LightSource& source) {
        const float reach = source.emitter.emission * settings.radiusScale;
        const auto radius = static_cast<int>(std::ceil(reach));
        const auto lower = [radius](int low, int base) { return std::clamp((low - base - radius) / gridStep, 0, gridSide - 1); };
        const auto upper = [radius](int high, int base) { return std::clamp((high + 1 - base + radius) / gridStep, 0, gridSide - 1); };
        const auto color = settings.colors[static_cast<std::size_t>(source.emitter.color)];
        const float inverseScale = 1.0f / settings.radiusScale;

        for (int y = lower(source.min.y, origin.y); y <= upper(source.max.y, origin.y); ++y) {
            const int worldY = origin.y + y * gridStep;
            const int dy = gap(worldY, source.min.y, source.max.y + 1);
            if (dy >= reach) continue;

            for (int z = lower(source.min.z, origin.z); z <= upper(source.max.z, origin.z); ++z) {
                const int worldZ = origin.z + z * gridStep;
                const int yz = dy + gap(worldZ, source.min.z, source.max.z + 1);
                if (yz >= reach) continue;

                for (int x = lower(source.min.x, origin.x); x <= upper(source.max.x, origin.x); ++x) {
                    const int worldX = origin.x + x * gridStep;
                    const int distance = yz + gap(worldX, source.min.x, source.max.x + 1);
                    if (distance >= reach) continue;
                    const auto index = gridIndex(x, y, z);
                    const float remaining = source.emitter.emission - distance * inverseScale;
                    if (!samples) samples.emplace();
                    if (settings.throughWalls) {
                        (*samples)[index].add(color, remaining, source.emitter.emission, 1.0f);
                        continue;
                    }
                    if (wallSamples.empty()) wallSamples.resize(gridSize);
                    const BlockPos nearest{
                        std::clamp(worldX, source.min.x, source.max.x),
                        std::clamp(worldY, source.min.y, source.max.y),
                        std::clamp(worldZ, source.min.z, source.max.z)
                    };
                    wallSamples[index].add(nearest, source.emitter, remaining);
                }
            }
        }
    }

    bool finish() {
        if (!samples) return false;

        if (!wallSamples.empty()) {
            WallOcclusion walls(region, origin);
            for (int y = 0; y < gridSide; ++y) {
                for (int z = 0; z < gridSide; ++z) {
                    for (int x = 0; x < gridSide; ++x) {
                        const auto index = gridIndex(x, y, z);
                        const auto& wall = wallSamples[index];
                        const auto target = origin + BlockPos{x * gridStep, y * gridStep, z * gridStep};
                        for (std::size_t sample = 0; sample < wall.count; ++sample) {
                            const auto& light = wall.lights[sample];
                            const auto color = settings.colors[static_cast<std::size_t>(light.emitter.color)];
                            (*samples)[index].add(color, light.remaining, light.emitter.emission,
                                               wallTransmission(walls, target, light.position));
                        }
                    }
                }
            }
        }

        for (std::size_t index = 0; index < blends.size(); ++index) {
            blends[index] = (*samples)[index].blend(settings.strength);
        }
        return true;
    }

    Blend at(Vec3 position) const {
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)
            || position.x < -1.0f || position.y < -1.0f || position.z < -1.0f
            || position.x > 17.0f || position.y > 17.0f || position.z > 17.0f) return {};

        const float x = std::clamp(position.x / gridStep, 0.0f, static_cast<float>(gridSide - 1));
        const float y = std::clamp(position.y / gridStep, 0.0f, static_cast<float>(gridSide - 1));
        const float z = std::clamp(position.z / gridStep, 0.0f, static_cast<float>(gridSide - 1));
        const int x0 = std::min(static_cast<int>(x), gridSide - 2);
        const int y0 = std::min(static_cast<int>(y), gridSide - 2);
        const int z0 = std::min(static_cast<int>(z), gridSide - 2);
        const float fx = x - x0;
        const float fy = y - y0;
        const float fz = z - z0;

        const Blend lowerFront = mix(blends[gridIndex(x0, y0, z0)], blends[gridIndex(x0 + 1, y0, z0)], fx);
        const Blend lowerBack = mix(blends[gridIndex(x0, y0, z0 + 1)], blends[gridIndex(x0 + 1, y0, z0 + 1)], fx);
        const Blend upperFront = mix(blends[gridIndex(x0, y0 + 1, z0)], blends[gridIndex(x0 + 1, y0 + 1, z0)], fx);
        const Blend upperBack = mix(blends[gridIndex(x0, y0 + 1, z0 + 1)], blends[gridIndex(x0 + 1, y0 + 1, z0 + 1)], fx);
        return mix(mix(lowerFront, lowerBack, fz), mix(upperFront, upperBack, fz), fy);
    }

private:
    static Blend mix(const Blend& first, const Blend& second, float amount) {
        return {first.r + (second.r - first.r) * amount, first.g + (second.g - first.g) * amount,
                first.b + (second.b - first.b) * amount, first.amount + (second.amount - first.amount) * amount};
    }

    BlockSource* region;
    BlockPos origin;
    const Lighting& settings;
    std::optional<std::array<LightSample, gridSize>> samples;
    std::array<Blend, gridSize> blends;
    std::vector<WallSamples> wallSamples;
};

class SectionEmitters {
public:
    void read(const sdk::SubChunkStorage& storage, BlockPos origin, LightField& field) {
        const auto palette = storage.palette();
        if (palette.empty()) return;

        const auto bits = storage.bitsPerElement();
        if (bits == 0) {
            const auto emitter = getEmitter(palette.front());
            if (emitter.emission) field.add({origin, origin + BlockPos{15, 15, 15}, emitter});
            return;
        }
        if (bits > 16) return;

        paletteEmitters.clear();
        bool found = false;
        for (const auto* block : palette) {
            const auto emitter = getEmitter(block);
            paletteEmitters.push_back(emitter);
            found |= emitter.emission != 0;
        }
        if (!found) return;

        const auto words = storage.packedWords();
        const auto perWord = 32 / bits;
        const auto mask = (1u << bits) - 1u;
        if (words.size() < (4096 + perWord - 1) / perWord) return;

        count = 0;
        dense.clear();
        for (std::size_t index = 0; index < 4096;) {
            std::uint32_t packed = words[index / perWord];
            for (std::size_t slot = 0; slot < perWord && index < 4096; ++slot, ++index, packed >>= bits) {
                const auto paletteIndex = packed & mask;
                if (paletteIndex >= paletteEmitters.size()) continue;
                const auto emitter = paletteEmitters[paletteIndex];
                if (emitter.emission == 0) continue;
                const BlockPos local{static_cast<int>(index >> 8), static_cast<int>(index & 15),
                                     static_cast<int>((index >> 4) & 15)};
                const auto position = origin + local;
                add({position, position, emitter});
            }
        }

        if (dense.empty()) {
            for (std::size_t index = 0; index < count; ++index) field.add(sparse[index]);
        } else {
            for (const auto& source : dense) {
                if (source.emitter.emission) field.add(source);
            }
        }
    }

private:
    void add(const LightSource& source) {
        if (count < sparse.size()) {
            sparse[count++] = source;
            return;
        }
        if (dense.empty()) {
            dense.resize(64 * colorCount);
            for (const auto& light : sparse) addDense(light);
        }
        addDense(source);
    }

    void addDense(const LightSource& source) {
        const auto& position = source.min;
        const int x = (position.x & 15) >> 2;
        const int y = (position.y & 15) >> 2;
        const int z = (position.z & 15) >> 2;
        auto& group = dense[((y * 4 + z) * 4 + x) * colorCount + static_cast<std::size_t>(source.emitter.color)];
        if (!group.emitter.emission) {
            group = source;
            return;
        }
        group.min = {std::min(group.min.x, position.x), std::min(group.min.y, position.y), std::min(group.min.z, position.z)};
        group.max = {std::max(group.max.x, position.x), std::max(group.max.y, position.y), std::max(group.max.z, position.z)};
        group.emitter.emission = std::max(group.emitter.emission, source.emitter.emission);
    }

    std::array<LightSource, 80> sparse{};
    std::size_t count = 0;
    std::vector<LightSource> dense;
    std::vector<Emitter> paletteEmitters;
};

void gather(BlockSource& region, BlockPos origin, int reach, LightField& field) {
    const int firstY = std::max(region.minHeight() >> 4, (origin.y - reach) >> 4);
    const int lastY = std::min((region.maxHeight() - 1) >> 4, (origin.y + sectionSize + reach) >> 4);
    const int firstX = (origin.x - reach) >> 4;
    const int lastX = (origin.x + sectionSize + reach) >> 4;
    const int firstZ = (origin.z - reach) >> 4;
    const int lastZ = (origin.z + sectionSize + reach) >> 4;
    SectionEmitters emitters;

    const auto separation = [](int current, int low, int high) {
        return std::max({low - current - sectionSize, current - high, 0});
    };
    for (int z = firstZ; z <= lastZ; ++z) {
        for (int x = firstX; x <= lastX; ++x) {
            const int baseX = x * sectionSize;
            const int baseZ = z * sectionSize;
            const int horizontalGap = separation(baseX, origin.x, origin.x + sectionSize)
                                    + separation(baseZ, origin.z, origin.z + sectionSize);
            if (horizontalGap >= reach) continue;
            const auto* chunk = getChunk(&region, {x, z});
            if (!chunk) continue;
            const int chunkMinY = chunk->min().y >> 4;
            for (int y = firstY; y <= lastY; ++y) {
                const int baseY = y * sectionSize;
                if (horizontalGap + separation(baseY, origin.y, origin.y + sectionSize) >= reach) continue;
                if (const auto* storage = chunk->primaryStorage(y - chunkMinY)) {
                    emitters.read(*storage, {baseX, baseY, baseZ}, field);
                }
            }
        }
    }
}

std::uint32_t tint(std::uint32_t packed, const Blend& blend) {
    if (blend.amount <= 0.001f) return packed;
    const auto red = static_cast<float>(packed & 0xFF);
    const auto green = static_cast<float>((packed >> 8) & 0xFF);
    const auto blue = static_cast<float>((packed >> 16) & 0xFF);
    const auto keep = 1.0f - blend.amount;
    const auto channel = [keep](float base, float color) {
        return static_cast<std::uint32_t>(std::clamp(base * (keep + color) + 0.5f, 0.0f, 255.0f));
    };
    return (packed & 0xFF000000u) | (channel(blue, blend.b) << 16)
        | (channel(green, blend.g) << 8) | channel(red, blend.r);
}

void tintChunk(const core::terrain::Build& build, sdk::Tessellator& tessellator, const Lighting& lighting) {
    auto& mesh = tessellator.meshData();
    const auto positions = mesh.positions();
    auto colors = mesh.colors();
    if (positions.empty() || colors.size() != positions.size()) return;

    const BlockPos origin = build.geometry->position();
    if ((origin.x | origin.y | origin.z) & 15) return;
    auto* region = build.builder->region();
    if (!region) return;
    LightField field(region, origin, lighting);
    gather(*region, origin, static_cast<int>(std::ceil(15.0f * lighting.radiusScale)), field);
    if (!field.finish()) return;
    for (std::size_t index = 0; index < colors.size(); ++index) {
        colors[index] = tint(colors[index], field.at(positions[index]));
    }
}

void finishMesh(sdk::Tessellator* tessellator, float x, float y, float z) {
    const auto* build = core::terrain::current();
    if (build && tessellator && x == 0.0f && y == 0.0f && z == 0.0f && build->builder->tessellator() == tessellator) {
        if (const auto lighting = currentLighting()) {
            try {
                tintChunk(*build, *tessellator, *lighting);
            } catch (const std::bad_alloc&) {
            }
        }
    }
    originalOffset(tessellator, x, y, z);
}

void invalidate(sdk::RenderChunkCoordinator* coordinator, BlockPos min, BlockPos max, int reach) {
    const BlockPos end = max + BlockPos{1, 1, 1};
    const int radius = reach - 1;
    const auto separation = [](int sectionOrigin, int first, int last) {
        return std::max({first - (sectionOrigin + sectionSize), sectionOrigin - last, 0});
    };
    for (int z = (min.z - radius - 1) >> 4; z <= (end.z + radius) >> 4; ++z) {
        const int worldZ = z * sectionSize;
        const int remainingZ = radius - separation(worldZ, min.z, end.z);
        for (int y = (min.y - remainingZ - 1) >> 4; y <= (end.y + remainingZ) >> 4; ++y) {
            const int worldY = y * sectionSize;
            const int remainingX = remainingZ - separation(worldY, min.y, end.y);
            const int firstX = (min.x - remainingX - 1) >> 4;
            const int lastX = (end.x + remainingX) >> 4;
            const BlockPos first{firstX * sectionSize, worldY, worldZ};
            const BlockPos last{lastX * sectionSize, worldY, worldZ};
            setDirty(coordinator, &first, &last, true, false, false);
        }
    }
}

void blockChanged(sdk::RenderChunkCoordinator* coordinator, BlockSource* source, const BlockPos* pos,
                  unsigned layer, const Block* block, const Block* oldBlock, int flags,
                  const void* sync, std::uint8_t target, void* actor) {
    originalBlockChanged(coordinator, source, pos, layer, block, oldBlock, flags, sync, target, actor);
    if (target || layer != 0 || !source || !pos || block == oldBlock) return;
    const auto lighting = currentLighting();
    if (!lighting || coordinator->dimensionId() != source->dimensionId()) return;

    const auto current = getEmitter(block);
    const auto previous = getEmitter(oldBlock);
    const bool changedEmitter = current != previous && (current.emission || previous.emission);
    const bool changedWall = !lighting->throughWalls && (!isSolidBlock || !block || !oldBlock
        || isSolidBlock(block) != isSolidBlock(oldBlock));
    if (!changedEmitter && !changedWall) return;

    const int emission = changedWall ? 15 : std::max(current.emission, previous.emission);
    const int reach = static_cast<int>(std::ceil(emission * lighting->radiusScale));
    invalidate(coordinator, *pos, *pos, reach);
}

void subChunkLoaded(sdk::RenderChunkCoordinator* coordinator, void* source, const sdk::LevelChunk* chunk,
                    std::int16_t sectionY, bool changedVisibility) {
    originalSubChunkLoaded(coordinator, source, chunk, sectionY, changedVisibility);
    const auto lighting = currentLighting();
    if (!lighting || !chunk) return;

    const auto* storage = chunk->primaryStorage(sectionY - (chunk->min().y >> 4));
    if (!storage) return;
    int emission = 0;
    for (const auto* block : storage->palette()) {
        emission = std::max(emission, getEmitter(block).emission);
    }
    if (!emission) return;
    const auto pos = chunk->position();
    const BlockPos first{pos.x * sectionSize, sectionY * sectionSize, pos.z * sectionSize};
    const int reach = static_cast<int>(std::ceil(emission * lighting->radiusScale));
    invalidate(coordinator, first, first + BlockPos{15, 15, 15}, reach);
}

template <class Function>
bool installHook(SignatureId id, Function detour, Function& original, hooks::Handle& handle) {
    if (handle) return true;
    const auto address = memory::resolve(id);
    if (!address) return false;
    handle = hooks::install(reinterpret_cast<void*>(address), reinterpret_cast<void*>(detour),
                            reinterpret_cast<void**>(&original));
    return handle != nullptr;
}

}

bool install(const Settings& input) {
    if (!core::terrain::install()) return false;
    setDirty = reinterpret_cast<SetDirtyFn>(memory::resolve(SignatureId::RenderChunkCoordinatorSetDirty));
    isSolidAt = reinterpret_cast<IsSolidAtFn>(memory::resolve(SignatureId::BlockSourceIsSolidBlockingBlock));
    isSolidBlock = reinterpret_cast<IsSolidBlockFn>(memory::resolve(SignatureId::BlockIsSolidBlocking));
    getChunk = reinterpret_cast<GetChunkFn>(memory::resolve(SignatureId::BlockSourceGetChunk));
    if (!setDirty || !isSolidAt || !getChunk
        || !installHook(SignatureId::TessellatorSetPostTransformOffset, finishMesh, originalOffset, offsetHook)
        || !installHook(SignatureId::RenderChunkCoordinatorOnBlockChanged, blockChanged, originalBlockChanged, blockChangeHook)
        || !installHook(SignatureId::RenderChunkCoordinatorOnSubChunkLoaded, subChunkLoaded, originalSubChunkLoaded, subChunkLoadHook)) return false;
    updateSettings(input);
    setActive(true);
    return true;
}

void setActive(bool enable) {
    if (active.exchange(enable, std::memory_order_acq_rel) != enable) core::terrain::requestRebuild();
}

void updateSettings(const Settings& input) {
    auto next = std::make_shared<Lighting>();
    next->strength = std::isfinite(input.colorIntensity) ? std::clamp(input.colorIntensity, 0.0f, 1.0f) : 0.85f;
    next->radiusScale = std::isfinite(input.lightSpread) ? std::clamp(input.lightSpread, 0.5f, 1.5f) : 1.0f;
    next->throughWalls = input.lightThroughWalls;
    const std::array<std::string_view, defaultColors.size()> custom{
        input.redstoneColor, input.soulColor, input.seaColor, input.warmColor, input.purpleColor, input.greenColor
    };
    for (std::size_t index = 0; index < defaultColors.size(); ++index) {
        next->colors[index] = unpackColor(input.customizeColors ? parseColor(custom[index], defaultColors[index]) : defaultColors[index]);
    }
    const auto cool = next->colors[static_cast<std::size_t>(LightColor::Sea)];
    next->colors[static_cast<std::size_t>(LightColor::Pale)] =
        {0.76f + cool.x * 0.24f, 0.76f + cool.y * 0.24f, 0.76f + cool.z * 0.24f};
    const auto current = std::atomic_load_explicit(&settings, std::memory_order_acquire);
    if (current && *next == *current) return;
    std::shared_ptr<const Lighting> updated = std::move(next);
    std::atomic_store_explicit(&settings, std::move(updated), std::memory_order_release);
    if (active.load(std::memory_order_acquire)) core::terrain::requestRebuild(std::chrono::milliseconds{80});
}

}
