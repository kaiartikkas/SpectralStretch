# SpectralStretch — Architecture Reference

A map of the engine for agent sessions and for anyone working on the DSP or the editor.
The code is the source of truth: if this document and the code disagree, trust the code and
fix the document. Code is referenced by file and function/step name, never by line number.

This document describes **how the current code works**. It does not record which change
introduced a behaviour, and it is not a task log. Keep it that way: describe the current
design, not the route that produced it.

## 1. What this is

**SpectralStretch** is a JUCE VST3 + Standalone plugin (`Source/PluginProcessor.cpp`,
product code `SpS7`). It is a **spectral sine-resynthesis time-stretcher**: it re-synthesises
the incoming stereo stream as a per-channel bank of up to 2048 sinusoidal partials (512 by
default; SIMD complex rotors, `PartialBank.h`) plus an optional **measured residual layer**,
driven by a playhead that moves through the input history at `speed`. Time stretch, pitch, formant,
refractor (per-partial random detune) and the artistic controls all run on top of that core.

**The reconstruction contract.** At every default setting the wet signal must reconstruct the
input at least as closely as the committed golden baseline,
`tests/reconstruction-baseline.txt`. Test sections 1 and 1b measure wet-vs-dry SNR at the
defaults and at every supported FFT size against that file (0.25 dB tolerance,
`|level| <= 1 dB`). The baseline is **monotone**: a change may raise a floor, never lower one.
When a change genuinely improves default reconstruction, regenerate the floors with
`SST_WRITE_BASELINE=1 ./build/SpectralStretchTests`, inspect the diff, and commit the updated
file. The eventual target is dry == wet; the sine + measured-residual model cannot fully
reach that for noise and impulsive material, so the baseline is the practical floor.

Every feature's default is an exact no-op, and the code takes a no-op path at that default
(for example the `phaseDecorrelation > 0` guard in `updateRotors`). A feature must never
change the default render.

**ctest is the oracle.** Green means 0 `FAIL` lines. `KNOWN-ISSUE` lines (printed through
`checkKnown` in `run_tests.cpp`) are documented, accepted limitations: they never fail the
suite. A limitation that is fixed must be promoted to a real `check` that passes. The suite
currently has no `KNOWN-ISSUE` lines.
Section 3c-bis drives the playback speed through 0 %,
+/-100 % and the end-of-history 1.0x clamp on a pure tone and a two-tone probe, and gates both
the suite's second-difference click energy and the wet tone's instantaneous frequency.

The frozen v4 engine in `tests/SpectralEngineOLD.h` is compiled into the test tool for the
manual CLI WAV A/B only (`run_tests input.wav ...`); it is not part of `ctest`. Do not copy
from it.

## 2. Module map

`Source/` is deliberately small. Engine files are kept focused; the test tools are the
exception.

| File | Role | Key functions |
|---|---|---|
| `SpectralEngine.h` | API surface, `Params`, per-channel state, tuning constants | `prepare` / `reprepare`, `buildFftChange` / `commitFftChange`, `renderSample`, `setSeed` / `setBankSize` / `setResidual`, `autoFFTSize`, `resetSynth`, `loadFrameN`, `getLatencySamples`, the read-only UI snapshots (`SpectrumView` and the hop-rate `PartialFrame` tap) |
| `SpectralMath.h` | Fast trig/log, real FFT, soft limiter | `fastSinCos`, `fastAtan2`, `fastLog`, `fastExpSmall`, `softLimit`, `RealFFT` (radix-2 + split; AVX2 fast path, scalar fallback) |
| `PartialBank.h` | Per-channel synthesis voices | `PartialBank::render` (AVX2/FMA or scalar; renders only the live/fading slot prefix), `NoiseLayer` (residual overlap-add ring) |
| `EngineCore.cpp` | Setup, reset, per-sample render, playhead, frame loading | `allocate`, `prepare`, `reprepare`, `buildFftChange` / `commitFftChange`, `autoFFTSize`, `resetSynth`, `renderSample`, `advancePlayhead`, `copyRange`, `loadFrameN` |
| `Analysis.cpp` | Short-window and measured-residual analysis | `prepareShortAnalysis`, `prepareNoise`, `hannKernelLut`, `shortBandPower`, `subtractSinusoid`, `updateNoise` (step 9) |
| `Partials.cpp` | Per-channel analysis orchestration and partial synthesis updates | `analyseFrame` (steps 1–7 for one channel; optionally stages the peak list), `pickPeaks` (steps 1–3), `selectBankPeaks`, `applyBankFold`, `applyPitchGrid` (source snap, before 6a), `appendClonePeaks` (6b), `trackPartials` (7), `coupleStereoFrequencies` (7b), `updateRotors` (8), `lockStereoImage` (8b) |
| `Shaping.cpp` | Sub-bin calibration and the artistic stages | `buildCalibration`, `refinePeaks` (step 4: sub-bin estimate, formant warp, tilt, sine limiter), `applySpectralGate` (5), `envelopeLock` (6) |
| `Leakage.cpp` | Step-4 pass 1b: joint leakage-corrected re-estimation | `buildLongKernel`, `leakageCorrect` |
| `LowBand.cpp` | Step 4c: dedicated sub-cut low-band tracker | `prepareLowBand`, `appendLowPeak` |
| `ClosePair.cpp` | Step 4d: long-window close-pair resolver | `prepareClosePairs`, `measureClosePairs`, `applyClosePairs` |
| `ClosePairFit.{h,cpp}` | Fit helpers for step 4d | periodic-Hann `W(d)` table, two-line least-squares fit, `linePhase`, `hannW2` |
| `Blur.cpp` | Step 6a: blur as ghost diffusion | `appendBlurGhosts`, `lockBlurGhostImage` |
| `PluginProcessor.{h,cpp}` | JUCE processor glue | APVTS layout + smoothing, `prepareToPlay`, state save/load, the 50 ms FFT/hop swap timer, `processBlock`, host transport follow, `createEditor()` |
| `Ui*.{h,cpp}` | Fresh editor (look, layout, cards, displays) | `UiLookAndFeel`, `UiEditor` + `UiEditorLayout`, `UiGroupCard`, `UiControlSpec`, `UiHistory`, `UiWaveform` / `UiWaveformEnvelope`, `UiSpectrograph` / `UiSpectroTrail` / `UiSpectroTrailDraw` / `UiSpectroTrace` |
| `run_tests.cpp` | Offline engine oracle and CLI WAV renderer (no JUCE) | render helpers, `compare`, `toneDb` / `tonePhase`, `bandSnr`, `compareHarmonics`, `loadBaseline` / `writeBaseline`, `check` / `checkKnown`, sections 1–10 |
| `vst3smoke.cpp` | Headless in-process VST3 host harness | discover → instantiate → prepare → render 1 s → `hasEditor()` → create/size/paint the real editor |
| `gui_tests.cpp` | Headless GUI contract and snapshot harness | editor/parameter/geometry/display gates, advisory PNG snapshots |

Outside `Source/`: `CMakeLists.txt` builds the VST3 + Standalone, the offline
`SpectralStretchTests` (no JUCE) and the `vst3smoke`/`gui_tests` ctest harnesses.
`CMakePresets.json` carries the Linux/Windows/macOS-universal presets. `packaging/` holds the
unsigned installers. `.github/workflows/build.yml` builds and gates the tests on all three
platforms. `tests/reconstruction-baseline.txt` is the golden wet-vs-dry floor.

## 3. Per-hop pipeline

Each hop is `hop = max(16, N/hopDivisor)` samples, where `hopDivisor` is 64 (Fine), 32
(Normal, the default) or 16 (Coarse). At the default N = 2048 the hop is 64 and the latency is
`M + hop` = 1088 samples; Fine gives hop 32 / latency 1056, Coarse gives hop 128 / latency
1152.

All steps run once per hop. `renderSample` (`EngineCore.cpp`) orchestrates the tick (the
step-8/9 updates, the stereo two-pass order, the hold clock, the release stage and the tap);
`analyseFrame` (`Partials.cpp`) runs one channel's steps 1–7. The step functions are kept
one-per-method; the header comment in `Partials.cpp` is canonical.

The output render order inside `renderSample` (`EngineCore.cpp`) is:

1. **Time quantization (`timeQuant`).** The hold period decides whether this hop is a tick.
   A tick runs the analysis and synthesis updates (steps 1–9, including the stereo stages);
   a non-tick hop freezes the analysis model, births/deaths and amplitude targets and only
   re-installs the interpolated frame pitch (`applyHeldPitch`). The clock is output time,
   independent of the hop divisor; when the host transport is followed it is referenced to
   the host musical division grid, so a loop/locate re-anchors it immediately.
2. **Release envelope (`applyReleaseStage`).** Runs every hop, after the hold stage and before
   the bank renders. A dying slot advances its exponential decay one output hop at a time; a
   live releasing slot moves toward the target frozen at the tick. This is the one continuous
   output-time process inside a frozen frame, so a release is the dial's time at any hold
   division. `release == 0` skips the stage (the one-hop path is bit-identical).
3. **Tap.** `publishPartialFrame` copies the just-computed rendered pitch/amplitude (including
   the dying flag) for the spectrograph. The display ring keeps a bounded per-channel selection
   (the strongest 512 lines), so raising the bank cap does not raise the tap's memory. The bank
   then renders the hop's samples.

Only the rendered pitch and the release envelope move between ticks; everything else is the
held model.

### 1–3. Frame, FFT, peak picking (`pickPeaks`, `selectBankPeaks`)

- Load a centred periodic-Hann frame of length N (`loadFrameN`), run `RealFFT::forward`, and
  form the power spectrum. The analysis centre is `readPos + (hop-1)*effSpeed` (the playhead
  at the end of the hop), capped so the frame's M-sample future lies inside the written
  history.
- Local maxima are searched from `kLo = ceil(5 Hz / binHz)` (the first bin at or above 5 Hz;
  about 23 Hz at the Auto 2048 / 48 kHz frame) to Nyquist, above a built-in gate (about
  -90 dBFS). There is no user floor gate: quiet peaks are kept and shaped by the spectral
  gate (steps 5 and 8), so content fades instead of vanishing.
- Sidelobes of much stronger neighbours are rejected.
- The `bankSize` cap is a **spectral distribution**, not a global ranking. The peak list is
  split into octave bands, each non-empty band gets an equal share of the bank, the remainder
  is distributed to the bands with the largest relative deficit, and the strongest peaks are
  kept within each band by the same `selTilt` score. This stops a dense cymbal octave from
  outvoting a sparse bass octave and stops the top octaves from emptying at large FFT sizes.
  The cap is the model size: 512 is the default, and 1024/2048 give the extra lines a large
  FFT resolves on dense material. The octave quota and the power fold apply at every cap;
  the bank only renders its live prefix, so an unfilled larger bank costs no render time.
- Peaks that do not fit are still measured with the same pass-1 estimator, but only their
  **power** is used: step 4b folds each band's dropped power `P_drop` into the band's kept
  peaks with one uniform gain `sqrt(1 + P_drop/P_keep)`. The band's power is then exact while
  its shape stays the kept peaks' shape. `residual 0` is still sines only — there is no hidden
  layer. A band with no kept peak loses its dropped energy: a lowered bank is a genuinely
  smaller model.

### 4. Refinement and shaping (`refinePeaks`, `Shaping.cpp`)

- The sub-bin position is a calibrated unbiased estimate: `buildCalibration()` (built once per
  FFT size in `allocate`) inverts the Hann log-parabolic bias into a `pb -> delta` table plus
  the exact peak-amplitude correction. `refinePeaks` interpolates it to get the frequency and
  amplitude. Flat profiles (a noise floor) fall back to the bin centre. The phase is the
  sinusoid phase at the window centre.
- The **unshaped, unwarped measured amplitude** is stored as `pkAmpRaw` before any shaping.
  `pkAmpRaw` is what the envelope lock and the residual model reference, so shaping cannot be
  undone by the energy compensation and the lock cannot fight the limiter or tilt.
- **Pass 1b — joint leakage correction (`leakageCorrect`, `Leakage.cpp`).** The basic
  three-bin estimator assumes an isolated windowed sinusoid; a neighbouring partial's Hann
  lobe reaches into the peak's bins and modulates the estimate. `leakageCorrect` subtracts
  every other peak's exact complex lobe (including the negative-frequency image for bass
  bins) and re-estimates. One Jacobi step is deterministic and L/R symmetric. Only active
  peaks (a neighbour within 5.5 bins, or a low bin receiving a folded image) are modelled, so
  well-separated material is bit-identical and the sweep disappears. A second step runs only
  on sparse frames with small resolvable clusters.
- **Formant (`formantSemis`) is an amplitude-envelope warp, not a frequency shift.** Every
  partial keeps its measured frequency; its amplitude comes from the log-frequency envelope
  sampled at `f / 2^(formantSemis/12)`. Pitch and formant are independent and do not cancel.
  The warp is energy-neutral (amplitudes are renormalised to the unwarped partial energy), so
  it changes balance, not loudness.
- **Spectral tilt** applies `Gain(f) = (f/1 kHz)^tilt` before the limiter.
- **Sine limiter** is a hard knee with a floor at `0.1 * threshold`, plus a depth blend
  across the -96…0 dB range. One **global** makeup gain `clamp(sqrt(ePre/ePost), 1, 1e7)`
  restores the total pre-limiter partial energy after the loop. Because the makeup is one
  scalar it cannot re-tilt a band: the cap determines the shape, the makeup restores the
  level.
- **Step 4b** (`applyBankFold`) folds the bank cap's dropped power (see steps 1–3).
- **Step 4c — sub-cut low band (`appendLowPeak`, `LowBand.cpp`).** The main scan's low cut is
  `kLo = ceil(5 Hz / binHz)`. At the Auto FFT (and the other small sizes) the cut is above
  8 Hz, so a tone below it lives in the DC bin and the short frame cannot separate its
  amplitude/phase from DC. A dedicated past-only long window (about 0.17 s, 5.86 Hz bins at
  48 kHz) analyses the band from 5 Hz to the main cut once per `kLowBandUpdateHops` hops
  (the cadence is scaled with the hop divisor so it stays at the same wall-clock rate). It
  finds the strongest local maximum in that band, refines it with the calibrated sub-bin
  estimate, and accepts it only after three consecutive updates at the same
  frequency/level, with an absolute level, a 45 % band-purity share and a 30x
  peak-to-median ratio. Noise and clicks do not pass, so a fast low transient is not turned
  into a tone. The line is a single measured partial with its phase referenced to the long
  frame's centre and extrapolated to the main frame centre at the measured frequency; it is
  held between updates with the normal partial ramps and release.
  The measurement runs at every speed and each channel measures its own presence,
  frequency, amplitude and phase. When the rotors free-run (`|speed| != 1`) a follower channel
  adopts the master's frequency for a shared line (both channels measured it within
  `kLowBandSharedHz`) while keeping its own amplitude and phase; a line only one channel
  carries stays in that channel and is never invented in the other. At unit magnitude each
  channel renders its own measurement and the step-8 lock holds the image.
  The same long window also supplies the **frequency** of a single main-scan line in the
  first bin above the cut when the phase lock is released (the short frame cannot resolve
  that bin): the peak keeps the main scan's presence, amplitude and phase and nothing is
  inserted. It is applied only when the main scan has one line there, so a resolved pair is
  not overwritten. At large FFT sizes the main cut already reaches the band and the whole
  path is an exact no-op. Limitations are listed in §9.
- **Step 4d — close-pair resolver (`ClosePair.cpp`).** The main frame at Auto cannot resolve
  two steady sines less than about half a bin apart; they merge into one local maximum whose
  amplitude and frequency beat. The same long window used by 4c contains both lines, so 4d
  fits two periodic-Hann lines to it, confirms the pair over two consecutive updates, and
  applies the split every hop. Channel 0 is the master and publishes the frequency pair; when
  the playhead content is correlated the other channel adopts it and measures its own
  amplitude and phase, so the stereo image is preserved (decorrelated channels only split
  where each channel's own spectrum agrees). This runs on the two-pass speed path too.
  Limitations are listed in §9.

### 5. Spectral gate and compensation (`applySpectralGate`)

For `cutoff > 0`, each peak gets a target gain from the SpectralSuite law:

```
gate_high = cutoff^10,  gate_low = cutoff * 0.6
strong    = balance^3,  weak = (1 - balance)^4
amplitude >= gate_high -> target = strong
amplitude <  gate_low  -> target = weak
otherwise              -> target = 0   (middle zone; only at cutoff >~ 0.95)
```

At `balance == 1` (the default) `strong = 1` and `weak = 0`: the strong side passes at unity
and the weak side is fully cut, so with `cutoff > 0` the gate is a hard spectral cutoff.
Lower balances fade the strong side down and the weak side up; `balance == 0.5` reduces both.

`cutoff == 0` skips the law and leaves every gain at 1. The target is applied in step 8 as a
one-pole-smoothed per-slot gain (`kGateSmearSeconds = 0.08 s`), so a tracked partial crossing
the cut-off fades with a tail instead of stepping in one hop. The gate never modifies
`pkAmp`, `pkAmpRaw` or `ePart`.

The output compensation `ch.comp` is set per frame from
`sqrt(wanted/ePart)` clamped to `[0.25, 8]`, where `wanted = ePart + (1-residual)*(eFrame-ePart)`,
and smoothed over hops. `ePart` is the post-tilt, pre-limiter partial energy, so the single
limiter makeup restores the level and the compensation normalises it at every limiter setting.
With the limiter off, pre- and post-limit energy are equal, so the default render is
unchanged.

### 6. Envelope lock (`envelopeLock`)

A short window (about 5 ms) at the same centre measures the source's short-time energy per
coarse band. Comparing that against the energy the unshaped partials would produce gives a
per-band `envGain`: attenuation with a 0.25 dB dead band down to -40 dB, and boost only on a
detected attack (up to +15 dB). A shallow attenuation is applied only after two consecutive
hops of overshoot; a deep overshoot (over 10 dB) is followed immediately. This keeps the
partials' energy locked to the true envelope and avoids pre-echo, without the one-hop
estimator noise of a source null becoming a net attenuation.

### Pitch grid — source snap (`applyPitchGrid`, `Partials.cpp`)

`pitchQuant > 0` snaps every **measured** peak onto the exponential grid anchored at A4
before the ghosts and tracking run. The dial maps to
`d = round(2^(log2(240)*(1-u)))` divisions per octave and the snapped frequency is
`440 * 2^(round(log2(f/440)*d)/d)`; the signed offset (semitones from the measured
frequency) is stored per peak. This is a measurement-side step: the pitch grid is the first
transform, so the blur and clone spawners build their ghosts from the snapped sources and
Pitch, Refractor, the clone shift and the cloud then move off that grid. The stored offset
only releases the hard phase lock by the distance the snap moved the partial (step 8), or
the lock would pull it back onto the measured frequency. `0 %` skips the step entirely
(exact no-op). Because several peaks can snap onto one grid point, the tracker is
duplicate-tolerant whenever the grid is on.

### 6a. Blur — ghost diffusion (`appendBlurGhosts`, `Blur.cpp`)

`blurAmount > 0` spawns a tracked cloud of ghost partials. For each measured source, K
(`blurWidth`, even-only 2/4/6/8) ghosts are placed in pairs at `f * 2^(±m*step)`, m = 1..K/2,
with the symmetric step `step = (1/6 octave) * (1 - blurTension)`. An odd stored value (an old
preset, beta) rounds up to the next even width. Tension converges the cloud:
`0` keeps the ±1/6-octave spacing; the tension dial is capped at 99.99 % (displayed as 100 %),
so `+1` puts every ghost on the source frequency to within a few hundredths of a cent, with its
normal weight. The normal incoherent power normalisation keeps every copy an audible partial
(the exact step-0 collapse is deliberately unreachable, so its coherent phase/level pathologies
cannot occur). `-1` doubles the spread. Pair m carries the linear energy
ramp `e_m = (N-m+1)/(N+1)` relative to the source; both ghosts of a pair use the amplitude
weight `sqrt(e_m)`, so the cloud falls towards the noise floor as the width grows (W2 = 1/2;
W4 = 2/3, 1/3; W6 = 3/4, 1/2, 1/4; W8 = 4/5, 3/5, 2/5, 1/5). The amplitudes are
power-preserving: source plus ghosts keep exactly the source's power at every amount. The
ghosts get a deterministic golden-ratio phase offset (shared L/R) so the diffused cloud adds
power instead of forming a coherent copy. Their frequencies come from the master channel, and
the other channel adopts them with the input's own stereo image at the ghost's frequency.
Master and follower ghosts carry a stable per-hop identity key.
Measured partials always win the slot budget; the cloud is allocated in whole pairs to the
loudest sources first and K is scaled down when the bank is full. Ghosts are marked
`pkGhost = 2` (free-running in the diffused cloud, excluded from the residual model).

### 6b. Clones (`appendClonePeaks`, `Partials.cpp`)

`cloneAmount > 0` appends one ghost peak per live peak at `f * 2^(cloneShift/12)`, with a
target amplitude of `pkAmp * cloneAmount`, inheriting the source's measured phase and coarse
envelope band. The ghosts are merged into the peak list in ascending frequency and then
treated exactly like measured partials by steps 7–8. This is a musical stack, not a
normalised copy: an equal-amplitude coherent copy can add up to 6 dB. Live input partials
always win the slot budget; the quietest sources lose their clone first. `cloneAmount == 0`
returns immediately.

### 7. Tracking (`trackPartials`)

Each peak (measured or ghost) matches the nearest live slot within
`max(1.5*binHz, 1%*f)`. While cloning or the pitch grid is on the matcher is duplicate-tolerant,
so a clone or a grid collapse that puts several peaks on one frequency does not churn slots.
Births take silent slots and start at zero amplitude, with measured partials placed before
ghosts. The frequency-sorted order becomes the bank's `orderCount`. `loopCount` is the highest
live or still-fading slot rounded up to 8, so a single tone renders 8 lanes instead of 512.

A tracked slot that loses its measured peak dies. With `release == 0` this is the original
one-hop linear fade (the golden default). With `release > 0` it enters a **dying** state
instead: the slot stays alive, rendered and tapped, keeps its current rotor phase and its last
reliable rendered frequency (the frequency estimate of a peak fading through the analysis
window's edge is biased, so it is only updated while the measured peak is still within 12 dB
of the slot's recent level). At death the rendered frequency and both frame-hold endpoints are
frozen to that value, and `applyHeldPitch` skips dying slots, so the tail is a constant pitch:
the tap publishes the same Hz every hop and the wet partial does not glide. Its amplitude
decays exponentially with `tau = releaseSeconds(release) * pluckShape(rank)`; the decay and the
cleanup run in `applyReleaseStage` every output hop, not only at hold ticks. A dying slot is
not in the tracker's frequency order, so it is never matched again and never re-birthed into.
It is cleaned up when the amplitude reaches ~-60 dB below its recent level (1e-4 absolute for a
quiet partial) or after 7 tau, whichever comes first.

Measured peaks always keep priority. When the bank is full, a new measured birth reclaims the
quietest dying slot (truncating its tail) before giving up; a ghost birth never reclaims a dying
measured partial. This keeps a long release from starving the model on dense material.

### 8. Rotors and amplitudes (`updateRotors`, `Partials.cpp`)

Per kept peak:

- **Phase lock.** The effective rate is
  `fEff = f * 2^((pitchSemis + detune*refractor*36)/12)` (plus the ghost spread term for
  clones). Formant is not in `fEff`; it is the step-4 amplitude warp, so pitch and formant
  stay independent. The hop's rotation step is corrected by a fraction of the phase error,
  and the correction (`lockW = lockS*lockP*lockR`) fades out when `|speed|` differs from 1,
  at nonzero pitch, and at nonzero refractor. `lockP` and `lockS` are one-poled over 15 ms so
  a pitch sweep through zero, a speed sweep through unit magnitude, or a playhead clamp to
  1.0x cannot produce a one-hop phase blip; while the speed term is still ramping, the
  correction rate is also capped so an accumulated error becomes a short glide instead of a
  jump. Ghosts have no measured phase of their own and free-run at their shifted rate.
- **Interpolation (pitch motion).** `Params::pitchGlide` (the `interpolationMode` control)
  selects the motion: **Hold** (the default) is flat, at the midpoint of the two bracketing
  measurements per hop and at one frame target per held frame; **Linear** ramps linearly;
  **Cubic** follows a causal cubic through the last three measurements, which becomes a
  smoothstep between held frames. Linear and cubic split the hop into eight sub-blocks and
  install constant increments; the rotor state stays continuous and the increments sum to the
  hop's integral, so there is no per-hop phase creep.
- **Pitch Grid.** `pitchQuant` (0…100 %, exponential) selects
  `d = round(2^(log2(240)*(1-u)))` divisions per octave. Step 6p (`applyPitchGrid`) snaps the
  measured source to `440 * 2^(round(log2(f/440)*d)/d)` and stores the signed offset; step 8
  only uses that offset to release the hard phase lock. Pitch, Refractor, clone shift and the
  blur cloud therefore act on the snapped source, not on the rendered frequency. `0 %` skips
  the step entirely.
- **Hold.** `timeQuant` is a musical time division of the host tempo: `0` = off, `1..12` =
  1/2048 … 1/1 (a whole note is four beats). The engine turns the index and the host BPM into an
  output-time period `T = (240 / bpm) / 2^(12 - index)` seconds, i.e.
  `max(1, round(T * fs / hop))` hops, recomputed every hop. A tempo change is honoured on the
  next hop, and a period shorter than the elapsed hops ticks immediately. Every period one tick
  runs the full pipeline; the hops in between freeze the model (no analysis, amplitude targets
  held) and move only the rendered pitch (Interpolation of the last two frame targets) and
  the release envelope (`applyReleaseStage`). The phase lock is released during a
  hold. The clock runs in output time, so it is independent of the hop divisor. The finest
  divisions at a fast tempo are shorter than one hop and clamp to it (they behave like the
  per-hop path); `0` is the ordinary per-hop path.
  With the host transport followed (FREE RUN off and the transport playing), the clock is
  referenced to the host instead of the last reset: the tick is the first output hop at or after
  a musical division boundary, evaluated from the host PPQ (or its sample time when PPQ is
  absent) every hop. The audible change happens on the output hop, which the host's PDC aligns
  with the transport, so the held steps land on the division grid with no accumulated rounding
  error. The UI tap is stamped with the same host time, so the drawn held columns are
  latency-corrected to the audible steps. A loop or locate moves the host position, so the grid
  index jumps and the next hop ticks; FREE RUN keeps the reset-anchored free-running phase
  unchanged.
  A preset that stored the old seconds value loads that number as the integer index, so reset
  the dial after loading one.
- **Amplitude ramp and release.** The target is
  `pkAmp * (pkLow ? 1 : ch.comp) * envGain[band] * gateGain[slot] * combGain[slot]`; the band
  is the measured (original) frequency's band, because pitch and formant move the rotor or the
  amplitude envelope, not the band. A sub-cut low line has no envelope band (`band = -1`, gain
  1) and uses its measured amplitude directly (no output compensation). Attacks reach the
  target within one hop. Decays follow an exponential release
  when `release > 0`: `tau = releaseSeconds(release)`. The tick stores the target and the
  per-hop time constant; `applyReleaseStage` then advances `amp` toward that frozen target
  once per output hop, so the tail is the dial's time at any hold division. The dial is one
  exponential from 0 to 1 s (`releaseSeconds`, shared with the value text):
  0.25/0.5/0.75/1 map to ~78/223/494/1000 ms. `release = 0` is the one-hop ramp
  (bit-identical default). Pluck makes the time constant a function of the partial's rank:
  `Fade` gives `1/(1 + amount*h)` (the highs die first), `Linger` gives
  `1 + 3*amount*min(h,8)/8` (the highs ring). The amplitude decay itself is exponential in
  both; the choice names the rank shape. Pluck shapes the tracked decay and the death tail;
  it has no effect at `release = 0`.
- **Phase decorrelation.** `phaseDecorrelation > 0` rotates each partial's unit rotor by a
  seeded uniform angle in `[-0.8*depth, +0.8*depth]` rad. Phase-only; the cap keeps the energy
  loss within about 1 dB.
- **Comb.** `combSweep > 0` multiplies the amplitude target by a smooth frequency-dependent
  notch gain
  `1 - sweep*0.5*(1 - cos(2*pi*notches*log2(fEff/311 Hz) + combPhase))`.
  `combPhase` advances once per hop by `2*pi*rate*hop/fs`, shared by L and R. It is a gain, not
  a rotor rotation, so it cannot ring-mod. Notches and Rate are inert while Sweep is 0.
- **Reverse playback.** For `effSpeed < 0` the rotor's per-sample and per-hop rotation steps
  are conjugated, so the rotor turns at `-f`; the lock criterion uses `|speed|`, so a -100 %
  render keeps the lock. The analysis centre is re-phased onto the forward frame grid so both
  directions analyse the same content. The direction follows the requested `speed` (not the
  measured `effSpeed`, which is clamped to +1 at the end-of-history edge). When it flips at
  0 %, every rotor state is conjugated before the new rotation direction is installed:
  `Re(conj(z)*conj(r)) == Re(z*r)`, so the rendered real signal and its slope stay exactly
  continuous and the reversal needs no fade.

### 7b/8b. Stereo image at non-unit speed

At a speed magnitude other than 1 the hard phase lock is released, so each channel free-runs
from its own measured phase and one hop of birth-timing difference can inject an arbitrary
relative phase step between L and R. When `stereoFixApplies()` is true (`|speed|` differs from
1 by more than 1 %, no deliberate channel divergence, and the content at the playhead is
correlated), the hop is orchestrated in two passes:

- both channels run steps 1–7 into per-channel staged peak lists (step 9 also runs here, from
  the staged list);
- in each pass, a single main-scan line in the low bass band above the cut takes its rendered
  frequency from the long-window measurement (step 4c) instead of the short frame's noisy
  per-hop estimate, which would otherwise step the free-running rotor every hop; a resolved
  pair there is left alone;
- **7b** `coupleStereoFrequencies` pairs peaks across the two ascending lists and gives both
  the amplitude-weighted common frequency;
- **8b** `lockStereoImage` imposes the measured relative phase of each matched pair on the
  free-running rotors (`z_R = z_L * normalize(m_R/m_L)`).

Both steps use one shared pairing (`matchStereoPeaks`). On a continuous (non-held) hop it is
**mutual nearest**: each peak's nearest partner in the other list is found by a two-pointer
pass, and a pair survives only when both sides chose each other. A plain greedy merge with a
fixed tolerance can pair a peak with a neighbour that itself prefers another peak; in a dense
spectrum that shifts the whole sequence one peak along and puts two different partials on one
frequency (and on one image phase). The frequency tolerance is also frequency-aware: one bin
below 250 Hz, where the short frame covers fewer than two cycles of the bass fundamental and
the two channels' estimates can differ by most of a bin, and half a bin above, where a full bin
can reach the next partial. On a held tick the frame is frozen and the two lists are one
measurement, so the tick keeps the original wide (1 bin / 1 %) greedy merge for coverage; the
held image is the best measured with that pairing.

Amplitudes, the common rotor rate and L's absolute phase are untouched. A mono input is
skipped bit-exactly. At unit speed the original single-pass order is used, except under a
frame hold: between its ticks the every-hop step-8 lock is off, so a held unit-speed render
takes the two-pass order at each tick (coupling and image lock) to keep the two channels
from free-running apart. Step 4c's sub-cut line is already stereo-coherent before 7b: each
channel measured its own level and phase, and the follower adopted the master's frequency.

**The correlation source is the playhead.** `lrCorrelation()` averages the 4096 input samples
ending at `readPos` (clamped to the retained history and to the newest written sample), not
the newest input at the write head. In free run at speed < 100 % the playhead is far behind
the write head; a DAW pause writes silence at the head while the playhead is still reading
correlated material, so a write-head correlation would switch the fix off mid-playback and
widen the field. The decision is latched with hysteresis: it switches on above 0.5 (0.8 while
fewer than 2048 playhead samples exist, where the estimate is noisier) and stays on until the
playhead correlation falls below 0.35. A pause/resume at the write head is therefore
field-neutral; when the playhead itself reaches silent or genuinely decorrelated material the
fix releases. The same playhead correlation (threshold 0.5) also gates the close-pair
follower's shared-content adoption. The reset clears the latch with the rest of the synthesis
state.

The relative phase is only meaningful for a **shared** partial. A hard-panned line leaves a
weak leakage/estimate in the other channel, whose phasor is noise; imposing it would step the
panned channel's rotor whenever the pair or the estimate changed (a one-sided click at
non-unit speed). Step 8b therefore gates each matched pair by its measured amplitudes: the
weaker side must be above a small floor and within 6 dB of the stronger side. Panned pairs
keep the destination's own measured phase (a pan is not an image); centered and shared pairs
are locked as before. Test-only counters report the applied/skipped pair counts.

Only the phase **correction** is gated: the q one-pole runs for every matched pair every hop,
so a skipped pair's stored image stays current and re-entry is a small correction rather than
a stale-q step. The one-pole's time constant is per band and in **content time**: the stable low
bass averages over ~30 ms, the mid follows the drum image at ~15 ms, and the high band is
short-lived and follows at ~5 ms; dividing the coefficient by `|speed|` keeps those material
statistics at 200 % (shorter wall average) and 50 % (longer). A held tick applies the image it
measured at that tick exactly - there is no measurement between ticks to smooth. The correction is applied as a **phase ramp**, not as a state overwrite: the
coming hop's per-sample increment is rotated so the rotor reaches the aligned phase
continuously (phase is C0; only the frequency moves). On the default hold pitch path the
ramp is front-loaded over the first half of the hop through the sub-block increment table, so
the image does not lag a whole hop; a ramped pitch path already owns that table and instead
adds the correction uniformly over the hop. With an active **frame hold** (`timeQuant > 0`)
the hold re-installs every increment between frames, so the tick's correction is stored per
slot and applied through the coming held hops' rotor increments (`kHoldImageSpreadHops`, at
most two hops and never more than the hold period), and the reference's own pending
correction is added so the relative motion is exactly the image correction while both channels
follow their measured phase. The q one-pole is a time constant, not a call count: under a
hold it runs once per tick, so its coefficient is derived from the tick interval and the
intended 5 ms is effectively instant at a tick. A matched pair whose L reference slot or birth
identity changes adopts the new reference but skips that one hop's correction, so the new
absolute phase does not step the rotor; the next hop applies only the small residual.
The correction is bounded only by the angular range of the measured residual (atan2,
±π), and the ramp keeps the waveform continuous. The resulting render reaches the
lock-disabled click level on the dense excerpt while the stereo-image gates stay green.

### Speed-conditioned paths

Every branch that reads `effSpeed` (or takes a different path at unit speed) and why it is
part of the model rather than a setting-specific shortcut:

| Path | At unit magnitude | At non-unit magnitude | Why |
|---|---|---|---|
| `stereoFixApplies` / two-pass pipeline | off without a frame hold: one pass per channel, no staging | on when the playhead content is correlated and no control diverges the channels | without a hold the step-8 hard phase lock (`lockS` = 1) already puts each rotor on its own measured phase every hop, so the image is right and the unit render stays bit-identical. Under a frame hold the lock only runs at ticks, so the held unit-speed render takes the two-pass order at each tick; a free-running rotor cannot keep the image between ticks |
| `lockS` (step-8 phase lock) | 1 | fades to 0 within 1 % of unit; the factor is one-poled and the correction rate capped while it ramps | the analysis phase advances at `speed*f` while the rotor must advance at `f`; keeping the lock off unit speed would pitch-shift by the speed factor, and switching it in one hop at a crossing would be a click |
| near-cut long-window frequency stabilisation (step 4c) | off | on | the short frame cannot resolve the first bin above the cut; with a released lock its per-hop estimate steps the free-running rotor. It replaces only the frequency of a single main-scan line, never injects one |
| low-band follower frequency adoption (step 4c) | off | on for correlated content | at unit speed each channel renders its own measured line and the lock holds the image; a free-running follower adopts the master's frequency so the L/R low line cannot drift apart |
| close-pair split (step 4d) | master decides; follower follows if content is correlated | same, on the staged two-pass path | content-based; the follower's own long spectrum supplies its amplitude/phase, and a decorrelated input only splits where that channel agrees |
| blur ghost image lock (`lockBlurGhostImage`) | on for qOk ghosts | the staged `lockStereoImage` pairs ghosts by plan key; no separate speed gate | ghosts carry no measured phase of their own, so their relative L/R phase is imposed explicitly in both orders |
| image-lock phase ramp (8b) | n/a without a hold (path off); at a hold tick the absolute lock's correction rides the same held spread | correction spread over the hop (front-loaded on the hold pitch path); under a frame hold, spread over at most two held hops through the rotor increment | keeps the rotor phase continuous (C0); no state overwrite, so a tick cannot step the waveform |
| held phase/image correction (`applyHeldPitch`) | at a hold tick: the measured phase error (and, for a matched pair, the image correction) is stored and applied through the rotor increment of the coming held hops | same | the correction accumulated since the last tick is large enough that a one-hop state write or a one-hop frequency blip would click; spreading it keeps the tick phase-continuous |
| reverse playback rotor conjugation | forward only | direction from the requested `speed`; at the 0 % flip the rotor states are conjugated, then the rotation runs at `-f`; the lock stays on at speed magnitude 1 | a backward walk traverses the same analysis frames in reverse time; conjugating the state at the flip keeps the rendered real signal continuous (no click), and the analysis centre is re-phased onto the forward frame grid |
| Interpolation / frame hold | same | same | driven by `pitchGlide`, `timeQuant` and host tempo, not by speed; a frame hold bypasses the per-hop sub-block glide because it owns the inter-frame interpolation |
| transport-follow hold clock | same | same | keyed to host PPQ/sample time; free run uses the reset-anchored clock. No speed term |
| playhead advance / analysis centre | same | same | `readPos += speed` and the centre/next-frame offsets are the time mapping itself; only negative speed re-phases the grid |

No DSP decision reads the input write head. The write head only bounds legal playhead
positions and feeds the read-only UI taps (waveform/spectrograph), which must show the newest
input even while the audio playhead is elsewhere.

### 9. Measured residual layer (`updateNoise`, `Analysis.cpp`)

Active only for `residual > 0`. It carries the **measured** residual, not random-phase noise:

`residual frame = input short frame - the complex spectrum of the partials the sine bank emits`.

Both are on the same periodic-Hann grid, so the subtraction is exact sample by sample; the
inverse FFT is the true unmodelled content with the input's phase, and the Hann overlap-add
(4x, 75 %) reconstructs it. Each partial is subtracted with the exact discrete Hann transform
(plus its negative-frequency image below about 4 bins). The model amplitudes are the
measured, pre-gate, unshaped values, so the artistic controls stay deltas on top of the
reconstruction and the compensation cannot re-boost the layer. The layer is then gated per
bin with the same strong/weak/middle law as the sines. `residual` blends the layer's energy
(amplitude `sqrt(residual)`), matching the `(1-residual)` split for the sines.

When pitch or formant is nonzero the residual follows it: the spectrum is frequency-scaled by
the rotor ratio (with an energy-preserving scale) for pitch, and multiplied by the envelope
gain at fixed frequencies for formant. A final energy match keeps sines plus layer at the
source energy at `residual 1`, where the compensation is a no-op. The untransformed residual
path and `residual 0` are bit-identical to a render with the layer off.

Per-sample cost is proportional to `loopCount`, not to the number of live partials; the
hop-rate work scales with the peak count and the FFT size.

## 4. Controls

`Params` (in `SpectralEngine.h`) is passed to `renderSample` every sample. The plugin builds
the APVTS layout in `PluginProcessor.cpp::createParameterLayout()`; `getParameterTooltip()`
there holds the one-line help for each control. The engine-level setters (`setBankSize`,
`setResidual`, `setSeed`) are set by the plugin per block. Every control's default is an exact
no-op.

The visible label is group-relative (`UiControlSpec::shortName`): the group header carries the
context, so e.g. `timeQuant` reads **Hold**, `pitchQuant` reads **Grid**, `sineLimiterThreshold`
reads **Limiter**. The tooltip keeps the full parameter name.

| Parameter | APVTS label | Range | Default | Behaviour |
|---|---|---|---|---|
| `enabled` | Enabled | on / off | on | Master enable. Off bypasses the partial bank and passes the dry signal (plugin only). |
| `speed` | Speed (%) | -400…+400 %, step 0.1 | 100 % | Playhead speed: moves through the input history; every partial follows. Negative walks backward and mirrors the rotor. |
| `pitchSemis` | Pitch | -24…+24 st, step 0.01 | 0 st | Shifts every tracked partial by `2^(st/12)`; the phase lock fades over 15 ms so a sweep through zero cannot blip. |
| `formantSemis` | Formant | -12…+12 st, step 0.01 | 0 st | Amplitude-envelope warp sampled at `f / 2^(st/12)`; frequencies stay put, so pitch and formant are independent. Energy-neutral. |
| `cloneAmount` | Clone (%) | 0…100 %, step 0.1 | 0 % | Appends one ghost per live peak at `f * 2^(shift/12)` with amplitude `pkAmp * amount`. 0 is an exact no-op. |
| `cloneShift` | Clone Shift (st) | -24…+24 st, step 0.1 | +12 st | Clone transpose; inert while Clone is 0. |
| `cloneSpread` | Clone Spread (%) | 0…100 %, step 1 | 15 % | Seeded per-clone detune (up to ±0.5 st at 100 %), mirrored per channel; inert while Clone is 0. |
| `refractor` | Refractor | 0…100 %, step 0.1 | 0 % | Seeded per-slot detune, up to ±36 st at 100 %; releases the hard phase lock. |
| `release` | Partial Release | 0…1 s, step 0.01 | 0 s | One exponential time constant for the tracked decay and the dying tail. `releaseSeconds` maps 0.25/0.5/0.75/1 to ~77.6/222.7/493.6/1000 ms. 0 keeps the one-hop ramp. |
| `pluckAmount` | Pluck (%) | 0…100 %, step 1 | 0 % | Rank-dependent multiplier on the release time constant, for both the tracked decay and the death tail; inert at Release 0. |
| `pluckCurve` | Highs | Fade / Linger | Fade | Fade: `1/(1 + amount*h)` (highs die first). Linger: `1 + 3*amount*min(h,8)/8` (highs ring). The decay is exponential in both; this names the rank shape. |
| `cutoff` | Cutoff | 0…1 linear, skew 2; shown Off/dB | 0 (Off) | Spectral gate on the partials: `cutoff^10` / `0.6*cutoff` thresholds, `balance^3` / `(1-balance)^4` sides, narrow middle zone. The target is smeared per slot in step 8. |
| `balance` | Weak/Strong Balance | 0…1, shown % | 1.0 (100 %) | Weak/strong crossfade of the gated partials; 100 % passes the strong side only, i.e. a hard spectral cutoff. Inert while Cutoff is 0. |
| `spectralTilt` | Spectral Tilt | -2…+2, shown dB/oct (6.02×) | 0 | `Gain(f) = (f/1 kHz)^tilt` before the limiter, i.e. up to ±12 dB/oct. |
| `phaseDecorrelation` | Phase Decorrelation | 0…100 %, step 0.1 | 0 % | Seeded per-partial per-channel phase rotation in `[-0.8*depth, +0.8*depth]` rad; phase only, capped near 1 dB energy loss. |
| `combSweep` | Comb Sweep (%) | 0…100 %, step 1 | 0 % | Depth of the frequency-dependent amplitude comb; 0 is an exact no-op (Notches/Rate inert). |
| `combNotches` | Comb Notches | 1…16 | 2 | Comb cycles per octave. |
| `combRate` | Comb Rate (Hz) | 0…10 Hz, step 0.05 | 0 Hz | Advances the shared comb phase once per hop; 0 is static. |
| `blurAmount` | Blur (%) | 0…100 %, step 1 | 0 % | Energy crossfade into the ghost-diffusion cloud; 0 is an exact no-op. |
| `blurWidth` | Blur Width (harmonics) | 2…8, step 2 (2/4/6/8) | 2 | Ghosts per source, spawned in pairs with the linear energy ramp; an odd stored value rounds up to the next even width. |
| `blurTension` | Blur Tension | -1…+1, shown ±100 % | 0 | Converges the cloud symmetrically: 0 = ±1/6-octave steps, +1 = all ghosts on the source (source passes unchanged), -1 = widest. |
| `sineLimiterThreshold` | Sine Limiter (dB) | -96…0 dB, step 0.1 | 0 dB (Off) | Per-partial hard-knee ceiling at `0.1*threshold` with a depth blend; one global makeup restores total partial energy. |
| `pitchQuant` | Pitch Grid (%) | 0…100 %, step 0.1 | 0 % | Source snap onto the A4 exponential grid, `d = round(2^(log2(240)*(1-u)))` divisions/octave. Runs first, before Blur/Clone/Tracking; 0 is an exact no-op. |
| `timeQuant` | Hold | 0…12 | 0 (Off) | Global frame hold as a musical division of host tempo (1..12 = 1/2048…1/1). Every period one tick runs the full update; between ticks only the interpolated pitch and the release move. |
| `interpolationMode` | Interpolation | Hold / Linear / Cubic | Hold | Per-partial pitch motion between frames. The old four-item list (Step/Hold/Glide/Smooth) is remapped on load; the removed **Step** no longer exists. |
| `bankSize` | Bank Size | 2, 4, 8, … 2048 | 512 | Model cap: the peak list keeps at most this many lines per channel. Step 3 distributes it over octave bands, step 4b folds dropped band power, step 7 limits births. 1024/2048 are for dense material at a large FFT; more detail, more CPU. |
| `fftSize` | FFT Size | 1024…32768, or Auto | Auto | Analysis window. Auto keeps ~42.6 ms (2048 at 48 kHz); 16384/32768 are effect/analysis sizes. |
| `hopSize` | Hop Size | Fine / Normal / Coarse | Normal | Hop divisor N/64, N/32, N/16; changes the analysis rate and the reported latency (`M + hop`). |
| `seed` | Seed | 0…999999 | 42 | Detune-table seed for Refractor and Clone Spread; the per-channel phase RNG is seeded at `allocate`. |
| `residual` | Residual (%) | 0…100 %, step 0.1 | 0 % | Blends the measured residual layer by amplitude `sqrt(residual)`; 0 is an exact no-op. |
| `mix` | Mix | 0…100 %, step 0.1 | 100 % | Dry/wet blend (plugin only). |
| `gain` | Gain | -24…+24 dB, step 0.1 | 0 dB | Output gain after the partial bank and residual (plugin only). |
| `freeRunning` | Free Running | on / off | off | Ignores the host transport and keeps the playhead free-running through the input history. |
| `resetPlayhead` | Reset Playhead | on / off (momentary) | off | Momentary seek: any 0.5 crossing calls `engine.seekToLatest()` under the engine lock. The waveform's RESET button is its bound control. |

Engine-only `Params` fields not exposed as controls: `interpolation` (analysis-frame
resampling; the plugin always passes cubic), `bpm` and the `transport*` host-position fields,
and the `pitchGlide` value that mirrors `interpolationMode`.

Parameter smoothing in the plugin is 20 ms (`kSmoothSeconds`), except `enabled` (15 ms).
The discrete Hold division is read once per block (no smoothing: it switches the frame clock,
it is not a level). The dry path is `engine.delayedDry`, delayed by exactly the engine latency
and soft-limited at knee 0.95.

## 5. User interface

The editor is a real JUCE `AudioProcessorEditor` returned by
`SpectralStretchAudioProcessor::createEditor()`. It is built from small UI modules and adds no
engine code.

- **Layout.** Horizontal, default 1120x640, minimum 800x450, resizable. Eight group cards live
  in one bounded, scroll-free dial zone, stacked in four columns:
  `[MOTION, COMB] [TONAL, TEXTURE] [BLUR, ENGINE] [AMPLITUDE, CLONE]` (the amplitude card keeps
  the `group_spectral` id). The zone is a fixed 688x336 px rectangle: its width and height are
  the cards' natural size at the standard cell metrics (the size they take at 800x450), and
  that size is identical at every window resolution. The four columns fill the zone width and
  the two cards
  in a column tile its height, so card borders touch (0 px gap) and the cards leave no dead
  space inside the zone. Each column's first card is a hero card, so the Speed, Refractor,
  Cutoff and Blur Amount dials sit on one horizontal line at every size. The
  card widths use fixed combo/toggle cells and knob-bound slider columns
  (labels may condense), so a different host font cannot widen the zone; the
  width is also capped by the reserved spectrograph floor before the zone is
  sized. The waveform above and the full-height spectrograph on the right absorb
  the extra window space: the waveform grows in height (64 px floor at
  800x450) and the spectrograph takes the extra width (at least 13 % of the
  editor width plus a few px of headroom; 107 px at 800x450). The waveform,
  spectrograph and dial zone borders are 5 px apart.
  Each card is a bordered `UiGroupCard` with its group name in the header strip and 5 px
  padding inside the border; adjacent control columns are 5 px apart, so every dial, combo and
  toggle keeps at least 5 px from the card border and from every other control.
- **Controls.** Every APVTS parameter has exactly one bound control with
  `setComponentID(paramID)`. Continuous parameters are rotary `Slider`s with no text box;
  choice parameters are `ComboBox`es; `enabled` and `freeRunning` are `ToggleButton`s in
  ENGINE. The waveform header's `RESET` `TextButton` is the bound control for the momentary
  `resetPlayhead` parameter. All knobs stay circular and never shrink below 48 px; the three
  tiers are 96 (hero), 62 (large) and 48 (small). The four heroes are Speed, Refractor,
  Cutoff and Blur Amount. The large tier is Release, Residual, Phase Decorr, Balance, Limiter,
  Mix, Gain, Clone Amount, Comb Sweep, Pitch Grid and Hold. The small tier is every other
  dial (Pitch, Formant, Tilt, Pluck, Clone Shift/Spread, Blur Width/Tension, Comb
  Notches/Rate and Seed); combos and toggles use fixed cells, not a knob tier.
  Visible labels are group-relative (the group header supplies context); tooltips carry the
  full parameter name. All visible text is ASCII-only. MOTION holds Speed, Release, Hold and
  Interpolation, plus Pluck and Highs in the column beside Release; TONAL holds Pitch, Grid
  and Refractor; TEXTURE holds Formant, Residual and Phase Decorr; AMPLITUDE holds Cutoff,
  Balance, Tilt and Limiter. The ENGINE card is the engine settings and the output stage in
  one card: Bank, FFT, Hop, Seed, Enabled, Mix, Gain and FREE RUN.
- **Value display.** The value line uses the parameter's own `getCurrentValueAsText()`:
  semitones are `st`, Release is seconds, Cutoff and the Limiter read `Off` at 0 and dB
  otherwise, Hold reads `Off` or its division (`1/8`, `1/1`), Spectral Tilt reads `dB/oct`,
  and percentages read `%`.
- **Tooltips.** The editor owns a `juce::TooltipWindow` (parented to the editor, so it works
  in the VST3 host) and uses the editor LookAndFeel's wrap: a tip is laid out with balanced
  line lengths inside 420 px including padding, never cut at the JUCE 400 px default. The
  parameter strings in `getParameterTooltip()` are one concise ASCII line each and say how
  the control acts on the tracked sine partials. The spectrograph carries a longer wrapped tip
  that defines a sine partial and explains its frequency/amplitude/phase analysis and the
  frequency/brightness/time display. There is no separate HELP overlay or help mode: the
  per-control tooltip and the spectrograph tip are the help surface.
- **Display tick.** One `juce::Timer` runs at 60 Hz. Every third tick (20 Hz) the waveform does
  its expensive work (`sampleData()`: one snapshot copy and envelope rebuild). The
  spectrograph runs on every tick, draining the engine's hop-rate partial tap and advancing
  its content-time columns. The processor exposes a cheap `getUiDataRevision()` atomic so a
  headless paint can tell whether its snapshot is stale, plus a monotonic
  `getUiResetEpoch()` that the waveform checks every display frame: a prepare or a committed
  FFT/hop change therefore updates the WARMING UP state on the next frame instead of
  waiting for the 20 Hz sample.
- **Waveform.** `UiWaveform` draws the whole used input history (up to 30 s) mapped to the
  width; there is no zoom. It is **mono** (the processor pushes the mono mix). The trace is an
  antialiased filled envelope sampled at every column boundary. Dry A is magenta, wet B is
  blue, and the A+B blend layer uses a third colour (the per-channel `|A-B|` of the two source
  colours, labelled A+B). The full
  buffer is fill-only; Follow keeps a thin 1 px core. The footer shows the
  `t <pos> s / <capacity> s` time readout (the whole-buffer view has no mode caption; Follow
  adds its span, e.g. `FOLLOW 33 ms`). Follow is one adaptive live window
  (10–150 ms, at least two display frames of playhead motion) centred on the playhead; its A
  trace is read from the engine's real history around the playhead, and B from the live wet
  ring. The playhead is always white. The header carries `FOLLOW`, `A/B WET` and `RESET`:
  `RESET` toggles the automatable `resetPlayhead` bool, and each 0.5 crossing (either edge)
  seeks the playhead to the latest legal input as a seek epoch, so the trace is kept and
  re-anchored rather than wiped.
- **Waveform warnings.** Two large 19 px warnings (2x the old small caption) sit on a
  translucent dark pill over the plot, warm-white text on black, with the trace still visible
  beneath the backing: `WARMING UP` upper-centre and the transient seek warning
  (`Seeking is only available in FREE RUN`) lower-centre, so neither collides with the footer
  time text. The backing is painted below the envelopes and the text above them; on a plot
  too short for both pills the transient seek warning wins. Warming is true while the used
  history is shorter than the 30 s horizon, or during a short post-reset hold. The processor
  publishes a UI-only `resetEpoch` and `warmUntilWrite`: `prepareToPlay` clears the history
  (so the normal 30 s filling keeps the warning up), while a committed FFT/hop change keeps
  the history and sets `warmUntilWrite` to one second of input past the write head, so the
  change shows a brief toast and then clears with the trace intact. In the non-follow view,
  hovering draws a ghost playhead; a click seeks audibly when FREE RUN is on and otherwise
  shows the seek warning.
- **Waveform history.** `UiHistory` keeps a decimated min/max envelope (4096 buckets over the
  horizon) plus a 4096-sample high-resolution recent ring. Input A and wet B are pushed from
  `processBlock` without changing the audio output. The follow copy comes from a const read of
  the engine history around `readPos`; the wet sample is tagged with `getReadPos()` read
  immediately before `renderSample()`. All ring state is lock-free atomics.
- **Spectrograph.** `UiSpectrograph` is a scrolling colour spectrogram with a log↔linear
  frequency axis (5 Hz–20 kHz) and time horizontal. Colour is partial level against a fixed
  full scale: black at -90 dB, magenta at -45 dB, white at 0 dB. The trail is one column per
  display pixel (capped at `kTrailMax = 2208` px); each column stores its display data
  (frequency, pre-tilt level, partial identity), so a display change re-renders existing
  history instead of refilling it. The engine publishes a read-only partial tap at about
  250 Hz (including the dying partials and their dying flag), and the spectrograph
  interpolates each column at its own content time on a signed, uniform content-time grid, so
  forward and reverse playback are both smooth and a stopped playhead freezes honestly. In FREE
  RUN the tap time is the analysis-centre content time. While the host transport is followed the
  tap is stamped with the host sample time of the output hop instead, so the columns, the drawn
  held steps and the audible wet share one timeline (latency-corrected and independent of the
  Speed control); switching between the two time bases re-anchors the grid on the first frame in
  the new base. A dying line's pitch is constant in the engine, so the trail draws the tail
  flat; a partial whose last live `renderFreq` differs from the frozen death pitch is a real
  jump, and the interpolator reports both sides of that boundary as dying, so the dying flag
  alone cannot separate it. The connector break is driven by the ENGINE path: the spectrograph
  compares each identity's `renderFreq` in consecutive hop frames and flags the column interval
  where it jumps by more than `kFrameJumpOct` (0.25 octave). That one signal covers a
  seed/refractor detune change, a death pitch freeze, a tracker re-match and a ghost-plan step,
  while a real glide (even a fast vibrato or a rapid low-partial sweep) moves a small amount per
  hop and still connects. A live↔dying boundary is also a break. The row-span rules are the
  backstop for display-only columns (a supplied or clamped feed has no frame path): a step
  larger than `kMaxConnectRows` needs real same-identity neighbours on both sides (a missing
  neighbour is not evidence of a glide) and a plausible step ratio, and two columns that share
  one content time are one held sample, so a large step between them is a re-measurement jump,
  not motion. The connector's cubic control points never reach across such a break, so a jump
  one column away cannot bow an otherwise flat segment into a vertical seam. A
  trace is drawn only where the tap actually measured it: a line in the older frame and not
  in the newer one ends at the newer
  frame, and a column later than the newest stored frame is empty (a single coarse column may
  still hold a transient measured inside its content interval). The display therefore ends a
  trace at the engine's death time and never repaints the last non-empty frame after the
  sound has stopped. Each partial is a float-coordinate antialiased path with a 2 px core
  and a soft glow whose width follows an absolute 40 Hz bandwidth. Successive columns are
  joined only for the same partial identity `(channel, slot, birth)` and only across a
  continuous glide; a birth or death is an honest gap, never a vertical bar. The three header
  controls are display-only:
  `displayTilt` (±12 dB/oct), `displayAxis` (LOG↔LINEAR blend), `displaySpeed` (0.25x / 2x /
  10x, default 2x). AXIS/TILT recolour the stored history in level buckets; on screen the
  pass is spread over 60 Hz ticks with a fixed budget, newest columns first.
  A seek (a FREE RUN click, or a host locate/loop when the transport is followed) keeps the
  stored history, skips the pre-seek tap frames and re-anchors the column grid on the first
  post-seek frame, drawing that column on the same tick; a host loop therefore keeps the
  pre-loop trace and shows the post-loop content at the new host time immediately at any Speed.
  A stopped tap is treated as a stopped stream: when the tap time (host time while the transport
  is followed) has not advanced for `kTapStallSeconds` — a transport pause with a frozen host
  clock, or no `processBlock` — the grid stops following the tap and keeps scrolling empty
  columns at the wall rate, so the drawn partials end at the last measurement instead of the
  last lines freezing on the strip for the whole pause. The grid never runs away from the tap:
  the first tap advance after a stall, a tap that moves against the direction of travel (a host
  clock that jumped back when playback resumed from the paused playhead, a locate, a loop) and a
  grid more than `kMaxContentLag` from a live tap all re-anchor it on the newest content time,
  so a pause/resume resumes the trace at the new content time within one display tick without a
  manual UI refresh. A frame that re-measures a content time already in the recent window
  replaces that measurement, so the newest reading at a time wins and a stopped tap that
  re-reports the same time with no partials ends the trace at the stop. The FREE RUN content-time
  tap legitimately stops at a clamped playhead, so the stall death applies only to the host-time
  base there. Only a prepare / FFT/hop change clears the trail.

## 6. Determinism and threading

- All engine state lives inside the `SpectralEngine` instance. There is no mutable global
  state and no time-based seeding.
- The only randomness is seeded:
  - `detune[]`: `std::mt19937(seed)` uniform [-1, 1], per slot;
  - `Channel::phaseRng`: a 32-bit xorshift, seeded deterministically per seed and per channel,
    so L and R differ.
- `setSeed(newSeed)` regenerates only the `detune[]` table. The per-channel phase RNG streams
  are seeded once in `allocate`, so a mid-session Seed change does not re-randomise a running
  decorrelation stream until the next prepare. Determinism checks (`same seed -> bit-identical
  wet`) are unaffected.
- A render is a pure function of (input, settings, seed, sample rate, FFT size, hop divisor).
  Two renders
  of the same setup are bit-identical, and independent renders are thread-safe, which is what
  the test render pool relies on.
- In the plugin the engine is shared with the message thread. `processBlock` holds
  `engineLock` for the rendered block; an FFT/hop change is built off-lock on the message
  thread and committed under the lock. The transport state is audio-thread-only: the playhead
  is read once per block, and the wet gate is a `SmoothedValue` touched nowhere else. The one
  transport signal the display reads is the `transportFollowing` atomic, which only selects
  the spectrograph's time base (host time vs analysis-content time); it never feeds audio.
  A `resetPlayhead` edge is detected against the previous block's value and applies
  `engine.seekToLatest()` under the same lock, after the current input sample is written, in
  either transport mode.

## 7. Multi-rate and mid-playback changes

- `autoFFTSize` keeps the analysis window at about 42.6 ms, so N scales with the sample rate:
  44.1/48 kHz → 2048, 88.2/96 kHz → 4096, 176.4/192 kHz → 8192. `prepare(..., 0)` means Auto.
  Explicit 16384 and 32768 are selectable when maximum frequency resolution matters; their
  long windows smear transients and add latency, so they are effect/analysis sizes, not a
  better default.
- `prepare` also takes `hopDivisor` (default 32): `hop = max(16, N/hopDivisor)` and
  `latency = M + hop`. Fine (N/64) doubles the analysis and tap rate and shortens latency;
  Coarse (N/16) halves the rate and adds latency. A hop change is a host PDC jump exactly like
  an FFT-size change and follows the same message-thread swap.
- A mid-playback FFT change is split in two. `buildFftChange(fftSize)` runs on the message
  thread without the lock, prepares a complete scratch engine, and parks it in `pending`.
  `commitFftChange()` runs under `engineLock`, copies the recent input history at its absolute
  positions into the new rings, moves the scratch state in, and calls `resetSynth()` to clear
  stale synthesis state and re-sync the playhead. The audio thread is only paused for the
  commit. `reprepare()` is the single-threaded convenience form used by the offline tests.
- `loadFrameN` reads n samples centred on a possibly fractional position from the circular
  history, handling wrap-around and zero-filling out of range, then resolves the fraction per
  `Interp` (off / linear / cubic). A fractional position below `1e-6` takes the fast path for
  all modes, which is why they agree exactly at unit speed.

## 8. Test harness (`run_tests.cpp`)

Four modes: the synthetic suite (no arguments), a CLI WAV renderer
(`run_tests <in.wav> [bank] [residual%] [speed%] [pitch_st] [refractor%] [formant_st]`), the
offline click-localisation renderer (`--diag-clicks`) and the hop-churn/click-attribution
renderer (`--diag-churn`). The CLI mode renders the file through the current engine, writes
`<in>_resynth.wav` time-aligned to the latency, also renders the frozen v4, and prints both
SNRs, CPU and the maximum difference.

**Click localisation** (`run_tests --diag-clicks <in.wav> <outDir>`). Renders the excerpt at
0.8x once per diagnostic switch combination (`base`, `no-image`, `no-couple`, `no-fix`,
`no-lowpair`, `lock-on`, `nearcut2`, `nearcut3`, `ref1x`) and writes the wet stereo plus
single-channel listening WAVs, `metrics.csv`, `events.csv` and `README.txt`. The switches are
plain engine fields (`setDiagClickSwitchesForTest`, `setHopTapForTest`), never plugin
parameters, and all default off, so the normal suite and the golden render are unchanged. The
click count compares the second difference of a band-passed channel at each analysis-hop
boundary with the local mean curvature of the same band (a frequency/amplitude step at a hop is
a boundary spike; real transients raise both terms). The events file lists the largest per-hop
frequency/amplitude jumps of partials below 250 Hz.

**Hop-churn statistics / click attribution** (`run_tests --diag-churn <in.wav> <outDir>`)
renders the whole excerpt at 1.0/0.8/0.5/0.2x with Blur 0 and 100 %, at defaults. The hop-rate
partial tap follows every slot by its identity key, so a reused slot is a death plus a birth,
never a jump. Per hop and channel it logs births/deaths with their lifetime (hops), slot reuse,
the ghost flag, the largest bass (< 250 Hz) frequency/amplitude jumps, and the lowest measured
line's presence/frequency/amplitude jitter and re-births. The step-8b image phase-correction
trace is collected too. Every click-detector event is attributed to the nearest
birth/death/jump/low-line event or image correction within three hops; events with nothing in
that window are `content`. The table prints the cause counts per channel and the top events;
`churn.csv` holds the same numbers. It is the measurement mode used to separate tracker churn
from the image phase correction, by attributing each detected click to a tracker event or to
an image write.

Suite sections:

1. **Reconstruction at defaults (golden baseline).** Twelve 4 s signals at 48 kHz, rendered
   at defaults and compared absolutely against dry. SNR may not fall below the stored value in
   `tests/reconstruction-baseline.txt` by more than 0.25 dB, and `|level| <= 1 dB`. A
   per-band SNR diagnostic shows where the error lives. Missing baseline entries are a hard
   failure with a regenerate hint. Regenerate with `SST_WRITE_BASELINE=1`.
1b. **FFT-size battery.** Every supported size (1024…32768) with three signals per size, same
   baseline rule under `fft/<n>/<sig>` keys, measured over the steady mid-signal window
   (`max(0.5 s, 1.5 analysis windows)` guarded at both ends) so the file's start-up fade and
   zero tail are not counted as error.
1c. **Multi-rate defaults (Auto).** 44.1/96/192 kHz must be finite, with SNR above 20 dB and
   `|level| < 1.5 dB`.
1d. **Low-frequency support.** 10/15/20/30 Hz at Auto are real gates, plus a per-FFT
   tracked-flag and steady-state SNR table. The tone probe feeds the engine latency tail and
   measures the mid-signal window, so the SNR column is a true steady-state value (there is no
   large-N plateau); the long window's intended smearing is not a spectral gate and the 7b3
   table is the spectral measure.
1e. **Close partials.** 120+140, 120+130 and 120+160 Hz must resolve into two live partials
   with a clean wet-vs-dry SNR and no difference-frequency modulation.
1f. **Close-pair stereo coherence.** A stereo amen break rendered with the resolver on and off
   must not widen the image, and a coherent pair must split identically in L and R.
1g. **Slow-speed bass.** At 1.0/0.8/0.5: a steady 55 Hz tone has no click (windowed second
   difference within 1.6x the local median, equal L/R counts) and no amplitude hole; a 35 Hz
   near-cut tone is tracked and click-free at 0.8 and its line frequency matches 1.0; the
   120/130/140/160 Hz close pairs split at 0.8; a synthesized 55 Hz+harmonics bass mixed with
   the amen break and the dense stereo bass+drums excerpt add no transient beyond the input's
   own local level and keep the L/R counts within 2 dB; hard-panned near-cut and sub-cut lines
   are reproduced on the panned channel and are not invented in the silent one; the bass-band
   L/R correlation stays >= 0.99; CPU at 0.8 stays within 1.5x the 1.0 render. The step-8b
   shared-pair gate is gated directly: hard-panned 55 Hz/1 kHz tones on 0.8 must be skipped
   (the fixed render is bit-identical to the lock-off render while L keeps its own level), a
   centered tone and the stereo amen must still be locked (applied pairs > 0, side/mid no wider
   than lock-off), and the dense excerpt's per-channel low/high click counts and the q-warm
   skipped count are reported with the lock both on and off. The strict lock-disabled click
   target is a real gate: R must reach the content/lock-off click level, with the largest
   correction reported for information.
1h. **Low band first-class.** Steady 10/20/30/40/45 Hz tones at 1.0/0.8/0.5, Auto and 8192,
   must each be one line with one birth generation and no hop churn, with the same frequency
   (within 1 Hz / 1 %) and level (within 1 dB) as the 1.0 render, on both channels. Panned
   L/R/centred tones must carry the line only in the channel that has it (no phantom
   amplitude in the silent channel), with matching frequencies when both channels see it and
   a preserved centred image. A 40+45 Hz near-cut pair keeps both lines at 1.0 and 0.8; the
   merged long-window estimate never overwrites one of them. A low click, a 12 Hz sine burst
   and a low noise burst create no line after the event. At 8192/16384/32768 the long path is
   off bit-identically. CPU is printed at 1.0/0.8/0.5 and must stay within 1.6x the 1.0
   render.
2. **Quality table (informational).** SNR, level and CPU at defaults, served from the cache.
   CPU is "% of one core" through the render pool and is only comparable at the same build
   flags.
3. **Artistic controls.** Auto-size mapping, mid-playback reprepare, the interpolation modes,
   the spectral-gate law, the two-phase FFT-change stall, the sine limiter (off, depth and
   global makeup), tilt, release, pluck/Highs, comb, blur no-op/determinism, pitch, refractor
   and an all-controls-extreme run. Release also has its own
   dying-tail battery: the wet's -60 dB tail is ~6.9*tau for release 0.1/0.5/1.0 (and release
   0 keeps the one-hop fade), the tap's last line lands on the wet's -60 dB end, the tone-off
   second difference stays within 1.6x the steady median, and the dense amen keeps its measured
   partial count and reclaims dying slots without a model collapse. The release runs on the
   output clock: its tail after the quantized onset is the same ~6.9*tau at Hold Off/1/16/1/4/1/1
   (the hold delay is printed separately), and a dying tail keeps one constant frequency
   (<1 cent in the tap, <2 cents in the wet) while the live lines still follow the glide.
3b. **Fractional-speed stationary tone.** Phase-invariant measurement of a 0.5x tone: correct
   pitch, no octave error, no drift and no per-granule wander; a broadband harmonic-envelope
   probe backs it up.
3c. **Reverse-playback symmetry.** The input is pre-filled and the playhead walks backwards;
   the output is reversed again and compared with the forward render.
3d. **Structural invariants.** Hop-aligned time shift, channel swap, gain linearity, seed
   independence at defaults, and true mono (`nCh = 1`).
3e. **Reconstruction diagnostics.** AM-envelope tracking, gap/echo, and two-tone
   intermodulation cleanliness.
3f. **Stereo image under speed.** The side/mid and L/R correlation of the amen break at
   non-unit speed must stay close to the unit-speed render. The deep-bass excerpt must stay
   within +2 dB and 90 % of the matched unit-speed correlation at 80/50 %; the block prints the
   per-band side/mid/correlation and the image-lock applied/skipped/q-warm counts.
3f-bis. **Free-run pause.** The stereo field follows the playhead, not the write head: a
   write-head pause while the playhead is still in correlated content must leave the wet and
   its side/mid and correlation unchanged, at 0.5/0.8/0.2x.
3g. **Pitch modulation.** A pitch sweep through zero must not create a click; the rendered
   frequency view must follow the pitch while the measured frequency stays put.
3h. **Interpolation modes.** Instantaneous-frequency plateaus, continuity and equal means across
   Hold / Linear / Cubic.
3i. **Pitch grid, Hold and combinations.** Grid snap, the audible staircase or ramp between
   held frames, and the Hold tick clock itself: every division (1/2048 … 1/1) is measured from
   the tick counter at 120 and 90 BPM against `round((240/bpm)/2^(12 - index)*fs/hop)`, the first
   tick after a mid-render 120 -> 90 BPM change already has the new spacing, and Off never
   ticks. The CPU drop at 1/1 confirms the between-tick analysis is skipped.
4. **Phase decorrelation.** Determinism, L==R at depth 0 and L!=R above it, energy within 1 dB,
   and a steady tone above the noise floor.
5. **Formant shift.** No-op quality equivalence, no pitch change, the pitch+formant
   non-cancellation case, level neutrality, and determinism.
6. **Harmonic cloning.** No-op equivalence, clone frequency and level, L/R spread, the
   duplicate-frequency matcher, slot budget, level ceiling, and determinism.
7. **Real-material benchmark.** A 2 s segment of `tests/data/prog-amen-8a.wav`: the bank-512 /
   residual-0 render is in the golden baseline, plus bank/residual trade-off checks, the CPU
   crossover, and the residual-follows-transform checks.
7b. **Bank cap.** The same break at several FFT sizes: the high band, octave-band balance,
   spectral centroid, `np <= bankSize`, a lowered bank, and a bank-2 probe proving the dropped
   power is folded, not hidden.
7b2. **Larger banks.** A 2 s dense excerpt at 2048/8192/16384/32768 with bank 512/1024/2048:
   SNR, per-band power and SNR, centroid, live vs candidate peaks (bank saturation), CPU and
   the display-ring memory, plus a 96/192 kHz CPU row. The default bank 512 must render
   bit-identically to an untouched engine, every config must be finite, and `live <= bank`.
7b3. **Neutral-setting neutrality.** An 11 s dense excerpt (the amen plus its time-reversed
   copy) at 2048/8192/16384/32768 and bank 512/1024/2048, every effect at its default, measured
   over the mid-signal window: per-octave band power and band SNR, power centroid, live and
   candidate peaks per hop and CPU. The spectral gates are the octave-band power (1.5 dB, or
   the fold's 2.5 dB on a cap-saturated render), the 2-10 kHz band against the N=2048 render
   (1.5 dB), `live <= bank`, and "saturation only at the bank". Sample-aligned SNR is printed
   but not gated: it includes the intended time smearing.
7c. **Blur as ghost diffusion.** The 1+K spectrum-view lines, even widths (2/4/6/8) and
   ghost count, the linear energy ramp and power preservation, tension convergence
   (collapsed/wide), the dense amen's bank cap and stereo image, and CPU on the amen break.
8. **Parameter stress sweep.** Every engine-facing control at its minimum, a quarter, default,
   three quarters and maximum (choices at every index) on a 440 Hz tone, white noise and a 1 s
   amen excerpt, at 1x and 0.8x for the stereo path. Each cell asserts finite output with
   `|wet| <= 4`, no added click (the dry-referenced windowed second-difference metric, 1.6x the
   source's own local median, with an audibility floor above the source's largest transient),
   a dry-referenced first/last-window DC step <= 0.05 on the steady tone, and bit-identical
   determinism across two forced renders. One line per parameter reports cells, worst click,
   DC, finite/determinism counts and the worst channel/time/value; the section takes ~4 s.
9. **Default no-op table.** The untouched engine and each control explicitly at its default
   (Hold Off, Pitch Grid 0, Release 0, Blur width 2 / tension 0 / amount 0, Balance 100 % with
   cutoff 0, Interpolation Hold, bank/FFT/hop/seed and every other default) must be bit-identical
   at 1x, 0.8x and 0.5x (the low band is on at every speed). The table currently has 23
   explicit defaults and reports 0 differences. A changed struct default or a control whose
   0 % is not the identity fails here.
10. **Transition gates.** Release, Cutoff, Blur, Pitch Grid and Hold are toggled at a block
   boundary in both directions while the 20 ms APVTS-style parameter ramp runs; the 0.8x
   stereo path, the per-pair image lock and the low band are toggled through their test
   switches at 0.8x. The added-click metric must not fire at the transition; the worst
   transition is printed.

**Suite totals.** The current `SpectralStretchTests` run prints 502 `PASS`, 0 `FAIL` and 0
`KNOWN-ISSUE` lines (the slow-speed deep-bass image is now a real check). `gui_tests` runs
932 checks normally and 934 with `--write-docs` (the two extra README
screenshot writes). Test relaxations are logged in
`../reports/11-test-relaxations.md`; a relaxation must be narrow, evidence-backed and must not
hide a real regression.

**Regression table.** Each fixed defect is protected by a gate, not by a one-off run:

| Defect | Gate |
|---|---|
| Hold was a seconds value, not a tempo division | §3i tick period at 120/90 BPM and the mid-render tempo change |
| Pitch Grid snapped after Pitch/Clone/Blur | §3i clone/blur/Hold+Pitch "built from the snapped source" gates |
| Blur width/tension did not converge | §7c even widths, linear energy ramp, tension convergence |
| 0.8x image lock stepped a hard-panned rotor | §1g image-lock 0.8x per-channel click gate |
| Release ran on the analysis clock / dying pitch moved | §3 output-clock tail at every hold division, dying-pitch flatness |
| The drawn trace drifted from the engine | `gui_tests` UI==engine trace gate (1120x640 and 800x450) |
| Slow-speed high band widened: the greedy pair match put two partials on one frequency | §3f deep-bass per-band table and the promoted 90 % check |
| A default silently became non-identity | §9 default no-op table |
| A parameter setting cut/churned/NaN'd or was non-deterministic | §8 parameter stress sweep |
| An effect toggle clicked | §10 transition gates |

**UI == engine trace gate (`gui_tests`).** A tone with a pitch vibrato plus a partial that is
born and later dies is rendered through the real processor at 60 Hz. For every stored column
whose bracketing tap frames already existed when the column was built, the drawn (hz, amp) of
every line must equal the engine-only interpolation: linear only while the identity lives, a
step at a dying tail, a death that ends at its measured frame, and a birth that never appears
before its frame (1 px / 1 % amp), at 1120x640 and 800x450.

**Timing gates.** CPU gates use the median of three timed runs after one discarded warm-up and
state their margin; the GUI resize and free-run seek/tick budgets do the same, so a loaded
machine cannot fail a gate that measures the same code. The golden baseline and every audio
gate are unaffected by the timing method.

**`compare()` semantics.** `compare()` accumulates over sample indices from `skip` to
`dry.length - 4096` (the tail is dropped because playback would not have it) and compares
`wet[i]` with `dry[i]`. SNR is `10*log10(E_dry/E_err)`, level is `10*log10(E_wet/E_dry)`. At
fractional speed a stationary tone carries an uncorrelated phase offset, so sample-aligned SNR
reads about -3 dB even for a correct render; fractional-speed checks therefore use
phase-invariant measures instead of `compare()`.

**`check` vs `checkKnown`.** `check` failures increment the failure counter and fail ctest.
`checkKnown` prints `KNOWN-ISSUE` and never fails. Promote a KNOWN-ISSUE to a real `check`
when its limitation is fixed.

**Render pool.** `runJobs` renders each unique (signal, engine, settings) once, caches it
suite-wide, dedupes within a batch, and runs fresh renders on a work-stealing pool of
`min(hardware_concurrency, 16)` threads. Determinism checks use `force` to bypass the cache.

## 9. Limitations and design notes

- **Model floor.** The sine + measured-residual model cannot reach dry == wet on dense noise
  and impulsive material. The golden baseline is the practical quality contract; the target is
  to keep raising it, not to reach 0 dB.
- **Low band (4c).** One line only; no 5 Hz support (below the first long-window bin); does not
  follow sub-0.17 s low transients. It is measured after the step-4 shaping, so the formant
  warp, tilt and sine limiter do not shape it; the pitch grid, spectral gate, comb, the
  blur/clone spawners and the amplitude ramp do apply. It uses its measured amplitude directly
  (no output compensation) and the envelope lock leaves its band gain at 1. A mixed low +
  higher-content signal can slightly over-compensate the higher partials. The follower's
  frequency adoption and the near-cut frequency stabilisation apply when the phase lock is
  released (speed magnitude != 1); at unit magnitude each channel renders its own measured
  line and the step-8 lock holds the image.
- **Close pairs (4d).** Steady pairs only (the window is past-only); a pair with another main
  peak within ±4 bins is left alone; detection is master-channel based, so a hard-panned-right
  pair whose left channel has no energy is not split; a follower only adopts the master's pair
  when the playhead content is correlated; a 10 Hz pair at 0.17 s is near the fit's resolution
  limit; the two lines inherit the merged peak's step-4 shaping gain, then pass through the
  gate, comb and spawners like any measured partial.
- **Reverse playback.** The amplitude ramp needs the next frame's target, so the backward
  direction's envelope leads by one hop.
- **Hold 1/16 quantization.** A frame hold updates the model only at its ticks. The tick is
  phase-continuous: it runs the same stereo coupling/image lock as a non-unit-speed hop, and
  the measured phase (and, for a matched pair, the image) correction is applied through the
  rotor increment over the first held hops instead of stepping the rotor state or writing it
  at the frame boundary. A steady tick therefore has no right-biased click: on the committed
  bass excerpt the steady-tick second-difference peak is equal on L and R within 1.25x (and
  the Hold Off render is the control at the same times). What remains is the **intended
  stutter**: a tick where the content itself changes note (the strongest low line jumps more
  than 100 cents or 3 dB) steps the model once and is deliberately abrupt; the suite prints
  those content ticks separately and excludes them from the click-bias gate. The frozen frame
  also costs some image accuracy on dense/panned material: on the bass excerpt 1/16 at 100 %
  measures +3.8 dB side/mid and L/R correlation 0.61 (Hold Off: +0.25 dB, 0.93); at 80 % the
  hold is +0.2 dB and 0.72 (Hold Off 0.79) and at 50 % +0.8 dB and 0.75 (Hold Off 0.92). The
  hold freezes one per-channel estimate for its period, so an analysis block sees one
  measurement instead of the every-hop average; the residual is that frozen-frame cost, not a
  tick step. The suite gates the click bias, the absolute hold floors and the measured
  frozen-frame drop; the unit-speed image is bounded to the measured frozen-frame value.
- **Slow-speed deep-bass image.** The 7b/8b pairing makes the deep bass hold its image at
  80/50 %: +1.9/+1.7 dB side/mid over the 100 % render and 0.79/0.92 L/R correlation, which is
  92.6 %/99.1 % of the unit-speed render's correlation **over the same content**. Comparing an
  absolute 0.90 against the full-length 100 % row is not an image target on this excerpt: the
  source's own median L/R correlation over the 1.6 s an 80 % render covers is 0.842 (the full
  2 s is 0.956 and the matched 100 % render is 0.852), so a faithful render cannot reach 0.90
  there without becoming narrower than its input. The speed-specific excess is therefore held
  as a fraction of the matched unit-speed render; the per-band table and the applied/skipped
  pair counts are printed by the suite, and the residual is the sine model's width in the
  150 Hz-1 kHz band (the 100 % render is already within 0.25 dB of dry on this pan).
- **Large FFT sizes.** A 32768 window is 683 ms with 363 ms latency; its time smearing is the
  intended trade for frequency resolution, not a spectral defect. Sample-aligned wet-vs-dry SNR
  on transient material falls with N because of that smearing (the suite measures it on a
  mid-signal window and does not gate it), while the steady-state spectrum stays neutral on
  dense programme: every octave band from 125 Hz to 16 kHz is within ~1.1 dB of dry at every
  size and bank, the 2-10 kHz band is within ~1 dB of the 2048 render, and a steady 10-30 Hz
  tone reconstructs at > 87 dB even at 32768. There is no large-N spectral thinning or pure-tone
  plateau; the long window buys resolution by smearing time, nothing else.
- **Residual under pure pitch.** A pure Dirac click train can lose RMS because the partial
  bank loses the coherent spike when the lock releases; real drum material stays within 1 dB.
  Refractor has no global ratio, so the residual is unchanged by it.
- **Bank cap.** The fold is power, not phase: a band carried by a few lines has the right
  energy but not the dropped peaks' fine structure. A lowered bank is a genuinely smaller
  model.
- **Formant on sparse material.** The energy-neutral warp can change a lone fundamental's
  level slightly (about 1 dB); it never moves the frequency.

## 10. Build and run

```bash
cd SpectralStretch
cmake -S . -B build -DSPECTRALSTRETCH_BUILD_TESTS=ON   # configure; tests default OFF
cmake --build build --target SpectralStretchTests -j   # offline engine + tests (no JUCE)
ctest --test-dir build --output-on-failure             # engine_tests + vst3smoke + gui_tests
cmake --build build --target SpectralStretch_All -j    # JUCE plugin (VST3 + Standalone)
```

- `SpectralStretch` on its own is only the shared-code static library. Use
  `SpectralStretch_VST3`, `SpectralStretch_Standalone` or `SpectralStretch_All`.
- The build defaults to Release (`-O3 -DNDEBUG`) and the DSP targets add
  `-ffp-contract=off`, with no fast-math. That is what keeps the optimised build
  bit-identical to the unoptimised one and the golden floors stable. MSVC uses `/O2` and
  `/fp:precise`.
- AVX2/FMA is on by default on x86-64; `-DSPECTRALSTRETCH_AVX2=OFF` builds the scalar
  fallback.
- `SPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD` (default ON) copies the built VST3/Standalone
  into the user plugin folder; CI turns it off and packages from the artefacts tree.
- Test binaries: `build/SpectralStretchTests` (ctest `engine_tests`), `build/vst3smoke`
  (ctest `vst3smoke`) and `build/gui_tests` (ctest `gui_tests`, advisory PNGs under
  `build/gui-snapshots/`; `--write-docs` also writes the README shots to `docs/`, adding the
  two screenshot checks). The engine tool prints the full PASS/FAIL transcript and
  accepts a WAV for A/B renders.
- The installed Linux bundle is `~/.vst3/SpectralStretch.vst3` (a directory). Compare its
  `Contents/x86_64-linux/SpectralStretch.so` with the one under
  `build/SpectralStretch_artefacts/Release/` after a build.

See `DEVELOPING.md` for a full local build walkthrough and `BUILDING.md` for Windows/macOS,
presets, packaging and CI.
