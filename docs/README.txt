LowKei Levee — User Guide

Levee is a true-peak mastering limiter. It holds your mix under a ceiling (the levee), so you can
make it as loud as you want without a single peak spilling over. It is built for the last slot on
your master bus. Tell it where the song is going, play the loudest part, press FILL, and Levee sets
the level for you.

Levee runs as VST3 and CLAP in any Windows DAW (Serato Studio, FL Studio, Ableton Live, Bitwig,
Reaper and others), and as a standalone app.

----------------------------------------------------------------------------------------------------

Installing

1.  Run Levee-1.0.0-Windows-Setup.exe.
2.  Pick VST3 and CLAP plug-ins and standalone app (the default) or Plug-ins only.
3.  Rescan plug-ins in your DAW. Levee is listed under the vendor LowKei Audio.

  Format       Installed to
  ------------ -----------------------------------------------
  VST3         C:\Program Files\Common Files\VST3\Levee.vst3
  CLAP         C:\Program Files\Common Files\CLAP\Levee.clap
  Standalone   C:\Program Files\LowKei\Levee\Levee.exe

The installer is not code-signed yet, so Windows SmartScreen may warn you. Click More info, then Run
anyway.

  DAW             How to find it
  --------------- -------------------------------------------------------------------------------------------------------------------------------------------------------------------
  Serato Studio   Setup (cog) > Plugins: enable Default VST Folder, click Scan. Show the FX panel, choose Plugins > All Effects and drag Levee onto the master slot.
  FL Studio       Options > File settings > Manage plugins > Find installed plugins. Put Levee on the Master mixer track, last in the chain. Use either the VST3 or the CLAP entry.
  Ableton Live    Preferences > Plug-Ins: turn on Use VST3 Plug-In System Folders and click Rescan. Drop Levee last on the Master track.

----------------------------------------------------------------------------------------------------

Quick start: loud and on target in four clicks

1.  Put Levee last on your master bus.
2.  Pick a Target: Streaming (−14 LUFS) for Spotify, YouTube, TIDAL and Amazon; Loud (−9) or Club
    (−7) for a hard-hitting master; Apple, Broadcast or Podcast when that is where it is going. The
    target also sets a safe ceiling.
3.  Play the loudest part of the song (the hook or the drop) and press FILL. Let it listen for 5 to
    30 seconds, then press FINISH (or wait: it stops on its own at 30 seconds).
4.  Levee runs your music through the real limiter, finds the Push that lands it on the target and
    sets it. That is it.

Want a different flavour? Pick a preset first (presets never move Push), then press FILL again.

----------------------------------------------------------------------------------------------------

The two views

EASY shows what you need to finish a master: Target and Fill, the loudness gauge, the River, Push,
Ceiling, Style, Spillway, True Peak, the listening tools and Downstream.

PRO adds the Spillway Shape and Quality, Timing (Attack, Release, Auto Release, Link), Output (DC
Filter, Dither, Noise Shaping, Lock Output), a custom target, meter bars, and loudness range (LRA)
and PLR. Switch with EASY / PRO in the header; your choice is saved with the session.

----------------------------------------------------------------------------------------------------

The River

The big display shows the last eight seconds, flowing right to left.

  What you see           What it means
  ---------------------- --------------------------------------------------------------------------------------------------
  Light water            The level arriving at the levee (your mix after Push)
  Deep blue water        What flows out of Levee
  Red-orange water       What the levee holds back (the gap between the two)
  The amber line         The levee itself: your ceiling. Nothing goes above it.
  The white line         Short-term loudness
  The dashed blue line   Your loudness target
  The top strip          Gain reduction: the limiter (red-orange) and the Spillway (gold), with the deepest dips labelled

Drag the amber levee up or down to set the Ceiling. Drag the water up or down to set Push. Hold
Shift for fine moves. Double-click the levee for −1.0 dB, or the water for Push 0.

----------------------------------------------------------------------------------------------------

Controls

Levee

  Control     What it does
  ----------- ------------------------------------------------------------------------------------------------------------
  Push        How hard your mix is pushed into the levee (−12 to +24 dB). More Push = louder. FILL sets it for you.
  Ceiling     The highest level the output can reach (−12 to 0 dB). −1.0 dB is the safe choice for streaming.
  Style       How the levee holds the water (see below). It never changes the ceiling.
  True Peak   Catches the peaks between samples, the ones a DAC or a streaming encoder creates. Leave it on for masters.

  Style   Best for                        Character
  ------- ------------------------------- --------------------------------------------------------------
  Clear   Anything (the default)          Clean and transparent
  Punch   Hip-hop, trap, drums            Short attack, quick recovery: 808s and snares keep their hit
  Loud    EDM, club, maximum level        Fast and dense. Pair it with Spillway.
  Glue    Mix bus, drum bus               A soft knee under the levee: denser and glued
  Safe    Acoustic, classical, podcasts   Long and gentle: the least distortion

Spillway

The Spillway is a soft clipper that sits in front of the levee. It shaves off the sharpest peaks
(snare cracks, 808 attacks) so the limiter works less and pumps less.

  Control         What it does
  --------------- ------------------------------------------------------------------------------------------------
  Spillway        How much of the peaks the clipper takes (0% = off; at 0% the signal is untouched, bit for bit)
  Shape (Pro)     Hard (0%) to soft (100%)
  Quality (Pro)   Oversampling: 2x, 4x or 8x. Higher is smoother, with a little more CPU.

Timing (Pro)

  Control        What it does
  -------------- --------------------------------------------------------------------------------------------------------
  Attack         How far ahead Levee looks to catch a peak (0.5 to 5 ms). Longer is smoother; shorter keeps more punch.
  Release        How quickly the levee lets go after a peak (10 to 2000 ms)
  Auto Release   Lets go quickly after single hits and slowly on dense passages, so busy mixes do not pump
  Link           How much the two sides share their limiting. 100% keeps the stereo image steady.

Output (Pro)

  Control         What it does
  --------------- -----------------------------------------------------------------------------------------------------------------------------------------------------------
  DC Filter       Removes a DC offset (a 5 Hz high-pass) before limiting
  Dither          For your final export: 16-bit for CD and 16-bit files, 24-bit for delivery masters. Leave it Off when Levee is not the very last thing before the export.
  Noise Shaping   Moves dither noise up to frequencies the ear hears least
  Lock Output     While on, presets keep your Target, Ceiling, True Peak, Dither and Noise Shaping

----------------------------------------------------------------------------------------------------

FILL in detail

FILL captures up to 30 seconds of the audio coming into Levee. It then renders that audio through a
private copy of Levee, with your exact settings, and searches for the Push that puts the result on
your target (within 0.1 LU). Because it uses the real limiter, what you hear afterwards is exactly
what it measured.

-   Play the loudest part. The level of the hook or the drop decides how loud the whole song feels.
-   It tells you how hard Levee works. For example: "Levee holds back 2.1 dB on average (6.4 dB at
    the peaks)." More than about 8 dB on average is heavy. Try more Spillway or a softer target.
-   UNDO puts Push back where it was.
-   If the target cannot be reached under your ceiling, Levee says so and sets Push as far as it
    goes.
-   Push is set as one normal parameter change, so your DAW can undo or automate it.

----------------------------------------------------------------------------------------------------

Listening tools

These change only what you hear. They are never saved, and Levee switches them off whenever your DAW
renders offline (a bounce, a freeze or an export), so they cannot end up in your file.

  Tool           What it does
  -------------- ---------------------------------------------------------------------------------------------------------------------------------------------------
  MATCH          Turns the output down by exactly how much louder Levee made it, as measured. Toggle BYPASS to hear whether the master is better, not just louder.
  OVERFLOW       Plays only what goes over the levee: what the Spillway and the limiter remove. If you can hear the music in it, you are pushing hard.
  RESET METERS   Starts the loudness measurement again. Meters also reset whenever your DAW starts playing.
  BYPASS         The original signal, kept in time with Levee's latency

  Note: a few DAWs export in real time (rather than offline). Levee cannot tell those exports apart
  from playback, so switch MATCH and OVERFLOW off before a real-time export. The River shows a badge
  whenever one is on.

----------------------------------------------------------------------------------------------------

Loudness and Downstream

The Loudness gauge measures your output the way the streaming services do (ITU-R BS.1770-4 / EBU
R128): integrated loudness over the song, short-term (3 seconds), momentary (400 ms) and the highest
true peak. Pro adds LRA (loudness range) and PLR (peak to loudness ratio). Click the gauge to reset
it.

Downstream shows what each streaming service will do with your song at its current loudness:

  Service        Plays songs at   Louder songs are   Quieter songs are
  -------------- ---------------- ------------------ ------------------------------------------
  Spotify        −14 LUFS         turned down        turned up, only as far as −1 dBTP allows
  Apple Music    −16 LUFS         turned down        left as they are
  YouTube        −14 LUFS         turned down        left as they are
  TIDAL          −14 LUFS         turned down        left as they are
  Amazon Music   −14 LUFS         turned down        left as they are
  Deezer         −15 LUFS         turned down        left as they are

Press PREVIEW on a row to hear your song at the level that service would play it. These are the
published levels as of November 2026. Services can change them, and listeners can switch
normalisation off, so treat the figures as approximate.

----------------------------------------------------------------------------------------------------

Presets

Click the preset name for the full list, sorted by where the song is going (Streaming, EDM & Club)
and by genre (Hip-Hop & Trap, R&B & Pop, Rock & Live, Lo-Fi & Chill), plus Mix Bus & Stems and
Utility (Safety Brickwall, Broadcast, Podcast, CD 16-bit Master and more).

-   Presets never move Push, because the right level depends on your mix. Pick a preset, then press
    FILL.
-   SAVE stores your own presets in Documents\Levee Presets.
-   A / B holds two complete settings to compare. COPY copies the active one to the other slot.

----------------------------------------------------------------------------------------------------

MIDI

Right-click any control and choose MIDI Learn, then move a knob on your controller. Right-click
again to clear it. Assignments are saved with your session.

----------------------------------------------------------------------------------------------------

Standalone app

The standalone app has an audition player in the footer. Press LOAD, or drop a WAV, AIFF, FLAC, OGG
or MP3 file anywhere on the window, and Levee plays it as its input, looping, so you can try it
without a DAW. Press FILL while it plays.

----------------------------------------------------------------------------------------------------

Good to know

-   Latency: Levee looks ahead to catch peaks, so it delays the sound by about 8 ms. It reports this
    to your DAW, which compensates automatically. The latency never changes with the settings.
-   CPU: about 6% of one CPU core at 48 kHz at the heaviest setting (Spillway at 8x), measured on a
    modest cloud processor; a modern desktop uses less.
-   Sample rates: 44.1 to 192 kHz.
-   Mono: works on mono tracks too.

----------------------------------------------------------------------------------------------------

Support

Questions or problems: keith.lowery@scenicautotech.com. Please include your DAW and its version, and
what you were doing when the problem happened.

© 2026 LowKei Audio
