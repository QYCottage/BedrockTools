#pragma once

#include "../Module.hpp"
#include <atomic>
#include <cstdint>
#include <mutex>

namespace bedrocktools::sdk { class Player; }

class FullbrightModule : public Module {
public:
    FullbrightModule();

    void onInit() override;
    void onEnable() override;
    void onDisable() override;
    void onMenuRegistered() override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;

    // Light scale 0..15. At MaxStrength the stock stub is written back byte for
    // byte, so the default behaves as it did before there was any configuration.
    static constexpr float MaxStrength = 15.0f;
    static constexpr int MaxRampSeconds = 50;

private:
    bool daylightApplies(int dimensionId) const;
    float effectiveStrength() const;
    void applyStrength(float strength);
    void restore();
    void updateOverlayButton();
    void syncModuleState();
    void refreshClockState();

    bool    m_patched = false;
    bool    m_autoTime = false;
    bool    m_overlayToggle = false;
    bool    m_buttonRegistered = false;
    bool    m_dimOverworld = true;
    bool    m_dimNether = false;
    bool    m_dimEnd = false;
    bool    m_dimCustom = true;
    float   m_strength = MaxStrength;
    float   m_nightStrength = MaxStrength;
    int     m_rampSeconds = MaxRampSeconds;

    void*   m_patchTarget = nullptr;
    std::uint32_t m_currentWord = 0;
    std::uint8_t  m_originalBytes[12] = {};

    std::atomic<bedrocktools::sdk::Player*> m_lastPlayer{nullptr};
    std::atomic<std::int64_t> m_lastTickMs{0};
    std::atomic<int> m_dayTicks{-1};
    std::atomic<bool> m_daylightApplies{true};
    std::mutex m_patchMutex;
};
