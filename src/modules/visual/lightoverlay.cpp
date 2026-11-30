#include "lightoverlay.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include "core/memory/Hooks.hpp"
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
#include <cstring>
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

struct HashedString {
    uint64_t mStrHash;
    std::string mStr;
    mutable const HashedString* mLastMatch;

    HashedString() : mStrHash(0), mStr(), mLastMatch(nullptr) {}
    explicit HashedString(const char* str) : mLastMatch(nullptr) {
        mStr = str ? str : "";
        mStrHash = computeHash(mStr);
    }
private:
    static uint64_t computeHash(const std::string& str) {
        if (str.empty()) return 0;
        constexpr uint64_t kOffset = 0xCBF29CE484222325ULL;
        constexpr uint64_t kPrime = 0x100000001B3ULL;
        uint64_t hash = kOffset;
        for (char ch : str)
            hash = static_cast<uint64_t>(static_cast<unsigned char>(ch)) ^ (kPrime * hash);
        return hash;
    }
};

struct MaterialPtr {
    void* sharedPtrData[2]{nullptr, nullptr};

    MaterialPtr() = default;
    MaterialPtr(const MaterialPtr&) = delete;
    MaterialPtr& operator=(const MaterialPtr&) = delete;

    MaterialPtr(MaterialPtr&& other) noexcept
        : sharedPtrData{other.sharedPtrData[0], other.sharedPtrData[1]} {
        other.sharedPtrData[0] = nullptr;
        other.sharedPtrData[1] = nullptr;
    }

    MaterialPtr& operator=(MaterialPtr&& other) noexcept {
        if (this != &other) {
            sharedPtrData[0] = other.sharedPtrData[0];
            sharedPtrData[1] = other.sharedPtrData[1];
            other.sharedPtrData[0] = nullptr;
            other.sharedPtrData[1] = nullptr;
        }
        return *this;
    }

    ~MaterialPtr() {}

    explicit operator bool() const {
        return sharedPtrData[0] != nullptr;
    }
};

static uintptr_t resolveADRP(uint32_t* insns, size_t count, uint32_t targetReg) {
    for (size_t i = 0; i < count; i++) {
        uint32_t insn = insns[i];
        if ((insn & 0x1F) != targetReg) continue;
        if ((insn & 0x9F000000) == 0x90000000) {
            uintptr_t page = ((uintptr_t)&insns[i] & ~0xFFFULL)
                           + ((int64_t)((uint64_t)((insn >> 3) & 0x1FFFFC | (insn >> 29) & 3) << 43) >> 31);
            for (size_t j = i + 1; j < count; j++) {
                uint32_t add = insns[j];
                if ((add & 0xFF000000) == 0x91000000 &&
                    ((add >> 5) & 0x1F) == targetReg &&
                    (add & 0x1F) == targetReg) {
                    uint32_t imm12 = (add >> 10) & 0xFFF;
                    if (add & 0x400000) imm12 <<= 12;
                    return page + imm12;
                }
                if ((add & 0x1F) == targetReg) break;
            }
        }
        if ((insn & 0x9F000000) == 0x10000000) {
            int64_t imm = (int64_t)((uint64_t)((insn >> 3) & 0x1FFFFC | (insn >> 29)) << 43) >> 43;
            return (uintptr_t)&insns[i] + imm;
        }
    }
    return 0;
}

static LightOverlayModule* g_lightOverlayMod = nullptr;

static Tessellator_begin_t                s_tessBegin = nullptr;
static Tessellator_color_t                s_tessColor = nullptr;
static Tessellator_vertex_t               s_tessVertex = nullptr;
static MeshHelpers_renderMeshImmediately_t s_renderMesh = nullptr;

static MaterialPtr s_matSelection;
static uintptr_t    s_renderMaterialGroup = 0;

static void (*_renderLevel_orig)(void* _this, void* screenContext, void* a3);

using GetPlayerFn = Player* (*)(ClientInstance*);
static GetPlayerFn s_getPlayer = nullptr;
static std::atomic_bool s_resetOverlay{true};

static MaterialPtr getMaterial(const char* name) {
    if (!s_renderMaterialGroup) return {};
    HashedString hs(name);
    void** vtable = *reinterpret_cast<void***>(s_renderMaterialGroup);
    if (!vtable || !vtable[bedrocktools::sdk::offsets::VTable::RenderMaterialGroup_getMaterial]) return {};
    using getMat_t = MaterialPtr(*)(void*, const HashedString*);
    return reinterpret_cast<getMat_t>(vtable[bedrocktools::sdk::offsets::VTable::RenderMaterialGroup_getMaterial])((void*)s_renderMaterialGroup, &hs);
}

static void ensureMaterials() {
    if (s_matSelection) return;
    if (!s_renderMaterialGroup) return;
    if (!s_matSelection) s_matSelection = getMaterial("selection_box");
}

static void drawDigit(void* tessellator, int digit, bedrocktools::sdk::Vec3 center, bedrocktools::sdk::Vec3 right, bedrocktools::sdk::Vec3 up, float scale) {
    auto emitLine = [&](float x1, float y1, float x2, float y2) {
        bedrocktools::sdk::Vec3 p1 = {center.x + (right.x * x1 * scale) + (up.x * y1 * scale),
                   center.y + (right.y * x1 * scale) + (up.y * y1 * scale),
                   center.z + (right.z * x1 * scale) + (up.z * y1 * scale)};
        bedrocktools::sdk::Vec3 p2 = {center.x + (right.x * x2 * scale) + (up.x * y2 * scale),
                   center.y + (right.y * x2 * scale) + (up.y * y2 * scale),
                   center.z + (right.z * x2 * scale) + (up.z * y2 * scale)};
        s_tessVertex(tessellator, p1.x, p1.y, p1.z);
        s_tessVertex(tessellator, p2.x, p2.y, p2.z);
    };

    float hw = 0.3f;
    float hh = 0.4f;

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

static void drawNumber(void* tessellator, int number, bedrocktools::sdk::Vec3 center, bedrocktools::sdk::Vec3 right, bedrocktools::sdk::Vec3 up, float scale) {
    if (number < 0) number = 0;
    if (number > 99) number = 99;

    if (number < 10) {
        drawDigit(tessellator, number, center, right, up, scale);
    } else {
        int tens = number / 10;
        int ones = number % 10;
        bedrocktools::sdk::Vec3 offsetLeft = {center.x - right.x * 0.45f * scale, center.y - right.y * 0.45f * scale, center.z - right.z * 0.45f * scale};
        bedrocktools::sdk::Vec3 offsetRight = {center.x + right.x * 0.45f * scale, center.y + right.y * 0.45f * scale, center.z + right.z * 0.45f * scale};
        drawDigit(tessellator, tens, offsetLeft, right, up, scale);
        drawDigit(tessellator, ones, offsetRight, right, up, scale);
    }
}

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

    const std::vector<OverlayFace>& faces() const { return visible; }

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
    ensureMaterials();
    auto* material = s_matSelection ? static_cast<void*>(&s_matSelection)
        : reinterpret_cast<std::byte*>(renderer) + LevelRendererPlayer::mSelectionOverlayMaterial;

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

        const auto& layout = faceLayouts[face.side];
        const Vec3 center{block.x + layout.center.x - camera.x, block.y + layout.center.y - camera.y,
                          block.z + layout.center.z - camera.z};
        drawNumber(tessellator, face.light, center, layout.right, layout.up, 0.4f);
    }
    std::array<char, OverlayMesh::RenderMeshDataSize> pad{};
    s_renderMesh(screenContext, tessellator, material, pad.data());
}

}

static void _renderLevel_hook(void* levelRenderer, void* screenContext, void* extra) {
    if (g_lightOverlayMod && g_lightOverlayMod->enabled) {
        try {
            renderOverlay(levelRenderer, screenContext);
        } catch (const std::bad_alloc&) {
            s_resetOverlay.store(true, std::memory_order_release);
        }
    }
    _renderLevel_orig(levelRenderer, screenContext, extra);
}

LightOverlayModule::LightOverlayModule()
    : Module("Light Overlay", "Displays the light level of blocks on their faces.") {

    showInMenu = true;
    m_patched = false;
    m_patchTarget = nullptr;
    m_tessBeginAddr = nullptr;
    m_tessColorAddr = nullptr;
    m_tessVertexAddr = nullptr;
    m_renderMeshAddr = nullptr;
    m_renderMesh2Addr = nullptr;
    m_renderMaterialGroupAddr = nullptr;
    g_lightOverlayMod = this;
}

LightOverlayModule::~LightOverlayModule() {
    if (g_lightOverlayMod == this) g_lightOverlayMod = nullptr;
}

void LightOverlayModule::onInit() {
    uintptr_t addr = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::RenderLevel);
    if (addr != 0) {
        m_patchTarget = (void*)addr;
    }

    uintptr_t tb = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::TessellatorBegin);
    if (tb) { m_tessBeginAddr = (void*)tb; s_tessBegin = (Tessellator_begin_t)tb; }

    uintptr_t tc = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::TessellatorColor);
    if (tc) { m_tessColorAddr = (void*)tc; s_tessColor = (Tessellator_color_t)tc; }

    uintptr_t tv = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::TessellatorVertex);
    if (tv) { m_tessVertexAddr = (void*)tv; s_tessVertex = (Tessellator_vertex_t)tv; }

    uintptr_t rm = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MeshHelpersRenderMeshImmediately2);
    if (rm) {
        m_renderMesh2Addr = (void*)rm;
        s_renderMesh = (MeshHelpers_renderMeshImmediately_t)rm;
    }

    uintptr_t rmg = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::RenderMaterialGroupCommon);
    if (rmg) {
        m_renderMaterialGroupAddr = (void*)rmg;
        uintptr_t groupAddr = resolveADRP(reinterpret_cast<uint32_t*>(rmg), 2, 0);
        if (groupAddr) {
            s_renderMaterialGroup = groupAddr + bedrocktools::sdk::offsets::MaterialGroup::mRenderMaterialGroupOffset;
        }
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

void LightOverlayModule::applyPatch() {
    if (m_patched) return;
    if (!m_patchTarget) {
        return;
    }
    m_patched = bedrocktools::hooks::install(m_patchTarget, (void*)_renderLevel_hook, (void**)&_renderLevel_orig) != nullptr;
}

void LightOverlayModule::onEnable() {
    s_resetOverlay.store(true, std::memory_order_release);
    applyPatch();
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
