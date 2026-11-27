#include "opt/memo/dot_exporter.hpp"

#include <iomanip>
#include <sstream>

namespace opt {

namespace {

std::string EscapeDotLabel(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '"' || c == '\\') {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

}  // namespace

std::string DotExporter::ToDot(const Memo& memo, const Catalog* catalog) {
    std::ostringstream oss;
    oss << "digraph Memo {\n";
    oss << "  rankdir=TB;\n";
    oss << "  compound=true;\n";
    oss << "  node [fontname=\"Helvetica\", fontsize=10];\n";
    oss << "  edge [fontname=\"Helvetica\", fontsize=9];\n\n";

    std::vector<GroupId> canonical_groups = memo.GetCanonicalGroupIds();

    // 1. Render each canonical Group as a subgraph cluster
    for (GroupId gid : canonical_groups) {
        const Group& group = memo.GetGroup(gid);
        oss << "  subgraph cluster_G" << gid.value << " {\n";
        oss << "    label=\"Group G" << gid.value;
        if (group.logical_props.has_value()) {
            oss << " (rows=" << std::fixed << std::setprecision(1)
                << group.logical_props->estimated_rows << ")";
        }
        oss << "\";\n";
        oss << "    style=\"rounded,filled\";\n";
        oss << "    color=\"#4A90E2\";\n";
        oss << "    fillcolor=\"#F4F8FB\";\n";

        // Invisible anchor node for edges targeting this Group cluster
        oss << "    G" << gid.value
            << "_anchor [label=\"\", shape=point, width=0.01, height=0.01, style=invis];\n";

        for (ExprId eid : group.logical_exprs) {
            const GroupExpression& expr = memo.GetExpression(eid);
            if (expr.is_deleted) continue;
            std::string label =
                "E" + std::to_string(eid.value) + ": " + OperatorToString(expr.op, catalog);
            oss << "    E" << eid.value << " [label=\"" << EscapeDotLabel(label)
                << "\", shape=box, style=\"filled\", fillcolor=\"#FFFFFF\"];\n";
        }

        for (ExprId eid : group.physical_exprs) {
            const GroupExpression& expr = memo.GetExpression(eid);
            if (expr.is_deleted) continue;
            bool is_winner = group.best_unconstrained_winner.has_value() &&
                             group.best_unconstrained_winner->expr_id == eid;
            std::string label =
                "E" + std::to_string(eid.value) + ": " + OperatorToString(expr.op, catalog);
            if (is_winner) {
                std::ostringstream cost_ss;
                cost_ss << std::fixed << std::setprecision(2)
                        << group.best_unconstrained_winner->cost;
                label += " [WINNER cost=" + cost_ss.str() + "]";
            }
            oss << "    E" << eid.value << " [label=\"" << EscapeDotLabel(label)
                << "\", shape=box, style=\"rounded,filled\", fillcolor=\""
                << (is_winner ? "#D4EDDA" : "#FFF3CD") << "\"";
            if (is_winner) {
                oss << ", color=\"#28A745\", penwidth=2.0";
            }
            oss << "];\n";
        }

        oss << "  }\n\n";
    }

    // 2. Render directed edges from each active GroupExpression to its child Group clusters
    for (GroupId gid : canonical_groups) {
        const Group& group = memo.GetGroup(gid);
        auto emit_edges = [&](const std::vector<ExprId>& expr_ids) {
            for (ExprId eid : expr_ids) {
                const GroupExpression& expr = memo.GetExpression(eid);
                if (expr.is_deleted) continue;
                for (size_t child_idx = 0; child_idx < expr.child_groups.size(); ++child_idx) {
                    GroupId child_gid = memo.ResolveGroupId(expr.child_groups[child_idx]);
                    const Group& child_group = memo.GetGroup(child_gid);

                    // Target the first expression in the child group if one exists, otherwise the anchor
                    std::string target_node = "G" + std::to_string(child_gid.value) + "_anchor";
                    if (!child_group.logical_exprs.empty()) {
                        target_node = "E" + std::to_string(child_group.logical_exprs.front().value);
                    } else if (!child_group.physical_exprs.empty()) {
                        target_node =
                            "E" + std::to_string(child_group.physical_exprs.front().value);
                    }

                    oss << "  E" << eid.value << " -> " << target_node << " [lhead=cluster_G"
                        << child_gid.value << ", label=\"c" << child_idx << "\"];\n";
                }
            }
        };
        emit_edges(group.logical_exprs);
        emit_edges(group.physical_exprs);
    }

    oss << "}\n";
    return oss.str();
}

}  // namespace opt
