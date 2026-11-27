#pragma once

#include <vector>

#include "opt/catalog/catalog.hpp"
#include "opt/common/types.hpp"
#include "opt/ir/operators.hpp"
#include "opt/ir/scalar_expr.hpp"

namespace opt {

class CardinalityEstimator {
public:
    // Estimates predicate selectivity in [0.0, 1.0].
    static double EstimateSelectivity(const ScalarExprPtr& predicate, const Catalog& catalog);

    // Estimates output row count of a Filter operator (clamped to >= 1.0).
    static Cardinality EstimateFilter(Cardinality input_rows, const ScalarExprPtr& predicate,
                                      const Catalog& catalog);

    // Estimates output row count of a Join operator (clamped to >= 1.0).
    static Cardinality EstimateJoin(Cardinality left_rows, Cardinality right_rows,
                                    const ScalarExprPtr& condition, JoinType join_type,
                                    const Catalog& catalog);

    // Estimates output row count of an Aggregate operator (clamped to >= 1.0).
    static Cardinality EstimateAggregate(Cardinality input_rows,
                                         const std::vector<ColumnId>& group_by_cols,
                                         const Catalog& catalog);
};

}  // namespace opt
