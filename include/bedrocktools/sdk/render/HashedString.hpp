#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace bedrocktools::sdk {

struct HashedString {
    explicit constexpr HashedString(std::string_view text)
        : hash(computeHash(text)), data(text.data()), size(text.size()) {}

    static constexpr std::uint64_t computeHash(std::string_view text) {
        if (text.empty()) return 0;
        std::uint64_t hash = 0xCBF29CE484222325ULL;
        for (unsigned char character : text) hash = character ^ (0x100000001B3ULL * hash);
        return hash;
    }

    std::uint64_t hash;
    const char* data;
    std::size_t size;
    std::uint64_t padding = 0;
    std::uint32_t kind = 1;
    std::uint32_t reserved = 0;
    mutable const HashedString* lastMatch = nullptr;
};

static_assert(sizeof(HashedString) == 0x30);
static_assert(offsetof(HashedString, data) == 0x8);
static_assert(offsetof(HashedString, kind) == 0x20);
static_assert(offsetof(HashedString, lastMatch) == 0x28);

}
