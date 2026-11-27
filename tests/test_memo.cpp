#include <gtest/gtest.h>

#include <string>

#include "opt/catalog/catalog.hpp"
#include "opt/catalog/catalog_loader.hpp"
#include "opt/ir/plan_builder.hpp"
#include "opt/memo/dot_exporter.hpp"
#include "opt/memo/memo.hpp"

namespace opt {
namespace {

Catalog CreateTestCatalog() {
    const std::string json = R"({
        "tables": [
            {
                "name": "A",
                "row_count": 1000,
                "columns": [
                    { "name": "id", "type": "INT64" },
                    { "name": "val", "type": "INT64" }
                ]
            },
            {
                "name": "B",
                "row_count": 2000,
                "columns": [
                    { "name": "id", "type": "INT64" },
                    { "name": "a_id", "type": "INT64" }
                ]
            },
            {
                "name": "C",
                "row_count": 5000,
                "columns": [
                    { "name": "id", "type": "INT64" },
                    { "name": "b_id", "type": "INT64" }
                ]
            }
        ]
    })";
    return CatalogLoader::LoadFromJsonString(json);
}

TEST(Memo, BottomUpIngestionAndDeduplication) {
    Catalog catalog = CreateTestCatalog();
    PlanBuilder builder(catalog);

    // Build first 3-table join AST: (A ⋈ B) ⋈ C
    auto build_join_tree = [&](bool reverse_eq_operands) {
        auto scan_a = builder.Scan("A");
        auto scan_b = builder.Scan("B");
        auto scan_c = builder.Scan("C");

        auto ab_cond = reverse_eq_operands
                           ? ScalarExpr::MakeEq(builder.Col("B.a_id"), builder.Col("A.id"))
                           : ScalarExpr::MakeEq(builder.Col("A.id"), builder.Col("B.a_id"));
        auto join_ab = builder.Join(scan_a, scan_b, ab_cond);

        auto bc_cond = reverse_eq_operands
                           ? ScalarExpr::MakeEq(builder.Col("C.b_id"), builder.Col("B.id"))
                           : ScalarExpr::MakeEq(builder.Col("B.id"), builder.Col("C.b_id"));
        return builder.Join(join_ab, scan_c, bc_cond);
    };

    Memo memo;
    GroupId root1 = memo.IngestPlan(build_join_tree(false));
    EXPECT_EQ(memo.ActiveCanonicalGroupCount(), 5u);  // G(A), G(B), G(A⋈B), G(C), G((A⋈B)⋈C)
    EXPECT_EQ(memo.ActiveExpressionCount(), 5u);

    // Ingesting an equivalent 3-table join AST (even with reversed equality operands B.a_id = A.id)
    // must hash-cons to the exact same root GroupId and allocate zero new groups or expressions.
    GroupId root2 = memo.IngestPlan(build_join_tree(true));
    EXPECT_EQ(root1, root2);
    EXPECT_EQ(memo.ActiveCanonicalGroupCount(), 5u);
    EXPECT_EQ(memo.ActiveExpressionCount(), 5u);
    EXPECT_EQ(memo.TotalGroupsCreated(), 5u);
    EXPECT_EQ(memo.TotalExpressionsCreated(), 5u);
}

TEST(Memo, UnionFindGroupMergeCascades) {
    Catalog catalog = CreateTestCatalog();
    PlanBuilder builder(catalog);
    Memo memo;

    // Create two distinct leaf groups G0 (Scan A) and G1 (Scan B)
    GroupId g_leaf1 = memo.IngestPlan(builder.Scan("A"));
    GroupId g_leaf2 = memo.IngestPlan(builder.Scan("B"));
    ASSERT_NE(g_leaf1, g_leaf2);

    // Create identical Filter(A.val = 42) expressions on top of G0 and G1 in separate groups G2 and G3
    auto pred = ScalarExpr::MakeEq(builder.Col("A.val"), ScalarExpr::MakeInt(42));
    InsertResult f1 = memo.InsertExpression(LogicalFilter{pred}, {g_leaf1});
    InsertResult f2 = memo.InsertExpression(LogicalFilter{pred}, {g_leaf2});
    ASSERT_NE(f1.group_id, f2.group_id);

    // Create Project([A.id]) on top of f1.group_id (in G4) and f2.group_id (in G5)
    std::vector<ColumnId> proj_cols = {builder.ColId("A.id")};
    InsertResult p1 = memo.InsertExpression(LogicalProject{proj_cols}, {f1.group_id});
    InsertResult p2 = memo.InsertExpression(LogicalProject{proj_cols}, {f2.group_id});
    ASSERT_NE(p1.group_id, p2.group_id);

    EXPECT_EQ(memo.ActiveCanonicalGroupCount(), 6u);
    EXPECT_EQ(memo.ActiveExpressionCount(), 6u);

    // Now merge g_leaf1 and g_leaf2.
    // This should cascade:
    // 1. g_leaf1 and g_leaf2 unify
    // 2. Filter(pred, g_leaf1) and Filter(pred, g_leaf2) now have identical canonical keys -> deduplicate & merge f1.group_id and f2.group_id
    // 3. Project(proj_cols, f1.group_id) and Project(proj_cols, f2.group_id) now have identical canonical keys -> deduplicate & merge p1.group_id and p2.group_id
    GroupId merged_leaf = memo.MergeGroups(g_leaf1, g_leaf2);
    EXPECT_EQ(memo.ResolveGroupId(g_leaf1), merged_leaf);
    EXPECT_EQ(memo.ResolveGroupId(g_leaf2), merged_leaf);
    EXPECT_EQ(memo.ResolveGroupId(f1.group_id), memo.ResolveGroupId(f2.group_id));
    EXPECT_EQ(memo.ResolveGroupId(p1.group_id), memo.ResolveGroupId(p2.group_id));

    // Only 3 canonical groups and 4 active expressions (2 scans in leaf group + 1 filter + 1 project) remain!
    EXPECT_EQ(memo.ActiveCanonicalGroupCount(), 3u);
    EXPECT_EQ(memo.ActiveExpressionCount(), 4u);
}

TEST(Memo, DotExportDeterministic) {
    Catalog catalog = CreateTestCatalog();
    PlanBuilder builder(catalog);
    Memo memo;

    auto scan_a = builder.Scan("A");
    auto scan_b = builder.Scan("B");
    auto cond = ScalarExpr::MakeEq(builder.Col("A.id"), builder.Col("B.a_id"));
    auto join_ab = builder.Join(scan_a, scan_b, cond);

    GroupId root = memo.IngestPlan(join_ab);
    // Also insert a physical HashJoin into the root group and mark it as winner
    const Group& root_group = memo.GetGroup(root);
    ASSERT_EQ(root_group.logical_exprs.size(), 1u);
    const GroupExpression& logical_join_expr = memo.GetExpression(root_group.logical_exprs[0]);

    InsertResult phys_join =
        memo.InsertExpression(HashJoin{JoinType::kInner, cond}, logical_join_expr.child_groups, root);
    memo.GetGroupMutable(root).winners[PropertySet::Empty()] = Winner{phys_join.expr_id, 123.45};

    std::string dot1 = DotExporter::ToDot(memo, &catalog);
    std::string dot2 = DotExporter::ToDot(memo, &catalog);

    EXPECT_EQ(dot1, dot2);
    EXPECT_NE(dot1.find("digraph Memo"), std::string::npos);
    EXPECT_NE(dot1.find("subgraph cluster_G"), std::string::npos);
    EXPECT_NE(dot1.find("LogicalJoin[INNER, (A.id = B.a_id)]"), std::string::npos);
    EXPECT_NE(dot1.find("HashJoin[INNER, (A.id = B.a_id)] [WINNER cost=123.45]"),
              std::string::npos);
}

}  // namespace
}  // namespace opt
