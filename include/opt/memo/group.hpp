#pragma once

#include <map>
#include <memory_resource>
#include <optional>
#include <set>
#include <vector>

#include "opt/common/types.hpp"
#include "opt/properties/physical_props.hpp"

namespace opt {

struct LogicalProperties {
    std::set<ColumnId> output_columns;
    Cardinality estimated_rows{0.0};
};

struct Winner {
    ExprId expr_id;
    Cost cost{0.0};
};

struct Group {
    explicit Group(GroupId group_id,
                   std::pmr::memory_resource* mr = std::pmr::get_default_resource())
        : id(group_id),
          logical_exprs(mr),
          physical_exprs(mr),
          winners(mr),
          optimized_props(mr),
          failed_bounds(mr) {}

    GroupId id;
    bool is_explored{false};

    // Deterministic insertion-ordered lists of active (non-deleted) expressions in this group
    std::pmr::vector<ExprId> logical_exprs;
    std::pmr::vector<ExprId> physical_exprs;

    std::optional<LogicalProperties> logical_props;

    // Property-keyed winner cache, optimization completion flags, and failed upper bounds
    std::pmr::map<PropertySet, Winner> winners;
    std::pmr::set<PropertySet> optimized_props;
    std::pmr::map<PropertySet, Cost> failed_bounds;
};

}  // namespace opt
