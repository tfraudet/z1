include(FetchContent)
FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.8.1
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(Catch2)

add_executable(z1_tests
    test_sha1.cpp
    test_sysex_packing.cpp
    test_rom.cpp)

target_link_libraries(z1_tests PRIVATE z1_core Catch2::Catch2WithMain)

# Tests needing the copyrighted ROMs are skipped when this folder is absent.
target_compile_definitions(z1_tests PRIVATE Z1_ROM_DIR="${CMAKE_SOURCE_DIR}/roms/korgm1")

include(CTest)
include(Catch)
catch_discover_tests(z1_tests)
