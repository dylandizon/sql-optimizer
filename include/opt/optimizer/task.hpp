#pragma once

#include <cstddef>
#include <variant>
#include <vector>

#include "opt/common/types.hpp"
#include "opt/properties/physical_props.hpp"
#include "opt/rules/rule.hpp"

namespace opt {

struct OptimizeGroupTask {
    GroupId group_id;
    PropertySet required_props;
    Cost upper_bound;
};

struct FinalizeGroupOptimizationTask {
    GroupId group_id;
    PropertySet required_props;
    Cost upper_bound;
};

struct ExploreGroupTask {
    GroupId group_id;
};

struct OptimizeExprTask {
    ExprId expr_id;
    PropertySet required_props;
    Cost upper_bound;
};

struct ExploreExprTask {
    ExprId expr_id;
};

struct ApplyRuleTask {
    ExprId expr_id;
    const Rule* rule;
    bool for_exploration{false};
    PropertySet required_props;
    Cost upper_bound{0.0};
};

struct OptimizeInputsTask {
    ExprId expr_id;
    PropertySet required_props;
    Cost upper_bound;
    size_t next_child_idx{0};
    Cost local_cost{0.0};
    Cost accumulated_cost{0.0};
    bool initialized{false};
    std::vector<PropertySet> child_required_props;
};

using Task = std::variant<OptimizeGroupTask, FinalizeGroupOptimizationTask, ExploreGroupTask,
                          OptimizeExprTask, ExploreExprTask, ApplyRuleTask, OptimizeInputsTask>;

}  // namespace opt
