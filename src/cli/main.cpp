#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

#include "opt/catalog/catalog_loader.hpp"
#include "opt/ir/operators.hpp"
#include "opt/ir/plan_loader.hpp"
#include "opt/memo/dot_exporter.hpp"
#include "opt/optimizer/optimizer.hpp"

namespace {

void PrintPhysicalPlan(const opt::PhysicalPlanNodePtr& node, const opt::Catalog& catalog,
                       int indent = 0) {
    if (!node) return;
    opt::Operator op = std::visit([](const auto& p) -> opt::Operator { return p; }, node->op);
    std::cout << std::string(static_cast<size_t>(indent * 2), ' ')
              << opt::OperatorToString(op, &catalog) << "  [cost=" << std::fixed
              << std::setprecision(2) << node->cost << ", rows=" << std::setprecision(1)
              << node->estimated_rows << ", group=G" << node->group_id.value << "]\n";
    for (const auto& child : node->children) {
        PrintPhysicalPlan(child, catalog, indent + 1);
    }
}

void PrintUsage() {
    std::cout << "Usage: opt-cli --catalog <file.json> --query <file.json> [options]\n"
              << "Options:\n"
              << "  --dot <out.dot>   Write Memo Graphviz DOT graph to file\n"
              << "  --left-deep       Restrict join enumeration to left-deep trees\n"
              << "  --no-prune        Disable Cascades branch-and-bound pruning\n"
              << "  --help            Show this help message\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::string catalog_path;
    std::string query_path;
    std::string dot_path;
    opt::OptimizerConfig config{};

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--catalog" && i + 1 < argc) {
            catalog_path = argv[++i];
        } else if (arg == "--query" && i + 1 < argc) {
            query_path = argv[++i];
        } else if (arg == "--dot" && i + 1 < argc) {
            dot_path = argv[++i];
        } else if (arg == "--left-deep") {
            config.enable_bushy = false;
        } else if (arg == "--no-prune") {
            config.enable_pruning = false;
        } else if (arg == "--help" || arg == "-h") {
            PrintUsage();
            return 0;
        } else {
            std::cerr << "Unknown or incomplete argument: " << arg << "\n";
            PrintUsage();
            return 1;
        }
    }

    if (catalog_path.empty() || query_path.empty()) {
        std::cerr << "Error: --catalog and --query are required.\n";
        PrintUsage();
        return 1;
    }

    try {
        opt::Catalog catalog = opt::CatalogLoader::LoadFromFile(catalog_path);
        opt::LoadedQuery query = opt::PlanLoader::LoadFromFile(query_path, catalog);

        opt::Optimizer optimizer(catalog, config);
        opt::OptimizeResult res = optimizer.Optimize(query.plan, query.required_props);

        std::cout << "=== Optimal Physical Plan ===\n";
        PrintPhysicalPlan(res.best_plan, catalog);

        std::cout << "\n=== Telemetry ===\n"
                  << "  Total Cost:            " << std::fixed << std::setprecision(2)
                  << res.total_cost << "\n"
                  << "  Elapsed Time (ms):     " << std::setprecision(3)
                  << res.telemetry.elapsed_ms << "\n"
                  << "  Groups Created:        " << res.telemetry.groups_created << "\n"
                  << "  Expressions Created:   " << res.telemetry.expressions_created << "\n"
                  << "  Tasks Executed:        " << res.telemetry.tasks_executed << "\n"
                  << "  Rules Fired:           " << res.telemetry.rules_fired << "\n"
                  << "  OptimizeInputs Calls:  " << res.telemetry.optimize_inputs_calls << "\n"
                  << "  Branches Pruned:       " << res.telemetry.branches_pruned << "\n";

        if (!dot_path.empty()) {
            std::ofstream dot_out(dot_path);
            if (!dot_out.is_open()) {
                std::cerr << "Failed to open DOT output file: " << dot_path << "\n";
                return 1;
            }
            dot_out << opt::DotExporter::ToDot(optimizer.GetMemo(), &catalog);
            std::cout << "\nWrote Memo DOT graph to: " << dot_path << "\n";
        }
    } catch (const std::exception& ex) {
        std::cerr << "Optimization failed: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}
