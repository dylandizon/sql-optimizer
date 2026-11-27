#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "opt/catalog/catalog.hpp"
#include "opt/memo/memo.hpp"
#include "opt/rules/pattern.hpp"

namespace opt {

enum class RuleId : uint32_t {
    // Transformation rules (Logical -> Logical)
    kJoinCommutativity = 0,
    kJoinAssociativity = 1,
    kFilterPushdownJoin = 2,
    kFilterPushdownProject = 3,
    kProjectionPushdown = 4,

    // Implementation rules (Logical -> Physical)
    kLogicalScanToSeqScan = 16,
    kLogicalFilterToFilter = 17,
    kLogicalProjectToProject = 18,
    kLogicalJoinToHashJoin = 19,
    kLogicalJoinToNLJ = 20,
    kLogicalAggToHashAgg = 21,
    kLogicalScanToIndexScan = 22,
    kLogicalJoinToSortMergeJoin = 23,
    kLogicalAggToStreamAgg = 24,
};

struct RuleContext {
    Memo& memo;
    const Catalog& catalog;
    bool enable_bushy{true};
};

class Rule {
public:
    virtual ~Rule() = default;

    virtual RuleId Id() const noexcept = 0;
    virtual std::string Name() const = 0;
    virtual bool IsTransformation() const noexcept = 0;
    virtual const Pattern& GetPattern() const = 0;

    virtual bool Check(const BoundNode& binding, const RuleContext& ctx) const {
        (void)binding;
        (void)ctx;
        return true;
    }

    virtual std::vector<InsertResult> Apply(const BoundNode& binding, RuleContext& ctx) const = 0;
};

class RuleSet {
public:
    RuleSet() = default;

    void AddRule(std::unique_ptr<Rule> rule);

    const std::vector<std::unique_ptr<Rule>>& GetTransformationRules() const noexcept {
        return transformation_rules_;
    }

    const std::vector<std::unique_ptr<Rule>>& GetImplementationRules() const noexcept {
        return implementation_rules_;
    }

    std::vector<const Rule*> GetAllRules() const;

    // Creates the default M2 RuleSet with all transformation and implementation rules.
    static RuleSet CreateDefault();

private:
    std::vector<std::unique_ptr<Rule>> transformation_rules_;
    std::vector<std::unique_ptr<Rule>> implementation_rules_;
};

}  // namespace opt
