#include "ItemAccess.hpp"

#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/Memory.hpp>

#include <array>

namespace bedrocktools::core {

short itemStackMaxDamage(const void* stack) {
    const auto address = memory::resolve(memory::SignatureId::ItemGetMaxDamage);
    return stack && address ? reinterpret_cast<short (*)(const void*)>(address)(stack) : 0;
}

unsigned int itemAnimationFrame(void* item, void* player, void* stack) {
    if (!item || !player || !stack) return 0;
    using Id = memory::SignatureId;
    using Frame = unsigned int (*)(void*, void*, int, void*, int);
    struct Animation {
        Id type;
        Id frame;
    };
    constexpr std::array animations{
        Animation{Id::CompassItemType, Id::CompassItemAnimationFrame},
        Animation{Id::CompassLinkedItemType, Id::CompassItemAnimationFrame},
        Animation{Id::CompassRecoveryItemType, Id::CompassItemAnimationFrame},
        Animation{Id::RenderedVariantItemType, Id::RenderedVariantItemAnimationFrame},
        Animation{Id::RenderedVariantAlternateItemType, Id::RenderedVariantItemAnimationFrame},
        Animation{Id::TimeVariantItemType, Id::TimeVariantItemAnimationFrame},
        Animation{Id::AnimatedVariantItemType, Id::AnimatedVariantItemAnimationFrame},
        Animation{Id::ChargedVariantItemType, Id::ChargedVariantItemAnimationFrame},
        Animation{Id::BlockVariantItemType, Id::BlockVariantItemAnimationFrame},
        Animation{Id::StateVariantItemType, Id::StateVariantItemAnimationFrame},
    };
    const auto type = sdk::field<std::uintptr_t>(item, 0);
    if (!type) return 0;
    for (const auto& animation : animations) {
        if (sdk::resolveArm64Address(memory::resolve(animation.type)) != type) continue;
        const auto address = memory::resolve(animation.frame);
        return address ? reinterpret_cast<Frame>(address)(item, player, 0, stack, 1) : 0;
    }
    return 0;
}

}
