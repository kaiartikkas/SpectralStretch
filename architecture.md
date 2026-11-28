# SpectralStretch v5 — Architecture Reference

> **Fork note (task 00).** This document ships in the **specfreeze6 fork** (plugin
> `SpectralStretch6`, code `SpS6`, v6.0.0): the engine + tests are unchanged from the
> frozen specfreeze5, but the fork ships **no custom UI** — `PluginProcessor::createEditor()`
> returns `nullptr` and hosts fall back to their default editor (Bitwig's built-in
> parameter UI; the JUCE Standalone wrapper uses `juce::GenericAudioProcessorEditor`).
> The custom-UI implementation lives in the **frozen `specfreeze5`** (`Source/Ui*.*`,
> plugin `SpectralStretch5`/`SpSt`); its §5 UI notes there are the reference for the
> later UI merge. The engine sections below are unchanged and authoritative.
>
> **Task numbering (read before cross-referencing).** This doc carries **two** task
> number series: the inherited **specfreeze5-era** numbers (01 = UI-blank fix, 07 =
> sub-bin bias, 08 parked, 13–18 UI, 20 = VST3 crash — see §5 and §9) and the **fork's
> restarted** queue (`tasks/00-fork-setup` done; `tasks/01-sine-limiter-strength`, 02–10
> pending). They are independent: the fork's **task 01 (sine limiter strength)** is not
> the specfreeze5-era **task 01 (UI blank)**. Context disambiguates each mention.

A precise map of the engine for future agent sessions (you read the root `AGENTS.md` first,
then exactly one brief from `tasks/`) and for the user. Per AGENTS.md, every task keeps the
relevant section of this doc current; the code is the source of truth — if this doc and the
code disagree, trust the code and fix this doc. Code is referenced by file + function/step
name, not line numbers (they drift).

## 1. What this is

**SpectralStretch** is a JUCE VST3 + Standalone plugin ("CustomAudio", code `SpSt`,
`Source/PluginProcessor.cpp`) that is a **spectral sine-resynthesis time-stretcher**: it
re-synthesises the incoming stereo stream as a per-channel bank of up to 512 sinusoidal
partials (SIMD complex rotors, `PartialBank.h`) plus an optional band-shaped noise layer
(`NoiseLayer`), driven by a playhead that moves over the input history at `speed`. Time
stretch, pitch, refractor (per-partial random detune) and the v5 "artistic" controls are all
applied on top of the same core.

**v4 / v5 relationship.** The frozen v4 engine lives in `tests/SpectralEngineOLD.h` and is
compiled into the test tool as `ss_v4::ss::SpectralEngine`. It is a **reference baseline, not
the goal** — the goal is the incoming stream. The sacred rule: **at all default settings v5
must reconstruct the input at least as well as v4 — never worse, and better is allowed.**
`ctest` asserts this relatively: v5's wet-vs-dry SNR and level deviation must be no worse than
v4's by more than 0.25 dB (`run_tests.cpp`, section 1). Every feature's default value is an
exact no-op, and the code is written so default values take no-op *code paths* (e.g. the
`phaseDecorrelation > 0` guard in `updateRotors`), so every default takes a no-op code path.
The reconstruction battery prints `max|diff vs v4|` as **information only** (it is not the
gate): it was 0 while v5-at-defaults matched v4 bit-for-bit, and is now small-but-nonzero
(e.g. ~0.07) because task 07 made v5's sub-bin estimate unbiased — v5 is now *better* than
the biased v4, which the sacred rule explicitly allows ("better is allowed").

**ctest is the oracle.** Green means 0 `FAIL` lines; only `FAIL` fails the run
(exit code of the `engine_tests` test). `KNOWN-ISSUE` lines (`checkKnown`) are documented,
task-owned engine limitations: they print but never fail the suite, and the owning brief must
promote them to real `check`s (passing) when the limitation is resolved. Observed state
(task 07 landed, 2026-11-28): **100% pass, 0 FAIL, 0 KNOWN-ISSUE, ~17.6 s wall clock** —
task 07's fractional-speed finding was a real (v4-inherited) sub-bin bias and is now **fixed**;
its `checkKnown` was promoted to a real phase-invariant + drift-free `check` (see §8/§9).

## 2. Module map

`Source/` (engine files are small on purpose, ~160–340 lines each):

| File | Role | Key functions |
|---|---|---|
| `SpectralEngine.h` | API surface, `Params` struct, per-channel `Channel` state, tuning constants | `prepare` / `reprepare`, `renderSample`, `setSeed` / `setBankSize` / `setResidual`, `autoFFTSize`, `writeFrame` / `delayedDry`, `resetSynth`, `SpectrumView` / `takeSpectrumView()` (task 17, const pure-read UI snapshot) / `extendWithPlayhead()` (task 18, const pure-read playhead/buffer snapshot extension) |
| `SpectralMath.h` | Fast math + real FFT (stable, rarely touched) | `fastSinCos`, `fastAtan2`, `fastLog`, `softLimit` (sine limiter), `RealFFT` (radix-2 + split, `forward`/`inverse`) |
| `PartialBank.h` | Per-channel synthesis voices | `PartialBank::render` (AVX2/FMA or scalar), `NoiseLayer` (overlap-add ring, `nextAngle` xorshift) |
| `EngineCore.cpp` | Setup, reset, per-sample render, playhead, frame loading | `allocate`, `prepare`, `reprepare`, `autoFFTSize`, `resetSynth`, `renderSample`, `advancePlayhead`, `copyRange`, `loadFrameN` |
| `Analysis.cpp` | Short-window + noise-layer analysis | `prepareShortAnalysis`, `prepareNoise`, `hannKernelLut`, `addBandPower`, `shortBandPower`, `estimateNoiseShape`, `updateNoise` (step 9) |
| `Partials.cpp` | Per-hop orchestrator, peak picking, tracking, rotor/amplitude updates | `analyseAndPrepare` (orchestrator), `pickPeaks` (steps 1–3), `trackPartials` (7), `updateRotors` (8) |
| `Shaping.cpp` | The v5 artistic stages + sub-bin calibration | `buildCalibration` (task 07), `refinePeaks` (4, sub-bin + **formant envelope warp** + sine limiter + tilt), `applyLoudnessGate` (5), `envelopeLock` (6) |
| `run_tests.cpp` | Offline test tool + WAV renderer (no JUCE) | `renderNew` / `renderOld`, `runJobs` (render pool), `compare`, `diffStats`, `toneDb` / `tonePhase`, `check` / `checkKnown`, sections 1–7 (+ 3b) |
| `PluginProcessor.cpp/.h` | JUCE APW glue | APVTS params + 20 ms smoothing, `prepareToPlay`, `timerCallback` (deferred FFT-size swap), `processBlock` (mix/gain/enable) |
| `UiTheme.h/.cpp` | Standing UI theme (task 13) — palette tokens, fonts, spacing, shared drawing helpers, the sharp scrollbar LAF (task 19) | `drawSharpBox`, `drawText`, `drawSectionTitle`, `bg/panel/line/text/muted/accent`, `s1..s4`, `SharpLookAndFeel` |
| `UiControls.h/.cpp` | Sharp control primitives (task 13) — APVTS-bound widgets for the UI | `UiBound` (value get/set + repaint), `UiSquareKnob`, `UiMeter`, `UiSwitch`, `UiSegmented`, `UiStepper`, `UiSectionPanel` |
| `UiEditor.h/.cpp` | The custom editor (task 14) — the spec §2 vertical section stack, sizes, slots, task-19 fit (Viewport/Column) | `SpectralStretchEditor` (8-section column in a `juce::Viewport`, 560×760 / 420×560, content min 992px), `SpectralStretchEditor::Column` (min-clamped stack), `UiEditor::PlaceholderSlot` (task 17/18 slots, `install()`), `UiEditor::StatusReadout` (HEADER readout), `UiEditor::HeaderRow` (`enabled` switch) |
| `UiSpectrum.h/.cpp` | SPECTRUM hero display (task 17) — live partials + residual spectrograph from a read-only engine snapshot | `UiSpectrum` (30 fps `juce::Timer` → `getEngineSpectrumView()`, log-Hz grid + linear bonus axis, accent partial bars, residual band fill, top-right readout; `paint` reads only the stored `SpectrumView`) |
| `UiPlayhead.h/.cpp` | PLAYHEAD / buffer strip (task 18) — playhead position + buffer contents from the same read-only snapshot (spec §4, R7) | `UiPlayhead` (30 fps `juce::Timer` → `getEngineSpectrumView()`, 2.0 s window tab 0.5–8 s; one x-mapping `x = right − (writeCount − i)/(W·fs)·width`; buffer waveform, write head, playhead + 2px cap, M-sample analysis-window bracket, latency tick, lookback-gap shading, right-side tabular readout; `paint` reads only the stored `SpectrumView`) |

The per-hop pipeline is **one method per step**; the header comment in `Partials.cpp` is
canonical — reproduced here:

| Step | Function | File | What it does |
|---|---|---|---|
| 1–3 | `pickPeaks` | `Partials.cpp` | local maxima above the gate → window-sidelobe rejection → keep the strongest `bankSize` |
| 4 | `refinePeaks` | `Shaping.cpp` | refine freq/amp/phase (parabolic, window-centre phase); **formant envelope warp + sine limiter + spectral tilt live here** |
| 5 | `applyLoudnessGate` | `Shaping.cpp` | loudness gate ("peak killer") + output energy compensation `ch.comp` |
| 6 | `envelopeLock` | `Shaping.cpp` | short-window band-energy lock (attack boost / echo cut) → per-band `envGain` |
| 7 | `trackPartials` | `Partials.cpp` | match peaks to tracked slots, births, frequency-sorted order, dying-slot fades |
| 8 | `updateRotors` | `Partials.cpp` | phase lock, amplitude steps (release hook); **phase decorrelation + coherent FM live here** |
| 9 | `updateNoise` | `Analysis.cpp` | noise-layer frame: random-phase spectra → iFFT → Hann → overlap-add into the ring |

All nine steps run from `analyseAndPrepare` (`Partials.cpp`) once per hop, in that order.
Per-sample synthesis is separate: `renderSample` (`EngineCore.cpp`) renders the sine bank
plus one ring sample per channel.

## 3. Per-hop pipeline walkthrough

Per channel, each hop (`hop = max(16, N/32)` samples; at the default N = 2048: hop 64,
latency `M + hop` = 1088):

1. **Frame + FFT** — `analyseAndPrepare` loads a centred periodic-Hann frame of length N via
   `loadFrameN`, runs `RealFFT::forward`, forms power `P[k]`. The analysis centre is
   `readPos + (hop−1)·effSpeed` (the playhead position at the *end* of the hop), capped at
   the latest written sample (`renderSample`).
2. **Steps 1–3, peak picking** (`pickPeaks`) — local maxima in `[kLo, kHi]` (~20 Hz to Nyq)
   above the gate; the user `floorGate` (dB of sinusoid amplitude) can only *raise* the
   built-in gate (≈ −90 dBFS, `gateM2` in `allocate`); sidelobes of much stronger neighbours
   are rejected (≤ 4 bins & > 20×, or within 8 bins & > 100×); the strongest `bankSize` by
   `selTilt`-weighted score (selection weighting only, never level) are kept, still sorted by
   frequency.
3. **Step 4, refinement + shaping** (`refinePeaks`) — the sub-bin position is a **calibrated unbiased** estimate (task 07): the 3-bin log-parabolic
    fit `pb = 0.5(l0−l2)/(l0−2l1+l2)` is a monotone but *biased* function of the true offset δ
    for the Hann window, so `buildCalibration()` (built in `allocate`, N-dependent) inverts it
    once per FFT size into a 4096-point `pb → δ` table plus the exact peak-amplitude correction
    `gain(δ) = |W(0)|/|W(δ)|` (≤ 1.178). `refinePeaks` interpolates the table:
    `freq = (k+δ)·binHz`, `magPk = mag·gain(δ)`, then the Hann coherent gain `4/N`; flat
    profiles (`den ≥ −1e−6`, e.g. a noise floor) fall back to the bin centre with gain 1, and
    the sinusoid phase *at the window centre* (`arg X[k] + πk`) is unchanged. The **unshaped,
    unwarped measured** amplitude is stored as `pkAmpRaw` **before** the formant warp, the
    Spectral Tilt (`Gain(f) = (f/1 kHz)^tilt`) and the Sine Limiter (task 01, below).
    **Formant = amplitude-envelope warp (task 02b; not a frequency shift).** For
    `formantSemis != 0`, every partial keeps its measured frequency (the pitch/note is
    unchanged) but takes its amplitude from the envelope sampled at `f_j/r`,
    `r = 2^(formantSemis/12)`: `A'_j = Env(f_j/r)`. `Env` is the piecewise-linear
    interpolation of the ascending `(pkFreq, pkAmpRaw)` measured peak list in **log
    frequency**, flat-extrapolated outside the measured range (clamped to the first/last
    peak amplitude). Both `pkFreq[j]` and `pkFreq[j]/r` are monotone in j, so one merged
    cursor keeps the pass O(np). `formantSemis == 0` skips the warp entirely
    (`A = pkAmpRaw[j]`, so the default render is bit-identical). `pkAmpRaw` stays unwarped,
    so the envelope lock keeps seeing the measured energy (like the tilt/limiter) and does
    not fight the formant; step 5's comp normalises the warped total to `eFrame`, so formant
    changes the **balance**, not the loudness. The residual **noise layer is not warped**
    (formant applies to the sine partials only) — see §9.
  4a. **Sine Limiter knee + makeup (task 01, range capped in task 01b).** The plugin range is
    **−96…0 dB** (`PluginProcessor.cpp`; task 01b capped the earlier −128 dB range because the
    0.1×t floor pushes deeper settings into inaudibility with no further audible change), and
    `softLimit` (`SpectralMath.h`) is a **hard knee with a floor at 0.1× threshold**: for
    `x > threshold`, `out = F + (threshold − F)/(1 + (x − threshold)/threshold)` with
    `F = 0.1·threshold` — continuous at the knee, strictly monotone, `out → F` as `x → ∞`.
    At the deepest setting (threshold = 10^(−96/20) = −96 dBFS) a partial well above the
    threshold is clamped to F = 10^(−116/20) = −116 dBFS.
    **Makeup gain (task 01b):** `refinePeaks` accumulates the post-limit partial energy
    `ePost = Σ 0.5·A_shaped²` next to the pre-limit `ePart` and, after the loop, scales every
    `pkAmp` by `makeup = clamp(sqrt(ePart/ePost), 1, kMakeupMax = 1e7)` (140 dB cap). The
    limiter's energy reduction is thus undone (`ePost·makeup² = ePart`), so the total level
    stays put while the spectral balance distorts — "compress + makeup gain", not a volume
    drop. `pkAmpRaw` is untouched, so the envelope lock keeps seeing the unshaped energy and
    does not fight the makeup. Stage order is **tilt first, then limiter** (the limiter caps
    the final, post-tilt level). Off-rule unchanged: threshold ≥ 1 or ≤ 0 (0 dB) returns `x`
    unchanged, so `ePost == ePart` bit-for-bit, `makeup == 1` exactly, and the default render
    is bit-identical (pinned by an explicit max|diff| == 0 row in §8).
4. **Step 5, loudness gate + compensation** (`applyLoudnessGate`) — partials louder than
   `10^(loudnessGate/20)` are hard-killed (amplitude and `pkAmpRaw` zeroed). Then the output
   compensation `ch.comp` is set per frame: target = √(wanted/ePart) clamped to [0.25, 8],
   where `wanted = ePart + (1−residual)·(eFrame−ePart)` (the sines make up the part the
   residual doesn't), smoothed over hops (`comp += 0.3·(target−comp)`). **Comp exemption +
   makeup (task 01/01b):** `ePart` is the **post-tilt, pre-limiter** partial energy
   (`A_preLimit`), not the shaped `pkAmp` — and the limiter's energy reduction is undone by
   the step-4 makeup gain, so the final partial energy is `ePost·makeup² = ePart` and this
   compensation normalises it to `eFrame` at every limiter setting (the "volume is made up"
   invariant). With the limiter off, pre- == post-limit, so every default/tilt render is
   bit-identical. (The loudness gate's own compensation is unaffected: when it is on it
   recomputes `ePart` from the gated partials.)
5. **Step 6, envelope lock** (`envelopeLock`) — a short window (~5 ms, `kShortSeconds`) at
   the same centre measures the source's true short-time energy per coarse band
   (`shortBandPower`, ~half-octave bands from 250 Hz) and compares it against the energy the
   *unshaped* partials (`pkAmpRaw` × `ch.comp`, coherent sum spread with `hannKernelLut`)
   would produce. Per band: deviation with a 0.25 dB dead band; attenuation down to −40 dB;
   boost **only on a detected attack** (rise > 2 dB above the slow per-band average, scaled
   1/3, up to +15 dB) → `envGain`. This keeps the sines' energy locked to the true envelope:
   no pre-echo, crisp attacks.
   5b. **Step 6b, clone spawn — the ghost-slot pattern (task 03).** `appendClonePeaks`
   (`Partials.cpp`) runs **after** step 6 and **before** step 7. When `cloneAmount > 0`, for
   each live peak `j` it appends one *ghost* peak at `f_j · 2^(cloneShift/12)`, amplitude
   target `pkAmp_j · cloneAmount`, inheriting the source's measured phase (`pkCr/pkCi`) and
   its coarse envelope band (`pkBand_j`, so the clone follows its original's short-time
   envelope). The ghosts are **merged into the peak list in ascending frequency** (one
   in-place merge via `mergePeaks`), then steps 7–8 treat them exactly like measured
   partials: births, amplitude ramps, release/fades, slot allocation and the SIMD bank all
   come for free — there is no parallel amplitude pipeline. A `pkGhost[j]` flag marks the
   ghosts (consumed by step 8). Running after step 6 is deliberate: the envelope-lock energy
   estimate and the originals' targets see only measured partials, so cloning **adds** level
   on top and never steals it. **`cloneAmount == 0` returns immediately** (no candidate scan,
   no merge, no ghost: the exact no-op path). Ghosts whose shifted frequency falls outside
   `[20 Hz, 0.49·fs]` are skipped (the rotor would otherwise clamp/alias at Nyquist).
   **Slot budget (decision):** live input partials always have priority. Ghosts may use only
   the slots the originals leave free, `ghosts ≤ bankSize − np` (also capped by the peak
   scratch capacity). When the budget is smaller than the candidate count, the **quietest**
   sources lose their clone first (`nth_element` on `pkAmp`); no original is dropped or
   starved. Births are two-pass — all measured partials first, then ghosts — so a ghost can
   never take a free slot ahead of a measured partial.
   **Level (decision):** clones are a musical *stack* (option (a) of the brief, not a
   normalised copy): an equal-amplitude copy adds at most `20·log10(2) = 6.02 dB` when
   coherent, so the documented ceiling is **wet ≤ no-clone wet + 6 dB** at Clone/Spread
   100 % (measured +3.01 dB on the two-tone, +4.69 dB on the 40-harmonic saw). The
   originals' partial targets are unchanged; with the duplicate-tolerant matcher the
   un-cloned (odd) harmonics stay within ~0.1 dB of the no-clone render, while a clone that
   lands on an existing (even) harmonic adds coherently (+6 dB).
6. **Step 7, tracking** (`trackPartials`) — each peak (measured **or** ghost) matches the
   nearest live slot within `max(1.5·binHz, 1%·f)` (first two frequency-neighbours);
   unmatched slots are killed and faded out linearly over one hop (`step = −amp/hop`);
   births take silent slots (`|amp| < 1e-4`) and start at zero amplitude — measured
   partials first, then ghosts (task 03 priority). **(task 03 follow-up)** while
   `cloneAmount > 0` the matcher is **duplicate-tolerant**: a clone that lands exactly on an
   existing harmonic has two peaks at nearly the same frequency, and sub-bin jitter can flip
   their order between hops. The scan pointer therefore does **not** advance past the chosen
   slot, and already-matched slots are skipped, so the second near-duplicate peak reuses the
   remaining slot instead of failing to match and re-birthing every hop. At
   `cloneAmount == 0` the original matcher path is unchanged (bit-identical no-op). The new
   frequency-sorted order becomes the bank's `loopCount` range (rounded up to 8 for the SIMD
   loop).
7. **Step 8, rotors + amplitudes** (`updateRotors`) — per kept peak:
   * **Phase lock.** Effective rate `fEff = f·exp2((pitchSemis + detune[s]·refractor·36)/12)`
     (refractor spreads slots by a seeded per-slot detune `detune[s] ∈ [−1, 1]` from
     `setSeed`). **(task 02b)** Formant is **not** in `fEff`: it is the step-4 amplitude-
     envelope warp, so every partial frequency (pitch) stays at its measured value. Pitch and
     formant are therefore independent (pitch −12 + formant +12 does not cancel), and at
     formant 0 this expression is bit-identical to the pitch/refractor-only operand.
     **(task 03)** a ghost adds its seeded spread detune into the same `exp2`:
     `+ detune[s]·cloneSpread·kCloneMaxDetuneSt·ch.cloneSign` (max ±0.5 st at 100 %), with
     `ch.cloneSign = +1 (L) / −1 (R)` so a mono input's L/R clones detune in opposite
     directions (`cloneSpread == 0` skips the term: L == R exactly). Originals keep the
     exact old operand.
     The hop's rotation step is the nominal rate corrected by a fraction of the
     phase error vs the measured phase: `delta = lockW·e/hop`. **`lockW = lockS·lockP·lockR`
     fades this correction out** — `lockS` reaches 0 at |speed − 1| ≥ 0.01 (at non-1.0
     speeds the analysis centres advance faster/slower than 1 output sample, so a
     hard phase lock would fight the stretch), `lockP` at |pitch| ≥ 0.02 st
     (task 02b: the fade is on the **pitch offset only**. Formant is the step-4 envelope
     warp and moves no rotor frequency, so it must not release the hard phase lock; at
     formant 0 this term is bit-identical to the old |pitch| fade), `lockR` at
     refractor ≥ 1/1800. **(task 03)** a ghost has no measured phase of its own (its
     `pkCr/pkCi` are copied from its source), so its correction is forced to `delta = 0`:
     the clone **free-runs** at its shifted rate. Without that, the lock would pull the
     clone back onto the source's frequency (the measured phase advances at `f`, not at
     `f·ratio`), so ghosts are deliberately free-running. A clone that lands exactly on an
     existing harmonic used to produce a cancelling sideband on the odd harmonic below it
     (−8.2 dB at the saw's 330 Hz). That was **not** the free-run: two near-duplicate peaks
     (the 220 Hz original and the 110 Hz clone's ghost) were churning slots every hop in
     step 7, and each re-birth re-seeded the ghost with the source phase. The
     duplicate-tolerant matcher removes the churn (the free-run itself is unchanged) — see §9.
   * **Amplitude ramp.** Target = `pkAmp·ch.comp·envGain[band]`. **The band is the
     *measured* (original) frequency's band** — a pitch shift moves the *rotor* frequency
     while the amplitude and envelope stay locked to the original band; **(task 02b)** the
     formant warp likewise reassigns amplitudes on the measured bands and never moves a
     rotor. That decoupling is the feature (a time-domain formant filter cannot do it). **(task 03)**
     a ghost targets `pkAmp_source·cloneAmount·ch.comp·envGain[sourceBand]`: it is a copy of
     its source's shaped partial and inherits the source's band, so it follows the same
     short-time envelope.
     Attacks always reach the
     target within the hop (linear one-hop ramp, exactly v4). **Decays** (target < current)
     follow an exponential release when `release > 0`:
     `ampEnd = target + (ampStart − target)·exp(−hop/τ)` with `τ = release × 1.5 s`
     (`kReleaseMaxSecs`) — re-targeted every hop, so a hard-gated tone leaves a smooth,
     longer tail; `release = 0` is the exact v4 linear ramp.
   * **Phase decorrelation** (task 04). If `phaseDecorrelation > 0`, each partial's unit
     rotor state is rotated by a draw from this channel's own xorshift stream
     (`ch.phaseRng`), uniform in `[−0.8·depth, +0.8·depth]` rad (`kPhaseJitterRad` ×
     depth). Rotating the *unit* state is phase-only — amplitudes, steps and energy are
     unchanged. The cap exists because *coherent* structures (a tone's in-band energy, a
     click spike) lose level ≈ `1 − (sin j / j)²` against a phase-uniform cloud; at
     j = 0.8 rad that is ≈ −0.95 dB, inside the ~1 dB energy budget. The `> 0` guard keeps
     the default bit-identical.
   * **Partial FM / spectral vibrato** (task 04). If `fmDepth > 0`, the SAME coherent phase
     offset is added to every partial (measured **and** clone ghost — they are ordinary peaks
     in this loop) **after** the decorrelation rotation (so random depth and coherent depth
     compose). One shared accumulator `fmPhase` is advanced **once per hop in `renderSample`
     (before the channel loop)**: `φ += 2π·clamp(fmRate, 0.1, 25)·hop/fs`, so both channels
     read the same φ and a mono input stays exactly L == R. Per-partial deviation
     `δ_j = kPhaseJitterRad · fmDepth · fmEmphasis(j, np, fmHighEmp) · sin(φ)` is applied by
     rotating the **unit** rotor state (`zr/zi`), never `amp`/`step` → energy invariant.
     `fmEmphasis` (`SpectralEngine.h`) is the linear rank ramp `(j+1)/np` at High-Emphasis
     1 and flat `1.0` at 0; the division makes the top rank exactly 1.0, so at `fmDepth 1`
     / High-Emphasis 100 % the highest partial peaks at exactly `kPhaseJitterRad` (0.8 rad).
     **The rotation is temporary:** the applied `(cos, sin)` is stored per slot and **undone
     at the start of the next hop, before the phase-lock prediction** (`ch.fmPrevCos/Sin`).
     This is load-bearing: if the offset stayed in the locked state the lock would read the
     previous hop's δ as phase error (depth ≈ 1.5× at `lockW = 1`, the measured 440 Hz carrier
     fell −3.5 dB instead of the nominal −1.45 dB) and wherever `lockW = 0` — `effSpeed ≠ 1`,
     `|pitchSemis| > 0.02`, and free-running ghosts — the state would **integrate** it into a
     runaway vibrato (measured carrier collapse to −16 dB at speed 0.5, pitch +2 and a
     ghost). With the undo the rendered depth is the nominal PM depth in every lock state
     (measured carrier drop = `J0(0.8)` = −1.45 dB at speed 1, speed 0.5, pitch +2 and a
     clone). See §9 (task 04 note).
     `fmDepth == 0` skips the whole block (no `sin`, no rotation → exact no-op); `fmRate`
     and `fmHighEmp` are inert while it is 0. Deterministic by construction: `fmPhase` is a
     pure function of hop count and the rate stream (reset by `resetSynth`).
8. **Step 9, noise layer** (`updateNoise`, `Analysis.cpp`) — active only for `residual > 0`
   (engine setter, not `Params`). Per fine band (log-spaced from 40 Hz) the noise-floor shape
   is a robust percentile (25th of non-tonal long-FFT bin powers, `estimateNoiseShape`) of
   the space *between* the partials, and the per-band level is the short-time source energy
   the sines don't carry (`envPsrcN − envPsin`, the budget). A random-phase spectrum
   (amplitude = band level × `√residual`, phase from the channel's `noise.rng` xorshift) is
   inverse-FFT'd, Hann-windowed and overlap-added (4-hop frames, 75% overlap) into a ring
   buffer that `renderSample` pops one sample at a time. Turning the residual off lets queued
   frames play out before clearing.

**Non-obvious cross-step wiring:** `pkAmpRaw` is the key of the task-03 fix — the
envelope-lock energy error (step 6) must be computed from the **unshaped** amplitudes so the
lock doesn't fight the Sine Limiter / tilt; the resulting per-band gain is then applied to
the *shaped* partials in step 8. At defaults unshaped == shaped, so the default path is
unchanged. Likewise `ch.comp` (step 5) is the actual output scaling, and both steps 5–6 use
the `residual` split to avoid double-counting the noise layer's energy. (task 01) `ch.comp`'s
reference `ePart` is the post-tilt, **pre-limiter** energy, so the limiter's reduction is
exempt from the step-5 re-boost — and, since step 6 uses `pkAmpRaw × ch.comp`, that exemption
also keeps the envelope lock from fighting a deep limiter setting. (task 01b) the step-4
**makeup gain** restores the limiter's energy loss (`ePost·makeup² = ePart`) *before* this
reference is used, so the level is preserved at every limiter setting while `pkAmpRaw` (and
thus the lock) stays on the unshaped amplitude.

## 4. Controls map (the golden reference)

`Params` (in `SpectralEngine.h`) is passed to `renderSample` every sample; the three
engine-level setters are set per block by the plugin. "Pinned in" = where `run_tests.cpp`
asserts the expected behaviour.

| Control | Default (= no-op) | Implemented in | Pinned in |
|---|---|---|---|
| `speed` | 1.0 | `advancePlayhead` + analysis centre (`EngineCore.cpp`) | §1 "speed 50%", "speed −100%, refractor 30%"; §3 interpolation checks |
| `pitchSemis` | 0.0 | `updateRotors` `fEff` (step 8, `Partials.cpp`) | §1 "pitch +7 st, residual 100%" |
| `formantSemis` (±12 st, step 0.01; **amplitude-envelope warp**, *not* a frequency shift: partial frequencies (pitch) stay at their measured values and the amplitude envelope is sampled at `f/2^(formantSemis/12)`; pitch and formant are independent and do not cancel; complementary to `spectralTilt`, which is a *slope*, and to `refractor`, a per-slot random detune) | 0.0 (exact no-op: warp skipped) | `refinePeaks` envelope warp (step 4, `Shaping.cpp`); **not** in `updateRotors` `fEff`/`lockP`/`needRatio` | §5 formant block (no-op bit-identity, fundamental unchanged + bump moves an octave, pitch −12 + formant +12 does not cancel, ±12 RMS, determinism) |
| `cloneAmount` (Clone %, 0…1) | 0.0 (exact no-op: no ghost spawn) | `appendClonePeaks` step 6b (`Partials.cpp`) | §6 (no-op bit-identity, 50 %/+12 st clone level + original kept, saw originals, slot budget) |
| `cloneShift` (st, −24…24; inert while `cloneAmount == 0`) | +12.0 (octave up) | `appendClonePeaks` ghost frequency `f·2^(shift/12)` (step 6b) | §6 (880 Hz clone for a 440 Hz source; L/R; determinism) |
| `cloneSpread` (0…1; max detune `kCloneMaxDetuneSt = 0.5 st`) | 0.15 (15 %) | `updateRotors` `fEff` ghost term × `ch.cloneSign` (step 8) | §6 (Spread 15 % → L≠R, Spread 0 % → L==R; deterministic) |
| `fmDepth` (FM Depth %, 0…1) | 0.0 (exact no-op: no `sin`, no rotation; `fmRate`/`fmHighEmp` inert) | `updateRotors` coherent FM block, step 8 (`Partials.cpp`); shared `fmPhase` advanced in `renderSample` (`EngineCore.cpp`); temporary offset undone before the lock (`ch.fmPrevCos/Sin`) | §7 (no-op bit-identity, 440 Hz level within 1 dB and modulation present, mono L==R, determinism at 5 Hz/0.1 Hz, saw HE 0 %/100 %, rendered depth = `J0(0.8)` and invariant to speed 0.5 / pitch +2 / clone) |
| `fmRate` (Hz, 0.1…25; inert while `fmDepth == 0`) | 5.0 | `renderSample` accumulator advance (once per hop, `EngineCore.cpp`) | §7 (determinism at 5 Hz and 0.1 Hz) |
| `fmHighEmp` (0…1; inert while `fmDepth == 0`) | 1.0 (full rank emphasis; 0 = flat) | `updateRotors` via `fmEmphasis(j, np, fmHighEmp)` (step 8) | §7 (top partial peaks at exactly `kPhaseJitterRad`; flat = 1.0; saw HE 0 % vs 100 % measurably different) |
| `refractor` | 0.0 | `updateRotors` `fEff` (per-slot detune, step 8) | §1 "speed −100%, refractor 30%" |
| `release` | 0.0 (v4 one-hop ramp) | `updateRotors` amplitude ramp (step 8) | §3 "partial release: gated tone leaves a longer exponential tail" |
| `floorGate` dB | −120 (off; built-in ≈ −90 dBFS gate always active) | `pickPeaks` step 1 (`Partials.cpp`) | §3 floor-gate block (−30 exact, −15/−30/−45 range, both gates, +residual, energy) |
| `loudnessGate` dB | 0.0 (off; ≥ 0 = off) | `applyLoudnessGate` step 5 (`Shaping.cpp`) | §3 loudness-gate block (−20 exact, range, both gates, +residual) |
| `spectralTilt` | 0.0 (flat) | `refinePeaks` step 4 (`Shaping.cpp`) | §3 "spectral tilt −1/−2" (exact dB shift), "tilt +1 brightens" |
| `phaseDecorrelation` | 0.0 | `updateRotors` step 8 (`Partials.cpp`) | §4 (a)–(c2) determinism / L-R / energy / tone |
| `sineLimiterThreshold` (linear amp) | 1.0 (off; ≥ 1 or ≤ 0 = off) | `refinePeaks` step 4 via `softLimit` (`Shaping.cpp` / `SpectralMath.h`) + post-limit ePost makeup gain (task 01b); comp exemption in step 5 | §3 "sine limiter 0 dB … exact no-op"; "−24 dB: total RMS within 1.5 dB of no-limiter, spread narrows > 6 dB"; "−96 dB: total RMS within 1.5 dB, spectrum strongly flattened" (task 01b) |
| `interpolation` (`enum Interp`) | `cubic` (= v4 behaviour) | `loadFrameN` (`EngineCore.cpp`); also `shortBandPower` (`Analysis.cpp`) | §3 "linear… runs", "stepped runs / differs / == at 100%" |
| engine `setBankSize` | 512 (`kMaxPartials`) | `pickPeaks` step 3 + `trackPartials` slot limit | §1 "bank 32, residual 50%" |
| engine `setResidual` | 0.0 | `updateNoise` step 9 + `applyLoudnessGate` compensation | §1 "bank 32, residual 50%"; §3 "gates … with residual 50%" |
| engine `setSeed` | 42 | `detune` table (`setSeed`) + per-channel `phaseRng` (`allocate`) | §4 (a) "deterministic (same seed → bit-identical wet)" |

Plugin-level (`PluginProcessor.cpp`): `speed`/`refractor`/`residual`/`phaseDecorrelation`
are % sliders (×0.01), `sineLimiterThreshold` is a dB slider (→ linear gain), range
**−96…0 dB** (step 0.1, default 0 = off) — extended from −24…0 in task 01 and then
**capped at −96 dB in task 01b** (task 01 had gone to −128…0): deeper settings hit
`softLimit`'s inaudible 0.1×t floor, and the makeup gain keeps the total level constant, so
the limiter is a spectral distortion, not a volume drop.
**Clone (task 03):** `cloneAmount` is "Clone (%)" 0…100 step 0.1 (×0.01, default **0 = off**),
`cloneShift` is "Clone Shift (st)" −24…24 step 0.1 (default **+12**, inert while Clone is 0),
`cloneSpread` is "Clone Spread (%)" 0…100 step 1 (×0.01, default **15**); all three are
smoothed over 20 ms (`kSmoothSeconds`) exactly like `pitch`/`formant`,
**FM (task 04):** `fmDepth` is "FM Depth (%)" 0…100 step 1 (×0.01, default **0 = off**),
`fmRate` is "FM Rate (Hz)" 0.1…25 step 0.1 (default **5**, inert while Depth is 0),
`fmHighEmp` is "FM High-Emphasis (%)" 0…100 step 1 (×0.01, default **100**); all three are
smoothed over 20 ms exactly like `pitch`/`formant`,
`fftSize` choices are `1024/2048/4096/8192/Auto` (default **Auto**, index 4, so saved
states with 0–3 keep their meaning), `interpolationMode` choices are `Linear/Cubic/Off
(stepped)` (default **Cubic**, index 1, so old bool states 0.0→Linear / 1.0→Cubic survive).
All controls are smoothed over 20 ms (`kSmoothSeconds`) before reaching the engine;
`mix`/`gain`/`enabled` live only in the plugin (dry is `engine.delayedDry`, delayed by
exactly the engine latency, soft-limited at knee 0.95).

## 5. UI theme & control primitives (task 13)

The UI spec is `tasks/12-ui-overview.md` (§1 = the standing theme). The "sharp, no blobs"
rule is enforced by a **static audit, not a screenshot** (headless, spec §7):
`grep -nE "roundRect|CornerRadii|setRadius|Gradient|dropShadow|glow" Source/Ui*.cpp
Source/Ui*.h` must return **0 hits**, and the only colour literals anywhere in `Source/Ui*`
are the six token definitions in `UiTheme.cpp`.

* **`UiTheme` namespace** (`UiTheme.h/.cpp`) — the six §1.1 colour tokens (the *only*
  colours the UI may use): `bg #1B1B1E`, `panel #242428`, `line #3C3C44`, `text #E7E7EA`,
  `muted #8B8B94`, `accent #7BD34F` (defined once in `UiTheme.cpp`, declared `extern` in
  the header — a namespace-scope const without an initializer is already a definition in
  C++, so the header must not repeat the definition). §1.2 fonts: section title 13px bold
  (the closest step to the spec's 600 weight) drawn uppercase with +1px tracking
  (`drawSectionTitle`), label 11px, caption 10px, 11px monospace readout. §1.3 spacing:
  `s1..s4` = 4/8/12/16 px, `rowHeight` 32, `titleRowHeight` 20. Two shared helpers every
  widget draws through, so the radius-0/1px rule lives in one place: `drawSharpBox`
  (flat solid fill, radius 0, exactly 1px border) and `drawText`. Also, from task 19:
  `SharpLookAndFeel` (a `LookAndFeel_V4` subclass) — the §1 rule extended to the one
  LAF-drawn surface the user sees persistently, the Viewport scrollbar: a flat radius-0
  thumb in `line` at rest, `accent` when live (see the Sizing block under the editor
  skeleton).
* **The §1.4 primitives** (`UiControls.h/.cpp`) — all parameter-bound through `UiBound`
  (a `juce::Component` + `AudioProcessorValueTreeState::Listener`; `getValue` / `setValue`
  / `getDefaultValue` / `getText`; repaints on `parameterChanged`), so task 14 drops them
  into sections with one call — constructor takes `AudioProcessorValueTreeState&` +
  parameter id, no `createParameterLayout()` or saved-state involvement:
  * `UiSquareKnob` — square track (panel fill, 1px border), a square accent handle with a
    1px bg outline rotating 270° between the two bottom corner detents (135°→45°), one
    accent tick from centre to handle, optional bipolar centre notch; vertical drag,
    double-click resets to default, right-click types the value (async popup — see below);
    numeric readout: accent when non-default, muted at the default.
  * `UiMeter` — vertical bar, accent fill from the bottom to the value, 1px grid at
    25/50/75 %, value readout beside it.
  * `UiSwitch` — track accent when on / muted when off, a bg square sliding left (off) /
    right (on); click toggles.
  * `UiSegmented` — equal cells with 1px dividers; the selected cell is accent-filled
    with bg text. When a cell label doesn't fit its width, a **themed `juce::ComboBox`
    takes over** (the spec-mandated fallback; still the six tokens, radius 0).
  * `UiStepper` — `[-] [value] [+]`; ±1 step in the parameter's own units, long-press
    repeats, the value is an editable text field (Enter commits, Escape reverts).
  * `UiSectionPanel` — the unbound container: 20px title row (uppercase, +1px tracking)
    above a panel-filled body with a 1px border; `addRow`/`getRow` stack 32px rows at
    s2 gaps (rows owned by the panel via `OwnedArray<Component>`).
* **States** per §1.4: hover = accent border (fill unchanged); pressed/selected = accent
  fill with bg text. No animation, no radius, no shadow anywhere.

### Editor skeleton (task 14)

`createEditor()` now returns a custom **`SpectralStretchEditor`** (`UiEditor.h/.cpp`) —
`GenericAudioProcessorEditor` is gone. It is the spec §2 stack: **one vertical column of
eight full-width sections, top → bottom, in exactly this order** (the constructor's
`addChildComponent` chain is the conformance anchor — audit greps it):

1. **HEADER** — `UiSectionPanel` (title = the plugin name) with one 32px row
   (`UiEditor::HeaderRow`): a muted "ENABLED" caption, a **`UiSwitch` bound to `enabled`**
   (the only parameter control wired in task 14), and `UiEditor::StatusReadout`
   (right-aligned readout: `FFT N · hop H · B partials · L ms`, from the processor's new
   read-only getters, repainting on `fftSize`/`bankSize` changes).
2. **SPECTRUM** — `UiEditor::PlaceholderSlot("SPECTRUM (task 17)")`, 1px `line` border,
   `panel` fill, muted caption, **reserved min-height 120px** (layout weight 132);
   filled by the task-17 `UiSpectrum` display (`install()`).
3. **PLAYHEAD** — `UiEditor::PlaceholderSlot("PLAYHEAD (task 18)")`, same anatomy
   (min-height 120px, weight 120); filled by the task-18 `UiPlayhead` strip (`install()`).
4. **TIME & PITCH** — `UiSectionPanel` with two `UiEditor::ControlRow` rows
   (task 15, below).
5. **PARTIALS** — `UiSectionPanel` with three `UiEditor::ControlRow` rows
   (task 15, below).
6. **RESIDUAL** — `UiSectionPanel` with one `UiEditor::ControlRow` row
   (task 16: `Residual [switch] [meter]`).
7. **ENVELOPE & SHAPE** — `UiSectionPanel` with three `UiEditor::ControlRow`
   rows (task 16, below).
8. **OUTPUT** — `UiSectionPanel` with one `UiEditor::ControlRow` row
   (task 16, below).

**Sizing (R1):** preferred **560×760**, minimum **420×560** — `SpectralStretchEditor::
getPreferredBoundsSize()` / `getMinimumBoundsSize()` (static anchors, audited in code);
`setResizable(true, false)` (task 01 — host/WM resize only, no plugin-side grip; see the
"Rendering & resize (task 01)" note below) + `setResizeLimits(420, 560, 8192, 8192)`
enforce the floor (JUCE 8's `setResizeLimits` treats max == min as *fixed*, so the
maximum is given generously — see the notes below). **Layout (final, task 19):**
the stack is the content of a `juce::Viewport` — spec §2's own fit mechanism — sized by
the editor's `resized()`: the viewport fills the s4-margin-inset area, and the column
is set to `max(viewport height, 992px)` tall and to the viewport width minus the 8px
scrollbar track (reserved only while the bar is actually shown; the JUCE 8 scrollbar
auto-hides). The 992px **content minimum** is `getContentMinHeight()` = the sum of the
per-section minima (`sectionWeights`, sum 908 — task 15/16 raised them to the filled
panels' true anatomy) + the seven s3 inter-section gaps (84). `Column::resized()` then
lays the eight sections top → bottom in child order, **clamped to their `sectionWeights`
minimums** (never below), and distributes any height beyond the minimum in proportion to
the same weights. Consequences: below the 760px preferred height (728px of viewport)
the window **scrolls** — the ~264px of the RESIDUAL→OUTPUT tail sits below the fold —
and no section is ever clipped, overlapped, or below its minimum; at ≥1024px window
height the whole 992px stack is visible with no scrollbar. DPI-safe: everything is
logical px, JUCE 8 scales the component tree.

**Task 19 scrollbar chrome:** the Viewport's scrollbar is the one LAF-drawn surface the
user sees; `UiTheme::SharpLookAndFeel` (a `LookAndFeel_V4` subclass in `UiTheme.h/.cpp`)
replaces V4's 4px-rounded, off-palette grey thumb with a flat radius-0 thumb in the §1.1
palette (`line` at rest, `accent` when live — the same state logic as every other
widget). Installed per-component (`setLookAndFeel` on the editor), scoped to the editor
tree — no global `Desktop` change; everything else inherits unchanged from V4.

**Task 19 saved-state sanity:** on first paint (message thread, read-only — nothing is
set) the editor reads back all 17 frozen APVTS ids, `jassert`s that none is missing, and
logs one line (`Logger::writeToLog`). Guardrail #2's real proof is static:
`createParameterLayout()` is byte-identical to the pre-UI baseline (diff of the layout
block, `b00e4a3`..HEAD).

**Task 17/18 slot API:** `getSpectrumSlot()` / `getPlayheadSlot()` return the
`PlaceholderSlot`; its `install(Component&)` adds the display filling the slot (kept
filling on every resize by the slot's `resized()`, and JUCE repaints a component whose
bounds changed; both displays also repaint at 30 fps on their timers) and hides the
placeholder caption. The slots are already in the column, so 17/18 drop their components
in with no re-layout.

### Rendering & resize (task 01)

**Root cause A — the blank render was a paint-tree bug, not a layout/clip bug.** The
reported symptom (a live host drawing only the editor background + the bottom-right grip,
none of the eight sections) came from two compounding defects:

1. **Invisible children (this JUCE 8.0.4's default).** A fresh `Component` is *invisible*
   until explicitly made visible: `Component::Component()` leaves `componentFlags(0)`
   (juce_Component.cpp:220), `visibleFlag` is bit 0 (juce_Component.h:2659; `isVisible()`
   reads it, :131), and the child-paint loop gates every child on `child.isVisible()`
   (juce_Component.cpp:1699). The constructor used `addChildComponent(...)` for the
   viewport, the five section panels, the header switch/status, the row controls and the
   stepper field — so all of them sat in the tree but never painted. JUCE's own `Viewport`
   constructor shows the intended usage: `addAndMakeVisible(contentHolder)`
   (juce_Viewport.cpp:159).
2. **Rows never parented.** `UiSectionPanel::addRow` only did `rows.add(&row)` (layout
   tracking); the `HeaderRow` and all seven `ControlRow`s (+ knobs/switches/meters/
   steppers) were never added as child components, so they were outside the paint tree
   regardless of visibility.

**Fix A (`UiEditor.cpp`, `UiControls.cpp`):** replace `addChildComponent` with the
non-owning `addAndMakeVisible(Component&)` overload (juce_Component.h:759) at the eight
sites (PlaceholderSlot::install, the HeaderRow ctor, ControlRow::addControl, the viewport,
the five column panels, the stepper field), and have `UiSectionPanel::addRow` call
`addAndMakeVisible(&row)` *before* `rows.add(&row)` (ownership stays with the editor, as
documented). `UiSegmented`'s `fallback` child is deliberately left hidden
(`addChildComponent`, toggled visible on demand).

**Root cause B — the grip.** `setResizable(true, true)` attached a
`ResizableCornerComponent` (juce_AudioProcessorEditor.cpp:72-85) whose `mouseDrag` calls
`constrainBoundsAndResizeForComponent` on **every mouse-move**. In a hosted VST3 editor
(Bitwig external hosting = the plugin is its own process with its own X window) that is a
*synchronous VST3 window-resize IPC round-trip per pixel* — the "slow, traces the cursor"
lag — and the newly exposed X area stays black until the repaint lands a few ms later —
the artefacts. Host/WM-driven resize is batched, which is why "expanding via the window
manager works fine". **Fix B (`UiEditor.cpp`):** `setResizable(true, false)` —
`resizableByHost` stays true (the host window and the Standalone holder keep driving our
`resized()`; `StandalonePluginHolder` checks `editor->isResizable()` ==
`resizableByHost`, juce_AudioProcessorEditor.h:153) but the grip is not attached
(`resizableCorner = nullptr`), so there is no plugin-side resize path. `setResizeLimits`
is unchanged and still **last** in the constructor (task-20 ordering preserved).

**Root cause C — a latent font-shaper segfault, found once A made the UI paint.**
`UiTheme::readoutFont()` passed the literal string `"monospace"` as a face name.
`"monospace"` is a *fontconfig alias*, not an installed family (probe: `'monospace' in
families: NO`; `'DejaVu Sans Mono' in families: yes`), so it resolved to a null native
typeface; the first text shape then hit `nativeFont == nullptr` in `lowLevelShape`
(juce_SimpleShapedText.cpp:470-473, `jassertfalse; return {}` — silent in release) and
`beyondEnd` ran `--it` on the resulting empty vector (juce_SimpleShapedText.cpp:1107-1121)
→ SIGSEGV. It was latent while the UI was blank (no text was ever shaped); fixing the
visibility made it fire on the first paint. **Fix C (`UiTheme.cpp`):** a `monoFace()`
helper returning `juce::Font::getDefaultMonospacedFontName()` (the `<Monospaced>`
placeholder, mapped per-platform by `DefaultFontInfo::getRealFontName`,
juce_Fonts_linux.cpp:117-124); `readoutFont()` now builds on `monoFace()`, mirroring the
existing `sansFace()` pattern.

**Verification (ladder + gates).** `vst3smoke` phase 5 (the task-01 extension) dumps the
live tree at 420×560 / 560×760 / 900×900: all eight sections non-zero and inside the
editor, both displays installed and non-zero, the grip **ABSENT**, and at 560×760 the
HEADER + SPECTRUM + PLAYHEAD + first control section all on-screen. The ladder A/B (column
as a direct child, no Viewport, scratch branch) left the sections *still* invisible —
confirming the cause was visibility/parenting, not the Viewport. Headless
`createComponentSnapshot` renders the full UI to PNG (677 distinct colours at 560×760,
including the `accent` token); the pre-fix snapshot was a uniform `bg` fill + the 18×18
grip — i.e. the user's screenshot, reproduced. Engine battery unchanged (0 FAIL / 0
KNOWN-ISSUE); `createParameterLayout()` and all engine sources byte-identical;
sharpness/colour audits 0. The `vst3smoke` editor is also made visible
(`setVisible(true)`) to match the hosted path, where a real host installs the editor as a
visible child.

> **Note on the saved-state log line.** The first-paint sanity check logs
> `saved-state OK — 17/17 frozen parameter ids present (missing: %d)` with the argument
> `17 - missing` (UiEditor.cpp:546-548). The **logic is correct** — `missing` counts ids
> that failed `apvts.getParameter()`, and `jassert(missing == 0)` (which passes) proves all
> 17 are present. But the **message text is inverted**: it prints the *present* count
> under the "missing:" label, so a healthy run reads "(missing: 17)". Pre-existing (task
> 19), out of scope for task 01, left as-is per "no speculative fixes"; flag for a follow-up.

### Controls: TIME & PITCH + PARTIALS (task 15)

The two shells are filled with **task-13 primitives only** (`UiSquareKnob`,
`UiSegmented`, `UiMeter`, `UiSwitch`, `UiStepper`) — **no `juce::Slider` anywhere**
(R4). Rows are new `UiEditor::ControlRow` components (`UiEditor.h/.cpp`): an ordered
run of inline labels (§1.2: 11px, `text`) and bound controls, left → right, s2 gaps;
labels take their text width, controls share the rest by flex weight (each ≥ 16px),
a control may be centred at a preferred height (the 18px switch). Ownership chain:
the editor owns the rows (members), the panel only displays them, the row owns its
controls. Every control binds to its exact frozen APVTS id through `UiBound`
(get/set via the APVTS ⇒ automation + saved-state work); none sets a value at
construction, so the frozen defaults apply:

| Parameter (APVTS id) | Control (per spec §2/§5) | Notes |
|---|---|---|
| `speed` | `UiSquareKnob` | default 100% (= 1.0×); the knob's muted default readout carries the 1.0× marker, double-click resets (the frozen knob detents sit at its corners/centre only) |
| `pitch` | `UiSquareKnob` | bipolar, centre notch = the 0 detent (`setBipolar(true)`) |
| `interpolationMode` | `UiSegmented` | labels from the APVTS choices (Linear/Cubic/Off (stepped)), default Cubic |
| `fftSize` | `UiSegmented` | 1024/2048/4096/8192/Auto, default Auto; flex 3:2 vs interpolation keeps both cell rows fitting at 560px |
| `bankSize` | `UiSegmented` | 9 cells 2…512, default 512; themed-`ComboBox` fallback below ~420px window width (spec §1.4 allowance) |
| `refractor` | `UiSquareKnob` | 0 = off |
| `phaseDecorrelation` | `UiMeter` + `UiSwitch` pair | on/off + level: switch on = value > 0, meter = level (drag); both bound to the same id |
| `seed` | `UiStepper` | 0…999999, default 42, step 1 |

`createParameterLayout()` is **byte-unchanged** (saved-state guardrail); zero engine
edits. `sectionWeights[3]/[4]` were raised to the filled sections' true minima
(2 rows → 116, 3 rows → 156); the running sum is 756 at this point (task 16 brings it
to the final 908). Task 19's fit pass resolved the deferred total-height-vs-content
reconciliation: the weights are the hard per-section floor, and the Viewport (content
minimum 992px) scrolls instead of compressing when the window is shorter.

**Task-13 widget tweaks (allowed by the brief; noted here):**
* `UiMeter` gained the level half of the on/off+level pair: vertical drag
  (200px = full range, up = increase; same feel as the knob) + double-click reset —
  previously display-only, which would have made `phaseDecorrelation` (and, in task
  16, `residual`/`release`) settable to 0/100 only.
* `UiSwitch` "on" is now `value > 0` (was `>= 0.5`) — the spec-15 on/off+level
  semantic; identical behaviour for the 0/1 `enabled` bool.
* `UiStepper` shows the parameter's current value (its default) on first paint —
  the text field was empty until the first change event.
* `UiSectionPanel::addRow` is **non-owning** (rows tracked in a plain
  `Array<Component*>`): this JUCE 8.0.4 checkout's `OwnedArray::add (T*)` has **no
  `takeOwnership` option** (always owns), and task 14's `headerRow` — an editor
  member added to the panel's owning array — was a latent double-free on shutdown
  (unreachable in headless tests, which never instantiate the editor). Fixed here,
  before multiplying the pattern.
* `ControlRow` declares `ControlRow() = default;` explicitly — a user-declared
  (deleted) copy ctor suppresses the implicit default ctor, so the
  `JUCE_DECLARE_NON_COPYABLE*` macro set requires one.

### Controls: RESIDUAL + ENVELOPE & SHAPE + OUTPUT (task 16)

The remaining three shells are filled with **task-13 primitives only**
(`UiSquareKnob`, `UiMeter`, `UiSwitch`) — still **no `juce::Slider` anywhere**
(R4). Same row/ownership model as task 15: editor-owned `UiEditor::ControlRow`
members, `UiSectionPanel::addRow` non-owning, each row owning its bound
controls. Every control binds its exact frozen APVTS id through `UiBound`
(get/set via the APVTS ⇒ automation + saved-state work); none sets a value at
construction, so the frozen defaults (0 / 0 / −120 / 0 / 0 / 0 / 100 / 0) are
what the readouts initially report:

| Parameter (APVTS id) | Control (per spec §2/§5) | Notes |
|---|---|---|
| `residual` | `UiSwitch` + `UiMeter` pair | on/off + level: switch on = value > 0 (toggling off sets 0), meter = 0…100 % level (vertical drag); both bound to the same id, so either drives the other |
| `release` | `UiSwitch` + `UiMeter` pair | on/off + level, same semantics; level 0…1 (0 = off) |
| `floorGate` | `UiSquareKnob` | −120…0 dB; the far-end **corner detent at −120 is the "off" state** (the default) — corner notch + muted default readout mark it, double-click returns to it |
| `loudnessGate` | `UiSquareKnob` | −120…0 dB; far-end corner detent at 0 = off (default), same marking |
| `spectralTilt` | `UiSquareKnob` | bipolar −2…+2; `setBipolar (true)` → the 0-flat **centre detent** (centre notch) |
| `sineLimiterThreshold` | `UiSquareKnob` | −24…0 dB; far-end corner detent at 0 = off (default), same marking. **Note (task 01b):** the *frozen* prototype knob shows −24…0, but the fork's parameter range is now **−96…0 dB** — the knob range must be extended at the UI merge |
| `mix` | `UiSquareKnob` | 0…100 %, default 100 %; the muted default readout carries the 100 % marker, double-click returns (same resolution task 15 used for `speed`) |
| `gain` | `UiSquareKnob` | bipolar −24…+24 dB; `setBipolar (true)` → the 0-dB **centre detent** |

The far-end "off" detents are **expressible with the frozen task-13 knob as
built** (its two corner notches + muted-at-default readout already mark the
off state), so `UiControls` needed no changes — the brief's
"add to `UiControls` if not expressible" escape hatch was not needed.
`createParameterLayout()` is **byte-unchanged** (saved-state guardrail); zero
engine edits; no new files. `sectionWeights[5]/[6]/[7]` were raised to the
filled sections' true minima (1 row → 76, 3 rows → 156); sum is now 908.
Task 19 resolved the total-height-vs-content reconciliation it deferred:
the weights are now the hard per-section floor + proportional weights, and
the Viewport (content minimum 908 + 7·s3 = 992px) scrolls instead of
compressing when the window is shorter — see the Sizing block above.

Row layout per spec §2 (the honesty-clause rule: the brief wins control
choice, §2 placement): RESIDUAL = 1 row (`Residual [switch] [meter]`);
ENVELOPE & SHAPE = 3 rows (`Release [meter+switch]  Floor Gate [knob]` /
`Loudness Gate [knob]  Tilt [knob]` / `Sine Limiter [knob]`); OUTPUT = 1 row
(`Mix [knob]  Gain [knob]`). Note the literal §2 orderings differ between the
two on/off+level pairs: residual's switch precedes its meter, release's meter
precedes its switch — both follow §2 as written.

**No new JUCE 8.0.4 quirks** were hit in task 16 (no new APIs used — all
widgets and row plumbing were in place from tasks 13–15).

**Processor surface (read-only, guardrail-clean):** `SpectralStretchAudioProcessor` gained
four `const` status getters — `getAppliedFFTSize()` / `getEngineHop()` /
`getEngineLatencySamples()` (each takes `engineLock` and forwards to the engine's existing
`getFFTSize()` / `getHopSize()` / `getLatencySamples()`) and `getBankSize()` (the
`bankSize` choice → 2…512, same mapping as `processBlock`). Message-thread only, no audio
path, and `createParameterLayout()` is **byte-unchanged** (saved-state guardrail).

**JUCE 8.0.4 checkout notes (task 14 additions; these APIs differ from stock — verify
before use):** `AudioProcessorValueTreeState` has **per-ID parameter listeners only**
(`addParameterListener (StringRef, Listener*)`; there is no whole-state `addParameterListener
(Listener*)` overload) — register per parameter id. `Rectangle::withTrimmed (x, y)` does
not exist — use `withTrimmedTop` / `withTrimmedLeft`. `Component` exposes **no
preferred-size virtuals** in this build — the editor reports its sizes through the static
`getPreferredBoundsSize()` / `getMinimumBoundsSize()` accessors instead.
`AudioProcessorEditor::setResizable (bool, bool)` and `setResizeLimits (minW, minH, maxW,
maxH)` do exist (the editor class lives in `juce_audio_processors` in JUCE 8), but
`setResizeLimits` clamps `max = max(min, max)`, so passing 0 as "no maximum" makes the
window a *fixed* 420×560 — pass an explicit generous maximum. `CriticalSection::enter()`
is `const`, so a `ScopedLock` works from a `const` getter on a non-mutable lock.

**JUCE 8.0.4 checkout notes (task 15 addition):** `OwnedArray::add (T*)` **always takes
ownership** — there is no `takeOwnership` parameter (checked in this checkout's
`juce_ownership`/`juce_OwnedArray.h`) — so non-owning tracking needs a plain
`Array<T*>`; see the task-15 `UiSectionPanel::addRow` fix above.

**JUCE 8.0.4 checkout notes** (these APIs differ from stock — verify before use):
`PopupMenu::showMenu` is compiled out (modal loops not permitted in plugin builds) —
`showMenuAsync` is the only entry, and its `std::function` callback must be
copy-constructible (hence `shared_ptr`, not `unique_ptr`, captures); `TextEditor` /
`ComboBox` colour IDs carry an `Id` suffix (`backgroundColourId`, …); `ComponentArray`
does not exist — use `OwnedArray<Component>`; `jround` is absent — use `std::round`;
`Graphics::fillRect` has no `(rect, colour)` overload — `setColour` then `fillRect`;
`Font(String, float, int)` and `Font::getStringWidth` are deprecated — use `FontOptions`
(+ `.boldened()`) and `GlyphArrangement::getStringWidthInt`.

### Spectrograph (task 17)

The SPECTRUM slot is now the **live analysis display** — a real-time view of the
spectrum: the peak partials (the sine bank being synthesized) plus the residual/noise
band. New file `UiSpectrum.h/.cpp`; installed by the editor via the task-14 slot API
(`spectrumSlot.install (*new UiSpectrum (p))`, so the slot/editor owns it and it keeps
filling the slot on every resize).

**Engine side — one additive `const` accessor (guardrail §8).**
`SpectralEngine` gained a read-only snapshot type and getter — **the only engine diff
in the task** (verified: `git diff` on the engine/processor files is insertions-only,
`processBlock` and the per-hop path are untouched, ctest green):

* `SpectralEngine.h`: `struct PartialInfo { freq, amp }`, `struct ChannelView
  { partials, noiseBandHz, noiseBandRms, residual }`, `struct SpectrumView
  { sampleRate, fftSize, hop, latency, numChannels, channels }` — plain values,
  declared above `Params`; and `SpectrumView takeSpectrumView() const noexcept;`.
* `EngineCore.cpp`: the `takeSpectrumView()` body — a pure read per channel: the live
  sine-bank slots (`s ∈ [0, loopCount)` with `alive[s] != 0`; `trkFreq[s]` / `bank.amp[s]`
  — the same state `renderSample` renders), plus the smoothed noise-floor shape
  (`bandRms` per fine band, band-centre Hz = `sqrt(bandLoHz·bandHiHz)`, the engine's
  own `prepareNoise` geometric-mean convention) and the engine `residual`. No state
  writes, no non-const calls, no engine-state allocation (only the returned copy
  allocates). Unprepared channels (null) yield an empty view.
* `PluginProcessor.h/.cpp`: `ss::SpectrumView getEngineSpectrumView() const` — the
  task-14 getter pattern (takes `engineLock`, forwards to the const engine getter);
  the single lock-serialised UI read. `createParameterLayout()` byte-unchanged.

**Threading (spec §3 refresh):** `UiSpectrum` is a `juce::Timer` at **30 fps** on the
message thread: `timerCallback()` → `view = proc.getEngineSpectrumView(); repaint();`.
`paint()` reads **only the stored `view`** — lock-free, never touches the engine or the
APVTS. The audio thread is not touched by anything in the file.

**Drawing (all UiTheme tokens, radius 0, 1px lines):**
* `bg` background, 1px `line` border.
* **Axis tab (top-left):** LOG (the required default) / HZ bonus toggle (spec §3 bonus;
  the Harmor "Oct / Hz" switch, §6) — click to switch, active mode in `accent`.
* **Grid:** vertical 1px `line` ticks, 20 Hz → Nyquist; octaves full-height + labels
  (muted, 10px, collision-skipped); 1 kHz minor ticks; 1px baseline. Linear bonus axis:
  adaptive 1k/2k/4k…-multiple ticks.
* **Residual band:** flat fill per fine band, height ∝ `bandRms × residual` on the
  0…−60 dB scale; colour = `accent` at low alpha (0.25) **only when `residual > 0`**,
  else `panel` (the §3 conditional). No gradient.
* **Partial bars:** one 2px `accent` vertical bar per live partial at x = axis(f)
  (log-Hz default), height ∝ `20·log10(amp)` clamped to 0…−60 dB, 1px `accent` cap.
  No area fill between partials, no smoothing.
* **Readout (top-right):** `N part · R% · FFT nnnn` in `readoutFont()` (the 11px
  monospace tabular font), `text` colour.
* Standby (engine unprepared): muted "standby" caption in the plot area.

**§3 conformance (line by line):** data source ✓ (live partials + residual band, the
Harmor visual-feedback borrow); axis ✓ (20 Hz→Nyquist, log-Hz default + linear bonus);
grid ✓ (octave + 1 kHz minor, 1px lines); partials ✓ (one bar per live partial,
x = log f, height ∝ 20·log10 amp, accent + 1px cap, no area/smoothing); residual ✓
(flat translucent fill, `bandRms × residual`, accent low-alpha iff residual > 0 else
panel); refresh ✓ (30 fps message-thread snapshot, paint lock-free); readout ✓ (partial
count, residual %, applied FFT, tabular); style ✓ (tokens only, radius 0, 1px borders —
the sharpness audit greps find nothing in `Source/Ui*.*`). Honesty clause: headless —
verified by the audits + this table, not by sight.

**JUCE 8.0.4 quirks hit (task 17):** `juce::String` in this checkout has **no
`removeSuffix` and no `dropLast`** — substring/`endsWith` it; `std::vector` members
obviously want `empty()`, not `isEmpty()`. (Both stock-JUCE habits, absent here.)

**Audit results:** sharpness grep (`roundRect|CornerRadii|setRadius|Gradient|dropShadow|
glow` on `Source/Ui*.*`) → 0 hits; colour-literal grep (`0x…`) → only `UiTheme.cpp`;
engine/processor `git diff` → insertions only (the 1 deletion is the
`target_sources` closing line in `CMakeLists.txt`). ctest **0 FAIL / 0 KNOWN-ISSUE**;
plugin (VST3 + Standalone) builds clean.

### Playhead / buffer strip (task 18)

The PLAYHEAD slot is now the **buffer visual** (spec §4, requirement R7): where the
analysis playhead sits relative to the incoming audio, and what the audio buffer
contains — the raw input history the engine is re-synthesizing. New file
`UiPlayhead.h/.cpp`; installed by the editor via the same task-14 slot API
(`playheadSlot.install (*new UiPlayhead (p))`), so the slot/editor owns it and it keeps
filling the slot on every resize; the placeholder caption disappears. The slot's layout
share keeps it ≥64 px tall at the preferred size (reserved min 120 px, weight 120).

**Engine side — one additive `const` accessor (guardrail §8, same exception as 17).**
`SpectralEngine` gained the playhead/buffer fields on the existing task-17 snapshot and
a second pure-read getter — **the only engine diff in the task**:

* `SpectralEngine.h`: `SpectrumView` extended (task-18 block, zero/empty by default):
  `int64_t writeCount`, `double readPos`, `double effSpeed`, `double lagMax`,
  `std::vector<float> historyL`, `std::vector<float> historyR` (empty if mono),
  `int historyLength`; and `void extendWithPlayhead (SpectrumView& v, int historyLength)
  const noexcept;`.
* `EngineCore.cpp`: the `extendWithPlayhead()` body — reads `writeCount`, `readPos`,
  `effSpeed`, `lagMax` (the same members `advancePlayhead` / `prepare` write), then copies
  the last `historyLength` samples of `chan[0].buf` / `chan[1].buf` via the **existing
  const `copyRange`** (wrap-around + zero-fill already handled — no new ring-buffer code).
  No state writes, no non-const calls, no new engine state (only `v.historyL` /
  `v.historyR` allocate); unprepared channels yield empty history. `processBlock` and the
  per-hop path are untouched.
* `PluginProcessor.h/.cpp`: `getEngineSpectrumView()` (task 17) now calls the extension
  with a fixed `historyLength = 2.0 s · sampleRate` (the §4 default display window) —
  still **one** lock-serialised read on the message thread; the `.h` doc comment is
  reworded accordingly. `createParameterLayout()` byte-unchanged.

**Threading (spec §4 refresh):** `UiPlayhead` is a `juce::Timer` at **30 fps** on the
message thread (the task-17 pattern — **each display runs its own timer**, so there are
two 30 fps snapshot calls, one per display; both are trivial locked copies on the message
thread). `timerCallback()` → `view = proc.getEngineSpectrumView(); repaint();`.
`paint()` reads **only the stored `view`** — lock-free, never touches the engine or the
APVTS. The audio thread is not touched by anything in the file.

**Drawing (all UiTheme tokens, radius 0, 1px lines) — one shared x-mapping for every
marker:** `x = right − (writeCount − i) / (W·fs) · width`, clamped to the window (§4).
Displayed window `W` = **2.0 s default**, top-left tab cycles 0.5 / 1 / 2 / 4 / 8 s
(§4 "allow 0.5–8 s"):

* `bg` background, 1px `line` border, muted "standby" caption when the engine is
  unprepared.
* **Lookback gap (R7a):** the region between the playhead and the write head — the
  delay/buffer at non-1.0 speeds — shaded flat `panel` (drawn first, as the highlight
  under the waveform).
* **Buffer contents (R7b):** waveform of the last H samples of `chan[0].buf` (L) — a
  1px `text` polyline (per-pixel min/max over the mapped sample range), on `bg`.
* **Analysis window:** a 1px `line` bracket (bar + two end ticks) spanning `M = N/2`
  samples centred on `readPos + (hop−1)·effSpeed` — the same centre `renderSample` uses
  (EngineCore.cpp) — the frame the engine actually FFTs this hop.
* **Latency marker:** a 1px `muted` 8px tick at `writeCount − latency` (where the dry
  is aligned — the engine's own `delayedDry` anchor).
* **Write head (R7a):** a 1px `accent` vertical line at the right edge = `writeCount`.
* **Playhead (R7a):** a 1px `accent` vertical line + a 2px `accent` cap at `readPos`.
* **Readout (right, tabular, `muted` labels / `accent` values):** `speed = effSpeed×`,
  `playhead = writeCount − readPos` samples (and ms), `window = M` samples,
  `latency = X ms`, `buffer = lagMax` samples; separated by a 1px `line` divider.

**§4 conformance (line by line):** data source ✓ (true `writeCount` / `readPos` /
`effSpeed` / `lagMax` + the real input history via `copyRange`); buffer waveform ✓
(last H samples of `chan[0].buf`, 1px `text` polyline); write head ✓ (1px `accent` at
the right edge = `writeCount`); playhead ✓ (1px `accent` line + 2px cap at `readPos`);
analysis window ✓ (1px `line` bracket, M samples centred on
`readPos + (hop−1)·effSpeed`); latency marker ✓ (1px `muted` tick at
`writeCount − latency`); lookback gap ✓ (shaded `panel` between playhead and write
head); readout ✓ (all five §4 fields, tabular `muted`/`accent`); one x-mapping ✓ (the
`sampleToX` helper is the only mapping, shared by waveform + all markers); W ✓ (2.0 s
default, 0.5–8 s allowed, tab-cycled); refresh ✓ (30 fps message-thread snapshot,
`paint` reads only the stored copy); colours ✓ (tokens only, radius 0, 1px borders —
the sharpness audit greps find nothing in `Source/Ui*.*`). Honesty clause: headless —
verified by the audits + this table, not by sight.

**Non-1.0-speed behaviour (snapshot scenario, honesty-clause bonus):** a unit-style
drive at 48 kHz (1 s fed) through the exact processor snapshot path (`takeSpectrumView`
+ `extendWithPlayhead`) — **0.5×:** `effSpeed = 0.5`, playhead lag
`writeCount − readPos = 24544` samples (≈ 511 ms, the visible lookback gap, under the
`lagMax = 1 440 000` far clamp), history L/R bit-equal to the input, second snapshot
identical (pure read). **2.0×:** the playhead cannot lead the write head — the engine
clamps it at the near limit (`lag = latency = 1088`, `effSpeed` reports 1.0). Both
regimes are reported faithfully by the accessor; the visual is most interesting at
speed < 1.0, where the gap grows.

**JUCE 8.0.4 quirks hit (task 18):** `Graphics::fillRect` has **no `(rect, colour)`
overload** — `setColour` then `fillRect` (same as task 14); the plugin target's
`-Wsign-conversion` flags `std::vector<float>` indexing with an `int` — index through
`static_cast<size_t>`; `juce::String` has no `removeSuffix`/`dropLast` (task 17,
re-verified).

**Audit results:** sharpness grep (`roundRect|CornerRadii|setRadius|Gradient|dropShadow|
glow` on `Source/Ui*.*`) → 0 hits; colour-literal grep (`0x…`) → only `UiTheme.cpp`;
`paint()` touches no `engine`/`apvts`/lock (the only `proc.` call in `UiPlayhead.cpp`
is in `timerCallback`); engine `git diff` insertions-only — `SpectralEngine.h` +19/−0,
`EngineCore.cpp` +36/−0 — the processor diff is the brief-mandated
`getEngineSpectrumView()` extension (+10/−4) and doc-comment rewording (+9/−7),
`processBlock` byte-unchanged, no new `Params` field. ctest **0 FAIL** (17.40 s);
plugin (VST3 + Standalone) builds clean.

## 6. Determinism & threading

* All engine state lives inside the `SpectralEngine` instance — per-channel `Channel`
  structs, shared scratch, detune table. **No mutable global state, no time/random seeding.**
* The only randomness is seeded:
  * `detune[]` — `std::mt19937(seed)` uniform [−1, 1], per slot (engine-wide);
  * `Channel::phaseRng` — 32-bit xorshift, seeded in `allocate` as `seed·2654435761u + 0x9E3779B9u·(c+1) + 1u`: deterministic per seed, **independent per channel** (so L ≠ R);
  * `Channel::noise.rng` — 32-bit xorshift, `0x9E3779B9u·(c+1) + 12345u` (fixed per channel, independent of the engine seed).
* (task 04) The FM phase accumulator `fmPhase` is **not random**: it is advanced once per
  hop from `fmRate` (before the channel loop, so L/R share it) and zeroed by `resetSynth`,
  so it too is a pure function of hop count + the parameter stream. The temporary per-hop
  offset `(ch.fmPrevCos/Sin, ch.fmPrevActive)` is also cleared by `resetSynth`.
* Consequence: a render is a pure function of (input, settings, seed, sample rate, FFT
  size). Two renders of the same setup are **bit-identical** (asserted in section 4(a) with
  two forced, cache-bypassing renders), and independent renders are thread-safe — this is
  exactly what task 06's render pool (`runJobs`) relies on to fan work over
  `min(hardware_concurrency, 16)` workers.
* The **v5-vs-v5** bit-identity of the default path (same seed → same wet; off/linear/cubic
  identical at 100% speed / 0 st) is load-bearing and still asserted (§3/§4). The *v5-vs-v4*
  bit-identity is information only and is **no longer true** — task 07 made v5's sub-bin
  estimate unbiased, so v5 now differs from the biased v4. That is the intended "better is
  allowed" improvement, not a regression (the never-worse gate still reads ≤ 0.03 dB).
* In the plugin the engine is shared with the message thread (mid-playback FFT-size swap),
  so `processBlock` and `timerCallback` both take `engineLock`.

## 7. Multi-rate & mid-playback changes

* **`autoFFTSize`** (`EngineCore.cpp`) keeps the long analysis window
  (~`kWindowSeconds` = 0.0426 s) constant in time, so N scales with the rate (order 8–13,
  i.e. 256–8192): **44.1/48 kHz → 2048, 88.2/96 kHz → 4096, 176.4/192 kHz → 8192**.
  `prepare(..., fftSize)` with `fftSize ≤ 0` means "Auto"; the plugin's default choice is
  Auto. `hop = max(16, N/32)`, `latency = M + hop`.
* **Mid-playback FFT change** goes through `reprepare(int fftSize)` (`EngineCore.cpp`), not
  `prepare`: it saves the input history (the most recent `writeCount` samples, at their
  *absolute* positions), re-runs `allocate` (fresh N-dependent state, zeroed channel
  buffers), migrates the history into the new ring, and `resetSynth()`s — which clears the
  now-stale synthesis state and re-syncs the playhead (`readPos = writeCount − 1 −
  latency`, "analyse immediately"). A plain `prepare()` would zero the write count and go
  silent (the Phase-4 trap the reprepare test guards against).
* In the plugin this is **deferred to the message thread**: `processBlock` never re-prepares;
  a 50 ms timer (`timerCallback`) polls the `fftSize` parameter and, when the index changed,
  calls `reprepare` under `engineLock` and updates the reported latency.
* **`loadFrameN`** (also the frame loader for the short window and every window size) reads
  n samples centred on a possibly fractional position from the circular history via
  `copyRange` (handles wrap-around and zero-fills out-of-range), then resolves the fractional
  position per `Interp`: **off** = whole integer samples anchored at `floor(center)` (the
  stepped/granular sound), **linear** = 2-tap blend, **cubic** = 4-tap. Note `frac < 1e-6`
  takes the fast path for *all* modes, which is why off/linear/cubic are bit-identical at
  exactly 100% speed / 0 st. When N changes, the same loader simply reads the migrated
  history at the new window length — no special migration code in the frame path.

## 8. Test harness reference (`run_tests.cpp`)

Two modes: the synthetic suite (no args) and a CLI WAV renderer.

**Sections** (suite mode):
* **1. RECONSTRUCTION, never-worse** — 5 configurations (`defaults (bank 512)`,
  `bank 32, residual 50%`, `speed 50%`, `speed −100%, refractor 30%`, `pitch +7 st,
  residual 100%`) × 7 signals (440 Hz sine, 220 Hz band-limited square, 110 Hz naive
  square, 110 Hz 40-harmonic saw, 60 Hz bass sine, 4 Hz clicks, white noise; 4 s @ 48 kHz),
  v5 vs v4 both measured against the dry input. Pass = v5's SNR drop and |level| growth over
  v4 ≤ **0.25 dB**; v5-vs-v4 output diff printed for information only.
* **1b. RECONSTRUCTION, multi-rate** — the same 7 signals regenerated at 44.1/48/88.2/96/192
  kHz (2 s), v5 with `fftSize = 0` (Auto) vs v4 auto; same never-worse gate.
* **2. quality table** — SNR / level / CPU at defaults; these renders are served from the
  pool cache (they were rendered in section 1).
* **3. artistic controls** — FFT-size stability (1024/4096/8192), Auto-size mapping
  (2048/4096/8192), `prepare(0)` resolution, mid-playback `reprepare()` (history survives,
  not silent, SNR > 15 dB after the change), interpolation (linear runs; stepped is no
  worse than its cubic reference at 50% speed; stepped ≠ linear at 50%; all three identical
  at 100%), floor gate (exact −30 dB behaviour + range), loudness gate (exact −20 dB +
  range), both gates, gates with residual 50%, sine limiter (0 dB is an exact no-op —
   bit-identical render; **−24 dB: total RMS within 1.5 dB of the no-limiter RMS and the
   440-vs-3 kHz spread narrows > 6 dB; −96 dB: total RMS within 1.5 dB and the spectrum is
   strongly flattened** — task 01b's make-up gain), tilt (exact −1 and −2 shifts, +1
   brightens), partial release (gated 440 Hz tail: release 0 gone, release 0.5 clearly
   audible), energy preservation (gates never add energy; floor gate keeps level within 1 dB),
   all controls extreme at once (finite, **including the −96 dB limiter, cloning and FM**).
* **3b. fractional-speed stationary tone** (task 07) — a stationary 220 Hz tone stretched to
  0.5×, measured phase-invariantly (`toneDb` energy at 220/110 Hz, `tonePhase` offset vs dry
  in 50 ms windows): asserts the wet is the correct pitch (220 Hz) within 1 dB of the dry,
  with no energy ≥ 30 dB down at 110 Hz, and **drift-free** (phase sweep < 5° over 4 s) with
  no per-granule wander (jitter < 5°) — the "no sub-bin bias" gate. Raw sample-aligned SNR is
  reported for information only: a correct 0.5× stretch carries a constant deterministic
  phase offset, so raw SNR is a metric artifact, not a defect.
* **4. phase decorrelation** — (a) determinism (two forced renders, max|diff| == 0),
  (b) mono L==R at depth 0, L≠R at 0.7, (c) energy within 1 dB of defaults on every
  signal, (c2) steady 440 Hz stays well above the noise floor.
* **5. formant shift (task 02b — amplitude-envelope warp)** — on a 220 Hz / 10-harmonic
  source with a +6 dB bump at harmonic 3 (660 Hz): (1) formant 0 → wet bit-identical to the
  default-settings render (exact no-op); (2) formant +12 keeps the fundamental at 220 Hz
  (within 1 dB) while the 1320−660 contrast gains > 6 dB (the bump moves up an octave);
  (3) pitch −12 + formant +12 keeps a 110 Hz fundamental (within 2 dB of pitch −12 alone)
  and gains > 3 dB of 660-vs-330 balance over pitch −12, and is not pitch 0 (110 Hz is
  ~100 dB above the pitch-0 render there) — the user's cancellation test; (4) formant ±12 →
  finite, total wet RMS within 2 dB of formant 0, 220 Hz dominant (a ±0.5 st neighbour reads
  > 10 dB down) for both signs; (5) two forced +12 renders → max|diff| == 0.
* **6. harmonic cloning (task 03)** — (2) Clone 0 % → wet bit-identical to the
  default-settings render, and shift/spread are inert (forced renders, max|diff| == 0);
  (3) 440 Hz, Clone 50 %, Shift +12 st, Spread 0 → clone at 880 Hz at 50 % of the source
  (within 3 dB) and the source within 1 dB of no-clone; (5) mono input: Spread 15 % →
  L≠R, Spread 0 % → L==R (< 1e−6); (6) two forced Clone 50 %/Spread 100 % renders →
  max|diff| == 0; (4) 40-harmonic saw, Clone 50 % → originals 110/550/990/**330** Hz within
  2 dB of the no-clone render and present (330 Hz is the odd harmonic next to the 220 Hz
  original + 110 Hz clone; it was −8.2 dB before the duplicate-frequency matcher fix and is
  now a real regression gate); **slot budget** — bank 6 with 4 partials → only the two
  loudest sources get ghosts (880/2000 Hz), the quietest ghosts (6 k/10 k) are −97 dB down,
  and 440/3 k/5 k originals are unchanged; (7) level ceiling — Clone/Spread 100 % on the
  two-tone and the saw → wet ≤ no-clone wet + 6 dB (documented: a coherent equal-amplitude
  copy adds at most 6.02 dB).
* **7. partial FM / spectral vibrato (task 04)** — (2) FM Depth 0 → wet bit-identical to the
  default-settings render, and Rate/High-Emphasis are inert (forced renders, max|diff| == 0);
  the pin — `fmEmphasis` gives the highest partial exactly 1.0 (peak deviation exactly
  `kPhaseJitterRad` = 0.8 rad at Depth 100 %) and flat 1.0 at High-Emphasis 0 %;
  (3) 440 Hz at Depth 100 %/Rate 5 Hz → finite, level within 1 dB of no-FM (measured
  −0.00 dB), output measurably different (max|diff| 0.71; the 440 Hz carrier reads −6.0 →
  −9.5 dB while the total energy is unchanged — the sidebands carry the difference);
  (4) mono input → L == R exactly (shared accumulator / coherent vibrato); (5) two
  consecutive forced renders at Rate 5 Hz and at Rate 0.1 Hz → max|diff| == 0;
  (6) 40-harmonic saw at Depth 100 %, High-Emphasis 0 % and 100 % → both finite, both
  within 1 dB of the no-FM level (measured +0.00 / −0.15 dB), and measurably different
  (max|diff| 1.14). The **measured** rank effect is on the low partials: at HE 100 % the
  110 Hz carrier stays at −10.5 dB (unchanged) because its emphasis is 1/np, while flat
  HE 0 % applies the full depth and drops it to −14.0 dB; the top partial is ≈ 1.0 in
  both cases by construction (reported for information).

**`compare()` semantics — precisely.** `compare(dry, wet, &snr, &level, skip)` accumulates
over sample indices `i ∈ [skip, end)` where `end = dry.length − 4096` (the last 4096 dry
samples are dropped — "the signal just stops there, which is not what playback sounds
like"), or `dry.length` if `dry.length ≤ skip + 8192`. At each index it compares **`wet[i]`
vs `dry[i]`** — same sample index, both channels; the wet buffer was padded to the dry
length by the renderer. SNR = 10·log10(E_dry/E_err), level = 10·log10(E_wet/E_dry).
**Why it matters for fractional speed:** at 0.5× the wet covers only the first half of the
dry's content (stretched to fill the same buffer length), so for a stationary tone both
sides are still the same frequency but with an uncorrelated phase offset — and
equal-amplitude same-frequency sines with a random phase offset average to exactly
20·log10(√0.5) ≈ **−3.01 dB** SNR. That is the number behind task 07: with sample-aligned
SNR you cannot distinguish "phase artifact" from "octave bug" — measure phase-invariantly
(`toneDb` / FFT) first. `skip` (0.3 s in the suite, 0.4 s in some checks) excludes engine
settling.

**`check` vs `checkKnown`.** Both print `[PASS]`/`[FAIL]` or `[PASS]`/`[KNOWN-ISSUE]` plus a
detail string. `check` failure increments `g_fail` → non-zero exit → ctest FAIL. `checkKnown`
increments `g_known` only → always green. Ownership model: a KNOWN-ISSUE line belongs to the
brief that must fix it (that brief promotes it to a real `check` and makes it pass). Task 07
added one `checkKnown` (the fractional-speed 0.5× finding) and, once the sub-bin bias was
fixed in `refinePeaks`/`buildCalibration`, **promoted it to a real `check`** (the
phase-invariant + drift-free gate in section 3b above). The suite again contains **zero**
`checkKnown` calls → 0 FAIL, 0 KNOWN-ISSUE.

**CLI WAV mode.** `run_tests <in.wav> [bank] [residual%] [speed%] [pitch_st] [refractor%]`
renders the file through v5, writes `<in>_resynth.wav` (same basename + `_resynth.wav`,
time-aligned: the dry is delayed by the engine latency), also renders the frozen v4 for
comparison, and prints SNR/level (skip = 0.3 s), CPU % of one core, and max|diff| (and dB
re v4). Handy for A/B-ing real audio.

**Render pool.** `runJobs` renders each unique (signal, engine, Settings) once, caches it
suite-wide (sections 2/3/4 reuse section 1's renders), dedupes jobs *within* a batch too,
and executes the fresh renders on a work-stealing pool of `min(hw, 16)` threads — legal
because of §6. Section 4(a)'s determinism renders are `force`d (cache-bypassing) so they
are two genuine executions. The run ends with a `render pool: N requested, M executed,
K reused` counter (currently 275 / 220 / 55) — don't assume, read it.

**Cost of adding a check.** Only its *own fresh* renders cost time (deduped + parallelized):
a check reusing existing renders is ~free; a new (signal, settings) pair costs one render of
that size (~0.2–0.5 s @ 48 kHz for a 2–4 s signal), not ~20 s.

## 9. Known issues & parked work

* **Fork task 01 + 01b (FIXED) — Sine Limiter too weak / inaudible when deep (BUG retired).**
  User report (task 01): the limiter "isn't powerful enough on the default bank size to do
  anything" (bank 2 "audible but faint"). **Root cause (measured):** two compounding limits —
  (1) the range ceiling was −24 dB (t = 0.063) and (2) `softLimit` was a soft knee
  *asymptoting at 2×t* (never reached), capping the max reduction ~6 dB short of any deep
  target; (3) the step-5 `ch.comp` re-boost (up to 8×/+18 dB) against the *post-limit*
  `ePart` cancelled most of the visible reduction on sparse tonal material (this is why it
  was "faint", and why bank 2 — fewer rotors/noise — sounded more affected: with bank 512 the
  lock/comp interact with a wider rotor + noise spread).
  **Task 01 fix (2026-11-28):** (a) range **−128…0 dB** (`PluginProcessor.cpp`); (b)
  `softLimit` (`SpectralMath.h`) now a **hard knee with a floor at 0.1×t** (bounded, so at
  t = 10^(−128/20) the output was capped at ≤ 10^(−148/20) = −148 dBFS); (c) stage order
  **tilt → limiter** and the step-5 comp exemption — `ePart` is the **post-tilt, pre-limiter**
  energy, so the re-boost no longer cancels the limiter's cut while the tilt's normalisation
  stays bit-identical.
  **Task 01b rework (2026-11-28, user bug):** at −100 dB and below the limiter was inaudible
  ("plays as if disabled") because the 0.1×t floor had already pushed the limited partials
  below hearing, and the overall volume dropped by the limiter's reduction. (a) Range **capped
  at −96…0 dB** (the useful floor); (b) **post-limit makeup gain** in `refinePeaks`
  (`ePost = Σ0.5·A_shaped²`, `makeup = clamp(sqrt(ePart/ePost), 1, 1e7)`, second pass
  `pkAmp *= makeup`) restores the total level while the spectral balance distorts — "compress
  + makeup gain". `pkAmpRaw` stays the unshaped amplitude, so the envelope lock does not fight
  the makeup, and the step-5 comp (still pre-limit) normalises to `eFrame` at every setting.
  **Retired and pinned as real assertions** (§8): "0 dB is an exact no-op (bit-identical)",
  "−24 dB: total RMS within 1.5 dB of no-limiter, spread narrows > 6 dB", "−96 dB: total RMS
  within 1.5 dB, spectrum strongly flattened". The old "−128 dB ≥ 126 dB reduction" and the
  task-01 "quiet partial within 1.5 dB of dry" rows are gone (the former out of range, the
  latter wrong once the makeup boosts the quiet partial).

* **Fork task 02b (FIXED) — Formant was a pitch duplicate (BUG retired).** User report: "setting
  pitch to −12 and formant to 12 cancel each other out … two variables that do the same
  thing". Task 02 had added `formantSemis` to the same `fEff` ratio as pitch
  (`semis = pitchSemis + formantSemis + …`) and to `lockP`, and its test ("formant +12 moves
  440 → 880 Hz") encoded that behaviour. **Fix (2026-11-28):** formant is now a true
  **amplitude-envelope warp** in step 4 — partial frequencies stay at measured values and
  `A'_j = Env(f_j/r)` (log-frequency piecewise-linear interpolation over the ascending peak
  list, flat extrapolation); `formantSemis` is removed from `fEff`, `lockP` and
  `needRatio` in step 8. Formant 0 skips the warp → bit-identical default render. Pinned in
  §8/§5 (fundamental unchanged, bump moves an octave, pitch −12 + formant +12 ≠ pitch −12
  and ≠ pitch 0, ±12 RMS within 2 dB, determinism).
  **Known limitations:** (a) the residual **noise layer is not warped** — formant applies to
  the sine partials only; (b) a downward warp samples the envelope at *higher* frequencies,
  so on a sparse harmonic grid the moved bump can land between partials and partly vanish
  (inherent to warping a line spectrum); (c) at formant +12/−12 the total level stays
  comp-normalised, but the fundamental can move by ~1 dB (measured −0.66 dB at +12,
  +1.14 dB at −12 on the §5 source) — the lock/comp interaction, not a pitch change.
* **Task 07 (FIXED) — fractional-speed sub-bin bias.** A stationary tone at 0.5× scored
  ~−3 dB wet-vs-dry SNR in **every** interpolation mode, *including the v4-equivalent
  default* (~43 dB at exactly 100%). **Root cause (confirmed, `tests/bias07.cpp`):** the 3-bin
  log-parabolic estimator `pb = 0.5(l0−l2)/(l0−2l1+l2)` in `refinePeaks` is a *biased*
  function of the true sub-bin offset for the Hann window — 220.00 Hz → 220.307 Hz
  (+0.307 Hz), 440 → −0.349 Hz, 110 → −0.371 Hz — so at fractional speed the rotor
  beats against the source (the ~0.3 Hz beat ≈ the −3 dB). v4 has the same estimator
  (a v4-inherited bug; fixing it in v5 is in scope — "better is allowed"). **Fix (brief
  option 3, calibrated inverse map):** `buildCalibration()` inverts the monotone `pb(δ)` map
  once per FFT size (bisection over a 4096-point grid) into a `pb → δ` table plus the exact
  peak-amplitude correction `gain(δ) = |W(0)|/|W(δ)|` (≤ 1.178); `refinePeaks` reads
  `δ` and `gain(δ)` from the table (`freq = (k+δ)·binHz`, `magPk = mag·gain(δ)`);
  the flat-peak `den ≥ −1e−6` fallback and the ±0.5 clamp are preserved. **Before
  → after:** 0.5× stationary 220 Hz — wet 220 Hz −8.8 dB (dev −2.81) →
  **−6.0 dB (dev +0.00)**; 110 Hz −57.7 dB (49 under) → **−138.3 dB (132 under)**;
  phase jitter 1.784 rad → **0.000**, sweep −0.361 → **+0.000 rad**; raw SNR −2.8
  → 14.3 dB (v4 unchanged at −2.8); 1.0× 90.0 → **92.0 dB**; square 220 (defaults)
  42.9 → **89.1 dB**. `checkKnown` promoted to a real phase-invariant + drift-free
  `check` (suite 0 FAIL / 0 KNOWN-ISSUE). **No deprecated bit-exact check needed removing
  or relaxing** — they are v5-vs-v5 and all still pass.

* **Task 03 (task note — free-running clones; duplicate-frequency sideband FIXED).** Harmonic
  cloning (task 03) spawns one free-running ghost per live partial (step 6b). The ghost
  cannot use the measured phase lock (its `pkCr/pkCi` are copied from the source, whose phase
  advances at `f`, not at `f·ratio`), so its lock correction is forced to zero; the seeded
  spread detune (`detune[s] · cloneSpread · 0.5 st`) is mirrored per channel by
  `ch.cloneSign` (L ≠ R at spread > 0). Task 03 originally reported an −8.2 dB dip at the
  un-cloned 3rd harmonic (330 Hz) of the 40-harmonic saw at Clone 50 %/+12 st and attributed
  it to "free-running clones' per-hop sidebands". **Root cause (diagnosed 2026-11-28):** the
  free-run was not the culprit. A clone at +12 st lands exactly on an existing even harmonic,
  so step 7 sees two peaks at (nearly) the same frequency (e.g. the 220 Hz original and the
  110 Hz clone's ghost). Sub-bin jitter flips their order between hops; the matcher's
  `tp = best + 1` then skipped the first unmatched slot, the second peak failed to match and
  **re-birthed into a new slot every hop**, and each birth re-seeded the ghost with the
  source's measured phase. The result was slot churn plus a phase progression at the source
  rate on the clone's carrier → coherent sidebands at `f_clone − f_source` / `f_clone +
  f_source`, i.e. a cancelling 330 Hz component (proportional to `cloneAmount`, −14 dB at
  Clone 100 %). **Fix:** when `cloneAmount > 0`, `trackPartials` is duplicate-tolerant (do
  not advance past the chosen slot; skip already-matched slots), so both near-duplicate peaks
  keep stable slots. `cloneAmount == 0` is unchanged (bit-identical). Result: the saw's
  originals 110/550/990/330 Hz are all within 0.1 dB of the no-clone render and the
  clone-on-harmonic stacking is the expected coherent +6 dB. The no-starvation gate now
  **asserts** 330 Hz (within 2 dB) instead of printing it as information. Slot budget:
  `ghosts ≤ bankSize − np`, quietest sources lose their clone first; level is a musical stack
  with a **documented +6 dB ceiling** (coherent equal-amplitude copy). All 55 battery checks
  pass (0 FAIL / 0 KNOWN-ISSUE).

* **Task 04 (feature note — FM rank emphasis + temporary-offset fix).** Partial FM is
  phase-only, so the wet-vs-dry **total** level is invariant (measured level deviation
  −0.00 dB on the 440 Hz tone, −0.00/−0.02 dB on the 40-harmonic saw). A phase-modulated
  partial loses **carrier** level (energy moves into sidebands), and that loss is a
  quantitative gate: at the nominal 0.8 rad it is `J0(0.8)` = **−1.45 dB**. The original
  implementation carried the offset in the locked rotor state, so the lock read the previous
  hop's δ as phase error and **amplified** it (~1.5×; the 440 Hz carrier read −6.0 → −9.5 dB,
  not the expected −7.5 dB), while at `lockW = 0` (speed ≠ 1, pitch ≠ 0, free-running ghosts)
  the state **integrated** the offset into a runaway vibrato (carrier collapse to −16 dB).
  **Fix:** each hop's rotation is stored (`ch.fmPrevCos/Sin`) and undone at the start of the
  next hop, **before** the phase-lock prediction, so the lock never sees it and a
  free-running rotor never carries it. Measured carrier drop is exactly **−1.45 dB** at
  speed 1, speed 0.5, pitch +2 and a clone ghost; the no-FM/default path remains
  bit-identical. With `fmEmphasis(j, np, he) = 1 + he·((j+1)/np − 1)`, the **highest**
  partial is 1.0 at both High-Emphasis 0 % and 100 %; the measurable rank effect is on the
  **low** partials (flat applies the full depth everywhere): on the 40-harmonic saw the
  110 Hz carrier is −10.5 dB at HE 100 % (essentially the no-FM level) vs −11.9 dB at
  HE 0 %. The brief's parenthetical "top partials wobble less in the flat case" is therefore
  inverted relative to the code (code wins, as documented): it is the *low* partials that
  wobble more in the flat case. All 64 battery checks pass (0 FAIL / 0 KNOWN-ISSUE).

* **Task 08 (PARKED)** — `tasks/archive/08-bigger-diffuse-doc.md`: a more aggressive phase
  decorrelation than the shipped 0.8 rad × depth cap. Parked, not on the queue; documentation
  only if ever picked up. Never treat `tasks/archive/` entries as briefs.
* **Task 20 (FIXED) — VST3 died at startup in a live host** (Bitwig: "Plugin host died:
  Could not read responses: End of stream"). First run in a real DAW — every earlier gate was
  headless. **Crash (pinned):** 4 SIGSEGV cores of `BitwigPluginHost-X64-AVX2`
  (2026-11-28 08:54/08:58), all faulting on the same instruction `mov eax,[rax+8]` with
  `rax=rdi=0x38` — `juce::Rectangle<int>::getWidth()` on a *null* `Component` (JUCE 8 stores
  `bounds` at offset 0x38 → read at 0x40, unmapped). Confirmed by live repro: Standalone
  under gdb, and `vst3smoke` against the pre-fix bundle (exit 139):
  `#0 juce::Rectangle<int>::getWidth ← #1 Component::getWidth ← #2 Component::setBounds ←
  #3 SpectralStretchEditor::Column::resized ← … #7 SpectralStretchEditor::resized ←
  … #15 AudioProcessorEditor::setResizeLimits ← #16 SpectralStretchEditor ctor ←
  #17 createEditor()`. **Root cause:** the editor constructor called
  `setResizable(true,true); setResizeLimits(420,560,8192,8192)` *before* the eight sections
  were added to `column`; `setResizeLimits` clamps the pre-host 0×0 size up to the 420×560
  floor → `setSize` → `resized()` → `Column::resized()` → `getSection(i)` =
  `*column.getChildComponent(i)` = **nullptr** → `setBounds` on a null Component. **Fix
  (`Source/UiEditor.cpp`):** (a) `setResizable`/`setResizeLimits` moved to the **end** of
  the constructor (after the add chain, so the layout pass resolves all eight sections);
  (b) hard guard in `Column::resized()`: `if (getNumChildComponents() == 0) return;` —
  any future early-resize call can no longer become a crash. No engine change;
  `createParameterLayout()` byte-identical. **Standing gate — `vst3smoke`** (new CMake
  target, second ctest test, `Source/vst3smoke.cpp`): host-side in-process load of the fresh
  `.vst3` — the same module-init path a DAW takes: `VST3PluginFormat::findAllTypesForFile` →
  `createInstanceFromDescription` → `prepareToPlay(48000, 1024)` → 1 s of 440 Hz sine
  through `processBlock` (output finite; peak 0.9989 — the engine reconstructs cleanly) →
  `hasEditor()`, which runs exactly Bitwig's startup sequence `tryCreatingView()` →
  plugin-side `createView` → `ContentWrapperComponent::createEditor()` → our
  `createEditor()` — the frame that crashed pre-fix. Headless-safe: it never creates a
  `ComponentPeer`, so no display is needed. Evidence: pre-fix bundle → SIGSEGV in
  `getWidth()` (exit 139, identical to the Bitwig cores); post-fix bundle → all checks pass,
  exit 0.
* **Task 01 (FIXED) — UI rendered blank in a live host; plugin-side grip resize slow +
  artefacts.** The editor painted only its background + the bottom-right grip; none of the
  eight sections. **Root cause A (blank):** a paint-tree bug, not layout/clip — (1) in this
  JUCE 8.0.4 a fresh `Component` is invisible until made visible
  (`Component::Component()` leaves `visibleFlag==0`, juce_Component.cpp:220 /
  juce_Component.h:2659; the paint loop gates children on `isVisible()`,
  juce_Component.cpp:1699) and the constructor used `addChildComponent` (not
  `addAndMakeVisible`) for the viewport + all sections + controls; and (2)
  `UiSectionPanel::addRow` tracked rows for layout but never parented them, so the rows
  and their controls were outside the paint tree entirely. **Fix A:** `addChildComponent`
  → non-owning `addAndMakeVisible` at the eight sites, and `addRow` now parents the row
  (`UiEditor.cpp`, `UiControls.cpp`). **Root cause B (grip):** `setResizable(true,true)`
  attached a `ResizableCornerComponent` whose drag does a synchronous VST3 window-resize IPC
  round-trip per mouse-move (hosted = its own X window) → the lag; the freshly exposed X
  area is black until repaint → the artefacts. **Fix B:** `setResizable(true,false)` —
  `resizableByHost` stays true (host/WM + Standalone still drive `resized()`), grip not
  attached; `setResizeLimits` unchanged, still last (task-20 ordering kept). **Root cause C
  (font, surfaced once A made the UI paint):** `UiTheme::readoutFont()` used the literal
  `"monospace"` (a fontconfig *alias*, not an installed family) → null native typeface →
  shaper `return {}` on empty (juce_SimpleShapedText.cpp:470-473) → `--it` on an empty
  vector (:1107-1121) → SIGSEGV on the first text shape. **Fix C:** `monoFace()` =
  `juce::Font::getDefaultMonospacedFontName()` (the `<Monospaced>` placeholder,
  juce_Fonts_linux.cpp:117-124), mirroring `sansFace()`. **No engine change** —
  `createParameterLayout()` + all engine sources byte-identical; battery 0 FAIL / 0
  KNOWN-ISSUE. **Verification:** `vst3smoke` tree dump (8 sections non-zero inside the
  editor, both displays installed, grip ABSENT, HEADER/SPECTRUM/PLAYHEAD/first-control
  on-screen @560×760) + headless snapshot PNGs render the full UI (pre-fix snapshot =
  uniform bg + 18×18 grip = the user's screenshot). Full walkthrough: §5 "Rendering &
  resize (task 01)".
* **Two intentional `-Wfloat-equal` warnings** — the `!= 0.0f` fast-path comparisons in
  `Shaping.cpp::refinePeaks` (`spectralTilt`) and `Partials.cpp::updateRotors`
  (`pitchSemis`/`refractor` `needRatio` guard). They pick the exact-v4 code path; **do not
  "fix" them** (AGENTS.md).
* **Stale note in AGENTS.md:** its "~75 s" ctest estimate predates task 06; the suite now
  runs in ~16 s (observed 15.99 s).

## 10. Build & run quick reference

```bash
cd specfreeze5
cmake -B build -DSPECTRALSTRETCH_BUILD_TESTS=ON        # one-time configure (JUCE via FetchContent; tests default OFF)
cmake --build build --target SpectralStretch5Tests -j  # offline engine + tests (no JUCE)
ctest --test-dir build --output-on-failure             # ~18 s; two tests: engine_tests (0 FAIL, 0 KNOWN-ISSUE) + vst3smoke (host load, 1 s render, editor path)
cmake --build build --target SpectralStretch5 -j       # JUCE plugin (VST3 + Standalone)
```

* Test binaries: `build/SpectralStretch5Tests` (ctest: `engine_tests`) and
  `build/vst3smoke` (ctest: `vst3smoke`, task 20). Run `engine_tests` directly for the full
  PASS/FAIL/KNOWN-ISSUE transcript, or with a WAV file for A/B renders (see §8 CLI mode).
  `vst3smoke <path-to-SpectralStretch5.vst3>` loads a VST3 bundle the way a host does —
  instantiate, render ~1 s, and run the editor-creation path — the standing "ran in a
  host" regression test (see §9, task 20).
* Plugin artefacts (copied after build): `build/SpectralStretch5_artefacts/VST3/SpectralStretch5.vst3`
  and `build/SpectralStretch5_artefacts/Standalone/SpectralStretch5`.
* AVX2/FMA are on by default on x86-64 (`SPECTRALSTRETCH_AVX2`); the engine has a scalar
  fallback in `PartialBank::render` if you build without them.
* Do not read: `archive/`, `specfreeze5/build/` (artefacts), `tests/SpectralEngineOLD.h`
  (reference only — compare quality against it, never copy from it), `Source/run_tests`
  (binary). See AGENTS.md.
