#pragma once

#include <map>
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
    GroupId id;
    bool is_explored{false};

    // Deterministic insertion-ordered lists of active (non-deleted) expressions in this group
    std::vector<ExprId> logical_exprs;
    std::vector<ExprId> physical_exprs;

    std::optional<LogicalProperties> logical_props;

    // Property-keyed winner cache, optimization completion flags, and failed upper bounds
    std::map<PropertySet, Winner> winners;
    std::set<PropertySet> optimized_props;
    std::map<PropertySet, Cost> failed_bounds;
};

}  // namespace opt
