# Plugin-level checks without a host: CPU cost of processBlock and state round trip.
add_executable(z1-bench main.cpp)
target_include_directories(z1-bench PRIVATE $<TARGET_PROPERTY:Z1,INCLUDE_DIRECTORIES>)
target_compile_definitions(z1-bench PRIVATE $<TARGET_PROPERTY:Z1,COMPILE_DEFINITIONS>)
target_link_libraries(z1-bench PRIVATE Z1)

if(Z1_BUILD_TESTS)
    enable_testing()
    # Needs the ROMs and M1preld.syx in the user's support folder; skipped otherwise.
    add_test(NAME plugin_bench COMMAND z1-bench)
    set_tests_properties(plugin_bench PROPERTIES LABELS "slow;plugin" SKIP_RETURN_CODE 2 TIMEOUT 600)
endif()
