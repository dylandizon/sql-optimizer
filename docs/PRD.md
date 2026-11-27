# Product Requirements Document (PRD): AND/OR-Tree SQL Query Optimization Engine

**Status:** Draft  
**Target Language:** C++20 / C++23  
**Architecture Style:** Volcano / Cascades (Top-Down, Cost-Based, Memoized Search)  

---

## 1. Executive Summary
This project is a standalone, cost-based SQL Query Optimization Engine implemented in modern C++. It uses an AND/OR-DAG (**Memo**) to compactly represent an exponential search space of logically equivalent relational algebra plans and applies top-down, branch-and-bound search to select the lowest-cost physical execution plan.

The primary objective is to build a production-grade systems component that demonstrates core database internals (equivalence classes, rule engines, physical property enforcement, cardinality estimation) alongside modern C++ systems engineering (arena allocators, value semantics, deterministic testing, and low-latency performance).

---

## 2. Goals & Non-Goals

### Goals
* **Search Space Efficiency:** Represent exponentially many equivalent query plans in polynomial space using a deduplicated Memo (AND/OR-DAG).
* **Extensible Rule Engine:** Decouple transformation logic (Logical → Logical) and implementation logic (Logical → Physical) from the core search algorithm.
* **Cost-Based Pruning:** Implement a Cascades-style task stack with branch-and-bound cost upper bounds to prune suboptimal subtrees early.
* **Physical Property Enforcement:** Support required physical properties (specifically Sort Order) and automatically inject enforcer operators (`Sort`) when needed.
* **Observability:** Export the final physical plan and the full Memo graph (Graphviz DOT) for visual debugging and verification.
* **C++ Craftsmanship:** Achieve zero memory leaks, deterministic outputs, and sub-50ms optimization latency for complex join graphs using modern C++ idioms.

### Non-Goals
* **No Storage or Execution Engine:** The engine outputs an optimized physical plan tree; it does not execute queries against disk or memory buffers.
* **No Custom SQL Parser:** Full ANSI SQL parsing is out of scope. Queries will be ingested via a C++ Builder API, JSON plan representation, or an external parser wrapper (e.g., `libpg_query`).
* **No Distributed/Parallel Planning (v1):** Distributed data distribution properties (sharding/broadcast) are deferred to future iterations.
* **No Transaction/Concurrency Control:** The optimizer operates on a read-only snapshot of catalog metadata.

---

## 3. System Interface & Workflow
The engine will be built as a core C++ library (`libopt`) paired with a CLI driver (`opt-cli`).

1. **Input:** A Logical Query Plan (JSON or C++ API) + a Catalog File (JSON containing table schemas, indexes, row counts, and column statistics).
2. **Process:**
   * Ingest logical tree into the `Memo`.
   * Execute the Cascades optimization task stack from the root `Group`.
   * Extract the lowest-cost physical plan tree.
3. **Output:**
   * Human-readable physical execution plan with estimated costs and cardinalities.
   * Optional Graphviz `.dot` file of the final `Memo` state.
   * Optimization telemetry (runtime in ms, groups created, expressions explored, rules fired, branches pruned).

---

## 4. Functional Requirements (FR)

### FR-1: Catalog & Intermediate Representation (IR)
* **FR-1.1:** Support loading table metadata from JSON: table name, columns (name, type), row count, available B-Tree indexes (ordered key columns), and basic column stats (NDV, min/max, null fraction).
* **FR-1.2:** Support core **Logical Operators**: `LogicalScan`, `LogicalFilter`, `LogicalProject`, `LogicalJoin` (Inner, Left), `LogicalAggregate`.
* **FR-1.3:** Support core **Physical Operators**: `SeqScan`, `IndexScan`, `Filter`, `Project`, `HashJoin`, `SortMergeJoin`, `NestedLoopJoin`, `HashAggregate`, `StreamAggregate`, and `Sort` (Enforcer).

### FR-2: The Memo (AND/OR-DAG)
* **FR-2.1:** Maintain **Groups (OR-Nodes)** representing equivalence classes of logically equivalent expressions.
* **FR-2.2:** Maintain **Group Expressions (AND-Nodes)** representing an operator whose children are `GroupId` references.
* **FR-2.3:** Deduplicate identical Group Expressions upon insertion via canonical hashing (hash-consing).
* **FR-2.4:** Support **Group Merging** when a transformation rule discovers that two existing Groups are logically equivalent, updating parent references and re-hashing affected expressions.

### FR-3: Rule Engine & Pattern Matching
* **FR-3.1:** Provide a pattern-matching binder that extracts valid operator subtrees from the Memo matching a rule's input pattern.
* **FR-3.2:** Implement core **Transformation Rules (Logical → Logical)**:
  * Join Commutativity: `A ⋈ B` → `B ⋈ A`
  * Join Associativity: `(A ⋈ B) ⋈ C` → `A ⋈ (B ⋈ C)`
  * Predicate Pushdown (Filter below Join / Project)
  * Projection Pushdown (Unused column pruning)
* **FR-3.3:** Implement core **Implementation Rules (Logical → Physical)** mapping each logical operator to its valid physical counterparts.
* **FR-3.4:** Track fired rules per Group Expression (e.g., via a bitmask) to guarantee termination and prevent infinite transformation cycles.

### FR-4: Top-Down Search Engine (Cascades)
* **FR-4.1:** Implement an explicit, heap-allocated task stack (`OptimizeGroup`, `OptimizeExpr`, `ExploreGroup`, `ExploreExpr`, `ApplyRule`, `OptimizeInputs`) to avoid deep call-stack recursion.
* **FR-4.2:** Implement **Branch-and-Bound Pruning** by passing a cost upper bound down the search tree and aborting expression optimization as soon as the partial cost exceeds the current best plan for that Group and required property set.

### FR-5: Cardinality & Cost Model
* **FR-5.1:** Derive and cache **Logical Properties** (output schema, estimated row count) once per Group.
* **FR-5.2:** Implement selectivity estimation for equality, range, and conjunctive predicates using catalog statistics.
* **FR-5.3:** Implement a deterministic **Physical Cost Model** computing a scalar cost (weighted CPU + I/O) for every physical operator based on input/output cardinalities and index availability.

### FR-6: Physical Properties & Enforcers
* **FR-6.1:** Support `SortOrder` as a required physical property (e.g., `SortMergeJoin` requires both inputs sorted on join keys; `StreamAggregate` requires input sorted on grouping keys).
* **FR-6.2:** Cache the winning physical expression per `(GroupId, RequiredProperties)` pair.
* **FR-6.3:** Automatically consider injecting a `Sort` enforcer if a child Group does not natively satisfy a required sort order, selecting whichever plan (native vs. enforced) has the lower total cost.

### FR-7: Diagnostics & Visualization
* **FR-7.1:** Provide a plan extractor that reconstructs the winning physical plan tree from the root Group.
* **FR-7.2:** Provide a `Memo::DumpDot()` serializer to render Groups, Group Expressions, and winning edges in Graphviz DOT format.

---

## 5. Non-Functional Requirements (NFR)

* **NFR-1 (Memory Management):** Use an Arena / Bump Allocator (e.g., `std::pmr::monotonic_buffer_resource`) scoped to a single optimization run so all Memo allocations are freed in O(1) time with minimal heap fragmentation.
* **NFR-2 (Type Safety):** Use strong typedefs/wrapper structs for IDs (`GroupId`, `ExprId`, `ColumnId`) and modern C++20/23 features (`std::variant`, `std::span`, `std::optional`, concepts).
* **NFR-3 (Performance):** Optimize a dense 6-table inner join query (full bushy search space) in under 50ms on a single core.
* **NFR-4 (Determinism):** Identical inputs and catalog states must produce bit-for-bit identical physical plans across runs (deterministic hash iteration and tie-breaking).
* **NFR-5 (Quality & Verification):**
  * Build system: CMake + Ninja.
  * Testing: GoogleTest unit tests + property-based tests verifying plan equivalence.
  * Sanitizers: Zero errors under AddressSanitizer (ASan) and UndefinedBehaviorSanitizer (UBSan).
  * Benchmarking: Google Benchmark suite tracking optimization latency and memory footprint.

---

## 6. Success Metrics & Acceptance Criteria
1. **Correctness:** 100% pass rate on a test suite covering 2-to-8-table joins, predicate pushdowns, index selection, and sort-order enforcement.
2. **Pruning Efficacy:** Demonstrable reduction in explored expressions and runtime when Branch-and-Bound pruning is enabled vs. disabled.
3. **Memory Safety:** Clean Valgrind / ASan / UBSan runs across all test workloads.
4. **Performance:** Sub-50ms P99 latency on 6-table bushy join benchmarks.

---

## 7. Implementation Milestones

| Phase | Milestone | Deliverable |
| :--- | :--- | :--- |
| **M1** | **Core IR & Memo** | Operator definitions, JSON catalog loader, `Memo` with hash-consing, Graphviz DOT exporter. |
| **M2** | **Rule Engine & Naive Search** | Pattern binder, Commutativity/Associativity/Pushdown rules, basic Implementation rules, exhaustive bottom-up or simple top-down costing. |
| **M3** | **Cascades Task Stack & Pruning** | Explicit task stack, branch-and-bound upper bounds, selectivity & cardinality estimation. |
| **M4** | **Physical Properties** | `SortOrder` requirements, `SortMergeJoin`, `IndexScan`, and `Sort` enforcer injection. |
| **M5** | **Systems Optimization & Benchmarks** | Migrate to `std::pmr` Arena allocators, profile with `perf`/Tracy, run TPC-H / Join Order Benchmark schemas. |

---

## 8. Open Questions & Technical Decisions (For the RFC)
* **Operator Polymorphism:** Should operators use `std::variant` + `std::visit` (value semantics, cache-friendly, closed set) or virtual inheritance (open extensibility)?
* **Join Enumeration:** Should we allow full bushy trees by default, or add a configurable flag to restrict to left-deep trees for >8 tables?
* **Group Merging Complexity:** Will v1 implement full dynamic Group Merging, or defer it until rules that actually trigger cross-group merges (like complex view matching) are introduced?
