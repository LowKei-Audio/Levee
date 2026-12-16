LowKei Levee

A true-peak mastering limiter and loudness maximizer from LowKei Audio: VST3, CLAP and a Windows
standalone app, built with JUCE 8.

Pick where the song is going, play the loudest part, press FILL: Levee runs the real limiter on what
it heard and sets Push to land on the loudness target. Around that:

-   The levee: a lookahead limiter that cannot overshoot by construction, true-peak detection, a
    Crest guard stage for residual inter-sample peaks, and seven styles (Clear, Punch, Loud, Glue,
    Safe, Smooth, Edge). Stereo link split into Transients and Release, and Mid/Side limiting (1.2)
    with the ceiling still guaranteed.
-   Spillway: an oversampled (2x / 4x / 8x) soft clipper in front of the limiter. Riverbed (1.2): a
    slow low-shelf limiter that keeps the bass from pumping under heavy limiting.
-   Loudness: ITU-R BS.1770-4 / EBU R128 metering (momentary, short-term, integrated, LRA, true
    peak, PLR).
-   Downstream: what Spotify (Normal and Loud), Apple Music, YouTube, TIDAL, Amazon and Deezer will
    do to the song, with a Preview for each (Spotify Loud runs its playback limiter).
-   Delivery Check: a badge that says whether the master is ready for its target (loudness, true
    peak, PLR, streaming turn-down), with a card of what to fix. Loudness History (Pro): the last
    minute against the target.
-   Match: a loudness-matched compare. Overflow: hear only what the levee holds back. REF (1.2): a
    reference track at the master's loudness. None ever reaches an offline render.
-   Family features: Easy / Pro views, factory and user presets, A/B, MIDI learn, light and dark
    themes, a Windows installer.

The user guide is docs/README.md and the design document is docs/Levee_Design_Doc.md. Both are also
included as .txt and .pdf.

  Status: 1.2.0 release.

Changes

  Version   Changes
  --------- -----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
  1.2.0     Mid/Side limiting, a reference track, Riverbed and Spotify Loud. Stereo M/S (Easy and Pro): the levee limits mid and side with the ceiling still guaranteed (each output is at most the mid peak plus the side peak), the sides giving way first so the centre keeps its punch; a Stereo change crossfades between levees over 15 ms. Reference track (Easy and Pro, Listen panel): LOAD REF and REF play a song you trust at the master's measured loudness, crossfaded; kept with the session, never in a preset, never in a bounce. Riverbed (Pro): a slow low-shelf limiter before the levee (Amount, Freq 40 to 250 Hz), cutting bass distortion when pushed hard (50 Hz, +10 dB: 3.98% to 0.27%); BED meter. Spotify Loud in Downstream, previewed through a model of Spotify's playback limiter. Presets: 12 new ones, appended (47). 1.0 and 1.1 sessions and presets open in L/R with Riverbed off; all 35 programs from 1.1 render bit-identical. Click check: 2,068 events over 47 presets, 0 clicks, worst 1.09x.
  1.1.0     Delivery Check, Loudness History, two new styles, split stereo link, and no clicks anywhere. Delivery Check: a badge under the loudness gauge (Easy and Pro) says whether the master is ready for its target (loudness, true peak, PLR, streaming turn-down), and a card says what to fix (Pro: the DELIVERY tab). Loudness History (Pro, HISTORY tab): the last minute of short-term and integrated loudness and gain reduction against the target. New styles Smooth (light knee, easy recovery) and Edge (shortest attack), appended to the list. Stereo Link split into Transient Link (the 1.0 parameter, renamed, same ID) and Release Link (new, 100% by default; 1.0 sessions and presets open at 0%: their own sound). Click-free standard (as Starfire 1.1): Attack, Style, Release and Auto Release changes crossfade between two levees over 15 ms instead of gliding the window, and every continuous control glides on a two-pole smoother. New click check (LeveeCheck static, run by CI): 1,330 events over every preset, none sharper than 1.04x the sound's own; 1.0.0 had 7 clicks, up to 5.4x. Fixes: switching to or from Glue while limiting dropped the sound out (Clear to Glue: about 0.3 s; Glue to anything else: silent for about 2 s; knee formula); a rising ceiling (Target buttons, automation) made the safety clamp square off peaks (ceiling timing); changing Spillway or Quality twice within 20 ms jumped. Presets: four new ones (Smooth Vocal Master, Edge Knock, Edge Club, Wide Live Mix), appended. Of the 31 programs from 1.0, 23 are bit-identical; the 6 Glue presets are up to 0.12 dB louder on hard-hit peaks (knee fix), and 808 Keeper and Vocal Forward now recover with linked release.
  1.0.0     First release: the levee (five styles, true peak, Crest guard), Spillway, BS.1770-4 / R128 loudness, FILL, Match, Overflow, Downstream with Preview, Easy / Pro views, 30 presets, A/B, MIDI learn, VST3 + CLAP + standalone, Windows installer.

----------------------------------------------------------------------------------------------------

Building

Requirements: CMake 3.22+, a C++20 compiler (Visual Studio 2022 on Windows), Git. JUCE 8.0.15 and
clap-juce-extensions are fetched automatically.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release --parallel
    ctest --test-dir build -C Release --output-on-failure

  Option                            Default   Effect
  --------------------------------- --------- ----------------------------------------------------------------------------------------
  LV_BUILD_PLUGIN                   ON        The JUCE plug-in targets. OFF builds and tests only the JUCE-free DSP core (fast).
  LV_BUILD_CLAP                     ON        Adds the CLAP format
  LV_BUILD_TESTS                    ON        LeveeTests (DSP), LeveePluginTests (processor + editor) and LeveeCheck (click checker)
  LV_JUCE_PATH, LV_CLAP_JUCE_PATH   empty     Local checkouts instead of downloads

On Linux, the plugin tests need a display: xvfb-run -a ctest --test-dir build. Set
LV_SNAPSHOT_DIR=/some/folder to also write editor screenshots (Easy and Pro, dark and light).

ctest also runs the click checker (LeveeClicks, about 5 minutes): LeveeCheck static plays every
factory preset through knob jumps, switch flips, preset changes and transport restarts, each on a
kick and between kicks, and fails on any event sharper than 1.25x the sound's own (the LowKei family
method, as in Starfire). LeveeCheck static -v lists every event; LV_DUMP="<event name>" writes one
to /tmp/lv_event.raw; LeveeCheck render <dir> writes every preset for null tests between versions.

Artefacts land in build/Levee_artefacts/Release/ (VST3/Levee.vst3, CLAP/Levee.clap,
Standalone/Levee.exe).

----------------------------------------------------------------------------------------------------

Repository layout

  Path                          What
  ----------------------------- ---------------------------------------------------------------------------------------------------------------------
  Source/DSP/                   The engine, with no JUCE dependency: LeveeEngine, Limiter, Spillway, TruePeak, Loudness, Fill, Downstream, Delivery
  Source/Params/                Parameter IDs (permanent once released) and the layout
  Source/State/                 Family infrastructure: SoundChangeGate, StateGuard, state schema, MIDI learn
  Source/Presets/               Preset manager and the factory library
  Source/UI/                    Theme, look and feel, controls, the River, the module views, the header
  Source/Audition/              The standalone audition player
  Tests/                        DSP tests, plugin tests, the click checker (LeveeCheck.cpp), the pluginval wrapper test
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
-   New styles are only ever appended to the Style list (sessions store the index). Adding Smooth
    and Edge in 1.1 changed the parameter's step count, so a Style automation lane recorded with 1.0
    may need its points checked; saved sessions and presets are unaffected.

© 2026 LowKei Audio
