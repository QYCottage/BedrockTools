#include "TerrainBuild.hpp"

#include "memory/Hooks.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include <atomic>
#include <mutex>
#include <utility>

namespace bedrocktools::core::terrain {
namespace {

using BuildFn = void (*)(const sdk::RenderChunkGeometry*, sdk::RenderChunkBuilder*, bool, int, bool, const void*);
using Clock = std::chrono::steady_clock;
using SetAllDirtyFn = void (*)(sdk::RenderChunkCoordinator*, bool, bool);

hooks::Handle buildHook = nullptr;
BuildFn buildOriginal = nullptr;
SetAllDirtyFn setAllDirty = nullptr;
std::mutex installMutex;
std::atomic<Clock::duration::rep> rebuildAt{0};
thread_local const Build* activeBuild = nullptr;

class ScopedBuild {
public:
    explicit ScopedBuild(const Build* build) : previous(std::exchange(activeBuild, build)) {}
    ~ScopedBuild() { activeBuild = previous; }

private:
    const Build* previous;
};

void buildDetour(const sdk::RenderChunkGeometry* geometry, sdk::RenderChunkBuilder* builder,
                 bool transparentLeaves, int lightingType, bool forExport, const void* capabilities) {
    const Build build{builder, geometry};
    const ScopedBuild scope(forExport || !builder || !geometry ? nullptr : &build);
    buildOriginal(geometry, builder, transparentLeaves, lightingType, forExport, capabilities);
}

}

bool install() {
    std::scoped_lock lock(installMutex);
    if (buildHook) return true;
    const auto address = memory::resolve(memory::SignatureId::RenderChunkGeometryBuild);
    setAllDirty = reinterpret_cast<SetAllDirtyFn>(memory::resolve(memory::SignatureId::RenderChunkCoordinatorSetAllDirty));
    if (!address || !setAllDirty) return false;
    buildHook = hooks::install(reinterpret_cast<void*>(address), reinterpret_cast<void*>(buildDetour),
                               reinterpret_cast<void**>(&buildOriginal));
    return buildHook != nullptr;
}

const Build* current() { return activeBuild; }

void requestRebuild(std::chrono::milliseconds delay) {
    const auto requested = (Clock::now() + delay).time_since_epoch().count();
    auto pending = rebuildAt.load(std::memory_order_relaxed);
    while ((!pending || requested < pending) &&
           !rebuildAt.compare_exchange_weak(pending, requested, std::memory_order_release, std::memory_order_relaxed)) {}
}

void flushRebuild(sdk::ClientInstance* client) {
    auto pending = rebuildAt.load(std::memory_order_acquire);
    if (!pending || pending > Clock::now().time_since_epoch().count()) return;

    auto* renderer = client ? client->levelRenderer() : nullptr;
    if (!renderer || !setAllDirty || !rebuildAt.compare_exchange_strong(pending, 0, std::memory_order_acq_rel)) return;
    if (!renderer->forEachChunkCoordinator([](auto& coordinator) { setAllDirty(&coordinator, true, false); })) {
        requestRebuild();
    }
}

}
