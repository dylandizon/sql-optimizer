#pragma once

#include <memory>
#include <string>
#include <vector>

#include "opt/common/types.hpp"
#include "opt/ir/operators.hpp"

namespace opt {

struct LogicalPlanNode;
using LogicalPlanNodePtr = std::shared_ptr<LogicalPlanNode>;

struct LogicalPlanNode {
    LogicalOp op;
    std::vector<LogicalPlanNodePtr> children;

    LogicalPlanNode(LogicalOp o, std::vector<LogicalPlanNodePtr> c = {})
        : op(std::move(o)), children(std::move(c)) {}
};

struct PhysicalPlanNode;
using PhysicalPlanNodePtr = std::shared_ptr<PhysicalPlanNode>;

struct PhysicalPlanNode {
    PhysicalOp op;
    GroupId group_id;
    ExprId expr_id;
    Cost cost{0.0};
    Cardinality estimated_rows{0.0};
    std::vector<PhysicalPlanNodePtr> children;
};

}  // namespace opt
