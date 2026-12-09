#include "chunkborder.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include "core/WorldRenderPass.hpp"
#include "core/RenderState.hpp"
#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <algorithm>
#include <cmath>
#include <string>

typedef void (*Tessellator_begin_t)(void* tessellator, void* debugCallback, int primitiveMode, int vertexCount, int noIndices);
typedef void (*Tessellator_color_t)(void* tessellator, float r, float g, float b, float a);
typedef void (*Tessellator_vertex_t)(void* tessellator, float x, float y, float z);
typedef void (*MeshHelpers_renderMeshImmediately_t)(void* screenContext, void* tessellator, void* material, char* pad);

static ChunkBorderModule* g_chunkBorderMod = nullptr;

static Tessellator_begin_t                s_tessBegin = nullptr;
static Tessellator_color_t                s_tessColor = nullptr;
static Tessellator_vertex_t               s_tessVertex = nullptr;
static MeshHelpers_renderMeshImmediately_t s_renderMesh = nullptr;



static bedrocktools::sdk::Vec3 g_playerPos = {0.f, 0.f, 0.f};

static void s_chunkBorderTickCallback(void* _this) {
    if (!g_chunkBorderMod || !g_chunkBorderMod->enabled) return;
    uintptr_t svc = *(uintptr_t*)((uintptr_t)_this + bedrocktools::sdk::offsets::Actor::mStateVectorComponent);
    if (svc != 0) {
        g_playerPos = *(bedrocktools::sdk::Vec3*)svc;
    }
}

static void renderWorldOverlay(void* _this, void* screenContext) {
    if (!g_chunkBorderMod || !g_chunkBorderMod->enabled) return;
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

    constexpr float bottom = -64.0f;
    constexpr float top = 320.0f;
    constexpr int chunkSize = 16;
    const float x = std::floor(g_playerPos.x / chunkSize) * chunkSize - camX;
    const float z = std::floor(g_playerPos.z / chunkSize) * chunkSize - camZ;
    const float configuredSpacing = g_chunkBorderMod->vertLineSpacing;
    const float verticalSpacing = std::isfinite(configuredSpacing) && configuredSpacing > 0.0f
        ? std::max(configuredSpacing, 0.125f) : 0.0f;
    const int horizontalSpacing = g_chunkBorderMod->horizLineSpacing;

    const int verticalRows = verticalSpacing > 0.0f
        ? static_cast<int>(std::floor((top - bottom) / verticalSpacing)) + 1 : 0;
    const int verticalColumns = horizontalSpacing > 0 ? chunkSize / horizontalSpacing + 1 : 0;
    constexpr int adjacentColumns = 12;
    const int lineCount = (verticalRows + verticalColumns) * 4 + adjacentColumns;
    s_tessBegin(tessellator, nullptr, 4, lineCount * 2, 0);

    const auto setColor = [&](std::uint32_t color) {
        s_tessColor(tessellator, ((color >> 16) & 0xFF) / 255.0f, ((color >> 8) & 0xFF) / 255.0f,
                    (color & 0xFF) / 255.0f, (color >> 24) / 255.0f);
    };
    const auto verticalLine = [&](float lineX, float lineZ) {
        s_tessVertex(tessellator, lineX, bottom - camY, lineZ);
        s_tessVertex(tessellator, lineX, top - camY, lineZ);
    };
    const auto verticalRing = [&](float offset) {
        verticalLine(x + offset, z);
        verticalLine(x + offset, z + chunkSize);
        verticalLine(x, z + offset);
        verticalLine(x + chunkSize, z + offset);
    };

    if (verticalColumns) {
        setColor(g_chunkBorderMod->cornerColor);
        verticalRing(0.0f);
        if (chunkSize % horizontalSpacing == 0) verticalRing(chunkSize);
    }
    setColor(g_chunkBorderMod->midColor);
    for (int column = 1; column < verticalColumns && column * horizontalSpacing < chunkSize; ++column) {
        verticalRing(static_cast<float>(column * horizontalSpacing));
    }
    for (int row = 0; row < verticalRows; ++row) {
        const float y = bottom + row * verticalSpacing - camY;
        s_tessVertex(tessellator, x, y, z);
        s_tessVertex(tessellator, x + chunkSize, y, z);
        s_tessVertex(tessellator, x, y, z);
        s_tessVertex(tessellator, x, y, z + chunkSize);
        s_tessVertex(tessellator, x + chunkSize, y, z);
        s_tessVertex(tessellator, x + chunkSize, y, z + chunkSize);
        s_tessVertex(tessellator, x, y, z + chunkSize);
        s_tessVertex(tessellator, x + chunkSize, y, z + chunkSize);
    }

    setColor(g_chunkBorderMod->adjColor);
    for (int column = -1; column <= 2; ++column) {
        for (int row = -1; row <= 2; ++row) {
            if (column >= 0 && column <= 1 && row >= 0 && row <= 1) continue;
            verticalLine(x + column * chunkSize, z + row * chunkSize);
        }
    }

    alignas(8) char renderData[bedrocktools::sdk::offsets::OverlayMesh::RenderMeshDataSize]{};
    s_renderMesh(screenContext, tessellator, matInner, renderData);
}

ChunkBorderModule::ChunkBorderModule()
    : Module("Chunk Border", "Draws chunk borders.") {
    
    showInMenu = true;
    vertLineSpacing = 2.0f;
    horizLineSpacing = 2;
    cornerColor = 0xFF0000FF; 
    midColor = 0xFF00FFFF;    
    adjColor = 0xFFFF0000;    

    g_chunkBorderMod = this;
}

ChunkBorderModule::~ChunkBorderModule() {
    if (g_chunkBorderMod == this) g_chunkBorderMod = nullptr;
}

void ChunkBorderModule::onInit() {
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

    bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>([](auto& event) { s_chunkBorderTickCallback(event.player); });
}

void ChunkBorderModule::onEnable() {
    bedrocktools::core::worldrender::subscribe(bedrocktools::core::worldrender::Phase::After, renderWorldOverlay);
}

void ChunkBorderModule::onDisable() {
}

void ChunkBorderModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    vertLineSpacing = j.value("vertLineSpacing", vertLineSpacing);
    horizLineSpacing = j.value("horizLineSpacing", horizLineSpacing);

    auto parseColor = [&](const std::string& key, uint32_t& outColor) {
        if (j.contains(key)) {
            std::string hexStr = j[key].get<std::string>();
            if (!hexStr.empty() && hexStr[0] == '#') {
                try { outColor = std::stoul(hexStr.substr(1), nullptr, 16); } catch (...) {}
            }
        }
    };

    parseColor("cornerColor", cornerColor);
    parseColor("midColor", midColor);
    parseColor("adjColor", adjColor);
}

void ChunkBorderModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["vertLineSpacing"] = vertLineSpacing;
    j["horizLineSpacing"] = horizLineSpacing;

    char hexC[12], hexM[12], hexA[12];
    snprintf(hexC, sizeof(hexC), "#%08X", cornerColor);
    snprintf(hexM, sizeof(hexM), "#%08X", midColor);
    snprintf(hexA, sizeof(hexA), "#%08X", adjColor);

    j["cornerColor"] = std::string(hexC);
    j["midColor"] = std::string(hexM);
    j["adjColor"] = std::string(hexA);
}
