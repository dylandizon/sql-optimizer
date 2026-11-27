#include "opt/rules/rule.hpp"

#include "opt/rules/implementation_rules.hpp"
#include "opt/rules/transformation_rules.hpp"

namespace opt {

void RuleSet::AddRule(std::unique_ptr<Rule> rule) {
    if (!rule) return;
    if (rule->IsTransformation()) {
        transformation_rules_.push_back(std::move(rule));
    } else {
        implementation_rules_.push_back(std::move(rule));
    }
}

std::vector<const Rule*> RuleSet::GetAllRules() const {
    std::vector<const Rule*> all;
    all.reserve(transformation_rules_.size() + implementation_rules_.size());
    for (const auto& r : transformation_rules_) {
        all.push_back(r.get());
    }
    for (const auto& r : implementation_rules_) {
        all.push_back(r.get());
    }
    return all;
}

RuleSet RuleSet::CreateDefault() {
    RuleSet rs;
    rs.AddRule(std::make_unique<JoinCommutativityRule>());
    rs.AddRule(std::make_unique<JoinAssociativityRule>());
    rs.AddRule(std::make_unique<FilterPushdownJoinRule>());
    rs.AddRule(std::make_unique<FilterPushdownProjectRule>());
    rs.AddRule(std::make_unique<ProjectionPushdownRule>());

    rs.AddRule(std::make_unique<LogicalScanToSeqScanRule>());
    rs.AddRule(std::make_unique<LogicalScanToIndexScanRule>());
    rs.AddRule(std::make_unique<LogicalFilterToFilterRule>());
    rs.AddRule(std::make_unique<LogicalProjectToProjectRule>());
    rs.AddRule(std::make_unique<LogicalJoinToHashJoinRule>());
    rs.AddRule(std::make_unique<LogicalJoinToSortMergeJoinRule>());
    rs.AddRule(std::make_unique<LogicalJoinToNLJRule>());
    rs.AddRule(std::make_unique<LogicalAggToHashAggRule>());
    rs.AddRule(std::make_unique<LogicalAggToStreamAggRule>());
    return rs;
}

}  // namespace opt
