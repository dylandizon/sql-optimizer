#pragma once

#include <string>

#include "opt/catalog/catalog.hpp"
#include "opt/memo/memo.hpp"

namespace opt {

class DotExporter {
public:
    // Renders the Memo AND/OR-DAG into a deterministic Graphviz DOT string.
    // Groups (OR-nodes) are rendered as subgraph clusters, and GroupExpressions (AND-nodes)
    // are rendered as nodes with directed edges to their canonical child Group clusters.
    static std::string ToDot(const Memo& memo, const Catalog* catalog = nullptr);
};

}  // namespace opt
