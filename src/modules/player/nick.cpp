#include "nick.hpp"
#include "core/memory/Hooks.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/sdk/Memory.hpp>
#include <cctype>
#include <string>
#include <utility>
#include <vector>
#include <bedrocktools/sdk/world/Actor.hpp>

static NickModule* g_nickMod = nullptr;

struct MCColor { std::string code; int r, g, b; };
static std::vector<MCColor> mcColors = {
    {"\xC2\xA7" "0", 0, 0, 0},
    {"\xC2\xA7" "1", 0, 0, 170},
    {"\xC2\xA7" "2", 0, 170, 0},
    {"\xC2\xA7" "3", 0, 170, 170},
    {"\xC2\xA7" "4", 170, 0, 0},
    {"\xC2\xA7" "5", 170, 0, 170},
    {"\xC2\xA7" "6", 255, 170, 0},
    {"\xC2\xA7" "7", 170, 170, 170},
    {"\xC2\xA7" "8", 85, 85, 85},
    {"\xC2\xA7" "9", 85, 85, 255},
    {"\xC2\xA7" "a", 85, 255, 85},
    {"\xC2\xA7" "b", 85, 255, 255},
    {"\xC2\xA7" "c", 255, 85, 85},
    {"\xC2\xA7" "d", 255, 85, 255},
    {"\xC2\xA7" "e", 255, 255, 85},
    {"\xC2\xA7" "f", 255, 255, 255},
    {"\xC2\xA7" "g", 221, 214, 5}
};

static std::string getClosestMCColor(uint32_t hex) {
    int r = (hex >> 16) & 0xFF;
    int g = (hex >> 8) & 0xFF;
    int b = hex & 0xFF;
    int bestDist = 9999999;
    std::string bestCode = "\xC2\xA7" "f";
    for(auto& c : mcColors) {
        int dr = r - c.r;
        int dg = g - c.g;
        int db = b - c.b;
        int dist = dr*dr + dg*dg + db*db;
        if(dist < bestDist) {
            bestDist = dist;
            bestCode = c.code;
        }
    }
    return bestCode;
}

using DrawTextFn = void (*)(void*, void*, const void*, std::string&&, const void*,
                            float, std::uint8_t, const void*, const void*);
using DrawDebugTextFn = void (*)(void*, const void*, std::string&&, const void*,
                                 float, std::uint8_t, const void*, const void*);

static DrawTextFn drawTextOriginal = nullptr;
static DrawDebugTextFn drawDebugTextOriginal = nullptr;
using AddMessageFn = void (*)(void*, void*, std::int32_t);
static AddMessageFn addMessageOriginal = nullptr;

static std::string formattedNick() {
    std::string name = g_nickMod->m_fakeName;
    for (auto code = name.find("\xC2\xA7"); code != std::string::npos; code = name.find("\xC2\xA7")) {
        name.erase(code, 3);
    }
    std::string prefix = getClosestMCColor(g_nickMod->m_textColor);
    if (g_nickMod->m_italic) prefix += "\xC2\xA7" "o";
    if (g_nickMod->m_bold) prefix += "\xC2\xA7" "l";
    if (g_nickMod->m_obfuscated) prefix += "\xC2\xA7" "k";
    return prefix + name + "\xC2\xA7" "r";
}

static void replaceDisplayedName(std::string& text) {
    if (!g_nickMod || !g_nickMod->enabled || g_nickMod->m_originalName.empty()) return;
    const auto& name = g_nickMod->m_originalName;
    const auto replacement = formattedNick();
    if (text == replacement) return;
    auto nameCharacter = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
    std::size_t pos = 0;
    while (pos < text.size()) {
        const auto match = text.find(name, pos);
        const auto already = text.find(replacement, pos);
        if (already != std::string::npos && (match == std::string::npos || already <= match)) {
            pos = already + replacement.size();
            continue;
        }
        if (match == std::string::npos) break;
        const auto end = match + name.size();
        const bool startsWord = match == 0 || !nameCharacter(text[match - 1]) ||
            (match >= 3 && text.compare(match - 3, 2, "\xC2\xA7") == 0);
        if (startsWord && (end == text.size() || !nameCharacter(text[end]))) {
            text.replace(match, name.size(), replacement);
            pos = match + replacement.size();
        } else {
            pos = end;
        }
    }
}

static void addMessage(void* guiData, void* message, std::int32_t filterContext) {
    if (message && g_nickMod && g_nickMod->enabled) {
        using namespace bedrocktools::sdk;
        using namespace offsets::GuiMessage;
        const auto type = field<std::int32_t>(message, Type);
        if (type >= 1 && type <= 8) {
            replaceDisplayedName(field<std::string>(message, Message));
            replaceDisplayedName(field<std::string>(message, FullString));
            if (field<std::uint8_t>(message, FilteredFullStringPresent)) {
                replaceDisplayedName(field<std::string>(message, FilteredFullString));
            }
        }
    }
    if (addMessageOriginal) addMessageOriginal(guiData, message, filterContext);
}

std::string NickModule::activeOriginalName() {
    return g_nickMod && g_nickMod->enabled ? g_nickMod->m_originalName : std::string{};
}

static void drawText(void* context, void* font, const void* rect, std::string&& text,
                     const void* color, float alpha, std::uint8_t alignment,
                     const void* measure, const void* caret) {
    replaceDisplayedName(text);
    if (drawTextOriginal) drawTextOriginal(context, font, rect, std::move(text), color, alpha, alignment, measure, caret);
}

static void drawDebugText(void* context, const void* rect, std::string&& text,
                          const void* color, float alpha, std::uint8_t alignment,
                          const void* measure, const void* caret) {
    replaceDisplayedName(text);
    if (drawDebugTextOriginal) drawDebugTextOriginal(context, rect, std::move(text), color, alpha, alignment, measure, caret);
}

static void (*_setNameTag_orig)(void*, std::string*) = nullptr;
static void nickTick(void* _this) {
    if (!g_nickMod || !_this) return;
    auto* player = static_cast<bedrocktools::sdk::Player*>(_this);
    auto* pName = &player->name();
    auto* pFilteredNameTag = &bedrocktools::sdk::field<std::string>(player, bedrocktools::sdk::offsets::Actor::mFilteredNameTag);
    if (g_nickMod->enabled) {
        
        if (g_nickMod->m_originalName.empty()) {
            g_nickMod->m_originalName = *pName;
        }
        if (g_nickMod->m_originalNametag.empty() || g_nickMod->m_backupNametag.empty()) {
            g_nickMod->m_originalNametag = *pFilteredNameTag;
            g_nickMod->m_backupNametag = g_nickMod->m_originalNametag;
        }
        
        std::string val = formattedNick();
        if (*pFilteredNameTag != val) {
            if (_setNameTag_orig) {
                _setNameTag_orig(_this, &val);
            }
        }
        if (*pName != val) {
            *pName = val;
        }
    } else {
        
        if (!g_nickMod->m_originalNametag.empty() && !g_nickMod->m_backupNametag.empty()) {
            if (g_nickMod->m_originalNametag == g_nickMod->m_fakeName) {
                g_nickMod->m_originalNametag = g_nickMod->m_backupNametag;
            }
            if (*pFilteredNameTag != g_nickMod->m_originalNametag) {
                if (_setNameTag_orig) {
                    _setNameTag_orig(_this, &g_nickMod->m_originalNametag);
                }
            }
        }
        if (!g_nickMod->m_originalName.empty()) {
            if (*pName != g_nickMod->m_originalName) {
                *pName = g_nickMod->m_originalName;
            }
        }
    }
}

NickModule::NickModule() 
    : Module("Nick", "Change your name locally.") {
    g_nickMod = this;
}

NickModule::~NickModule() {
    if (g_nickMod == this) g_nickMod = nullptr;
}

void NickModule::onInit() {
    using bedrocktools::memory::SignatureId;
    using bedrocktools::memory::resolve;
    if (!drawTextOriginal) {
        const auto target = resolve(SignatureId::MinecraftUIRenderContextDrawText);
        bedrocktools::hooks::install(reinterpret_cast<void*>(target), reinterpret_cast<void*>(drawText),
                                    reinterpret_cast<void**>(&drawTextOriginal), pl::memory::HookPriority::Low);
    }
    if (!drawDebugTextOriginal) {
        const auto target = resolve(SignatureId::MinecraftUIRenderContextDrawDebugText);
        bedrocktools::hooks::install(reinterpret_cast<void*>(target), reinterpret_cast<void*>(drawDebugText),
                                    reinterpret_cast<void**>(&drawDebugTextOriginal), pl::memory::HookPriority::Low);
    }

    if (!addMessageOriginal) {
        const auto target = resolve(SignatureId::GuiDataAddMessage);
        if (target) bedrocktools::hooks::install(reinterpret_cast<void*>(target), reinterpret_cast<void*>(addMessage),
                                    reinterpret_cast<void**>(&addMessageOriginal), pl::memory::HookPriority::Normal);
    }

    if (!m_tickHooked) {
        bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>([](auto& event) { nickTick(event.player); });
        m_tickHooked = true;
        uintptr_t setNameTagAddr = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ActorSetNameTag);
        if (setNameTagAddr != 0) {
            _setNameTag_orig = (void (*)(void*, std::string*))setNameTagAddr;
        }
    }
}

void NickModule::onEnable() {}

void NickModule::onDisable() {}

void NickModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("m_fakeName")) m_fakeName = j["m_fakeName"].get<std::string>();
    if (j.contains("m_bold")) m_bold = j["m_bold"].get<bool>();
    if (j.contains("m_italic")) m_italic = j["m_italic"].get<bool>();
    if (j.contains("m_obfuscated")) m_obfuscated = j["m_obfuscated"].get<bool>();
    
    if (j.contains("m_textColor")) {
        std::string hexStr = j["m_textColor"].get<std::string>();
        if (hexStr.length() > 0 && hexStr[0] == '#') {
            try {
                m_textColor = std::stoul(hexStr.substr(1), nullptr, 16);
            } catch (...) {}
        }
    }
}

void NickModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["m_fakeName"] = m_fakeName;
    j["m_bold"] = m_bold;
    j["m_italic"] = m_italic;
    j["m_obfuscated"] = m_obfuscated;
    
    char hexStr[10];
    snprintf(hexStr, sizeof(hexStr), "#%08X", m_textColor);
    j["m_textColor"] = std::string(hexStr);
}
