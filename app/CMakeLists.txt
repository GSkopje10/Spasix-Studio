include (FetchContent)

# JUCE 8 (AGPLv3 / commercial dual licence - see docs/BUILDING.md)
FetchContent_Declare (JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.9
    GIT_SHALLOW    ON)
FetchContent_MakeAvailable (JUCE)

juce_add_gui_app (SpasiXStudio
    PRODUCT_NAME "SpasiX Studio"
    COMPANY_NAME "SpasiX"
    BUNDLE_ID    com.spasix.studio
    VERSION      ${PROJECT_VERSION}
    NEEDS_CURL   FALSE
    NEEDS_WEB_BROWSER FALSE
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "SpasiX Studio records your voice and instruments."
    ICON_BIG     ${CMAKE_CURRENT_SOURCE_DIR}/Assets/logo.png
    ICON_SMALL   ${CMAKE_CURRENT_SOURCE_DIR}/Assets/logo_small.png)

juce_add_binary_data (SpasiXAssets SOURCES Assets/logo_header.png)

juce_generate_juce_header (SpasiXStudio)

target_sources (SpasiXStudio PRIVATE
    Source/Main.cpp
    Source/AudioEngine.cpp
    Source/StudioTheme.cpp
    Source/MainComponent.cpp
    Source/SetupPage.cpp
    Source/RecordPage.cpp
    Source/CoachPage.cpp
    Source/MixPage.cpp
    Source/MasterPage.cpp
    Source/GuideOverlay.cpp
    Source/OutputBridge.cpp
    Source/ScarlettPanel.cpp
    Source/Timeline.cpp
    Source/BandPage.cpp
    Source/SoundPage.cpp
    Source/PresetLibrary.cpp
    Source/VideoTools.cpp
    Source/PoolPage.cpp
    Source/KaraokePage.cpp
    Source/SystemCapture.cpp
    Source/HardLink.cpp)

# the GitHub build number (v0.3.N): the in-app updater compares it with the newest release
set (SPASIX_BUILD_NUMBER "$ENV{GITHUB_RUN_NUMBER}")
if (NOT SPASIX_BUILD_NUMBER)
    set (SPASIX_BUILD_NUMBER 0)
endif()

target_compile_definitions (SpasiXStudio PRIVATE
    SPASIX_BUILD_NUMBER=${SPASIX_BUILD_NUMBER}
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:SpasiXStudio,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:SpasiXStudio,JUCE_VERSION>"
    JUCE_WASAPI=1
    JUCE_DIRECTSOUND=1
    JUCE_USE_MP3AUDIOFORMAT=1           # backing tracks in MP3
    JUCE_USE_WINDOWS_MEDIA_FORMAT=1     # ...and M4A/WMA on Windows
    JUCE_PLUGINHOST_VST3=1)             # FabFilter, Ozone, Waves... (the user's own installed VST3 plugins)

# crash reports name the functions: build the symbol file (.pdb) for the release too (it ships next to the exe)
if (MSVC)
    target_compile_options (SpasiXStudio PRIVATE $<$<CONFIG:Release>:/Zi>)
    target_link_options (SpasiXStudio PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
endif()

if (WIN32 AND SPASIX_ENABLE_ASIO)
    if (NOT EXISTS "${SPASIX_ASIO_SDK_DIR}/common/iasiodrv.h")
        message (FATAL_ERROR "SPASIX_ENABLE_ASIO is ON but SPASIX_ASIO_SDK_DIR does not point at the ASIO SDK (expected common/iasiodrv.h)")
    endif()
    target_compile_definitions (SpasiXStudio PRIVATE JUCE_ASIO=1)
    target_include_directories (SpasiXStudio PRIVATE "${SPASIX_ASIO_SDK_DIR}/common")
endif()

target_link_libraries (SpasiXStudio
    PRIVATE
        spasix_core
        SpasiXAssets
        juce::juce_audio_utils
        juce::juce_audio_devices
        juce::juce_audio_formats
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Headless engine test (local only): cmake -DSPASIX_ENGINE_TEST=ON
option (SPASIX_ENGINE_TEST "Build the headless audio engine test" OFF)
if (SPASIX_ENGINE_TEST)
    juce_add_console_app (SpasiXEngineTest PRODUCT_NAME "SpasiX Engine Test")
    juce_generate_juce_header (SpasiXEngineTest)
    target_sources (SpasiXEngineTest PRIVATE
        ../tests/EngineTest.cpp Source/AudioEngine.cpp Source/VideoTools.cpp Source/OutputBridge.cpp Source/SystemCapture.cpp Source/HardLink.cpp)
    target_include_directories (SpasiXEngineTest PRIVATE Source)
    target_compile_definitions (SpasiXEngineTest PRIVATE SPASIX_ENGINE_TEST=1 JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries (SpasiXEngineTest PRIVATE spasix_core juce::juce_audio_utils juce::juce_audio_devices juce::juce_audio_formats
                           PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()
