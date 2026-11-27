#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <ostream>
#include <string>

namespace opt {

// Macro to define strong integer IDs with value semantics, ordering, and hashing.
#define OPT_DEFINE_STRONG_ID(Name)                                              \
    struct Name {                                                               \
        uint32_t value{std::numeric_limits<uint32_t>::max()};                   \
                                                                                \
        constexpr Name() = default;                                             \
        constexpr explicit Name(uint32_t v) : value(v) {}                       \
                                                                                \
        constexpr bool IsValid() const noexcept {                               \
            return value != std::numeric_limits<uint32_t>::max();               \
        }                                                                       \
                                                                                \
        static constexpr Name Invalid() noexcept { return Name{}; }             \
                                                                                \
        constexpr auto operator<=>(const Name&) const noexcept = default;       \
                                                                                \
        friend std::ostream& operator<<(std::ostream& os, const Name& id) {     \
            if (!id.IsValid()) return os << #Name "(Invalid)";                  \
            return os << #Name "(" << id.value << ")";                          \
        }                                                                       \
    };

OPT_DEFINE_STRONG_ID(GroupId)
OPT_DEFINE_STRONG_ID(ExprId)
OPT_DEFINE_STRONG_ID(TableId)
OPT_DEFINE_STRONG_ID(ColumnId)
OPT_DEFINE_STRONG_ID(IndexId)

#undef OPT_DEFINE_STRONG_ID

using Cost = double;
using Cardinality = double;
using RuleMask = uint64_t;

enum class DataType : uint8_t {
    kInt64 = 0,
    kFloat64 = 1,
    kString = 2,
    kBool = 3,
};

inline std::string ToString(DataType type) {
    switch (type) {
        case DataType::kInt64:
            return "INT64";
        case DataType::kFloat64:
            return "FLOAT64";
        case DataType::kString:
            return "STRING";
        case DataType::kBool:
            return "BOOL";
    }
    return "UNKNOWN";
}

}  // namespace opt

namespace std {

template <>
struct hash<opt::GroupId> {
    size_t operator()(const opt::GroupId& id) const noexcept {
        return std::hash<uint32_t>{}(id.value);
    }
};

template <>
struct hash<opt::ExprId> {
    size_t operator()(const opt::ExprId& id) const noexcept {
        return std::hash<uint32_t>{}(id.value);
    }
};

template <>
struct hash<opt::TableId> {
    size_t operator()(const opt::TableId& id) const noexcept {
        return std::hash<uint32_t>{}(id.value);
    }
};

template <>
struct hash<opt::ColumnId> {
    size_t operator()(const opt::ColumnId& id) const noexcept {
        return std::hash<uint32_t>{}(id.value);
    }
};

template <>
struct hash<opt::IndexId> {
    size_t operator()(const opt::IndexId& id) const noexcept {
        return std::hash<uint32_t>{}(id.value);
    }
};

}  // namespace std
