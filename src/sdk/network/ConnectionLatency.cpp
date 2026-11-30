#include "ConnectionLatency.hpp"

#include "core/memory/Hooks.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/network/NetworkPeer.hpp>

#include <atomic>
#include <memory>
#include <new>
#include <utility>

namespace bedrocktools::sdk::connectionLatency {
namespace {

using PeerHandle = std::shared_ptr<void>;
using OutgoingFn = bool (*)(void*, const void*, PeerHandle&&);
using RakNetUpdateFn = void (*)(RakNetNetworkPeer*);
using WebRTCUpdateFn = void (*)(WebRTCNetworkPeer*);

struct ConnectionSample {
    explicit ConnectionSample(const PeerHandle& handle) : identity(handle.get()), peer(handle) {}
    const void* identity;
    std::weak_ptr<void> peer;
    std::atomic_int ms{-1};
};

OutgoingFn originalOutgoing = nullptr;
RakNetUpdateFn originalRakNetUpdate = nullptr;
WebRTCUpdateFn originalWebRTCUpdate = nullptr;
hooks::Handle outgoingHook = nullptr;
hooks::Handle rakNetHook = nullptr;
hooks::Handle webRTCHook = nullptr;
std::shared_ptr<ConnectionSample> current;
std::atomic_bool sampling{false};

bool outgoingDetour(void* networkSystem, const void* id, PeerHandle&& peer) {
    std::shared_ptr<ConnectionSample> next;
    if (peer) {
        try {
            next = std::make_shared<ConnectionSample>(peer);
        } catch (const std::bad_alloc&) {
        }
    }
    const bool accepted = originalOutgoing(networkSystem, id, std::move(peer));
    if (accepted) std::atomic_store_explicit(&current, std::move(next), std::memory_order_release);
    return accepted;
}

template <class Peer>
void recordPing(const Peer* peer) {
    if (!sampling.load(std::memory_order_relaxed)) return;
    const auto sample = std::atomic_load_explicit(&current, std::memory_order_acquire);
    if (!sample || sample->identity != peer || sample->peer.expired()) return;
    sample->ms.store(peer->currentPing(), std::memory_order_relaxed);
}

void rakNetUpdateDetour(RakNetNetworkPeer* peer) {
    originalRakNetUpdate(peer);
    recordPing(peer);
}

void webRTCUpdateDetour(WebRTCNetworkPeer* peer) {
    originalWebRTCUpdate(peer);
    recordPing(peer);
}

template <class Fn>
void install(memory::SignatureId id, Fn detour, Fn& original, hooks::Handle& handle) {
    if (handle) return;
    const auto address = memory::resolve(id);
    if (address) {
        handle = hooks::install(reinterpret_cast<void*>(address), reinterpret_cast<void*>(detour),
                       reinterpret_cast<void**>(&original));
    }
}

}

void initialize() {
    install(memory::SignatureId::NetworkSystemOnNewOutgoingConnection, outgoingDetour, originalOutgoing, outgoingHook);
    if (!outgoingHook) return;
    install(memory::SignatureId::RaknetUpdate, rakNetUpdateDetour, originalRakNetUpdate, rakNetHook);
    install(memory::SignatureId::WebRTCNetworkPeerUpdate, webRTCUpdateDetour, originalWebRTCUpdate, webRTCHook);
}

void setSampling(bool enabled) {
    sampling.store(enabled, std::memory_order_release);
    if (!enabled) {
        if (const auto sample = std::atomic_load_explicit(&current, std::memory_order_acquire)) {
            sample->ms.store(-1, std::memory_order_relaxed);
        }
    }
}

int currentPing() {
    const auto sample = std::atomic_load_explicit(&current, std::memory_order_acquire);
    return sample && !sample->peer.expired() ? sample->ms.load(std::memory_order_relaxed) : -1;
}

}
