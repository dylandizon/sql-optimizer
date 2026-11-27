#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "opt/catalog/catalog.hpp"
#include "opt/common/types.hpp"

namespace opt {

enum class SortDirection : uint8_t {
    kAsc = 0,
    kDesc = 1,
};

struct SortSpec {
    ColumnId column_id;
    SortDirection direction{SortDirection::kAsc};

    constexpr auto operator<=>(const SortSpec&) const noexcept = default;
};

// Represents a physical property requirement or delivery (currently ordered SortOrder).
// Ordered and comparable so it can be used as a deterministic std::map key.
struct PropertySet {
    std::vector<SortSpec> sort_order;

    static PropertySet Empty() noexcept { return PropertySet{}; }

    bool IsEmpty() const noexcept { return sort_order.empty(); }

    // Returns true if `this` (delivered properties) satisfies `required`.
    // Prefix satisfaction: (a ASC, b DESC) satisfies (), (a ASC), and (a ASC, b DESC),
    // but not (b DESC) or (a DESC).
    bool Satisfies(const PropertySet& required) const noexcept;

    auto operator<=>(const PropertySet&) const noexcept = default;

    std::string ToString(const Catalog* catalog = nullptr) const;
};

}  // namespace opt
