add_executable(za0-cli
    main.cpp
    TraceMachine.cpp
    Analyzer.cpp
    Compare.cpp)
target_link_libraries(za0-cli PRIVATE za0_core)
