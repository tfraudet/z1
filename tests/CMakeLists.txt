include(FetchContent)
FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.8.1
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(Catch2)

add_executable(za0_tests
    test_sha1.cpp
    test_sysex_packing.cpp
    test_rom.cpp
    test_v50.cpp
    test_machine.cpp
    test_sound.cpp
    test_mde.cpp
    test_output_stage.cpp
    test_resampler.cpp)

target_link_libraries(za0_tests PRIVATE za0_core Catch2::Catch2WithMain)

# Tests needing the copyrighted ROMs are skipped when this folder is absent.
target_compile_definitions(za0_tests PRIVATE
    ZA0_ROM_DIR="${CMAKE_SOURCE_DIR}/roms/korgm1"
    ZA0_PRELOAD_SYX="${CMAKE_SOURCE_DIR}/doc/M1_Preload/M1preld.syx"
    ZA0_ROM_CARD="${CMAKE_SOURCE_DIR}/roms/Korg_M1_Plus1/plus+1_prog_card.bin")

# --- SingleStepTests V20 runner (CPU core validation) -----------------------
FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(nlohmann_json)
find_package(ZLIB)    # the test files are gzipped; without zlib (e.g. Windows) the runner is not built

if(ZLIB_FOUND)
    add_executable(v30_singlestep v30_singlestep.cpp)
    target_link_libraries(v30_singlestep PRIVATE za0_core nlohmann_json::nlohmann_json ZLIB::ZLIB)
endif()

set(ZA0_SST_DIR "${CMAKE_SOURCE_DIR}/third_party/SingleStepTests/v20/v1_native"
    CACHE PATH "SingleStepTests V20 v1_native directory (tools/fetch-singlestep.sh)")

include(CTest)
include(Catch)
catch_discover_tests(za0_tests)

if(ZLIB_FOUND AND EXISTS "${ZA0_SST_DIR}/metadata.json")
    add_test(NAME v30_singlestep COMMAND v30_singlestep "${ZA0_SST_DIR}")
    set_tests_properties(v30_singlestep PROPERTIES LABELS "slow;cpu" TIMEOUT 1800)
else()
    message(STATUS "SingleStepTests not found: run tools/fetch-singlestep.sh to enable the CPU test suite")
endif()
