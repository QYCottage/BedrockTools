#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <cstdint>

namespace bedrocktools::core::skin {

struct ImageView {
    const std::uint8_t* pixels = nullptr;
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    explicit operator bool() const { return pixels != nullptr; }
};

inline ImageView readImage(const void* image) {
    using sdk::field;
    using namespace sdk::offsets;
    if (!image) return {};
    const auto width = field<std::uint32_t>(image, SkinImage::mWidth);
    const auto height = field<std::uint32_t>(image, SkinImage::mHeight);
    if (!width || !height || width > 2048 || height > 2048) return {};
    const auto* pixels = field<const std::uint8_t*>(image, Image::mBytesOffset);
    const auto byteCount = field<std::size_t>(image, Image::mBytesSize);
    return pixels && byteCount >= static_cast<std::size_t>(width) * height * 4
        ? ImageView{pixels, width, height} : ImageView{};
}

inline ImageView fromImplementation(const void* owner, bool preferPersona = true) {
    using sdk::field;
    using namespace sdk::offsets;
    if (!owner) return {};
    const auto* impl = static_cast<const std::byte*>(owner) + ThreadOwner::mObject;
    auto image = readImage(impl + SerializedSkinImpl::mSkinImage);
    if (!preferPersona || field<std::uint8_t>(impl, SerializedSkinImpl::mIsPersona) != 1) return image;
    const auto begin = field<std::uintptr_t>(impl, SerializedSkinImpl::mSkinAnimatedImages);
    const auto end = field<std::uintptr_t>(impl, SerializedSkinImpl::mSkinAnimatedImages + sizeof(void*));
    constexpr auto stride = AnimatedImageData::Size;
    if (!begin || end < begin || (end - begin) % stride || end - begin > 64 * stride) return image;
    for (auto entry = begin; entry < end; entry += stride) {
        const auto* animation = reinterpret_cast<const std::byte*>(entry);
        const auto type = field<std::uint32_t>(animation, AnimatedImageData::mType);
        if (type != 2 && type != 3) continue;
        if (auto frame = readImage(animation + AnimatedImageData::mImage)) {
            image = frame;
            if (type == 3) break;
        }
    }
    return image;
}

inline ImageView fromPlayer(const void* player, bool preferPersona = true) {
    using sdk::field;
    using namespace sdk::offsets;
    if (!player) return {};
    const auto* ref = field<const void*>(player, Player::mSkin);
    return ref ? fromImplementation(field<const void*>(ref, SerializedSkinRef::mSkinImpl), preferPersona) : ImageView{};
}

}
