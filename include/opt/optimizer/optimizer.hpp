#pragma once

#include <memory>
#include <optional>

#include "opt/catalog/catalog.hpp"
#include "opt/common/arena.hpp"
#include "opt/ir/plan_node.hpp"
#include "opt/memo/memo.hpp"
#include "opt/optimizer/telemetry.hpp"
#include "opt/properties/physical_props.hpp"
#include "opt/rules/rule.hpp"

namespace opt {

struct OptimizerConfig {
    bool enable_bushy{true};
    bool enable_pruning{true};
};

struct OptimizeResult {
    PhysicalPlanNodePtr best_plan;
    Cost total_cost{0.0};
    GroupId root_group;
    OptimizerTelemetry telemetry;
};

class Optimizer {
public:
    explicit Optimizer(const Catalog& catalog, OptimizerConfig config = {});

    // Optimizes the given logical plan tree under the given root physical property requirements
    // and returns the lowest-cost physical plan, total cost, root GroupId, and telemetry.
    OptimizeResult Optimize(const LogicalPlanNodePtr& logical_plan,
                            const PropertySet& required_props = PropertySet::Empty());

    // Exposes the Memo from the most recent Optimize() call for diagnostics / DOT export.
    const Memo& GetMemo() const noexcept { return *memo_; }

    // Extracts the winning PhysicalPlanNodePtr tree from the Memo rooted at `group_id`
    // for the given required PropertySet.
    PhysicalPlanNodePtr ExtractBestPlan(
        GroupId group_id, const PropertySet& required_props = PropertySet::Empty()) const;

private:
    const Catalog& catalog_;
    OptimizerConfig config_;
    RuleSet rule_set_;
    OptimizationContext context_;
    std::optional<Memo> memo_;
};

}  // namespace opt
