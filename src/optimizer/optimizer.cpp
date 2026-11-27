#include "opt/optimizer/optimizer.hpp"

#include <algorithm>
#include <chrono>
#include <limits>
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

}  // namespace

Optimizer::Optimizer(const Catalog& catalog, OptimizerConfig config)
    : catalog_(catalog), config_(config), rule_set_(RuleSet::CreateDefault()) {}

OptimizeResult Optimizer::Optimize(const LogicalPlanNodePtr& logical_plan) {
    auto start_time = std::chrono::steady_clock::now();

    memo_ = Memo{};
    GroupId root_gid = memo_.IngestPlan(logical_plan);
    EnsureLogicalProperties(memo_, root_gid, catalog_);

    OptimizerTelemetry telemetry{};
    RuleContext rule_ctx{memo_, catalog_, config_.enable_bushy};

    std::vector<Task> stack;
    stack.push_back(OptimizeGroupTask{root_gid, kInfCost});

    while (!stack.empty()) {
        Task task = std::move(stack.back());
        stack.pop_back();
        ++telemetry.tasks_executed;

        std::visit(
            [&](auto& t) {
                using T = std::decay_t<decltype(t)>;

                if constexpr (std::is_same_v<T, OptimizeGroupTask>) {
                    GroupId gid = memo_.ResolveGroupId(t.group_id);
                    EnsureLogicalProperties(memo_, gid, catalog_);
                    Group& group = memo_.GetGroupMutable(gid);

                    const PropertySet empty_props = PropertySet::Empty();
                    auto win_it = group.winners.find(empty_props);
                    bool is_opt = group.optimized_props.contains(empty_props);
                    if (win_it != group.winners.end()) {
                        if (config_.enable_pruning && win_it->second.cost > t.upper_bound && is_opt) {
                            ++telemetry.branches_pruned;
                            return;
                        }
                        if (is_opt) {
                            return;
                        }
                    }

                    auto fail_it = group.failed_bounds.find(empty_props);
                    if (config_.enable_pruning && fail_it != group.failed_bounds.end() &&
                        t.upper_bound <= fail_it->second) {
                        ++telemetry.branches_pruned;
                        return;
                    }

                    // Push Finalize first so it executes after all expression tasks for this group
                    stack.push_back(FinalizeGroupOptimizationTask{gid, t.upper_bound});

                    // Snapshot logical expressions in reverse order so index 0 runs first
                    std::vector<ExprId> logical_snap = group.logical_exprs;
                    for (auto it = logical_snap.rbegin(); it != logical_snap.rend(); ++it) {
                        stack.push_back(OptimizeExprTask{*it, t.upper_bound});
                    }

                    // Snapshot physical expressions in reverse order so index 0 runs first
                    std::vector<ExprId> physical_snap = group.physical_exprs;
                    for (auto it = physical_snap.rbegin(); it != physical_snap.rend(); ++it) {
                        stack.push_back(OptimizeExprTask{*it, t.upper_bound});
                    }
                } else if constexpr (std::is_same_v<T, FinalizeGroupOptimizationTask>) {
                    GroupId gid = memo_.ResolveGroupId(t.group_id);
                    Group& group = memo_.GetGroupMutable(gid);
                    const PropertySet empty_props = PropertySet::Empty();
                    auto win_it = group.winners.find(empty_props);
                    if (win_it != group.winners.end() && win_it->second.cost <= t.upper_bound) {
                        group.optimized_props.insert(empty_props);
                    } else if (config_.enable_pruning) {
                        auto& fb = group.failed_bounds[empty_props];
                        if (group.failed_bounds.find(empty_props) == group.failed_bounds.end() ||
                            t.upper_bound > fb) {
                            fb = t.upper_bound;
                        }
                    }
                } else if constexpr (std::is_same_v<T, ExploreGroupTask>) {
                    GroupId gid = memo_.ResolveGroupId(t.group_id);
                    EnsureLogicalProperties(memo_, gid, catalog_);
                    Group& group = memo_.GetGroupMutable(gid);
                    if (group.is_explored) {
                        return;
                    }
                    group.is_explored = true;

                    std::vector<ExprId> logical_snap = group.logical_exprs;
                    for (auto it = logical_snap.rbegin(); it != logical_snap.rend(); ++it) {
                        stack.push_back(ExploreExprTask{*it});
                    }
                } else if constexpr (std::is_same_v<T, OptimizeExprTask>) {
                    const GroupExpression& expr = memo_.GetExpression(t.expr_id);
                    if (expr.is_deleted) return;

                    if (expr.IsPhysical()) {
                        stack.push_back(OptimizeInputsTask{t.expr_id, t.upper_bound});
                        return;
                    }

                    // Push Transformation rules first (run later), then Implementation rules on top
                    // (run first) to establish a finite upper bound early for branch-and-bound.
                    const auto& trans_rules = rule_set_.GetTransformationRules();
                    for (auto it = trans_rules.rbegin(); it != trans_rules.rend(); ++it) {
                        uint32_t rid = static_cast<uint32_t>((*it)->Id());
                        if (!expr.HasRuleFired(rid)) {
                            stack.push_back(ApplyRuleTask{t.expr_id, it->get(), false, t.upper_bound});
                        }
                    }
                    const auto& impl_rules = rule_set_.GetImplementationRules();
                    for (auto it = impl_rules.rbegin(); it != impl_rules.rend(); ++it) {
                        uint32_t rid = static_cast<uint32_t>((*it)->Id());
                        if (!expr.HasRuleFired(rid)) {
                            stack.push_back(ApplyRuleTask{t.expr_id, it->get(), false, t.upper_bound});
                        }
                    }
                } else if constexpr (std::is_same_v<T, ExploreExprTask>) {
                    const GroupExpression& expr = memo_.GetExpression(t.expr_id);
                    if (expr.is_deleted || !expr.IsLogical()) return;

                    const auto& trans_rules = rule_set_.GetTransformationRules();
                    for (auto it = trans_rules.rbegin(); it != trans_rules.rend(); ++it) {
                        uint32_t rid = static_cast<uint32_t>((*it)->Id());
                        if (!expr.HasRuleFired(rid)) {
                            stack.push_back(ApplyRuleTask{t.expr_id, it->get(), true, kInfCost});
                        }
                    }
                } else if constexpr (std::is_same_v<T, ApplyRuleTask>) {
                    GroupExpression& expr = memo_.GetExpressionMutable(t.expr_id);
                    if (expr.is_deleted) return;

                    uint32_t rid = static_cast<uint32_t>(t.rule->Id());
                    if (expr.HasRuleFired(rid)) return;

                    // Ensure any child groups matched by non-wildcard pattern subtrees are explored
                    std::vector<GroupId> unexplored_children;
                    CollectNonAnyChildGroups(memo_, t.expr_id, t.rule->GetPattern(),
                                             unexplored_children);
                    if (!unexplored_children.empty()) {
                        stack.push_back(t);  // Re-run this ApplyRule after child exploration
                        for (auto it = unexplored_children.rbegin();
                             it != unexplored_children.rend(); ++it) {
                            stack.push_back(ExploreGroupTask{*it});
                        }
                        return;
                    }

                    auto bindings = PatternBinder::Bind(memo_, t.expr_id, t.rule->GetPattern());
                    memo_.GetExpressionMutable(t.expr_id).MarkRuleFired(rid);

                    GroupId root_expr_group = memo_.ResolveGroupId(expr.group_id);
                    for (const auto& binding : bindings) {
                        if (!t.rule->Check(binding, rule_ctx)) {
                            continue;
                        }
                        ++telemetry.rules_fired;
                        std::vector<InsertResult> results = t.rule->Apply(binding, rule_ctx);
                        for (const auto& res : results) {
                            EnsureLogicalProperties(memo_, res.group_id, catalog_);
                            if (memo_.ResolveGroupId(res.group_id) == root_expr_group) {
                                if (!t.for_exploration) {
                                    stack.push_back(OptimizeExprTask{res.expr_id, t.upper_bound});
                                } else if (res.inserted_new) {
                                    stack.push_back(ExploreExprTask{res.expr_id});
                                }
                            }
                        }
                    }
                } else if constexpr (std::is_same_v<T, OptimizeInputsTask>) {
                    if (!t.initialized) {
                        ++telemetry.optimize_inputs_calls;
                    }
                    const GroupExpression& expr = memo_.GetExpression(t.expr_id);
                    if (expr.is_deleted || !expr.IsPhysical()) return;

                    GroupId parent_gid = memo_.ResolveGroupId(expr.group_id);
                    Group& parent_group = memo_.GetGroupMutable(parent_gid);

                    const PropertySet empty_props = PropertySet::Empty();
                    Cost effective_bound = t.upper_bound;
                    if (config_.enable_pruning) {
                        auto pwin_it = parent_group.winners.find(empty_props);
                        if (pwin_it != parent_group.winners.end()) {
                            effective_bound = std::min(effective_bound, pwin_it->second.cost);
                        }
                    }

                    if (!t.initialized) {
                        Cardinality output_rows =
                            EnsureLogicalProperties(memo_, parent_gid, catalog_).estimated_rows;
                        std::vector<Cardinality> child_rows;
                        child_rows.reserve(expr.child_groups.size());
                        for (GroupId cgid : expr.child_groups) {
                            child_rows.push_back(
                                EnsureLogicalProperties(memo_, cgid, catalog_).estimated_rows);
                        }
                        PhysicalOp phys_op = ToPhysicalOp(expr.op);
                        t.local_cost =
                            CostModel::EstimateLocalCost(phys_op, output_rows, child_rows, catalog_);
                        t.accumulated_cost = t.local_cost;
                        t.initialized = true;
                    }

                    if (config_.enable_pruning && t.accumulated_cost > effective_bound) {
                        ++telemetry.branches_pruned;
                        return;
                    }

                    while (t.next_child_idx < expr.child_groups.size()) {
                        GroupId child_gid =
                            memo_.ResolveGroupId(expr.child_groups[t.next_child_idx]);
                        const Group& child_group = memo_.GetGroup(child_gid);

                        Cost child_bound = config_.enable_pruning
                                               ? (effective_bound - t.accumulated_cost)
                                               : kInfCost;

                        auto cwin_it = child_group.winners.find(empty_props);
                        if (cwin_it != child_group.winners.end()) {
                            Cost child_cost = cwin_it->second.cost;
                            if (config_.enable_pruning && child_cost > child_bound) {
                                ++telemetry.branches_pruned;
                                return;
                            }
                            if (child_group.optimized_props.contains(empty_props) ||
                                !config_.enable_pruning || child_cost <= child_bound) {
                                t.accumulated_cost += child_cost;
                                ++t.next_child_idx;
                                continue;
                            }
                        }

                        auto cfail_it = child_group.failed_bounds.find(empty_props);
                        if (config_.enable_pruning && cfail_it != child_group.failed_bounds.end() &&
                            child_bound <= cfail_it->second) {
                            ++telemetry.branches_pruned;
                            return;
                        }

                        // Pause OptimizeInputs, optimize child_gid first, then resume
                        stack.push_back(t);
                        stack.push_back(OptimizeGroupTask{child_gid, child_bound});
                        return;
                    }

                    // All children optimized within bound! Check & update parent group's winner.
                    Cost total_cost = t.accumulated_cost;
                    if (config_.enable_pruning && total_cost > effective_bound) {
                        ++telemetry.branches_pruned;
                        return;
                    }

                    auto win_it = parent_group.winners.find(empty_props);
                    if (win_it == parent_group.winners.end() || total_cost < win_it->second.cost ||
                        (total_cost == win_it->second.cost && t.expr_id < win_it->second.expr_id)) {
                        parent_group.winners[empty_props] = Winner{t.expr_id, total_cost};
                    }
                }
            },
            task);
    }

    auto end_time = std::chrono::steady_clock::now();
    telemetry.groups_created = memo_.TotalGroupsCreated();
    telemetry.expressions_created = memo_.TotalExpressionsCreated();
    telemetry.elapsed_ms =
        std::chrono::duration<double, std::milli>(end_time - start_time).count();

    GroupId final_root = memo_.ResolveGroupId(root_gid);
    const Group& root_group = memo_.GetGroup(final_root);
    auto root_win_it = root_group.winners.find(PropertySet::Empty());
    if (root_win_it == root_group.winners.end()) {
        throw std::runtime_error("Optimizer failed to find a valid physical plan for root group");
    }

    return OptimizeResult{
        .best_plan = ExtractBestPlan(final_root),
        .total_cost = root_win_it->second.cost,
        .root_group = final_root,
        .telemetry = telemetry,
    };
}

PhysicalPlanNodePtr Optimizer::ExtractBestPlan(GroupId group_id) const {
    GroupId gid = memo_.ResolveGroupId(group_id);
    const Group& group = memo_.GetGroup(gid);
    auto win_it = group.winners.find(PropertySet::Empty());
    if (win_it == group.winners.end()) {
        throw std::runtime_error("No winning physical plan found in group " +
                                 std::to_string(gid.value));
    }

    const Winner& winner = win_it->second;
    const GroupExpression& expr = memo_.GetExpression(winner.expr_id);

    auto node = std::make_shared<PhysicalPlanNode>();
    node->op = ToPhysicalOp(expr.op);
    node->group_id = gid;
    node->expr_id = winner.expr_id;
    node->cost = winner.cost;
    node->estimated_rows = group.logical_props.has_value() ? group.logical_props->estimated_rows : 0.0;
    node->children.reserve(expr.child_groups.size());

    for (GroupId child_gid : expr.child_groups) {
        node->children.push_back(ExtractBestPlan(child_gid));
    }
    return node;
}

}  // namespace opt
