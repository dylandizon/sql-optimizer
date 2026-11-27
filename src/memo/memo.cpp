#include "opt/memo/memo.hpp"

#include <algorithm>
#include <queue>
#include <stdexcept>

namespace opt {

namespace {

Operator NormalizeOperatorPredicates(Operator op) {
    std::visit(
        [](auto& node) {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, LogicalFilter> || std::is_same_v<T, Filter>) {
                if (node.predicate) {
                    node.predicate = node.predicate->Normalize();
                }
            } else if constexpr (std::is_same_v<T, LogicalJoin> || std::is_same_v<T, HashJoin> ||
                                 std::is_same_v<T, NestedLoopJoin> ||
                                 std::is_same_v<T, SortMergeJoin>) {
                if (node.condition) {
                    node.condition = node.condition->Normalize();
                }
            } else if constexpr (std::is_same_v<T, IndexScan>) {
                if (node.pushed_predicate) {
                    node.pushed_predicate = node.pushed_predicate->Normalize();
                }
            }
        },
        op);
    return op;
}

}  // namespace

GroupId Memo::CreateGroup() {
    GroupId id{static_cast<uint32_t>(groups_.size())};
    Group g{};
    g.id = id;
    groups_.push_back(std::move(g));
    uf_parent_.push_back(id);
    return id;
}

GroupId Memo::ResolveGroupId(GroupId id) const {
    if (!id.IsValid() || id.value >= uf_parent_.size()) {
        throw std::out_of_range("Invalid GroupId in ResolveGroupId");
    }
    GroupId root = id;
    while (uf_parent_[root.value] != root) {
        root = uf_parent_[root.value];
    }
    GroupId curr = id;
    while (curr != root) {
        GroupId nxt = uf_parent_[curr.value];
        uf_parent_[curr.value] = root;
        curr = nxt;
    }
    return root;
}

InsertResult Memo::InsertExpression(Operator op, std::vector<GroupId> child_groups,
                                    std::optional<GroupId> target_group) {
    op = NormalizeOperatorPredicates(std::move(op));
    for (auto& cid : child_groups) {
        cid = ResolveGroupId(cid);
    }

    std::optional<GroupId> resolved_target;
    if (target_group.has_value()) {
        resolved_target = ResolveGroupId(*target_group);
    }

    GroupExprKey key{op, child_groups};
    auto it = expr_table_.find(key);
    if (it != expr_table_.end()) {
        ExprId existing_expr_id = it->second;
        GroupId existing_group_id = ResolveGroupId(expressions_[existing_expr_id.value].group_id);
        expressions_[existing_expr_id.value].group_id = existing_group_id;

        if (resolved_target.has_value() && *resolved_target != existing_group_id) {
            GroupId merged_group = MergeGroups(*resolved_target, existing_group_id);
            // Re-lookup key after merge in case cascading merges affected anything
            auto post_it = expr_table_.find(key);
            ExprId final_expr_id =
                (post_it != expr_table_.end()) ? post_it->second : existing_expr_id;
            return InsertResult{
                .expr_id = final_expr_id,
                .group_id = merged_group,
                .inserted_new = false,
            };
        }

        return InsertResult{
            .expr_id = existing_expr_id,
            .group_id = existing_group_id,
            .inserted_new = false,
        };
    }

    GroupId dst_group = resolved_target.has_value() ? *resolved_target : CreateGroup();
    ExprId new_expr_id{static_cast<uint32_t>(expressions_.size())};

    GroupExpression expr{
        .id = new_expr_id,
        .group_id = dst_group,
        .op = std::move(op),
        .child_groups = std::move(child_groups),
        .fired_rules_mask = 0,
        .is_deleted = false,
    };

    expr_table_.emplace(expr.MakeKey(), new_expr_id);
    if (expr.IsLogical()) {
        groups_[dst_group.value].logical_exprs.push_back(new_expr_id);
    } else {
        groups_[dst_group.value].physical_exprs.push_back(new_expr_id);
    }
    expressions_.push_back(std::move(expr));

    return InsertResult{
        .expr_id = new_expr_id,
        .group_id = dst_group,
        .inserted_new = true,
    };
}

GroupId Memo::IngestPlan(const LogicalPlanNodePtr& root_plan) {
    if (!root_plan) {
        throw std::invalid_argument("Cannot ingest null LogicalPlanNode into Memo");
    }
    std::vector<GroupId> child_group_ids;
    child_group_ids.reserve(root_plan->children.size());
    for (const auto& child : root_plan->children) {
        child_group_ids.push_back(IngestPlan(child));
    }

    Operator op = std::visit([](const auto& logical_node) -> Operator { return logical_node; },
                             root_plan->op);
    InsertResult res = InsertExpression(std::move(op), std::move(child_group_ids));
    return res.group_id;
}

void Memo::RemoveExprFromGroupList(std::vector<ExprId>& list, ExprId target) {
    list.erase(std::remove(list.begin(), list.end(), target), list.end());
}

GroupId Memo::MergeGroups(GroupId g1, GroupId g2) {
    GroupId r1 = ResolveGroupId(g1);
    GroupId r2 = ResolveGroupId(g2);
    if (r1 == r2) {
        return r1;
    }

    std::queue<std::pair<GroupId, GroupId>> merge_queue;
    merge_queue.emplace(r1, r2);

    while (!merge_queue.empty()) {
        auto [a, b] = merge_queue.front();
        merge_queue.pop();

        GroupId dst = ResolveGroupId(a);
        GroupId src = ResolveGroupId(b);
        if (dst == src) {
            continue;
        }
        // Deterministic canonical representative: always keep the smaller GroupId
        if (src.value < dst.value) {
            std::swap(dst, src);
        }

        // Point src -> dst in Union-Find
        uf_parent_[src.value] = dst;

        // Move expressions from src group into dst group (preserving deterministic order)
        Group& dst_group = groups_[dst.value];
        Group& src_group = groups_[src.value];

        for (ExprId eid : src_group.logical_exprs) {
            if (!expressions_[eid.value].is_deleted) {
                expressions_[eid.value].group_id = dst;
                dst_group.logical_exprs.push_back(eid);
            }
        }
        src_group.logical_exprs.clear();

        for (ExprId eid : src_group.physical_exprs) {
            if (!expressions_[eid.value].is_deleted) {
                expressions_[eid.value].group_id = dst;
                dst_group.physical_exprs.push_back(eid);
            }
        }
        src_group.physical_exprs.clear();

        // Any expression in the Memo referencing `src` (or any non-canonical child) must be
        // re-hashed and checked for collisions in expr_table_.
        for (size_t i = 0; i < expressions_.size(); ++i) {
            GroupExpression& expr = expressions_[i];
            if (expr.is_deleted) {
                continue;
            }
            expr.group_id = ResolveGroupId(expr.group_id);

            bool child_changed = false;
            std::vector<GroupId> old_children = expr.child_groups;
            for (auto& cid : expr.child_groups) {
                GroupId resolved = ResolveGroupId(cid);
                if (resolved != cid) {
                    cid = resolved;
                    child_changed = true;
                }
            }

            if (!child_changed) {
                continue;
            }

            // Remove old key from hash-cons table
            GroupExprKey old_key{expr.op, old_children};
            auto old_it = expr_table_.find(old_key);
            if (old_it != expr_table_.end() && old_it->second == expr.id) {
                expr_table_.erase(old_it);
            }

            GroupExprKey new_key = expr.MakeKey();
            auto existing_it = expr_table_.find(new_key);
            if (existing_it != expr_table_.end() && existing_it->second != expr.id) {
                // Collision discovered after child resolution!
                ExprId survivor_id = existing_it->second;
                ExprId victim_id = expr.id;
                // Deterministically keep the smaller ExprId as survivor
                if (victim_id.value < survivor_id.value) {
                    existing_it->second = victim_id;
                    std::swap(survivor_id, victim_id);
                }

                GroupExpression& survivor = expressions_[survivor_id.value];
                GroupExpression& victim = expressions_[victim_id.value];

                survivor.fired_rules_mask |= victim.fired_rules_mask;
                GroupId survivor_group = ResolveGroupId(survivor.group_id);
                GroupId victim_group = ResolveGroupId(victim.group_id);

                victim.is_deleted = true;
                if (victim.IsLogical()) {
                    RemoveExprFromGroupList(groups_[victim_group.value].logical_exprs, victim_id);
                } else {
                    RemoveExprFromGroupList(groups_[victim_group.value].physical_exprs, victim_id);
                }

                if (survivor_group != victim_group) {
                    merge_queue.emplace(survivor_group, victim_group);
                }
            } else {
                expr_table_[new_key] = expr.id;
            }
        }
    }

    return ResolveGroupId(r1);
}

const Group& Memo::GetGroup(GroupId id) const {
    GroupId canonical = ResolveGroupId(id);
    return groups_[canonical.value];
}

Group& Memo::GetGroupMutable(GroupId id) {
    GroupId canonical = ResolveGroupId(id);
    return groups_[canonical.value];
}

const GroupExpression& Memo::GetExpression(ExprId id) const {
    if (!id.IsValid() || id.value >= expressions_.size()) {
        throw std::out_of_range("Invalid ExprId in GetExpression");
    }
    return expressions_[id.value];
}

GroupExpression& Memo::GetExpressionMutable(ExprId id) {
    if (!id.IsValid() || id.value >= expressions_.size()) {
        throw std::out_of_range("Invalid ExprId in GetExpressionMutable");
    }
    return expressions_[id.value];
}

std::vector<GroupId> Memo::GetCanonicalGroupIds() const {
    std::vector<GroupId> result;
    for (size_t i = 0; i < groups_.size(); ++i) {
        GroupId gid{static_cast<uint32_t>(i)};
        if (ResolveGroupId(gid) == gid) {
            result.push_back(gid);
        }
    }
    return result;
}

size_t Memo::ActiveCanonicalGroupCount() const noexcept {
    size_t count = 0;
    for (size_t i = 0; i < groups_.size(); ++i) {
        GroupId gid{static_cast<uint32_t>(i)};
        if (ResolveGroupId(gid) == gid) {
            ++count;
        }
    }
    return count;
}

size_t Memo::ActiveExpressionCount() const noexcept {
    size_t count = 0;
    for (const auto& expr : expressions_) {
        if (!expr.is_deleted) {
            ++count;
        }
    }
    return count;
}

}  // namespace opt
