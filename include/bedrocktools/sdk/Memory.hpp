#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>

namespace bedrocktools::sdk {

inline std::uintptr_t followArm64Call(std::uintptr_t address) {
    if (!address) return 0;
    std::uint32_t instruction;
    std::memcpy(&instruction, reinterpret_cast<const void*>(address), sizeof(instruction));
    if ((instruction & 0xfc000000u) != 0x94000000u) return 0;
    const auto immediate = static_cast<std::int64_t>(instruction & 0x03ffffffu);
    const auto offset = (immediate >= 0x02000000 ? immediate - 0x04000000 : immediate) * 4;
    return static_cast<std::uintptr_t>(static_cast<std::intptr_t>(address) + offset);
}

inline bool makeWritableExecutable(void* address, std::size_t size) {
    if (!address || size == 0) return false;
    const long pageSizeValue = sysconf(_SC_PAGESIZE);
    if (pageSizeValue <= 0) return false;
    const auto pageSize = static_cast<std::uintptr_t>(pageSizeValue);
    const auto start = reinterpret_cast<std::uintptr_t>(address);
    const auto pageStart = start & ~(pageSize - 1);
    const auto pageEnd = (start + size + pageSize - 1) & ~(pageSize - 1);
    const auto protectSize = static_cast<std::size_t>(pageEnd - pageStart);
    return mprotect(reinterpret_cast<void*>(pageStart), protectSize, PROT_READ | PROT_WRITE | PROT_EXEC) == 0;
}

inline bool patchMemory(void* address, const void* data, std::size_t size) {
    if (!address || !data || size == 0) return false;
    const long pageSizeValue = sysconf(_SC_PAGESIZE);
    if (pageSizeValue <= 0) return false;
    const auto pageSize = static_cast<std::uintptr_t>(pageSizeValue);
    const auto start = reinterpret_cast<std::uintptr_t>(address);
    const auto pageStart = start & ~(pageSize - 1);
    const auto pageEnd = (start + size + pageSize - 1) & ~(pageSize - 1);
    const auto protectSize = static_cast<std::size_t>(pageEnd - pageStart);
    if (!makeWritableExecutable(address, size)) return false;
    std::memcpy(address, data, size);
    __builtin___clear_cache(static_cast<char*>(address), static_cast<char*>(address) + size);
    mprotect(reinterpret_cast<void*>(pageStart), protectSize, PROT_READ | PROT_EXEC);
    return true;
}

template <class T>
T& field(void* object, std::size_t offset) {
    return *reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(object) + offset);
}

template <class T>
const T& field(const void* object, std::size_t offset) {
    return *reinterpret_cast<const T*>(reinterpret_cast<std::uintptr_t>(object) + offset);
}

template <class Return, class... Args>
Return virtualCall(void* instance, std::size_t index, Args&&... args) {
    auto table = *reinterpret_cast<void***>(instance);
    auto function = reinterpret_cast<Return(*)(void*, Args...)>(table[index]);
    return function(instance, std::forward<Args>(args)...);
}

}
