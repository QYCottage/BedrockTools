#include "hitbox.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include "core/memory/Hooks.hpp"
#include "core/RenderState.hpp"
#include "sdk/world/NearbyActors.hpp"
#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <cmath>
#include <string>
#include <array>

typedef void (*Tessellator_begin_t)(void* tessellator, void* debugCallback, int primitiveMode, int vertexCount, int noIndices);
typedef void (*Tessellator_color_t)(void* tessellator, float r, float g, float b, float a);
typedef void (*Tessellator_vertex_t)(void* tessellator, float x, float y, float z);
typedef void (*MeshHelpers_renderMeshImmediately_t)(void* screenContext, void* tessellator, void* material, char* pad);

typedef bool (*Actor_isPlayer_t)(void* actor);
typedef bool (*Actor_isInvisible_t)(void* actor);

static HitboxModule* g_hitboxMod = nullptr;

static Tessellator_begin_t                s_tessBegin = nullptr;
static Tessellator_color_t                s_tessColor = nullptr;
static Tessellator_vertex_t               s_tessVertex = nullptr;
static MeshHelpers_renderMeshImmediately_t s_renderMesh = nullptr;

static Actor_isPlayer_t                   s_actorIsPlayer = nullptr;
static Actor_isInvisible_t                s_actorIsInvisible = nullptr;


static void (*_renderLevel_orig)(void* _this, void* screenContext, void* a3);

static bedrocktools::sdk::Vec3 g_playerPos = {0.f, 0.f, 0.f};
static void* g_localPlayerPtr = nullptr;
static constexpr int kMobActorType = 0x100;

struct AABB {
    bedrocktools::sdk::Vec3 min;
    bedrocktools::sdk::Vec3 max;
};

static void s_hitboxTickCallback(void* _this) {
    if (!g_hitboxMod || !g_hitboxMod->enabled) return;
    g_localPlayerPtr = _this;
    uintptr_t svc = *(uintptr_t*)((uintptr_t)_this + bedrocktools::sdk::offsets::Actor::mStateVectorComponent);
    if (svc != 0) {
        g_playerPos = *(bedrocktools::sdk::Vec3*)svc;
    }
}

static bool getActorAABB(void* actor, AABB& aabb) {
    if (!actor) return false;

    uintptr_t actorAddr = (uintptr_t)actor;
    uintptr_t builtInPtr = *(uintptr_t*)(actorAddr + bedrocktools::sdk::offsets::Actor::mStateVectorComponent);
    if (!builtInPtr) return false;

    uintptr_t aabbComponentPtr = *(uintptr_t*)(actorAddr + bedrocktools::sdk::offsets::Actor::mStateVectorComponent + bedrocktools::sdk::offsets::BuiltInActorComponents::mAABBShapeComponent);
    if (!aabbComponentPtr) return false;

    AABB value = *(AABB*)(aabbComponentPtr + bedrocktools::sdk::offsets::AABBShapeComponent::mAABB);
    if (!std::isfinite(value.min.x) || !std::isfinite(value.min.y) || !std::isfinite(value.min.z) ||
        !std::isfinite(value.max.x) || !std::isfinite(value.max.y) || !std::isfinite(value.max.z)) return false;
    if (value.max.x <= value.min.x || value.max.y <= value.min.y || value.max.z <= value.min.z) return false;

    aabb = value;
    return true;
}

static bedrocktools::sdk::Vec2 getActorRotation(void* actor) {
    bedrocktools::sdk::Vec2 rot = {0.f, 0.f};
    uintptr_t actorAddr = (uintptr_t)actor;
    uintptr_t rotComp = *(uintptr_t*)(actorAddr + bedrocktools::sdk::offsets::Actor::mActorRotationComponent);
    if (rotComp) {
        rot = *(bedrocktools::sdk::Vec2*)rotComp;
    }
    return rot;
}

static bool hasCategory(void* actor, uint32_t categoryBit) {
    uintptr_t actorAddr = (uintptr_t)actor;
    uint32_t categories = *(uint32_t*)(actorAddr + bedrocktools::sdk::offsets::Actor::mCategories);
    return (categories & categoryBit) != 0;
}



static void _renderLevel_hook(void* _this, void* screenContext, void* a3) {
    if (_renderLevel_orig) {
        _renderLevel_orig(_this, screenContext, a3);
    }

    if (!g_hitboxMod || !g_hitboxMod->enabled) return;
    if (!g_localPlayerPtr) return;
    if (!s_tessBegin || !s_tessColor || !s_tessVertex || !s_renderMesh) return;
    if (!screenContext || (uintptr_t)screenContext < 0x1000) return;

    uintptr_t tessellatorPtr = *(uintptr_t*)((uintptr_t)screenContext + bedrocktools::sdk::offsets::ScreenContext::mTessellator);
    if (!tessellatorPtr || tessellatorPtr < 0x1000) return;
    void* tessellator = (void*)tessellatorPtr;

    uintptr_t lrpPtr = *(uintptr_t*)((uintptr_t)_this + bedrocktools::sdk::offsets::LevelRenderer::mLevelRendererPlayer);
    if (!lrpPtr || lrpPtr < 0x1000) return;

    float camX = *(float*)(lrpPtr + bedrocktools::sdk::offsets::LevelRendererPlayer::mCamPos);
    float camY = *(float*)(lrpPtr + bedrocktools::sdk::offsets::LevelRendererPlayer::mCamPos + 4);
    float camZ = *(float*)(lrpPtr + bedrocktools::sdk::offsets::LevelRendererPlayer::mCamPos + 8);

    auto* matInner = bedrocktools::core::selectionBoxMaterial(reinterpret_cast<void*>(lrpPtr));
    if (!matInner) return;

    bedrocktools::core::ScopedShaderColor shaderColor(screenContext);
    if (!shaderColor) return;

    using bedrocktools::sdk::Vec3;
    struct Line {
        Vec3 first;
        Vec3 second;
        std::uint32_t color;
    };

    std::array<Line, 512> lines;
    std::size_t lineCount = 0;

    const auto drawLines = [&] {
        if (!lineCount) return;
        s_tessBegin(tessellator, nullptr, 4, static_cast<int>(lineCount * 2), 0);
        std::uint32_t previousColor = 0;
        for (std::size_t index = 0; index < lineCount; ++index) {
            const auto& [first, second, color] = lines[index];
            if (index == 0 || color != previousColor) {
                const float r = ((color >> 16) & 0xFF) / 255.0f;
                const float g = ((color >> 8) & 0xFF) / 255.0f;
                const float b = (color & 0xFF) / 255.0f;
                const float a = ((color >> 24) & 0xFF) / 255.0f;
                s_tessColor(tessellator, r, g, b, a);
                previousColor = color;
            }
            s_tessVertex(tessellator, first.x - camX, first.y - camY, first.z - camZ);
            s_tessVertex(tessellator, second.x - camX, second.y - camY, second.z - camZ);
        }
        alignas(8) char meshData[bedrocktools::sdk::offsets::OverlayMesh::RenderMeshDataSize]{};
        s_renderMesh(screenContext, tessellator, matInner, meshData);
        lineCount = 0;
    };

    const auto addLine = [&](Vec3 first, Vec3 second, std::uint32_t color) {
        if (lineCount == lines.size()) drawLines();
        lines[lineCount++] = {first, second, color};
    };

    const auto addRectangle = [&](Vec3 min, Vec3 max, float y, std::uint32_t color) {
        const Vec3 a{min.x, y, min.z};
        const Vec3 b{max.x, y, min.z};
        const Vec3 c{max.x, y, max.z};
        const Vec3 d{min.x, y, max.z};
        addLine(a, b, color);
        addLine(b, c, color);
        addLine(c, d, color);
        addLine(d, a, color);
    };

    const auto localPos = g_playerPos;
    const float dx = camX - localPos.x;
    const float dy = camY - (localPos.y + 1.62f);
    const float dz = camZ - localPos.z;
    const bool isThirdPerson = (dx * dx + dy * dy + dz * dz) > 0.05f;

    const auto renderActor = [&](void* actor) {
        AABB aabb;
        if (!getActorAABB(actor, aabb)) return;
        const auto [min, max] = aabb;
        const auto boxColor = g_hitboxMod->hitboxColor;

        addRectangle(min, max, min.y, boxColor);
        addRectangle(min, max, max.y, boxColor);
        addLine({min.x, min.y, min.z}, {min.x, max.y, min.z}, boxColor);
        addLine({max.x, min.y, min.z}, {max.x, max.y, min.z}, boxColor);
        addLine({max.x, min.y, max.z}, {max.x, max.y, max.z}, boxColor);
        addLine({min.x, min.y, max.z}, {min.x, max.y, max.z}, boxColor);

        const float eyeHeight = min.y + (max.y - min.y) * 0.85f;
        if (g_hitboxMod->showEyeLine) addRectangle(min, max, eyeHeight, g_hitboxMod->eyeLineColor);
        if (g_hitboxMod->showLookLine) {
            const auto rotation = getActorRotation(actor);
            constexpr float radiansPerDegree = 3.14159265f / 180.0f;
            const float yaw = rotation.y * radiansPerDegree;
            const float pitch = rotation.x * radiansPerDegree;
            const float horizontal = std::cos(pitch);
            const float length = g_hitboxMod->lookLineLength;
            const Vec3 start{(min.x + max.x) * 0.5f, eyeHeight, (min.z + max.z) * 0.5f};
            const Vec3 end{
                start.x - std::sin(yaw) * horizontal * length,
                start.y - std::sin(pitch) * length,
                start.z + std::cos(yaw) * horizontal * length,
            };
            addLine(start, end, g_hitboxMod->lookLineColor);
        }
    };

    if (g_hitboxMod->showSelf && isThirdPerson) renderActor(g_localPlayerPtr);

    if (g_hitboxMod->showPlayers || g_hitboxMod->showEntities) {
        const bedrocktools::sdk::NearbyActors nearby{
            static_cast<bedrocktools::sdk::Actor*>(g_localPlayerPtr), {30.0f, 30.0f, 30.0f}, kMobActorType};
        for (const auto& entry : nearby.entries()) {
            auto* actor = entry.actor;
            if (!actor || actor == g_localPlayerPtr) continue;
            const bool isPlayer = s_actorIsPlayer && s_actorIsPlayer(actor);
            if (isPlayer && !g_hitboxMod->showPlayers) continue;
            if (!isPlayer && (!g_hitboxMod->showEntities || !hasCategory(actor, 2))) continue;
            if (s_actorIsInvisible && s_actorIsInvisible(actor)) continue;
            renderActor(actor);
        }
    }

    drawLines();

}

HitboxModule::HitboxModule()
    : Module("Hitbox", "Displays hitboxes of entities.") {

    showInMenu = true;

    m_patched = false;
    m_patchTarget = nullptr;
    m_tessBeginAddr = nullptr;
    m_tessColorAddr = nullptr;
    m_tessVertexAddr = nullptr;
    g_hitboxMod = this;
}

HitboxModule::~HitboxModule() {
    if (g_hitboxMod == this) g_hitboxMod = nullptr;
}

void HitboxModule::onInit() {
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
        s_renderMesh = (MeshHelpers_renderMeshImmediately_t)rm;
    }

    uintptr_t aip = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ActorIsPlayer);
    if (aip) s_actorIsPlayer = (Actor_isPlayer_t)aip;

    uintptr_t aii = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ActorIsInvisible);
    if (aii) s_actorIsInvisible = (Actor_isInvisible_t)aii;

    bedrocktools::sdk::NearbyActors::initialize();

    bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>([](auto& event) { s_hitboxTickCallback(event.player); });
}

void HitboxModule::applyPatch() {
    if (m_patched || !m_patchTarget) return;
    m_patched = bedrocktools::hooks::install(m_patchTarget, (void*)_renderLevel_hook, (void**)&_renderLevel_orig) != nullptr;
}

void HitboxModule::onEnable() {
    applyPatch();
}

void HitboxModule::onDisable() {
}

void HitboxModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    showEntities = j.value("showEntities", showEntities);
    showPlayers = j.value("showPlayers", showPlayers);
    showSelf = j.value("showSelf", showSelf);
    showEyeLine = j.value("showEyeLine", showEyeLine);
    showLookLine = j.value("showLookLine", showLookLine);
    lookLineLength = j.value("lookLineLength", lookLineLength);

    auto parseColor = [&](const std::string& key, uint32_t& outColor) {
        if (j.contains(key)) {
            std::string hexStr = j[key].get<std::string>();
            if (!hexStr.empty() && hexStr[0] == '#') {
                try { outColor = std::stoul(hexStr.substr(1), nullptr, 16); } catch (...) {}
            }
        }
    };

    parseColor("hitboxColor", hitboxColor);
    parseColor("eyeLineColor", eyeLineColor);
    parseColor("lookLineColor", lookLineColor);
}

void HitboxModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["showEntities"] = showEntities;
    j["showPlayers"] = showPlayers;
    j["showSelf"] = showSelf;
    j["showEyeLine"] = showEyeLine;
    j["showLookLine"] = showLookLine;
    j["lookLineLength"] = lookLineLength;

    char hexH[12], hexE[12], hexL[12];
    snprintf(hexH, sizeof(hexH), "#%08X", hitboxColor);
    snprintf(hexE, sizeof(hexE), "#%08X", eyeLineColor);
    snprintf(hexL, sizeof(hexL), "#%08X", lookLineColor);

    j["hitboxColor"] = std::string(hexH);
    j["eyeLineColor"] = std::string(hexE);
    j["lookLineColor"] = std::string(hexL);
}
