# LowKei Levee — Design Document

**Product:** LowKei Levee, a true-peak mastering limiter and loudness maximizer (VST3, CLAP, Windows standalone)
**Vendor:** LowKei Audio · **Version:** 1.1.0 · **Plugin code:** `Lvee` (manufacturer `Lwki`)
**Family role:** the last plugin on the master bus. It completes the LowKei mix-bus chain: Tidegate (glue) → the saturation/clipper plugin (shape) → **Levee (final loudness)**.

---

## 1. Goal

Get a mix to a loud, clean, release-ready level in two moves: pick where it is going (a target), press **Fill**. Then let Pro users take the limiter apart. Match the best limiters on sound and safety, and beat them on the questions producers actually ask: *how loud is it, will Spotify turn it down, and is it better or just louder?*

## 2. The field (November 2026)

| Plugin | Price | Known for | Gap Levee targets |
|---|---|---|---|
| FabFilter Pro-L 2 | $199 | 8 styles, true-peak limiting, loudness metering, Unity Gain, Audition (delta), Lock Output, up to 32x oversampling | No target workflow (you dial gain by ear and meter), no streaming preview, Unity Gain only subtracts the gain knob, so it is not truly loudness-matched |
| iZotope Ozone 12 Maximizer | $219+ (suite) | IRC modes, Threshold Learn to a LUFS target, soft clip, transient emphasis, upward compression | Only inside a big suite; learn is a black box; no streaming turn-down preview |
| Newfangled Elevate | $199 | 26-band adaptive limiter, transient emphasis, spectral clipper | Complex, expensive, no loudness targets |
| Softube Weiss MM-1 | $199 | 5 styles driven by one Amount knob, parallel mix | Few controls, no loudness metering or targets |
| TDR Limiter 6 GE | ~$60 | Modular: compressor, HF limiter, clipper, peak limiter, true-peak output stage, EBU meter | Dense UI; no target workflow; no streaming preview |
| Mastering The Mix LIMITER | ~$80 | Analyzes audio and suggests settings for a platform preset | No delta listening, no streaming preview |
| MeterPlugs Loudness Penalty 2 | ~$40 | Shows and previews how much each streaming service turns a song down | A meter only: you need a separate limiter |

## 3. What Levee does better

| Idea | Competitors | Levee |
|---|---|---|
| Hitting a loudness target | Gain by ear (Pro-L 2), or a black-box learn (Ozone) | **Fill**: play the loudest part, press Fill. Levee runs the real limiter offline on what it heard and sets **Push** so the result lands on the target, within 0.1 LU, then tells you how hard it is working. |
| Is it better or just louder? | Unity Gain subtracts the gain knob (ignores what the limiter took away) | **Match**: turns the output down by the *measured* loudness difference between input and output, so bypass compares at equal loudness |
| What the limiter removes | Audition / delta (Pro-L 2, Ozone) | **Overflow**: hear only what went over the levee, clipper and limiter together |
| Streaming | A separate $40 plugin | **Downstream**: per-platform turn-down (Spotify, Apple Music, YouTube, TIDAL, Amazon, Deezer) from the live integrated loudness, and **Preview** to hear any of them |
| Clipping before limiting | Separate plugin, or a fixed stage | **Spillway**: an oversampled soft clipper before the limiter, set by how much of the peaks it should take. Shape goes from hard to soft. |
| Safety when monitoring | Unity Gain or delta can be left on and bounced by mistake | Match, Overflow and Preview are monitoring tools, never saved, and **switch themselves off whenever the host renders offline** |
| Latency | Changes with lookahead or oversampling (some hosts handle this badly) | **Constant latency** whatever the settings (388 samples, about 8 ms, at 48 kHz), so Serato and FL never re-sync mid-session |
| Presets | Load a gain that suits someone else's mix | **Presets never move Push.** Pick a preset, press Fill. **Lock Output** also keeps Ceiling, True Peak and Dither while browsing. |
| Is it ready to ship? (1.1) | Read four meters and the spec sheet yourself | **Delivery Check**: one badge (ready / note / fix) against the chosen target, and a card of what to change |
| Stereo linking (1.1) | One link knob (most), or transient and release linking (Pro-L 2) | **Transients** and **Release** linked separately; Release Link only ever lowers a gain, so the no-overshoot guarantee stands |

## 4. Engine

```
in -> DC filter -> Push -> [ Spillway clipper, 2x/4x/8x oversampled ] -> Levee limiter -> Crest guard -> safety ceiling -> Dither -> out
                                                                          ^                 ^
                  true-peak detector (128-tap 4x + peak refinement) ------+                 |
                  precise true-peak detector (256-tap 4x + refinement) ---------------------+
meters: input loudness (raw), output loudness, LRA, true peak (BS.1770-4, EBU R128)
monitoring (realtime only): Match gain, Overflow (delta), Downstream preview gain
```

**Limiter (per channel, stereo-linked by Link):**

```
detect   p[n]  = true peak of the clipper output (or sample peak with True Peak off)
link     d[n]  = max(p_own, Link x p_other)
need     g[n]  = gain that puts d at the ceiling (soft knee for Glue)
hold     h[n]  = minimum of g over the attack window          (sliding-min deque)
release  e[n]  = min(h, released e)                            (dual-stage when Auto)
smooth   out   = two cascaded moving averages over the window  (raised-cosine-like attack)
apply    y     = x delayed by the window x out  ->  hard safety clamp at the ceiling
```

The min-hold then moving-average order guarantees the gain is already down when each peak arrives, so the limiter never overshoots by design. The final clamp only catches floating-point edge cases, and the tests count it (zero hits in every test).

**Crest guard** (added during the build, after measurement): a gain that moves (the limiter's attack and release) multiplies the signal by a changing curve, which can itself create new inter-sample peaks, measured at up to 0.3 dB on dense band-limited material. A second short lookahead stage (0.75 ms window, fully linked) measures the true peak of the limited signal with a sharper 256-tap interpolator and trims those residuals. Its corrections are tiny, so the peaks it could create in turn are negligible.

**Attack, Style, Release and Auto Release changes (1.1)** crossfade between two levees. The engine keeps two `LeveePair`s (both channels at one window and one release law). When a setting asks for another window or law, the idle pair is set to it, brought up to date by replaying the last `maxWindow + 8` required gains (a short history), seeded with the active pair's release envelope, and the engine crossfades to it over 15 ms (raised cosine). Each pair's gain is safe for the samples it is aligned to, so any blend of the two is safe too: the guarantee holds by construction, nothing runs backwards and no release bends mid-recovery. A change that arrives mid-crossfade waits for it to finish. (1.0 glided the window 2 samples per sample, which replayed a little of the gain curve in reverse and clicked while the levee was working: the click checker found 7 such events, up to 5.4x.)

**Release Link (1.1)** sits between the two halves of each limiter channel (`envelope()` then `smooth()`). Each channel may go as low as `ReleaseLink x` the other channel's release envelope (in dB), which it follows down over 10 ms and back up exactly. It only lowers a gain, so the ceiling guarantee is untouched, and with full Transient Link (identical envelopes) it changes no bit. Transient Link is the 1.0 `link` parameter (the detector mix, same ID).

**Auto release** (dual-stage): a slow envelope follows sustained limiting and a fast one recovers from single hits back to it. Short peaks recover in milliseconds, dense passages do not pump.

**Styles** change the release law, attack shape and knee, never the ceiling:

| Style | For | Behaviour |
|---|---|---|
| Clear | Default, any material | Dual-stage auto release, full attack window: transparent |
| Punch | Hip-hop, trap, drums | Short attack window and quick recovery: transients stay sharp, a little pump when pushed |
| Loud | EDM, club, maximum level | Fast release, short window; its presets pair it with Spillway |
| Glue | Mix bus, drum bus | 4 dB soft knee below the ceiling and slower release: denser, glued |
| Safe | Acoustic, classical, podcasts | Long window and slow release: least distortion, least loud |
| Smooth (1.1) | Vocals, acoustic pop, R&B | 1.3x window, 2 dB knee, easy fast stage (0.6x), slow stage 3.5x: THD −73.7 dB at 6 dB of limiting |
| Edge (1.1) | Drums, trap, transients | Shortest window (0.25x), fast stage 0.2x, slow stage 2x engaging in 150 ms: THD −41.3 dB (cleaner than Punch, −37.8) |

**Knee (fixed in 1.1).** The knee is the classic quadratic one: from `w` below the ceiling the gain reduction grows as `(over + w)^2 / 4w`, which meets "exactly at the ceiling" with the same slope at `w` above it, and is exactly at the ceiling from there on. 1.0 kept the parabola going past `w`, which took more and more off big peaks (a Glue peak 12 dB over came out 4 dB under the ceiling) and, while the knee glided to or from 0 on a Style change, asked for hundreds of dB: switching to Glue while limiting dropped the output by 92 dB for a third of a second, and switching away from Glue silenced it for about 2 seconds.

**Ceiling timing (fixed in 1.1).** Each stage judges a sample against the ceiling of that sample's own moment, read from a short ceiling history: the detector's (one detector delay back), the Crest guard's and the safety clamp's. 1.0 read the first two a detector delay early, so while the ceiling rose (clicking from Streaming to Club while playing, or automation) the stages allowed a level the clamp then cut: hundreds of clamp corners in a test where 1.1 has none.

**Spillway:** soft clipper at threshold `ceiling + 9 dB × (1 − Spillway)`, run oversampled (Quality 2x/4x/8x, linear-phase half-band filters). Shape goes from hard (0%) to tanh-soft (100%). Changing Quality, or switching the Spillway on or off, crossfades between chains (20 ms, raised cosine since 1.1); a change that arrives mid-fade waits for it to finish (1.0 restarted from the dominant path, a step of up to 0.1 when changed twice within 20 ms). Latency is padded so it never changes.

**Smoothing (1.1):** every continuous control glides on a two-pole (critically damped) smoother, the family standard since Starfire 1.1: it starts and ends at zero speed, so an automation step never puts a corner into the gain.

**True peak:** 4x polyphase interpolation (Kaiser-windowed sinc, 128 taps for the limiter and the meter, 256 taps for the Crest guard) plus a parabolic refinement of the peak between the interpolated points. The detectors' filters sit slightly above Nyquist, so they may over-read near fs/2 (a touch more limiting) but never under-read.

Measured results (the tests enforce them):
- Program material band-limited to about 20 kHz (any real recording), every style, every sample rate: output true peak within +0.05 dB of the ceiling on an ideal 32x reconstruction, and no sample above it.
- Synthetic white noise right up to Nyquist: at or under the ceiling on a BS.1770-4 true-peak meter (what loudness tools and delivery checks use). An ideal brick-wall reconstruction reads up to about 0.75 dB higher there; content that close to fs/2 is rebuilt differently by every DAC filter.

**Loudness** (ITU-R BS.1770-4 / EBU R128): K-weighting, momentary (400 ms), short-term (3 s), integrated (gated −70 LUFS absolute, −10 LU relative), LRA (EBU Tech 3342: 10th to 95th percentile of gated short-term, −20 LU relative gate), max true peak and PLR. Integrated and LRA reset on Reset or when the host starts playback.

**Fill (learn):** the processor captures up to 30 s of raw input while you play. The message thread allocates the buffer, and the audio thread only copies into it. A worker thread then renders that audio through a private copy of the engine with the current settings. A secant search on Push puts the output's integrated loudness on the target (|error| ≤ 0.1 LU, at most 8 renders). Push is set as one host gesture, so it can be undone and automated. Fill reports the average and peak limiting it implies, and warns when the target needs more than 8 dB average limiting.

## 5. Controls

| Section | Controls |
|---|---|
| Levee | Push (−12 to +24 dB), Ceiling (−12 to 0 dBTP), Style (Clear, Punch, Loud, Glue, Safe, Smooth, Edge), True Peak (on/off) |
| Spillway | Amount (0 to 100%), Shape (hard to soft), Quality (2x, 4x, 8x) |
| Timing | Attack (0.5 to 5 ms lookahead window), Release (10 to 2000 ms), Auto Release, Stereo Link: Transients (0 to 100%, ID `link`) and Release (0 to 100%, ID `release_link`, 1.1) |
| Target | Streaming (−14 LUFS / −1 dBTP), Apple Music (−16 / −1), Loud (−9 / −0.5), Club (−7 / −0.3), Broadcast EBU R128 (−23 / −1), Podcast (−16 / −1), Custom (−30 to −4 LUFS) |
| Output | DC Filter, Dither (Off, 24-bit, 16-bit), Noise Shaping, Bypass |
| Monitoring (not automatable, never saved) | Match, Overflow, Downstream Preview (platform), Reset meters |
| Session | Lock Output, A/B compare, MIDI learn on every control |

**Easy view:** the River display; Target buttons; Fill with its status; the loudness gauge (integrated vs target, short-term, true peak) with the Delivery badge (click: the card in a pop-up); Push, Ceiling, Style and Spillway; Match and Overflow; Downstream with Preview.
**Pro view:** everything in Easy, plus Timing (with both link knobs), Spillway Shape and Quality, Output (DC, dither, shaping), LRA, PLR, the custom target, and a tabbed panel under the River: METERS (gain reduction split into clipper and limiter), HISTORY (the last minute) and DELIVERY (the card; the badge opens it).

**Delivery Check (1.1)** (`Source/DSP/Delivery.h`, JUCE-free, unit tested). Inputs: target, target LUFS, the Ceiling, True Peak mode, integrated loudness, seconds measured, max true peak, monitoring on. Loudness waits for 10 s; a failing true peak shows at once.

| Check | Pass | Note | Fail |
|---|---|---|---|
| Loudness | within 1 LU of the target (Broadcast: 0.5) | up to 3 LU off (Broadcast: 1); louder than a Streaming / Apple target by any amount | more than 3 LU off (Broadcast: 1) |
| True peak | at most +0.05 dB over the target's limit (Custom: the Ceiling) | up to +0.5 dB | more; advice names the cause (True Peak off, Ceiling above the limit) |
| Dynamics | PLR 8 LU or more (Loud, Club: 6) | under that | under 4 LU (over-squashed) |
| Streaming | turn-down no more than 1 dB beyond what a master on the target gets | Streaming / Apple targets: more than that | (never) |
| Monitoring | (shown only when Match, Overflow or Preview is on) | on | (never) |

**Loudness History (1.1):** 600 points (60 s at 10 per second): short-term, integrated (once valid) and the deepest gain reduction of each 0.1 s; cleared with the meters.

## 6. UI

- A **1280 × 820 canvas** scaled 50% to 200% at a fixed aspect, as in Cistern and Breakwater. Light and dark themes follow the OS; the displays stay dark. Secondary text is never lighter than gray-700 on light panels.
- **River display:** the input runs through as water (light blue) and the output as deeper water. The **levee** (earth-amber line) is the ceiling. Gain reduction hangs from the top in red-orange (limiter) and gold (Spillway), with labels on the biggest dips, and the short-term loudness is a white line. Drag the levee up or down for Ceiling; drag the water for Push. Overflow turns the spill red. Fill shows the water rising to the target mark.
- **Gauge:** a river-gauge staff with the target mark, the integrated reading and the short-term needle.
- **Downstream:** one row per platform: its reference level, how much it will turn your song down (or up), and a Preview button.

## 7. Release workflow

The workflow is the same self-tagging one as Breakwater. Bump `project(Levee VERSION x.y.z)`, add a Changes line and merge to `main`. When CI passes, it creates the tag and the release with the installer. Nobody pushes a tag.

## 8. Failure modes flagged before the build

| Risk | Mitigation |
|---|---|
| Overshoot (sample or true peak above the ceiling) | Guaranteed-by-construction gain law, the Crest guard, a safety clamp, a 32x reference true-peak check over sines up to 20 kHz, square waves, noise bursts, drums and clipped material at every sample rate |
| Distortion when pushed hard | Window-length attack (no instantaneous gain steps), dual-stage release, THD measured on a 100 Hz sine at 6 dB of limiting per style |
| Pumping on dense mixes | Auto release slow stage; tested by measuring gain-reduction modulation on a steady drum loop |
| Latency changes upsetting hosts | Constant latency: the window and every oversampling chain are padded to their maximum |
| Clicks on setting changes | Every gain and threshold is smoothed; Quality changes crossfade between chains; preset loads go through the family's SoundChangeGate; stress test of random chained changes |
| Monitoring left on in a bounce | Match, Overflow and Preview are never saved, show a MONITORING badge, and switch off in offline renders. A realtime bounce cannot be detected, so the badge and the manual say so. |
| Fill takes too long or blocks audio | Runs on a worker thread, at most 8 renders of at most 30 s; the audio thread only copies samples into a buffer allocated on the message thread |
| Fill on a quiet or short passage | Needs at least 3 s above −50 LUFS; otherwise it says so and changes nothing |
| Wrong streaming numbers | Reference levels from current published figures (Spotify, YouTube, TIDAL, Amazon −14; Deezer −15; Apple −16), labelled approximate in the UI and manual |
| Scope creep into a mastering suite | v1 is the limiter, its clipper, metering and the monitoring tools only (see Out of scope) |
| Playback differs from bounce | Deterministic DSP, `-ffp-contract=off`, bit-exact test across block sizes; dither noise seeded |

## 9. Shared LowKei infrastructure (from Breakwater 1.0.0)

SoundChangeGate, StateGuard, MidiLearn, PresetManager, the audition player, the LookAndFeel and controls, the CI validators (pluginval strictness 10, Steinberg VST3 validator, clap-validator), the Inno Setup installer, the self-tagging release job and the docs builder.

## 10. Out of scope (1.1)

- Multiband limiting, mid/side limiting (held for 1.2: its decode can push L/R past the ceiling, so it needs its own guarantee), external sidechain, surround
- Spotify Loud-mode limiter emulation, codec preview
- Upward compression and transient emphasis (the separate saturation/clipper plugin covers shaping)
- macOS builds and code signing (deferred family-wide)

## 11. Verification (1.1.0)

| Suite | Result |
|---|---|
| DSP tests (`LeveeTests`) | 684 checks pass (519 in 1.0). New: window and style changes while the levee works (25 changes, sharpest 0.93x / 0.94x the steady sound, under the ceiling, no clamp hits), no dropout on any of 49 style-to-style changes, a window change lands on the same sound as a fresh start (< 1e-5), ceiling jumps of 6 dB every 100 ms with no clamp hits, Spillway switched every 8 ms (largest step 0.026), Release Link (right side dips 0.00 / −2.97 / −5.95 dB at 0 / 50 / 100%; the hit itself stays on its side; no bit changes with full Transient Link), THD of the new styles (Smooth −73.7 dB, Edge −41.3 dB), random automation of every control including both links and all seven styles (largest step 0.026, no clamp hits), and every Delivery Check rule |
| Plugin tests (`LeveePluginTests`) | 299 checks pass. New: 18 parameters, the renamed link, seven styles; a 1.0 session and a 1.0 user preset open with Release Link 0% and their own settings; 35 programs with the 1.0 numbers unchanged; the Pro tabs (history keeps the last seconds, the badge opens DELIVERY), the badge in both views |
| Click check (`LeveeCheck static`, CI test `LeveeClicks`) | 1,330 events (every preset: knob jumps, switch flips, preset changes, transport restarts; each on a kick and between kicks): **0 clicks, worst 1.04x**. The same check on 1.0.0: 7 clicks in 1,116 events, worst 5.44x (window glides on Attack and Style changes) |
| Preset null test (`LeveeCheck render`, 1.0.0 vs 1.1.0, Push +6 dB) | 23 of 31 programs bit-identical. Differences, all intended: the 6 Glue presets +0.002 to +0.118 dB (knee fix, peaks still at the ceiling), 808 Keeper −0.13 dB and Vocal Forward −0.20 dB (Release Link) |
| 1.0 bugs proven and fixed | Ceiling jump test: 17 clamp hits on 1.0.0, 0 on 1.1.0. Spillway every 8 ms: largest step 0.100 on 1.0.0 (a click), 0.026 on 1.1.0. Style change while limiting (100 Hz, 6 dB over a −6 dB ceiling): 1.0.0 Clear to Glue fell 92 dB for 0.34 s, Glue to Clear went silent for 2.0 s; 1.1.0 stays at the ceiling both ways |
| pluginval (Linux VST3) | Strictness 10: all 25 test groups passed |
| CPU | 10 s of stereo at 48 kHz (Spillway 8x) in about 0.8 to 0.95 s on the build machine, the same as 1.0.0 within its measurement noise: the second levee only runs during a crossfade |
| Windows (CI) | pluginval strictness 10, Steinberg VST3 validator, clap-validator, Inno Setup installer, and all of the above |

## 12. Verification (1.0.0)

| Suite | Result |
|---|---|
| DSP tests (`LeveeTests`) | 519 checks pass: EBU Tech 3341 / 3342 loudness cases at 44.1, 48 and 96 kHz; true peak vs a 32x reference; Spillway latency, passband, aliasing (2x −48 dB, 4x −58 dB, 8x −68 dB on a 12 dB hard clip of 7 kHz) and click-free switching; ceiling never crossed (5 styles x 2 modes x 6 signals); bit-exact transparency below the ceiling and after automation; constant latency over 90 setting combinations; release, auto release, link, knee; distortion per style; Overflow, monitoring, bypass, dither, noise shaping, DC filter; meter reset; NaN recovery; random automation of every control; bit-identical output for any block size; 6 sample rates; Fill within 0.1 LU at -23, -14, -9 and -7 LUFS; CPU |
| Plugin tests (`LeveePluginTests`) | 261 checks pass: parameters and bindings, text round trips, buses, latency, transparency at awkward block sizes and in mono, host bypass (bit-exact), Match / Overflow / Downstream and their removal from offline renders (bit-exact), Fill end to end (on target within 0.3 LU when played back), state and presets, Lock Output, seamless preset changes, A/B, MIDI learn, audition, editor layouts, themes, resize and River gestures |
| pluginval (Linux VST3) | Strictness 10: all tests passed |
| Windows (CI) | pluginval strictness 10, Steinberg VST3 validator, clap-validator, Inno Setup installer |

Two real bugs were found by these tests during the build and fixed: a parameter smoother that stalled about 1e-5 short of its target in single precision (breaking bit-exact bypass after automation), and an unspecified argument-evaluation order that swapped two decimator calls in the 4x and 8x Spillway chains.
