cmake_minimum_required(VERSION 3.22)

project(Levee VERSION 1.2.0 LANGUAGES C CXX)

# Product identity, shared by the plug-in and the plug-in tests (so the tests check the real values).
set(LV_PRODUCT_NAME "Levee")
set(LV_COMPANY_NAME "LowKei Audio")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Static MSVC runtime: end users do not need the VC++ redistributable,
# a common cause of "plugin failed to load" in FL Studio and Serato.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Deterministic floating point: never fuse a*b+c into a multiply-add (FMA). GCC fuses by
# default when the target CPU has FMA, and may fuse differently in different inlined copies
# of the same code, so identical inputs stop giving bit-identical outputs. Levee promises
# bit-exact repeatability (playback == bounce == Fill's offline render), so fusion is off
# for every target. MSVC does not fuse unless asked (/fp:contract).
if(NOT MSVC)
    add_compile_options(-ffp-contract=off)
endif()

option(LV_BUILD_PLUGIN "Build the JUCE plugin targets (VST3 + CLAP + Standalone)" ON)
option(LV_BUILD_CLAP   "Add the CLAP format (clap-juce-extensions)" ON)
option(LV_BUILD_TESTS  "Build the unit tests" ON)

# ---------------------------------------------------------------------------
# DSP core: plain C++, no JUCE. Unit-tested on its own; the plugin wraps it.
# ---------------------------------------------------------------------------
add_library(LeveeDSP STATIC
    Source/DSP/LeveeEngine.cpp
    Source/DSP/Loudness.cpp
    Source/DSP/Fill.cpp)

target_include_directories(LeveeDSP PUBLIC Source)
set_target_properties(LeveeDSP PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(LeveeDSP PRIVATE /W4)
else()
    target_compile_options(LeveeDSP PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# Plugin (JUCE 8, same version as the rest of the LowKei Audio family)
# ---------------------------------------------------------------------------
if(LV_BUILD_PLUGIN)
    # Point LV_JUCE_PATH / LV_CLAP_JUCE_PATH at local checkouts to skip the downloads.
    set(LV_JUCE_PATH "" CACHE PATH "Optional local JUCE checkout")
    set(LV_CLAP_JUCE_PATH "" CACHE PATH "Optional local clap-juce-extensions checkout")

    include(FetchContent)
    if(LV_JUCE_PATH)
        add_subdirectory(${LV_JUCE_PATH} JUCE)
    else()
        FetchContent_Declare(JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG        8.0.15
            GIT_SHALLOW    ON)
        FetchContent_MakeAvailable(JUCE)
    endif()

    if(LV_BUILD_CLAP)
        if(LV_CLAP_JUCE_PATH)
            add_subdirectory(${LV_CLAP_JUCE_PATH} clap-juce-extensions EXCLUDE_FROM_ALL)
        else()
            # Pinned commit (same as the rest of the family): the 0.26.0 release predates JUCE
            # 8.0.11's juce_audio_processors_headless split and fails to compile with 8.0.15.
            FetchContent_Declare(clap-juce-extensions
                GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
                GIT_TAG        7adee3a1bd4684d4caa5601100e364abccff4b4d
                GIT_SUBMODULES_RECURSE ON)
            FetchContent_MakeAvailable(clap-juce-extensions)
        endif()
    endif()

    # Shared plugin-layer sources (used by the plugin and its test app).
    set(LV_PLUGIN_SOURCES
        Source/PluginProcessor.cpp
        Source/Params/ParameterLayout.cpp
        Source/State/StateSchema.cpp
        Source/State/MidiLearn.cpp
        Source/Presets/PresetManager.cpp
        Source/Presets/FactoryPresets.cpp
        Source/Audition/AuditionPlayer.cpp
        Source/Audition/ReferencePlayer.cpp)

    set(LV_UI_SOURCES
        Source/PluginEditor.cpp
        Source/UI/Theme.cpp
        Source/UI/LeveeLookAndFeel.cpp
        Source/UI/Controls.cpp
        Source/UI/HeaderBar.cpp
        Source/UI/RiverView.cpp
        Source/UI/ModuleViews.cpp
        Source/UI/AuditionStrip.cpp)

    juce_add_plugin(Levee
        COMPANY_NAME              "${LV_COMPANY_NAME}"   # vendor shown in DAW plugin lists
        COMPANY_WEBSITE           "https://lkshot.com"
        BUNDLE_ID                 com.lowkei.levee
        PLUGIN_MANUFACTURER_CODE  Lwki              # shared by every LowKei Audio plugin
        PLUGIN_CODE               Lvee              # permanent once released
        PRODUCT_NAME              "${LV_PRODUCT_NAME}"
        FORMATS                   VST3 Standalone
        IS_SYNTH                  FALSE
        NEEDS_MIDI_INPUT          TRUE              # MIDI learn
        NEEDS_MIDI_OUTPUT         FALSE
        IS_MIDI_EFFECT            FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        VST3_CATEGORIES           Fx Dynamics Mastering
        COPY_PLUGIN_AFTER_BUILD   FALSE)

    target_sources(Levee PRIVATE ${LV_PLUGIN_SOURCES} ${LV_UI_SOURCES})

    target_compile_definitions(Levee PUBLIC
        JUCE_USE_MP3AUDIOFORMAT=1      # standalone audition player opens MP3 loops
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(Levee
        PRIVATE
            LeveeDSP
            juce::juce_audio_utils
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)

    if(LV_BUILD_CLAP)
        clap_juce_extensions_plugin(TARGET Levee
            CLAP_ID       "com.lowkei.levee"
            CLAP_FEATURES audio-effect limiter mastering stereo)
    endif()

    # Plugin-level tests: real processor + editor, no host.
    if(LV_BUILD_TESTS)
        juce_add_console_app(LeveePluginTests PRODUCT_NAME "LeveePluginTests")
        target_sources(LeveePluginTests PRIVATE Tests/PluginTests.cpp ${LV_PLUGIN_SOURCES} ${LV_UI_SOURCES})
        target_include_directories(LeveePluginTests PRIVATE Source)
        target_compile_definitions(LeveePluginTests PRIVATE
            JucePlugin_Name="${LV_PRODUCT_NAME}"
            JucePlugin_Manufacturer="${LV_COMPANY_NAME}"
            JucePlugin_VersionString="${PROJECT_VERSION}"
            JUCE_MODAL_LOOPS_PERMITTED=1   # tests pump the message loop (latency updates, MIDI learn timer)
            JUCE_USE_MP3AUDIOFORMAT=1
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0)
        target_link_libraries(LeveePluginTests PRIVATE
            LeveeDSP
            juce::juce_audio_utils
            juce::juce_dsp
            juce::juce_recommended_config_flags)

        # Click checker (Tests/LeveeCheck.cpp): the real processor over every factory preset.
        juce_add_console_app(LeveeCheck PRODUCT_NAME "LeveeCheck")
        target_sources(LeveeCheck PRIVATE Tests/LeveeCheck.cpp ${LV_PLUGIN_SOURCES} ${LV_UI_SOURCES})
        target_include_directories(LeveeCheck PRIVATE Source)
        target_compile_definitions(LeveeCheck PRIVATE
            JucePlugin_Name="${LV_PRODUCT_NAME}"
            JucePlugin_Manufacturer="${LV_COMPANY_NAME}"
            JucePlugin_VersionString="${PROJECT_VERSION}"
            JUCE_USE_MP3AUDIOFORMAT=1
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0)
        target_link_libraries(LeveeCheck PRIVATE
            LeveeDSP
            juce::juce_audio_utils
            juce::juce_dsp
            juce::juce_recommended_config_flags)
    endif()
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(LV_BUILD_TESTS)
    enable_testing()
    add_executable(LeveeTests Tests/DspTests.cpp)
    target_link_libraries(LeveeTests PRIVATE LeveeDSP)
    add_test(NAME LeveeDSP COMMAND LeveeTests)

    if(LV_BUILD_PLUGIN)
        add_test(NAME LeveePlugin COMMAND LeveePluginTests)
        # Fails on any event sharper than 1.25x the sound's own (Tests/LeveeCheck.cpp).
        add_test(NAME LeveeClicks COMMAND LeveeCheck static)
        set_tests_properties(LeveeClicks PROPERTIES TIMEOUT 3600)
    endif()

    # Verdicts of the Linux pluginval wrapper (tools/run_pluginval_linux.py), checked
    # against real gdb logs. Needs only Python, so it runs in every CI job.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME PluginvalVerdicts
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/Tests/test_run_pluginval_linux.py)
    endif()
endif()
