#pragma once

#include "opt/catalog/catalog.hpp"
#include "opt/memo/memo.hpp"

namespace opt {

// Derives and caches LogicalProperties (output_columns) for the given GroupId
// if not already present. Uses the group's first logical expression and recursively
// ensures child groups have their LogicalProperties derived.
const LogicalProperties& EnsureLogicalProperties(Memo& memo, GroupId group_id,
                                                 const Catalog& catalog);

}  // namespace opt
