#include "lightoverlay.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include "core/WorldRenderPass.hpp"
#include "core/RenderState.hpp"
#include "core/GameHooks.hpp"
#include <bedrocktools/sdk/client/ClientInstance.hpp>
#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <new>
#include <string>
#include <vector>

using bedrocktools::sdk::BlockPos;
using bedrocktools::sdk::ClientInstance;
using bedrocktools::sdk::Level;
using bedrocktools::sdk::Player;
using bedrocktools::sdk::Vec3;


typedef void (*Tessellator_begin_t)(void* tessellator, void* debugCallback, int primitiveMode, int vertexCount, int noIndices);
typedef void (*Tessellator_color_t)(void* tessellator, float r, float g, float b, float a);
typedef void (*Tessellator_vertex_t)(void* tessellator, float x, float y, float z);
typedef void (*MeshHelpers_renderMeshImmediately_t)(void* screenContext, void* tessellator, void* material, char* pad);


typedef void* (*BlockSource_getBlock_t)(void* region, const BlockPos& pos);
typedef float (*BlockSource_getBrightness_t)(void* region, const BlockPos& pos);
typedef bool (*BlockSource_isSolidBlockingBlock_t)(void* region, const BlockPos& pos);

static BlockSource_getBlock_t s_getBlock = nullptr;
static BlockSource_getBrightness_t s_getBrightness = nullptr;
static BlockSource_isSolidBlockingBlock_t s_isSolidBlockingBlock = nullptr;

static LightOverlayModule* g_lightOverlayMod = nullptr;

static Tessellator_begin_t                s_tessBegin = nullptr;
static Tessellator_color_t                s_tessColor = nullptr;
static Tessellator_vertex_t               s_tessVertex = nullptr;
static MeshHelpers_renderMeshImmediately_t s_renderMesh = nullptr;



using GetPlayerFn = Player* (*)(ClientInstance*);
static GetPlayerFn s_getPlayer = nullptr;
static std::atomic_bool s_resetOverlay{true};

namespace {

using OverlayClock = std::chrono::steady_clock;

struct FaceLayout {
    BlockPos offset;
    Vec3 center;
    Vec3 right;
    Vec3 up;
};

constexpr std::array<FaceLayout, 6> faceLayouts{{
    {{0, 1, 0}, {0.5f, 1.05f, 0.5f}, {1, 0, 0}, {0, 0, -1}},
    {{0, -1, 0}, {0.5f, -0.05f, 0.5f}, {1, 0, 0}, {0, 0, 1}},
    {{1, 0, 0}, {1.05f, 0.5f, 0.5f}, {0, 0, -1}, {0, 1, 0}},
    {{-1, 0, 0}, {-0.05f, 0.5f, 0.5f}, {0, 0, 1}, {0, 1, 0}},
    {{0, 0, 1}, {0.5f, 0.5f, 1.05f}, {1, 0, 0}, {0, 1, 0}},
    {{0, 0, -1}, {0.5f, 0.5f, -0.05f}, {-1, 0, 0}, {0, 1, 0}}
}};

struct FaceNumber {
    std::array<Vec3, 20> vertices{};
    std::size_t count = 0;
};

constexpr void addDigit(FaceNumber& number, const FaceLayout& layout, int digit, float offset) {
    constexpr float scale = 0.4f;
    constexpr float hw = 0.3f;
    constexpr float hh = 0.4f;
    const auto emitVertex = [&](float x, float y) {
        const float right = (x + offset) * scale;
        const float up = y * scale;
        number.vertices[number.count++] = {
            layout.center.x + layout.right.x * right + layout.up.x * up,
            layout.center.y + layout.right.y * right + layout.up.y * up,
            layout.center.z + layout.right.z * right + layout.up.z * up
        };
    };
    const auto emitLine = [&](float x1, float y1, float x2, float y2) {
        emitVertex(x1, y1);
        emitVertex(x2, y2);
    };

    switch (digit) {
        case 0:
            emitLine(-hw, -hh,  hw, -hh);
            emitLine( hw, -hh,  hw,  hh);
            emitLine( hw,  hh, -hw,  hh);
            emitLine(-hw,  hh, -hw, -hh);
            emitLine(-hw, -hh,  hw,  hh);
            break;
        case 1:
            emitLine( 0.0f, -hh,  0.0f,  hh);
            emitLine(-hw, -hh,  hw, -hh);
            emitLine( 0.0f,  hh, -hw, 0.5f * hh);
            break;
        case 2:
            emitLine(-hw,  hh,  hw,  hh);
            emitLine( hw,  hh,  hw, 0.0f);
            emitLine( hw, 0.0f, -hw, 0.0f);
            emitLine(-hw, 0.0f, -hw, -hh);
            emitLine(-hw, -hh,  hw, -hh);
            break;
        case 3:
            emitLine(-hw,  hh,  hw,  hh);
            emitLine( hw,  hh,  hw, -hh);
            emitLine(-hw, -hh,  hw, -hh);
            emitLine(-hw, 0.0f,  hw, 0.0f);
            break;
        case 4:
            emitLine(-hw,  hh, -hw, 0.0f);
            emitLine(-hw, 0.0f,  hw, 0.0f);
            emitLine( hw,  hh,  hw, -hh);
            break;
        case 5:
            emitLine( hw,  hh, -hw,  hh);
            emitLine(-hw,  hh, -hw, 0.0f);
            emitLine(-hw, 0.0f,  hw, 0.0f);
            emitLine( hw, 0.0f,  hw, -hh);
            emitLine( hw, -hh, -hw, -hh);
            break;
        case 6:
            emitLine( hw,  hh, -hw,  hh);
            emitLine(-hw,  hh, -hw, -hh);
            emitLine(-hw, -hh,  hw, -hh);
            emitLine( hw, -hh,  hw, 0.0f);
            emitLine( hw, 0.0f, -hw, 0.0f);
            break;
        case 7:
            emitLine(-hw,  hh,  hw,  hh);
            emitLine( hw,  hh, -hw, -hh);
            break;
        case 8:
            emitLine(-hw, -hh,  hw, -hh);
            emitLine( hw, -hh,  hw,  hh);
            emitLine( hw,  hh, -hw,  hh);
            emitLine(-hw,  hh, -hw, -hh);
            emitLine(-hw, 0.0f,  hw, 0.0f);
            break;
        case 9:
            emitLine( hw, -hh,  hw,  hh);
            emitLine( hw,  hh, -hw,  hh);
            emitLine(-hw,  hh, -hw, 0.0f);
            emitLine(-hw, 0.0f,  hw, 0.0f);
            emitLine(-hw, -hh,  hw, -hh);
            break;
    }
}

constexpr auto faceNumbers = [] {
    std::array<std::array<FaceNumber, 16>, faceLayouts.size()> numbers{};
    for (std::size_t side = 0; side < faceLayouts.size(); ++side) {
        for (int light = 0; light < 16; ++light) {
            auto& number = numbers[side][light];
            if (light < 10) {
                addDigit(number, faceLayouts[side], light, 0.0f);
            } else {
                addDigit(number, faceLayouts[side], light / 10, -0.45f);
                addDigit(number, faceLayouts[side], light % 10, 0.45f);
            }
        }
    }
    return numbers;
}();

struct OverlayFace {
    BlockPos position;
    std::uint8_t side;
    std::uint8_t light;
};

struct ScanSettings {
    int horizontal;
    int vertical;
    bool onlyTopFace;
    bool onlySolid;
    bool operator==(const ScanSettings&) const = default;
};

class LightScan {
public:
    void update(void* region, const Level* level, BlockPos center, ScanSettings next) {
        const bool reset = s_resetOverlay.exchange(false, std::memory_order_acq_rel);
        if (reset || region != source || level != world || next != settings) {
            source = region;
            world = level;
            settings = next;
            visible.clear();
            scanning = false;
            refresh = {};
        }

        const auto now = OverlayClock::now();
        const int horizontalMove = std::max(std::abs(center.x - anchor.x), std::abs(center.z - anchor.z));
        const int verticalMove = std::abs(center.y - anchor.y);
        if ((!scanning && (now >= refresh || horizontalMove || verticalMove))
            || (scanning && (horizontalMove > std::max(2, settings.horizontal / 2)
                             || verticalMove > std::max(2, settings.vertical / 2)))) {
            begin(center);
        }
        if (!scanning) return;

        const auto deadline = now + std::chrono::microseconds{800};
        const auto stop = std::min(total, cursor + 2048);
        const int innerWidth = width - 2;
        while (cursor < stop) {
            const auto batchEnd = std::min(stop, cursor + 128);
            for (; cursor < batchEnd; ++cursor) {
                const int x = cursor % innerWidth + 1;
                const int z = (cursor / innerWidth) % innerWidth + 1;
                const int y = cursor / (innerWidth * innerWidth) + 1;
                examine(x, y, z);
            }
            if (OverlayClock::now() >= deadline) break;
        }
        if (cursor != total) return;
        visible.swap(inProgress);
        scanning = false;
        refresh = now + std::chrono::milliseconds{240};
    }

    const std::vector<OverlayFace>& faces() const {
        return visible.empty() && scanning ? inProgress : visible;
    }

private:
    void begin(BlockPos center) {
        anchor = center;
        width = settings.horizontal * 2 + 3;
        height = settings.vertical * 2 + 3;
        origin = center + BlockPos{-settings.horizontal - 1, -settings.vertical - 1, -settings.horizontal - 1};
        total = (width - 2) * (width - 2) * (height - 2);
        solid.assign(width * width * height, -1);
        light.assign(solid.size(), -1);
        inProgress.clear();
        air = !settings.onlySolid && s_getBlock ? s_getBlock(source, {0, 32767, 0}) : nullptr;
        cursor = 0;
        scanning = true;
    }

    std::size_t at(int x, int y, int z) const { return (y * width + z) * width + x; }

    bool solidAt(std::size_t index, const BlockPos& position) {
        auto& cached = solid[index];
        if (cached < 0) cached = s_isSolidBlockingBlock(source, position);
        return cached != 0;
    }

    void examine(int x, int y, int z) {
        const auto position = origin + BlockPos{x, y, z};
        if (settings.onlySolid) {
            if (!solidAt(at(x, y, z), position)) return;
        } else {
            if (!s_getBlock) return;
            if (s_getBlock(source, position) == air) return;
        }

        const std::size_t faces = settings.onlyTopFace ? 1 : faceLayouts.size();
        for (std::size_t side = 0; side < faces; ++side) {
            const auto offset = faceLayouts[side].offset;
            const auto adjacent = position + offset;
            const auto index = at(x + offset.x, y + offset.y, z + offset.z);
            if (solidAt(index, adjacent)) continue;
            auto& brightness = light[index];
            if (brightness < 0) {
                const float value = s_getBrightness(source, adjacent);
                brightness = std::isfinite(value) ? std::lround(std::clamp(value, 0.0f, 1.0f) * 15.0f) : 0;
            }
            inProgress.push_back({position, static_cast<std::uint8_t>(side), static_cast<std::uint8_t>(brightness)});
        }
    }

    void* source = nullptr;
    const Level* world = nullptr;
    const void* air = nullptr;
    ScanSettings settings{};
    OverlayClock::time_point refresh{};
    BlockPos anchor{};
    BlockPos origin{};
    int width = 0;
    int height = 0;
    int cursor = 0;
    int total = 0;
    bool scanning = false;
    std::vector<std::int8_t> solid;
    std::vector<std::int8_t> light;
    std::vector<OverlayFace> visible;
    std::vector<OverlayFace> inProgress;
};

thread_local LightScan overlayScan;

void renderOverlay(void* levelRenderer, void* screenContext) {
    if (!screenContext || !s_getPlayer || !s_tessBegin || !s_tessColor || !s_tessVertex || !s_renderMesh
        || !s_getBrightness || !s_isSolidBlockingBlock) return;

    auto* client = static_cast<ClientInstance*>(bedrocktools::core::gamehooks::clientInstance());
    if (!client || client->levelRenderer() != levelRenderer) return;
    auto* player = s_getPlayer(client);
    auto* region = client->region();
    auto* renderer = client->levelRenderer()->playerRenderer();
    if (!player || !region || !renderer) {
        s_resetOverlay.store(true, std::memory_order_release);
        return;
    }
    const auto playerPosition = player->position();
    if (!std::isfinite(playerPosition.x) || !std::isfinite(playerPosition.y) || !std::isfinite(playerPosition.z)) return;
    const BlockPos playerBlock{static_cast<int>(std::floor(playerPosition.x)), static_cast<int>(std::floor(playerPosition.y)),
                               static_cast<int>(std::floor(playerPosition.z))};

    const ScanSettings settings{
        std::clamp(g_lightOverlayMod->radiusHorizontal, 0, 64),
        std::clamp(g_lightOverlayMod->radiusVertical, 0, 32),
        g_lightOverlayMod->onlyTopFace,
        g_lightOverlayMod->onlySolidBlocks
    };
    overlayScan.update(region, player->level(), playerBlock, settings);
    if (overlayScan.faces().empty()) return;

    using bedrocktools::sdk::field;
    using namespace bedrocktools::sdk::offsets;
    auto* tessellator = field<void*>(screenContext, ScreenContext::mTessellator);
    if (!tessellator) return;
    const Vec3 camera = field<Vec3>(renderer, LevelRendererPlayer::mCamPos);
    bedrocktools::core::ScopedShaderColor shaderColor(screenContext);
    if (!shaderColor) return;
    auto* material = bedrocktools::core::selectionBoxMaterial(renderer);
    if (!material) return;

    s_tessBegin(tessellator, nullptr, 4, 0, 0);
    std::uint32_t currentColor = 0;
    bool hasColor = false;
    for (const auto& face : overlayScan.faces()) {
        const auto& block = face.position;
        if (std::abs(block.x - playerBlock.x) > settings.horizontal
            || std::abs(block.y - playerBlock.y) > settings.vertical
            || std::abs(block.z - playerBlock.z) > settings.horizontal) continue;

        const auto color = face.light <= g_lightOverlayMod->dangerThreshold
            ? g_lightOverlayMod->dangerColor : g_lightOverlayMod->safeColor;
        if (!hasColor || currentColor != color) {
            currentColor = color;
            hasColor = true;
            s_tessColor(tessellator, ((color >> 16) & 255) / 255.0f, ((color >> 8) & 255) / 255.0f,
                        (color & 255) / 255.0f, (color >> 24) / 255.0f);
        }

        const auto& number = faceNumbers[face.side][face.light];
        const Vec3 base{block.x - camera.x, block.y - camera.y, block.z - camera.z};
        for (std::size_t index = 0; index < number.count; ++index) {
            const auto& vertex = number.vertices[index];
            s_tessVertex(tessellator, base.x + vertex.x, base.y + vertex.y, base.z + vertex.z);
        }
    }
    alignas(8) std::array<char, OverlayMesh::RenderMeshDataSize> pad{};
    s_renderMesh(screenContext, tessellator, material, pad.data());
}

}

static void renderWorldOverlay(void* levelRenderer, void* screenContext) {
    if (g_lightOverlayMod && g_lightOverlayMod->enabled) {
        try {
            renderOverlay(levelRenderer, screenContext);
        } catch (const std::bad_alloc&) {
            s_resetOverlay.store(true, std::memory_order_release);
        }
    }
}

LightOverlayModule::LightOverlayModule()
    : Module("Light Overlay", "Displays the light level of blocks on their faces.") {

    showInMenu = true;
    g_lightOverlayMod = this;
}

LightOverlayModule::~LightOverlayModule() {
    if (g_lightOverlayMod == this) g_lightOverlayMod = nullptr;
}

void LightOverlayModule::onInit() {
    uintptr_t tb = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::TessellatorBegin);
    if (tb) s_tessBegin = (Tessellator_begin_t)tb;

    uintptr_t tc = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::TessellatorColor);
    if (tc) s_tessColor = (Tessellator_color_t)tc;

    uintptr_t tv = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::TessellatorVertex);
    if (tv) s_tessVertex = (Tessellator_vertex_t)tv;

    uintptr_t rm = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MeshHelpersRenderMeshImmediately2);
    if (rm) {
        s_renderMesh = (MeshHelpers_renderMeshImmediately_t)rm;
    }

    uintptr_t gb = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::BlockSourceGetBlock);
    if (gb) s_getBlock = (BlockSource_getBlock_t)gb;

    uintptr_t gbr = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::BlockSourceGetBrightness);
    if (gbr) s_getBrightness = (BlockSource_getBrightness_t)gbr;

    uintptr_t isb = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::BlockSourceIsSolidBlockingBlock);
    if (isb) s_isSolidBlockingBlock = (BlockSource_isSolidBlockingBlock_t)isb;

    s_getPlayer = reinterpret_cast<GetPlayerFn>(
        bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ClientInstanceGetLocalPlayer));
}

void LightOverlayModule::onEnable() {
    s_resetOverlay.store(true, std::memory_order_release);
    bedrocktools::core::worldrender::subscribe(bedrocktools::core::worldrender::Phase::Before, renderWorldOverlay);
}

void LightOverlayModule::onDisable() {
    s_resetOverlay.store(true, std::memory_order_release);
}

void LightOverlayModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    radiusHorizontal = j.value("radiusHorizontal", radiusHorizontal);
    radiusVertical = j.value("radiusVertical", radiusVertical);
    onlyTopFace = j.value("onlyTopFace", onlyTopFace);
    onlySolidBlocks = j.value("onlySolidBlocks", onlySolidBlocks);
    dangerThreshold = j.value("dangerThreshold", dangerThreshold);

    auto parseColor = [&](const std::string& key, uint32_t& outColor) {
        if (j.contains(key)) {
            std::string hexStr = j[key].get<std::string>();
            if (!hexStr.empty() && hexStr[0] == '#') {
                try { outColor = std::stoul(hexStr.substr(1), nullptr, 16); } catch (...) {}
            }
        }
    };

    parseColor("safeColor", safeColor);
    parseColor("dangerColor", dangerColor);
}

void LightOverlayModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["radiusHorizontal"] = radiusHorizontal;
    j["radiusVertical"] = radiusVertical;
    j["onlyTopFace"] = onlyTopFace;
    j["onlySolidBlocks"] = onlySolidBlocks;
    j["dangerThreshold"] = dangerThreshold;

    char hexS[12], hexD[12];
    snprintf(hexS, sizeof(hexS), "#%08X", safeColor);
    snprintf(hexD, sizeof(hexD), "#%08X", dangerColor);

    j["safeColor"] = std::string(hexS);
    j["dangerColor"] = std::string(hexD);
}
