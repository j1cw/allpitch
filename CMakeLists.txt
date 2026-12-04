cmake_minimum_required(VERSION 3.22...3.31)

project(AllPitch VERSION 1.0.0)

# ---------------------------------------------------------------
# STEP 1: Tell CMake where JUCE lives on your Mac.
# Change this path if you put JUCE somewhere different.
# ---------------------------------------------------------------
set(JUCE_PATH "$ENV{HOME}/JUCE" CACHE PATH "Path to JUCE")
add_subdirectory("${JUCE_PATH}" JUCE)

# ---------------------------------------------------------------
# STEP 2: Define the plugin.
# ---------------------------------------------------------------
juce_add_plugin(AllPitch

    # Basic plugin info
    COMPANY_NAME            "ION Plugins"
    PLUGIN_NAME             "AllPitch"
    BUNDLE_ID               "com.ionplugins.AllPitch"
    PLUGIN_MANUFACTURER_CODE "IONp"
    PLUGIN_CODE             "APch"
    DESCRIPTION             "A simple pitch shifter plugin"

    # Build as an Audio Unit (for Logic Pro) AND VST3.
    FORMATS                 AU VST3

    # These tell Logic Pro what kind of plugin this is:
    # 'aufx' = audio effect (not an instrument)
    IS_SYNTH                FALSE
    NEEDS_MIDI_INPUT        FALSE
    NEEDS_MIDI_OUTPUT       FALSE
    IS_MIDI_EFFECT          FALSE

    # Editor means "yes, this plugin has a visible window/UI"
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE

    # Version shown in Logic Pro
    VERSION                 "1.0.0"
)

# ---------------------------------------------------------------
# STEP 2b: Compile binary resources (images, fonts) into the plugin.
# Inter (SIL OFL) is the only typeface in the editor.
# ---------------------------------------------------------------
juce_add_binary_data(AllPitchResources
    SOURCES
        Resources/chrome_texture.png
        Resources/fonts/Inter-Regular.ttf
        Resources/fonts/Inter-Medium.ttf
        Resources/fonts/Inter-SemiBold.ttf
)

# ---------------------------------------------------------------
# STEP 3: Tell CMake which source files to compile.
# ---------------------------------------------------------------
target_sources(AllPitch
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/ui/MeridianLook.cpp
        Source/DSP/RubberBandEngine.cpp
)

# ---------------------------------------------------------------
# STEP 4: Rubber Band library — two ways to get it.
#
#   * DEFAULT (local Mac dev): link the Homebrew STATIC archive, exactly
#     as before. `bash build.sh` keeps working with zero changes.
#
#   * PORTABLE (cloud / cross-platform): configure with
#       -DALLPITCH_PORTABLE_RUBBERBAND=ON
#     to fetch Rubber Band's source and compile its self-contained
#     "single-file" build straight into the plugin. No Homebrew, no
#     libsamplerate — works on Windows AND Mac. (On Mac the single-file
#     build still uses Apple's Accelerate framework for its FFT, which is
#     a system framework present on every Mac.)
# ---------------------------------------------------------------
option(ALLPITCH_PORTABLE_RUBBERBAND
    "Fetch & compile Rubber Band from source instead of using Homebrew" OFF)

if(ALLPITCH_PORTABLE_RUBBERBAND)
    include(FetchContent)
    FetchContent_Declare(rubberband
        GIT_REPOSITORY https://github.com/breakfastquay/rubberband.git
        GIT_TAG        v4.0.0
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(rubberband)

    # Compile Rubber Band's single-file unit directly into AllPitch.
    target_sources(AllPitch PRIVATE
        "${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp")
    target_include_directories(AllPitch PRIVATE "${rubberband_SOURCE_DIR}")

    if(APPLE)
        # vDSP FFT used by the single-file build on Apple platforms.
        target_link_libraries(AllPitch PRIVATE "-framework Accelerate")
    endif()

    if(WIN32)
        # Stop <windows.h> from defining min()/max() as macros — they
        # collide with Rubber Band's std::numeric_limits<...>::max() etc.
        target_compile_definitions(AllPitch PRIVATE NOMINMAX)
    endif()
else()
    # --- Original Homebrew static-link path (unchanged) ---
    find_library(RUBBERBAND_LIB
        NAMES librubberband.a
        PATHS /opt/homebrew/opt/rubberband/lib /opt/homebrew/lib /usr/local/lib
        REQUIRED)
    find_library(SAMPLERATE_LIB
        NAMES libsamplerate.a
        PATHS /opt/homebrew/opt/libsamplerate/lib /opt/homebrew/lib /usr/local/lib
        REQUIRED)
    find_path(RUBBERBAND_INCLUDE
        NAMES rubberband/RubberBandStretcher.h
        PATHS /opt/homebrew/include /usr/local/include
        REQUIRED)
    target_include_directories(AllPitch PRIVATE ${RUBBERBAND_INCLUDE})
    target_link_libraries(AllPitch PRIVATE
        ${RUBBERBAND_LIB}
        ${SAMPLERATE_LIB}
        "-framework Accelerate")
endif()

# ---------------------------------------------------------------
# STEP 5: Link JUCE modules.
# These are the JUCE "libraries" we use.
# (Rubber Band + its include path are wired up in STEP 4 above.)
# ---------------------------------------------------------------
target_link_libraries(AllPitch
    PRIVATE
        AllPitchResources
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_gui_basics
        juce::juce_dsp
        juce::juce_cryptography
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# ---------------------------------------------------------------
# STEP 6: Set C++ version to C++17 (modern and stable).
# ---------------------------------------------------------------
target_compile_features(AllPitch PRIVATE cxx_std_17)

# ---------------------------------------------------------------
# STEP 7: ccache — compiler cache.
#
# Wraps every compiler call. On a cache hit (file + flags + headers
# unchanged), it returns the stored object file in milliseconds.
# Works for C, C++, and Objective-C++ (JUCE .mm files) equally.
#
# Install once with:  brew install ccache
# After that, unchanged files recompile in <1 second instead of minutes.
# ---------------------------------------------------------------
find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_C_COMPILER_LAUNCHER       "${CCACHE_PROGRAM}")
    set(CMAKE_CXX_COMPILER_LAUNCHER     "${CCACHE_PROGRAM}")
    set(CMAKE_OBJC_COMPILER_LAUNCHER    "${CCACHE_PROGRAM}")
    set(CMAKE_OBJCXX_COMPILER_LAUNCHER  "${CCACHE_PROGRAM}")
    message(STATUS "ccache found — builds will be fast after the first compile.")
else()
    message(STATUS "ccache not found. Run: brew install ccache")
endif()

target_compile_definitions(AllPitch PRIVATE JUCE_VST3_CAN_REPLACE_VST2=0)
