#include "skinstealer.hpp"
#include "modules/ModuleRegistry.hpp"
#include "core/SkinAccess.hpp"
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/events/EventBus.hpp>
#include "../../config/ConfigManager.hpp"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

#include <vector>
#include <string>
#include <cctype>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>


using ActorIsPlayerFn = bool (*)(void*);
using ActorGetNameTagFn = std::string (*)(void*);
static ActorIsPlayerFn isPlayerFn = nullptr;
static ActorGetNameTagFn getNameTagFn = nullptr;
static SkinStealerModule* g_skinStealer = nullptr;

static std::string stripColors(const std::string& input) {
    std::string output;
    for (size_t i = 0; i < input.length(); ++i) {
        if ((unsigned char)input[i] == 0xC2 && i + 1 < input.length() && (unsigned char)input[i+1] == 0xA7) {
            i += 2; 
        } else if ((unsigned char)input[i] == 0xA7 && i + 1 < input.length()) {
            i += 1; 
        } else {
            char c = input[i];
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == ' ') {
                output += c;
            }
        }
    }
    return output;
}

static bool dumpSkin(void* player) {
    const auto image = bedrocktools::core::skin::fromPlayer(player);
    if (!image) return false;

    auto name = getNameTagFn ? stripColors(getNameTagFn(player)) : std::string{};
    if (name.empty()) name = "unknown_player";
    if (name.size() > 128) name.resize(128);
    const auto configPath = bedrocktools::config::ConfigManager::get().getConfigPath();
    const auto slash = configPath.find_last_of('/');
    const auto directory = slash != std::string::npos
        ? configPath.substr(0, slash) : "/sdcard/games/BedrockTools";
    const auto path = directory + "/" + name + "_skin.png";
    if (!stbi_write_png(path.c_str(), image.width, image.height, 4, image.pixels, image.width * 4)) return false;
    g_skinStealer->showStealMessage(name);
    return true;
}

SkinStealerModule::SkinStealerModule()
    : Module("Skin Stealer", "Steals the skin of the punched user.") {
    g_skinStealer = this;
}

SkinStealerModule::~SkinStealerModule() {
    if (g_skinStealer == this) g_skinStealer = nullptr;
}

void SkinStealerModule::onInit() {
    using bedrocktools::memory::SignatureId;
    using bedrocktools::memory::resolve;
    isPlayerFn = reinterpret_cast<ActorIsPlayerFn>(resolve(SignatureId::ActorIsPlayer));
    getNameTagFn = reinterpret_cast<ActorGetNameTagFn>(resolve(SignatureId::ActorGetNameTag));

    bedrocktools::events::bus().subscribe<bedrocktools::events::AttackEvent>([](auto& event) {
        if (g_skinStealer && g_skinStealer->enabled && event.target &&
            isPlayerFn && isPlayerFn(event.target) && dumpSkin(event.target)) event.cancel();
    });
}

void SkinStealerModule::onEnable() {}

void SkinStealerModule::onDisable() {}

void SkinStealerModule::showStealMessage(const std::string& name) {
    m_stolenName = name;
    m_messageDisplayTime = 3.0f; 
}

void SkinStealerModule::onFrame() {
    if (!enabled) return;
    
    if (m_messageDisplayTime > 0.0f) {
        m_messageDisplayTime -= 1.0f / 60.0f; 
        
        std::string text = "Successfully stole " + m_stolenName + "'s skin!";
        
        std::vector<PLModMenu_DrawCommand> cmds;
        
        float textSize = 36.0f; 
        
        PLModMenu_DrawCommand txtCmd = {};
        txtCmd.type = PL_DRAW_TEXT;
        txtCmd.x = -10010.0f;
        txtCmd.y = 50.0f; 
        txtCmd.w = -1.0f;
        txtCmd.h = textSize;
        txtCmd.size = textSize;
        txtCmd.color = 0xFF00FF00; 
        txtCmd.text = text.c_str();
        cmds.push_back(txtCmd);

        submitDrawCommands(moduleId, cmds);
    }
}

void SkinStealerModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
}

void SkinStealerModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
}
