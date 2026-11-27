# Engineering Roadmap & Milestones: AND/OR-Tree SQL Query Optimization Engine (`libopt` + `opt-cli`)

This document defines the repository layout and the milestone-by-milestone engineering plan (M1 through M5) for building the Volcano/Cascades SQL Query Optimization Engine specified in [PRD.md](./PRD.md).

---

## 1. Core Architectural Constraints

- **Language & Build:** C++20/23, CMake + Ninja, GoogleTest, Google Benchmark, clean under ASan/UBSan.
- **Memory Model:** Arena allocation (`std::pmr::monotonic_buffer_resource`) scoped per optimization run. Reference Memo nodes by strong integer IDs (`GroupId`, `ExprId`, `ColumnId`, `TableId`, `IndexId`), never raw pointers across reallocations.
- **Operators:** Closed `std::variant` + `std::visit` (no virtual inheritance) for:
  - **Logical Operators:** `LogicalScan`, `LogicalFilter`, `LogicalProject`, `LogicalJoin`, `LogicalAggregate`
  - **Physical Operators:** `SeqScan`, `IndexScan`, `Filter`, `Project`, `HashJoin`, `SortMergeJoin`, `NestedLoopJoin`, `HashAggregate`, `StreamAggregate`, `Sort`
- **Memo (AND/OR-DAG):** Hash-consing deduplication, deterministic insertion-ordered expression lists, Union-Find indirection for group merging, and Graphviz `.dot` export.
- **Search Engine:** Explicit heap-allocated Cascades task stack (`OptimizeGroup`, `ExploreGroup`, `OptimizeExpr`, `ExploreExpr`, `ApplyRule`, `OptimizeInputs`) with branch-and-bound pruning, `failed_bounds` tracking, and `SortOrder` physical property enforcement.
- **Join Enumeration:** Full bushy by default, with a configurable flag to restrict to left-deep trees.
- **Determinism:** Bit-for-bit deterministic output (ordered maps/vectors for iteration, `(cost, expr_id)` tie-breaking).

---

## 2. Proposed Repository & Directory Structure

```text
sql-optimizer/
├── CMakeLists.txt                     # Root build config (C++20/23, FetchContent for GTest/GBench/nlohmann_json)
├── cmake/
│   ├── CompilerWarnings.cmake         # Strict flags (-Wall -Wextra -Wpedantic -Werror / MSVC /W4)
│   └── Sanitizers.cmake               # ASan + UBSan configuration options (OPT_ENABLE_SANITIZERS)
├── docs/
│   ├── PRD.md                         # Product Requirements Document
│   └── Milestones.md                  # Engineering Roadmap & Milestone Breakdown
├── include/
│   └── opt/
│       ├── common/
│       │   ├── types.hpp              # Strong IDs (GroupId, ExprId, TableId, ColumnId, IndexId), Cost, RuleMask
│       │   ├── hash.hpp               # Deterministic hash_combine & canonical hashing utilities
│       │   └── arena.hpp              # OptimizationContext wrapping std::pmr::monotonic_buffer_resource
│       ├── catalog/
│       │   ├── catalog.hpp            # TableDef, ColumnDef, ColumnStats, IndexDef, Catalog class
│       │   └── catalog_loader.hpp     # JSON parser/serializer for Catalog
│       ├── ir/
│       │   ├── scalar_expr.hpp        # Scalar AST: ColumnRef, Literal, BinaryOp, ComparisonOp, BoolOp
│       │   ├── operators.hpp          # Closed std::variant for LogicalOp & PhysicalOp + operator structs
│       │   ├── plan_node.hpp          # Input LogicalPlanTree & output PhysicalPlanTree representations
│       │   └── plan_builder.hpp       # Ergonomic C++ Builder API & JSON plan loader
│       ├── memo/
│       │   ├── group_expr.hpp         # GroupExpression (AND-node): Operator variant, child GroupIds, RuleMask
│       │   ├── group.hpp              # Group (OR-node): logical/physical expr lists, LogicalProps, WinnerMap
│       │   ├── memo.hpp               # Memo table: hash-consing, Union-Find group merging, arena storage
│       │   └── dot_exporter.hpp       # Graphviz .dot serializer for Memo and winning paths
│       ├── properties/
│       │   ├── logical_props.hpp      # Output schema (ColumnId set), estimated cardinality
│       │   └── physical_props.hpp     # SortSpec, SortOrder, PropertySet, Satisfies() check
│       ├── rules/
│       │   ├── pattern.hpp            # Pattern node & PatternBinder (multi-choice Memo tree iterator)
│       │   ├── rule.hpp               # Rule base interface, RuleId enum, RuleSet registry
│       │   ├── transformation_rules.hpp # JoinCommute, JoinAssoc, FilterPushdown, ProjectPushdown
│       │   └── implementation_rules.hpp # Logical -> Physical 1-to-1 and 1-to-many implementation rules
│       ├── cost/
│       │   ├── cardinality.hpp        # Selectivity & join cardinality estimator (NDV, min/max, null_frac)
│       │   └── cost_model.hpp         # Physical operator CPU + I/O scalar cost calculator
│       └── optimizer/
│           ├── task.hpp               # Cascades task variants (OptimizeGroup, OptimizeExpr, Explore*, ApplyRule, OptimizeInputs)
│           ├── optimizer.hpp          # Main Cascades driver, task stack, failed_bounds, plan extraction
│           └── telemetry.hpp          # Counters (groups, expressions, rules fired, branches pruned, time_ms)
├── src/
│   ├── catalog/
│   │   ├── catalog.cpp
│   │   └── catalog_loader.cpp
│   ├── ir/
│   │   ├── scalar_expr.cpp
│   │   └── plan_builder.cpp
│   ├── memo/
│   │   ├── memo.cpp
│   │   └── dot_exporter.cpp
│   ├── properties/
│   │   ├── logical_props.cpp
│   │   └── physical_props.cpp
│   ├── rules/
│   │   ├── pattern.cpp
│   │   ├── rule_set.cpp
│   │   ├── transformation_rules.cpp
│   │   └── implementation_rules.cpp
│   ├── cost/
│   │   ├── cardinality.cpp
│   │   └── cost_model.cpp
│   ├── optimizer/
│   │   └── optimizer.cpp
│   └── cli/
│       └── main.cpp                   # opt-cli executable driver (--catalog, --query, --dot, --left-deep)
├── tests/
│   ├── CMakeLists.txt
│   ├── test_catalog.cpp               # M1: Catalog loading & validation
│   ├── test_memo.cpp                  # M1: Hash-consing, deduplication, Union-Find group merging, DOT export
│   ├── test_rules.cpp                 # M2: Pattern binder, rule application, cycle termination
│   ├── test_cost_cardinality.cpp      # M3: Selectivity, join cardinality, operator costing
│   ├── test_cascades_pruning.cpp      # M3: Branch-and-bound pruning efficacy & determinism
│   └── test_physical_properties.cpp   # M4: SortOrder enforcement, SortMergeJoin, IndexScan selection
└── benchmarks/
    ├── CMakeLists.txt
    └── bench_join_enumeration.cpp     # M5: 2-to-8 table star/clique/chain join latency & memory benchmarks
```

---

## 3. Detailed Milestone Breakdown (M1 – M8)

- **Milestone 1:** Core IR, JSON Catalog Loader, Memo & DOT Exporter *(Completed)*
- **Milestone 2:** Rule Engine, Pattern Binder & Transformation/Implementation Rules *(Completed)*
- **Milestone 3:** Cardinality, Selectivity & Physical Cost Model
- **Milestone 4:** Cascades Task Stack, Branch-and-Bound Pruning & Plan Extraction
- **Milestone 5:** Physical Properties (`SortOrder`) & Property-Aware Implementation Rules
- **Milestone 6:** `Sort` Enforcer Injection & End-to-End Physical Property Optimization
- **Milestone 7:** `std::pmr` Arena Optimization & ASan/UBSan Verification
- **Milestone 8:** `opt-cli` Driver & 6-Table Bushy Join Benchmarks (`<50ms` Target)

---

### Milestone 1: Core IR, JSON Catalog Loader, Memo & DOT Exporter *(Completed)*
**Objective:** Establish the foundational type system, closed-variant operator IR, catalog metadata loader, and the AND/OR-DAG Memo with hash-consing and Union-Find group merging (PRD FR-1, FR-2, FR-7.2).

#### Concrete Deliverables & Files
- `CMakeLists.txt`, `cmake/CompilerWarnings.cmake`, `cmake/Sanitizers.cmake`
- `include/opt/common/types.hpp` & `hash.hpp`: Strongly typed `GroupId`, `ExprId`, `ColumnId`, `TableId`, `IndexId` with `operator<=>` and `std::hash` specializations.
- `include/opt/catalog/catalog.hpp`, `catalog_loader.hpp`, `src/catalog/*`: `Catalog` holding tables, columns, `ColumnStats` (NDV, min, max, null fraction), and B-Tree `IndexDef`s loaded via `nlohmann::json`.
- `include/opt/ir/scalar_expr.hpp`, `operators.hpp`, `plan_node.hpp`, `plan_builder.hpp`:
  - `LogicalOp` variant (`LogicalScan`, `LogicalFilter`, `LogicalProject`, `LogicalJoin`, `LogicalAggregate`).
  - `PhysicalOp` variant (`SeqScan`, `IndexScan`, `Filter`, `Project`, `HashJoin`, `SortMergeJoin`, `NestedLoopJoin`, `HashAggregate`, `StreamAggregate`, `Sort`).
- `include/opt/memo/group_expr.hpp`, `group.hpp`, `memo.hpp`, `dot_exporter.hpp`, `src/memo/*`:
  - `Memo::InsertExpression(GroupExpression, std::optional<GroupId> target_group)` with canonical hash-consing.
  - Union-Find parent array (`uf_parent_`) for `ResolveGroupId(GroupId)` and `MergeGroups(GroupId, GroupId)` with cascading re-hash of parent expressions.
  - `DotExporter::ToDot(const Memo&)` rendering OR-groups as clusters and AND-expressions as nodes.

#### Key Invariants & Edge Cases
- **No Raw Pointers Across Reallocations:** Every reference between expressions, groups, and winners must use `GroupId` / `ExprId` indices into contiguous storage.
- **Canonical Child Resolution Before Hashing:** Before computing a `GroupExpression`'s hash or checking the hash-cons table, all child `GroupId`s must be canonicalized via `ResolveGroupId(child)` and commutative scalar predicates normalized so equivalent expressions always collide.
- **Cascading Group Merge:** When `MergeGroups(g1, g2)` unifies two groups, any parent `GroupExpression` referencing `g2` changes its canonical signature and may now collide with an existing expression in another group, requiring iterative worklist merging.

#### Unit Tests Defining "Done" (`tests/test_catalog.cpp`, `tests/test_memo.cpp`)
1. `CatalogLoader.ValidAndInvalidJson`: Parses a multi-table JSON schema with stats and indexes; rejects missing columns or malformed stats cleanly.
2. `Memo.BottomUpIngestionAndDeduplication`: Ingesting two identical 3-table join ASTs yields the exact same root `GroupId` and `ExprId`s with zero duplicate nodes.
3. `Memo.UnionFindGroupMergeCascades`: Merging two leaf groups `G1` and `G2` where `Filter(p, G1)` is in `G3` and `Filter(p, G2)` is in `G4` automatically deduplicates the filters and merges `G3` and `G4`.
4. `Memo.DotExportDeterministic`: Calling `ToDot()` twice on the same Memo produces bit-for-bit identical valid Graphviz DOT strings.

---

### Milestone 2: Rule Engine, Pattern Binder & Transformation/Implementation Rules *(Completed)*
**Objective:** Decouple pattern matching and algebraic rewrites from search mechanics (PRD FR-3).

#### Concrete Deliverables & Files
- `include/opt/rules/pattern.hpp`, `src/rules/pattern.cpp`: `Pattern` AST (matching specific operator tags or wildcards `PatternType::Any`) and a stateful `PatternBinder` that yields all matching subtree bindings from a target `GroupExpression` in the `Memo`.
- `include/opt/rules/rule.hpp`, `src/rules/rule_set.cpp`: `RuleId` enum (0..63), `Rule` interface (`GetPattern()`, `Check()`, `Apply()`), and configurable `RuleSet` (including the `--left-deep` flag that disables right-associative bushy expansion when desired).
- `include/opt/rules/transformation_rules.hpp`, `src/rules/transformation_rules.cpp`:
  - `JoinCommutativityRule`: $A \bowtie B \rightarrow B \bowtie A$
  - `JoinAssociativityRule`: $(A \bowtie B) \bowtie C \rightarrow A \bowtie (B \bowtie C)$ (and bushy variants)
  - `FilterPushdownJoinRule` & `FilterPushdownProjectRule`
  - `ProjectionPushdownRule`
- `include/opt/rules/implementation_rules.hpp`, `src/rules/implementation_rules.cpp`:
  - `LogicalScanToSeqScanRule`
  - `LogicalFilterToFilterRule`, `LogicalProjectToProjectRule`
  - `LogicalJoinToHashJoinRule`, `LogicalJoinToNLJRule`
  - `LogicalAggToHashAggRule`

#### Key Invariants & Edge Cases
- **Multi-Group Child Binding:** A rule pattern of depth $\ge 2$ (e.g., `Join(Join(A, B), C)`) must iterate across *all* logical `GroupExpression`s inside the left child's `Group` matching `Join(A, B)`, not just the first one.
- **Join Predicate Re-splitting on Associativity:** When transforming $(A \bowtie_{p_1} B) \bowtie_{p_2} C \rightarrow A \bowtie_{q_1} (B \bowtie_{q_2} C)$, conjuncts in $p_1 \land p_2$ must be partitioned by the column sets of $A, B, C$ using `LogicalProperties` output schemas. If $p_1$ references both $A$ and $B$ and no predicate connects $B$ and $C$, avoid introducing cross-products unless explicitly permitted.
- **Cycle Suppression (`RuleMask`):** Each `GroupExpression` tracks a `uint64_t fired_rules_mask`. Coupled with Memo hash-consing, applying Commutativity twice returns the existing `ExprId` which already has the rule bit set, guaranteeing termination.

#### Unit & Property Tests Defining "Done" (`tests/test_rules.cpp`)
1. `PatternBinder.MultiChoiceSubtreeExtraction`: Given a parent `Join(G1, G2)` where `G1` contains 3 different `Join` expressions and 1 `Filter`, a `Join(Join(*,*), *)` pattern yields exactly 3 bindings in insertion order.
2. `TransformationRules.JoinEnumerationCounts`: Exhaustively applying `JoinCommute` + `JoinAssoc` on a 3-table and 4-table clique join terminates and generates the exact theoretical number of groups ($2^n - 1$ non-empty subsets) and logical join expressions.
3. `TransformationRules.LeftDeepFlagRestriction`: With `enable_bushy = false`, no right-child group of any generated `LogicalJoin` is a multi-table join group.
4. `TransformationRules.FilterPushdownCorrectness`: A filter above a 2-table join referencing only left-table columns is pushed into the left child group; a filter referencing both tables remains on/above the join.

---

### Milestone 3: Cardinality, Selectivity & Physical Cost Model
**Objective:** Implement statistics-driven cardinality/selectivity estimation and a deterministic scalar cost model for all physical operators (PRD FR-5).

#### Concrete Deliverables & Files
- `include/opt/properties/logical_props.hpp`, `src/properties/logical_props.cpp`: Update `EnsureLogicalProperties` to compute `estimated_rows` using `CardinalityEstimator`.
- `include/opt/cost/cardinality.hpp`, `src/cost/cardinality.cpp`:
  - Selectivity estimation for `=`, `<`, `<=`, `>`, `>=`, `AND`, `OR`, `IS NULL` using `ColumnStats` (`ndv`, `min_value`, `max_value`, `null_fraction`).
  - Join cardinality estimation: $\frac{|R| \cdot |S|}{\max(NDV(R.a), NDV(S.b))}$ with containment assumptions and `[0.0, 1.0]` / `>= 1.0` clamping.
- `include/opt/cost/cost_model.hpp`, `src/cost/cost_model.cpp`: Deterministic scalar cost (weighted CPU + I/O) for every `PhysicalOp` (`SeqScan`, `IndexScan`, `Filter`, `Project`, `HashJoin`, `SortMergeJoin`, `NestedLoopJoin`, `HashAggregate`, `StreamAggregate`, `Sort`).

#### Key Invariants & Edge Cases
- **Clamping & Zero-Division Safety:** Selectivity must always be clamped to `[0.0, 1.0]`, NDV guarded with `std::max<uint64_t>(1, ndv)`, and estimated row counts clamped to `>= 1.0` so downstream join/cost formulas never underflow or divide by zero.
- **Per-Group Caching:** `estimated_rows` is derived once per `Group` from its canonical logical expression and reused across all physical expressions in that group.

#### Unit Tests Defining "Done" (`tests/test_cost_cardinality.cpp`)
1. `Cardinality.SelectivityAndJoinBounds`: Equality, range, `AND`/`OR`, and `IS NULL` filters compute expected row counts and clamp selectivity to `[0.0, 1.0]` and rows to `>= 1.0`.
2. `Cardinality.JoinEstimation`: Equi-join cardinality reflects $\frac{|R| \cdot |S|}{\max(NDV(R.a), NDV(S.b))}$; cross-joins compute $|R| \cdot |S|$.
3. `CostModel.PhysicalOperatorRanking`: `HashJoin` beats `NestedLoopJoin` on large inputs; `IndexScan` with a selective predicate beats `SeqScan`.

---

### Milestone 4: Cascades Task Stack, Branch-and-Bound Pruning & Plan Extraction
**Objective:** Replace exhaustive expansion with top-down demand-driven Cascades tasks, branch-and-bound pruning, and winning physical plan extraction (PRD FR-4, FR-7.1).

#### Concrete Deliverables & Files
- `include/opt/optimizer/task.hpp`, `optimizer.hpp`, `telemetry.hpp`, `src/optimizer/optimizer.cpp`:
  - Explicit LIFO `std::vector<Task>` stack supporting `OptimizeGroup`, `ExploreGroup`, `OptimizeExpr`, `ExploreExpr`, `ApplyRule`, `OptimizeInputs`.
  - `OptimizeInputs` stateful continuation tracking `next_child_idx`, `accumulated_cost`, and `upper_bound`.
  - Per-group winner memoization and `failed_bounds` tracking.
  - `ExtractBestPlan(GroupId root)` reconstructing a `PhysicalPlanNodePtr` tree.

#### Key Invariants & Edge Cases
- **Snapshot Iteration Over Growing Expression Lists:** When `OptimizeGroup` or `ExploreGroup` iterates over a group's expressions, pushed `ApplyRule` tasks append new expressions to that same group. Snapshot `ExprId`s by index rather than holding iterators across task executions.
- **`failed_bounds` Soundness:** If `OptimizeGroup(G, bound B)` fails to find any plan $\le B$, record `failed_bounds[G] = max(failed_bounds[G], B)`. Subsequent requests with $B' \le \text{failed\_bounds}[G]$ prune immediately.
- **Deterministic Tie-Breaking:** Winner updates use `(new_cost < best_cost) || (new_cost == best_cost && new_expr_id < best_expr_id)` (PRD NFR-4).

#### Unit & Property Tests Defining "Done" (`tests/test_cascades_pruning.cpp`)
1. `Cascades.OptimalityMatchesExhaustive`: On 3-, 4-, and 5-table join queries with skewed table sizes ($10^2$ to $10^7$ rows), the plan chosen with branch-and-bound enabled has the exact same cost and `ExprId` tree as with `upper_bound = +inf`.
2. `Cascades.PruningTelemetryReduction`: Telemetry verifies `branches_pruned > 0` and fewer `OptimizeInputs` evaluations with pruning enabled vs. disabled on a 5-table join.
3. `Cascades.BitForBitDeterminism`: Running the optimizer 50 times on the same 5-table query produces identical winner trees, costs, and telemetry counters every run.

---

### Milestone 5: Physical Properties (`SortOrder`) & Property-Aware Implementation Rules
**Objective:** Model required and delivered `SortOrder` physical properties and add property-aware physical implementation rules (PRD FR-6.1, FR-6.2).

#### Concrete Deliverables & Files
- `include/opt/properties/physical_props.hpp`, `src/properties/physical_props.cpp`:
  - `SortDirection` (`ASC`, `DESC`), `SortSpec` (`ColumnId`, `SortDirection`), and `PropertySet` (ordered vector of `SortSpec`, comparable for `std::map` keying).
  - Prefix satisfaction logic: `(a ASC, b ASC)` satisfies required `(a ASC)` and `()`.
- `include/opt/memo/group.hpp`: Upgrade `Group` winner cache and `failed_bounds` to be keyed by `PropertySet` (`std::map<PropertySet, Winner>` and `std::map<PropertySet, Cost>`).
- `include/opt/rules/implementation_rules.hpp`, `src/rules/implementation_rules.cpp`, `src/rules/rule_set.cpp`:
  - `LogicalScanToIndexScanRule`: Emits `IndexScan` for each applicable B-Tree index in `Catalog`, pushing down matching sargable predicates.
  - `LogicalJoinToSortMergeJoinRule`: Emits `SortMergeJoin` on equi-join keys.
  - `LogicalAggToStreamAggRule`: Emits `StreamAggregate` requiring input sorted on `group_by` keys.

#### Key Invariants & Edge Cases
- **Multi-Property Winner Cache:** A group's winner table must be keyed by `PropertySet`, because a plan that is suboptimal for `EmptyProps` (e.g., `IndexScan`) may be the optimal winner for `SortOrder(a ASC)`.
- **Index Prefix Matching:** An `IndexScan` on `(a ASC, b DESC)` delivers `PropertySet({(a, ASC), (b, DESC)})`, which satisfies any prefix such as `(a ASC)` but not `(b DESC)` or `(a DESC)`.

#### Unit Tests Defining "Done" (`tests/test_physical_properties.cpp` - Part 1)
1. `PhysicalProps.PrefixSatisfaction`: Verifies `(a ASC, b DESC)` satisfies `()`, `(a ASC)`, and `(a ASC, b DESC)`, but not `(b DESC)` or `(a DESC)`.
2. `PhysicalProps.PropertyAwareRulesEmitCandidates`: Verifies `LogicalScanToIndexScanRule`, `LogicalJoinToSortMergeJoinRule`, and `LogicalAggToStreamAggRule` emit valid physical expressions with expected `ExprId`s.

---

### Milestone 6: `Sort` Enforcer Injection & End-to-End Physical Property Optimization
**Objective:** Integrate physical property propagation and automatic `Sort` enforcer injection into the Cascades search engine (PRD FR-6.3).

#### Concrete Deliverables & Files
- `src/optimizer/optimizer.cpp`:
  - Property requirement propagation and satisfaction checking in `OptimizeInputs` (e.g., `SortMergeJoin` requires sorted left/right inputs; `StreamAggregate` requires sorted input; `Filter`/`Project` pass through or preserve compatible sort orders).
  - Automatic `Sort` enforcer injection in `OptimizeGroup` whenever `required_props` is non-empty, competing directly against native property-delivering plans (`IndexScan`, `SortMergeJoin`).
  - `ExtractBestPlan(GroupId, PropertySet)` supporting root-level `ORDER BY` requirements.

#### Key Invariants & Edge Cases
- **Preventing Infinite Enforcer Loops:** When `OptimizeGroup(G, ReqProps)` evaluates a `Sort(ReqProps)` enforcer whose child is `G` itself, the child optimization task must request the **empty/unconstrained property set** `OptimizeGroup(G, EmptyProps, bound - sort_cost)`.
- **Cost Accounting for Enforcers:** `Sort` cost must be added on top of the child group's `EmptyProps` winner cost before comparing against native property-delivering candidates.

#### Unit Tests Defining "Done" (`tests/test_physical_properties.cpp` - Part 2)
1. `PhysicalProps.EnforcerInjectionWhenNoIndex`: Optimizing a query requiring `ORDER BY a ASC` on a table without an index on `a` injects `Sort(a ASC) -> SeqScan`.
2. `PhysicalProps.IndexScanBeatsSeqScanPlusSort`: When an index on `a` exists and avoids a costly sort, `IndexScan` wins over `Sort -> SeqScan`.
3. `PhysicalProps.SortMergeJoinPipeline`: Two tables with B-Tree indexes on their join keys select `SortMergeJoin(IndexScan, IndexScan)` without injecting redundant `Sort` enforcers; adding a `StreamAggregate` on the same key reuses the `SortMergeJoin` output sort order for free.

---

### Milestone 7: `std::pmr` Arena Optimization & ASan/UBSan Verification
**Objective:** Harden memory management with per-run `std::pmr::monotonic_buffer_resource` arena allocation and verify zero leaks or UB across the full test suite (PRD NFR-1, NFR-5).

#### Concrete Deliverables & Files
- `include/opt/common/arena.hpp`: `OptimizationContext` owning a `std::pmr::monotonic_buffer_resource` pre-allocated with a tuned initial block (e.g., 1–4 MB) and supplying `std::pmr::polymorphic_allocator` to `Memo` and search-stack containers.
- `include/opt/memo/memo.hpp`, `group.hpp`, `group_expr.hpp`, `src/memo/memo.cpp`: Migrate hot-path vectors and tables to `std::pmr` containers backed by the arena.

#### Key Invariants & Edge Cases
- **Zero Dangling References After Arena Reset:** Extracted `PhysicalPlanNode` trees returned to the caller must own their data via standard allocators (or outlive the arena safely) so resetting/destroying `OptimizationContext` never leaves dangling pointers.
- **Cache-Friendly Flat Containers:** Keep `GroupExpression` and `PropertySet` layouts compact to minimize allocations and maximize cache locality during `PatternBinder` and `OptimizeInputs`.

#### Tests Defining "Done" (CTest under ASan/UBSan)
1. `Arena.ScopedResetAndReuse`: Running multiple optimizations back-to-back with an `OptimizationContext` resets arena memory cleanly without leaks.
2. `Sanitizers.FullSuiteClean`: 100% of unit and property tests across M1–M7 pass with `-DOPT_ENABLE_SANITIZERS=ON` (`-fsanitize=address,undefined`) and zero leak reports.

---

### Milestone 8: `opt-cli` Driver & 6-Table Bushy Join Benchmarks (`<50ms` Target)
**Objective:** Build the standalone `opt-cli` driver and Google Benchmark suite, hitting the `<50ms` single-core latency target for 6-table bushy joins (PRD Section 3, NFR-3, Section 6).

#### Concrete Deliverables & Files
- `src/cli/main.cpp`: `opt-cli` supporting `--catalog <file.json>`, `--query <file.json>`, `--dot <out.dot>`, `--left-deep`, and `--no-prune`, outputting the formatted physical plan tree, estimated costs/cardinalities, and telemetry summary.
- `include/opt/ir/plan_loader.hpp`, `src/ir/plan_loader.cpp` (or in `plan_builder.cpp`): JSON logical query plan loader for `opt-cli`.
- `benchmarks/CMakeLists.txt`, `benchmarks/bench_join_enumeration.cpp`: Google Benchmark harness measuring latency and arena bytes allocated across 2-to-8 table chain, star, and clique join topologies (bushy vs. left-deep, pruning on vs. off).
- `CMakeLists.txt`: Add `opt-cli` executable and `benchmarks` target (with `FetchContent` for `google/benchmark`).

#### Tests & Benchmarks Defining "Done"
1. `Benchmark.SixTableCliqueAndStarBushy`: Full bushy 6-table inner join optimization completes in **< 50ms** on a single core in Release mode (`-O3`).
2. `CLI.EndToEndSmokeTest`: Running `opt-cli` on sample JSON catalog and query files exits with status 0, prints the physical plan and telemetry, and writes a valid `.dot` file.
