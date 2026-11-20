LowKei Levee

A true-peak mastering limiter and loudness maximizer from LowKei Audio: VST3, CLAP and a Windows
standalone app, built with JUCE 8.

Pick where the song is going, play the loudest part, press FILL: Levee runs the real limiter on what
it heard and sets Push to land on the loudness target. Around that:

-   The levee: a lookahead limiter that cannot overshoot by construction, true-peak detection, a
    Crest guard stage for residual inter-sample peaks, and five styles (Clear, Punch, Loud, Glue,
    Safe).
-   Spillway: an oversampled (2x / 4x / 8x) soft clipper in front of the limiter.
-   Loudness: ITU-R BS.1770-4 / EBU R128 metering (momentary, short-term, integrated, LRA, true
    peak, PLR).
-   Downstream: what Spotify, Apple Music, YouTube, TIDAL, Amazon and Deezer will do to the song,
    with a Preview for each.
-   Match: a loudness-matched compare. Overflow: hear only what the levee holds back. Neither ever
    reaches an offline render.
-   Family features: Easy / Pro views, factory and user presets, A/B, MIDI learn, light and dark
    themes, a Windows installer.

The user guide is docs/README.md and the design document is docs/Levee_Design_Doc.md. Both are also
included as .txt and .pdf.

----------------------------------------------------------------------------------------------------

Building

Requirements: CMake 3.22+, a C++20 compiler (Visual Studio 2022 on Windows), Git. JUCE 8.0.15 and
clap-juce-extensions are fetched automatically.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release --parallel
    ctest --test-dir build -C Release --output-on-failure

  Option                            Default   Effect
  --------------------------------- --------- ------------------------------------------------------------------------------------
  LV_BUILD_PLUGIN                   ON        The JUCE plug-in targets. OFF builds and tests only the JUCE-free DSP core (fast).
  LV_BUILD_CLAP                     ON        Adds the CLAP format
  LV_BUILD_TESTS                    ON        LeveeTests (DSP) and LeveePluginTests (processor + editor)
  LV_JUCE_PATH, LV_CLAP_JUCE_PATH   empty     Local checkouts instead of downloads

On Linux, the plugin tests need a display: xvfb-run -a ctest --test-dir build. Set
LV_SNAPSHOT_DIR=/some/folder to also write editor screenshots (Easy and Pro, dark and light).

Artefacts land in build/Levee_artefacts/Release/ (VST3/Levee.vst3, CLAP/Levee.clap,
Standalone/Levee.exe).

----------------------------------------------------------------------------------------------------

Repository layout

  Path                          What
  ----------------------------- -------------------------------------------------------------------------------------------------------------
  Source/DSP/                   The engine, with no JUCE dependency: LeveeEngine, Limiter, Spillway, TruePeak, Loudness, Fill, Downstream
  Source/Params/                Parameter IDs (permanent once released) and the layout
  Source/State/                 Family infrastructure: SoundChangeGate, StateGuard, state schema, MIDI learn
  Source/Presets/               Preset manager and the factory library
  Source/UI/                    Theme, look and feel, controls, the River, the module views, the header
  Source/Audition/              The standalone audition player
  Tests/                        DSP tests, plugin tests, the pluginval wrapper test
  installer/Levee.iss           Inno Setup installer (VST3, CLAP, standalone, README)
  tools/                        build_docs.py (.md to .txt and .pdf), run_pluginval_linux.py
  .github/workflows/build.yml   CI: DSP tests, Linux plugin tests + pluginval, Windows build + validators + installer, self-tagging release

----------------------------------------------------------------------------------------------------

Releasing

Releases are self-tagging, as in Breakwater: nobody pushes a tag.

1.  Bump the version in CMakeLists.txt: project(Levee VERSION x.y.z ...).
2.  Merge to main.
3.  When every CI job passes, the release job creates the tag vx.y.z on that commit and publishes
    the GitHub release with Levee-x.y.z-Windows-Setup.exe.

Pushing to main without a version bump publishes nothing. If the release job reports 403 Resource
not accessible by integration, set Settings > Actions > General > Workflow permissions to Read and
write permissions for the LowKei-Audio organization or this repository.

To rebuild the docs after editing a .md file: python3 tools/build_docs.py (needs pandoc and
wkhtmltopdf).

----------------------------------------------------------------------------------------------------

Notes

-   The plugin code Lvee, the manufacturer code Lwki and every parameter ID are permanent once
    released: hosts save sessions against them.
-   The installers are not code-signed yet (deferred across the LowKei family).
-   macOS builds are not part of v1.

© 2026 LowKei Audio
