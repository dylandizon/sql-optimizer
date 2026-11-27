#include "opt/rules/implementation_rules.hpp"

#include "opt/ir/operators.hpp"

namespace opt {

LogicalScanToSeqScanRule::LogicalScanToSeqScanRule()
    : pattern_(Pattern::Node(PatternType::kLogicalScan)) {}

std::vector<InsertResult> LogicalScanToSeqScanRule::Apply(const BoundNode& binding,
                                                          RuleContext& ctx) const {
    const auto& scan = std::get<LogicalScan>(ctx.memo.GetExpression(*binding.expr_id).op);
    return {ctx.memo.InsertExpression(SeqScan{scan.table_id}, {}, binding.group_id)};
}

LogicalFilterToFilterRule::LogicalFilterToFilterRule()
    : pattern_(Pattern::Node(PatternType::kLogicalFilter, {Pattern::Any()})) {}

std::vector<InsertResult> LogicalFilterToFilterRule::Apply(const BoundNode& binding,
                                                           RuleContext& ctx) const {
    const auto& filter = std::get<LogicalFilter>(ctx.memo.GetExpression(*binding.expr_id).op);
    return {ctx.memo.InsertExpression(Filter{filter.predicate}, {binding.children[0].group_id},
                                      binding.group_id)};
}

LogicalProjectToProjectRule::LogicalProjectToProjectRule()
    : pattern_(Pattern::Node(PatternType::kLogicalProject, {Pattern::Any()})) {}

std::vector<InsertResult> LogicalProjectToProjectRule::Apply(const BoundNode& binding,
                                                             RuleContext& ctx) const {
    const auto& proj = std::get<LogicalProject>(ctx.memo.GetExpression(*binding.expr_id).op);
    return {ctx.memo.InsertExpression(Project{proj.projections}, {binding.children[0].group_id},
                                      binding.group_id)};
}

LogicalJoinToHashJoinRule::LogicalJoinToHashJoinRule()
    : pattern_(Pattern::Node(PatternType::kLogicalJoin, {Pattern::Any(), Pattern::Any()})) {}

std::vector<InsertResult> LogicalJoinToHashJoinRule::Apply(const BoundNode& binding,
                                                           RuleContext& ctx) const {
    const auto& join = std::get<LogicalJoin>(ctx.memo.GetExpression(*binding.expr_id).op);
    return {ctx.memo.InsertExpression(
        HashJoin{join.join_type, join.condition},
        {binding.children[0].group_id, binding.children[1].group_id}, binding.group_id)};
}

LogicalJoinToNLJRule::LogicalJoinToNLJRule()
    : pattern_(Pattern::Node(PatternType::kLogicalJoin, {Pattern::Any(), Pattern::Any()})) {}

std::vector<InsertResult> LogicalJoinToNLJRule::Apply(const BoundNode& binding,
                                                      RuleContext& ctx) const {
    const auto& join = std::get<LogicalJoin>(ctx.memo.GetExpression(*binding.expr_id).op);
    return {ctx.memo.InsertExpression(
        NestedLoopJoin{join.join_type, join.condition},
        {binding.children[0].group_id, binding.children[1].group_id}, binding.group_id)};
}

LogicalAggToHashAggRule::LogicalAggToHashAggRule()
    : pattern_(Pattern::Node(PatternType::kLogicalAggregate, {Pattern::Any()})) {}

std::vector<InsertResult> LogicalAggToHashAggRule::Apply(const BoundNode& binding,
                                                         RuleContext& ctx) const {
    const auto& agg = std::get<LogicalAggregate>(ctx.memo.GetExpression(*binding.expr_id).op);
    return {ctx.memo.InsertExpression(HashAggregate{agg.group_by_cols, agg.agg_exprs},
                                      {binding.children[0].group_id}, binding.group_id)};
}

}  // namespace opt
