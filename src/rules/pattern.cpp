#include "opt/rules/pattern.hpp"

namespace opt {

PatternType PatternTypeFromOperator(const Operator& op) {
    return std::visit(
        [](const auto& node) -> PatternType {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, LogicalScan>) return PatternType::kLogicalScan;
            if constexpr (std::is_same_v<T, LogicalFilter>) return PatternType::kLogicalFilter;
            if constexpr (std::is_same_v<T, LogicalProject>) return PatternType::kLogicalProject;
            if constexpr (std::is_same_v<T, LogicalJoin>) return PatternType::kLogicalJoin;
            if constexpr (std::is_same_v<T, LogicalAggregate>) return PatternType::kLogicalAggregate;
            return PatternType::kAny;
        },
        op);
}

namespace {

void BindRecursive(const Memo& memo, ExprId expr_id, const Pattern& pattern,
                   std::vector<BoundNode>& out) {
    const GroupExpression& expr = memo.GetExpression(expr_id);
    if (expr.is_deleted || !expr.IsLogical()) {
        return;
    }

    GroupId canonical_gid = memo.ResolveGroupId(expr.group_id);

    if (pattern.type == PatternType::kAny) {
        out.push_back(BoundNode{canonical_gid, std::nullopt, {}});
        return;
    }

    if (PatternTypeFromOperator(expr.op) != pattern.type) {
        return;
    }
    if (expr.child_groups.size() != pattern.children.size()) {
        return;
    }

    if (pattern.children.empty()) {
        out.push_back(BoundNode{canonical_gid, expr_id, {}});
        return;
    }

    // Collect bindings for each child slot
    std::vector<std::vector<BoundNode>> child_choices(pattern.children.size());
    for (size_t i = 0; i < pattern.children.size(); ++i) {
        GroupId child_gid = memo.ResolveGroupId(expr.child_groups[i]);
        const Pattern& child_pat = pattern.children[i];
        if (child_pat.type == PatternType::kAny) {
            child_choices[i].push_back(BoundNode{child_gid, std::nullopt, {}});
        } else {
            const Group& child_group = memo.GetGroup(child_gid);
            // Snapshot logical_exprs in deterministic insertion order
            for (ExprId child_eid : child_group.logical_exprs) {
                BindRecursive(memo, child_eid, child_pat, child_choices[i]);
            }
        }
        if (child_choices[i].empty()) {
            return;  // Short-circuit if any child slot has zero matches
        }
    }

    // Cartesian product across child slots (1 or 2 children for all relational ops)
    if (pattern.children.size() == 1) {
        for (auto& c0 : child_choices[0]) {
            out.push_back(BoundNode{canonical_gid, expr_id, {std::move(c0)}});
        }
    } else if (pattern.children.size() == 2) {
        for (const auto& c0 : child_choices[0]) {
            for (const auto& c1 : child_choices[1]) {
                out.push_back(BoundNode{canonical_gid, expr_id, {c0, c1}});
            }
        }
    } else {
        // Generic N-ary fallback
        std::vector<size_t> indices(pattern.children.size(), 0);
        while (true) {
            std::vector<BoundNode> kids;
            kids.reserve(pattern.children.size());
            for (size_t i = 0; i < pattern.children.size(); ++i) {
                kids.push_back(child_choices[i][indices[i]]);
            }
            out.push_back(BoundNode{canonical_gid, expr_id, std::move(kids)});

            size_t pos = pattern.children.size();
            while (pos > 0) {
                --pos;
                if (++indices[pos] < child_choices[pos].size()) {
                    break;
                }
                indices[pos] = 0;
                if (pos == 0) {
                    return;
                }
            }
        }
    }
}

}  // namespace

std::vector<BoundNode> PatternBinder::Bind(const Memo& memo, ExprId root_expr_id,
                                           const Pattern& pattern) {
    std::vector<BoundNode> results;
    if (pattern.type == PatternType::kAny) {
        const GroupExpression& expr = memo.GetExpression(root_expr_id);
        if (!expr.is_deleted) {
            results.push_back(BoundNode{memo.ResolveGroupId(expr.group_id), std::nullopt, {}});
        }
        return results;
    }
    BindRecursive(memo, root_expr_id, pattern, results);
    return results;
}

}  // namespace opt
