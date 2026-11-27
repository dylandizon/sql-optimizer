#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include "opt/catalog/catalog.hpp"
#include "opt/common/hash.hpp"
#include "opt/common/types.hpp"
#include "opt/ir/scalar_expr.hpp"

namespace opt {

enum class JoinType : uint8_t {
    kInner = 0,
    kLeft = 1,
};

enum class AggFuncType : uint8_t {
    kCount = 0,
    kSum = 1,
    kMin = 2,
    kMax = 3,
    kAvg = 4,
};

struct AggExpr {
    AggFuncType func{AggFuncType::kCount};
    ColumnId input_col;
    ColumnId output_col;

    bool operator==(const AggExpr& other) const noexcept = default;
};

// ============================================================================
// Logical Operators (FR-1.2)
// ============================================================================

struct LogicalScan {
    TableId table_id;

    bool operator==(const LogicalScan&) const noexcept = default;
};

struct LogicalFilter {
    ScalarExprPtr predicate;

    bool operator==(const LogicalFilter& other) const {
        return ScalarExprEqual(predicate, other.predicate);
    }
};

struct LogicalProject {
    std::vector<ColumnId> projections;

    bool operator==(const LogicalProject&) const noexcept = default;
};

struct LogicalJoin {
    JoinType join_type{JoinType::kInner};
    ScalarExprPtr condition;

    bool operator==(const LogicalJoin& other) const {
        return join_type == other.join_type && ScalarExprEqual(condition, other.condition);
    }
};

struct LogicalAggregate {
    std::vector<ColumnId> group_by_cols;
    std::vector<AggExpr> agg_exprs;

    bool operator==(const LogicalAggregate&) const noexcept = default;
};

using LogicalOp =
    std::variant<LogicalScan, LogicalFilter, LogicalProject, LogicalJoin, LogicalAggregate>;

// ============================================================================
// Physical Operators (FR-1.3)
// ============================================================================

struct SeqScan {
    TableId table_id;

    bool operator==(const SeqScan&) const noexcept = default;
};

struct IndexScan {
    TableId table_id;
    IndexId index_id;
    ScalarExprPtr pushed_predicate;  // Optional sargable predicate pushed into B-Tree scan

    bool operator==(const IndexScan& other) const {
        return table_id == other.table_id && index_id == other.index_id &&
               ScalarExprEqual(pushed_predicate, other.pushed_predicate);
    }
};

struct Filter {
    ScalarExprPtr predicate;

    bool operator==(const Filter& other) const {
        return ScalarExprEqual(predicate, other.predicate);
    }
};

struct Project {
    std::vector<ColumnId> projections;

    bool operator==(const Project&) const noexcept = default;
};

struct HashJoin {
    JoinType join_type{JoinType::kInner};
    ScalarExprPtr condition;

    bool operator==(const HashJoin& other) const {
        return join_type == other.join_type && ScalarExprEqual(condition, other.condition);
    }
};

struct SortMergeJoin {
    JoinType join_type{JoinType::kInner};
    ScalarExprPtr condition;
    std::vector<ColumnId> left_keys;
    std::vector<ColumnId> right_keys;

    bool operator==(const SortMergeJoin& other) const {
        return join_type == other.join_type && left_keys == other.left_keys &&
               right_keys == other.right_keys && ScalarExprEqual(condition, other.condition);
    }
};

struct NestedLoopJoin {
    JoinType join_type{JoinType::kInner};
    ScalarExprPtr condition;

    bool operator==(const NestedLoopJoin& other) const {
        return join_type == other.join_type && ScalarExprEqual(condition, other.condition);
    }
};

struct HashAggregate {
    std::vector<ColumnId> group_by_cols;
    std::vector<AggExpr> agg_exprs;

    bool operator==(const HashAggregate&) const noexcept = default;
};

struct StreamAggregate {
    std::vector<ColumnId> group_by_cols;
    std::vector<AggExpr> agg_exprs;

    bool operator==(const StreamAggregate&) const noexcept = default;
};

struct Sort {
    std::vector<SortKey> sort_keys;

    bool operator==(const Sort&) const noexcept = default;
};

using PhysicalOp = std::variant<SeqScan, IndexScan, Filter, Project, HashJoin, SortMergeJoin,
                                NestedLoopJoin, HashAggregate, StreamAggregate, Sort>;

// Unified Operator Variant for GroupExpression
using Operator = std::variant<LogicalScan, LogicalFilter, LogicalProject, LogicalJoin,
                              LogicalAggregate, SeqScan, IndexScan, Filter, Project, HashJoin,
                              SortMergeJoin, NestedLoopJoin, HashAggregate, StreamAggregate, Sort>;

inline bool IsLogicalOp(const Operator& op) noexcept {
    return op.index() <= 4;
}

inline bool IsPhysicalOp(const Operator& op) noexcept {
    return op.index() > 4;
}

size_t HashOperator(const Operator& op) noexcept;
std::string OperatorToString(const Operator& op, const Catalog* catalog = nullptr);
std::string OperatorName(const Operator& op);

}  // namespace opt
