# za0_core: the emulation core. Pure C++17, no JUCE dependency, so it can be
# reused by the plugin, the headless za0-cli tool and the unit tests.
add_library(za0_core STATIC
    cpu/V30.cpp
    cpu/V30Disasm.cpp
    cpu/V50.cpp
    rom/Sha1.cpp
    rom/RomSet.cpp
    rom/SysexPacking.cpp
    rom/PcmRom.cpp
    sound/SoundChips.cpp
    sound/Mde.cpp
    sound/OutputStage.cpp
    sound/Resampler.cpp
    machine/Hd44780.cpp
    machine/M1Machine.cpp
    machine/FactoryReset.cpp)

target_include_directories(za0_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(za0_core PUBLIC cxx_std_17)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(za0_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
endif()
