# SpectralStretch

A spectral time-stretcher: freeze, stretch, shift and reshape sound by resynthesising its
tones.

> **Beta build.** This fork is published as **v0.2 (beta)** for user testing: features and
> layout may still change. The earlier `v7.0.0-prealpha` builds remain on the releases page;
> treat every build from this tree as a preview, not a stable release.

**[Releases page](https://github.com/kaiartikkas/SpectralStretch/releases)** - beta and
earlier pre-alpha builds for Linux, Windows and macOS, when they have been tagged.

![The SpectralStretch editor at its default 1120 x 640 size](docs/screenshot-1120x640.png)

---

## What it is

SpectralStretch listens to the audio going through it and tracks the tones it hears: up to
512 sine partials, each with its own frequency, level and phase, plus a measured layer for
everything that is not a tone (noise, breath, grit). It then rebuilds those partials from
scratch on the way out.

Because it rebuilds tones instead of cutting tape, ordinary effects stop being ordinary.
You can slow the music down without the "warped tape" sound, hold a single moment forever,
play it backwards, transpose it without changing its speed, move its resonances without
moving its pitch, add copies of its own harmonics, comb it, blur it, or gate away its quiet
parts. Everything is done to the individual partials, which is why the controls below can do
things a normal EQ or compressor cannot.

At the default settings it is transparent: what comes out is the input, reconstructed as
closely as the engine can manage. Every feature starts at "off or neutral", and the test
suite measures the default sound against the dry signal so that it cannot quietly get worse.

It ships as a VST3 plugin and as a standalone application for Linux, Windows and macOS.

---

## Download and install

**[Releases page](https://github.com/kaiartikkas/SpectralStretch/releases)** - beta and
earlier pre-alpha builds, when tagged: the Linux tarball, the Windows zip/installer and the
macOS package.

> This fork is currently a **beta (v0.2)** for user testing, published on the releases page
> as a **GitHub pre-release**, so it is a preview, not a stable release. To build the current tree yourself, use the
> commands in the next section (they take about as long as a coffee).

Downloads are **unsigned** (no signing or notarization). On macOS, right-click the package
and choose **Open** the first time (if needed, see the Gatekeeper note in
[BUILDING.md](BUILDING.md#5-unsigned-artifacts-gatekeeper--smartscreen)).
On Windows, SmartScreen will show "Windows protected your PC": click **More info**, then
**Run anyway**. See [BUILDING.md](BUILDING.md) for the details.

Where it ends up:

| Platform | Plugin | Standalone app |
|---|---|---|
| Linux | `~/.vst3/SpectralStretch.vst3` (copied automatically after a build) | put `SpectralStretch` anywhere and run it |
| Windows | `{commonpf}\VST3\SpectralStretch.vst3` (installer) | `{autopf}\SpectralStretch\SpectralStretch.exe` |
| macOS | `/Library/Audio/Plug-Ins/VST3/SpectralStretch.vst3` | `/Applications/SpectralStretch.app` |

To use it in a DAW, rescan your plugin folders and insert **SpectralStretch**. A VST3 bundle
is a folder, not a zip file - if you copy it by hand, copy the whole `SpectralStretch.vst3`
folder. For a quick listen, launch the standalone app, pick an audio input/output and play
something in.

Three things worth knowing before you touch anything:

- **Mix defaults to 100 %**, so you are hearing the fully resynthesised (wet) signal, not a
  blend. Pull Mix down if you want the dry input mixed back in.
- **Every feature is off or neutral at its default**, so the plugin starts transparent.
- The displays are read-only: the waveform shows the last 30 seconds of input and the wet
  signal, and the strip on the right is a scrolling spectrograph. The whole UI repaints on a
  steady **60 Hz** display tick. The 30-second waveform history is copied at **20 Hz**; the
  playhead and window move every 60 Hz frame, and the spectrograph reads a small
  **hop-rate** partial tap (~250 Hz) on every frame, so the traces and cursor stay smooth
  without recomputing the whole history. The waveform's **FOLLOW** button zooms to a live
  adaptive window (10–150 ms, at least two display frames of playhead motion) centred on
  the analysis playhead (the input trace stays visible even when the playhead is deep
  inside the 30 s history, and the footer shows the real span, e.g. `FOLLOW 33 ms`); **A/B WET** overlays the resynthesised output on
  the input. The full-buffer trace is a plain **filled** envelope (no thick outline), the
  playhead is **always white**, and the full-buffer view scrolls one column at a time. In
  the non-follow view, hovering shows a faint **ghost playhead**; a left click moves the
  playhead there audibly when **FREE RUN** is on (the wet fades in from silence, and the
  seek is instant: the spectrograph keeps its history and simply continues from the new
  position). With FREE RUN off the host owns the transport, so the click shows a short
  warning instead of seeking.
- The spectrograph's three header controls are display-only and never change the sound:
  **TILT** (-12 ... +12 dB/oct) is a brightness slope around 1 kHz; **AXIS** blends the
  frequency mapping between **LOG** and **LINEAR** (no offset: the content and the
  100 Hz / 1 kHz / 10 kHz labels move together); **SPEED** is exactly **0.25x / 2x / 10x**
  (default 2x) and sets the scroll as a fractional columns/second rate (0.25x shows eight
  times the 2x time span, 10x one fifth of it). The rate is defined per second, so the 60 Hz
  display tick does not change it. Changing any of them recolours or moves the history
  already on screen - it never resets it. On the strip, 0 dB is white, mid-level is magenta
  and the noise floor is black; every partial is a **float-coordinate antialiased line with
  a 2 px core and a soft glow** (low partials keep a wider, dimmer glow instead of a solid
  bar), so a static tone is a flat sub-pixel line and a slow sine is a smooth curve - never
  a row staircase. The columns are interpolated from the hop-rate tap at their own content
  time on a **uniform content-time grid** (one step per pixel, from the playhead's real
  rate), so even 10x is real motion - not ten copies of one 20 Hz snapshot, and not a run of
  flat treads when the tap arrives in a host-block batch. Successive columns
  are joined into **continuously connected traces** only for the **same partial**: a birth
  starts a new line and a death ends it, so a partial starting or stopping (an amen break at
  2 % speed) is an honest gap, never a vertical bar. The connection is always a smooth
  Catmull-Rom curve, independent of the audio **Pitch Glide** setting. The frequency axis
  starts at
  **5 Hz** (was 20 Hz), so sub-20 Hz content is visible; a steady 10 Hz tone is a steady line
  just above the floor, not an intermittent block at the bottom edge. The engine tracks such
  a tone with a dedicated longer analysis window, so it is a real partial even at Auto.

Building from source, running the tests and the project layout are covered in
[DEVELOPING.md](DEVELOPING.md). Cross-platform builds, packaging and the CI setup are in
[BUILDING.md](BUILDING.md).

---

## Build it yourself (quick, no tests)

You need CMake 3.22 or newer, a C++17 compiler and network access on the first configure
(CMake downloads JUCE 8.0.4). Run these from the top `SpectralStretch/` folder. They build
only the plugin - no test binaries, no `ctest`.

### Linux

```bash
cmake -S . -B build
cmake --build build -j"$(nproc)"
```

### Windows (PowerShell, Visual Studio 2022)

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
```

### macOS (universal: Apple Silicon + Intel)

```bash
cmake -S . -B build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --config Release
```

The VST3 and the standalone land under `build/SpectralStretch_artefacts/Release/`
(`VST3/SpectralStretch.vst3` and `Standalone/...`). The release build type is the default,
so no `--config` is needed on Linux.

Full dependency lists, the portable (no AVX2) build, the `CMakePresets.json` presets and
troubleshooting are in [BUILDING.md](BUILDING.md) and [DEVELOPING.md](DEVELOPING.md). The
presets (`linux-release`, `windows-release`, `macos-universal-release`) also build the test
suites, which is why the quick blocks above do not use them.

---

## The controls

The editor is laid out as eight cards, and the dials come in exactly three sizes: **hero**
(96 px), **large** (62 px) and **small** (48 px). Four controls are deliberately large
white discs - **Speed**, **Refractor**, **Cutoff** and **Blur Amount** - because they are
the ones you reach for most; the main effect and mix controls are **large**, and so are the
three frame dials (**Sweep**, **Grid** and **Hold**); the niche controls, the **Pitch** trim
and **Tilt** are **small**. The dial sizes never change: the cards reflow to use the space
the window gives them, the extra room goes to the waveform and the spectrograph, and no knob
shrinks below 48 px. The ranges below are what the knobs show on screen.

### MOTION

| Control | What it does | Range | Default |
|---|---|---|---|
| **Speed** | How fast the playhead moves through the captured audio. 100 % is the original speed; lower is slower and longer; 0 holds a single moment frozen; negative plays backwards. | -400 ... 400 % | 100 % |
| **Pitch** | Transposes the partials in semitones without changing the speed. | -24 ... +24 st | 0 st |
| **Pitch Glide** | How the partials move in pitch *inside* each analysis hop, and between tick frames when **Hold** is on. **Step** uses each hop's own measurement; **Hold** (the default) holds the average of the two bracketing measurements (the mid-hop value); **Glide** ramps linearly between them; **Smooth** follows a continuous cubic through the last three measurements. | Step / Hold / Glide / Smooth | Hold |
| **Pitch Grid** | Pixelates the pitch onto a grid anchored at A4 = 440 Hz. The dial is exponential: 0 % is off (the exact unquantized reconstruction), higher is coarser, and 100 % snaps to octave steps. 25 / 50 / 75 / 100 % are about 20 / 80 / 300 / 1200-cent steps. | 0 ... 100 % | 0 % |
| **Hold** | Freezes the whole analysis update at a musical time division of the host tempo: once per division the partials, levels and phases refresh, and in between the model holds while Pitch Glide moves the rendered pitch. 1/1 is a whole note, 1/8 an eighth; short divisions stutter, long ones hold a frame. Off runs the analysis every hop. | Off, 1/2048 ... 1/1 | Off |

*Try it:* set Speed to 0 on a sustained chord, then sweep Pitch. You are now playing the
harmonics of a frozen moment.

**Preset note (Pitch Grid):** before the 0.2 dial this was a 5-item choice (Off / Octave /
Tritone / Major third / Minor third). A preset saved then stores the old choice index as the
dial's value, so it loads as 0-4 % (effectively off). This is a beta reset: set the dial again
after loading an old preset.

**Preset note (Hold):** the Hold used to be a time in seconds (0 ... 3 s). It is now a musical
division, and an old preset's seconds value loads as that integer index - for example 1.0 s
becomes position 1 (1/2048), effectively a per-hop hold. This is a beta reset: set the Hold
dial again after loading an old preset.

### TONAL

| Control | What it does | Range | Default |
|---|---|---|---|
| **Formant** | Warps the spectral envelope (the resonances and body of the sound) while every partial keeps its own frequency, so the pitch does not move. | -12 ... +12 st | 0 st |
| **Refractor** | A seeded random detune spread across the partials: a smeared, shimmering, less "locked" version of the tone. | 0 ... 100 % | 0 % |
| **Release** | Gives partials a decay tail when the input stops or a partial disappears. | 0 ... 10 s (squared curve) | 0 s |
| **Pluck** | Turns Release into a per-harmonic decay, so the sound behaves like a struck string instead of fading evenly. | 0 ... 100 % | 0 % |
| **Curve** | Which harmonics decay first when Pluck is up: **Plucked 1/h** kills the highs first (bright, then dull) or **Bloom linear** lets the highs ring longest. | Plucked 1/h / Bloom linear | Plucked 1/h |

*Try it:* 10-30 % Refractor on a pad gives a wide, drifting halo that still follows the
input. A short Release plus Pluck 60 % turns a held note into a plucked one. Long Release
times (5-10 s) deliberately overlap new notes, so transients smear into a wash.

> Release reaches 10 s and is skewed, so its seconds read `release² × 10 s` (0.5 = 2.5 s).
> Presets saved with an older release mapping will therefore ring longer than they used to.

### TEXTURE

| Control | What it does | Range | Default |
|---|---|---|---|
| **Residual** | Blends the measured non-sine layer - noise, breath, room, grit - back into the resynthesis. Without it, stretched material can sound like a synth playing the notes. | 0 ... 100 % | 0 % |
| **Phase Decorr** | Randomises partial phase (seeded), softening attacks and spreading the image. | 0 ... 100 % | 0 % |

*Try it:* 30-60 % Residual on breathy vocals or drum loops; it is the difference between
"resynthesised" and "stretched".

### CLONE

| Control | What it does | Range | Default |
|---|---|---|---|
| **Amount** | Adds copies of the live partials at a fixed interval: a harmoniser that follows the input's own harmonics. | 0 ... 100 % | 0 % |
| **Shift** | How far the copies are transposed. +12 st is an octave-up chime. | -24 ... +24 st | +12 st |
| **Spread** | Seeded detune across the copies so they do not stack in phase. | 0 ... 100 % | 15 % |

*Try it:* Amount 25-40 %, Shift +12 st, Spread 15 % for an octave shimmer under the original.

### COMB

| Control | What it does | Range | Default |
|---|---|---|---|
| **Sweep** | Depth of a spectral comb: a frequency-dependent amplitude notch pattern that hollows out the partials that fall on its notches (visible on the spectrograph). | 0 ... 100 % | 0 % |
| **Notches** | How many comb notch cycles per octave. | 1 ... 16 | 2 |
| **Rate** | How fast the notch pattern moves. 0 is static. | 0 ... 10 Hz | 0 Hz |

*Try it:* Sweep 60 %, Notches 3, Rate 0.3 Hz for a slow, phasey animation that a flanger
cannot make, because it moves the notches per partial rather than in time.

### BLUR

| Control | What it does | Range | Default |
|---|---|---|---|
| **Amount** | Smears each partial's energy across its neighbouring harmonics, widening a tone into a haze. | 0 ... 100 % | 0 % |
| **Width** | How many neighbouring harmonics take part in the smear; the outer pairs fade out. | 2, 4, 6 or 8 harmonics | 2 |
| **Tension** | Pulls the cloud towards the source: +100 % collapses it onto the source, -100 % is the widest. | -100 ... +100 % | 0 % |

*Try it:* 40 % Amount, Width 6, Tension 0 % on a single note to turn it into a soft,
shimmering cloud without adding reverb.

### SPECTRAL

| Control | What it does | Range | Default |
|---|---|---|---|
| **Cutoff** | Threshold for the spectral gate: partials below it are pulled down, with a short fade instead of a hard chop. The engine restores the overall level, so you hear the balance change rather than a volume drop. **Off** by default. | Off ... 0 dB | Off |
| **Balance** | Which side of the gate is reduced: turn it up to gate the quiet partials, down to gate the loud ones. At 100 % (the default) the strong side passes at unity and the weak side is fully cut — a hard spectral cutoff; lower values crossfade both sides. | 0 ... 100 % | 100 % |
| **Tilt** | A broad spectral slope around 1 kHz: positive brightens the top, negative darkens it. | about -12 ... +12 dB/oct | 0 dB/oct |
| **Limiter** | Sine limiter: caps every partial to the same amplitude (a flat per-partial ceiling, more so as the setting gets deeper) and restores the total level with one global makeup. At deep settings the spectrum is genuinely flat — no third-octave bands. **Off** at 0 dB. | -96 ... 0 dB | 0 dB (Off) |

*Try it:* Cutoff around -40 dB with Balance at the default 100 % cuts the quiet ringing
after a hit while the strong partials pass untouched; a low Limiter (-10 dB) gives a dense,
saturated spectral tone that still holds its pitch.

### ENGINE

| Control | What it does | Range | Default |
|---|---|---|---|
| **Bank** | How many sine partials the engine tracks. More is more detailed and more expensive; fewer is cheaper and more smeared. | 2 ... 512 | 512 |
| **FFT** | The analysis window. Bigger hears finer frequency detail but responds more slowly and adds latency. **Auto** follows the sample rate (2048 at 44.1/48 kHz, 4096 at 88.2/96 kHz, 8192 at 192 kHz). | 1024, 2048, 4096, 8192, 16384, 32768, Auto | Auto |
| **Hop** | How often the analysis runs inside the window. **Fine** (N/64) is the smoothest and has the shortest latency but costs the most CPU; **Normal** (N/32) is the original behaviour; **Coarse** (N/16) is lightest but has the longest latency. A change is a host latency (PDC) jump. | Fine (N/64) / Normal (N/32) / Coarse (N/16) | Normal (N/32) |
| **Seed** | Fixes the randomness used by Spread and Phase Decorr, so the same settings always give the same result. Change it for a different "take". | 0 ... 999999 | 42 |
| **Enabled** | Master switch for the engine. When off, the plugin fades the wet signal out and passes the (latency-aligned) dry input. | On / Off | On |
| **Mix** | Dry/wet. 0 % is the input, 100 % is the full resynthesis. | 0 ... 100 % | 100 % |
| **Gain** | Output trim. | -24 ... +24 dB | 0 dB |
| **FREE RUN** | Ignore the host transport and free-run through the input history (default off). With it off, starting playback or locating snaps the wet playhead to the latest input, and once playback has started, pausing/stopping fades the wet to silence (the dry path is unchanged); with it on the engine keeps running exactly as it did before transport follow existed, and a click on the non-follow waveform seeks audibly and instantly, keeping the spectrograph history (with it off the click shows a short "FREE RUN only" warning instead). | Off / On | Off |

The ENGINE card holds the engine settings and the output stage; there is no separate OUTPUT
card.

**HELP mode.** The **HELP** toggle at the right of the header is a UI-only switch: it is not
an audio parameter, so it is never automated and never changes the sound. With it on, every
control gets a magenta outline and hovering a control opens a small plain-language dialog
next to it, written for playing rather than for reading the manual (Speed explains 100 % /
0 / negative, Cutoff calls itself a gate that pulls down quiet partials, and so on for all
30 controls). Move the pointer off the control, click anywhere, or turn HELP off to dismiss
it; the usual tooltips return when the mode is off.

The editor resizes; at the minimum size (800 x 450) it keeps the same cards, dials and
control order. At larger sizes the cards reflow to use the extra room while the dials keep
their sizes, and the displays grow:

![The same editor at its minimum 800 x 450 size](docs/screenshot-800x450.png)

---

## How it works (for the nerds)

SpectralStretch is not a granular or phase-vocoder stretcher. It is a **sine + residual
resynthesiser**:

- **Input history.** The last 30 seconds of each channel are kept in a circular buffer. The
  playhead can move through that history at any rate, so stretching, freezing and reversing
  are all just playhead arithmetic. The host transport snaps the playhead to the latest
  input on start/locate and fades the wet path out while the host is paused or stopped
  (FREE RUN in ENGINE turns that off and keeps the old continuous free-run).
- **Analysis.** Per channel, a Hann-windowed STFT of 1024 to 32768 points (hop = N/32 by
  default; Hop offers N/64 / N/32 / N/16. Auto picks 2048 at 44.1/48 kHz and doubles with the
  sample rate). Peaks are picked per
  frame, corrected for the window's leakage, and then *tracked* from hop to hop: each live
  partial carries a frequency, an amplitude and a phase, smoothed over time. Sub-20 Hz tones
  get a dedicated longer analysis window (about 0.17 s) at the small FFT sizes, because a
  10 Hz tone is less than half a cycle of the normal 42.6 ms frame; it is then carried by
  the ordinary sine bank as a normal partial.
- **Resynthesis.** A SIMD sine bank renders those partials with per-partial complex rotors.
  A phase lock keeps neighbouring partials coherent, so the result is a tone, not a swarm of
  independent oscillators. A separate, measured residual layer carries the non-sine part of
  the signal (its level is the **Residual** control).
- **The controls are all per-partial edits.**
  - Pitch scales each partial's frequency by a ratio; formant instead reads each partial's
    amplitude from the envelope at `f / 2^(semis/12)`, which moves the resonances and leaves
    the frequencies alone. They compose and never cancel.
  - Refractor and Clone Spread apply seeded per-partial detune; Clone duplicates the partial
    set at a fixed shift.
  - Comb applies a frequency-dependent *amplitude notch* to each partial (not a phase
    rotation, so it cannot ring-mod or shift pitch). Blur spawns a tracked cloud of ghost
    partials around each measured partial (pairs at multiples of a sixth of an octave) with a
    power-preserving linear energy ramp. The gate, tilt
    and limiter are per-partial gains and thresholds; the limiter applies one global makeup
    (not per band), so deep settings flatten the partial set instead of preserving a banded
    envelope.
- **Latency and sync.** The reported latency is `N/2 + hop`; the dry path is delayed by the
  same amount so dry and wet stay aligned (the editor's A/B overlay relies on this).
- **The reconstruction contract.** Every feature's default is a code-level no-op. The test
  suite renders wet vs. dry at defaults and at every supported FFT size and compares it with
  the committed golden floors in `tests/reconstruction-baseline.txt`; a change may raise a
  floor, never lower one. Structural invariants (channel swap, gain linearity, seed
  independence, true mono) and diagnostics (per-band SNR, AM envelope, gap/echo, IMD) run
  alongside. The engine battery and the GUI contract both pass (`ctest` 3/3).
- **The fast path.** AVX2/FMA on x86-64, with a scalar fallback. It is built at `-O3` with
  `-ffp-contract=off` and **without** fast-math, so the optimised build reproduces the
  unoptimised one bit for bit and the golden floors stay meaningful.

The full pipeline, the exact per-hop step order, the tuning constants and the known issues
are documented in [architecture.md](architecture.md).

---

## Links

- [Releases page (beta and earlier pre-alpha builds)](https://github.com/kaiartikkas/SpectralStretch/releases)
  - the public build is still v1; this tree is the v0.2 beta preview
- [GitHub repository](https://github.com/kaiartikkas/SpectralStretch)
- [DEVELOPING.md](DEVELOPING.md) - build, test and hack on the engine (Linux walkthrough,
  options, troubleshooting)
- [BUILDING.md](BUILDING.md) - Windows/macOS builds, presets, packaging, CI and releases
- [architecture.md](architecture.md) - the engine reference

SpectralStretch is a niche spectral effect, not a universal time-stretcher: it is happiest
on tonal, harmonic and textural material, and it will always sound like itself on dense
polyphonic mixes. That character is the point.

---

## License

SpectralStretch is free software: you can redistribute it and/or modify it under the terms of
the **GNU Affero General Public License** as published by the Free Software Foundation,
**version 3**.

It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the full
[GNU Affero General Public License v3](LICENSE) for details.

Copyright (C) 2026 kaiartikkas.
