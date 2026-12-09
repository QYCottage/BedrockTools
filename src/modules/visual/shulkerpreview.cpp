#include <bedrocktools/sdk/render/HashedString.hpp>

#include "core/ItemAccess.hpp"
#include "shulkerpreview.hpp"
#include "core/PreviewSelection.hpp"
#include "core/UiRenderPass.hpp"
#include "core/RenderState.hpp"
#include <bedrocktools/sdk/offsets/Inventory.hpp>
#include <new>
#include "core/memory/Hooks.hpp"
#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/memory/Signatures.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {

constexpr int ShulkerCacheSize = 16;
constexpr int ShulkerSlotCount = 27;
constexpr int Columns = 9;
constexpr int Rows = 3;
constexpr float SlotStride = 18.0f;
constexpr float SlotDrawSize = 17.5f;
constexpr float PanelPadding = 6.0f;
constexpr float ItemDrawSize = 16.0f;
constexpr float ItemInset = (SlotStride - ItemDrawSize) * 0.5f;
constexpr float CountTextHeight = 6.0f;
constexpr float PanelWidth = Columns * SlotStride + PanelPadding * 2.0f;
constexpr float SelectedAnchorYOffset = SlotStride + 2.0f;

struct ItemStackBase {};
struct Item {};
struct Font {};

struct NbtTreeKey {
    const char* data;
    std::size_t len;
};

struct ListTagLayout {
    void* vtable;
    void* begin;
    void* end;
    void* cap;
    std::uint8_t type;
};

#pragma pack(push, 4)
struct RectangleArea {
    float x0;
    float x1;
    float y0;
    float y1;
};

struct UiVec2 {
    float x;
    float y;
};

struct TextMeasureData {
    float fontSize;
    float linePadding;
    bool renderShadow;
    bool showColorSymbol;
    bool hideHyphen;
};

struct CaretMeasureData {
    int position;
    bool shouldRender;
};
#pragma pack(pop)

namespace mce {
struct Color {
    float r;
    float g;
    float b;
    float a;
};

struct ClientTexture {
    std::byte storage[24]{};
};
}

struct BedrockTextureData {
    mce::ClientTexture clientTexture;
};

enum class ResourceFileSystem : int {
    UserPackage = 0
};

class ResourceLocation {
public:
    ResourceFileSystem fileSystem;
    std::string path;
    std::uint64_t pathHash;
    std::uint64_t fullHash;

    explicit ResourceLocation(const char* value)
        : fileSystem(ResourceFileSystem::UserPackage),
          path(value ? value : ""),
          pathHash(computeHash(path)),
          fullHash(pathHash ^ static_cast<std::uint64_t>(fileSystem)) {}

private:
    static std::uint64_t computeHash(std::string_view value) {
        constexpr std::uint64_t Offset = 1469598103934665603ULL;
        constexpr std::uint64_t Prime = 1099511628211ULL;
        std::uint64_t hash = Offset;
        for (unsigned char ch : value) hash = static_cast<std::uint64_t>(ch) ^ (Prime * hash);
        return hash;
    }
};

namespace mce {
class TexturePtr {
public:
    std::shared_ptr<const BedrockTextureData> clientTexture;
    std::shared_ptr<ResourceLocation> resourceLocation;

    const ClientTexture& getClientTexture() const {
        static const ClientTexture empty{};
        return clientTexture ? clientTexture->clientTexture : empty;
    }
};
}

using bedrocktools::sdk::HashedString;

enum class TextAlignment : std::uint8_t {
    Left,
    Right,
    Center
};

struct NativeItemStack {
    alignas(8) std::byte data[bedrocktools::sdk::offsets::Inventory::ItemStackSize];

    ~NativeItemStack() {
        const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ItemStackDtor);
        if (address) reinterpret_cast<void (*)(void*)>(address)(this);
    }
};

using ItemStackFromTagFn = NativeItemStack (*)(const void*);
ItemStackFromTagFn itemStackFromTag = nullptr;
static_assert(sizeof(NativeItemStack) == bedrocktools::sdk::offsets::Inventory::ItemStackSize);

struct ItemStackStorage {
    alignas(16) std::byte data[bedrocktools::sdk::offsets::ShulkerPreview::ItemStackStorageSize];
};

struct ShulkerSlotCache {
    ItemStackStorage stack;
    std::uint8_t count;
    bool valid;
    bool constructed;
    bool enchanted;
    int bundleWeight;
};

struct CachedUiTextures {
    bool loaded = false;
    mce::TexturePtr panel;
    mce::TexturePtr slot;
};

using NbtTreeFindFn = void* (*)(void*, const NbtTreeKey*);
using ItemStackBaseGetDamageValueFn = short (*)(ItemStackBase*);
using ItemStackBaseGetRawNameIdFn = std::string (*)(ItemStackBase*);
using BaseActorRenderContextCtorFn = void (*)(void*, void*, void*, void*);
using ItemRendererRenderGuiItemNewFn = std::uint64_t (*)(void*, void*, void*, unsigned int, unsigned char, std::uint64_t, float, float, float, float, float);
using DrawTextFn = void (*)(void*, Font&, const RectangleArea&, const std::string&, const mce::Color&, TextAlignment, float, const TextMeasureData&, const CaretMeasureData&);
using RenderHoverBoxFn = void (*)(void*, void*, void*, void*, float);

NbtTreeFindFn nbtTreeFind = nullptr;
ItemStackBaseGetDamageValueFn itemStackBaseGetDamageValue = nullptr;
ItemStackBaseGetRawNameIdFn itemStackBaseGetRawNameId = nullptr;
BaseActorRenderContextCtorFn baseActorRenderContextCtor = nullptr;
ItemRendererRenderGuiItemNewFn itemRendererRenderGuiItemNew = nullptr;
RenderHoverBoxFn renderHoverBoxOriginal = nullptr;
ShulkerPreviewModule* moduleInstance = nullptr;
Font* activeFont = nullptr;
void* selectedStack = nullptr;
void* selectedLevel = nullptr;
void* selectedDimension = nullptr;
std::uint64_t selectedRevision = 0;
bool selectedInContainer = false;
int activeCacheIndex = -1;
void* activeSourceData = nullptr;
char activeColorCode = '0';
bool hasShulkerData = false;
float selectedAnchorX = 0.0f;
float selectedAnchorY = 0.0f;
bool selectedAnchorValid = false;
ShulkerSlotCache shulkerCache[ShulkerCacheSize][ShulkerSlotCount]{};

ItemStackBase* asStack(ItemStackStorage& storage) {
    return reinterpret_cast<ItemStackBase*>(storage.data);
}

void* getStackUserData(ItemStackBase* stack) {
    if (!stack) return nullptr;
    return *reinterpret_cast<void**>(reinterpret_cast<std::byte*>(stack) + bedrocktools::sdk::offsets::ShulkerPreview::ItemStackBaseUserData);
}

Item* getStackItem(ItemStackBase* stack) {
    if (!stack) return nullptr;
    void* counter = *reinterpret_cast<void**>(reinterpret_cast<std::byte*>(stack) + bedrocktools::sdk::offsets::ShulkerPreview::ItemStackBaseItem);
    if (!counter) return nullptr;
    return *reinterpret_cast<Item**>(reinterpret_cast<std::byte*>(counter) + bedrocktools::sdk::offsets::ShulkerPreview::SharedCounterPointer);
}


void* treeFindNode(void* compound, const char* key, std::size_t length) {
    if (!compound || !nbtTreeFind) return nullptr;
    NbtTreeKey searchKey{key, length};
    auto* base = reinterpret_cast<std::byte*>(compound);
    void* treeRoot = base + bedrocktools::sdk::offsets::ShulkerPreview::CompoundTagTreeRoot;
    void* treeEnd = base + bedrocktools::sdk::offsets::ShulkerPreview::CompoundTagTreeEnd;
    void* node = nbtTreeFind(treeRoot, &searchKey);
    return node == treeEnd ? nullptr : node;
}

std::uint32_t nodeType(void* node) {
    return *reinterpret_cast<std::uint32_t*>(reinterpret_cast<std::byte*>(node) + bedrocktools::sdk::offsets::ShulkerPreview::NbtNodeType);
}

void* nodePayload(void* node) {
    return reinterpret_cast<std::byte*>(node) + bedrocktools::sdk::offsets::ShulkerPreview::NbtNodePayload;
}

template <std::size_t N>
bool containsTag(void* compound, const char (&key)[N]) {
    return treeFindNode(compound, key, N - 1) != nullptr;
}

template <std::size_t N>
void* getListTag(void* compound, const char (&key)[N]) {
    void* node = treeFindNode(compound, key, N - 1);
    if (!node || nodeType(node) != 9) return nullptr;
    return nodePayload(node);
}

template <std::size_t N>
void* getCompoundTag(void* compound, const char (&key)[N]) {
    void* node = treeFindNode(compound, key, N - 1);
    if (!node || nodeType(node) != 10) return nullptr;
    return nodePayload(node);
}

int listSize(ListTagLayout* list) {
    if (!list || !list->begin || !list->end) return 0;
    auto difference = reinterpret_cast<std::byte*>(list->end) - reinterpret_cast<std::byte*>(list->begin);
    if (difference <= 0) return 0;
    return static_cast<int>(difference / sizeof(void*));
}

void* listAt(ListTagLayout* list, int index) {
    if (!list || index < 0 || index >= listSize(list)) return nullptr;
    return reinterpret_cast<void**>(list->begin)[index];
}

bool hasEnchantmentData(void* compound) {
    if (!compound || !nbtTreeFind) return false;
    return containsTag(compound, "ench") ||
           containsTag(compound, "Enchantments") ||
           containsTag(compound, "StoredEnchantments") ||
           containsTag(compound, "minecraft:enchantments") ||
           containsTag(compound, "minecraft:stored_enchantments");
}

template <std::size_t N>
bool readIntTag(void* compound, const char (&key)[N], int& output) {
    void* node = treeFindNode(compound, key, N - 1);
    if (!node) return false;
    auto* value = reinterpret_cast<std::byte*>(node) + bedrocktools::sdk::offsets::ShulkerPreview::NbtNodeNumericValue;
    switch (nodeType(node)) {
        case 1:
            output = *reinterpret_cast<std::uint8_t*>(value);
            return true;
        case 2:
            output = *reinterpret_cast<std::uint16_t*>(value);
            return true;
        case 3:
            output = *reinterpret_cast<std::int32_t*>(value);
            return true;
        default:
            return false;
    }
}

int readBundleWeight(void* itemTag) {
    if (!itemTag) return -1;
    void* tagCompound = getCompoundTag(itemTag, "tag");
    if (!tagCompound) return -1;
    int weight = 0;
    return readIntTag(tagCompound, "bundle_weight", weight) ? weight : -1;
}

bool getShulkerColorCode(ItemStackBase* stack, char& code) {
    if (!stack || !itemStackBaseGetRawNameId) return false;
    std::string name = itemStackBaseGetRawNameId(stack);
    if (name.starts_with("minecraft:")) name.erase(0, 10);
    if (name == "shulker_box" || name == "undyed_shulker_box") { code = '0'; return true; }
    static constexpr std::pair<std::string_view, char> colors[] = {
        {"white", '1'}, {"orange", '7'}, {"magenta", 'f'}, {"light_blue", 'c'},
        {"yellow", '8'}, {"lime", '9'}, {"pink", 'g'}, {"gray", '3'},
        {"light_gray", '2'}, {"silver", '2'}, {"cyan", 'b'}, {"purple", 'e'},
        {"blue", 'd'}, {"brown", '5'}, {"green", 'a'}, {"red", '6'}, {"black", '4'}
    };
    for (const auto& [color, value] : colors) {
        if (name == std::string(color) + "_shulker_box") { code = value; return true; }
    }
    return false;
}

mce::Color getShulkerTint(char code) {
    switch (code) {
        case '0': return {0.45f, 0.42f, 0.40f, 1.0f};
        case '1': return {0.78f, 0.76f, 0.74f, 1.0f};
        case '2': return {0.55f, 0.53f, 0.52f, 1.0f};
        case '3': return {0.32f, 0.31f, 0.30f, 1.0f};
        case '4': return {0.06f, 0.05f, 0.05f, 1.0f};
        case '5': return {0.33f, 0.25f, 0.14f, 1.0f};
        case '6': return {0.55f, 0.20f, 0.18f, 1.0f};
        case '7': return {0.70f, 0.42f, 0.18f, 1.0f};
        case '8': return {0.78f, 0.72f, 0.22f, 1.0f};
        case '9': return {0.42f, 0.65f, 0.22f, 1.0f};
        case 'a': return {0.18f, 0.40f, 0.18f, 1.0f};
        case 'b': return {0.18f, 0.55f, 0.55f, 1.0f};
        case 'c': return {0.28f, 0.46f, 0.62f, 1.0f};
        case 'd': return {0.18f, 0.24f, 0.58f, 1.0f};
        case 'e': return {0.45f, 0.26f, 0.60f, 1.0f};
        case 'f': return {0.65f, 0.34f, 0.58f, 1.0f};
        case 'g': return {0.78f, 0.52f, 0.62f, 1.0f};
        default: return {0.55f, 0.55f, 0.55f, 1.0f};
    }
}

mce::Color applyTint(const mce::Color& base) {
    float intensity = moduleInstance ? moduleInstance->m_tintIntensity : 2.0f;
    auto clamp = [](float value) { return std::clamp(value, 0.0f, 1.0f); };
    return {clamp(base.r * intensity), clamp(base.g * intensity), clamp(base.b * intensity), base.a};
}

float uiGetLineLength(void* context, Font& font, const std::string& text, float size, bool unknown) {
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MinecraftUIRenderContextGetLineLength);
    if (!context || !address) return 0.0f;
    using Fn = float (*)(void*, Font&, const std::string&, float, bool);
    return reinterpret_cast<Fn>(address)(context, font, text, size, unknown);
}

void uiDrawText(void* context, Font& font, const RectangleArea& rectangle, const std::string& text, const mce::Color& color, TextAlignment alignment, float alpha, const TextMeasureData& measure, const CaretMeasureData& caret) {
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MinecraftUIRenderContextDrawText);
    if (!context || !address) return;
    reinterpret_cast<DrawTextFn>(address)(context, font, rectangle, text, color, alignment, alpha, measure, caret);
}

void uiFlushText(void* context, float value, std::optional<float> optionalValue) {
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MinecraftUIRenderContextFlushText);
    if (!context || !address) return;
    using Fn = void (*)(void*, float, std::optional<float>);
    reinterpret_cast<Fn>(address)(context, value, optionalValue);
}

void uiDrawImage(void* context, const mce::ClientTexture& texture, const UiVec2& position, const UiVec2& size, const UiVec2& uv, const UiVec2& uvSize, bool tiled) {
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MinecraftUIRenderContextDrawImage);
    if (!context || !address) return;
    using Fn = void (*)(void*, const mce::ClientTexture&, const UiVec2&, const UiVec2&, const UiVec2&, const UiVec2&, bool);
    reinterpret_cast<Fn>(address)(context, texture, position, size, uv, uvSize, tiled);
}

void uiFlushImages(void* context, const mce::Color& color, float alpha, const HashedString& material) {
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MinecraftUIRenderContextFlushImages);
    if (!context || !address) return;
    using Fn = void (*)(void*, const mce::Color&, float, const HashedString&);
    reinterpret_cast<Fn>(address)(context, color, alpha, material);
}

void uiFillRectangle(void* context, const RectangleArea& rectangle, const mce::Color& color, float alpha) {
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MinecraftUIRenderContextFillRectangle);
    if (!context || !address) return;
    using Fn = void (*)(void*, const RectangleArea&, const mce::Color&, float);
    reinterpret_cast<Fn>(address)(context, rectangle, color, alpha);
}

mce::TexturePtr uiGetTexture(void* context, const ResourceLocation& location, bool forceReload) {
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MinecraftUIRenderContextGetTexture);
    if (!context || !address) return {};
    using Fn = mce::TexturePtr (*)(void*, const ResourceLocation&, bool);
    return reinterpret_cast<Fn>(address)(context, location, forceReload);
}

bool hasTexture(const mce::TexturePtr& texture) {
    return static_cast<bool>(texture.clientTexture);
}
CachedUiTextures& getTextures(void* context) {
    static CachedUiTextures textures;
    if (!textures.loaded) {
        textures.panel = uiGetTexture(context, ResourceLocation("textures/ui/dialog_background_opaque"), false);
        textures.slot = uiGetTexture(context, ResourceLocation("textures/ui/item_cell"), false);
        textures.loaded = hasTexture(textures.panel) && hasTexture(textures.slot);
    }
    return textures;
}

template <typename Function>
void forEachSlot(float originX, float originY, Function&& function) {
    for (int row = 0; row < Rows; ++row) {
        for (int column = 0; column < Columns; ++column) {
            function(row * Columns + column, originX + column * SlotStride, originY + row * SlotStride);
        }
    }
}

void drawNineSlice(void* context, const mce::ClientTexture& texture, const RectangleArea& rectangle) {
    constexpr float textureSize = 16.0f;
    constexpr float slice = 4.0f;
    float width = std::max(0.0f, rectangle.x1 - rectangle.x0);
    float height = std::max(0.0f, rectangle.y1 - rectangle.y0);
    float middleWidth = std::max(0.0f, width - slice * 2.0f);
    float middleHeight = std::max(0.0f, height - slice * 2.0f);
    float textureMiddle = textureSize - slice * 2.0f;
    UiVec2 positions[9] = {
        {rectangle.x0, rectangle.y0},
        {rectangle.x0 + slice, rectangle.y0},
        {rectangle.x1 - slice, rectangle.y0},
        {rectangle.x0, rectangle.y0 + slice},
        {rectangle.x0 + slice, rectangle.y0 + slice},
        {rectangle.x1 - slice, rectangle.y0 + slice},
        {rectangle.x0, rectangle.y1 - slice},
        {rectangle.x0 + slice, rectangle.y1 - slice},
        {rectangle.x1 - slice, rectangle.y1 - slice}
    };
    UiVec2 sizes[9] = {
        {slice, slice}, {middleWidth, slice}, {slice, slice},
        {slice, middleHeight}, {middleWidth, middleHeight}, {slice, middleHeight},
        {slice, slice}, {middleWidth, slice}, {slice, slice}
    };
    UiVec2 uvPositions[9] = {
        {0.0f, 0.0f},
        {slice / textureSize, 0.0f},
        {(textureSize - slice) / textureSize, 0.0f},
        {0.0f, slice / textureSize},
        {slice / textureSize, slice / textureSize},
        {(textureSize - slice) / textureSize, slice / textureSize},
        {0.0f, (textureSize - slice) / textureSize},
        {slice / textureSize, (textureSize - slice) / textureSize},
        {(textureSize - slice) / textureSize, (textureSize - slice) / textureSize}
    };
    UiVec2 uvSizes[9] = {
        {slice / textureSize, slice / textureSize},
        {textureMiddle / textureSize, slice / textureSize},
        {slice / textureSize, slice / textureSize},
        {slice / textureSize, textureMiddle / textureSize},
        {textureMiddle / textureSize, textureMiddle / textureSize},
        {slice / textureSize, textureMiddle / textureSize},
        {slice / textureSize, slice / textureSize},
        {textureMiddle / textureSize, slice / textureSize},
        {slice / textureSize, slice / textureSize}
    };
    for (int index = 0; index < 9; ++index) {
        if (sizes[index].x <= 0.0f || sizes[index].y <= 0.0f) continue;
        uiDrawImage(context, texture, positions[index], sizes[index], uvPositions[index], uvSizes[index], false);
    }
}

ItemStackBase* getCachedStack(ShulkerSlotCache& cache) {
    if (!cache.valid) return nullptr;
    ItemStackBase* stack = asStack(cache.stack);
    return getStackItem(stack) ? stack : nullptr;
}

bool hasEnchantedItem(int cacheIndex) {
    for (int slot = 0; slot < ShulkerSlotCount; ++slot) {
        if (shulkerCache[cacheIndex][slot].valid && shulkerCache[cacheIndex][slot].enchanted) return true;
    }
    return false;
}

void* getMinecraftGame(void* client) {
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ClientInstanceGetMinecraftGame);
    return client && address ? reinterpret_cast<void* (*)(void*)>(address)(client) : nullptr;
}

void* getClientLocalPlayer(void* client) {
    if (!client) return nullptr;
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ClientInstanceGetLocalPlayer);
    if (!client || !address) return nullptr;
    return reinterpret_cast<void* (*)(void*)>(address)(client);
}


void destroyBaseActorRenderContext(void* context) {
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::BaseActorRenderContextDtor);
    if (context && address) reinterpret_cast<void (*)(void*)>(address)(context);
}

void drawDurabilityBar(void* context, ItemStackBase* stack, float x, float y) {
    if (!itemStackBaseGetDamageValue) return;
    short maxDamage = bedrocktools::core::itemStackMaxDamage(stack);
    if (maxDamage <= 0) return;
    short damage = itemStackBaseGetDamageValue(stack);
    if (damage <= 0) return;
    float ratio = static_cast<float>(maxDamage - damage) / static_cast<float>(maxDamage);
    ratio = std::clamp(ratio, 0.0f, 1.0f);
    float barX = x + 2.0f;
    float barY = y + 13.0f;
    uiFillRectangle(context, {barX, barX + 13.0f, barY, barY + 2.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, 1.0f);
    uiFillRectangle(context, {barX, barX + 13.0f * ratio, barY, barY + 1.0f}, {1.0f - ratio, ratio, 0.0f, 1.0f}, 1.0f);
}

void drawBundleFullnessBar(void* context, float x, float y, int weight) {
    float ratio = std::clamp(static_cast<float>(weight) / 64.0f, 0.0f, 1.0f);
    float barX = x + 2.0f;
    float barY = y + 13.0f;
    mce::Color fill = weight >= 64 ? mce::Color{1.0f, 0.40f, 0.40f, 1.0f} : mce::Color{0.40f, 0.40f, 1.0f, 1.0f};
    uiFillRectangle(context, {barX, barX + 13.0f, barY, barY + 2.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, 1.0f);
    uiFillRectangle(context, {barX, barX + 13.0f * ratio, barY, barY + 1.0f}, fill, 1.0f);
}

void drawIcons(void* context, int cacheIndex, float originX, float originY) {
    if (!baseActorRenderContextCtor || !itemRendererRenderGuiItemNew) return;
    void* client = *reinterpret_cast<void**>(reinterpret_cast<std::byte*>(context) + bedrocktools::sdk::offsets::ShulkerPreview::MinecraftUIRenderContextClient);
    void* screenContext = *reinterpret_cast<void**>(reinterpret_cast<std::byte*>(context) + bedrocktools::sdk::offsets::ShulkerPreview::MinecraftUIRenderContextScreenContext);
    if (!client || !screenContext) return;
    void* game = getMinecraftGame(client);
    if (!game) return;
    alignas(16) std::byte baseActorRenderContext[bedrocktools::sdk::offsets::ShulkerPreview::BaseActorRenderContextStorageSize]{};
    baseActorRenderContextCtor(baseActorRenderContext, screenContext, client, game);
    void* itemRenderer = *reinterpret_cast<void**>(baseActorRenderContext + bedrocktools::sdk::offsets::ShulkerPreview::BaseActorRenderContextItemRenderer);
    if (!itemRenderer) {
        destroyBaseActorRenderContext(baseActorRenderContext);
        return;
    }
    void* localPlayer = getClientLocalPlayer(client);
    static const HashedString flushMaterial("ui_flush");

    forEachSlot(originX, originY, [&](int slot, float x, float y) {
        ItemStackBase* stack = getCachedStack(shulkerCache[cacheIndex][slot]);
        if (!stack) return;
        unsigned int aux = localPlayer ? bedrocktools::core::itemAnimationFrame(getStackItem(stack), localPlayer, stack) : 0;
        itemRendererRenderGuiItemNew(itemRenderer, baseActorRenderContext, stack, aux, 0, 0, x + ItemInset, y + ItemInset, 1.0f, 1.0f, 1.0f);
    });
    if (hasEnchantedItem(cacheIndex)) {
        forEachSlot(originX, originY, [&](int slot, float x, float y) {
            ShulkerSlotCache& cache = shulkerCache[cacheIndex][slot];
            if (!cache.enchanted) return;
            ItemStackBase* stack = getCachedStack(cache);
            if (!stack) return;
            unsigned int aux = localPlayer ? bedrocktools::core::itemAnimationFrame(getStackItem(stack), localPlayer, stack) : 0;
            itemRendererRenderGuiItemNew(itemRenderer, baseActorRenderContext, stack, aux, 1, 1, x + ItemInset, y + ItemInset, 1.0f, 1.0f, 1.0f);
        });
    }
    forEachSlot(originX, originY, [&](int slot, float x, float y) {
        ShulkerSlotCache& cache = shulkerCache[cacheIndex][slot];
        ItemStackBase* stack = getCachedStack(cache);
        if (!stack) return;
        drawDurabilityBar(context, stack, x, y);
        if (cache.bundleWeight >= 0) drawBundleFullnessBar(context, x, y, cache.bundleWeight);
    });
    destroyBaseActorRenderContext(baseActorRenderContext);
    uiFlushImages(context, {1.0f, 1.0f, 1.0f, 1.0f}, 1.0f, flushMaterial);
}

void renderPreview(void* context, float x, float y, int cacheIndex, char colorCode) {
    if (!context || cacheIndex < 0 || cacheIndex >= ShulkerCacheSize) return;
    CachedUiTextures& textures = getTextures(context);
    static const HashedString material("ui_flush");
    mce::Color tint = applyTint(getShulkerTint(colorCode));
    RectangleArea panel{x, x + Columns * SlotStride + PanelPadding * 2.0f, y, y + Rows * SlotStride + PanelPadding * 2.0f};
    if (hasTexture(textures.panel)) drawNineSlice(context, textures.panel.getClientTexture(), panel);
    else uiFillRectangle(context, panel, tint, 1.0f);
    uiFlushImages(context, tint, 1.0f, material);
    float originX = x + PanelPadding;
    float originY = y + PanelPadding;
    if (hasTexture(textures.slot)) {
        forEachSlot(originX, originY, [&](int, float slotX, float slotY) {
            uiDrawImage(context, textures.slot.getClientTexture(), {slotX, slotY}, {SlotDrawSize, SlotDrawSize}, {0.0f, 0.0f}, {1.0f, 1.0f}, false);
        });
    }
    if (!hasTexture(textures.slot)) forEachSlot(originX, originY, [&](int, float sx, float sy) {
        uiFillRectangle(context, {sx, sx + SlotDrawSize, sy, sy + SlotDrawSize}, {0.12f, 0.12f, 0.12f, 1.0f}, 1.0f);
    });
    uiFlushImages(context, tint, 1.0f, material);
    drawIcons(context, cacheIndex, originX, originY);
    if (activeFont) {
        TextMeasureData measure{};
        measure.fontSize = 1.0f;
        CaretMeasureData caret{};
        forEachSlot(originX, originY, [&](int slot, float slotX, float slotY) {
            ShulkerSlotCache& cache = shulkerCache[cacheIndex][slot];
            if (!cache.valid || cache.count <= 1) return;
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "%u", cache.count);
            std::string text(buffer);
            float width = uiGetLineLength(context, *activeFont, text, 1.0f, false);
            float right = slotX + SlotDrawSize - 0.5f;
            float bottom = slotY + SlotDrawSize - 1.5f;
            uiDrawText(context, *activeFont, {right - width, right, bottom - CountTextHeight, bottom}, text, {1.0f, 1.0f, 1.0f, 1.0f}, TextAlignment::Right, 1.0f, measure, caret);
        });
    }
    uiFlushText(context, 0.0f, std::nullopt);
}

bool hookSignature(bedrocktools::memory::SignatureId id, void** original, void* replacement) {
    const auto target = bedrocktools::memory::resolve(id);
    if (!target) return false;
    return bedrocktools::hooks::install(reinterpret_cast<void*>(target), replacement, original) != nullptr;
}

void clearCache(int cacheIndex);

void clearSelection() {
    clearCache(activeCacheIndex);
    selectedStack = nullptr;
    selectedLevel = nullptr;
    selectedDimension = nullptr;
    selectedRevision = 0;
    selectedInContainer = false;
    hasShulkerData = false;
    activeCacheIndex = -1;
    activeColorCode = '0';
    activeSourceData = nullptr;
    selectedAnchorX = 0.0f;
    selectedAnchorY = 0.0f;
    selectedAnchorValid = false;
}

void clearCache(int cacheIndex) {
    if (cacheIndex < 0 || cacheIndex >= ShulkerCacheSize) return;
    for (int slot = 0; slot < ShulkerSlotCount; ++slot) {
        auto& entry = shulkerCache[cacheIndex][slot];
        if (entry.constructed) {
            reinterpret_cast<NativeItemStack*>(entry.stack.data)->~NativeItemStack();
            entry.constructed = false;
        }
        shulkerCache[cacheIndex][slot].valid = false;
        shulkerCache[cacheIndex][slot].enchanted = false;
        shulkerCache[cacheIndex][slot].count = 0;
        shulkerCache[cacheIndex][slot].bundleWeight = -1;
    }
}

bool loadSelectedShulker(ItemStackBase* stack) {
    if (!stack || !itemStackFromTag) return false;
    Item* item = getStackItem(stack);
    char colorCode = '0';
    if (!item || !getShulkerColorCode(stack, colorCode)) return false;
    int cacheIndex = static_cast<int>((reinterpret_cast<std::uintptr_t>(stack) >> 4) & (ShulkerCacheSize - 1));
    clearCache(cacheIndex);
    void* userData = getStackUserData(stack);
    if (userData) {
        auto* list = reinterpret_cast<ListTagLayout*>(getListTag(userData, "Items"));
        if (!list) list = reinterpret_cast<ListTagLayout*>(getListTag(userData, "items"));
        if (list) {
            int size = std::min(listSize(list), 256);
            for (int index = 0; index < size; ++index) {
                void* tag = listAt(list, index);
                if (!tag) continue;
                int slotValue = 0;
                if (!readIntTag(tag, "Slot", slotValue) && !readIntTag(tag, "slot", slotValue)) continue;
                if (slotValue < 0 || slotValue >= ShulkerSlotCount) continue;
                ShulkerSlotCache& cache = shulkerCache[cacheIndex][slotValue];
                if (cache.constructed) reinterpret_cast<NativeItemStack*>(cache.stack.data)->~NativeItemStack();
                cache.constructed = false;
                new (cache.stack.data) NativeItemStack(itemStackFromTag(tag));
                cache.constructed = true;
                cache.count = *reinterpret_cast<std::uint8_t*>(cache.stack.data +
                    bedrocktools::sdk::offsets::Inventory::ItemStackCount);
                void* loadedUserData = getStackUserData(asStack(cache.stack));
                cache.enchanted = hasEnchantmentData(tag) || hasEnchantmentData(loadedUserData);
                cache.bundleWeight = readBundleWeight(tag);
                cache.valid = cache.count > 0 && getStackItem(asStack(cache.stack)) != nullptr;
            }
        }
    }
    activeSourceData = userData;
    activeCacheIndex = cacheIndex;
    activeColorCode = colorCode;
    hasShulkerData = true;
    return true;
}

void renderHoverBoxHook(void* self, void* context, void* client, void* area, float value) {
    if (renderHoverBoxOriginal) renderHoverBoxOriginal(self, context, client, area, value);
    if (!moduleInstance || !moduleInstance->enabled || !moduleInstance->m_followSelectedShulker ||
        !selectedInContainer || selectedAnchorValid || !hasShulkerData || !self) return;
    auto* base = reinterpret_cast<std::byte*>(self);
    selectedAnchorX = *reinterpret_cast<float*>(base + bedrocktools::sdk::offsets::ShulkerPreview::HoverRendererCursorX);
    selectedAnchorY = *reinterpret_cast<float*>(base + bedrocktools::sdk::offsets::ShulkerPreview::HoverRendererCursorY);
    selectedAnchorValid = true;
}

void renderPass(void* context, void* font) {
    if (!moduleInstance || !moduleInstance->enabled || !context) return;
    const auto selection = bedrocktools::core::preview::current(context);
    auto* stack = static_cast<ItemStackBase*>(selection.stack);
    char colorCode = '0';
    if (!selection.level || !stack || !getShulkerColorCode(stack, colorCode)) {
        clearSelection();
        return;
    }
    if (selection.revision != selectedRevision || selection.level != selectedLevel ||
        selection.dimension != selectedDimension || stack != selectedStack ||
        getStackUserData(stack) != activeSourceData || colorCode != activeColorCode || !hasShulkerData) {
        clearSelection();
        selectedStack = stack;
        selectedLevel = selection.level;
        selectedDimension = selection.dimension;
        selectedRevision = selection.revision;
        selectedInContainer = selection.inContainer;
        if (!loadSelectedShulker(stack)) {
            clearSelection();
            return;
        }
    }
    activeFont = static_cast<Font*>(font);
    float previewX = moduleInstance->m_positionX;
    float previewY = moduleInstance->m_positionY;
    if (moduleInstance->m_followSelectedShulker && selectedAnchorValid) {
        previewX = selectedAnchorX - PanelWidth * 0.5f;
        previewY = selectedAnchorY + SelectedAnchorYOffset;
    }
    const auto address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::MinecraftUIRenderContextGetFullClippingRectangle);
    if (context && address) {
        auto clip = reinterpret_cast<RectangleArea (*)(void*)>(address)(context);
        if (clip.x1 > clip.x0 && clip.y1 > clip.y0) {
            previewX = std::clamp(previewX, clip.x0, std::max(clip.x0, clip.x1 - PanelWidth));
            previewY = std::clamp(previewY, clip.y0, std::max(clip.y0, clip.y1 - Rows * SlotStride - PanelPadding * 2.0f));
        }
    }
    void* screen = *reinterpret_cast<void**>(static_cast<std::byte*>(context) +
        bedrocktools::sdk::offsets::ShulkerPreview::MinecraftUIRenderContextScreenContext);
    bedrocktools::core::ScopedShaderColor shaderColor(screen);
    if (shaderColor) renderPreview(context, previewX, previewY, activeCacheIndex, activeColorCode);
    activeFont = nullptr;
}

}

ShulkerPreviewModule::ShulkerPreviewModule()
    : Module("ShulkerPreview", "Shows the contents of a selected shulker box.") {
    moduleInstance = this;
}

ShulkerPreviewModule::~ShulkerPreviewModule() {
    onDisable();
    if (moduleInstance == this) moduleInstance = nullptr;
}

void ShulkerPreviewModule::onInit() {
    if (m_hooksInstalled) return;
    bedrocktools::core::preview::initialize();
    nbtTreeFind = reinterpret_cast<NbtTreeFindFn>(bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::NbtTreeFind));
    itemStackFromTag = reinterpret_cast<ItemStackFromTagFn>(bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ItemStackFromTag));
    itemStackBaseGetDamageValue = reinterpret_cast<ItemStackBaseGetDamageValueFn>(bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ItemStackBaseGetDamageValue));
    itemStackBaseGetRawNameId = reinterpret_cast<ItemStackBaseGetRawNameIdFn>(bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ItemStackBaseGetRawNameId));
    baseActorRenderContextCtor = reinterpret_cast<BaseActorRenderContextCtorFn>(bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::BaseActorRenderContextCtor));
    itemRendererRenderGuiItemNew = reinterpret_cast<ItemRendererRenderGuiItemNewFn>(bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ItemRendererRenderGuiItemNew));
    m_hooksInstalled = bedrocktools::core::uirender::subscribe(renderPass);
    hookSignature(bedrocktools::memory::SignatureId::HoverTextRendererRenderHoverBox, reinterpret_cast<void**>(&renderHoverBoxOriginal), reinterpret_cast<void*>(renderHoverBoxHook));
}

void ShulkerPreviewModule::onDisable() {
    clearSelection();
    for (int index = 0; index < ShulkerCacheSize; ++index) clearCache(index);
}

void ShulkerPreviewModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("m_tintIntensity")) m_tintIntensity = std::clamp(j["m_tintIntensity"].get<float>(), 0.0f, 10.0f);
    if (j.contains("m_positionX")) m_positionX = std::clamp(j["m_positionX"].get<float>(), 0.0f, 2000.0f);
    if (j.contains("m_positionY")) m_positionY = std::clamp(j["m_positionY"].get<float>(), 0.0f, 2000.0f);
    if (j.contains("m_followSelectedShulker")) m_followSelectedShulker = j["m_followSelectedShulker"].get<bool>();
}

void ShulkerPreviewModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["m_tintIntensity"] = m_tintIntensity;
    j["m_positionX"] = m_positionX;
    j["m_positionY"] = m_positionY;
    j["m_followSelectedShulker"] = m_followSelectedShulker;
}

