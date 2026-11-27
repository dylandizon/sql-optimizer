#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace opt {

// Deterministic 64-bit hash combine ( splitmix64 / boost::hash_combine style )
inline void HashCombineRaw(size_t& seed, size_t value) noexcept {
    seed ^= value + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);
}

template <typename T>
inline void HashCombine(size_t& seed, const T& v) noexcept {
    HashCombineRaw(seed, std::hash<T>{}(v));
}

}  // namespace opt
