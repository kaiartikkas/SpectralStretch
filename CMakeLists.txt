cmake_minimum_required(VERSION 3.22)
project(SpectralStretch VERSION 0.2.0)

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

# NOTE: PLUGIN_CODE and PRODUCT_NAME are unique, so SpectralStretch (SpS7)
# can be installed and loaded side by side with the frozen SpectralStretch5
# (SpSt) and the engine-only SpectralStretch6 (SpS6).
#
# (task 25) Keep the post-build copy configurable: CI packages from the artefacts
# tree only and must not write into the runner's home directory.
option(SPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD
       "Copy the built VST3/Standalone into the user plugin folder after each build" ON)
juce_add_plugin(SpectralStretch
    COMPANY_NAME "CustomAudio"
    VERSION 0.2.0
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD ${SPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD}
    PLUGIN_MANUFACTURER_CODE Cust
    PLUGIN_CODE SpS7
    FORMATS VST3 Standalone
    PRODUCT_NAME "SpectralStretch")

# The fresh SpectralStretch UI (task 18): a real horizontal editor built
# from Source/Ui*.{h,cpp}. The processor's createEditor() returns it.
target_sources(SpectralStretch
    PRIVATE
        Source/PluginProcessor.h
        Source/PluginProcessor.cpp
        Source/SpectralEngine.h
        Source/SpectralMath.h
        Source/PartialBank.h
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Blur.cpp
        Source/Shaping.cpp
        Source/Leakage.cpp
        Source/LowBand.cpp
        Source/ClosePair.cpp
        Source/ClosePairFit.cpp
        Source/ClosePairFit.h
        Source/UiControlSpec.h
        Source/UiHistory.h
        Source/UiLookAndFeel.h
        Source/UiLookAndFeel.cpp
        Source/UiWaveform.h
        Source/UiWaveform.cpp
        Source/UiWaveformEnvelope.cpp
        Source/UiSpectrograph.h
        Source/UiSpectrograph.cpp
        Source/UiSpectroTrace.h
        Source/UiSpectroTrail.cpp
        Source/UiSpectroTrailDraw.cpp
        Source/UiGroupCard.h
        Source/UiGroupCard.cpp
        Source/UiHelpText.h
        Source/UiHelp.h
        Source/UiHelp.cpp
        Source/UiEditor.h
        Source/UiEditorLayout.cpp
        Source/UiEditorHelp.cpp
        Source/UiEditor.cpp)

target_compile_definitions(SpectralStretch
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(SpectralStretch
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

# (task 25) Architecture flags, shared by the plugin and every test target. MSVC gets
# /arch:AVX2 (which defines __AVX2__, so the SIMD bank compiles) plus /O2 outside Debug.
#
# Apple universal (task 25): a universal build on an Apple-Silicon runner reports
# CMAKE_SYSTEM_PROCESSOR=arm64, so a processor test alone would disable AVX2 for BOTH
# slices. The Intel slice is detected from CMAKE_OSX_ARCHITECTURES and gets
# -Xarch_x86_64 -mavx2 -Xarch_x86_64 -mfma: AppleClang applies those options to the
# x86_64 slice only, where they define __AVX2__/__FMA__, while the arm64 slice keeps the
# engine's existing scalar fallback (there is no NEON path). No lipo step is needed.
set(SST_AVX2_ARCH FALSE)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
    set(SST_AVX2_ARCH TRUE)
endif()
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    list(FIND CMAKE_OSX_ARCHITECTURES "x86_64" _sst_x86_slice)
    if(NOT _sst_x86_slice EQUAL -1)
        set(SST_AVX2_ARCH TRUE)
    endif()
endif()

set(SST_DSP_ARCH_FLAGS "")
if(SPECTRALSTRETCH_AVX2 AND SST_AVX2_ARCH)
    if(MSVC)
        # (task 10) /O2 next to /arch:AVX2: MSVC's multi-config generators do not pick up
        # the Release default above, and the DSP must not ship unoptimised. Debug keeps /Od.
        list(APPEND SST_DSP_ARCH_FLAGS /arch:AVX2 $<$<NOT:$<CONFIG:Debug>>:/O2>)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")   # clang-cl
            list(APPEND SST_DSP_ARCH_FLAGS -mfma)
        endif()
    elseif(APPLE AND CMAKE_OSX_ARCHITECTURES)
        # Universal build: Intel slice only. (A plain Intel Mac build also accepts this.)
        list(APPEND SST_DSP_ARCH_FLAGS -Xarch_x86_64 -mavx2 -Xarch_x86_64 -mfma)
    else()
        list(APPEND SST_DSP_ARCH_FLAGS -mavx2 -mfma)
    endif()
endif()

# (task 10) Keep scalar FP rounding identical to the unoptimised build: GCC/Clang default to
# -ffp-contract=fast at -O2/-O3, which fuses scalar a*b+c into a differently-rounded FMA
# (the SIMD bank keeps its explicit _mm256_fmadd_ps intrinsics either way). Without this the
# -O3 build moved three §1/§1b golden rows by up to 0.7 dB (clicks -0.67, quiet sine -0.32,
# FFT 8192 square -0.36) even though the algorithm is unchanged; with it, -O3 reproduces the
# -O0 renders BIT-FOR-BIT (the suite's §1/§1b lines are identical), so no baseline
# regeneration is needed and the change is provably audio-neutral.
#
# (task 25) This is applied to EVERY DSP target, with or without AVX2: before task 25 the
# test targets only got it inside the AVX2 branch, so an AVX2-off test build silently
# contracted differently. MSVC gets an explicit /fp:precise; /fp:fast is never added.
if(MSVC)
    set(SST_IEEE_FP_FLAGS /fp:precise)
else()
    set(SST_IEEE_FP_FLAGS -ffp-contract=off)
endif()

target_compile_options(SpectralStretch PRIVATE ${SST_DSP_ARCH_FLAGS} ${SST_IEEE_FP_FLAGS})

# Optional offline test tool (synthetic test suite + WAV rendering, no plugin host needed):
#   cmake -B build -DSPECTRALSTRETCH_BUILD_TESTS=ON
option(SPECTRALSTRETCH_BUILD_TESTS "Build the offline test tool" OFF)
if(SPECTRALSTRETCH_BUILD_TESTS)
    # run_tests.cpp compares the engine against tests/SpectralEngineOLD.h (the frozen v4 engine)
    find_package(Threads REQUIRED)
    add_executable(SpectralStretchTests
        Source/run_tests.cpp
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Blur.cpp
        Source/Shaping.cpp
        Source/Leakage.cpp
        Source/LowBand.cpp
        Source/ClosePair.cpp
        Source/ClosePairFit.cpp
        Source/ClosePairFit.h
    )
    target_link_libraries(SpectralStretchTests
        PRIVATE
            Threads::Threads)
    # (task 05a) the real-material benchmark (tests/data/prog-amen-8a.wav) finds its data here;
    # the absolute reconstruction baseline is the small golden file tests/reconstruction-baseline.txt
    target_compile_definitions(SpectralStretchTests PRIVATE
        TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
        TEST_BASELINE_FILE="${CMAKE_CURRENT_SOURCE_DIR}/tests/reconstruction-baseline.txt")
    enable_testing()
    add_test(NAME engine_tests COMMAND SpectralStretchTests)

    # vst3smoke (task 20): host-side in-process load of the built VST3 bundle —
    # discover, instantiate, parameter round-trip, render 1 s, and run the
    # editor-creation path a host executes at startup (createView ->
    # processor::createEditor()). Headless-safe: it never creates a
    # ComponentPeer. Needs the plugin target.
    #
    # (task 18) the plugin now ships the fresh SpectralStretch UI: the smoke
    # test asserts hasEditor() == true and creates/sizes/paints the real
    # editor into an Image.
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
        Source/Blur.cpp
        Source/Shaping.cpp
        Source/Leakage.cpp
        Source/LowBand.cpp
        Source/ClosePair.cpp
        Source/ClosePairFit.cpp
        Source/ClosePairFit.h
        Source/UiControlSpec.h
        Source/UiHistory.h
        Source/UiLookAndFeel.h
        Source/UiLookAndFeel.cpp
        Source/UiWaveform.h
        Source/UiWaveform.cpp
        Source/UiWaveformEnvelope.cpp
        Source/UiSpectrograph.h
        Source/UiSpectrograph.cpp
        Source/UiSpectroTrace.h
        Source/UiSpectroTrail.cpp
        Source/UiSpectroTrailDraw.cpp
        Source/UiGroupCard.h
        Source/UiGroupCard.cpp
        Source/UiHelpText.h
        Source/UiHelp.h
        Source/UiHelp.cpp
        Source/UiEditor.h
        Source/UiEditorLayout.cpp
        Source/UiEditorHelp.cpp
        Source/UiEditor.cpp)
    target_compile_definitions(vst3smoke
        PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_PLUGINHOST_VST3=1
            JUCE_VST3_CAN_REPLACE_VST2=0
            JucePlugin_Name="SpectralStretch")
    target_link_libraries(vst3smoke
        PRIVATE
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
    add_dependencies(vst3smoke SpectralStretch_VST3)
    # (task 10) JUCE puts the bundle under SpectralStretch_artefacts/<config>/ once a build
    # type is set (the old, no-build-type build wrote it straight into SpectralStretch_artefacts/),
    # so the smoke test must point at the config subdirectory - otherwise it would load a
    # stale bundle from a previous configure.
    add_test(NAME vst3smoke
             COMMAND vst3smoke "${CMAKE_BINARY_DIR}/SpectralStretch_artefacts/$<CONFIG>/VST3/SpectralStretch.vst3"
                            "${CMAKE_BINARY_DIR}")

    # gui_tests (task 18): the headless GUI contract. In-process, no
    # ComponentPeer: editor contract, every APVTS parameter bound, control
    # types (rotary dials / combos / toggle), combo selection sync for all
    # values, geometry (narrow right spectrograph, >=56 px square knobs,
    # in-bounds children), no zoom controls, ASCII-only visible text, and
    # advisory PNG snapshots at 960x540 / 1280x720 / 1600x900.
    add_executable(gui_tests
        Source/gui_tests.cpp
        Source/PluginProcessor.h
        Source/PluginProcessor.cpp
        Source/SpectralEngine.h
        Source/SpectralMath.h
        Source/PartialBank.h
        Source/EngineCore.cpp
        Source/Analysis.cpp
        Source/Partials.cpp
        Source/Blur.cpp
        Source/Shaping.cpp
        Source/Leakage.cpp
        Source/LowBand.cpp
        Source/ClosePair.cpp
        Source/ClosePairFit.cpp
        Source/ClosePairFit.h
        Source/UiControlSpec.h
        Source/UiHistory.h
        Source/UiLookAndFeel.h
        Source/UiLookAndFeel.cpp
        Source/UiWaveform.h
        Source/UiWaveform.cpp
        Source/UiWaveformEnvelope.cpp
        Source/UiSpectrograph.h
        Source/UiSpectrograph.cpp
        Source/UiSpectroTrace.h
        Source/UiSpectroTrail.cpp
        Source/UiSpectroTrailDraw.cpp
        Source/UiGroupCard.h
        Source/UiGroupCard.cpp
        Source/UiHelpText.h
        Source/UiHelp.h
        Source/UiHelp.cpp
        Source/UiEditor.h
        Source/UiEditorLayout.cpp
        Source/UiEditorHelp.cpp
        Source/UiEditor.cpp)
    target_compile_definitions(gui_tests
        PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0
            JucePlugin_Name="SpectralStretch"
            GUI_SNAPSHOT_DIR="${CMAKE_BINARY_DIR}/gui-snapshots"
            TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
            GUI_DOCS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/docs")
    target_link_libraries(gui_tests
        PRIVATE
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
    add_test(NAME gui_tests COMMAND gui_tests)

    # (task 25) Same architecture + IEEE-FP flags as the plugin target, on every platform
    # (AVX2 on/off, MSVC/GCC/Clang, Apple universal). These are the exact flags the plugin
    # uses, so the tests measure the shipped engine.
    foreach(_sst_test_target SpectralStretchTests vst3smoke gui_tests)
        target_compile_options(${_sst_test_target} PRIVATE
            ${SST_DSP_ARCH_FLAGS} ${SST_IEEE_FP_FLAGS})
    endforeach()
endif()
