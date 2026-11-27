#pragma once

#include <filesystem>
#include <string>

#include "opt/catalog/catalog.hpp"
#include "opt/ir/plan_node.hpp"
#include "opt/properties/physical_props.hpp"

namespace opt {

struct LoadedQuery {
    LogicalPlanNodePtr plan;
    PropertySet required_props;
};

class PlanLoader {
public:
    static LoadedQuery LoadFromJsonString(const std::string& json_str, const Catalog& catalog);
    static LoadedQuery LoadFromFile(const std::filesystem::path& file_path, const Catalog& catalog);
};

}  // namespace opt
