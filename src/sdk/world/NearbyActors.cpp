#include "NearbyActors.hpp"

#include <bedrocktools/memory/Signatures.hpp>
#include <dlfcn.h>

namespace bedrocktools::sdk {
namespace {

std::uintptr_t fetchNearby = 0;
void (*releaseBuffer)(void*) = nullptr;

}

void NearbyActors::initialize() {
    if (fetchNearby) return;
    const auto address = memory::resolve(memory::SignatureId::ActorFetchNearbyActorsSorted);
    if (!address) return;
    void* library = dlopen("libminecraftpe.so", RTLD_NOW | RTLD_NOLOAD);
    if (!library) return;
    releaseBuffer = reinterpret_cast<decltype(releaseBuffer)>(dlsym(library, "_ZdlPv"));
    dlclose(library);
    if (releaseBuffer) fetchNearby = address;
}

NearbyActors::NearbyActors(Actor* origin, const Vec3& extent, int actorType) {
    if (!origin || !fetchNearby) return;
    using Query = NativeVector (*)(Actor*, const Vec3&, int);
    result = reinterpret_cast<Query>(fetchNearby)(origin, extent, actorType);
}

NearbyActors::~NearbyActors() {
    if (result.begin) releaseBuffer(result.begin);
}

}
