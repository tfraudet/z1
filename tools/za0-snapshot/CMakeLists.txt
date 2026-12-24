# Off-screen renderer of the panel (UI checks without a window).
juce_add_console_app(za0-snapshot PRODUCT_NAME "za0-snapshot")
target_sources(za0-snapshot PRIVATE
    main.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/PanelControls.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/LcdDisplay.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/KeyboardView.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/PanelView.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/AboutBox.cpp)
target_compile_definitions(za0-snapshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 ZA0_VERSION="${PROJECT_VERSION}")
target_link_libraries(za0-snapshot
    PRIVATE za0_core juce::juce_gui_basics
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

if(ZA0_BUILD_TESTS)
    enable_testing()
    add_test(NAME panel_self_test COMMAND za0-snapshot --self-test)
endif()
