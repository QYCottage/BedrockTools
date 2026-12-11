#include "autogg.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include "core/ClientPackets.hpp"
#include "core/memory/Hooks.hpp"
#include "core/GameHooks.hpp"
#include "core/DelayedAction.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <pl/ModMenuConfig.hpp>
#include <algorithm>
#include <array>
#include <regex>
#include <string>
#include <string_view>

AutoGG* AutoGG::instance = nullptr;

static bedrocktools::core::DelayedAction sGGAction;

AutoGG::AutoGG() : Module("AutoGG", "Automatically says GG at the end of a game.") {
    instance = this;
    showInMenu = true;
}

AutoGG::~AutoGG() {
    if (instance == this) {
        sGGAction.cancel();
        instance = nullptr;
    }
}

namespace packets = bedrocktools::core::clientpackets;

static void scheduleGG() {
    AutoGG* mod = AutoGG::instance;
    if (!mod || !mod->enabled) return;
    void* client = bedrocktools::core::gamehooks::clientInstance();
    sGGAction.schedule(client, packets::localPlayer(client), mod->delaySeconds, mod->ggMessage);
}

static bool checkMatchEnd(std::string_view text, bool title) {
    if (text.empty()) return false;
    const std::string message = packets::stripColorCodes(text);
    static constexpr std::array endings{
        "You won the game!", "You lost the game!", "You Win!", "Game Over!", "Game OVER!",
        "Finished", "Out of Time!"
    };
    if (std::any_of(endings.begin(), endings.end(), [&](std::string_view ending) {
        return message.find(ending) != std::string::npos;
    })) return true;
    if (title) {
        static const std::regex galaxite(R"(Is The (Chronos|Rush) Champions?!)", std::regex::optimize);
        return message == "   " || message == "You died!" || message == "You're spectating the show!" ||
               message.find("Team won the game!") != std::string::npos ||
               message.find("Hiders Win") != std::string::npos || message.find("Seekers Win") != std::string::npos ||
               std::regex_search(message, galaxite);
    }
    return message == "You are out of lives!" || message.ends_with(" won the game!");
}

static void (*onHandleSetTitlePacket_orig)(void*, void*, const bedrocktools::sdk::SetTitlePacket*) = nullptr;
static void onHandleSetTitlePacket(void* handler, void* source, const bedrocktools::sdk::SetTitlePacket* packet) {
    if (AutoGG::instance && AutoGG::instance->enabled && packet && packet->isPlainTitle() && checkMatchEnd(packet->text(), true)) {
        scheduleGG();
    }
    onHandleSetTitlePacket_orig(handler, source, packet);
}

static void (*onHandleTextPacket_orig)(void*, void*, const bedrocktools::sdk::TextPacket*) = nullptr;
static void onHandleTextPacket(void* handler, void* source, const bedrocktools::sdk::TextPacket* packet) {
    if (AutoGG::instance && AutoGG::instance->enabled && packet && !packet->isPlayerChat() && checkMatchEnd(packet->message(), false)) {
        scheduleGG();
    }
    onHandleTextPacket_orig(handler, source, packet);
}

static void (*onChangeDimension_orig)(void*, void*) = nullptr;
static void onChangeDimension(void* player, void* packet) {
    sGGAction.cancel();
    if (onChangeDimension_orig) onChangeDimension_orig(player, packet);
}

void AutoGG::onInit() {
    bedrocktools::events::bus().subscribe<bedrocktools::events::ClientInstanceUpdateEvent>([](auto& event) {
        if (!AutoGG::instance || !AutoGG::instance->enabled) {
            sGGAction.cancel();
            return;
        }
        void* client = event.clientInstance;
        auto message = sGGAction.take(client, packets::localPlayer(client));
        if (message) packets::sendChat(client, *message);
    });

    uintptr_t setTitleAddr = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ClientNetworkHandlerHandleSetTitle);
    if (setTitleAddr) {
        bedrocktools::hooks::install((void*)setTitleAddr, (void*)onHandleSetTitlePacket, (void**)&onHandleSetTitlePacket_orig);
    }
    
    uintptr_t setTxtAddr = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ClientNetworkHandlerHandleText);
    if (setTxtAddr) {
        bedrocktools::hooks::install((void*)setTxtAddr, (void*)onHandleTextPacket, (void**)&onHandleTextPacket_orig);
    }

    uintptr_t dimensionAddr = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::LocalPlayerChangeDimension);
    if (dimensionAddr) {
        bedrocktools::hooks::install((void*)dimensionAddr, (void*)onChangeDimension, (void**)&onChangeDimension_orig);
    }
}

void AutoGG::onDisable() {
    sGGAction.cancel();
}

void AutoGG::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("general").category("general", "General");

    ConfigNodeV2 message;
    message.id = "ggMessage";
    message.key = "ggMessage";
    message.category = "general";
    message.title = "GG Message";
    message.type = ConfigControlTypeV2::Text;
    schema.node(std::move(message));

    ConfigNodeV2 delay;
    delay.id = "delaySeconds";
    delay.key = "delaySeconds";
    delay.category = "general";
    delay.title = "GG Delay";
    delay.description = "Seconds to wait after a game ends before sending GG. Set 0 for no delay.";
    delay.type = ConfigControlTypeV2::SliderInt;
    delay.minValue = "0";
    delay.maxValue = "10";
    delay.step = "1";
    delay.unit = " s";
    schema.node(std::move(delay));

    ConfigNodeV2 keybindNode;
    keybindNode.id = "keybind";
    keybindNode.key = "keybind";
    keybindNode.category = "general";
    keybindNode.title = "Keybind";
    keybindNode.type = ConfigControlTypeV2::Keybind;
    schema.node(std::move(keybindNode));
    setConfigSchemaJson(moduleId, schema.toJson());
}

void AutoGG::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("ggMessage")) ggMessage = j["ggMessage"].get<std::string>();
    if (j.contains("delaySeconds") && j["delaySeconds"].is_number_integer()) {
        delaySeconds = j["delaySeconds"].get<int>();
    }
    delaySeconds = std::clamp(delaySeconds, 0, 10);
}

void AutoGG::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["ggMessage"] = ggMessage;
    j["delaySeconds"] = delaySeconds;
}
