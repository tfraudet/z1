# Plugin-level checks without a host: CPU cost of processBlock and state round trip.
add_executable(za0-bench main.cpp)
target_include_directories(za0-bench PRIVATE $<TARGET_PROPERTY:ZA0,INCLUDE_DIRECTORIES>)
target_compile_definitions(za0-bench PRIVATE $<TARGET_PROPERTY:ZA0,COMPILE_DEFINITIONS>)
target_link_libraries(za0-bench PRIVATE ZA0)

if(ZA0_BUILD_TESTS)
    enable_testing()
    # Needs the ROMs and M1preld.syx in the user's support folder; skipped otherwise.
    add_test(NAME plugin_bench COMMAND za0-bench)
    set_tests_properties(plugin_bench PROPERTIES LABELS "slow;plugin" SKIP_RETURN_CODE 2 TIMEOUT 600)
endif()
