# Off-screen renderer of the panel (UI checks without a window).
juce_add_console_app(z1-snapshot PRODUCT_NAME "z1-snapshot")
target_sources(z1-snapshot PRIVATE
    main.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/PanelControls.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/LcdDisplay.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/KeyboardView.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/PanelView.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/AboutBox.cpp)
target_compile_definitions(z1-snapshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 Z1_VERSION="${PROJECT_VERSION}")
target_link_libraries(z1-snapshot
    PRIVATE z1_core juce::juce_gui_basics
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

if(Z1_BUILD_TESTS)
    enable_testing()
    add_test(NAME panel_self_test COMMAND z1-snapshot --self-test)
endif()
