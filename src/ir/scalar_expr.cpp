#include "opt/ir/scalar_expr.hpp"

#include <algorithm>
#include <sstream>
#include <tuple>

#include "opt/catalog/catalog.hpp"
#include "opt/common/hash.hpp"

namespace opt {

namespace {

CompOp FlipCompOp(CompOp op) noexcept {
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

std::string CompOpToString(CompOp op) {
    switch (op) {
        case CompOp::kEq:
            return "=";
        case CompOp::kNe:
            return "!=";
        case CompOp::kLt:
            return "<";
        case CompOp::kLe:
            return "<=";
        case CompOp::kGt:
            return ">";
        case CompOp::kGe:
            return ">=";
    }
    return "?";
}

std::string BoolOpToString(BoolOp op) {
    switch (op) {
        case BoolOp::kAnd:
            return "AND";
        case BoolOp::kOr:
            return "OR";
    }
    return "?";
}

std::string ArithOpToString(ArithOp op) {
    switch (op) {
        case ArithOp::kAdd:
            return "+";
        case ArithOp::kSub:
            return "-";
        case ArithOp::kMul:
            return "*";
        case ArithOp::kDiv:
            return "/";
    }
    return "?";
}

size_t HashLiteral(const LiteralValue& val) noexcept {
    size_t seed = val.index();
    std::visit([&](const auto& v) { HashCombine(seed, v); }, val);
    return seed;
}

// Deterministic structural tie-breaker for canonical operand ordering
bool IsCanonicallyLess(const ScalarExpr& a, const ScalarExpr& b) {
    size_t ha = a.Hash();
    size_t hb = b.Hash();
    if (ha != hb) {
        return ha < hb;
    }
    return a.ToString(nullptr) < b.ToString(nullptr);
}

}  // namespace

ScalarExprPtr ScalarExpr::MakeCol(ColumnId col_id) {
    return std::make_shared<const ScalarExpr>(ColumnRefExpr{col_id});
}

ScalarExprPtr ScalarExpr::MakeInt(int64_t val) {
    return std::make_shared<const ScalarExpr>(LiteralExpr{LiteralValue{val}});
}

ScalarExprPtr ScalarExpr::MakeFloat(double val) {
    return std::make_shared<const ScalarExpr>(LiteralExpr{LiteralValue{val}});
}

ScalarExprPtr ScalarExpr::MakeString(std::string val) {
    return std::make_shared<const ScalarExpr>(LiteralExpr{LiteralValue{std::move(val)}});
}

ScalarExprPtr ScalarExpr::MakeBool(bool val) {
    return std::make_shared<const ScalarExpr>(LiteralExpr{LiteralValue{val}});
}

ScalarExprPtr ScalarExpr::MakeComp(CompOp op, ScalarExprPtr lhs, ScalarExprPtr rhs) {
    auto expr = std::make_shared<const ScalarExpr>(
        ComparisonExpr{op, std::move(lhs), std::move(rhs)});
    return expr->Normalize();
}

ScalarExprPtr ScalarExpr::MakeEq(ScalarExprPtr lhs, ScalarExprPtr rhs) {
    return MakeComp(CompOp::kEq, std::move(lhs), std::move(rhs));
}

ScalarExprPtr ScalarExpr::MakeBoolOp(BoolOp op, ScalarExprPtr lhs, ScalarExprPtr rhs) {
    auto expr = std::make_shared<const ScalarExpr>(
        LogicalBoolExpr{op, std::move(lhs), std::move(rhs)});
    return expr->Normalize();
}

ScalarExprPtr ScalarExpr::MakeAnd(ScalarExprPtr lhs, ScalarExprPtr rhs) {
    return MakeBoolOp(BoolOp::kAnd, std::move(lhs), std::move(rhs));
}

ScalarExprPtr ScalarExpr::MakeOr(ScalarExprPtr lhs, ScalarExprPtr rhs) {
    return MakeBoolOp(BoolOp::kOr, std::move(lhs), std::move(rhs));
}

ScalarExprPtr ScalarExpr::MakeArith(ArithOp op, ScalarExprPtr lhs, ScalarExprPtr rhs) {
    auto expr = std::make_shared<const ScalarExpr>(
        BinaryArithExpr{op, std::move(lhs), std::move(rhs)});
    return expr->Normalize();
}

ScalarExprPtr ScalarExpr::MakeIsNull(ScalarExprPtr child, bool is_not_null) {
    auto norm_child = child ? child->Normalize() : nullptr;
    return std::make_shared<const ScalarExpr>(IsNullExpr{std::move(norm_child), is_not_null});
}

ScalarExprPtr ScalarExpr::Normalize() const {
    return std::visit(
        [&](const auto& n) -> ScalarExprPtr {
            using T = std::decay_t<decltype(n)>;
            if constexpr (std::is_same_v<T, ColumnRefExpr> || std::is_same_v<T, LiteralExpr>) {
                return std::make_shared<const ScalarExpr>(n);
            } else if constexpr (std::is_same_v<T, ComparisonExpr>) {
                auto l = n.left->Normalize();
                auto r = n.right->Normalize();
                CompOp op = n.op;
                // Normalize commutative (=, !=) or directional (<, <=, >, >=) if rhs < lhs
                // For = and !=, always put canonically smaller operand on left.
                if ((op == CompOp::kEq || op == CompOp::kNe) && IsCanonicallyLess(*r, *l)) {
                    std::swap(l, r);
                } else if ((op == CompOp::kGt || op == CompOp::kGe) && IsCanonicallyLess(*r, *l)) {
                    std::swap(l, r);
                    op = FlipCompOp(op);
                }
                return std::make_shared<const ScalarExpr>(
                    ComparisonExpr{op, std::move(l), std::move(r)});
            } else if constexpr (std::is_same_v<T, LogicalBoolExpr>) {
                // Flatten nested associative AND/OR terms, normalize, sort canonically, and deduplicate
                std::vector<ScalarExprPtr> terms;
                auto collect_terms = [&](auto& self, const ScalarExprPtr& e) -> void {
                    if (!e) return;
                    if (const auto* b = std::get_if<LogicalBoolExpr>(&e->node);
                        b && b->op == n.op) {
                        self(self, b->left);
                        self(self, b->right);
                    } else {
                        terms.push_back(e->Normalize());
                    }
                };
                collect_terms(collect_terms, n.left);
                collect_terms(collect_terms, n.right);

                std::sort(terms.begin(), terms.end(),
                          [](const ScalarExprPtr& a, const ScalarExprPtr& b) {
                              return IsCanonicallyLess(*a, *b);
                          });
                terms.erase(std::unique(terms.begin(), terms.end(),
                                        [](const ScalarExprPtr& a, const ScalarExprPtr& b) {
                                            return ScalarExprEqual(a, b);
                                        }),
                            terms.end());

                if (terms.size() == 1) {
                    return terms[0];
                }
                ScalarExprPtr acc = terms.back();
                for (size_t i = terms.size() - 1; i > 0; --i) {
                    acc = std::make_shared<const ScalarExpr>(
                        LogicalBoolExpr{n.op, terms[i - 1], std::move(acc)});
                }
                return acc;
            } else if constexpr (std::is_same_v<T, BinaryArithExpr>) {
                auto l = n.left->Normalize();
                auto r = n.right->Normalize();
                if ((n.op == ArithOp::kAdd || n.op == ArithOp::kMul) && IsCanonicallyLess(*r, *l)) {
                    std::swap(l, r);
                }
                return std::make_shared<const ScalarExpr>(
                    BinaryArithExpr{n.op, std::move(l), std::move(r)});
            } else if constexpr (std::is_same_v<T, IsNullExpr>) {
                return std::make_shared<const ScalarExpr>(
                    IsNullExpr{n.child->Normalize(), n.is_not_null});
            }
        },
        node);
}

bool ScalarExpr::Equals(const ScalarExpr& other) const {
    if (node.index() != other.node.index()) {
        return false;
    }
    return std::visit(
        [&](const auto& a) -> bool {
            using T = std::decay_t<decltype(a)>;
            const auto& b = std::get<T>(other.node);
            if constexpr (std::is_same_v<T, ColumnRefExpr>) {
                return a.column_id == b.column_id;
            } else if constexpr (std::is_same_v<T, LiteralExpr>) {
                return a.value == b.value;
            } else if constexpr (std::is_same_v<T, ComparisonExpr>) {
                if (a.op == b.op && ScalarExprEqual(a.left, b.left) &&
                    ScalarExprEqual(a.right, b.right)) {
                    return true;
                }
                if ((a.op == CompOp::kEq || a.op == CompOp::kNe) && a.op == b.op) {
                    return ScalarExprEqual(a.left, b.right) && ScalarExprEqual(a.right, b.left);
                }
                return false;
            } else if constexpr (std::is_same_v<T, LogicalBoolExpr>) {
                if (a.op != b.op) return false;
                return (ScalarExprEqual(a.left, b.left) && ScalarExprEqual(a.right, b.right)) ||
                       (ScalarExprEqual(a.left, b.right) && ScalarExprEqual(a.right, b.left));
            } else if constexpr (std::is_same_v<T, BinaryArithExpr>) {
                if (a.op != b.op) return false;
                if (ScalarExprEqual(a.left, b.left) && ScalarExprEqual(a.right, b.right)) {
                    return true;
                }
                if (a.op == ArithOp::kAdd || a.op == ArithOp::kMul) {
                    return ScalarExprEqual(a.left, b.right) && ScalarExprEqual(a.right, b.left);
                }
                return false;
            } else if constexpr (std::is_same_v<T, IsNullExpr>) {
                return a.is_not_null == b.is_not_null && ScalarExprEqual(a.child, b.child);
            }
        },
        node);
}

size_t ScalarExpr::Hash() const noexcept {
    size_t seed = node.index() + 0x100;
    std::visit(
        [&](const auto& n) {
            using T = std::decay_t<decltype(n)>;
            if constexpr (std::is_same_v<T, ColumnRefExpr>) {
                HashCombine(seed, n.column_id);
            } else if constexpr (std::is_same_v<T, LiteralExpr>) {
                HashCombineRaw(seed, HashLiteral(n.value));
            } else if constexpr (std::is_same_v<T, ComparisonExpr>) {
                HashCombine(seed, static_cast<uint8_t>(n.op));
                size_t hl = ScalarExprHash(n.left);
                size_t hr = ScalarExprHash(n.right);
                if ((n.op == CompOp::kEq || n.op == CompOp::kNe) && hr < hl) {
                    std::swap(hl, hr);
                }
                HashCombineRaw(seed, hl);
                HashCombineRaw(seed, hr);
            } else if constexpr (std::is_same_v<T, LogicalBoolExpr>) {
                HashCombine(seed, static_cast<uint8_t>(n.op));
                size_t hl = ScalarExprHash(n.left);
                size_t hr = ScalarExprHash(n.right);
                if (hr < hl) std::swap(hl, hr);
                HashCombineRaw(seed, hl);
                HashCombineRaw(seed, hr);
            } else if constexpr (std::is_same_v<T, BinaryArithExpr>) {
                HashCombine(seed, static_cast<uint8_t>(n.op));
                size_t hl = ScalarExprHash(n.left);
                size_t hr = ScalarExprHash(n.right);
                if ((n.op == ArithOp::kAdd || n.op == ArithOp::kMul) && hr < hl) {
                    std::swap(hl, hr);
                }
                HashCombineRaw(seed, hl);
                HashCombineRaw(seed, hr);
            } else if constexpr (std::is_same_v<T, IsNullExpr>) {
                HashCombine(seed, n.is_not_null);
                HashCombineRaw(seed, ScalarExprHash(n.child));
            }
        },
        node);
    return seed;
}

void ScalarExpr::CollectColumns(std::set<ColumnId>& out) const {
    std::visit(
        [&](const auto& n) {
            using T = std::decay_t<decltype(n)>;
            if constexpr (std::is_same_v<T, ColumnRefExpr>) {
                out.insert(n.column_id);
            } else if constexpr (std::is_same_v<T, ComparisonExpr> ||
                                 std::is_same_v<T, LogicalBoolExpr> ||
                                 std::is_same_v<T, BinaryArithExpr>) {
                if (n.left) n.left->CollectColumns(out);
                if (n.right) n.right->CollectColumns(out);
            } else if constexpr (std::is_same_v<T, IsNullExpr>) {
                if (n.child) n.child->CollectColumns(out);
            }
        },
        node);
}

std::string ScalarExpr::ToString(const Catalog* catalog) const {
    return std::visit(
        [&](const auto& n) -> std::string {
            using T = std::decay_t<decltype(n)>;
            if constexpr (std::is_same_v<T, ColumnRefExpr>) {
                if (catalog) {
                    try {
                        return catalog->GetQualifiedColumnName(n.column_id);
                    } catch (...) {
                    }
                }
                return "col#" + std::to_string(n.column_id.value);
            } else if constexpr (std::is_same_v<T, LiteralExpr>) {
                return std::visit(
                    [](const auto& v) -> std::string {
                        using V = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<V, std::string>) {
                            return "'" + v + "'";
                        } else if constexpr (std::is_same_v<V, bool>) {
                            return v ? "true" : "false";
                        } else {
                            std::ostringstream oss;
                            oss << v;
                            return oss.str();
                        }
                    },
                    n.value);
            } else if constexpr (std::is_same_v<T, ComparisonExpr>) {
                return "(" + n.left->ToString(catalog) + " " + CompOpToString(n.op) + " " +
                       n.right->ToString(catalog) + ")";
            } else if constexpr (std::is_same_v<T, LogicalBoolExpr>) {
                return "(" + n.left->ToString(catalog) + " " + BoolOpToString(n.op) + " " +
                       n.right->ToString(catalog) + ")";
            } else if constexpr (std::is_same_v<T, BinaryArithExpr>) {
                return "(" + n.left->ToString(catalog) + " " + ArithOpToString(n.op) + " " +
                       n.right->ToString(catalog) + ")";
            } else if constexpr (std::is_same_v<T, IsNullExpr>) {
                return "(" + n.child->ToString(catalog) +
                       (n.is_not_null ? " IS NOT NULL)" : " IS NULL)");
            }
        },
        node);
}

bool ScalarExprEqual(const ScalarExprPtr& a, const ScalarExprPtr& b) {
    if (a == b) return true;
    if (!a || !b) return false;
    return a->Equals(*b);
}

size_t ScalarExprHash(const ScalarExprPtr& expr) noexcept {
    if (!expr) return 0;
    return expr->Hash();
}

}  // namespace opt
