#include "opt/properties/logical_props.hpp"

#include <algorithm>
#include <stdexcept>
#include <variant>

#include "opt/cost/cardinality.hpp"

namespace opt {

const LogicalProperties& EnsureLogicalProperties(Memo& memo, GroupId group_id,
                                                 const Catalog& catalog) {
    GroupId canonical = memo.ResolveGroupId(group_id);
    Group& group = memo.GetGroupMutable(canonical);
    if (group.logical_props.has_value()) {
        return *group.logical_props;
    }

    if (group.logical_exprs.empty()) {
        throw std::runtime_error("Cannot derive LogicalProperties for group with no logical exprs");
    }

    const GroupExpression& expr = memo.GetExpression(group.logical_exprs.front());
    LogicalProperties props{};

    std::visit(
        [&](const auto& op) {
            using T = std::decay_t<decltype(op)>;
            if constexpr (std::is_same_v<T, LogicalScan>) {
                const TableDef& tbl = catalog.GetTable(op.table_id);
                for (ColumnId cid : tbl.column_ids) {
                    props.output_columns.insert(cid);
                }
                props.estimated_rows = std::max(1.0, static_cast<Cardinality>(tbl.row_count));
            } else if constexpr (std::is_same_v<T, LogicalFilter>) {
                const auto& child_props =
                    EnsureLogicalProperties(memo, expr.child_groups[0], catalog);
                props.output_columns = child_props.output_columns;
                props.estimated_rows = CardinalityEstimator::EstimateFilter(
                    child_props.estimated_rows, op.predicate, catalog);
            } else if constexpr (std::is_same_v<T, LogicalProject>) {
                const auto& child_props =
                    EnsureLogicalProperties(memo, expr.child_groups[0], catalog);
                for (ColumnId cid : op.projections) {
                    props.output_columns.insert(cid);
                }
                props.estimated_rows = child_props.estimated_rows;
            } else if constexpr (std::is_same_v<T, LogicalJoin>) {
                const auto& left_props =
                    EnsureLogicalProperties(memo, expr.child_groups[0], catalog);
                const auto& right_props =
                    EnsureLogicalProperties(memo, expr.child_groups[1], catalog);
                props.output_columns = left_props.output_columns;
                props.output_columns.insert(right_props.output_columns.begin(),
                                            right_props.output_columns.end());
                props.estimated_rows = CardinalityEstimator::EstimateJoin(
                    left_props.estimated_rows, right_props.estimated_rows, op.condition,
                    op.join_type, catalog);
            } else if constexpr (std::is_same_v<T, LogicalAggregate>) {
                const auto& child_props =
                    EnsureLogicalProperties(memo, expr.child_groups[0], catalog);
                for (ColumnId cid : op.group_by_cols) {
                    props.output_columns.insert(cid);
                }
                for (const auto& agg : op.agg_exprs) {
                    props.output_columns.insert(agg.output_col);
                }
                props.estimated_rows = CardinalityEstimator::EstimateAggregate(
                    child_props.estimated_rows, op.group_by_cols, catalog);
            } else {
                throw std::runtime_error(
                    "Unexpected physical operator in EnsureLogicalProperties");
            }
        },
        expr.op);

    // Re-fetch mutable group in case recursive EnsureLogicalProperties triggered vector resize
    Group& updated_group = memo.GetGroupMutable(canonical);
    updated_group.logical_props = std::move(props);
    return *updated_group.logical_props;
}

}  // namespace opt
