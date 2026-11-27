# Cost-Based SQL Query Optimization Engine (`libopt` + `opt-cli`)

A standalone, cost-based SQL query optimizer written in modern C++20 using a **Volcano / Cascades** architecture (AND/OR-DAG `Memo` + top-down branch-and-bound search).

For product requirements and the full milestone roadmap, see [docs/PRD.md](docs/PRD.md) and [docs/Milestones.md](docs/Milestones.md).

---

## Architecture Highlights

- **Closed-Variant IR (`std::variant` + `std::visit`):** Zero virtual inheritance for relational operators:
  - **Logical:** `LogicalScan`, `LogicalFilter`, `LogicalProject`, `LogicalJoin` (`INNER`, `LEFT`), `LogicalAggregate`
  - **Physical:** `SeqScan`, `IndexScan`, `Filter`, `Project`, `HashJoin`, `SortMergeJoin`, `NestedLoopJoin`, `HashAggregate`, `StreamAggregate`, `Sort`
- **AND/OR-DAG Memo (`Memo`):** Hash-consing deduplication, canonicalized associative/commutative scalar predicates (`ScalarExpr::Normalize`), Union-Find `MergeGroups` with cascading parent re-hashing, and deterministic Graphviz `.dot` export (`DotExporter::ToDot`).
- **Cascades Search Engine (`Optimizer`):** Explicit heap-allocated LIFO task stack (`OptimizeGroupTask`, `ExploreGroupTask`, `OptimizeExprTask`, `ExploreExprTask`, `ApplyRuleTask`, `OptimizeInputsTask`) with branch-and-bound pruning, `failed_bounds` tracking, and deterministic `(cost, expr_id)` tie-breaking.
- **Physical Properties & Enforcers (`PropertySet`):** `SortOrder` prefix satisfaction, property-aware rules (`IndexScan`, `SortMergeJoin`, `StreamAggregate`), and loop-safe `Sort` enforcer injection.
- **Arena Memory Model (`OptimizationContext`):** Per-run `std::pmr::monotonic_buffer_resource` (2 MB initial buffer) backing `Memo`, `Group`, and the Cascades task stack.

---

## Building & Running Tests

### Debug + Sanitizers (ASan & UBSan)

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DOPT_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

All 21 unit and property tests (`tests/`) pass under AddressSanitizer and UndefinedBehaviorSanitizer with zero leaks or warnings.

### Release (`-O3`) & Benchmarks

```bash
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPT_ENABLE_SANITIZERS=OFF
cmake --build build-release --target opt_benchmarks opt-cli
./build-release/benchmarks/opt_benchmarks
```

---

## CLI Quickstart (`opt-cli`)

Sample catalog and query files are provided in `examples/catalog.json` and `examples/query.json`:

```bash
./build/opt-cli --catalog examples/catalog.json --query examples/query.json --dot build/example.dot
```

### CLI Options
- `--catalog <file.json>` — Path to JSON catalog (tables, columns, stats, B-Tree indexes)
- `--query <file.json>` — Path to JSON logical query plan (and optional `order_by`)
- `--dot <out.dot>` — Export the final `Memo` AND/OR-DAG to Graphviz DOT format
- `--left-deep` — Restrict join enumeration to left-deep trees (full bushy by default)
- `--no-prune` — Disable Cascades branch-and-bound pruning

---

## Benchmark Results (Release `-O3`, Single-Core)

Measured via Google Benchmark (`benchmarks/bench_join_enumeration.cpp`) on an 8-core x86_64 host:

| Benchmark | Topology | Bushy | Pruning | Latency |
| :--- | :--- | :---: | :---: | ---: |
| `BM_ChainJoin/4/1/1` | 4-table chain | Yes | Yes | 0.458 ms |
| `BM_ChainJoin/5/1/1` | 5-table chain | Yes | Yes | 0.727 ms |
| `BM_ChainJoin/6/1/1` | 6-table chain | Yes | Yes | **1.19 ms** |
| `BM_ChainJoin/6/0/1` | 6-table chain | No (left-deep) | Yes | 0.124 ms |
| `BM_StarJoin/4/1/1` | 4-table star | Yes | Yes | 0.626 ms |
| `BM_StarJoin/5/1/1` | 5-table star | Yes | Yes | 2.07 ms |
| `BM_StarJoin/6/1/1` | 6-table star | Yes | Yes | **4.72 ms** |
| `BM_StarJoin/6/0/1` | 6-table star | No (left-deep) | Yes | 0.133 ms |
