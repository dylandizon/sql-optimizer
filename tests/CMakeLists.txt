add_executable(opt_tests
    test_catalog.cpp
    test_memo.cpp
    test_rules.cpp
    test_cost_cardinality.cpp
    test_cascades_pruning.cpp
    test_physical_properties.cpp
    test_arena.cpp
)

target_link_libraries(opt_tests
    PRIVATE
        libopt
        GTest::gtest_main
)

opt_set_project_warnings(opt_tests)
opt_enable_sanitizers(opt_tests)

include(GoogleTest)
gtest_discover_tests(opt_tests)
