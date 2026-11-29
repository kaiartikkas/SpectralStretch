cmake_minimum_required(VERSION 3.22)
project(SpectralStretch6 VERSION 6.0.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# (task 10, P0-1) The DSP must never ship at -O0. Before this the project set no build type
# at all, so flags.make carried only -std/-mavx2/-Wall and the whole engine (plugin + test
# binary) was compiled unoptimised. Default to Release (GCC/Clang: -O3 -DNDEBUG) when the
# caller did not choose a build type; single-config generators only. -O3 was picked over -O2
# by measurement (see architecture.md §7b): 1.9 -> 1.6 % of one core on sine 440,
# 2.2 -> 1.9 % on the 40-harmonic saw, 7.5 -> 7.2 % on noise + residual 50 %, at 48 kHz.
# Both levels reproduce the -O0 render bit-for-bit WITH the -ffp-contract=off below; -O2
# without it moves two §1 rows by >1 dB (that flag is not optional).
# No -ffast-math: the suite's determinism/bit-exact invariants and the wet-vs-dry golden
# baseline rely on IEEE semantics.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type (default Release: the DSP must not ship at -O0)" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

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
        Source/SineLimiterBands.h
        Source/PartialBank.h
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Shaping.cpp
        Source/Leakage.cpp)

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

# (task 10) Keep scalar FP rounding identical to the unoptimised build: GCC/Clang default to
# -ffp-contract=fast at -O2/-O3, which fuses scalar a*b+c into a differently-rounded FMA
# (the SIMD bank keeps its explicit _mm256_fmadd_ps intrinsics either way). Without this the
# -O3 build moved three §1/§1b golden rows by up to 0.7 dB (clicks -0.67, quiet sine -0.32,
# FFT 8192 square -0.36) even though the algorithm is unchanged; with it, -O3 reproduces the
# -O0 renders BIT-FOR-BIT (the suite's §1/§1b lines are identical), so no baseline
# regeneration is needed and the change is provably audio-neutral. On MSVC /fp:precise (the
# default) is the equivalent; /O2 is added above.
if(NOT MSVC)
    target_compile_options(SpectralStretch6 PRIVATE -ffp-contract=off)
endif()
if(SPECTRALSTRETCH_AVX2 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
    if(MSVC)
        # (task 10) /O2 next to /arch:AVX2: MSVC's multi-config generators do not pick up
        # the Release default above, and the DSP must not ship unoptimised. Debug keeps /Od.
        target_compile_options(SpectralStretch6 PRIVATE /arch:AVX2 $<$<NOT:$<CONFIG:Debug>>:/O2>)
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
        Source/Shaping.cpp
        Source/Leakage.cpp)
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
        Source/SineLimiterBands.h
        Source/PartialBank.h
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Shaping.cpp
        Source/Leakage.cpp)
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
    # (task 10) JUCE puts the bundle under SpectralStretch6_artefacts/<config>/ once a build
    # type is set (the old, no-build-type build wrote it straight into SpectralStretch6_artefacts/),
    # so the smoke test must point at the config subdirectory - otherwise it would load a
    # stale bundle from a previous configure.
    add_test(NAME vst3smoke
             COMMAND vst3smoke "${CMAKE_BINARY_DIR}/SpectralStretch6_artefacts/$<CONFIG>/VST3/SpectralStretch6.vst3"
                            "${CMAKE_BINARY_DIR}")
    if(SPECTRALSTRETCH_AVX2 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
        if(MSVC)
            target_compile_options(SpectralStretch6Tests PRIVATE /arch:AVX2 $<$<NOT:$<CONFIG:Debug>>:/O2>)
            target_compile_options(vst3smoke PRIVATE /arch:AVX2 $<$<NOT:$<CONFIG:Debug>>:/O2>)
        else()
            target_compile_options(SpectralStretch6Tests PRIVATE -mavx2 -mfma)
            target_compile_options(vst3smoke PRIVATE -mavx2 -mfma)
            # (task 10) same IEEE-rounding guarantee as the plugin target above
            target_compile_options(SpectralStretch6Tests PRIVATE -ffp-contract=off)
            target_compile_options(vst3smoke PRIVATE -ffp-contract=off)
        endif()
    endif()
endif()
