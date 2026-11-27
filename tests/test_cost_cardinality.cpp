#include <gtest/gtest.h>

#include <string>

#include "opt/catalog/catalog.hpp"
#include "opt/catalog/catalog_loader.hpp"
#include "opt/cost/cardinality.hpp"
#include "opt/cost/cost_model.hpp"
#include "opt/ir/plan_builder.hpp"
#include "opt/memo/memo.hpp"
#include "opt/properties/logical_props.hpp"

namespace opt {
namespace {

Catalog CreateCostTestCatalog() {
    const std::string json = R"({
        "tables": [
            {
                "name": "users",
                "row_count": 10000,
                "columns": [
                    {
                        "name": "id",
                        "type": "INT64",
                        "stats": { "ndv": 10000, "min": 1, "max": 10000, "null_fraction": 0.0 }
                    },
                    {
                        "name": "age",
                        "type": "INT64",
                        "stats": { "ndv": 100, "min": 0, "max": 100, "null_fraction": 0.1 }
                    }
                ],
                "indexes": [
                    { "name": "idx_users_id", "unique": true, "keys": ["id"] }
                ]
            },
            {
                "name": "orders",
                "row_count": 100000,
                "columns": [
                    {
                        "name": "id",
                        "type": "INT64",
                        "stats": { "ndv": 100000, "min": 1, "max": 100000, "null_fraction": 0.0 }
                    },
                    {
                        "name": "user_id",
                        "type": "INT64",
                        "stats": { "ndv": 5000, "min": 1, "max": 10000, "null_fraction": 0.0 }
                    }
                ]
            }
        ]
    })";
    return CatalogLoader::LoadFromJsonString(json);
}

TEST(Cardinality, SelectivityAndJoinBounds) {
    Catalog catalog = CreateCostTestCatalog();
    PlanBuilder pb(catalog);

    // 1. Equality: users.id = 42 -> (1 - 0) / 10000 = 0.0001
    auto eq_id = ScalarExpr::MakeEq(pb.Col("users.id"), ScalarExpr::MakeInt(42));
    EXPECT_NEAR(CardinalityEstimator::EstimateSelectivity(eq_id, catalog), 0.0001, 1e-9);

    // 2. Range with null_fraction: users.age < 25 -> (1 - 0.1) * (25 - 0) / 100 = 0.225
    auto lt_age = ScalarExpr::MakeComp(CompOp::kLt, pb.Col("users.age"), ScalarExpr::MakeInt(25));
    EXPECT_NEAR(CardinalityEstimator::EstimateSelectivity(lt_age, catalog), 0.225, 1e-9);

    // 3. Conjunctive AND: 0.0001 * 0.225 = 0.0000225
    auto and_pred = ScalarExpr::MakeAnd(eq_id, lt_age);
    EXPECT_NEAR(CardinalityEstimator::EstimateSelectivity(and_pred, catalog), 0.0000225, 1e-12);

    // 4. Disjunctive OR: s1 + s2 - s1*s2
    auto or_pred = ScalarExpr::MakeOr(eq_id, lt_age);
    EXPECT_NEAR(CardinalityEstimator::EstimateSelectivity(or_pred, catalog),
                0.0001 + 0.225 - 0.0000225, 1e-12);

    // 5. IS NULL / IS NOT NULL
    auto is_null = ScalarExpr::MakeIsNull(pb.Col("users.age"), false);
    auto is_not_null = ScalarExpr::MakeIsNull(pb.Col("users.age"), true);
    EXPECT_NEAR(CardinalityEstimator::EstimateSelectivity(is_null, catalog), 0.1, 1e-9);
    EXPECT_NEAR(CardinalityEstimator::EstimateSelectivity(is_not_null, catalog), 0.9, 1e-9);

    // 6. Out-of-bounds range clamping & minimum 1.0 row floor
    auto impossible_lt =
        ScalarExpr::MakeComp(CompOp::kLt, pb.Col("users.age"), ScalarExpr::MakeInt(-50));
    EXPECT_DOUBLE_EQ(CardinalityEstimator::EstimateSelectivity(impossible_lt, catalog), 0.0);
    EXPECT_DOUBLE_EQ(CardinalityEstimator::EstimateFilter(10000.0, impossible_lt, catalog), 1.0);
}

TEST(Cardinality, JoinEstimation) {
    Catalog catalog = CreateCostTestCatalog();
    PlanBuilder pb(catalog);

    // users (10k, id NDV=10k) ⋈ orders (100k, user_id NDV=5k)
    // Inner join: (10000 * 100000) / max(10000, 5000) = 100000
    auto join_cond = ScalarExpr::MakeEq(pb.Col("users.id"), pb.Col("orders.user_id"));
    Cardinality inner_rows = CardinalityEstimator::EstimateJoin(
        10000.0, 100000.0, join_cond, JoinType::kInner, catalog);
    EXPECT_NEAR(inner_rows, 100000.0, 1e-6);

    // Cross join (no condition): 10000 * 100000 = 1e9
    Cardinality cross_rows =
        CardinalityEstimator::EstimateJoin(10000.0, 100000.0, nullptr, JoinType::kInner, catalog);
    EXPECT_NEAR(cross_rows, 1e9, 1e-3);

    // Left join preserves at least left_rows
    Cardinality left_rows = CardinalityEstimator::EstimateJoin(
        200000.0, 100.0, join_cond, JoinType::kLeft, catalog);
    EXPECT_GE(left_rows, 200000.0);
}

TEST(CostModel, PhysicalOperatorRanking) {
    Catalog catalog = CreateCostTestCatalog();
    PlanBuilder pb(catalog);

    const TableDef* users = catalog.FindTable("users");
    const IndexDef* idx_users_id = catalog.FindIndex("idx_users_id");
    ASSERT_NE(users, nullptr);
    ASSERT_NE(idx_users_id, nullptr);

    // 1. Selective IndexScan vs SeqScan
    auto point_pred = ScalarExpr::MakeEq(pb.Col("users.id"), ScalarExpr::MakeInt(42));
    Cost seq_cost = CostModel::EstimateLocalCost(SeqScan{users->id}, 10000.0, {}, catalog);
    Cost idx_cost = CostModel::EstimateLocalCost(
        IndexScan{users->id, idx_users_id->id, point_pred}, 1.0, {}, catalog);
    EXPECT_LT(idx_cost, seq_cost);

    // 2. HashJoin vs NestedLoopJoin on large inputs
    auto join_cond = ScalarExpr::MakeEq(pb.Col("users.id"), pb.Col("orders.user_id"));
    Cost hj_cost = CostModel::EstimateLocalCost(
        HashJoin{JoinType::kInner, join_cond}, 100000.0, {10000.0, 100000.0}, catalog);
    Cost nlj_cost = CostModel::EstimateLocalCost(
        NestedLoopJoin{JoinType::kInner, join_cond}, 100000.0, {10000.0, 100000.0}, catalog);
    EXPECT_LT(hj_cost, nlj_cost);

    // 3. HashJoin prefers smaller table on the right (build side)
    Cost hj_small_right = CostModel::EstimateLocalCost(
        HashJoin{JoinType::kInner, join_cond}, 100000.0, {100000.0, 10000.0}, catalog);
    EXPECT_LT(hj_small_right, hj_cost);

    // 4. EnsureLogicalProperties integrates CardinalityEstimator
    Memo memo;
    auto plan = pb.Join(
        pb.Filter(pb.Scan("users"),
                  ScalarExpr::MakeEq(pb.Col("users.id"), ScalarExpr::MakeInt(42))),
        pb.Scan("orders"), join_cond);
    GroupId root_gid = memo.IngestPlan(plan);
    const LogicalProperties& root_props = EnsureLogicalProperties(memo, root_gid, catalog);
    EXPECT_NEAR(root_props.estimated_rows, 10.0, 1e-6);  // (1.0 * 100000.0) / 10000.0 = 10.0
}

}  // namespace
}  // namespace opt
