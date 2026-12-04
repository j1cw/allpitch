# AllPitch

A free pitch shifter for vocals and samples, by ION Plugins. AU and VST3 for Mac, VST3 for Windows.

Download the installer at https://ionplugins.pages.dev/allpitch. This repository is the source code of that download.

## Controls

- **Pitch**: up or down by up to 12 semitones, in steps of 0.1.
- **Formant**: keeps a voice sounding like the same person when you shift it.
- **Chord**: adds harmony voices: a third, a fifth, an octave or a power chord.
- **Humanise** and **Wobble**: a slow pitch drift, from slow movement to vibrato.
- **Width**: spreads the shifted sound across the stereo field.
- **Tighten**: cuts the low end of the shifted sound only.
- **Mix** and **Gain Comp**: blend the original with the shifted sound at an even loudness.

## Building

You need CMake 3.22 or newer, Ninja, Xcode's command line tools and JUCE 8.0.13.

```sh
git clone --branch 8.0.13 https://github.com/juce-framework/JUCE.git ~/JUCE
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DALLPITCH_PORTABLE_RUBBERBAND=ON \
  -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build build --target AllPitch_AU AllPitch_VST3
```

The plugins end up in `build/AllPitch_artefacts/Release/`. Copy `AU/AllPitch.component` to
`~/Library/Audio/Plug-Ins/Components` and `VST3/AllPitch.vst3` to `~/Library/Audio/Plug-Ins/VST3`.

`-DALLPITCH_PORTABLE_RUBBERBAND=ON` downloads Rubber Band 4.0.0 and builds it into the plugin. This is how the
released installer is built. Without it, the build links Homebrew's `rubberband` instead (`brew install rubberband`).
Set `-DJUCE_PATH=...` if JUCE is somewhere other than `~/JUCE`.

## Building on Windows

You need CMake 3.22 or newer, Visual Studio 2022 or newer with the C++ tools, Git and JUCE 8.0.13.

```bat
git clone --branch 8.0.13 https://github.com/juce-framework/JUCE.git C:\JUCE
cmake -S . -B build -A x64 -DJUCE_PATH=C:\JUCE -DALLPITCH_PORTABLE_RUBBERBAND=ON
cmake --build build --config Release --target AllPitch_VST3
```

The plugin ends up in `build\AllPitch_artefacts\Release\VST3\AllPitch.vst3`. Copy that folder to
`C:\Program Files\Common Files\VST3`. The Windows installer on the site is this build, packaged with Inno Setup.

## License

AllPitch is free software under the GNU Affero General Public License, version 3. See `LICENSE`.

It is built on:
- [JUCE](https://juce.com), used under the AGPLv3.
- [Rubber Band Library](https://breakfastquay.com/rubberband/) by Particular Programs, used under the GPL.
- The [Inter](https://github.com/rsms/inter) font, under the SIL Open Font License 1.1 (`Resources/fonts/OFL-Inter.txt`).
