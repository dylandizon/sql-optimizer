#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "opt/common/types.hpp"
#include "opt/ir/operators.hpp"
#include "opt/memo/memo.hpp"

namespace opt {

enum class PatternType : uint8_t {
    kAny = 0,
    kLogicalScan,
    kLogicalFilter,
    kLogicalProject,
    kLogicalJoin,
    kLogicalAggregate,
};

PatternType PatternTypeFromOperator(const Operator& op);

struct Pattern {
    PatternType type{PatternType::kAny};
    std::vector<Pattern> children;

    static Pattern Any() { return Pattern{PatternType::kAny, {}}; }

    static Pattern Node(PatternType t, std::vector<Pattern> kids = {}) {
        return Pattern{t, std::move(kids)};
    }
};

struct BoundNode {
    GroupId group_id;
    std::optional<ExprId> expr_id;  // nullopt when matched by PatternType::kAny
    std::vector<BoundNode> children;
};

class PatternBinder {
public:
    // Extracts all matching subtree bindings rooted at `root_expr_id` in deterministic
    // insertion order.
    static std::vector<BoundNode> Bind(const Memo& memo, ExprId root_expr_id,
                                       const Pattern& pattern);
};

}  // namespace opt
