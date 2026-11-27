#include "opt/ir/plan_builder.hpp"

#include <sstream>
#include <stdexcept>

#include "opt/ir/operators.hpp"

namespace opt {

namespace {

void HashColumnVec(size_t& seed, const std::vector<ColumnId>& cols) noexcept {
    HashCombine(seed, cols.size());
    for (const auto& c : cols) {
        HashCombine(seed, c);
    }
}

void HashAggVec(size_t& seed, const std::vector<AggExpr>& aggs) noexcept {
    HashCombine(seed, aggs.size());
    for (const auto& a : aggs) {
        HashCombine(seed, static_cast<uint8_t>(a.func));
        HashCombine(seed, a.input_col);
        HashCombine(seed, a.output_col);
    }
}

std::string FormatColName(ColumnId id, const Catalog* catalog) {
    if (catalog) {
        try {
            return catalog->GetQualifiedColumnName(id);
        } catch (...) {
        }
    }
    return "col#" + std::to_string(id.value);
}

std::string FormatTableName(TableId id, const Catalog* catalog) {
    if (catalog) {
        try {
            return catalog->GetTable(id).name;
        } catch (...) {
        }
    }
    return "tbl#" + std::to_string(id.value);
}

std::string FormatIndexName(IndexId id, const Catalog* catalog) {
    if (catalog) {
        try {
            return catalog->GetIndex(id).name;
        } catch (...) {
        }
    }
    return "idx#" + std::to_string(id.value);
}

}  // namespace

size_t HashOperator(const Operator& op) noexcept {
    size_t seed = op.index() + 0x999;
    std::visit(
        [&](const auto& node) {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, LogicalScan> || std::is_same_v<T, SeqScan>) {
                HashCombine(seed, node.table_id);
            } else if constexpr (std::is_same_v<T, IndexScan>) {
                HashCombine(seed, node.table_id);
                HashCombine(seed, node.index_id);
                HashCombineRaw(seed, ScalarExprHash(node.pushed_predicate));
            } else if constexpr (std::is_same_v<T, LogicalFilter> || std::is_same_v<T, Filter>) {
                HashCombineRaw(seed, ScalarExprHash(node.predicate));
            } else if constexpr (std::is_same_v<T, LogicalProject> || std::is_same_v<T, Project>) {
                HashColumnVec(seed, node.projections);
            } else if constexpr (std::is_same_v<T, LogicalJoin> || std::is_same_v<T, HashJoin> ||
                                 std::is_same_v<T, NestedLoopJoin>) {
                HashCombine(seed, static_cast<uint8_t>(node.join_type));
                HashCombineRaw(seed, ScalarExprHash(node.condition));
            } else if constexpr (std::is_same_v<T, SortMergeJoin>) {
                HashCombine(seed, static_cast<uint8_t>(node.join_type));
                HashCombineRaw(seed, ScalarExprHash(node.condition));
                HashColumnVec(seed, node.left_keys);
                HashColumnVec(seed, node.right_keys);
            } else if constexpr (std::is_same_v<T, LogicalAggregate> ||
                                 std::is_same_v<T, HashAggregate> ||
                                 std::is_same_v<T, StreamAggregate>) {
                HashColumnVec(seed, node.group_by_cols);
                HashAggVec(seed, node.agg_exprs);
            } else if constexpr (std::is_same_v<T, Sort>) {
                HashCombine(seed, node.sort_keys.size());
                for (const auto& sk : node.sort_keys) {
                    HashCombine(seed, sk.column_id);
                    HashCombine(seed, sk.ascending);
                }
            }
        },
        op);
    return seed;
}

std::string OperatorName(const Operator& op) {
    return std::visit(
        [](const auto& node) -> std::string {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, LogicalScan>) return "LogicalScan";
            if constexpr (std::is_same_v<T, LogicalFilter>) return "LogicalFilter";
            if constexpr (std::is_same_v<T, LogicalProject>) return "LogicalProject";
            if constexpr (std::is_same_v<T, LogicalJoin>) return "LogicalJoin";
            if constexpr (std::is_same_v<T, LogicalAggregate>) return "LogicalAggregate";
            if constexpr (std::is_same_v<T, SeqScan>) return "SeqScan";
            if constexpr (std::is_same_v<T, IndexScan>) return "IndexScan";
            if constexpr (std::is_same_v<T, Filter>) return "Filter";
            if constexpr (std::is_same_v<T, Project>) return "Project";
            if constexpr (std::is_same_v<T, HashJoin>) return "HashJoin";
            if constexpr (std::is_same_v<T, SortMergeJoin>) return "SortMergeJoin";
            if constexpr (std::is_same_v<T, NestedLoopJoin>) return "NestedLoopJoin";
            if constexpr (std::is_same_v<T, HashAggregate>) return "HashAggregate";
            if constexpr (std::is_same_v<T, StreamAggregate>) return "StreamAggregate";
            if constexpr (std::is_same_v<T, Sort>) return "Sort";
        },
        op);
}

std::string OperatorToString(const Operator& op, const Catalog* catalog) {
    std::ostringstream oss;
    oss << OperatorName(op);
    std::visit(
        [&](const auto& node) {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, LogicalScan> || std::is_same_v<T, SeqScan>) {
                oss << "[" << FormatTableName(node.table_id, catalog) << "]";
            } else if constexpr (std::is_same_v<T, IndexScan>) {
                oss << "[" << FormatTableName(node.table_id, catalog) << ", "
                    << FormatIndexName(node.index_id, catalog);
                if (node.pushed_predicate) {
                    oss << ", pred=" << node.pushed_predicate->ToString(catalog);
                }
                oss << "]";
            } else if constexpr (std::is_same_v<T, LogicalFilter> || std::is_same_v<T, Filter>) {
                oss << "[" << (node.predicate ? node.predicate->ToString(catalog) : "true") << "]";
            } else if constexpr (std::is_same_v<T, LogicalProject> || std::is_same_v<T, Project>) {
                oss << "[";
                for (size_t i = 0; i < node.projections.size(); ++i) {
                    if (i > 0) oss << ", ";
                    oss << FormatColName(node.projections[i], catalog);
                }
                oss << "]";
            } else if constexpr (std::is_same_v<T, LogicalJoin> || std::is_same_v<T, HashJoin> ||
                                 std::is_same_v<T, NestedLoopJoin> ||
                                 std::is_same_v<T, SortMergeJoin>) {
                oss << "[" << (node.join_type == JoinType::kInner ? "INNER" : "LEFT");
                if (node.condition) {
                    oss << ", " << node.condition->ToString(catalog);
                }
                oss << "]";
            } else if constexpr (std::is_same_v<T, LogicalAggregate> ||
                                 std::is_same_v<T, HashAggregate> ||
                                 std::is_same_v<T, StreamAggregate>) {
                oss << "[group_by=(";
                for (size_t i = 0; i < node.group_by_cols.size(); ++i) {
                    if (i > 0) oss << ", ";
                    oss << FormatColName(node.group_by_cols[i], catalog);
                }
                oss << ")]";
            } else if constexpr (std::is_same_v<T, Sort>) {
                oss << "[";
                for (size_t i = 0; i < node.sort_keys.size(); ++i) {
                    if (i > 0) oss << ", ";
                    oss << FormatColName(node.sort_keys[i].column_id, catalog)
                        << (node.sort_keys[i].ascending ? " ASC" : " DESC");
                }
                oss << "]";
            }
        },
        op);
    return oss.str();
}

LogicalPlanNodePtr PlanBuilder::Scan(const std::string& table_name) const {
    const TableDef* tbl = catalog_.FindTable(table_name);
    if (!tbl) {
        throw std::invalid_argument("Unknown table in PlanBuilder::Scan: " + table_name);
    }
    return Scan(tbl->id);
}

LogicalPlanNodePtr PlanBuilder::Scan(TableId table_id) const {
    return std::make_shared<LogicalPlanNode>(LogicalScan{table_id});
}

LogicalPlanNodePtr PlanBuilder::Filter(LogicalPlanNodePtr input, ScalarExprPtr predicate) const {
    auto norm = predicate ? predicate->Normalize() : nullptr;
    return std::make_shared<LogicalPlanNode>(LogicalFilter{std::move(norm)},
                                             std::vector<LogicalPlanNodePtr>{std::move(input)});
}

LogicalPlanNodePtr PlanBuilder::Project(LogicalPlanNodePtr input,
                                        std::vector<ColumnId> projections) const {
    return std::make_shared<LogicalPlanNode>(LogicalProject{std::move(projections)},
                                             std::vector<LogicalPlanNodePtr>{std::move(input)});
}

LogicalPlanNodePtr PlanBuilder::Join(LogicalPlanNodePtr left, LogicalPlanNodePtr right,
                                     ScalarExprPtr condition, JoinType join_type) const {
    auto norm = condition ? condition->Normalize() : nullptr;
    return std::make_shared<LogicalPlanNode>(
        LogicalJoin{join_type, std::move(norm)},
        std::vector<LogicalPlanNodePtr>{std::move(left), std::move(right)});
}

LogicalPlanNodePtr PlanBuilder::Aggregate(LogicalPlanNodePtr input,
                                          std::vector<ColumnId> group_by_cols,
                                          std::vector<AggExpr> agg_exprs) const {
    return std::make_shared<LogicalPlanNode>(
        LogicalAggregate{std::move(group_by_cols), std::move(agg_exprs)},
        std::vector<LogicalPlanNodePtr>{std::move(input)});
}

ColumnId PlanBuilder::ColId(const std::string& qualified_name) const {
    const ColumnDef* col = catalog_.FindColumnByQualifiedName(qualified_name);
    if (!col) {
        throw std::invalid_argument("Unknown column in PlanBuilder: " + qualified_name);
    }
    return col->id;
}

ScalarExprPtr PlanBuilder::Col(const std::string& qualified_name) const {
    return ScalarExpr::MakeCol(ColId(qualified_name));
}

}  // namespace opt
