cmake_minimum_required(VERSION 3.22)
project(SpectralStretch5 VERSION 5.0.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Point to your local JUCE installation if not fetched via FetchContent
# add_subdirectory(/path/to/JUCE JUCE)
include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
)
FetchContent_MakeAvailable(JUCE)

# NOTE: PLUGIN_CODE and PRODUCT_NAME differ from the old SineResynth build,
# so both plugins can be installed and loaded side by side.
juce_add_plugin(SpectralStretch5
    COMPANY_NAME "CustomAudio"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD TRUE
    PLUGIN_MANUFACTURER_CODE Cust
    PLUGIN_CODE SpSt
    FORMATS VST3 Standalone
    PRODUCT_NAME "SpectralStretch5")

target_sources(SpectralStretch5
    PRIVATE
        Source/PluginProcessor.h
        Source/PluginProcessor.cpp
        Source/SpectralEngine.h
        Source/SpectralMath.h
        Source/PartialBank.h
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Shaping.cpp
        Source/UiTheme.h
        Source/UiTheme.cpp
        Source/UiControls.h
        Source/UiControls.cpp
        Source/UiEditor.h
        Source/UiEditor.cpp
        Source/UiSpectrum.h
        Source/UiSpectrum.cpp
        Source/UiPlayhead.h
        Source/UiPlayhead.cpp)

target_compile_definitions(SpectralStretch5
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(SpectralStretch5
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# AVX2 + FMA makes the sine bank ~2-3x faster. Needs a CPU from 2013 or newer
# (your Ryzen 9 9950X3D is fine). Turn OFF to build a portable binary; the engine
# then falls back to plain C++ automatically.
option(SPECTRALSTRETCH_AVX2 "Compile the DSP with AVX2/FMA" ON)
if(SPECTRALSTRETCH_AVX2 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
    if(MSVC)
        target_compile_options(SpectralStretch5 PRIVATE /arch:AVX2)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")   # clang-cl
            target_compile_options(SpectralStretch5 PRIVATE -mfma)
        endif()
    else()
        target_compile_options(SpectralStretch5 PRIVATE -mavx2 -mfma)
    endif()
endif()

# Optional offline test tool (synthetic test suite + WAV rendering, no plugin host needed):
#   cmake -B build -DSPECTRALSTRETCH_BUILD_TESTS=ON
option(SPECTRALSTRETCH_BUILD_TESTS "Build the offline test tool" OFF)
if(SPECTRALSTRETCH_BUILD_TESTS)
    # run_tests.cpp compares the engine against tests/SpectralEngineOLD.h (the frozen v4 engine)
    find_package(Threads REQUIRED)
    add_executable(SpectralStretch5Tests
        Source/run_tests.cpp
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Shaping.cpp)
    target_link_libraries(SpectralStretch5Tests
        PRIVATE
            Threads::Threads)
    enable_testing()
    add_test(NAME engine_tests COMMAND SpectralStretch5Tests)

    # vst3smoke (task 20): host-side in-process load of the built VST3 bundle —
    # discover, instantiate, render 1 s, and run the exact editor-creation
    # sequence that crashed at Bitwig startup (createView -> editor ctor).
    # Headless-safe: it never creates a ComponentPeer. Needs the plugin target.
    #
    # (task 01) the plugin's own processor + UI sources are ALSO compiled
    # into this binary: phase 5 constructs the SpectralStretchEditor
    # directly and dumps/asserts its component tree at three sizes. That
    # is possible because JUCE dlopen()s the VST3 .so with RTLD_LOCAL
    # (juce_SharedCode_posix.h:1076), so the two copies of the plugin
    # classes (executable vs .so) never mix. Still headless-safe.
    add_executable(vst3smoke
        Source/vst3smoke.cpp
        Source/PluginProcessor.h
        Source/PluginProcessor.cpp
        Source/SpectralEngine.h
        Source/SpectralMath.h
        Source/PartialBank.h
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Shaping.cpp
        Source/UiTheme.h
        Source/UiTheme.cpp
        Source/UiControls.h
        Source/UiControls.cpp
        Source/UiEditor.h
        Source/UiEditor.cpp
        Source/UiSpectrum.h
        Source/UiSpectrum.cpp
        Source/UiPlayhead.h
        Source/UiPlayhead.cpp)
    target_compile_definitions(vst3smoke
        PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_PLUGINHOST_VST3=1
            JUCE_VST3_CAN_REPLACE_VST2=0
            # the plugin sources (task 01 phase 5) use this generated macro:
            JucePlugin_Name="SpectralStretch5")
    target_link_libraries(vst3smoke
        PRIVATE
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
    add_dependencies(vst3smoke SpectralStretch5_VST3)
    add_test(NAME vst3smoke
             COMMAND vst3smoke "${CMAKE_BINARY_DIR}/SpectralStretch5_artefacts/VST3/SpectralStretch5.vst3"
                            "${CMAKE_BINARY_DIR}")
    if(SPECTRALSTRETCH_AVX2 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
        if(MSVC)
            target_compile_options(SpectralStretch5Tests PRIVATE /arch:AVX2)
            target_compile_options(vst3smoke PRIVATE /arch:AVX2)
        else()
            target_compile_options(SpectralStretch5Tests PRIVATE -mavx2 -mfma)
            target_compile_options(vst3smoke PRIVATE -mavx2 -mfma)
        endif()
    endif()
endif()
