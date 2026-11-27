#pragma once

#include <vector>

#include "opt/catalog/catalog.hpp"
#include "opt/common/types.hpp"
#include "opt/ir/operators.hpp"

namespace opt {

class CostModel {
public:
    // Computes the local operator cost (excluding child subtree costs) for a PhysicalOp,
    // given the output cardinality of this group and the estimated cardinalities of its children.
    static Cost EstimateLocalCost(const PhysicalOp& op, Cardinality output_rows,
                                  const std::vector<Cardinality>& child_rows,
                                  const Catalog& catalog);
};

}  // namespace opt
