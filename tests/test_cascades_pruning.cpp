#include <gtest/gtest.h>

#include <sstream>
#include <string>

#include "opt/catalog/catalog.hpp"
#include "opt/catalog/catalog_loader.hpp"
#include "opt/ir/plan_builder.hpp"
#include "opt/optimizer/optimizer.hpp"

namespace opt {
namespace {

Catalog CreateSkewedFiveTableCatalog() {
    const std::string json = R"({
        "tables": [
            {
                "name": "T1",
                "row_count": 10000000,
                "columns": [
                    { "name": "id", "type": "INT64", "stats": { "ndv": 10000000 } },
                    { "name": "k12", "type": "INT64", "stats": { "ndv": 1000 } }
                ]
            },
            {
                "name": "T2",
                "row_count": 100,
                "columns": [
                    { "name": "id", "type": "INT64", "stats": { "ndv": 100 } },
                    { "name": "k12", "type": "INT64", "stats": { "ndv": 100 } },
                    { "name": "k23", "type": "INT64", "stats": { "ndv": 50 } }
                ]
            },
            {
                "name": "T3",
                "row_count": 50000,
                "columns": [
                    { "name": "id", "type": "INT64", "stats": { "ndv": 50000 } },
                    { "name": "k23", "type": "INT64", "stats": { "ndv": 50 } },
                    { "name": "k34", "type": "INT64", "stats": { "ndv": 500 } }
                ]
            },
            {
                "name": "T4",
                "row_count": 200,
                "columns": [
                    { "name": "id", "type": "INT64", "stats": { "ndv": 200 } },
                    { "name": "k34", "type": "INT64", "stats": { "ndv": 200 } },
                    { "name": "k45", "type": "INT64", "stats": { "ndv": 100 } }
                ]
            },
            {
                "name": "T5",
                "row_count": 1000000,
                "columns": [
                    { "name": "id", "type": "INT64", "stats": { "ndv": 1000000 } },
                    { "name": "k45", "type": "INT64", "stats": { "ndv": 1000 } }
                ]
            }
        ]
    })";
    return CatalogLoader::LoadFromJsonString(json);
}

std::string SerializePhysicalPlan(const PhysicalPlanNodePtr& node, const Catalog& catalog) {
    if (!node) return "null";
    std::ostringstream oss;
    Operator op = std::visit([](const auto& p) -> Operator { return p; }, node->op);
    oss << "(" << OperatorToString(op, &catalog) << " cost=" << node->cost
        << " rows=" << node->estimated_rows;
    for (const auto& child : node->children) {
        oss << " " << SerializePhysicalPlan(child, catalog);
    }
    oss << ")";
    return oss.str();
}

LogicalPlanNodePtr BuildChainJoin(const PlanBuilder& pb, int num_tables) {
    LogicalPlanNodePtr plan = pb.Scan("T1");
    if (num_tables >= 2) {
        plan = pb.Join(plan, pb.Scan("T2"),
                       ScalarExpr::MakeEq(pb.Col("T1.k12"), pb.Col("T2.k12")));
    }
    if (num_tables >= 3) {
        plan = pb.Join(plan, pb.Scan("T3"),
                       ScalarExpr::MakeEq(pb.Col("T2.k23"), pb.Col("T3.k23")));
    }
    if (num_tables >= 4) {
        plan = pb.Join(plan, pb.Scan("T4"),
                       ScalarExpr::MakeEq(pb.Col("T3.k34"), pb.Col("T4.k34")));
    }
    if (num_tables >= 5) {
        plan = pb.Join(plan, pb.Scan("T5"),
                       ScalarExpr::MakeEq(pb.Col("T4.k45"), pb.Col("T5.k45")));
    }
    return plan;
}

TEST(Cascades, OptimalityMatchesExhaustive) {
    Catalog catalog = CreateSkewedFiveTableCatalog();
    PlanBuilder pb(catalog);

    for (int n : {3, 4, 5}) {
        LogicalPlanNodePtr query = BuildChainJoin(pb, n);

        Optimizer opt_pruned(catalog, OptimizerConfig{.enable_bushy = true, .enable_pruning = true});
        OptimizeResult res_pruned = opt_pruned.Optimize(query);

        Optimizer opt_exhaustive(catalog,
                                 OptimizerConfig{.enable_bushy = true, .enable_pruning = false});
        OptimizeResult res_exhaustive = opt_exhaustive.Optimize(query);

        ASSERT_NE(res_pruned.best_plan, nullptr);
        ASSERT_NE(res_exhaustive.best_plan, nullptr);
        EXPECT_DOUBLE_EQ(res_pruned.total_cost, res_exhaustive.total_cost) << "Failed for n=" << n;
        EXPECT_EQ(SerializePhysicalPlan(res_pruned.best_plan, catalog),
                  SerializePhysicalPlan(res_exhaustive.best_plan, catalog))
            << "Plan mismatch for n=" << n;
    }
}

TEST(Cascades, PruningTelemetryReduction) {
    // Ascending table sizes so the initial left-deep spine establishes a tight upper bound,
    // allowing branch-and-bound to prune worse join orders before exploring their subtrees.
    const std::string json = R"({
        "tables": [
            { "name": "T1", "row_count": 100, "columns": [
                { "name": "id", "type": "INT64", "stats": { "ndv": 100 } },
                { "name": "k12", "type": "INT64", "stats": { "ndv": 100 } }
            ]},
            { "name": "T2", "row_count": 200, "columns": [
                { "name": "id", "type": "INT64", "stats": { "ndv": 200 } },
                { "name": "k12", "type": "INT64", "stats": { "ndv": 100 } },
                { "name": "k23", "type": "INT64", "stats": { "ndv": 200 } }
            ]},
            { "name": "T3", "row_count": 50000, "columns": [
                { "name": "id", "type": "INT64", "stats": { "ndv": 50000 } },
                { "name": "k23", "type": "INT64", "stats": { "ndv": 200 } },
                { "name": "k34", "type": "INT64", "stats": { "ndv": 500 } }
            ]},
            { "name": "T4", "row_count": 1000000, "columns": [
                { "name": "id", "type": "INT64", "stats": { "ndv": 1000000 } },
                { "name": "k34", "type": "INT64", "stats": { "ndv": 500 } },
                { "name": "k45", "type": "INT64", "stats": { "ndv": 1000 } }
            ]},
            { "name": "T5", "row_count": 10000000, "columns": [
                { "name": "id", "type": "INT64", "stats": { "ndv": 10000000 } },
                { "name": "k45", "type": "INT64", "stats": { "ndv": 1000 } }
            ]}
        ]
    })";
    Catalog catalog = CatalogLoader::LoadFromJsonString(json);
    PlanBuilder pb(catalog);
    LogicalPlanNodePtr query = BuildChainJoin(pb, 5);

    Optimizer opt_pruned(catalog, OptimizerConfig{.enable_bushy = true, .enable_pruning = true});
    OptimizeResult res_pruned = opt_pruned.Optimize(query);

    Optimizer opt_exhaustive(catalog,
                             OptimizerConfig{.enable_bushy = true, .enable_pruning = false});
    OptimizeResult res_exhaustive = opt_exhaustive.Optimize(query);

    EXPECT_DOUBLE_EQ(res_pruned.total_cost, res_exhaustive.total_cost);
    EXPECT_GT(res_pruned.telemetry.branches_pruned, 0u);
    EXPECT_EQ(res_exhaustive.telemetry.branches_pruned, 0u);
    EXPECT_LE(res_pruned.telemetry.optimize_inputs_calls,
              res_exhaustive.telemetry.optimize_inputs_calls);
    EXPECT_LT(res_pruned.telemetry.tasks_executed, res_exhaustive.telemetry.tasks_executed);
}

TEST(Cascades, BitForBitDeterminism) {
    Catalog catalog = CreateSkewedFiveTableCatalog();
    PlanBuilder pb(catalog);
    LogicalPlanNodePtr query = BuildChainJoin(pb, 5);

    Optimizer baseline_opt(catalog, OptimizerConfig{.enable_bushy = true, .enable_pruning = true});
    OptimizeResult baseline = baseline_opt.Optimize(query);
    std::string baseline_str = SerializePhysicalPlan(baseline.best_plan, catalog);

    for (int run = 0; run < 50; ++run) {
        Optimizer opt(catalog, OptimizerConfig{.enable_bushy = true, .enable_pruning = true});
        OptimizeResult res = opt.Optimize(query);
        EXPECT_DOUBLE_EQ(res.total_cost, baseline.total_cost);
        EXPECT_EQ(SerializePhysicalPlan(res.best_plan, catalog), baseline_str);
        EXPECT_EQ(res.telemetry.groups_created, baseline.telemetry.groups_created);
        EXPECT_EQ(res.telemetry.expressions_created, baseline.telemetry.expressions_created);
        EXPECT_EQ(res.telemetry.tasks_executed, baseline.telemetry.tasks_executed);
        EXPECT_EQ(res.telemetry.rules_fired, baseline.telemetry.rules_fired);
        EXPECT_EQ(res.telemetry.optimize_inputs_calls, baseline.telemetry.optimize_inputs_calls);
        EXPECT_EQ(res.telemetry.branches_pruned, baseline.telemetry.branches_pruned);
    }
}

}  // namespace
}  // namespace opt
