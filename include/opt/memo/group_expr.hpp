#pragma once

#include <cstdint>
#include <vector>

#include "opt/common/hash.hpp"
#include "opt/common/types.hpp"
#include "opt/ir/operators.hpp"

namespace opt {

// Canonical key used for hash-consing GroupExpressions in the Memo.
// Consists of the operator and the canonical (resolved) child GroupIds.
struct GroupExprKey {
    Operator op;
    std::vector<GroupId> child_groups;

    bool operator==(const GroupExprKey& other) const {
        return op == other.op && child_groups == other.child_groups;
    }
};

struct GroupExprKeyHash {
    size_t operator()(const GroupExprKey& key) const noexcept {
        size_t seed = HashOperator(key.op);
        HashCombine(seed, key.child_groups.size());
        for (const auto& cid : key.child_groups) {
            HashCombine(seed, cid);
        }
        return seed;
    }
};

struct GroupExpression {
    ExprId id;
    GroupId group_id;
    Operator op;
    std::vector<GroupId> child_groups;
    RuleMask fired_rules_mask{0};
    bool is_deleted{false};  // Marked true if superseded during a cascading Group merge

    bool IsLogical() const noexcept { return IsLogicalOp(op); }
    bool IsPhysical() const noexcept { return IsPhysicalOp(op); }

    bool HasRuleFired(uint32_t rule_id) const noexcept {
        return (fired_rules_mask & (1ULL << rule_id)) != 0;
    }

    void MarkRuleFired(uint32_t rule_id) noexcept { fired_rules_mask |= (1ULL << rule_id); }

    GroupExprKey MakeKey() const { return GroupExprKey{op, child_groups}; }
};

}  // namespace opt
