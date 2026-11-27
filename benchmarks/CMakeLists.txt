add_executable(opt_benchmarks
    bench_join_enumeration.cpp
)

target_link_libraries(opt_benchmarks
    PRIVATE
        libopt
        benchmark::benchmark
)

opt_set_project_warnings(opt_benchmarks)
opt_enable_sanitizers(opt_benchmarks)
