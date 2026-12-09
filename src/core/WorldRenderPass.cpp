#include "WorldRenderPass.hpp"

#include "memory/Hooks.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include <array>
#include <atomic>
#include <mutex>

namespace bedrocktools::core::worldrender {
namespace {

using RenderFn = void (*)(void*, void*, void*);
using Callbacks = std::array<std::atomic<Callback>, 4>;

RenderFn renderOriginal = nullptr;
hooks::Handle renderHook = nullptr;
Callbacks beforeRender{};
Callbacks afterRender{};
std::mutex registrationMutex;

void draw(const Callbacks& callbacks, void* levelRenderer, void* screenContext) {
    for (const auto& entry : callbacks) {
        const auto callback = entry.load(std::memory_order_acquire);
        if (!callback) break;
        callback(levelRenderer, screenContext);
    }
}

void render(void* levelRenderer, void* screenContext, void* view) {
    draw(beforeRender, levelRenderer, screenContext);
    renderOriginal(levelRenderer, screenContext, view);
    draw(afterRender, levelRenderer, screenContext);
}

bool install() {
    if (renderHook) return true;
    const auto address = memory::resolve(memory::SignatureId::RenderLevel);
    if (!address) return false;
    renderHook = hooks::install(reinterpret_cast<void*>(address), reinterpret_cast<void*>(render),
                                reinterpret_cast<void**>(&renderOriginal));
    return renderHook != nullptr;
}

}

bool subscribe(Phase phase, Callback callback) {
    if (!callback) return false;
    const std::lock_guard lock(registrationMutex);
    auto& callbacks = phase == Phase::Before ? beforeRender : afterRender;
    for (auto& entry : callbacks) {
        const auto current = entry.load(std::memory_order_relaxed);
        if (current == callback) return true;
        if (current) continue;
        if (!install()) return false;
        entry.store(callback, std::memory_order_release);
        return true;
    }
    return false;
}

}
