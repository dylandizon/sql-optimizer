#include "opt/optimizer/optimizer.hpp"

#include <algorithm>
#include <chrono>
#include <limits>
#include <optional>
#include <stdexcept>
#include <variant>

#include "opt/cost/cost_model.hpp"
#include "opt/optimizer/task.hpp"
#include "opt/properties/logical_props.hpp"
#include "opt/rules/pattern.hpp"

namespace opt {

namespace {

constexpr Cost kInfCost = std::numeric_limits<Cost>::infinity();

void CollectNonAnyChildGroups(const Memo& memo, ExprId expr_id, const Pattern& pat,
                              std::vector<GroupId>& out_unexplored) {
    const GroupExpression& expr = memo.GetExpression(expr_id);
    if (expr.is_deleted) return;
    for (size_t i = 0; i < pat.children.size() && i < expr.child_groups.size(); ++i) {
        if (pat.children[i].type != PatternType::kAny) {
            GroupId child_gid = memo.ResolveGroupId(expr.child_groups[i]);
            if (!memo.GetGroup(child_gid).is_explored) {
                out_unexplored.push_back(child_gid);
            }
        }
    }
}

PhysicalOp ToPhysicalOp(const Operator& op) {
    return std::visit(
        [](const auto& node) -> PhysicalOp {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, SeqScan> || std::is_same_v<T, IndexScan> ||
                          std::is_same_v<T, Filter> || std::is_same_v<T, Project> ||
                          std::is_same_v<T, HashJoin> || std::is_same_v<T, SortMergeJoin> ||
                          std::is_same_v<T, NestedLoopJoin> || std::is_same_v<T, HashAggregate> ||
                          std::is_same_v<T, StreamAggregate> || std::is_same_v<T, Sort>) {
                return node;
            } else {
                throw std::runtime_error("Expected PhysicalOp in ExtractBestPlan");
            }
        },
        op);
}

PropertySet MakeAscPropertySet(const std::vector<ColumnId>& cols) {
    PropertySet ps;
    ps.sort_order.reserve(cols.size());
    for (ColumnId cid : cols) {
        ps.sort_order.push_back(SortSpec{cid, SortDirection::kAsc});
    }
    return ps;
}

PropertySet PropertySetFromSortKeys(const std::vector<SortKey>& keys) {
    PropertySet ps;
    ps.sort_order.reserve(keys.size());
    for (const auto& k : keys) {
        ps.sort_order.push_back(
            SortSpec{k.column_id, k.ascending ? SortDirection::kAsc : SortDirection::kDesc});
    }
    return ps;
}

std::vector<SortKey> SortKeysFromPropertySet(const PropertySet& ps) {
    std::vector<SortKey> keys;
    keys.reserve(ps.sort_order.size());
    for (const auto& s : ps.sort_order) {
        keys.push_back(SortKey{s.column_id, s.direction == SortDirection::kAsc});
    }
    return keys;
}

// Checks whether `op` can deliver `required_props` and, if so, returns the PropertySet
// required from each child input. Returns std::nullopt if `op` cannot satisfy `required_props`.
std::optional<std::vector<PropertySet>> DeriveChildRequirements(const PhysicalOp& op,
                                                                const PropertySet& required_props,
                                                                const Catalog& catalog) {
    return std::visit(
        [&](const auto& node) -> std::optional<std::vector<PropertySet>> {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, SeqScan>) {
                if (!required_props.IsEmpty()) return std::nullopt;
                return std::vector<PropertySet>{};
            } else if constexpr (std::is_same_v<T, IndexScan>) {
                const IndexDef& idx = catalog.GetIndex(node.index_id);
                PropertySet delivered = PropertySetFromSortKeys(idx.key_columns);
                if (!delivered.Satisfies(required_props)) return std::nullopt;
                return std::vector<PropertySet>{};
            } else if constexpr (std::is_same_v<T, Filter>) {
                return std::vector<PropertySet>{required_props};
            } else if constexpr (std::is_same_v<T, Project>) {
                for (const auto& spec : required_props.sort_order) {
                    if (std::find(node.projections.begin(), node.projections.end(),
                                  spec.column_id) == node.projections.end()) {
                        return std::nullopt;
                    }
                }
                return std::vector<PropertySet>{required_props};
            } else if constexpr (std::is_same_v<T, HashJoin> ||
                                 std::is_same_v<T, NestedLoopJoin>) {
                if (!required_props.IsEmpty()) return std::nullopt;
                return std::vector<PropertySet>{PropertySet::Empty(), PropertySet::Empty()};
            } else if constexpr (std::is_same_v<T, SortMergeJoin>) {
                PropertySet left_req = MakeAscPropertySet(node.left_keys);
                PropertySet right_req = MakeAscPropertySet(node.right_keys);
                bool ok = left_req.Satisfies(required_props) ||
                          (node.join_type == JoinType::kInner &&
                           right_req.Satisfies(required_props));
                if (!ok) return std::nullopt;
                return std::vector<PropertySet>{left_req, right_req};
            } else if constexpr (std::is_same_v<T, HashAggregate>) {
                if (!required_props.IsEmpty()) return std::nullopt;
                return std::vector<PropertySet>{PropertySet::Empty()};
            } else if constexpr (std::is_same_v<T, StreamAggregate>) {
                PropertySet input_req = MakeAscPropertySet(node.group_by_cols);
                if (!input_req.Satisfies(required_props)) return std::nullopt;
                return std::vector<PropertySet>{input_req};
            } else if constexpr (std::is_same_v<T, Sort>) {
                // Never use Sort enforcer when no sort order is required
                if (required_props.IsEmpty()) return std::nullopt;
                PropertySet delivered = PropertySetFromSortKeys(node.sort_keys);
                if (!delivered.Satisfies(required_props)) return std::nullopt;
                // Child is optimized with Empty properties to prevent infinite enforcer loops
                return std::vector<PropertySet>{PropertySet::Empty()};
            }
        },
        op);
}

}  // namespace

Optimizer::Optimizer(const Catalog& catalog, OptimizerConfig config)
    : catalog_(catalog), config_(config), rule_set_(RuleSet::CreateDefault()) {
    memo_.emplace(context_.Resource());
}

OptimizeResult Optimizer::Optimize(const LogicalPlanNodePtr& logical_plan,
                                   const PropertySet& required_props) {
    auto start_time = std::chrono::steady_clock::now();

    // Destroy old Memo before releasing the arena to avoid dangling references
    memo_.reset();
    context_.Reset();
    memo_.emplace(context_.Resource());
    Memo& memo = *memo_;

    GroupId root_gid = memo.IngestPlan(logical_plan);
    EnsureLogicalProperties(memo, root_gid, catalog_);

    OptimizerTelemetry telemetry{};
    RuleContext rule_ctx{memo, catalog_, config_.enable_bushy};

    std::pmr::vector<Task> stack{context_.Resource()};
    stack.push_back(OptimizeGroupTask{root_gid, required_props, kInfCost});

    while (!stack.empty()) {
        Task task = std::move(stack.back());
        stack.pop_back();
        ++telemetry.tasks_executed;

        std::visit(
            [&](auto& t) {
                using T = std::decay_t<decltype(t)>;

                if constexpr (std::is_same_v<T, OptimizeGroupTask>) {
                    GroupId gid = memo_->ResolveGroupId(t.group_id);
                    EnsureLogicalProperties(*memo_, gid, catalog_);

                    {
                        const Group& group = memo_->GetGroup(gid);
                        auto win_it = group.winners.find(t.required_props);
                        bool is_opt = group.optimized_props.contains(t.required_props);
                        if (win_it != group.winners.end()) {
                            if (config_.enable_pruning && win_it->second.cost > t.upper_bound &&
                                is_opt) {
                                ++telemetry.branches_pruned;
                                return;
                            }
                            if (is_opt) {
                                return;
                            }
                        }

                        auto fail_it = group.failed_bounds.find(t.required_props);
                        if (config_.enable_pruning && fail_it != group.failed_bounds.end() &&
                            t.upper_bound <= fail_it->second) {
                            ++telemetry.branches_pruned;
                            return;
                        }
                    }

                    // Push Finalize first so it executes after all expression tasks for this group
                    stack.push_back(
                        FinalizeGroupOptimizationTask{gid, t.required_props, t.upper_bound});

                    // Inject Sort enforcer candidate when non-empty physical sort order is required.
                    // Push it before logical/physical snaps so native property-delivering plans
                    // are explored and costed first on the LIFO stack.
                    if (!t.required_props.IsEmpty()) {
                        InsertResult sort_res = memo_->InsertExpression(
                            Sort{SortKeysFromPropertySet(t.required_props)}, {gid}, gid);
                        stack.push_back(
                            OptimizeExprTask{sort_res.expr_id, t.required_props, t.upper_bound});
                    }

                    const Group& group = memo_->GetGroup(gid);

                    // Snapshot logical expressions in reverse order so index 0 runs first
                    std::pmr::vector<ExprId> logical_snap = group.logical_exprs;
                    for (auto it = logical_snap.rbegin(); it != logical_snap.rend(); ++it) {
                        stack.push_back(OptimizeExprTask{*it, t.required_props, t.upper_bound});
                    }

                    // Snapshot existing physical expressions in reverse order (skipping Sort,
                    // which was already pushed above if required_props is non-empty).
                    std::pmr::vector<ExprId> physical_snap = group.physical_exprs;
                    for (auto it = physical_snap.rbegin(); it != physical_snap.rend(); ++it) {
                        if (!std::holds_alternative<Sort>(memo_->GetExpression(*it).op)) {
                            stack.push_back(OptimizeExprTask{*it, t.required_props, t.upper_bound});
                        }
                    }
                } else if constexpr (std::is_same_v<T, FinalizeGroupOptimizationTask>) {
                    GroupId gid = memo_->ResolveGroupId(t.group_id);
                    Group& group = memo_->GetGroupMutable(gid);
                    auto win_it = group.winners.find(t.required_props);
                    if (win_it != group.winners.end() && win_it->second.cost <= t.upper_bound) {
                        group.optimized_props.insert(t.required_props);
                    } else if (config_.enable_pruning) {
                        auto fail_it = group.failed_bounds.find(t.required_props);
                        if (fail_it == group.failed_bounds.end() ||
                            t.upper_bound > fail_it->second) {
                            group.failed_bounds[t.required_props] = t.upper_bound;
                        }
                    }
                } else if constexpr (std::is_same_v<T, ExploreGroupTask>) {
                    GroupId gid = memo_->ResolveGroupId(t.group_id);
                    EnsureLogicalProperties(*memo_, gid, catalog_);
                    Group& group = memo_->GetGroupMutable(gid);
                    if (group.is_explored) {
                        return;
                    }
                    group.is_explored = true;

                    std::pmr::vector<ExprId> logical_snap = group.logical_exprs;
                    for (auto it = logical_snap.rbegin(); it != logical_snap.rend(); ++it) {
                        stack.push_back(ExploreExprTask{*it});
                    }
                } else if constexpr (std::is_same_v<T, OptimizeExprTask>) {
                    const GroupExpression& expr = memo_->GetExpression(t.expr_id);
                    if (expr.is_deleted) return;

                    if (expr.IsPhysical()) {
                        OptimizeInputsTask oi;
                        oi.expr_id = t.expr_id;
                        oi.required_props = t.required_props;
                        oi.upper_bound = t.upper_bound;
                        stack.push_back(std::move(oi));
                        return;
                    }

                    // Push Transformation rules first (run later), then Implementation rules on top
                    // (run first) to establish a finite upper bound early for branch-and-bound.
                    const auto& trans_rules = rule_set_.GetTransformationRules();
                    for (auto it = trans_rules.rbegin(); it != trans_rules.rend(); ++it) {
                        uint32_t rid = static_cast<uint32_t>((*it)->Id());
                        if (!expr.HasRuleFired(rid)) {
                            stack.push_back(ApplyRuleTask{t.expr_id, it->get(), false,
                                                          t.required_props, t.upper_bound});
                        }
                    }
                    const auto& impl_rules = rule_set_.GetImplementationRules();
                    for (auto it = impl_rules.rbegin(); it != impl_rules.rend(); ++it) {
                        uint32_t rid = static_cast<uint32_t>((*it)->Id());
                        if (!expr.HasRuleFired(rid)) {
                            stack.push_back(ApplyRuleTask{t.expr_id, it->get(), false,
                                                          t.required_props, t.upper_bound});
                        }
                    }
                } else if constexpr (std::is_same_v<T, ExploreExprTask>) {
                    const GroupExpression& expr = memo_->GetExpression(t.expr_id);
                    if (expr.is_deleted || !expr.IsLogical()) return;

                    const auto& trans_rules = rule_set_.GetTransformationRules();
                    for (auto it = trans_rules.rbegin(); it != trans_rules.rend(); ++it) {
                        uint32_t rid = static_cast<uint32_t>((*it)->Id());
                        if (!expr.HasRuleFired(rid)) {
                            stack.push_back(ApplyRuleTask{t.expr_id, it->get(), true,
                                                          PropertySet::Empty(), kInfCost});
                        }
                    }
                } else if constexpr (std::is_same_v<T, ApplyRuleTask>) {
                    GroupExpression& expr = memo_->GetExpressionMutable(t.expr_id);
                    if (expr.is_deleted) return;

                    uint32_t rid = static_cast<uint32_t>(t.rule->Id());
                    if (expr.HasRuleFired(rid)) return;

                    std::vector<GroupId> unexplored_children;
                    CollectNonAnyChildGroups(*memo_, t.expr_id, t.rule->GetPattern(),
                                             unexplored_children);
                    if (!unexplored_children.empty()) {
                        stack.push_back(t);
                        for (auto it = unexplored_children.rbegin();
                             it != unexplored_children.rend(); ++it) {
                            stack.push_back(ExploreGroupTask{*it});
                        }
                        return;
                    }

                    auto bindings = PatternBinder::Bind(*memo_, t.expr_id, t.rule->GetPattern());
                    memo_->GetExpressionMutable(t.expr_id).MarkRuleFired(rid);

                    GroupId root_expr_group = memo_->ResolveGroupId(expr.group_id);
                    for (const auto& binding : bindings) {
                        if (!t.rule->Check(binding, rule_ctx)) {
                            continue;
                        }
                        ++telemetry.rules_fired;
                        std::vector<InsertResult> results = t.rule->Apply(binding, rule_ctx);
                        for (const auto& res : results) {
                            EnsureLogicalProperties(*memo_, res.group_id, catalog_);
                            if (memo_->ResolveGroupId(res.group_id) == root_expr_group) {
                                if (!t.for_exploration) {
                                    stack.push_back(OptimizeExprTask{res.expr_id, t.required_props,
                                                                     t.upper_bound});
                                } else if (res.inserted_new) {
                                    stack.push_back(ExploreExprTask{res.expr_id});
                                }
                            }
                        }
                    }
                } else if constexpr (std::is_same_v<T, OptimizeInputsTask>) {
                    const GroupExpression& expr = memo_->GetExpression(t.expr_id);
                    if (expr.is_deleted || !expr.IsPhysical()) return;

                    GroupId parent_gid = memo_->ResolveGroupId(expr.group_id);
                    Group& parent_group = memo_->GetGroupMutable(parent_gid);

                    if (!t.initialized) {
                        PhysicalOp phys_op = ToPhysicalOp(expr.op);
                        auto child_reqs =
                            DeriveChildRequirements(phys_op, t.required_props, catalog_);
                        if (!child_reqs.has_value()) {
                            return;  // Operator cannot satisfy required physical properties
                        }

                        ++telemetry.optimize_inputs_calls;
                        t.child_required_props = std::move(*child_reqs);

                        Cardinality output_rows =
                            EnsureLogicalProperties(*memo_, parent_gid, catalog_).estimated_rows;
                        std::vector<Cardinality> child_rows;
                        child_rows.reserve(expr.child_groups.size());
                        for (GroupId cgid : expr.child_groups) {
                            child_rows.push_back(
                                EnsureLogicalProperties(*memo_, cgid, catalog_).estimated_rows);
                        }
                        t.local_cost =
                            CostModel::EstimateLocalCost(phys_op, output_rows, child_rows, catalog_);
                        t.accumulated_cost = t.local_cost;
                        t.initialized = true;
                    }

                    Cost effective_bound = t.upper_bound;
                    if (config_.enable_pruning) {
                        auto pwin_it = parent_group.winners.find(t.required_props);
                        if (pwin_it != parent_group.winners.end()) {
                            effective_bound = std::min(effective_bound, pwin_it->second.cost);
                        }
                    }

                    if (config_.enable_pruning && t.accumulated_cost > effective_bound) {
                        ++telemetry.branches_pruned;
                        return;
                    }

                    while (t.next_child_idx < expr.child_groups.size()) {
                        GroupId child_gid =
                            memo_->ResolveGroupId(expr.child_groups[t.next_child_idx]);
                        const PropertySet& child_req = t.child_required_props[t.next_child_idx];
                        const Group& child_group = memo_->GetGroup(child_gid);

                        Cost child_bound = config_.enable_pruning
                                               ? (effective_bound - t.accumulated_cost)
                                               : kInfCost;

                        auto cwin_it = child_group.winners.find(child_req);
                        if (cwin_it != child_group.winners.end()) {
                            Cost child_cost = cwin_it->second.cost;
                            if (config_.enable_pruning && child_cost > child_bound) {
                                ++telemetry.branches_pruned;
                                return;
                            }
                            if (child_group.optimized_props.contains(child_req) ||
                                !config_.enable_pruning || child_cost <= child_bound) {
                                t.accumulated_cost += child_cost;
                                ++t.next_child_idx;
                                continue;
                            }
                        }

                        auto cfail_it = child_group.failed_bounds.find(child_req);
                        if (config_.enable_pruning && cfail_it != child_group.failed_bounds.end() &&
                            child_bound <= cfail_it->second) {
                            ++telemetry.branches_pruned;
                            return;
                        }

                        // Pause OptimizeInputs, optimize child_gid for child_req first, then resume
                        stack.push_back(t);
                        stack.push_back(OptimizeGroupTask{child_gid, child_req, child_bound});
                        return;
                    }

                    // All children optimized within bound! Check & update parent group's winner.
                    Cost total_cost = t.accumulated_cost;
                    if (config_.enable_pruning && total_cost > effective_bound) {
                        ++telemetry.branches_pruned;
                        return;
                    }

                    auto win_it = parent_group.winners.find(t.required_props);
                    if (win_it == parent_group.winners.end() || total_cost < win_it->second.cost ||
                        (total_cost == win_it->second.cost && t.expr_id < win_it->second.expr_id)) {
                        parent_group.winners[t.required_props] = Winner{t.expr_id, total_cost};
                    }
                }
            },
            task);
    }

    auto end_time = std::chrono::steady_clock::now();
    telemetry.groups_created = memo_->TotalGroupsCreated();
    telemetry.expressions_created = memo_->TotalExpressionsCreated();
    telemetry.elapsed_ms =
        std::chrono::duration<double, std::milli>(end_time - start_time).count();

    GroupId final_root = memo_->ResolveGroupId(root_gid);
    const Group& root_group = memo_->GetGroup(final_root);
    auto root_win_it = root_group.winners.find(required_props);
    if (root_win_it == root_group.winners.end()) {
        throw std::runtime_error("Optimizer failed to find a valid physical plan for root group");
    }

    return OptimizeResult{
        .best_plan = ExtractBestPlan(final_root, required_props),
        .total_cost = root_win_it->second.cost,
        .root_group = final_root,
        .telemetry = telemetry,
    };
}

PhysicalPlanNodePtr Optimizer::ExtractBestPlan(GroupId group_id,
                                               const PropertySet& required_props) const {
    GroupId gid = memo_->ResolveGroupId(group_id);
    const Group& group = memo_->GetGroup(gid);
    auto win_it = group.winners.find(required_props);
    if (win_it == group.winners.end()) {
        throw std::runtime_error("No winning physical plan found in group " +
                                 std::to_string(gid.value) + " for props " +
                                 required_props.ToString(&catalog_));
    }

    const Winner& winner = win_it->second;
    const GroupExpression& expr = memo_->GetExpression(winner.expr_id);
    PhysicalOp phys_op = ToPhysicalOp(expr.op);

    auto child_reqs = DeriveChildRequirements(phys_op, required_props, catalog_);
    if (!child_reqs.has_value() || child_reqs->size() != expr.child_groups.size()) {
        throw std::runtime_error("Winner in group " + std::to_string(gid.value) +
                                 " does not match required properties");
    }

    auto node = std::make_shared<PhysicalPlanNode>();
    node->op = std::move(phys_op);
    node->group_id = gid;
    node->expr_id = winner.expr_id;
    node->cost = winner.cost;
    node->estimated_rows = group.logical_props.has_value() ? group.logical_props->estimated_rows : 0.0;
    node->children.reserve(expr.child_groups.size());

    for (size_t i = 0; i < expr.child_groups.size(); ++i) {
        node->children.push_back(ExtractBestPlan(expr.child_groups[i], (*child_reqs)[i]));
    }
    return node;
}

}  // namespace opt
