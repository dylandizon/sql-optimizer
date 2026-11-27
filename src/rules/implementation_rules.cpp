#include "opt/rules/implementation_rules.hpp"

#include "opt/ir/operators.hpp"
#include "opt/properties/logical_props.hpp"

namespace opt {

namespace {

void SplitAndConjuncts(const ScalarExprPtr& expr, std::vector<ScalarExprPtr>& out) {
    if (!expr) return;
    if (const auto* b = std::get_if<LogicalBoolExpr>(&expr->node)) {
        if (b->op == BoolOp::kAnd) {
            SplitAndConjuncts(b->left, out);
            SplitAndConjuncts(b->right, out);
            return;
        }
    }
    out.push_back(expr);
}

void ExtractEquiJoinKeys(const ScalarExprPtr& condition, const std::set<ColumnId>& left_cols,
                         const std::set<ColumnId>& right_cols, std::vector<ColumnId>& left_keys,
                         std::vector<ColumnId>& right_keys) {
    std::vector<ScalarExprPtr> conjuncts;
    SplitAndConjuncts(condition, conjuncts);
    for (const auto& c : conjuncts) {
        const auto* cmp = std::get_if<ComparisonExpr>(&c->node);
        if (!cmp || cmp->op != CompOp::kEq) continue;
        const auto* lcol = std::get_if<ColumnRefExpr>(&cmp->left->node);
        const auto* rcol = std::get_if<ColumnRefExpr>(&cmp->right->node);
        if (!lcol || !rcol) continue;

        if (left_cols.contains(lcol->column_id) && right_cols.contains(rcol->column_id)) {
            left_keys.push_back(lcol->column_id);
            right_keys.push_back(rcol->column_id);
        } else if (left_cols.contains(rcol->column_id) && right_cols.contains(lcol->column_id)) {
            left_keys.push_back(rcol->column_id);
            right_keys.push_back(lcol->column_id);
        }
    }
}

}  // namespace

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

LogicalScanToIndexScanRule::LogicalScanToIndexScanRule()
    : pattern_(Pattern::Node(PatternType::kLogicalScan)) {}

bool LogicalScanToIndexScanRule::Check(const BoundNode& binding, const RuleContext& ctx) const {
    const auto& scan = std::get<LogicalScan>(ctx.memo.GetExpression(*binding.expr_id).op);
    return !ctx.catalog.GetTable(scan.table_id).index_ids.empty();
}

std::vector<InsertResult> LogicalScanToIndexScanRule::Apply(const BoundNode& binding,
                                                            RuleContext& ctx) const {
    const auto& scan = std::get<LogicalScan>(ctx.memo.GetExpression(*binding.expr_id).op);
    std::vector<InsertResult> results;
    for (IndexId idx_id : ctx.catalog.GetTable(scan.table_id).index_ids) {
        results.push_back(ctx.memo.InsertExpression(
            IndexScan{scan.table_id, idx_id, nullptr}, {}, binding.group_id));
    }
    return results;
}

LogicalJoinToSortMergeJoinRule::LogicalJoinToSortMergeJoinRule()
    : pattern_(Pattern::Node(PatternType::kLogicalJoin, {Pattern::Any(), Pattern::Any()})) {}

bool LogicalJoinToSortMergeJoinRule::Check(const BoundNode& binding, const RuleContext& ctx) const {
    const auto& join = std::get<LogicalJoin>(ctx.memo.GetExpression(*binding.expr_id).op);
    if (!join.condition) return false;
    const auto& left_cols =
        EnsureLogicalProperties(ctx.memo, binding.children[0].group_id, ctx.catalog).output_columns;
    const auto& right_cols =
        EnsureLogicalProperties(ctx.memo, binding.children[1].group_id, ctx.catalog).output_columns;
    std::vector<ColumnId> lk, rk;
    ExtractEquiJoinKeys(join.condition, left_cols, right_cols, lk, rk);
    return !lk.empty();
}

std::vector<InsertResult> LogicalJoinToSortMergeJoinRule::Apply(const BoundNode& binding,
                                                                RuleContext& ctx) const {
    const auto& join = std::get<LogicalJoin>(ctx.memo.GetExpression(*binding.expr_id).op);
    const auto& left_cols =
        EnsureLogicalProperties(ctx.memo, binding.children[0].group_id, ctx.catalog).output_columns;
    const auto& right_cols =
        EnsureLogicalProperties(ctx.memo, binding.children[1].group_id, ctx.catalog).output_columns;
    std::vector<ColumnId> lk, rk;
    ExtractEquiJoinKeys(join.condition, left_cols, right_cols, lk, rk);
    if (lk.empty()) return {};

    return {ctx.memo.InsertExpression(
        SortMergeJoin{join.join_type, join.condition, std::move(lk), std::move(rk)},
        {binding.children[0].group_id, binding.children[1].group_id}, binding.group_id)};
}

LogicalAggToStreamAggRule::LogicalAggToStreamAggRule()
    : pattern_(Pattern::Node(PatternType::kLogicalAggregate, {Pattern::Any()})) {}

std::vector<InsertResult> LogicalAggToStreamAggRule::Apply(const BoundNode& binding,
                                                           RuleContext& ctx) const {
    const auto& agg = std::get<LogicalAggregate>(ctx.memo.GetExpression(*binding.expr_id).op);
    return {ctx.memo.InsertExpression(StreamAggregate{agg.group_by_cols, agg.agg_exprs},
                                      {binding.children[0].group_id}, binding.group_id)};
}

}  // namespace opt
