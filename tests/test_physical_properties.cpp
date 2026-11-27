#include <gtest/gtest.h>

#include <string>

#include "opt/catalog/catalog.hpp"
#include "opt/catalog/catalog_loader.hpp"
#include "opt/ir/plan_builder.hpp"
#include "opt/memo/memo.hpp"
#include "opt/optimizer/optimizer.hpp"
#include "opt/properties/physical_props.hpp"
#include "opt/rules/implementation_rules.hpp"
#include "opt/rules/pattern.hpp"
#include "opt/rules/rule.hpp"

namespace opt {
namespace {

Catalog CreatePropsTestCatalog() {
    const std::string json = R"({
        "tables": [
            {
                "name": "A",
                "row_count": 10000,
                "columns": [
                    { "name": "id", "type": "INT64", "stats": { "ndv": 10000 } },
                    { "name": "b_col", "type": "INT64", "stats": { "ndv": 100 } }
                ],
                "indexes": [
                    {
                        "name": "idx_a_id_b_desc",
                        "unique": false,
                        "keys": [
                            { "column": "id", "direction": "ASC" },
                            { "column": "b_col", "direction": "DESC" }
                        ]
                    }
                ]
            },
            {
                "name": "B",
                "row_count": 5000,
                "columns": [
                    { "name": "id", "type": "INT64", "stats": { "ndv": 5000 } },
                    { "name": "a_id", "type": "INT64", "stats": { "ndv": 5000 } }
                ],
                "indexes": [
                    { "name": "idx_b_aid", "unique": false, "keys": ["a_id"] }
                ]
            }
        ]
    })";
    return CatalogLoader::LoadFromJsonString(json);
}

TEST(PhysicalProps, PrefixSatisfaction) {
    Catalog catalog = CreatePropsTestCatalog();
    PlanBuilder pb(catalog);
    ColumnId a_id = pb.ColId("A.id");
    ColumnId b_col = pb.ColId("A.b_col");

    PropertySet delivered{{SortSpec{a_id, SortDirection::kAsc},
                           SortSpec{b_col, SortDirection::kDesc}}};

    EXPECT_TRUE(delivered.Satisfies(PropertySet::Empty()));
    EXPECT_TRUE(delivered.Satisfies(PropertySet{{SortSpec{a_id, SortDirection::kAsc}}}));
    EXPECT_TRUE(delivered.Satisfies(delivered));

    EXPECT_FALSE(delivered.Satisfies(PropertySet{{SortSpec{b_col, SortDirection::kDesc}}}));
    EXPECT_FALSE(delivered.Satisfies(PropertySet{{SortSpec{a_id, SortDirection::kDesc}}}));
    EXPECT_FALSE(PropertySet::Empty().Satisfies(PropertySet{{SortSpec{a_id, SortDirection::kAsc}}}));
}

TEST(PhysicalProps, PropertyAwareRulesEmitCandidates) {
    Catalog catalog = CreatePropsTestCatalog();
    PlanBuilder pb(catalog);

    // 1. LogicalScanToIndexScanRule
    {
        Memo memo;
        GroupId g_scan = memo.IngestPlan(pb.Scan("A"));
        ExprId scan_eid = memo.GetGroup(g_scan).logical_exprs.front();

        LogicalScanToIndexScanRule rule;
        RuleContext ctx{memo, catalog, true};
        auto bindings = PatternBinder::Bind(memo, scan_eid, rule.GetPattern());
        ASSERT_EQ(bindings.size(), 1u);
        ASSERT_TRUE(rule.Check(bindings[0], ctx));
        auto results = rule.Apply(bindings[0], ctx);
        ASSERT_EQ(results.size(), 1u);
        EXPECT_TRUE(std::holds_alternative<IndexScan>(memo.GetExpression(results[0].expr_id).op));
    }

    // 2. LogicalJoinToSortMergeJoinRule
    {
        Memo memo;
        auto join_plan = pb.Join(pb.Scan("A"), pb.Scan("B"),
                                 ScalarExpr::MakeEq(pb.Col("A.id"), pb.Col("B.a_id")));
        GroupId g_join = memo.IngestPlan(join_plan);
        ExprId join_eid = memo.GetGroup(g_join).logical_exprs.front();

        LogicalJoinToSortMergeJoinRule rule;
        RuleContext ctx{memo, catalog, true};
        auto bindings = PatternBinder::Bind(memo, join_eid, rule.GetPattern());
        ASSERT_EQ(bindings.size(), 1u);
        ASSERT_TRUE(rule.Check(bindings[0], ctx));
        auto results = rule.Apply(bindings[0], ctx);
        ASSERT_EQ(results.size(), 1u);
        const auto* smj = std::get_if<SortMergeJoin>(&memo.GetExpression(results[0].expr_id).op);
        ASSERT_NE(smj, nullptr);
        ASSERT_EQ(smj->left_keys.size(), 1u);
        ASSERT_EQ(smj->right_keys.size(), 1u);
        EXPECT_EQ(smj->left_keys[0], pb.ColId("A.id"));
        EXPECT_EQ(smj->right_keys[0], pb.ColId("B.a_id"));
    }

    // 3. LogicalAggToStreamAggRule
    {
        Memo memo;
        auto agg_plan = pb.Aggregate(pb.Scan("A"), {pb.ColId("A.b_col")}, {});
        GroupId g_agg = memo.IngestPlan(agg_plan);
        ExprId agg_eid = memo.GetGroup(g_agg).logical_exprs.front();

        LogicalAggToStreamAggRule rule;
        RuleContext ctx{memo, catalog, true};
        auto bindings = PatternBinder::Bind(memo, agg_eid, rule.GetPattern());
        ASSERT_EQ(bindings.size(), 1u);
        auto results = rule.Apply(bindings[0], ctx);
        ASSERT_EQ(results.size(), 1u);
        EXPECT_TRUE(
            std::holds_alternative<StreamAggregate>(memo.GetExpression(results[0].expr_id).op));
    }
}

TEST(PhysicalProps, EnforcerInjectionWhenNoIndex) {
    Catalog catalog = CreatePropsTestCatalog();
    PlanBuilder pb(catalog);

    // Table B has no index on B.id. Requiring ORDER BY B.id ASC must inject Sort(B.id ASC) -> SeqScan(B).
    Optimizer opt(catalog);
    PropertySet req{{SortSpec{pb.ColId("B.id"), SortDirection::kAsc}}};
    OptimizeResult res = opt.Optimize(pb.Scan("B"), req);

    ASSERT_NE(res.best_plan, nullptr);
    const auto* sort_op = std::get_if<Sort>(&res.best_plan->op);
    ASSERT_NE(sort_op, nullptr);
    ASSERT_EQ(sort_op->sort_keys.size(), 1u);
    EXPECT_EQ(sort_op->sort_keys[0].column_id, pb.ColId("B.id"));
    EXPECT_TRUE(sort_op->sort_keys[0].ascending);

    ASSERT_EQ(res.best_plan->children.size(), 1u);
    EXPECT_TRUE(std::holds_alternative<SeqScan>(res.best_plan->children[0]->op));
}

TEST(PhysicalProps, IndexScanBeatsSeqScanPlusSort) {
    Catalog catalog = CreatePropsTestCatalog();
    PlanBuilder pb(catalog);

    // Table A has index idx_a_id_b_desc on (A.id ASC, A.b_col DESC).
    // Requiring ORDER BY A.id ASC should pick IndexScan(A, idx_a_id_b_desc) directly without Sort.
    Optimizer opt(catalog);
    PropertySet req{{SortSpec{pb.ColId("A.id"), SortDirection::kAsc}}};
    OptimizeResult res = opt.Optimize(pb.Scan("A"), req);

    ASSERT_NE(res.best_plan, nullptr);
    EXPECT_TRUE(std::holds_alternative<IndexScan>(res.best_plan->op));
    EXPECT_TRUE(res.best_plan->children.empty());
}

TEST(PhysicalProps, SortMergeJoinPipeline) {
    // Both T1(id) and T2(t1_id) have B-Tree indexes on their join keys, and are large enough
    // that SortMergeJoin(IndexScan, IndexScan) + StreamAggregate beats HashJoin + HashAggregate.
    const std::string json = R"({
        "tables": [
            {
                "name": "T1",
                "row_count": 100000,
                "columns": [
                    { "name": "id", "type": "INT64", "stats": { "ndv": 100000 } }
                ],
                "indexes": [
                    { "name": "idx_t1_id", "unique": true, "keys": ["id"] }
                ]
            },
            {
                "name": "T2",
                "row_count": 100000,
                "columns": [
                    { "name": "t1_id", "type": "INT64", "stats": { "ndv": 100000 } }
                ],
                "indexes": [
                    { "name": "idx_t2_t1id", "unique": false, "keys": ["t1_id"] }
                ]
            }
        ]
    })";
    Catalog catalog = CatalogLoader::LoadFromJsonString(json);
    PlanBuilder pb(catalog);

    auto join_plan = pb.Join(pb.Scan("T1"), pb.Scan("T2"),
                             ScalarExpr::MakeEq(pb.Col("T1.id"), pb.Col("T2.t1_id")));
    auto agg_plan = pb.Aggregate(join_plan, {pb.ColId("T1.id")}, {});

    Optimizer opt(catalog);
    OptimizeResult res = opt.Optimize(agg_plan, PropertySet::Empty());

    ASSERT_NE(res.best_plan, nullptr);
    EXPECT_TRUE(std::holds_alternative<StreamAggregate>(res.best_plan->op));
    ASSERT_EQ(res.best_plan->children.size(), 1u);

    const PhysicalPlanNodePtr& join_node = res.best_plan->children[0];
    EXPECT_TRUE(std::holds_alternative<SortMergeJoin>(join_node->op));
    ASSERT_EQ(join_node->children.size(), 2u);
    EXPECT_TRUE(std::holds_alternative<IndexScan>(join_node->children[0]->op));
    EXPECT_TRUE(std::holds_alternative<IndexScan>(join_node->children[1]->op));
}

}  // namespace
}  // namespace opt
