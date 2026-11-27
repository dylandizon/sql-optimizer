cmake_minimum_required(VERSION 3.20)
project(sql_optimizer VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Sanitizers)

include(FetchContent)

# nlohmann/json
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)

# GoogleTest
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.14.0
    GIT_SHALLOW TRUE
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

# Google Benchmark
FetchContent_Declare(
    googlebenchmark
    GIT_REPOSITORY https://github.com/google/benchmark.git
    GIT_TAG v1.8.3
    GIT_SHALLOW TRUE
)
set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(nlohmann_json googletest googlebenchmark)

add_library(libopt
    src/catalog/catalog.cpp
    src/catalog/catalog_loader.cpp
    src/ir/scalar_expr.cpp
    src/ir/plan_builder.cpp
    src/ir/plan_loader.cpp
    src/memo/memo.cpp
    src/memo/dot_exporter.cpp
    src/properties/logical_props.cpp
    src/properties/physical_props.cpp
    src/rules/pattern.cpp
    src/rules/rule_set.cpp
    src/rules/transformation_rules.cpp
    src/rules/implementation_rules.cpp
    src/cost/cardinality.cpp
    src/cost/cost_model.cpp
    src/optimizer/optimizer.cpp
)

target_include_directories(libopt
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(libopt
    PUBLIC
        nlohmann_json::nlohmann_json
)

opt_set_project_warnings(libopt)
opt_enable_sanitizers(libopt)

add_executable(opt-cli
    src/cli/main.cpp
)
target_link_libraries(opt-cli PRIVATE libopt)
opt_set_project_warnings(opt-cli)
opt_enable_sanitizers(opt-cli)

enable_testing()
add_subdirectory(tests)
add_subdirectory(benchmarks)
