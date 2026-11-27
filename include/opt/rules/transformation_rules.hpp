#pragma once

#include "opt/rules/rule.hpp"

namespace opt {

// A ⋈ B -> B ⋈ A (Inner Join only)
class JoinCommutativityRule : public Rule {
public:
    JoinCommutativityRule();

    RuleId Id() const noexcept override { return RuleId::kJoinCommutativity; }
    std::string Name() const override { return "JoinCommutativity"; }
    bool IsTransformation() const noexcept override { return true; }
    const Pattern& GetPattern() const override { return pattern_; }

    bool Check(const BoundNode& binding, const RuleContext& ctx) const override;
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

// (A ⋈ B) ⋈ C -> A ⋈ (B ⋈ C) (Inner Join only, disabled when enable_bushy == false)
class JoinAssociativityRule : public Rule {
public:
    JoinAssociativityRule();

    RuleId Id() const noexcept override { return RuleId::kJoinAssociativity; }
    std::string Name() const override { return "JoinAssociativity"; }
    bool IsTransformation() const noexcept override { return true; }
    const Pattern& GetPattern() const override { return pattern_; }

    bool Check(const BoundNode& binding, const RuleContext& ctx) const override;
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

// Filter(p, Join(L, R)) -> Join'(Filter(pL, L), Filter(pR, R))
class FilterPushdownJoinRule : public Rule {
public:
    FilterPushdownJoinRule();

    RuleId Id() const noexcept override { return RuleId::kFilterPushdownJoin; }
    std::string Name() const override { return "FilterPushdownJoin"; }
    bool IsTransformation() const noexcept override { return true; }
    const Pattern& GetPattern() const override { return pattern_; }

    bool Check(const BoundNode& binding, const RuleContext& ctx) const override;
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

// Filter(p, Project(cols, Child)) -> Project(cols, Filter(p, Child))
class FilterPushdownProjectRule : public Rule {
public:
    FilterPushdownProjectRule();

    RuleId Id() const noexcept override { return RuleId::kFilterPushdownProject; }
    std::string Name() const override { return "FilterPushdownProject"; }
    bool IsTransformation() const noexcept override { return true; }
    const Pattern& GetPattern() const override { return pattern_; }

    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

// Prunes redundant Project(cols, Project(inner_cols, Child)) -> Project(cols, Child)
class ProjectionPushdownRule : public Rule {
public:
    ProjectionPushdownRule();

    RuleId Id() const noexcept override { return RuleId::kProjectionPushdown; }
    std::string Name() const override { return "ProjectionPushdown"; }
    bool IsTransformation() const noexcept override { return true; }
    const Pattern& GetPattern() const override { return pattern_; }

    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

}  // namespace opt
