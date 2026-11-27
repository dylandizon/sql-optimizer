#include <benchmark/benchmark.h>

#include <sstream>
#include <string>
#include <vector>

#include "opt/catalog/catalog.hpp"
#include "opt/ir/plan_builder.hpp"
#include "opt/optimizer/optimizer.hpp"

namespace opt {
namespace {

Catalog CreateNTableCatalog(int n, bool clique_edges) {
    Catalog catalog;
    std::vector<TableId> tables;
    for (int i = 0; i < n; ++i) {
        std::string tname = "T" + std::to_string(i);
        uint64_t rows = 1000ULL * static_cast<uint64_t>(i + 1) * static_cast<uint64_t>(i + 1);
        TableId tid = catalog.AddTable(tname, rows);
        catalog.AddColumn(tid, "id", DataType::kInt64, ColumnStats{rows, 1.0, double(rows), 0.0});
        for (int j = 0; j < n; ++j) {
            if (i == j) continue;
            if (clique_edges || std::abs(i - j) == 1 || i == 0 || j == 0) {
                std::string cname = "k_" + std::to_string(std::min(i, j)) + "_" +
                                    std::to_string(std::max(i, j));
                catalog.AddColumn(tid, cname, DataType::kInt64,
                                  ColumnStats{std::max<uint64_t>(10, rows / 10), 1.0, 1000.0, 0.0});
            }
        }
        tables.push_back(tid);
    }
    return catalog;
}

LogicalPlanNodePtr BuildJoinQuery(const Catalog& catalog, int n, bool star_topology) {
    PlanBuilder pb(catalog);
    LogicalPlanNodePtr root = pb.Scan("T0");
    for (int i = 1; i < n; ++i) {
        int partner = star_topology ? 0 : (i - 1);
        std::string key_col =
            "k_" + std::to_string(std::min(partner, i)) + "_" + std::to_string(std::max(partner, i));
        auto cond = ScalarExpr::MakeEq(pb.Col("T" + std::to_string(partner) + "." + key_col),
                                       pb.Col("T" + std::to_string(i) + "." + key_col));
        root = pb.Join(root, pb.Scan("T" + std::to_string(i)), cond);
    }
    return root;
}

static void BM_ChainJoin(benchmark::State& state) {
    int n = static_cast<int>(state.range(0));
    bool enable_bushy = state.range(1) != 0;
    bool enable_pruning = state.range(2) != 0;

    Catalog catalog = CreateNTableCatalog(n, /*clique_edges=*/false);
    LogicalPlanNodePtr query = BuildJoinQuery(catalog, n, /*star_topology=*/false);
    Optimizer optimizer(catalog, OptimizerConfig{enable_bushy, enable_pruning});

    for (auto _ : state) {
        OptimizeResult res = optimizer.Optimize(query);
        benchmark::DoNotOptimize(res.total_cost);
    }
}

static void BM_StarJoin(benchmark::State& state) {
    int n = static_cast<int>(state.range(0));
    bool enable_bushy = state.range(1) != 0;
    bool enable_pruning = state.range(2) != 0;

    Catalog catalog = CreateNTableCatalog(n, /*clique_edges=*/false);
    LogicalPlanNodePtr query = BuildJoinQuery(catalog, n, /*star_topology=*/true);
    Optimizer optimizer(catalog, OptimizerConfig{enable_bushy, enable_pruning});

    for (auto _ : state) {
        OptimizeResult res = optimizer.Optimize(query);
        benchmark::DoNotOptimize(res.total_cost);
    }
}

// Args: {num_tables, enable_bushy, enable_pruning}
BENCHMARK(BM_ChainJoin)
    ->Args({4, 1, 1})
    ->Args({5, 1, 1})
    ->Args({6, 1, 1})
    ->Args({6, 0, 1})
    ->Args({6, 1, 0})
    ->Unit(benchmark::kMillisecond);

BENCHMARK(BM_StarJoin)
    ->Args({4, 1, 1})
    ->Args({5, 1, 1})
    ->Args({6, 1, 1})
    ->Args({6, 0, 1})
    ->Unit(benchmark::kMillisecond);

}  // namespace
}  // namespace opt

BENCHMARK_MAIN();
