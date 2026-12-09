#pragma once

#include <cstddef>

namespace bedrocktools::sdk::offsets {

namespace Image {
inline constexpr std::size_t mBytesOffset = 0x18;
inline constexpr std::size_t mBytesSize = 0x28;
}

namespace SerializedSkinRef {
inline constexpr std::size_t mSkinImpl = 0;
}

namespace ThreadOwner {
inline constexpr std::size_t mObject = 0;
}

namespace SerializedSkinImpl {
inline constexpr std::size_t mSkinImage = 0x60;
inline constexpr std::size_t mIsPersona = 0x1A2;
inline constexpr std::size_t mSkinAnimatedImages = 0xC0;
}

namespace AnimatedImageData {
inline constexpr std::size_t mType = 0;
inline constexpr std::size_t mImage = 8;
inline constexpr std::size_t Size = 64;
}

namespace SkinImage {
inline constexpr std::size_t mWidth = 4;
inline constexpr std::size_t mHeight = 8;
}

}
