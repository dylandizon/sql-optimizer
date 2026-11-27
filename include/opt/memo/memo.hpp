#pragma once

#include <memory_resource>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "opt/common/types.hpp"
#include "opt/ir/plan_node.hpp"
#include "opt/memo/group.hpp"
#include "opt/memo/group_expr.hpp"

namespace opt {

struct InsertResult {
    ExprId expr_id;
    GroupId group_id;
    bool inserted_new{false};
};

class Memo {
public:
    explicit Memo(std::pmr::memory_resource* mr = std::pmr::get_default_resource())
        : mr_(mr),
          groups_(mr),
          expressions_(mr),
          uf_parent_(mr),
          expr_table_(mr) {}

    Memo(const Memo&) = delete;
    Memo& operator=(const Memo&) = delete;
    Memo(Memo&&) = default;
    Memo& operator=(Memo&&) = delete;

    // Creates a new empty Group and returns its GroupId.
    GroupId CreateGroup();

    // Resolves a GroupId to its canonical representative via Union-Find path compression.
    GroupId ResolveGroupId(GroupId id) const;

    // Inserts an operator with child GroupIds into the Memo.
    // - Resolves all child GroupIds to their canonical Union-Find root.
    // - If an identical canonical GroupExpression already exists:
    //     * If target_group is specified and differs from the existing expression's group,
    //       triggers MergeGroups(target_group, existing_group).
    //     * Returns {existing_expr_id, canonical_group_id, false}.
    // - Otherwise allocates a new GroupExpression (and a new Group if target_group is nullopt).
    InsertResult InsertExpression(Operator op, std::vector<GroupId> child_groups,
                                  std::optional<GroupId> target_group = std::nullopt);

    // Recursively ingests a LogicalPlanNode AST bottom-up into the Memo and returns the root GroupId.
    GroupId IngestPlan(const LogicalPlanNodePtr& root_plan);

    // Merges two equivalent groups into a single canonical group ( choosing min GroupId as root ),
    // re-canonicalizing and deduplicating any parent expressions whose child GroupIds changed.
    // Returns the canonical surviving GroupId.
    GroupId MergeGroups(GroupId g1, GroupId g2);

    const Group& GetGroup(GroupId id) const;
    Group& GetGroupMutable(GroupId id);

    const GroupExpression& GetExpression(ExprId id) const;
    GroupExpression& GetExpressionMutable(ExprId id);

    // Returns all active canonical groups in ascending GroupId order.
    std::vector<GroupId> GetCanonicalGroupIds() const;

    size_t TotalGroupsCreated() const noexcept { return groups_.size(); }
    size_t TotalExpressionsCreated() const noexcept { return expressions_.size(); }
    size_t ActiveCanonicalGroupCount() const noexcept;
    size_t ActiveExpressionCount() const noexcept;

private:
    void RemoveExprFromGroupList(std::pmr::vector<ExprId>& list, ExprId target);

    std::pmr::memory_resource* mr_;
    std::pmr::vector<Group> groups_;
    std::pmr::vector<GroupExpression> expressions_;

    // Union-Find parent table indexed by GroupId::value. Mutable for path compression in const queries.
    mutable std::pmr::vector<GroupId> uf_parent_;

    // Hash-consing table mapping canonical GroupExprKey -> ExprId
    std::pmr::unordered_map<GroupExprKey, ExprId, GroupExprKeyHash> expr_table_;
};

}  // namespace opt
