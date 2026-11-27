#include "opt/cost/cardinality.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <variant>

namespace opt {

namespace {

constexpr double kDefaultEqualitySel = 0.1;
constexpr double kDefaultRangeSel = 0.33;

std::optional<double> TryGetNumericLiteral(const ScalarExprPtr& expr) {
    if (!expr) return std::nullopt;
    if (const auto* lit = std::get_if<LiteralExpr>(&expr->node)) {
        if (const auto* i = std::get_if<int64_t>(&lit->value)) {
            return static_cast<double>(*i);
        }
        if (const auto* d = std::get_if<double>(&lit->value)) {
            return *d;
        }
    }
    return std::nullopt;
}

CompOp FlipComp(CompOp op) noexcept {
    switch (op) {
        case CompOp::kEq:
            return CompOp::kEq;
        case CompOp::kNe:
            return CompOp::kNe;
        case CompOp::kLt:
            return CompOp::kGt;
        case CompOp::kLe:
            return CompOp::kGe;
        case CompOp::kGt:
            return CompOp::kLt;
        case CompOp::kGe:
            return CompOp::kLe;
    }
    return op;
}

double ClampSel(double s) noexcept {
    if (std::isnan(s)) return 0.0;
    return std::clamp(s, 0.0, 1.0);
}

double EstimateComparisonSelectivity(const ComparisonExpr& cmp, const Catalog& catalog) {
    const auto* left_col = std::get_if<ColumnRefExpr>(&cmp.left->node);
    const auto* right_col = std::get_if<ColumnRefExpr>(&cmp.right->node);

    // Case 1: col1 OP col2
    if (left_col && right_col) {
        const auto& c1 = catalog.GetColumn(left_col->column_id);
        const auto& c2 = catalog.GetColumn(right_col->column_id);
        double non_null = (1.0 - c1.stats.null_fraction) * (1.0 - c2.stats.null_fraction);
        if (cmp.op == CompOp::kEq) {
            uint64_t max_ndv = std::max<uint64_t>({1, c1.stats.ndv, c2.stats.ndv});
            return ClampSel(non_null / static_cast<double>(max_ndv));
        }
        if (cmp.op == CompOp::kNe) {
            uint64_t max_ndv = std::max<uint64_t>({1, c1.stats.ndv, c2.stats.ndv});
            return ClampSel(non_null * (1.0 - 1.0 / static_cast<double>(max_ndv)));
        }
        return ClampSel(non_null * kDefaultRangeSel);
    }

    // Case 2: col OP literal (or literal OP col)
    const ColumnRefExpr* col = left_col ? left_col : right_col;
    const ScalarExprPtr& val_expr = left_col ? cmp.right : cmp.left;
    CompOp op = left_col ? cmp.op : FlipComp(cmp.op);

    if (!col) {
        return kDefaultEqualitySel;
    }

    const ColumnDef& col_def = catalog.GetColumn(col->column_id);
    double non_null = 1.0 - col_def.stats.null_fraction;
    double ndv = static_cast<double>(std::max<uint64_t>(1, col_def.stats.ndv));

    if (op == CompOp::kEq) {
        return ClampSel(non_null / ndv);
    }
    if (op == CompOp::kNe) {
        return ClampSel(non_null * (1.0 - 1.0 / ndv));
    }

    // Range comparison: <, <=, >, >=
    std::optional<double> num_val = TryGetNumericLiteral(val_expr);
    if (num_val.has_value() && col_def.stats.max_value > col_def.stats.min_value) {
        double min_v = col_def.stats.min_value;
        double max_v = col_def.stats.max_value;
        double span = max_v - min_v;
        double frac = 0.0;
        if (op == CompOp::kLt || op == CompOp::kLe) {
            frac = (*num_val - min_v) / span;
        } else {
            frac = (max_v - *num_val) / span;
        }
        return ClampSel(non_null * ClampSel(frac));
    }

    return ClampSel(non_null * kDefaultRangeSel);
}

void SplitConjuncts(const ScalarExprPtr& expr, std::vector<ScalarExprPtr>& out) {
    if (!expr) return;
    if (const auto* b = std::get_if<LogicalBoolExpr>(&expr->node)) {
        if (b->op == BoolOp::kAnd) {
            SplitConjuncts(b->left, out);
            SplitConjuncts(b->right, out);
            return;
        }
    }
    out.push_back(expr);
}

}  // namespace

double CardinalityEstimator::EstimateSelectivity(const ScalarExprPtr& predicate,
                                                 const Catalog& catalog) {
    if (!predicate) {
        return 1.0;
    }

    return std::visit(
        [&](const auto& n) -> double {
            using T = std::decay_t<decltype(n)>;
            if constexpr (std::is_same_v<T, LiteralExpr>) {
                if (const auto* b = std::get_if<bool>(&n.value)) {
                    return *b ? 1.0 : 0.0;
                }
                return 1.0;
            } else if constexpr (std::is_same_v<T, ColumnRefExpr>) {
                const auto& col_def = catalog.GetColumn(n.column_id);
                return ClampSel(1.0 - col_def.stats.null_fraction);
            } else if constexpr (std::is_same_v<T, ComparisonExpr>) {
                return EstimateComparisonSelectivity(n, catalog);
            } else if constexpr (std::is_same_v<T, LogicalBoolExpr>) {
                double sl = EstimateSelectivity(n.left, catalog);
                double sr = EstimateSelectivity(n.right, catalog);
                if (n.op == BoolOp::kAnd) {
                    return ClampSel(sl * sr);
                }
                return ClampSel(sl + sr - sl * sr);
            } else if constexpr (std::is_same_v<T, IsNullExpr>) {
                if (const auto* col = std::get_if<ColumnRefExpr>(&n.child->node)) {
                    double nf = catalog.GetColumn(col->column_id).stats.null_fraction;
                    return ClampSel(n.is_not_null ? (1.0 - nf) : nf);
                }
                return n.is_not_null ? 0.9 : 0.1;
            } else {
                return 1.0;
            }
        },
        predicate->node);
}

Cardinality CardinalityEstimator::EstimateFilter(Cardinality input_rows,
                                                 const ScalarExprPtr& predicate,
                                                 const Catalog& catalog) {
    double sel = EstimateSelectivity(predicate, catalog);
    return std::max(1.0, input_rows * sel);
}

Cardinality CardinalityEstimator::EstimateJoin(Cardinality left_rows, Cardinality right_rows,
                                               const ScalarExprPtr& condition, JoinType join_type,
                                               const Catalog& catalog) {
    double base = std::max(1.0, left_rows) * std::max(1.0, right_rows);
    double total_sel = 1.0;

    if (condition) {
        std::vector<ScalarExprPtr> conjuncts;
        SplitConjuncts(condition, conjuncts);
        for (const auto& c : conjuncts) {
            total_sel *= EstimateSelectivity(c, catalog);
        }
    }

    Cardinality inner_est = std::max(1.0, base * ClampSel(total_sel));
    if (join_type == JoinType::kLeft) {
        return std::max({1.0, left_rows, inner_est});
    }
    return inner_est;
}

Cardinality CardinalityEstimator::EstimateAggregate(Cardinality input_rows,
                                                    const std::vector<ColumnId>& group_by_cols,
                                                    const Catalog& catalog) {
    if (group_by_cols.empty()) {
        return 1.0;
    }
    double distinct_product = 1.0;
    double max_rows = std::max(1.0, input_rows);
    for (ColumnId cid : group_by_cols) {
        uint64_t ndv = std::max<uint64_t>(1, catalog.GetColumn(cid).stats.ndv);
        distinct_product *= static_cast<double>(ndv);
        if (distinct_product >= max_rows) {
            return max_rows;
        }
    }
    return std::clamp(distinct_product, 1.0, max_rows);
}

}  // namespace opt
