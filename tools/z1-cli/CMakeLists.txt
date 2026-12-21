add_executable(z1-cli
    main.cpp
    TraceMachine.cpp
    Analyzer.cpp
    Compare.cpp)
target_link_libraries(z1-cli PRIVATE z1_core)
