#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "opt/catalog/catalog.hpp"
#include "opt/catalog/catalog_loader.hpp"
#include "opt/ir/plan_builder.hpp"
#include "opt/memo/memo.hpp"
#include "opt/rules/implementation_rules.hpp"
#include "opt/rules/pattern.hpp"
#include "opt/rules/rule.hpp"
#include "opt/rules/transformation_rules.hpp"

namespace opt {
namespace {

Catalog CreateCliqueCatalog() {
    const std::string json = R"({
        "tables": [
            {
                "name": "A",
                "row_count": 1000,
                "columns": [
                    { "name": "id", "type": "INT64" },
                    { "name": "k_ab", "type": "INT64" },
                    { "name": "k_ac", "type": "INT64" },
                    { "name": "k_ad", "type": "INT64" },
                    { "name": "val", "type": "INT64" }
                ]
            },
            {
                "name": "B",
                "row_count": 2000,
                "columns": [
                    { "name": "id", "type": "INT64" },
                    { "name": "k_ab", "type": "INT64" },
                    { "name": "k_bc", "type": "INT64" },
                    { "name": "k_bd", "type": "INT64" },
                    { "name": "val", "type": "INT64" }
                ]
            },
            {
                "name": "C",
                "row_count": 3000,
                "columns": [
                    { "name": "id", "type": "INT64" },
                    { "name": "k_ac", "type": "INT64" },
                    { "name": "k_bc", "type": "INT64" },
                    { "name": "k_cd", "type": "INT64" },
                    { "name": "val", "type": "INT64" }
                ]
            },
            {
                "name": "D",
                "row_count": 4000,
                "columns": [
                    { "name": "id", "type": "INT64" },
                    { "name": "k_ad", "type": "INT64" },
                    { "name": "k_bd", "type": "INT64" },
                    { "name": "k_cd", "type": "INT64" },
                    { "name": "val", "type": "INT64" }
                ]
            }
        ]
    })";
    return CatalogLoader::LoadFromJsonString(json);
}

// Exhaustively applies a list of rules until a fixed point is reached (no new expressions added).
void ApplyRulesToFixedPoint(Memo& memo, const Catalog& catalog, const std::vector<const Rule*>& rules,
                            bool enable_bushy = true) {
    RuleContext ctx{memo, catalog, enable_bushy};
    bool changed = true;
    while (changed) {
        changed = false;
        std::vector<GroupId> groups = memo.GetCanonicalGroupIds();
        for (GroupId gid : groups) {
            // Snapshot logical_exprs because applying rules appends to groups
            std::vector<ExprId> exprs(memo.GetGroup(gid).logical_exprs.begin(),
                                      memo.GetGroup(gid).logical_exprs.end());
            for (ExprId eid : exprs) {
                if (memo.GetExpression(eid).is_deleted) continue;
                for (const Rule* rule : rules) {
                    uint32_t rule_id_u32 = static_cast<uint32_t>(rule->Id());
                    if (memo.GetExpression(eid).HasRuleFired(rule_id_u32)) {
                        continue;
                    }
                    auto bindings = PatternBinder::Bind(memo, eid, rule->GetPattern());
                    memo.GetExpressionMutable(eid).MarkRuleFired(rule_id_u32);
                    for (const auto& binding : bindings) {
                        if (rule->Check(binding, ctx)) {
                            auto results = rule->Apply(binding, ctx);
                            for (const auto& res : results) {
                                if (res.inserted_new) {
                                    changed = true;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

TEST(PatternBinder, MultiChoiceSubtreeExtraction) {
    Catalog catalog = CreateCliqueCatalog();
    PlanBuilder pb(catalog);
    Memo memo;

    GroupId ga = memo.IngestPlan(pb.Scan("A"));
    GroupId gb = memo.IngestPlan(pb.Scan("B"));
    GroupId gc = memo.IngestPlan(pb.Scan("C"));

    // G1 has 3 different LogicalJoin expressions and 1 LogicalFilter
    auto cond1 = ScalarExpr::MakeEq(pb.Col("A.k_ab"), pb.Col("B.k_ab"));
    auto cond2 = ScalarExpr::MakeEq(pb.Col("A.id"), pb.Col("B.id"));
    auto j1 = memo.InsertExpression(LogicalJoin{JoinType::kInner, cond1}, {ga, gb});
    GroupId g1 = j1.group_id;
    auto j2 = memo.InsertExpression(LogicalJoin{JoinType::kInner, cond1}, {gb, ga}, g1);
    auto j3 = memo.InsertExpression(LogicalJoin{JoinType::kInner, cond2}, {ga, gb}, g1);
    auto f1 = memo.InsertExpression(
        LogicalFilter{ScalarExpr::MakeEq(pb.Col("A.val"), ScalarExpr::MakeInt(1))}, {ga}, g1);

    auto root = memo.InsertExpression(
        LogicalJoin{JoinType::kInner, ScalarExpr::MakeEq(pb.Col("B.k_bc"), pb.Col("C.k_bc"))},
        {g1, gc});

    Pattern pat = Pattern::Node(
        PatternType::kLogicalJoin,
        {Pattern::Node(PatternType::kLogicalJoin, {Pattern::Any(), Pattern::Any()}),
         Pattern::Any()});

    auto bindings = PatternBinder::Bind(memo, root.expr_id, pat);
    ASSERT_EQ(bindings.size(), 3u);
    EXPECT_EQ(bindings[0].children[0].expr_id, j1.expr_id);
    EXPECT_EQ(bindings[1].children[0].expr_id, j2.expr_id);
    EXPECT_EQ(bindings[2].children[0].expr_id, j3.expr_id);
    (void)f1;
}

TEST(TransformationRules, JoinEnumerationCounts) {
    Catalog catalog = CreateCliqueCatalog();
    PlanBuilder pb(catalog);

    JoinCommutativityRule commute;
    JoinAssociativityRule assoc;
    std::vector<const Rule*> join_rules = {&commute, &assoc};

    // 1. 3-table clique join: (A ⋈ B) ⋈ C
    {
        Memo memo;
        auto ab = pb.Join(pb.Scan("A"), pb.Scan("B"),
                          ScalarExpr::MakeEq(pb.Col("A.k_ab"), pb.Col("B.k_ab")));
        auto abc_cond = ScalarExpr::MakeAnd(
            ScalarExpr::MakeEq(pb.Col("A.k_ac"), pb.Col("C.k_ac")),
            ScalarExpr::MakeEq(pb.Col("B.k_bc"), pb.Col("C.k_bc")));
        auto abc = pb.Join(ab, pb.Scan("C"), abc_cond);

        memo.IngestPlan(abc);
        ApplyRulesToFixedPoint(memo, catalog, join_rules, /*enable_bushy=*/true);

        // 2^3 - 1 = 7 groups; 3 scans + 12 joins = 15 logical expressions
        EXPECT_EQ(memo.ActiveCanonicalGroupCount(), 7u);
        EXPECT_EQ(memo.ActiveExpressionCount(), 15u);
    }

    // 2. 4-table clique join: ((A ⋈ B) ⋈ C) ⋈ D
    {
        Memo memo;
        auto ab = pb.Join(pb.Scan("A"), pb.Scan("B"),
                          ScalarExpr::MakeEq(pb.Col("A.k_ab"), pb.Col("B.k_ab")));
        auto abc_cond = ScalarExpr::MakeAnd(
            ScalarExpr::MakeEq(pb.Col("A.k_ac"), pb.Col("C.k_ac")),
            ScalarExpr::MakeEq(pb.Col("B.k_bc"), pb.Col("C.k_bc")));
        auto abc = pb.Join(ab, pb.Scan("C"), abc_cond);

        auto abcd_cond = ScalarExpr::MakeAnd(
            ScalarExpr::MakeEq(pb.Col("A.k_ad"), pb.Col("D.k_ad")),
            ScalarExpr::MakeAnd(ScalarExpr::MakeEq(pb.Col("B.k_bd"), pb.Col("D.k_bd")),
                                ScalarExpr::MakeEq(pb.Col("C.k_cd"), pb.Col("D.k_cd"))));
        auto abcd = pb.Join(abc, pb.Scan("D"), abcd_cond);

        memo.IngestPlan(abcd);
        ApplyRulesToFixedPoint(memo, catalog, join_rules, /*enable_bushy=*/true);

        // 2^4 - 1 = 15 groups; 4 scans + 50 joins = 54 logical expressions
        EXPECT_EQ(memo.ActiveCanonicalGroupCount(), 15u);
        EXPECT_EQ(memo.ActiveExpressionCount(), 54u);
    }
}

TEST(TransformationRules, LeftDeepFlagRestriction) {
    Catalog catalog = CreateCliqueCatalog();
    PlanBuilder pb(catalog);
    Memo memo;

    auto ab = pb.Join(pb.Scan("A"), pb.Scan("B"),
                      ScalarExpr::MakeEq(pb.Col("A.k_ab"), pb.Col("B.k_ab")));
    auto abc = pb.Join(ab, pb.Scan("C"), ScalarExpr::MakeEq(pb.Col("B.k_bc"), pb.Col("C.k_bc")));

    memo.IngestPlan(abc);

    JoinCommutativityRule commute;
    JoinAssociativityRule assoc;
    ApplyRulesToFixedPoint(memo, catalog, {&commute, &assoc}, /*enable_bushy=*/false);

    // Verify NO LogicalJoin has a right-child group containing a LogicalJoin
    for (GroupId gid : memo.GetCanonicalGroupIds()) {
        for (ExprId eid : memo.GetGroup(gid).logical_exprs) {
            const GroupExpression& expr = memo.GetExpression(eid);
            if (std::holds_alternative<LogicalJoin>(expr.op)) {
                GroupId right_gid = expr.child_groups[1];
                for (ExprId r_eid : memo.GetGroup(right_gid).logical_exprs) {
                    EXPECT_FALSE(std::holds_alternative<LogicalJoin>(memo.GetExpression(r_eid).op))
                        << "Right child of LogicalJoin should not be a multi-table join group";
                }
            }
        }
    }
}

TEST(TransformationRules, FilterPushdownCorrectness) {
    Catalog catalog = CreateCliqueCatalog();
    PlanBuilder pb(catalog);
    Memo memo;

    // Filter(A.val = 10 AND A.id = B.id, Join(A, B, A.k_ab = B.k_ab))
    auto join_ab = pb.Join(pb.Scan("A"), pb.Scan("B"),
                           ScalarExpr::MakeEq(pb.Col("A.k_ab"), pb.Col("B.k_ab")));
    auto filter_pred = ScalarExpr::MakeAnd(
        ScalarExpr::MakeEq(pb.Col("A.val"), ScalarExpr::MakeInt(10)),
        ScalarExpr::MakeEq(pb.Col("A.id"), pb.Col("B.id")));
    auto root_plan = pb.Filter(join_ab, filter_pred);

    GroupId root_gid = memo.IngestPlan(root_plan);

    FilterPushdownJoinRule push_join;
    ApplyRulesToFixedPoint(memo, catalog, {&push_join});

    // Root group should now contain a LogicalJoin whose left child has LogicalFilter(A.val = 10)
    // and whose join condition includes both A.k_ab = B.k_ab and A.id = B.id.
    const Group& root_group = memo.GetGroup(root_gid);
    bool found_pushed_join = false;
    for (ExprId eid : root_group.logical_exprs) {
        const GroupExpression& expr = memo.GetExpression(eid);
        if (const auto* join = std::get_if<LogicalJoin>(&expr.op)) {
            GroupId left_gid = expr.child_groups[0];
            bool left_has_filter = false;
            for (ExprId l_eid : memo.GetGroup(left_gid).logical_exprs) {
                if (std::holds_alternative<LogicalFilter>(memo.GetExpression(l_eid).op)) {
                    left_has_filter = true;
                }
            }
            if (left_has_filter && join->condition != nullptr) {
                found_pushed_join = true;
            }
        }
    }
    EXPECT_TRUE(found_pushed_join);
}

TEST(ImplementationRules, DefaultRuleSetProducesPhysicalOperators) {
    Catalog catalog = CreateCliqueCatalog();
    PlanBuilder pb(catalog);
    Memo memo;

    auto join_ab = pb.Join(pb.Scan("A"), pb.Scan("B"),
                           ScalarExpr::MakeEq(pb.Col("A.k_ab"), pb.Col("B.k_ab")));
    auto root_gid = memo.IngestPlan(join_ab);

    RuleSet rs = RuleSet::CreateDefault();
    ApplyRulesToFixedPoint(memo, catalog, rs.GetAllRules(), /*enable_bushy=*/true);

    // Root group should have HashJoin and NestedLoopJoin physical expressions
    const Group& root_group = memo.GetGroup(root_gid);
    bool has_hash_join = false;
    bool has_nlj = false;
    for (ExprId eid : root_group.physical_exprs) {
        const auto& op = memo.GetExpression(eid).op;
        if (std::holds_alternative<HashJoin>(op)) has_hash_join = true;
        if (std::holds_alternative<NestedLoopJoin>(op)) has_nlj = true;
    }
    EXPECT_TRUE(has_hash_join);
    EXPECT_TRUE(has_nlj);
}

}  // namespace
}  // namespace opt
