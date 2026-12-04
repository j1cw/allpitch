#!/bin/bash

# ---------------------------------------------------------------
# build.sh
# Simple build script for the Pitch Shifter Plugin.
#
# HOW TO USE:
#   1. Open Terminal
#   2. Drag this file into the Terminal window (it fills in the path)
#   3. Press Enter
#
# OR run it from VS Code's terminal:
#   bash build.sh
# ---------------------------------------------------------------

# Stop the script immediately if anything goes wrong
set -euo pipefail

# Release by default (optimised, no debug asserts). BUILD_TYPE=Debug bash build.sh for a debug build.
BUILD_TYPE="${BUILD_TYPE:-Release}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${ALLPITCH_BUILD_DIR:-/private/tmp/AllPitch-build}"
COMPONENT_DIR="$HOME/Library/Audio/Plug-Ins/Components"
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_CACHE_FILE="$HOME/Library/Caches/AudioUnitCache/com.apple.audiounits.cache"
CANONICAL_COMPONENT="$BUILD_DIR/AllPitch_artefacts/${BUILD_TYPE}/AU/AllPitch.component"
CANONICAL_VST3="$BUILD_DIR/AllPitch_artefacts/${BUILD_TYPE}/VST3/AllPitch.vst3"
LEGACY_INSTALLED_COMPONENT="$COMPONENT_DIR/PitchShifterPlugin.component"

echo ""
echo "================================================"
echo "  AllPitch — Build Script"
echo "================================================"
echo ""

# Where is JUCE? Change this if you put JUCE somewhere different.
# You can also run:
#   ALLPITCH_JUCE_PATH=/path/to/JUCE bash build.sh
JUCE_PATH="${ALLPITCH_JUCE_PATH:-$HOME/JUCE}"

# Check JUCE exists at that path
if [ ! -d "$JUCE_PATH" ]; then
    echo "❌ ERROR: JUCE not found at: $JUCE_PATH"
    echo ""
    echo "   Please download JUCE from https://juce.com/get-juce/"
    echo "   and place the JUCE folder at: $JUCE_PATH"
    echo "   OR edit JUCE_PATH in this build.sh file."
    exit 1
fi

echo "✅ JUCE found at: $JUCE_PATH"
echo "🔨 Build directory: $BUILD_DIR"
echo ""

# Create build folder if it doesn't exist
mkdir -p "$BUILD_DIR"

if [ -f "$BUILD_DIR/CMakeCache.txt" ] && grep -q "PitchShifterPlugin" "$BUILD_DIR/CMakeCache.txt"; then
    echo "🧹 Removing stale PitchShifterPlugin CMake cache..."
    rm -f "$BUILD_DIR/CMakeCache.txt"
fi

echo "🧹 Removing stale legacy PitchShifterPlugin artefacts..."
rm -rf \
    "$BUILD_DIR/PitchShifterPlugin_artefacts" \
    "$BUILD_DIR/CMakeFiles/PitchShifterPlugin.dir" \
    "$BUILD_DIR/CMakeFiles/PitchShifterPlugin_AU.dir" \
    "$BUILD_DIR/CMakeFiles/PitchShifterPlugin_All.dir"

echo "🔧 Configuring project with CMake..."
cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" \
    -DJUCE_PATH="$JUCE_PATH" \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -G "Unix Makefiles"

echo ""
echo "🔨 Building plugin..."
cmake --build "$BUILD_DIR" --config "$BUILD_TYPE" --target AllPitch_AU AllPitch_VST3 -- -j4

echo ""
echo "================================================"
echo "  ✅ Build complete!"
echo "================================================"
echo ""

if [ -d "$CANONICAL_COMPONENT" ]; then
    echo "📦 AllPitch found. Installing (AU + VST3)..."
    mkdir -p "$COMPONENT_DIR" "$VST3_DIR"
    rm -rf "$LEGACY_INSTALLED_COMPONENT"
    rm -rf "$COMPONENT_DIR/AllPitch.component"
    cp -R "$CANONICAL_COMPONENT" "$COMPONENT_DIR/"
    if [ -d "$CANONICAL_VST3" ]; then
        rm -rf "$VST3_DIR/AllPitch.vst3"
        cp -R "$CANONICAL_VST3" "$VST3_DIR/"
    fi

    echo "🧹 Refreshing Audio Unit registrar cache..."
    rm -f "$AU_CACHE_FILE"
    killall AudioComponentRegistrar >/dev/null 2>&1 || true

    echo ""
    echo "================================================"
    echo "  ✅ Plugin installed!"
    echo "================================================"
    echo ""
    if ps -ax -o command= | grep -q "[L]ogic Pro.app"; then
        echo "  ⚠️  Logic Pro is currently running and may still have the old UI loaded."
        echo ""
    fi
    echo "  Next steps:"
    echo "  1. Quit Logic Pro completely (if it is open)"
    echo "  2. Reopen Logic Pro"
    echo "  3. Load ION PLUGINS: AllPitch on a track"
    echo ""
else
    echo "⚠️  Expected component was not found: $CANONICAL_COMPONENT"
    echo "   Check the build output above for errors."
    exit 1
fi
