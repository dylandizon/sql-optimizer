#include <gtest/gtest.h>

#include <string>

#include "opt/catalog/catalog.hpp"
#include "opt/catalog/catalog_loader.hpp"
#include "opt/common/arena.hpp"
#include "opt/ir/plan_builder.hpp"
#include "opt/optimizer/optimizer.hpp"

namespace opt {
namespace {

TEST(Arena, ScopedResetAndReuse) {
    const std::string json = R"({
        "tables": [
            { "name": "T1", "row_count": 1000, "columns": [
                { "name": "id", "type": "INT64", "stats": { "ndv": 1000 } }
            ]},
            { "name": "T2", "row_count": 2000, "columns": [
                { "name": "t1_id", "type": "INT64", "stats": { "ndv": 1000 } }
            ]},
            { "name": "T3", "row_count": 3000, "columns": [
                { "name": "t2_id", "type": "INT64", "stats": { "ndv": 2000 } }
            ]}
        ]
    })";
    Catalog catalog = CatalogLoader::LoadFromJsonString(json);
    PlanBuilder pb(catalog);

    auto query = pb.Join(
        pb.Join(pb.Scan("T1"), pb.Scan("T2"),
                ScalarExpr::MakeEq(pb.Col("T1.id"), pb.Col("T2.t1_id"))),
        pb.Scan("T3"), ScalarExpr::MakeEq(pb.Col("T2.t1_id"), pb.Col("T3.t2_id")));

    // Run 10 back-to-back optimizations reusing the same Optimizer & OptimizationContext arena.
    // Extracted PhysicalPlanNodePtr trees must remain valid and leak-free after subsequent resets.
    Optimizer opt(catalog);
    std::vector<PhysicalPlanNodePtr> extracted_plans;
    Cost first_cost = 0.0;

    for (int i = 0; i < 10; ++i) {
        OptimizeResult res = opt.Optimize(query);
        ASSERT_NE(res.best_plan, nullptr);
        if (i == 0) {
            first_cost = res.total_cost;
        } else {
            EXPECT_DOUBLE_EQ(res.total_cost, first_cost);
        }
        extracted_plans.push_back(std::move(res.best_plan));
    }

    // Verify all previously extracted plans are still intact after arena resets
    for (const auto& plan : extracted_plans) {
        EXPECT_DOUBLE_EQ(plan->cost, first_cost);
        EXPECT_FALSE(plan->children.empty());
    }

    // Also test standalone OptimizationContext + Memo reset
    OptimizationContext ctx(1024 * 1024);
    EXPECT_EQ(ctx.InitialBufferBytes(), 1024u * 1024u);
    {
        Memo memo(ctx.Resource());
        GroupId root = memo.IngestPlan(query);
        EXPECT_GT(memo.ActiveCanonicalGroupCount(), 0u);
        EXPECT_TRUE(root.IsValid());
    }
    ctx.Reset();
    {
        Memo memo(ctx.Resource());
        GroupId root = memo.IngestPlan(query);
        EXPECT_GT(memo.ActiveCanonicalGroupCount(), 0u);
        EXPECT_TRUE(root.IsValid());
    }
}

}  // namespace
}  // namespace opt
