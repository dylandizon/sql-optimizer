#include "opt/properties/physical_props.hpp"

#include <sstream>

namespace opt {

bool PropertySet::Satisfies(const PropertySet& required) const noexcept {
    if (required.sort_order.empty()) {
        return true;
    }
    if (sort_order.size() < required.sort_order.size()) {
        return false;
    }
    for (size_t i = 0; i < required.sort_order.size(); ++i) {
        if (sort_order[i] != required.sort_order[i]) {
            return false;
        }
    }
    return true;
}

std::string PropertySet::ToString(const Catalog* catalog) const {
    if (sort_order.empty()) {
        return "()";
    }
    std::ostringstream oss;
    oss << "(";
    for (size_t i = 0; i < sort_order.size(); ++i) {
        if (i > 0) oss << ", ";
        if (catalog) {
            try {
                oss << catalog->GetQualifiedColumnName(sort_order[i].column_id);
            } catch (...) {
                oss << "col#" << sort_order[i].column_id.value;
            }
        } else {
            oss << "col#" << sort_order[i].column_id.value;
        }
        oss << (sort_order[i].direction == SortDirection::kAsc ? " ASC" : " DESC");
    }
    oss << ")";
    return oss.str();
}

}  // namespace opt
