#pragma once

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "opt/common/types.hpp"

namespace opt {

class Catalog;

using LiteralValue = std::variant<int64_t, double, std::string, bool>;

enum class CompOp : uint8_t {
    kEq = 0,
    kNe = 1,
    kLt = 2,
    kLe = 3,
    kGt = 4,
    kGe = 5,
};

enum class BoolOp : uint8_t {
    kAnd = 0,
    kOr = 1,
};

enum class ArithOp : uint8_t {
    kAdd = 0,
    kSub = 1,
    kMul = 2,
    kDiv = 3,
};

struct ScalarExpr;
using ScalarExprPtr = std::shared_ptr<const ScalarExpr>;

struct ColumnRefExpr {
    ColumnId column_id;
};

struct LiteralExpr {
    LiteralValue value;
};

struct ComparisonExpr {
    CompOp op;
    ScalarExprPtr left;
    ScalarExprPtr right;
};

struct LogicalBoolExpr {
    BoolOp op;
    ScalarExprPtr left;
    ScalarExprPtr right;
};

struct BinaryArithExpr {
    ArithOp op;
    ScalarExprPtr left;
    ScalarExprPtr right;
};

struct IsNullExpr {
    ScalarExprPtr child;
    bool is_not_null{false};
};

using ScalarExprVariant = std::variant<ColumnRefExpr, LiteralExpr, ComparisonExpr, LogicalBoolExpr,
                                       BinaryArithExpr, IsNullExpr>;

struct ScalarExpr {
    ScalarExprVariant node;

    explicit ScalarExpr(ScalarExprVariant n) : node(std::move(n)) {}

    // Deep value equality (after normalization)
    bool Equals(const ScalarExpr& other) const;

    // Canonical hash (normalizes commutative comparisons like a = b vs b = a)
    size_t Hash() const noexcept;

    // Returns a canonicalized copy (e.g., ordering commutative operands by hash/column ID)
    ScalarExprPtr Normalize() const;

    // Collects all referenced ColumnIds in deterministic sorted order
    void CollectColumns(std::set<ColumnId>& out) const;

    std::string ToString(const Catalog* catalog = nullptr) const;

    // Builder helpers
    static ScalarExprPtr MakeCol(ColumnId col_id);
    static ScalarExprPtr MakeInt(int64_t val);
    static ScalarExprPtr MakeFloat(double val);
    static ScalarExprPtr MakeString(std::string val);
    static ScalarExprPtr MakeBool(bool val);
    static ScalarExprPtr MakeComp(CompOp op, ScalarExprPtr lhs, ScalarExprPtr rhs);
    static ScalarExprPtr MakeEq(ScalarExprPtr lhs, ScalarExprPtr rhs);
    static ScalarExprPtr MakeBoolOp(BoolOp op, ScalarExprPtr lhs, ScalarExprPtr rhs);
    static ScalarExprPtr MakeAnd(ScalarExprPtr lhs, ScalarExprPtr rhs);
    static ScalarExprPtr MakeOr(ScalarExprPtr lhs, ScalarExprPtr rhs);
    static ScalarExprPtr MakeArith(ArithOp op, ScalarExprPtr lhs, ScalarExprPtr rhs);
    static ScalarExprPtr MakeIsNull(ScalarExprPtr child, bool is_not_null = false);
};

bool ScalarExprEqual(const ScalarExprPtr& a, const ScalarExprPtr& b);
size_t ScalarExprHash(const ScalarExprPtr& expr) noexcept;

}  // namespace opt
