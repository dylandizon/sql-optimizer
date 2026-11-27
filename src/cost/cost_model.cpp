#include "opt/cost/cost_model.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "opt/cost/cardinality.hpp"

namespace opt {

namespace {

constexpr double kSeqIoCostPerRow = 1.0;
constexpr double kRandomIoCostPerRow = 1.05;
constexpr double kIndexLookupOverhead = 5.0;
constexpr double kCpuTupleCost = 0.01;
constexpr double kCpuFilterCost = 0.02;
constexpr double kCpuProjectCost = 0.005;
constexpr double kHashBuildCostPerRow = 0.15;
constexpr double kHashProbeCostPerRow = 0.05;
constexpr double kNljCostPerPair = 0.02;
constexpr double kMergeCostPerRow = 0.04;
constexpr double kSortCostPerCmp = 0.05;

}  // namespace

Cost CostModel::EstimateLocalCost(const PhysicalOp& op, Cardinality output_rows,
                                  const std::vector<Cardinality>& child_rows,
                                  const Catalog& catalog) {
    return std::visit(
        [&](const auto& node) -> Cost {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, SeqScan>) {
                double rows =
                    std::max(1.0, static_cast<double>(catalog.GetTable(node.table_id).row_count));
                return rows * (kSeqIoCostPerRow + kCpuTupleCost);
            } else if constexpr (std::is_same_v<T, IndexScan>) {
                double table_rows =
                    std::max(1.0, static_cast<double>(catalog.GetTable(node.table_id).row_count));
                double sel =
                    CardinalityEstimator::EstimateSelectivity(node.pushed_predicate, catalog);
                double fetched = std::max(1.0, table_rows * sel);
                return kIndexLookupOverhead + fetched * (kRandomIoCostPerRow + kCpuTupleCost);
            } else if constexpr (std::is_same_v<T, Filter>) {
                double in_rows = child_rows.empty() ? output_rows : child_rows[0];
                return in_rows * kCpuFilterCost;
            } else if constexpr (std::is_same_v<T, Project>) {
                double in_rows = child_rows.empty() ? output_rows : child_rows[0];
                return in_rows * kCpuProjectCost;
            } else if constexpr (std::is_same_v<T, HashJoin>) {
                double left_r = child_rows.size() > 0 ? child_rows[0] : 1.0;
                double right_r = child_rows.size() > 1 ? child_rows[1] : 1.0;
                // Build hash table on right input, probe with left input
                return right_r * kHashBuildCostPerRow + left_r * kHashProbeCostPerRow +
                       output_rows * kCpuTupleCost;
            } else if constexpr (std::is_same_v<T, SortMergeJoin>) {
                double left_r = child_rows.size() > 0 ? child_rows[0] : 1.0;
                double right_r = child_rows.size() > 1 ? child_rows[1] : 1.0;
                return (left_r + right_r) * kMergeCostPerRow + output_rows * kCpuTupleCost;
            } else if constexpr (std::is_same_v<T, NestedLoopJoin>) {
                double left_r = child_rows.size() > 0 ? child_rows[0] : 1.0;
                double right_r = child_rows.size() > 1 ? child_rows[1] : 1.0;
                return left_r * right_r * kNljCostPerPair + output_rows * kCpuTupleCost;
            } else if constexpr (std::is_same_v<T, HashAggregate>) {
                double in_rows = child_rows.empty() ? output_rows : child_rows[0];
                return in_rows * kHashBuildCostPerRow + output_rows * kCpuTupleCost;
            } else if constexpr (std::is_same_v<T, StreamAggregate>) {
                double in_rows = child_rows.empty() ? output_rows : child_rows[0];
                return in_rows * kCpuTupleCost;
            } else if constexpr (std::is_same_v<T, Sort>) {
                double in_rows = child_rows.empty() ? output_rows : child_rows[0];
                double n = std::max(2.0, in_rows);
                return in_rows * std::log2(n) * kSortCostPerCmp;
            }
        },
        op);
}

}  // namespace opt
