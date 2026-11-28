cmake_minimum_required(VERSION 3.22)
project(SpectralStretch6 VERSION 6.0.0)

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

# NOTE: PLUGIN_CODE and PRODUCT_NAME differ from the old SineResynth build AND
# from the frozen specfreeze5 (SpSt), so all plugins can be installed and
# loaded side by side (task 00).
juce_add_plugin(SpectralStretch6
    COMPANY_NAME "CustomAudio"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD TRUE
    PLUGIN_MANUFACTURER_CODE Cust
    PLUGIN_CODE SpS6
    FORMATS VST3 Standalone
    PRODUCT_NAME "SpectralStretch6")

# The fork ships no custom UI (task 00): the editor is JUCE's default —
# the processor's createEditor() returns nullptr, so hosts fall back to
# their own default parameter editor (Bitwig) / JUCE's
# GenericAudioProcessorEditor (Standalone wrapper).
target_sources(SpectralStretch6
    PRIVATE
        Source/PluginProcessor.h
        Source/PluginProcessor.cpp
        Source/SpectralEngine.h
        Source/SpectralMath.h
        Source/PartialBank.h
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Shaping.cpp)

target_compile_definitions(SpectralStretch6
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(SpectralStretch6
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
        target_compile_options(SpectralStretch6 PRIVATE /arch:AVX2)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")   # clang-cl
            target_compile_options(SpectralStretch6 PRIVATE -mfma)
        endif()
    else()
        target_compile_options(SpectralStretch6 PRIVATE -mavx2 -mfma)
    endif()
endif()

# Optional offline test tool (synthetic test suite + WAV rendering, no plugin host needed):
#   cmake -B build -DSPECTRALSTRETCH_BUILD_TESTS=ON
option(SPECTRALSTRETCH_BUILD_TESTS "Build the offline test tool" OFF)
if(SPECTRALSTRETCH_BUILD_TESTS)
    # run_tests.cpp compares the engine against tests/SpectralEngineOLD.h (the frozen v4 engine)
    find_package(Threads REQUIRED)
    add_executable(SpectralStretch6Tests
        Source/run_tests.cpp
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Shaping.cpp)
    target_link_libraries(SpectralStretch6Tests
        PRIVATE
            Threads::Threads)
    # (task 05a) the real-material benchmark (tests/data/prog-amen-8a.wav) finds its data here;
    # the absolute reconstruction baseline is the small golden file tests/reconstruction-baseline.txt
    target_compile_definitions(SpectralStretch6Tests PRIVATE
        TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
        TEST_BASELINE_FILE="${CMAKE_CURRENT_SOURCE_DIR}/tests/reconstruction-baseline.txt")
    enable_testing()
    add_test(NAME engine_tests COMMAND SpectralStretch6Tests)

    # vst3smoke (task 20): host-side in-process load of the built VST3 bundle —
    # discover, instantiate, parameter round-trip, render 1 s, and run the
    # editor-creation path a host executes at startup (createView ->
    # processor::createEditor()). Headless-safe: it never creates a
    # ComponentPeer. Needs the plugin target.
    #
    # (task 00) the fork ships no custom UI: the processor's createEditor()
    # returns nullptr, so the smoke test asserts that instead — the plugin
    # reports "no editor" to the host (host falls back to its own default
    # UI), and JUCE's own default parameter-list editor
    # (GenericAudioProcessorEditor, the standalone wrapper's fallback) is
    # built and sized directly as the meaningful headless-safe invariant.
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
        Source/Shaping.cpp)
    target_compile_definitions(vst3smoke
        PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_PLUGINHOST_VST3=1
            JUCE_VST3_CAN_REPLACE_VST2=0
            JucePlugin_Name="SpectralStretch6")
    target_link_libraries(vst3smoke
        PRIVATE
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
    add_dependencies(vst3smoke SpectralStretch6_VST3)
    add_test(NAME vst3smoke
             COMMAND vst3smoke "${CMAKE_BINARY_DIR}/SpectralStretch6_artefacts/VST3/SpectralStretch6.vst3"
                            "${CMAKE_BINARY_DIR}")
    if(SPECTRALSTRETCH_AVX2 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
        if(MSVC)
            target_compile_options(SpectralStretch6Tests PRIVATE /arch:AVX2)
            target_compile_options(vst3smoke PRIVATE /arch:AVX2)
        else()
            target_compile_options(SpectralStretch6Tests PRIVATE -mavx2 -mfma)
            target_compile_options(vst3smoke PRIVATE -mavx2 -mfma)
        endif()
    endif()
endif()
