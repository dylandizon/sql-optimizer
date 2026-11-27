#pragma once

#include "opt/rules/rule.hpp"

namespace opt {

class LogicalScanToSeqScanRule : public Rule {
public:
    LogicalScanToSeqScanRule();
    RuleId Id() const noexcept override { return RuleId::kLogicalScanToSeqScan; }
    std::string Name() const override { return "LogicalScanToSeqScan"; }
    bool IsTransformation() const noexcept override { return false; }
    const Pattern& GetPattern() const override { return pattern_; }
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

class LogicalFilterToFilterRule : public Rule {
public:
    LogicalFilterToFilterRule();
    RuleId Id() const noexcept override { return RuleId::kLogicalFilterToFilter; }
    std::string Name() const override { return "LogicalFilterToFilter"; }
    bool IsTransformation() const noexcept override { return false; }
    const Pattern& GetPattern() const override { return pattern_; }
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

class LogicalProjectToProjectRule : public Rule {
public:
    LogicalProjectToProjectRule();
    RuleId Id() const noexcept override { return RuleId::kLogicalProjectToProject; }
    std::string Name() const override { return "LogicalProjectToProject"; }
    bool IsTransformation() const noexcept override { return false; }
    const Pattern& GetPattern() const override { return pattern_; }
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

class LogicalJoinToHashJoinRule : public Rule {
public:
    LogicalJoinToHashJoinRule();
    RuleId Id() const noexcept override { return RuleId::kLogicalJoinToHashJoin; }
    std::string Name() const override { return "LogicalJoinToHashJoin"; }
    bool IsTransformation() const noexcept override { return false; }
    const Pattern& GetPattern() const override { return pattern_; }
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

class LogicalJoinToNLJRule : public Rule {
public:
    LogicalJoinToNLJRule();
    RuleId Id() const noexcept override { return RuleId::kLogicalJoinToNLJ; }
    std::string Name() const override { return "LogicalJoinToNLJ"; }
    bool IsTransformation() const noexcept override { return false; }
    const Pattern& GetPattern() const override { return pattern_; }
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

class LogicalAggToHashAggRule : public Rule {
public:
    LogicalAggToHashAggRule();
    RuleId Id() const noexcept override { return RuleId::kLogicalAggToHashAgg; }
    std::string Name() const override { return "LogicalAggToHashAgg"; }
    bool IsTransformation() const noexcept override { return false; }
    const Pattern& GetPattern() const override { return pattern_; }
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

class LogicalScanToIndexScanRule : public Rule {
public:
    LogicalScanToIndexScanRule();
    RuleId Id() const noexcept override { return RuleId::kLogicalScanToIndexScan; }
    std::string Name() const override { return "LogicalScanToIndexScan"; }
    bool IsTransformation() const noexcept override { return false; }
    const Pattern& GetPattern() const override { return pattern_; }
    bool Check(const BoundNode& binding, const RuleContext& ctx) const override;
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

class LogicalJoinToSortMergeJoinRule : public Rule {
public:
    LogicalJoinToSortMergeJoinRule();
    RuleId Id() const noexcept override { return RuleId::kLogicalJoinToSortMergeJoin; }
    std::string Name() const override { return "LogicalJoinToSortMergeJoin"; }
    bool IsTransformation() const noexcept override { return false; }
    const Pattern& GetPattern() const override { return pattern_; }
    bool Check(const BoundNode& binding, const RuleContext& ctx) const override;
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

class LogicalAggToStreamAggRule : public Rule {
public:
    LogicalAggToStreamAggRule();
    RuleId Id() const noexcept override { return RuleId::kLogicalAggToStreamAgg; }
    std::string Name() const override { return "LogicalAggToStreamAgg"; }
    bool IsTransformation() const noexcept override { return false; }
    const Pattern& GetPattern() const override { return pattern_; }
    std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const override;

private:
    Pattern pattern_;
};

}  // namespace opt
