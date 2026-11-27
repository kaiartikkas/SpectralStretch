# SpectralStretch v5 — Architecture Reference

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
`phaseDecorrelation > 0` guard in `updateRotors`), which is why v5-at-defaults is currently
observed **bit-identical** to v4 (the reconstruction battery prints `max|diff vs v4| = 0` as
information only — bit-exactness is a load-bearing property of the default path, not the gate).

**ctest is the oracle.** Green means 0 `FAIL` lines; only `FAIL` fails the run
(exit code of the `engine_tests` test). `KNOWN-ISSUE` lines (`checkKnown`) are documented,
task-owned engine limitations: they print but never fail the suite, and the owning brief must
promote them to real `check`s (passing) when the limitation is resolved. Observed state
(2026-11-27, commit `9eb4ccb`): **100% pass, 0 FAIL, 0 KNOWN-ISSUE, ~16 s wall clock** —
task 07 has not run yet, so expect one new KNOWN-ISSUE line once it lands (see §8).

## 2. Module map

`Source/` (engine files are small on purpose, ~160–340 lines each):

| File | Role | Key functions |
|---|---|---|
| `SpectralEngine.h` | API surface, `Params` struct, per-channel `Channel` state, tuning constants | `prepare` / `reprepare`, `renderSample`, `setSeed` / `setBankSize` / `setResidual`, `autoFFTSize`, `writeFrame` / `delayedDry`, `resetSynth` |
| `SpectralMath.h` | Fast math + real FFT (stable, rarely touched) | `fastSinCos`, `fastAtan2`, `fastLog`, `softLimit` (sine limiter), `RealFFT` (radix-2 + split, `forward`/`inverse`) |
| `PartialBank.h` | Per-channel synthesis voices | `PartialBank::render` (AVX2/FMA or scalar), `NoiseLayer` (overlap-add ring, `nextAngle` xorshift) |
| `EngineCore.cpp` | Setup, reset, per-sample render, playhead, frame loading | `allocate`, `prepare`, `reprepare`, `autoFFTSize`, `resetSynth`, `renderSample`, `advancePlayhead`, `copyRange`, `loadFrameN` |
| `Analysis.cpp` | Short-window + noise-layer analysis | `prepareShortAnalysis`, `prepareNoise`, `hannKernelLut`, `addBandPower`, `shortBandPower`, `estimateNoiseShape`, `updateNoise` (step 9) |
| `Partials.cpp` | Per-hop orchestrator, peak picking, tracking, rotor/amplitude updates | `analyseAndPrepare` (orchestrator), `pickPeaks` (steps 1–3), `trackPartials` (7), `updateRotors` (8) |
| `Shaping.cpp` | The v5 artistic stages | `refinePeaks` (4, sine limiter + tilt), `applyLoudnessGate` (5), `envelopeLock` (6) |
| `run_tests.cpp` | Offline test tool + WAV renderer (no JUCE) | `renderNew` / `renderOld`, `runJobs` (render pool), `compare`, `diffStats`, `toneDb`, `check` / `checkKnown`, sections 1–4 |
| `PluginProcessor.cpp/.h` | JUCE APW glue | APVTS params + 20 ms smoothing, `prepareToPlay`, `timerCallback` (deferred FFT-size swap), `processBlock` (mix/gain/enable) |

The per-hop pipeline is **one method per step**; the header comment in `Partials.cpp` is
canonical — reproduced here:

| Step | Function | File | What it does |
|---|---|---|---|
| 1–3 | `pickPeaks` | `Partials.cpp` | local maxima above the gate → window-sidelobe rejection → keep the strongest `bankSize` |
| 4 | `refinePeaks` | `Shaping.cpp` | refine freq/amp/phase (parabolic, window-centre phase); **sine limiter + spectral tilt live here** |
| 5 | `applyLoudnessGate` | `Shaping.cpp` | loudness gate ("peak killer") + output energy compensation `ch.comp` |
| 6 | `envelopeLock` | `Shaping.cpp` | short-window band-energy lock (attack boost / echo cut) → per-band `envGain` |
| 7 | `trackPartials` | `Partials.cpp` | match peaks to tracked slots, births, frequency-sorted order, dying-slot fades |
| 8 | `updateRotors` | `Partials.cpp` | phase lock, amplitude steps (release hook); **phase decorrelation lives here** |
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
3. **Step 4, refinement + shaping** (`refinePeaks`) — parabolic (log-magnitude) peak
   interpolation `pb ∈ [−0.5, 0.5]`, `freq = (k+pb)·binHz`, amplitude from Hann coherent gain
   `4/N`; the sinusoid phase *at the window centre* (`arg X[k] + πk`). The **unshaped**
   amplitude is stored as `pkAmpRaw` **before** the Sine Limiter (`softLimit`: linear up to
   the threshold, then leveling off toward 2× threshold; off at threshold ≥ 1 or ≤ 0) and the
   Spectral Tilt (`Gain(f) = (f/1 kHz)^tilt`).
4. **Step 5, loudness gate + compensation** (`applyLoudnessGate`) — partials louder than
   `10^(loudnessGate/20)` are hard-killed (amplitude and `pkAmpRaw` zeroed). Then the output
   compensation `ch.comp` is set per frame: target = √(wanted/ePart) clamped to [0.25, 8],
   where `wanted = ePart + (1−residual)·(eFrame−ePart)` (the sines make up the part the
   residual doesn't), smoothed over hops (`comp += 0.3·(target−comp)`).
5. **Step 6, envelope lock** (`envelopeLock`) — a short window (~5 ms, `kShortSeconds`) at
   the same centre measures the source's true short-time energy per coarse band
   (`shortBandPower`, ~half-octave bands from 250 Hz) and compares it against the energy the
   *unshaped* partials (`pkAmpRaw` × `ch.comp`, coherent sum spread with `hannKernelLut`)
   would produce. Per band: deviation with a 0.25 dB dead band; attenuation down to −40 dB;
   boost **only on a detected attack** (rise > 2 dB above the slow per-band average, scaled
   1/3, up to +15 dB) → `envGain`. This keeps the sines' energy locked to the true envelope:
   no pre-echo, crisp attacks.
6. **Step 7, tracking** (`trackPartials`) — each peak matches the nearest live slot within
   `max(1.5·binHz, 1%·f)` (first two frequency-neighbours); unmatched slots are killed and
   faded out linearly over one hop (`step = −amp/hop`); births take silent slots
   (`|amp| < 1e-4`) and start at zero amplitude; the new frequency-sorted order becomes the
   bank's `loopCount` range (rounded up to 8 for the SIMD loop).
7. **Step 8, rotors + amplitudes** (`updateRotors`) — per kept peak:
   * **Phase lock.** Effective rate `fEff = f·exp2((pitchSemis + detune[s]·refractor·36)/12)`
     (refractor spreads slots by a seeded per-slot detune `detune[s] ∈ [−1, 1]` from
     `setSeed`). The hop's rotation step is the nominal rate corrected by a fraction of the
     phase error vs the measured phase: `delta = lockW·e/hop`. **`lockW = lockS·lockP·lockR`
     fades this correction out** — `lockS` reaches 0 at |speed − 1| ≥ 0.01 (at non-1.0
     speeds the analysis centres advance faster/slower than 1 sample per output sample, so a
     hard phase lock would fight the stretch), `lockP` at |pitch| ≥ 0.02 st, `lockR` at
     refractor ≥ 1/1800.
   * **Amplitude ramp.** Target = `pkAmp·ch.comp·envGain[band]`. Attacks always reach the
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
the `residual` split to avoid double-counting the noise layer's energy.

## 4. Controls map (the golden reference)

`Params` (in `SpectralEngine.h`) is passed to `renderSample` every sample; the three
engine-level setters are set per block by the plugin. "Pinned in" = where `run_tests.cpp`
asserts the expected behaviour.

| Control | Default (= no-op) | Implemented in | Pinned in |
|---|---|---|---|
| `speed` | 1.0 | `advancePlayhead` + analysis centre (`EngineCore.cpp`) | §1 "speed 50%", "speed −100%, refractor 30%"; §3 interpolation checks |
| `pitchSemis` | 0.0 | `updateRotors` `fEff` (step 8, `Partials.cpp`) | §1 "pitch +7 st, residual 100%" |
| `refractor` | 0.0 | `updateRotors` `fEff` (per-slot detune, step 8) | §1 "speed −100%, refractor 30%" |
| `release` | 0.0 (v4 one-hop ramp) | `updateRotors` amplitude ramp (step 8) | §3 "partial release: gated tone leaves a longer exponential tail" |
| `floorGate` dB | −120 (off; built-in ≈ −90 dBFS gate always active) | `pickPeaks` step 1 (`Partials.cpp`) | §3 floor-gate block (−30 exact, −15/−30/−45 range, both gates, +residual, energy) |
| `loudnessGate` dB | 0.0 (off; ≥ 0 = off) | `applyLoudnessGate` step 5 (`Shaping.cpp`) | §3 loudness-gate block (−20 exact, range, both gates, +residual) |
| `spectralTilt` | 0.0 (flat) | `refinePeaks` step 4 (`Shaping.cpp`) | §3 "spectral tilt −1/−2" (exact dB shift), "tilt +1 brightens" |
| `phaseDecorrelation` | 0.0 | `updateRotors` step 8 (`Partials.cpp`) | §4 (a)–(c2) determinism / L-R / energy / tone |
| `sineLimiterThreshold` (linear amp) | 1.0 (off; ≥ 1 or ≤ 0 = off) | `refinePeaks` step 4 via `softLimit` (`Shaping.cpp` / `SpectralMath.h`) | §3 "sine limiter −24 dB compresses the spectral spread" |
| `interpolation` (`enum Interp`) | `cubic` (= v4 behaviour) | `loadFrameN` (`EngineCore.cpp`); also `shortBandPower` (`Analysis.cpp`) | §3 "linear… runs", "stepped runs / differs / == at 100%" |
| engine `setBankSize` | 512 (`kMaxPartials`) | `pickPeaks` step 3 + `trackPartials` slot limit | §1 "bank 32, residual 50%" |
| engine `setResidual` | 0.0 | `updateNoise` step 9 + `applyLoudnessGate` compensation | §1 "bank 32, residual 50%"; §3 "gates … with residual 50%" |
| engine `setSeed` | 42 | `detune` table (`setSeed`) + per-channel `phaseRng` (`allocate`) | §4 (a) "deterministic (same seed → bit-identical wet)" |

Plugin-level (`PluginProcessor.cpp`): `speed`/`refractor`/`residual`/`phaseDecorrelation`
are % sliders (×0.01), `sineLimiterThreshold` is a dB slider (→ linear gain),
`fftSize` choices are `1024/2048/4096/8192/Auto` (default **Auto**, index 4, so saved
states with 0–3 keep their meaning), `interpolationMode` choices are `Linear/Cubic/Off
(stepped)` (default **Cubic**, index 1, so old bool states 0.0→Linear / 1.0→Cubic survive).
All controls are smoothed over 20 ms (`kSmoothSeconds`) before reaching the engine;
`mix`/`gain`/`enabled` live only in the plugin (dry is `engine.delayedDry`, delayed by
exactly the engine latency, soft-limited at knee 0.95).

## 5. Determinism & threading

* All engine state lives inside the `SpectralEngine` instance — per-channel `Channel`
  structs, shared scratch, detune table. **No mutable global state, no time/random seeding.**
* The only randomness is seeded:
  * `detune[]` — `std::mt19937(seed)` uniform [−1, 1], per slot (engine-wide);
  * `Channel::phaseRng` — 32-bit xorshift, seeded in `allocate` as `seed·2654435761u + 0x9E3779B9u·(c+1) + 1u`: deterministic per seed, **independent per channel** (so L ≠ R);
  * `Channel::noise.rng` — 32-bit xorshift, `0x9E3779B9u·(c+1) + 12345u` (fixed per channel, independent of the engine seed).
* Consequence: a render is a pure function of (input, settings, seed, sample rate, FFT
  size). Two renders of the same setup are **bit-identical** (asserted in section 4(a) with
  two forced, cache-bypassing renders), and independent renders are thread-safe — this is
  exactly what task 06's render pool (`runJobs`) relies on to fan work over
  `min(hardware_concurrency, 16)` workers.
* The bit-identical-at-defaults property vs v4 is load-bearing, not coincidental: it is what
  lets the "never worse than v4" gate read as a flat line (0.0 dB) today, and any feature
  that changes the default path breaks it visibly.
* In the plugin the engine is shared with the message thread (mid-playback FFT-size swap),
  so `processBlock` and `timerCallback` both take `engineLock`.

## 6. Multi-rate & mid-playback changes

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

## 7. Test harness reference (`run_tests.cpp`)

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
  range), both gates, gates with residual 50%, sine limiter (−24 dB compresses the
  440-vs-3 kHz spread), tilt (exact −1 and −2 shifts, +1 brightens), partial release (gated
  440 Hz tail: release 0 gone, release 0.5 clearly audible), energy preservation (gates
  never add energy; floor gate keeps level within 1 dB), all controls extreme at once
  (finite).
* **4. phase decorrelation** — (a) determinism (two forced renders, max|diff| == 0),
  (b) mono L==R at depth 0, L≠R at 0.7, (c) energy within 1 dB of defaults on every
  signal, (c2) steady 440 Hz stays well above the noise floor.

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
brief that must fix it (that brief promotes it to a real `check` and makes it pass). Today
the suite contains **zero** `checkKnown` calls; expect task 07 to add the fractional-speed
one.

**CLI WAV mode.** `run_tests <in.wav> [bank] [residual%] [speed%] [pitch_st] [refractor%]`
renders the file through v5, writes `<in>_resynth.wav` (same basename + `_resynth.wav`,
time-aligned: the dry is delayed by the engine latency), also renders the frozen v4 for
comparison, and prints SNR/level (skip = 0.3 s), CPU % of one core, and max|diff| (and dB
re v4). Handy for A/B-ing real audio.

**Render pool.** `runJobs` renders each unique (signal, engine, Settings) once, caches it
suite-wide (sections 2/3/4 reuse section 1's renders), dedupes jobs *within* a batch too,
and executes the fresh renders on a work-stealing pool of `min(hw, 16)` threads — legal
because of §5. Section 4(a)'s determinism renders are `force`d (cache-bypassing) so they
are two genuine executions. The run ends with a `render pool: N requested, M executed,
K reused` counter (currently 216 / 183 / 33) — don't assume, read it.

**Cost of adding a check.** Only its *own fresh* renders cost time (deduped + parallelized):
a check reusing existing renders is ~free; a new (signal, settings) pair costs one render of
that size (~0.2–0.5 s @ 48 kHz for a 2–4 s signal), not ~20 s.

## 8. Known issues & parked work

* **Task 07 (TODO, not yet run):** at 0.5× speed a stationary tone's wet-vs-dry SNR is
  ~−3 dB for **every** interpolation mode, *including the v4-equivalent default* with which
  v5 is bit-identical (~43 dB at exactly 100%). Reported by task 05; `tasks/07-fractional-speed-snr.md`
  will first add a `checkKnown` line (suite stays green: KNOWN-ISSUE never fails), then
  decide with evidence whether it is a phase artifact (keep, document) or a real bug (fix,
  promote to `check`). **Expect after it lands:** 0 FAIL, **1 KNOWN-ISSUE** (or 0 if the bug
  is fixed and the line promoted), same ~16 s class.
* **Task 08 (PARKED)** — `tasks/archive/08-bigger-diffuse-doc.md`: a more aggressive phase
  decorrelation than the shipped 0.8 rad × depth cap. Parked, not on the queue; documentation
  only if ever picked up. Never treat `tasks/archive/` entries as briefs.
* **Two intentional `-Wfloat-equal` warnings** — the `!= 0.0f` fast-path comparisons in
  `Shaping.cpp::refinePeaks` (`spectralTilt`) and `Partials.cpp::updateRotors`
  (`pitchSemis`/`refractor` `needRatio` guard). They pick the exact-v4 code path; **do not
  "fix" them** (AGENTS.md).
* **Stale note in AGENTS.md:** its "~75 s" ctest estimate predates task 06; the suite now
  runs in ~16 s (observed 15.99 s).

## 9. Build & run quick reference

```bash
cd specfreeze5
cmake -B build -DSPECTRALSTRETCH_BUILD_TESTS=ON        # one-time configure (JUCE via FetchContent; tests default OFF)
cmake --build build --target SpectralStretch5Tests -j  # offline engine + tests (no JUCE)
ctest --test-dir build --output-on-failure             # ~16 s; green = 0 FAIL (KNOWN-ISSUE lines allowed)
cmake --build build --target SpectralStretch5 -j       # JUCE plugin (VST3 + Standalone)
```

* Test binary: `build/SpectralStretch5Tests`; ctest registers it as `engine_tests`. Run it
  directly for the full PASS/FAIL/KNOWN-ISSUE transcript, or with a WAV file for A/B renders
  (see §7 CLI mode).
* Plugin artefacts (copied after build): `build/SpectralStretch5_artefacts/VST3/SpectralStretch5.vst3`
  and `build/SpectralStretch5_artefacts/Standalone/SpectralStretch5`.
* AVX2/FMA are on by default on x86-64 (`SPECTRALSTRETCH_AVX2`); the engine has a scalar
  fallback in `PartialBank::render` if you build without them.
* Do not read: `archive/`, `specfreeze5/build/` (artefacts), `tests/SpectralEngineOLD.h`
  (reference only — compare quality against it, never copy from it), `Source/run_tests`
  (binary). See AGENTS.md.
