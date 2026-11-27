#include "opt/rules/transformation_rules.hpp"

#include <algorithm>
#include <set>

#include "opt/ir/operators.hpp"
#include "opt/ir/scalar_expr.hpp"
#include "opt/properties/logical_props.hpp"

namespace opt {

namespace {

bool IsMultiTableGroup(const Memo& memo, GroupId gid) {
    const Group& g = memo.GetGroup(gid);
    for (ExprId eid : g.logical_exprs) {
        const GroupExpression& e = memo.GetExpression(eid);
        if (e.is_deleted) continue;
        if (std::holds_alternative<LogicalJoin>(e.op)) {
            return true;
        }
        if ((std::holds_alternative<LogicalFilter>(e.op) ||
             std::holds_alternative<LogicalProject>(e.op)) &&
            !e.child_groups.empty()) {
            if (IsMultiTableGroup(memo, e.child_groups[0])) {
                return true;
            }
        }
    }
    return false;
}

void SplitConjuncts(const ScalarExprPtr& expr, std::vector<ScalarExprPtr>& out) {
    if (!expr) return;
    if (const auto* bool_expr = std::get_if<LogicalBoolExpr>(&expr->node)) {
        if (bool_expr->op == BoolOp::kAnd) {
            SplitConjuncts(bool_expr->left, out);
            SplitConjuncts(bool_expr->right, out);
            return;
        }
    }
    out.push_back(expr);
}

ScalarExprPtr CombineConjuncts(const std::vector<ScalarExprPtr>& preds) {
    if (preds.empty()) return nullptr;
    ScalarExprPtr acc = preds[0];
    for (size_t i = 1; i < preds.size(); ++i) {
        acc = ScalarExpr::MakeAnd(std::move(acc), preds[i]);
    }
    return acc;
}

bool IsSubsetOf(const std::set<ColumnId>& sub, const std::set<ColumnId>& sup) {
    return std::includes(sup.begin(), sup.end(), sub.begin(), sub.end());
}

}  // namespace

// ============================================================================
// JoinCommutativityRule: A ⋈ B -> B ⋈ A
// ============================================================================

JoinCommutativityRule::JoinCommutativityRule()
    : pattern_(Pattern::Node(PatternType::kLogicalJoin, {Pattern::Any(), Pattern::Any()})) {}

bool JoinCommutativityRule::Check(const BoundNode& binding, const RuleContext& ctx) const {
    const GroupExpression& expr = ctx.memo.GetExpression(*binding.expr_id);
    const auto& join = std::get<LogicalJoin>(expr.op);
    if (join.join_type != JoinType::kInner) {
        return false;
    }
    if (!ctx.enable_bushy && IsMultiTableGroup(ctx.memo, binding.children[0].group_id)) {
        // In left-deep mode, the right child of a join must not be a multi-table join group.
        return false;
    }
    return true;
}

std::vector<InsertResult> JoinCommutativityRule::Apply(const BoundNode& binding,
                                                       RuleContext& ctx) const {
    const GroupExpression& expr = ctx.memo.GetExpression(*binding.expr_id);
    const auto& join = std::get<LogicalJoin>(expr.op);

    GroupId left_gid = binding.children[0].group_id;
    GroupId right_gid = binding.children[1].group_id;

    return {ctx.memo.InsertExpression(LogicalJoin{JoinType::kInner, join.condition},
                                      {right_gid, left_gid}, binding.group_id)};
}

// ============================================================================
// JoinAssociativityRule: (A ⋈ B) ⋈ C -> A ⋈ (B ⋈ C)
// ============================================================================

JoinAssociativityRule::JoinAssociativityRule()
    : pattern_(Pattern::Node(
          PatternType::kLogicalJoin,
          {Pattern::Node(PatternType::kLogicalJoin, {Pattern::Any(), Pattern::Any()}),
           Pattern::Any()})) {}

bool JoinAssociativityRule::Check(const BoundNode& binding, const RuleContext& ctx) const {
    if (!ctx.enable_bushy) {
        return false;  // A ⋈ (B ⋈ C) puts a multi-table join on the right child
    }
    const GroupExpression& outer = ctx.memo.GetExpression(*binding.expr_id);
    const GroupExpression& inner = ctx.memo.GetExpression(*binding.children[0].expr_id);
    const auto& outer_join = std::get<LogicalJoin>(outer.op);
    const auto& inner_join = std::get<LogicalJoin>(inner.op);
    return outer_join.join_type == JoinType::kInner && inner_join.join_type == JoinType::kInner;
}

std::vector<InsertResult> JoinAssociativityRule::Apply(const BoundNode& binding,
                                                       RuleContext& ctx) const {
    const GroupExpression& outer = ctx.memo.GetExpression(*binding.expr_id);
    const GroupExpression& inner = ctx.memo.GetExpression(*binding.children[0].expr_id);
    const auto& outer_join = std::get<LogicalJoin>(outer.op);
    const auto& inner_join = std::get<LogicalJoin>(inner.op);

    GroupId a_gid = binding.children[0].children[0].group_id;
    GroupId b_gid = binding.children[0].children[1].group_id;
    GroupId c_gid = binding.children[1].group_id;

    const auto& cols_b = EnsureLogicalProperties(ctx.memo, b_gid, ctx.catalog).output_columns;
    const auto& cols_c = EnsureLogicalProperties(ctx.memo, c_gid, ctx.catalog).output_columns;

    std::set<ColumnId> cols_bc = cols_b;
    cols_bc.insert(cols_c.begin(), cols_c.end());

    std::vector<ScalarExprPtr> all_conjuncts;
    SplitConjuncts(inner_join.condition, all_conjuncts);
    SplitConjuncts(outer_join.condition, all_conjuncts);

    std::vector<ScalarExprPtr> bc_preds;
    std::vector<ScalarExprPtr> abc_preds;
    for (const auto& pred : all_conjuncts) {
        std::set<ColumnId> p_cols;
        pred->CollectColumns(p_cols);
        if (!p_cols.empty() && IsSubsetOf(p_cols, cols_bc)) {
            bc_preds.push_back(pred);
        } else {
            abc_preds.push_back(pred);
        }
    }

    // Avoid introducing unnecessary cross-products when original joins had predicates
    if (!all_conjuncts.empty() && bc_preds.empty()) {
        return {};
    }

    ScalarExprPtr bc_cond = CombineConjuncts(bc_preds);
    ScalarExprPtr abc_cond = CombineConjuncts(abc_preds);

    InsertResult bc_res =
        ctx.memo.InsertExpression(LogicalJoin{JoinType::kInner, bc_cond}, {b_gid, c_gid});
    InsertResult root_res = ctx.memo.InsertExpression(
        LogicalJoin{JoinType::kInner, abc_cond}, {a_gid, bc_res.group_id}, binding.group_id);

    return {bc_res, root_res};
}

// ============================================================================
// FilterPushdownJoinRule: Filter(p, Join(L, R)) -> Join'(Filter(pL, L), Filter(pR, R))
// ============================================================================

FilterPushdownJoinRule::FilterPushdownJoinRule()
    : pattern_(Pattern::Node(
          PatternType::kLogicalFilter,
          {Pattern::Node(PatternType::kLogicalJoin, {Pattern::Any(), Pattern::Any()})})) {}

bool FilterPushdownJoinRule::Check(const BoundNode& binding, const RuleContext& ctx) const {
    const GroupExpression& join_expr = ctx.memo.GetExpression(*binding.children[0].expr_id);
    const auto& join = std::get<LogicalJoin>(join_expr.op);
    return join.join_type == JoinType::kInner;
}

std::vector<InsertResult> FilterPushdownJoinRule::Apply(const BoundNode& binding,
                                                        RuleContext& ctx) const {
    const GroupExpression& filter_expr = ctx.memo.GetExpression(*binding.expr_id);
    const GroupExpression& join_expr = ctx.memo.GetExpression(*binding.children[0].expr_id);
    const auto& filter = std::get<LogicalFilter>(filter_expr.op);
    const auto& join = std::get<LogicalJoin>(join_expr.op);

    GroupId left_gid = binding.children[0].children[0].group_id;
    GroupId right_gid = binding.children[0].children[1].group_id;

    const auto& left_cols = EnsureLogicalProperties(ctx.memo, left_gid, ctx.catalog).output_columns;
    const auto& right_cols =
        EnsureLogicalProperties(ctx.memo, right_gid, ctx.catalog).output_columns;

    std::vector<ScalarExprPtr> filter_conjuncts;
    SplitConjuncts(filter.predicate, filter_conjuncts);

    std::vector<ScalarExprPtr> left_preds;
    std::vector<ScalarExprPtr> right_preds;
    std::vector<ScalarExprPtr> join_preds;
    SplitConjuncts(join.condition, join_preds);

    for (const auto& pred : filter_conjuncts) {
        std::set<ColumnId> p_cols;
        pred->CollectColumns(p_cols);
        if (!p_cols.empty() && IsSubsetOf(p_cols, left_cols)) {
            left_preds.push_back(pred);
        } else if (!p_cols.empty() && IsSubsetOf(p_cols, right_cols)) {
            right_preds.push_back(pred);
        } else {
            join_preds.push_back(pred);
        }
    }

    std::vector<InsertResult> results;
    GroupId new_left = left_gid;
    GroupId new_right = right_gid;

    if (!left_preds.empty()) {
        InsertResult l_res =
            ctx.memo.InsertExpression(LogicalFilter{CombineConjuncts(left_preds)}, {left_gid});
        new_left = l_res.group_id;
        results.push_back(l_res);
    }
    if (!right_preds.empty()) {
        InsertResult r_res =
            ctx.memo.InsertExpression(LogicalFilter{CombineConjuncts(right_preds)}, {right_gid});
        new_right = r_res.group_id;
        results.push_back(r_res);
    }

    InsertResult join_res = ctx.memo.InsertExpression(
        LogicalJoin{JoinType::kInner, CombineConjuncts(join_preds)}, {new_left, new_right},
        binding.group_id);
    results.push_back(join_res);
    return results;
}

// ============================================================================
// FilterPushdownProjectRule: Filter(p, Project(cols, C)) -> Project(cols, Filter(p, C))
// ============================================================================

FilterPushdownProjectRule::FilterPushdownProjectRule()
    : pattern_(Pattern::Node(PatternType::kLogicalFilter,
                             {Pattern::Node(PatternType::kLogicalProject, {Pattern::Any()})})) {}

std::vector<InsertResult> FilterPushdownProjectRule::Apply(const BoundNode& binding,
                                                           RuleContext& ctx) const {
    const GroupExpression& filter_expr = ctx.memo.GetExpression(*binding.expr_id);
    const GroupExpression& proj_expr = ctx.memo.GetExpression(*binding.children[0].expr_id);
    const auto& filter = std::get<LogicalFilter>(filter_expr.op);
    const auto& proj = std::get<LogicalProject>(proj_expr.op);

    GroupId child_gid = binding.children[0].children[0].group_id;

    InsertResult pushed_filter =
        ctx.memo.InsertExpression(LogicalFilter{filter.predicate}, {child_gid});
    InsertResult outer_proj = ctx.memo.InsertExpression(
        LogicalProject{proj.projections}, {pushed_filter.group_id}, binding.group_id);
    return {pushed_filter, outer_proj};
}

// ============================================================================
// ProjectionPushdownRule: Project(c1, Project(c2, Child)) -> Project(c1, Child)
// ============================================================================

ProjectionPushdownRule::ProjectionPushdownRule()
    : pattern_(Pattern::Node(PatternType::kLogicalProject,
                             {Pattern::Node(PatternType::kLogicalProject, {Pattern::Any()})})) {}

std::vector<InsertResult> ProjectionPushdownRule::Apply(const BoundNode& binding,
                                                        RuleContext& ctx) const {
    const GroupExpression& outer_proj_expr = ctx.memo.GetExpression(*binding.expr_id);
    const auto& outer_proj = std::get<LogicalProject>(outer_proj_expr.op);
    GroupId grandchild_gid = binding.children[0].children[0].group_id;

    return {ctx.memo.InsertExpression(LogicalProject{outer_proj.projections}, {grandchild_gid},
                                      binding.group_id)};
}

}  // namespace opt
