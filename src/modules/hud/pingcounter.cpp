#include "pingcounter.hpp"
#include "modules/ModuleRegistry.hpp"
#include "sdk/network/ConnectionLatency.hpp"

#include <array>
#include <span>

static float calcTextWidth(const std::string& text, float size) {
    float width = 0;
    for (char c : text) {
        if (c == 'i' || c == 'l' || c == '1' || c == ':' || c == '.' || c == ' ') width += size * 0.3f;
        else if (c == 'm' || c == 'w' || c == 'M' || c == 'W') width += size * 0.8f;
        else width += size * 0.58f;
    }
    return width;
}

PingCounterModule::PingCounterModule()
    : Module("Ping Counter", "Displays the server ping on screen.") {}

void PingCounterModule::onInit() {
    bedrocktools::sdk::connectionLatency::initialize();
}

void PingCounterModule::onEnable() {
    bedrocktools::sdk::connectionLatency::setSampling(true);
}

void PingCounterModule::onDisable() {
    bedrocktools::sdk::connectionLatency::setSampling(false);
}

void PingCounterModule::onFrame() {
    if (!enabled) return;
    const int ping = bedrocktools::sdk::connectionLatency::currentPing();
    const std::string text = ping >= 0 ? "Ping: " + std::to_string(ping) + " ms" : "Ping: --";
    const float width = calcTextWidth(text, m_size) + 12.0f;
    const float height = m_size + 8.0f;
    std::array<PLModMenu_DrawCommand, 2> commands{};
    auto& background = commands[0];
    background.type = PL_DRAW_RECT_FILLED;
    background.x = hudPosX;
    background.y = hudPosY;
    background.w = width;
    background.h = height;
    background.color = static_cast<std::uint32_t>(m_backgroundOpacity * 255.0f) << 24;

    auto& label = commands[1];
    label.type = PL_DRAW_TEXT;
    label.x = hudPosX;
    label.y = hudPosY;
    label.w = width;
    label.h = height;
    label.color = 0xFFFFFFFF;
    label.size = m_size;
    label.text = text.c_str();

    pl::modmenu::submitDrawCommands(moduleId, std::span{commands}.subspan(m_background ? 0 : 1));
}

void PingCounterModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("hudPosX")) hudPosX = j["hudPosX"].get<float>();
    if (j.contains("hudPosY")) hudPosY = j["hudPosY"].get<float>();
    if (j.contains("isHudModule")) isHudModule = j["isHudModule"].get<bool>();
    if (j.contains("m_size")) m_size = j["m_size"].get<float>();
    if (j.contains("m_background")) m_background = j["m_background"].get<bool>();
    if (j.contains("m_backgroundOpacity")) m_backgroundOpacity = j["m_backgroundOpacity"].get<float>();
}

void PingCounterModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["hudPosX"] = hudPosX;
    j["hudPosY"] = hudPosY;
    j["isHudModule"] = isHudModule;
    j["m_size"] = m_size;
    j["m_background"] = m_background;
    j["m_backgroundOpacity"] = m_backgroundOpacity;
}
