#pragma once

#include <vector>

#include "opt/catalog/catalog.hpp"
#include "opt/ir/plan_node.hpp"
#include "opt/ir/scalar_expr.hpp"

namespace opt {

class PlanBuilder {
public:
    explicit PlanBuilder(const Catalog& catalog) : catalog_(catalog) {}

    LogicalPlanNodePtr Scan(const std::string& table_name) const;
    LogicalPlanNodePtr Scan(TableId table_id) const;

    LogicalPlanNodePtr Filter(LogicalPlanNodePtr input, ScalarExprPtr predicate) const;

    LogicalPlanNodePtr Project(LogicalPlanNodePtr input, std::vector<ColumnId> projections) const;

    LogicalPlanNodePtr Join(LogicalPlanNodePtr left, LogicalPlanNodePtr right,
                            ScalarExprPtr condition, JoinType join_type = JoinType::kInner) const;

    LogicalPlanNodePtr Aggregate(LogicalPlanNodePtr input, std::vector<ColumnId> group_by_cols,
                                 std::vector<AggExpr> agg_exprs) const;

    ColumnId ColId(const std::string& qualified_name) const;
    ScalarExprPtr Col(const std::string& qualified_name) const;

private:
    const Catalog& catalog_;
};

}  // namespace opt
