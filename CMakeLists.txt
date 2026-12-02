cmake_minimum_required (VERSION 3.22)

project (SpasiXStudio VERSION 0.3.0 LANGUAGES C CXX)

set (CMAKE_CXX_STANDARD 17)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

option (SPASIX_BUILD_APP   "Build the SpasiX Studio desktop app (downloads JUCE)" ON)
option (SPASIX_BUILD_TESTS "Build the core engine tests" ON)
option (SPASIX_ENABLE_ASIO "Enable ASIO on Windows (needs the Steinberg ASIO SDK, see docs/BUILDING.md)" OFF)
set (SPASIX_ASIO_SDK_DIR "" CACHE PATH "Path to the extracted Steinberg ASIO SDK")

# ---------------------------------------------------------------- core engine (no dependencies)
add_library (spasix_core STATIC
    core/src/Analysis.cpp
    core/src/ChannelStrip.cpp
    core/src/Loudness.cpp
    core/src/Mastering.cpp
    core/src/Modules.cpp
    core/src/SongPolish.cpp
    core/src/Music.cpp
    core/src/Repair.cpp
    core/src/BleedRemoval.cpp
    core/src/ToneMatch.cpp
    core/src/Instruments.cpp
    core/src/Detect.cpp
    core/src/PitchCorrect.cpp
    core/src/Arranger.cpp
    core/src/PresetImport.cpp
    core/src/Presets.cpp
    core/src/Session.cpp
    core/src/Groups.cpp
    core/src/Spectrum.cpp
    core/src/Tonal.cpp
    core/src/Sync.cpp
    core/src/Recipe.cpp)

target_include_directories (spasix_core PUBLIC core/include)

if (MSVC)
    target_compile_options (spasix_core PRIVATE /W4 /permissive-)
    target_compile_definitions (spasix_core PUBLIC _USE_MATH_DEFINES NOMINMAX)
else()
    target_compile_options (spasix_core PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------- tests
if (SPASIX_BUILD_TESTS)
    enable_testing()
    add_executable (spasix_tests tests/CoreTests.cpp)
    target_link_libraries (spasix_tests PRIVATE spasix_core)
    add_test (NAME core COMMAND spasix_tests)
endif()

# ---------------------------------------------------------------- desktop app
if (SPASIX_BUILD_APP)
    add_subdirectory (app)
endif()
