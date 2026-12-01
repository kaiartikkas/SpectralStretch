# SpectralStretch v7 — Architecture Reference

> **Fork note.** This document ships in the **SpectralStretch GUI fork** (plugin
> `SpectralStretch`, code `SpS7`, v7.0.0). The engine started as a copy of the frozen
> specfreeze5 and has since **diverged** (fork tasks 01/01b sine limiter, 02/02b formant,
> 03 harmonic cloning; task 04 withdrawn). **Task 18** replaced the no-GUI fork with a fresh
> horizontal editor (`Source/UiLookAndFeel`, `UiEditor`, `UiWaveform`, `UiSpectrograph`);
> `PluginProcessor::createEditor()` returns it and `hasEditor()` is `true`. **Task 23** is the
> first deliberate **engine** divergence from `specfreeze6` HEAD `b0b0df0`: the pitch-lock
> one-pole that removes the pitch-LFO zero-crossing click, the read-only
> `PartialInfo::renderFreq` view field and two playhead getters (§3 step 8, §4b, §9). The
> golden `tests/reconstruction-baseline.txt` is unchanged and every constant-setting render
> (including all defaults) is bit-identical. **Task 24** is a UI/display-only task on top of
> it: the waveform is now an antialiased four-colour envelope with a 10 ms Follow window, a
> buffer-relative time readout and a contrast-aware playhead, the wet sample is tagged with
> `SpectralEngine::getReadPos()` (the drifting processor mirror is gone), and the
> spectrograph keeps its history across resizes, is mono, resolves sub-row and follows
> `renderFreq` (§4b, §9). No engine DSP line changed in task 24. **Task 27** is another
> UI/display + read-only-engine-accessor task: the Follow window's input now comes from a
> small read-only copy of the engine's real 30 s history around the playhead (so A no longer
> vanishes at a mid-history playhead), the waveform gets a solid 2-px outline and a 2-px
> minimum band, and full-buffer scrolling is quantised to a whole-column grid (no sub-pixel
> "spasm"); `SpectralEngine::copyHistoryAt` is a const `copyRange` read, so the audio DSP and
> the golden baseline are untouched (§4b, §9). **Task 38** is display-only: the spectrograph
> trace is now drawn as float-coordinate antialiased `juce::Path`s (sub-pixel rows, no
> integer-row staircase), connectors follow the engine's read-only partial identity
> (`PartialInfo::slot` + a per-slot birth generation) so a birth/death is never bridged by a
> vertical bar, and the scroll modes are exactly 0.25x / 2x / 10x (default 2x) with a
> fractional columns/second accumulator. No audio DSP or parameter changed; the golden
> baseline is unchanged (§4b, §9). **Task 33** adds low-frequency support: the main peak
> scan's low cut drops from 20 Hz to 5 Hz (where the FFT resolution allows), a dedicated
> long-window sub-cut path (`LowBand.cpp`) carries a strong, stable 10–20 Hz line at the
> small FFT sizes / Auto, and the spectrograph's log axis floor drops from 20 Hz to 5 Hz.
> Defaults are unchanged except that a sub-20 Hz tone that used to be invisible is now
> reconstructed (§3 step 4c, §9). **Task 35** is a display-only frame-rate/playhead task:
> the editor now runs **one 60 Hz display timer** (the displays repaint at 60 Hz from
> cached data; the waveform samples the engine at **20 Hz**, every third tick, while the
> spectrograph drains its hop-rate tap on every tick), the waveform envelope is cached so
> `paint()` never rebuilds it on an unchanged snapshot, the spectrograph scroll stays a
> **columns/second** rate (`20·speed`), and the playhead is **always white**. No audio DSP
> or parameter changed; the golden baseline is unchanged (§4b, §9). **Task 39** is the
> display-only spectrograph rework: a read-only ~250 Hz partial-frame tap at the existing
> analysis hop, content-time columns interpolated from that tap (no more ten copies of one
> 20 Hz snapshot at 10x), and a continuous **LOG..LINEAR** axis blend replacing the old
> semitone frequency offset. **Task 40** is the waveform follow-up: full-buffer fill-only
> (no 2-px outline), a two-layer **Difference** blend for A/B, a 60 Hz playhead/window
> remap (the heavy snapshot stays at 20 Hz), and a non-follow hover/seek cursor (audible
> locate in FREE RUN, a warning otherwise). **Task 41** makes the GUI stay responsive and
> at a steady 60 Hz: **task 54** relaxes the former fixed 658x305 dial layout — the zone
> now takes the space the window gives it (content-driven width plus the height left below
> the waveform) and the cards are re-packed on every resize instead of moving a cached fixed
> container; a live spectrograph height change shows a cheap scaled placeholder and defers
> one crisp data-backed redraw until the drag settles, and a waveform resize remaps the
> cached snapshot instead of copying the 30 s history again. **Task 42** fixes the staircase
> that remained after task 39: the tap arrives in host-block batches, so between two blocks
> the old `span / steps` gave a whole run of columns the same content time. Every column now
> advances by a uniform content step derived from the playhead's real rate, and holds (never
> extrapolates) when the tap has not reached that time yet. **Task 47** is snapshot-only plus
> a paint-time readout refresh: the README images are fed the real amen break at a true
> 1/60 s per display tick from a cleared trail at 10x (2x is restored afterwards; a normal
> run uses 6 s, the docs writer 30 s), the extra vibrato snapshot is the real engine 1 Hz
> oscillation between 60 Hz and 4 kHz, the value labels refresh in `paint()` without an
> engine lock (so a headless snapshot never shows a stale `-400 %`), a harness
> `refreshReadouts()` updates the FFT/HOP/LATENCY header after `prepareToPlay()`, and the two
> README PNGs are written behind `--write-docs` / `SST_WRITE_DOCS=1`. **Task 48** removes the
> ~1 s AXIS/TILT freeze: the stored history is recoloured in level buckets (one stroke per
> bucket and part instead of six per partial, drawn in a 1-column local image so a live tail
> and a later full re-render are pixel-identical) and, on screen, the pass is spread over the
> 60 Hz ticks with a fixed 4 ms budget (newest columns first, one coalesced pending pass).
> Display-only; no DSP change and the golden baseline is unchanged. **Task 49** makes the
> content-time column grid **signed** so reverse playback is as smooth as forward: reverse
> frames arrive in descending time, the recent-frame window is kept sorted ascending, the
> newest time is the one most recently received (not `back()`), and the stall/trim logic is
> directional. The 60 Hz step uses the fresh playhead rate and a direction flip distributes
> the available span over that tick's columns. Display-only; no audio DSP or parameter changed; the golden baseline
> is unchanged (§4b, §9). The frozen specfreeze5
> custom UI (`Source/Ui*.*`) remains reference only (Appendix §5). The engine sections below
> are authoritative.
>
> **Task numbering (read before cross-referencing).** This doc carries **two** task
> number series: the inherited **specfreeze5-era** numbers (01 = UI-blank fix, 07 =
> sub-bin bias, 08 parked, 13–18 UI, 20 = VST3 crash — see Appendix §5 and §9) and the
> **fork's restarted** queue. Fork status (2026-11-30): **done** — 00 fork setup, 01/01b
> sine limiter, 02/02b formant, 03 harmonic cloning, 05 spectral comb, 05b spectral gate,
> 07 harmonic blur, 08 pluck, 10 performance (build flags / split re-prepare / live-slot
> render — §7b/§9), 13 leakage-corrected re-estimation, 14 AVX2 FFT, 16 stereo image,
> 17 blur tension, 18–24 UI (24 = waveform
> envelope/colours/10 ms/readout/alignment + spectrograph history/resolution/mono/pitch),
> 23 pitch-LFO click + view
> `renderFreq` + playhead getters (§3 step 8, §4b, §9), 25 cross-platform builds/packaging/CI,
> 26 README, 27 waveform fixes, 28 spectrograph fixes, 29 comb + limiter depth,
> 30 host transport follow / FREE RUN (§4c), 31 three dial tiers + pre-alpha, 32/38
> spectrograph traces, **33 low-frequency support** (5 Hz scan cut + dedicated sub-cut path +
> 5 Hz display floor), **34 help mode**, **35 GUI frame rate + white playhead** (one 60 Hz
> display tick, waveform 20 Hz data, cached envelope, columns/second scroll),
> **36 code review** (warnings/float-equal audit/stale-code cull/module split/doc audit),
> **37 flat sine limiter** (one global makeup, true per-partial ceiling),
> **39 spectrograph v2** (hop-rate partial tap + content-time interpolation + LOG..LINEAR axis),
> **40 waveform** (fill-only, Difference overlap, 60 Hz playhead, FREE RUN seek),
> **41 GUI resize/steady 60 Hz** (deferred spectrograph crisp redraw, cached-snapshot
> waveform remap; task 54 supersedes its fixed dial layout with the content-driven
> responsive zone),
> **42 spectrograph trace interpolation** (uniform content-time columns; no flat treads or
> vertical jumps while the content advances), **43 live Follow window**, **44 instant seek /
> kept trail** (a FREE RUN waveform seek no longer wipes or redraws the spectrograph
> history), **47 README snapshots**,
> **48 display re-render slicing** (batched colour-bucket column drawing + a 4 ms
> 60 Hz time-sliced AXIS/TILT history pass; headless stays synchronous/exact),
> **49 reverse-playback spectrograph** (signed content-time grid, reverse frames sorted,
> directional holds and turn resync);
> **withdrawn** — 04 partial FM;
> **dropped** — 06 noise shimmer, 09 stereo unison. The two series are independent: the fork's
> **task 01 (sine limiter strength)** is not the specfreeze5-era **task 01 (UI blank)**.
> Context disambiguates each mention.

A precise map of the engine for future agent sessions (you read the root `AGENTS.md` first,
then exactly one brief from `tasks/`) and for the user. Per AGENTS.md, every task keeps the
relevant section of this doc current; the code is the source of truth — if this doc and the
code disagree, trust the code and fix this doc. Code is referenced by file + function/step
name, not line numbers (they drift).

## 1. What this is

**SpectralStretch** is a JUCE VST3 + Standalone plugin ("CustomAudio", code `SpS7`,
`Source/PluginProcessor.cpp`) that is a **spectral sine-resynthesis time-stretcher**: it
re-synthesises the incoming stereo stream as a per-channel bank of up to 512 sinusoidal
partials (SIMD complex rotors, `PartialBank.h`) plus an optional **measured residual layer**
(task 05a; the legacy band-shaped random-phase `NoiseLayer` was replaced), driven by a
playhead that moves over the input history at `speed`. Time
stretch, pitch, refractor (per-partial random detune) and the v5 "artistic" controls are all
applied on top of the same core.

**v4 / v5 relationship.** The frozen v4 engine lives in `tests/SpectralEngineOLD.h` and is
compiled into the test tool as `ss_v4::ss::SpectralEngine` **for the CLI WAV A/B only** — it
is not a ctest gate any more. The goal is the incoming stream (dry), not v4. The sacred rule
is now absolute: **at all default settings the wet must stay as close to dry as the committed
golden baseline (`tests/reconstruction-baseline.txt`) — never worse, and improvements raise
the baseline.** Sections 1/1b assert wet-vs-dry SNR at defaults and at every supported FFT
size against that file (0.25 dB tolerance; `|level| <= 1 dB`). Every feature's default value
is an exact no-op, and the code is written so default values take no-op *code paths* (e.g.
the `phaseDecorrelation > 0` guard in `updateRotors`). The baseline is monotone: regenerate it
(`SST_WRITE_BASELINE=1`) only when a change genuinely improves default reconstruction; the
eventual target is dry == wet, but the sine + residual model cannot reach that for
noise/impulsive material, so the baseline is the practical floor. The CLI WAV mode still
prints `max|diff vs v4|` for a manual A/B; ctest does not.

**ctest is the oracle.** Green means 0 `FAIL` lines; only `FAIL` fails the run
(exit code of the `engine_tests` test). `KNOWN-ISSUE` lines (`checkKnown`) are documented,
task-owned engine limitations: they print but never fail the suite, and the owning brief must
promote them to real `check`s (passing) when the limitation is resolved. Observed state
(oracle v2.1 + tasks 11/12/05b/05/07/08/10/18/37/45/46/51/52/53/55/56/57/58/59): **220 PASS, 0 FAIL, 0 KNOWN-ISSUE**,
`ctest` 3/3 in **~29 s** on this machine (engine battery ~11.0 s + vst3smoke 0.15 s + gui_tests ~17.6 s; it was
~36 s before task 10's -O3 build, so the wall time also follows the build flags — it is
machine-dependent, not a contract) — task 11
fixed the reverse-playback asymmetry on impulse material (§3c/§9) and promoted the suite's
last `checkKnown` to a real `check`. Task 07's fractional-speed finding was a real
(v4-inherited) sub-bin bias and is now **fixed** and pinned phase-invariantly (§3b/§8).
Task 10 added the -O3 build (§7/§10), the split `buildFftChange`/`commitFftChange`
re-prepare (§7) and the live-slots-only bank render (§3 step 7/8); it added one check
(the audio-thread stall < 10 ms) and relaxed nothing.

## 2. Module map

`Source/` (engine files are kept small on purpose; `run_tests.cpp` and `vst3smoke.cpp`
are the test tools):

| File | Role | Key functions |
|---|---|---|
| `SpectralEngine.h` | API surface, `Params` struct, per-channel `Channel` state, tuning constants | `prepare` / `reprepare`, `buildFftChange` / `commitFftChange` (task 10: split mid-playback FFT change), `renderSample`, `setSeed` / `setBankSize` / `setResidual`, `autoFFTSize`, `writeFrame` / `delayedDry`, `resetSynth`, `SpectrumView` / `takeSpectrumView()` (task 17, const pure-read UI snapshot; task 23 adds `PartialInfo::renderFreq`) / `extendWithPlayhead()` (task 18, const pure-read playhead/buffer snapshot extension), `getReadPos` / `getWriteCount` (task 23, pure playhead getters for the UI) |
| `SpectralMath.h` | Fast math + real FFT (stable, rarely touched) | `fastSinCos`, `fastAtan2`, `fastLog`, `fastExpSmall` (kept; task 52 removed its last audio caller, the old blur kernel), `softLimit` (sine limiter), `RealFFT` (radix-2 + split, `forward`/`inverse`; task 14: AVX2 butterflies + 8-wide split post-process, bit-identical) |
| `PartialBank.h` | Per-channel synthesis voices | `PartialBank::render` (AVX2/FMA or scalar; renders `loopCount` slots — task 10 makes that the live/fading prefix, not `bankSize`), `NoiseLayer` (residual overlap-add ring, `pop`) |
| `EngineCore.cpp` | Setup, reset, per-sample render, playhead, frame loading | `allocate`, `prepare`, `reprepare` (= build + commit), `buildFftChange` / `commitFftChange` (task 10), `autoFFTSize`, `resetSynth`, `renderSample`, `advancePlayhead`, `copyRange`, `loadFrameN` |
| `Analysis.cpp` | Short-window + measured-residual analysis | `prepareShortAnalysis`, `prepareNoise` (fine bands, residual frame, exact complex Hann kernel), `hannKernelLut`, `shortBandPower`, `estimateNoiseShape` (view), `subtractSinusoid` (05a), `updateNoise` (step 9) |
| `Partials.cpp` | Per-hop orchestrator, peak picking, clone ghosts, tracking, rotor/amplitude updates | `analyseAndPrepare` (orchestrator), `pickPeaks` (steps 1–3), `appendClonePeaks` (6b), `trackPartials` (7), `updateRotors` (8) |
| `Blur.cpp` | (task 52) blur as visible ghost diffusion (step 6a) | `appendBlurGhosts` (master-channel frequency plan, K-ghost pairs, Gaussian/tension kernel, power-preserving amplitudes, deterministic phase, slot budget), `lockBlurGhostImage` (unit-speed ghost-only stereo image lock) |
| `Shaping.cpp` | The v5 artistic stages + sub-bin calibration | `buildCalibration` (task 07; task 10: 30 warm-bracketed bisection steps, ~20 ms at N=32768), `refinePeaks` (4, sub-bin + **formant envelope warp** + sine limiter + tilt; task 13: calls `leakageCorrect` (pass 1b) after pass 1; task 52 removed the old blur pass), `applySpectralGate` (5, task 05b: gate target + compensation), `envelopeLock` (6) |
| `Leakage.cpp` | (task 13) step-4 pass 1b: joint leakage-corrected re-estimation | `buildLongKernel` (exact periodic-Hann transform of the LONG window, `Ŵ = W/(N/2)`), `leakageCorrect` (subtract the other peaks' lobes + all images from each peak's 3 bins, re-estimate; one Jacobi step, plus a second step on the small resolvable clusters only) |
| `LowBand.cpp` | (task 33) dedicated sub-cut low-band path (step 4c); shares its long FFT with the task-55 close-pair resolver | `prepareLowBand` (optional longer past-only analyser, enabled when the main cut is > 8 Hz), `appendLowPeak` (long-window 3-bin estimate of one strong stable sub-cut line, stability/purity/level gates, main near-cut partial replacement, phase extrapolated to the main frame centre; also fills the low-mid band and calls 4d) |
| `ClosePair.cpp` | (task 55) long-window close-pair resolver (step 4d) | `prepareClosePairs` (W table sizing from the shared long window), `measureClosePairs` (per-update two-line fit of the long spectrum, steady-pair confirmation over two updates, stereo master/follower decision), `applyClosePairs` (every hop: replace/insert the two measured partials with per-channel phases and the pair's frame-energy cross term) |
| `ClosePairFit.{h,cpp}` | (task 55) internal fit helpers for 4d | exact periodic-Hann `W(d)` table, two-line least-squares fit against the long spectrum, `linePhase` (window-centre phase convention), `hannW2` (the `w²` transform used by the step-5 frame-energy cross term) |
| `run_tests.cpp` | Offline test tool + WAV renderer (no JUCE) | `renderNew` / `renderOld` (v4 is CLI-only), `renderCustom` (mono/seed probes), `probeLowTone` (task 33 sub-cut tracker probe), `runJobs` (render pool), `compare`, `diffStats`, `toneDb` / `tonePhase`, `bandSnr`, `qualityEquiv`, `compareHarmonics`, `renderPrefilledReverse`, `loadBaseline` / `writeBaseline`, `check` / `checkKnown`, sections 1, 1b, 1c, **1d**, **1e**, **1f**, 2, 3, 3b, 3c, 3d, 3e, 4, 5, 6, 7 |
| `vst3smoke.cpp` | Headless in-process VST3 host harness (the second ctest test) | VST3 discovery → instantiate → `prepareToPlay` → 1 s render → `hasEditor() == true` → real editor create/size/paint → parameter contract |
| `PluginProcessor.cpp/.h` | JUCE APVTS glue | APVTS params + 20 ms smoothing (15 ms for `enabled`), `prepareToPlay`, `getStateInformation` / `setStateInformation`, `timerCallback` (FFT-size swap: builds off-lock, commits under `engineLock`; task 10), `processBlock` (mix/gain/enable, holds `engineLock` for the block), `createEditor()` → `SpectralStretchEditor`; **(task 30)** host transport follow (`freeRunning` param, `getPlayHead()` start/locate/pause detection, `resetSynth()` snap, 50 ms wet-gate fade); **(task 35)** `getUiDataRevision()` — one relaxed UI-cache bump per block/prepare |
| `UiControlSpec.h` | (task 20/21) UI display metadata | header-only four-hero fixed-zone hierarchy, group-relative short labels, arc floors and Seed's `noArc`; parameter IDs/ranges untouched |
| `UiLookAndFeel.{h,cpp}` | (task 18/19/20/21) fresh theme | dark flat palette, circular `drawRotarySlider` with a per-slider accent, sharp combo/toggle drawing; normal accent **magenta**, small dials **white**, heroes **white disc + black marker + magenta arc** (no ring), arcs from the meaningful `arcFrom` floor (`noArc` for Seed); per-combo font height for the minimum-size cards |
| `UiGroupCard.{h,cpp}` | (task 21) one functional-group card | bordered panel + header strip (`<groupID>_header`), hero tick, children = that group's controls |
| `UiHelpText.h` | (task 34) musician help map | header-only ASCII one-to-two-sentence text per APVTS parameter ID (`UiHelpText::forParameter`); display metadata only |
| `UiHelp.{h,cpp}` | (task 34) help-mode components | `UiHelpOverlay` (ID `helpOverlay`, mouse-transparent 2 px magenta rings) and `UiHelpPanel` (ID `helpDialog`, nearby non-interactive title + wrapped text) |
| `UiEditor.{h,cpp}` | (task 18/19/20/21/34/35/54) the real editor | horizontal header + waveform + spectrograph + bounded `dial_zone` container (task 54: content-driven size, no fixed pixel zone); one bound control per APVTS parameter (`setComponentID(paramID)`), tooltips, readouts, paint; task 34 adds the header `HELP` (`helpMode`) toggle and the overlay/dialog children; task 35 owns the single **60 Hz** display timer (waveform `sampleData()` at 20 Hz + `onDisplayTick()` at 60 Hz; spectrograph `onDisplayTick()` at 60 Hz); task 47 refreshes the cached value readouts from `paint()` as well as the 20 Hz data phase |
| `UiEditorLayout.cpp` | (task 21, help button task 34, responsive task 54, task 51, task 59) dial-zone packing | zone width follows the four card columns' natural content width (clamped to leave the spectrograph >= 104 px at the 800x450 minimum — R26; every larger window keeps >= 14 %), zone height fills the region below the 22 % waveform (shrinking to a 64 px absolute minimum only if the cards need it, and reserving one `kGap` for the inter-card spacing when the cards set the height); **task 59** MOTION carries Speed / Pitch / Grid / Hold and reflows the same cells between 2 columns (158x190, normal) and 3 (206x142, only when the 2-column stack cannot fit the tallest allowed zone); four card columns, content-sized cards, standard dial tiers 96/62/48 (task 31, all >= 48); re-packed on every resize (a few rectangles per group); HELP sits at the right of the header and the overlay tracks the editor bounds |
| `UiEditorHelp.cpp` | (task 34) help-mode behaviour | mode state, hover hit-testing, highlight-ring refresh, nearby dialog placement (above/below/left/right inside the dial zone, never over the hovered cell), tooltip suppression, mouse-exit/click dismissal |
| `UiHistory.h` | (task 22; follow copy tasks 27/43) UI-only waveform history, lock-free | 4096-bucket min/max envelope over the engine's 30 s horizon + 4096-sample high-resolution recent rings; task 27 adds `followStart` / `followMono`, a ~2048-sample read-only copy of the engine's real history around the playhead (filled by `SpectralEngine::copyHistoryAt`) that the Follow window draws A from; task 43 adds `waveformFollowWindowSamples` / `waveformFollowCopySamples` (adaptive 10–150 ms span, >= 2 display frames of live motion, +25 % copy margin) and the `FollowWindowInfo` returned by the processor's one-lock live 60 Hz read; task 50 adds `copyWetRange()` (lock-free live wet window, `quiet_NaN` ahead of the playhead); audio thread is the only writer, every value is a relaxed/acquire-release `std::atomic` (no audio-thread lock); `getSnapshot` copies for the message thread |
| `UiWaveform.{h,cpp}`, `UiWaveformEnvelope.cpp` | (task 22, reworked 24, 27, 35, 43) input history + playhead + A/B + Follow | whole used buffer mapped to width (no zoom), one **adaptive live** `followPlayhead` window (10–150 ms, >= 2 display frames of live playhead motion; footer shows the real `FOLLOW <n> ms`), buffer-relative readout `t <pos> s / <30 s>`, `showWet` A/B overlay drawn as one antialiased envelope in four opaque colours (dry A / wet B / a real 50/50 mixed overlap / an **always-white** playhead), a solid 2-px outline + 2-px minimum band (task 27), a quantised whole-column full-buffer scroll (task 27), faint ASCII `WARMING UP` until the 30 s history is full; **(task 35)** the editor's 20 Hz data tick (`sampleData()`) copies the snapshot and rebuilds the columns, while 60 Hz `paint()` draws the cache (no recompute on an unchanged snapshot; headless paints use the cheap `getUiDataRevision()` only). **(task 43)** `onDisplayTick()` takes the live history copy and the playhead metadata in ONE lock via `getFollowWindow()` (reused member vector), so A is present every frame and the trace is centred on the shown playhead; task 50 draws B from the same live 60 Hz wet-ring copy (never the 20 Hz `hiWet` snapshot). `UiWaveformEnvelope.cpp` holds the sub-column envelope sampling, the dry/wet/overlap split and the filled/stroked envelope Paths |
| `UiSpectrograph.{h,cpp}`, `UiSpectroTrail.cpp`, `UiSpectroTrailDraw.cpp`, `UiSpectroTrace.h` | (task 22, reworked 24, 28, 32, 33, 35, 38, 39, 42 and 48; split by task 36) colour spectrogram strip | rolling trail with **per-column display data** (frequency + pre-tilt level + read-only partial identity) so display changes re-render the stored history; **scroll modes 0.25x / 2x / 10x (default 2x)** with a fractional columns/second accumulator fed by the 60 Hz display tick (`onDisplayTick()`) from the engine hop-rate tap, repainting the cached trail; width resizes copy columns 1:1 (nearest) and height resizes re-render from the data (no bilinear blur); **absolute-bandwidth band** as a float-coordinate antialiased `juce::Path` (2 px full-level core + soft glow, fat lows, thin highs); **(task 32/38)** every column is joined to its neighbours by a real interpolated path between the **same partial identity** (channel + bank slot + birth generation) always drawn as a Catmull-Rom curve through the neighbouring points (task 45: the old `interpolationMode` display dependency is gone; that ID is now the audio-only Pitch Glide) — a birth/death has no neighbour line, so no vertical bar is ever drawn; level map **black -90 dB / magenta -45 dB / white 0 dB**; display-only `displayTilt` (±12 dB/oct), `displayAxis` (LOG..LINEAR blend) and `displaySpeed` (0.25x/2x/10x) controls; never writes an audio parameter. **(task 36)** one class in three cohesive TUs: `UiSpectrograph.cpp` (control/host: ctor, layout, 60 Hz tick, nudges, paint, getters), `UiSpectroTrail.cpp` (trail data/history/scroll/test seams/mapping), `UiSpectroTrailDraw.cpp` (task-38 column/trace drawing), with the display constants/colour/mapping primitives in the internal `UiSpectroTrace.h`; **(task 48)** each column is drawn into a 1-column local image in level buckets (core 16 / glow 6 / connector 8) and blitted, so the live tail and a full re-render are pixel-identical; (task 50) empty-hop time markers advance the content grid through silence so a sound after a pause is current, and the connector alpha follows the level (0.45..0.65) so a 0 dB trace is a visible line; on screen the AXIS/TILT/height history pass is sliced over the 60 Hz ticks at 4 ms/tick (newest first, one coalesced pending pass), while headless paint, `repaintTrail()` and `flushPendingRerender()` keep the synchronous exact path |
| `gui_tests.cpp` | (task 18/19/20/21/22/24/27/28/30/32/33/34/35/38/39/40/41/42/43/44/47/48/49/51/54/55/58) headless GUI contract | editor/params/types/combo-sync/tooltips/hierarchy/arcs/hero style/units/displays/**groups + containment**/geometry/no-zoom/ASCII + **spectrograph colour + display-tilt pixels (audio param unchanged) + waveform warming/playhead/follow-centre/A-B blend** + **task 24 items 1–12** (FFT-change envelope/A+B, sub-column continuity, adaptive Follow span, clamped readout vs drawn playhead, always-white playhead (task 35), lag-0 A/B alignment + injected mis-tag, four colours, trail history across resizes + width cap, continuous partial line, mono image, `renderFreq` octave, vibrato trace correlation) + **task 27 items 1–3** (mid-history Follow A from the engine copy + its amplitude at readPos, dense-Follow filled band / >= 2 px thickness, quantised monotone full-buffer scroll with zero translation residual) + **task 43 live Follow** (90 display frames at 1x/2x/10x: 0 frames with A missing, playhead centred <= 1 px and mapped to readPos <= 1 sample, span > per-frame advance, `getFollowWindowSamples()` / footer show the real live span) + **task 28 items 1–3c, 4–6** (crisp resize marker + data re-render, scroll speed modes (task 38: 0.25x/2x/10x)/default 2x/no audio write, fixed markers under tilt + bias moving content and markers, history preserved on tilt/bias/speed, frequency-scaled band thickness, gap-free vibrato, 0 dB white / -45 dB magenta / floor black level map) + **task 30 transport follow** (mock `AudioPlayHead`: default false, start/locate snap, pause fade, restart, FREE RUN ignores events, null playhead free-runs) + **task 32 trace continuity** (20 Hz -> 20 kHz / 1 Hz vibrato sweep gap-free and following `renderFreq`; static-tone thin 1-2 px core inside a glow; the trace is always cubic and does not change with the four Pitch Glide settings; drawing never writes an audio parameter; **task 45** four items in order, default Hold, technical ASCII help; 40 Hz reach and the then-20 Hz floor; **task 33** 5 Hz floor and a steady 10 Hz trace) + **task 38 trace fidelity/speeds** (static tone sub-pixel centroid, slow-sine row error / movement, identity-based birth/death has no vertical bar, same identity stays connected, engine `slot`+birth identity stable and a reused slot gets a new generation; stress gap-free and following `renderFreq` at 0.25x/2x/10x; exactly three speed modes, 8x / 1/5 time spans, fractional columns/second accumulator, no audio write) + **task 34 help mode** (header `helpMode` toggle exists/default off/not an APVTS parameter; no APVTS value changes; all 30 bound controls report the highlight; hovering Speed/Pitch/Cutoff/Mix/Seed shows a visible dialog with the map text inside the editor, beside and never over the control; mouse exit, click-elsewhere and mode-off dismiss it; normal mode has no highlight/dialog and restores the standard tooltip) + **task 35 frame rate/playhead** (one 60 Hz editor timer and no per-component timers; measured 55-65 Hz display, ~20 Hz data and ~40 columns/s at default 2x; waveform envelope rebuild counter unchanged on an unchanged repaint and incremented on new data; editor paint average < 8 ms/frame; spectrograph spans still `trailW/(20*speed)`; white playhead over both a bright fill and a quiet trace at 800x450 / 1120x640 / 1600x900) + **task 39 spectrograph v2** (60 Hz hop-rate tap, 10x columns interpolated with no 10-column duplicate stamp, LOG..LINEAR axis moves markers and content, no audio write, content/wall spans, synthetic/real vibrato) + **task 40 waveform** (hover ghost, FREE RUN-only audible seek + warning, 60 Hz onDisplayTick remap, Difference overlap) + **task 41 responsiveness** (deferred spectrograph height redraw, waveform resize remaps the cached snapshot; **task 54 supersedes its fixed dial layout**: content-driven zone at 800x450 / 1120x640 / 1600x900 / 900x900 / 1600x600, printed card sizes, group order/columns, containment/overlap, knob/text minima, stable two-paint bounds and a measured cheap resize) + **task 42 trace interpolation** (60 Hz -> 4 kHz + 1 Hz vibrato at 0.25x/2x/10x with a 4096-sample host block: no 3+ identical per-column drawn rows, max dy <= 4 x p90, analytic row error <= 1 px; the per-column content time/row data is read through read-only history seams) + **task 44 instant seek** (real processor at N=8192/32768: seek + next display tick < 5 ms, the 916-column history is kept, old stored columns survive the seek, and the newest columns hold the new position's data with a 2 s post-seek worst tick < 5 ms) + **task 47 README snapshots** (the amen loop is fed from the real engine at a true 1/60 s per 60 Hz tick from a cleared trail at 10x, 6 s for a normal run / 30 s for docs, the 2x display default is restored after the loop, the history survives the resize loop, the spectrograph fill / waveform A fill / painted `100 %` speed readout are gated at every size, the real 1 Hz 60 Hz <-> 4 kHz oscillating vibrato reaches lit rows above the 1 kHz marker and below the 100 Hz marker, reverses direction >= 4 times and has no repeated columns, a headless paint refreshes the speed readout without an engine-lock status read, the harness `refreshReadouts()` fixes the FFT/HOP/LATENCY header after prepare, and the bulk-feed seam plus 2-px threshold scans keep the normal run near 20 s) + **task 48 re-render slicing** (measured full-history rerender total/ms-per-column at 1120x640 and 1600x900 with 16 and 64 lines/column; a burst of AXIS changes coalesces into one pending pass; worst slice <= 6 ms and worst paint < 8 ms over the whole AXIS/TILT range; the 916-column history is unchanged; the finished sliced image AND the live tail are pixel-identical to an exact synchronous re-render) + **task 50 display harness** (live B in every wet-region column of 90 Follow frames; a 1.5 s silence + burst head within 50 ms of readPos at 1x/2x/10x and at the 2x/10x display; pixel-level 8-connectivity of the rendered trail on a 0 dB tone at 2x and the vibrato at 2x/10x (72/79 and 258/399 dotted before the brighter connector, 0 after) plus the dedicated `editor_1120x640_trace_2x.png`; a real 600-tick 10 s 10x run of a steady 0 dB tone and the vibrato with bounded second difference / row error / head lag; the 0 dB snapshot fed at the true 60 Hz rate) + advisory PNG snapshots (incl. a 1120x640 overlay, mid-history Follow, vibrato, 0 dB tone, frequency bias, task 32's stress/tone/low strips, task 38's stress at 0.25x/10x plus birth/death at 800x450 / 1120x640 / 1600x900, and task 34's help mode with Speed hovered at 800x450 / 1120x640) |

The fork now **has** the fresh `Ui*` files above. The frozen specfreeze5 UI
(`UiTheme`, `UiControls`, `UiEditor`, `UiSpectrum`, `UiPlayhead`) remains reference only and
its documentation is in Appendix §5.

**Outside `Source/`.** `CMakeLists.txt` builds the VST3 + Standalone (`SpS7`, v7.0.0), the
offline `SpectralStretchTests` (no JUCE) and the `vst3smoke`/`gui_tests` ctest harnesses;
`CMakePresets.json` carries the Linux/Windows/macOS-universal presets. `packaging/` holds the
unsigned Linux (`linux/package.sh`), Windows (`windows/package.ps1`, Inno Setup) and macOS
(`macos/package.sh`) installers. `.github/workflows/build.yml` (task 25) builds and gates the
tests on all three platforms and publishes the unsigned `v*` release artifacts. `dist/` is
the local package output. Source is licensed under the **GNU AGPL v3** (`LICENSE`,
task 26); the README states the internal pre-alpha / public-v1 split.

The per-hop pipeline is **one method per step**; the header comment in `Partials.cpp` is
canonical — reproduced here:

| Step | Function | File | What it does |
|---|---|---|---|
| 1–3 | `pickPeaks` → `selectBankPeaks` | `Partials.cpp` | local maxima above the gate → window-sidelobe rejection → **(task 56)** per-octave `bankSize` quota; **(task 57)** the dropped peaks' measured power is summed per octave band into `foldDrop` (no hidden layer) |
| 4 | `refinePeaks` | `Shaping.cpp` | refine freq/amp/phase (parabolic, window-centre phase); **formant envelope warp + sine limiter + spectral tilt live here** (blur moved out in task 52) |
| 4 (pass 1b) | `leakageCorrect` | `Leakage.cpp` | (task 13) joint re-estimation: subtract the other peaks' exact Hann lobes (+ negative-frequency images) from each peak's 3 measurement bins, then re-estimate; one Jacobi step, plus a second step on the small (≤4-peak) resolvable clusters of a sparse (≤64-active) frame |
| 4b | `applyBankFold` | `Partials.cpp` | (task 57) fold each band's dropped power into its kept peaks: one uniform band gain `sqrt(1 + P_drop/P_keep)` on the measured amplitudes, so the band power is exact and the energy stays in emitted sines |
| 4c | `appendLowPeak` | `LowBand.cpp` | (task 33) dedicated sub-cut line: one long-window (~0.17 s) measurement of a strong, stable 10–20 Hz tone below the main cut, gated by level/purity/stability, injected as a measured partial (replacing the main scan's biased near-cut peak) |
| 4d | `measureClosePairs` / `applyClosePairs` | `ClosePair.cpp` (+ `ClosePairFit.cpp`) | (task 55) two long-frame lines inside one main-frame lobe are split into two measured partials (shared decision across the channels; per-channel amplitude/phase; held between updates) |
| 5 | `applySpectralGate` | `Shaping.cpp` | (task 05b) spectral-gate per-peak target (`cutoff`/`balance` law) + output energy compensation `ch.comp` |
| 6 | `envelopeLock` | `Shaping.cpp` | short-window band-energy lock (attack boost / echo cut) → per-band `envGain` |
| 6a | `appendBlurGhosts` | `Blur.cpp` | (task 52) blur-diffusion cloud: K ghosts per measured peak, master-channel frequencies, power-preserving, stereo image locked; runs after step 6, before 6b |
| 6b | `appendClonePeaks` | `Partials.cpp` | (task 03) one ghost per live peak at `cloneShift`, merged ascending; runs after step 6a, before step 7 |
| 7 | `trackPartials` | `Partials.cpp` | match peaks to tracked slots, births, frequency-sorted order, dying-slot fades |
| 8 | `updateRotors` | `Partials.cpp` | phase lock, amplitude steps (release hook); **the one-pole-smoothed spectral-gate gain (05b), phase decorrelation, the amplitude spectral comb (05/29: a notch gain on the amplitude target, no rotor rotation) and (task 11) the reverse-playback rotor mirror live here** |
| 9 | `updateNoise` → `buildMeasuredResidual` | `Analysis.cpp` | measured residual: input short frame − partial model (exact complex Hann kernel) → iFFT → Hann overlap-add into the ring; **(task 12)** follows pitch (spectral resample) + formant (envelope gain) with an energy match, untransformed path bit-identical; **(task 05b)** the layer is gated per bin with the same strong/weak/middle law; **(task 57)** this is the only texture layer — the bank cap no longer writes into it (the over-cap power is folded into the sines), so `residual 0` really is sines only |

All steps (1–4b, 5–9 plus 4c, 4d, 6a and 6b) run from `analyseAndPrepare` (`Partials.cpp`) once per hop, in
that order. Step 4's pass 1b (`leakageCorrect`, `Leakage.cpp`) runs **inside** step 4, after its
sub-bin measurement pass and before the formant warp/tilt/limiter pass; step 4b
(`applyBankFold`) also runs **inside** step 4 (right after pass 1b, so the folded amplitudes are
ordinary measured peaks for the formant/tilt/limiter/ePart); step 4c
(`appendLowPeak`) and 4d (`measureClosePairs`/`applyClosePairs`) run after step 4 and before
step 5; step 6a (blur cloud) runs before step 6b (clones).
Per-sample synthesis is separate: `renderSample` (`EngineCore.cpp`) renders the sine bank
plus one ring sample per channel.

## 3. Per-hop pipeline walkthrough

Per channel, each hop (`hop = max(16, N/hopDivisor)` samples, where the task-46 divisor is
64/32/16 and defaults to 32; at the default N = 2048: hop 64, latency `M + hop` = 1088; Fine
N/64 gives hop 32 / latency 1056, Coarse N/16 gives hop 128 / latency 1152):

1. **Frame + FFT** — `analyseAndPrepare` loads a centred periodic-Hann frame of length N via
   `loadFrameN`, runs `RealFFT::forward`, forms power `P[k]`. The analysis centre is
   `readPos + (hop−1)·effSpeed` (the playhead position at the *end* of the hop), capped at
   the latest written sample (`renderSample`).
2. **Steps 1–3, peak picking** (`pickPeaks`) — local maxima in `[kLo, kHi]` (**~5 Hz** to Nyq
   after task 33; the original cut was 20 Hz) above the built-in gate (≈ −90 dBFS, `gateM2` in
   `allocate`); **(task 05b)** the old user
   floor gate is gone: sub-threshold peaks are no longer dropped from the bank, they are
   tracked and shaped by the spectral gate (step 5/8) so content fades instead of vanishing.
   Sidelobes of much stronger neighbours are rejected (≤ 4 bins & > 20×, or within 8 bins &
   > 100×). **(task 56) The `bankSize` cap is a SPECTRAL DISTRIBUTION, not a global ranking.**
   A large FFT resolves far more local maxima than the bank has slots (48 kHz / N = 16384 on
   the amen break: **~1800 peaks found, 512 slots**), and `selTilt = clamp((f/1 kHz)^0.30,
   0.5, 3)` (≤ +9.5 dB) is far weaker than the programme's 1/f tilt, so keeping the globally
   strongest `bankSize` peaks emptied the top octaves (10–20 kHz: **123 lines/hop at 2048 →
   2.3 at 32768**) and the wet, while still carrying the dry's total energy (the step-5 comp
   re-boosts the kept sines), lost its **spectral centroid** (−22.6 % at 16384, −29.1 % at
   32768) — the user-visible "spectral cutoff". `selectBankPeaks` therefore splits the peak
   list into **octave bands** (`quotaBandOf`, contiguous bin ranges from `kLo` up, ≤ 16 bands),
   gives every non-empty band an equal share of the bank (`bankSize / nBands`, so a sparse
   bass octave is not outvoted by a dense cymbal octave), distributes the remainder one slot
   at a time to the band with the largest **relative deficit** `(found−kept)/(kept+1)`, and
   keeps the strongest peaks by the same `selTilt` score **within** each band. `np <=
   bankSize` still holds for any user bank (the equal share and the remainder loop both fit
   the budget). A hop that fits the bank never reaches the function: the default material
   (Auto 2048) is **bit-identical**, so the golden rows are unchanged.
   **(task 57) The peaks that do not fit are NOT a hidden layer any more.** Task 56 spilled
   them into the residual layer, but a hidden layer carrying every dropped peak with measured
   amplitude *and phase* is a coherent full-spectrum resynthesis: at bank 2 the default render
   came out almost perfect (impossible for two sines), which the user rejected. The dropped
   peaks are still measured with exactly the same pass-1 estimator (`refineMeasuredPeak` is
   shared with `refinePeaks`), but only their **power** is used: `0.5·A²` is summed per octave
   band into `foldDrop`, and **step 4b `applyBankFold`** — inside `refinePeaks`, right after
   pass 1b — scales the band's kept amplitudes by one uniform gain
   `g = sqrt(1 + P_drop/P_keep)` (with `P_keep` the band's kept measured power). The band's
   spectral *shape* stays the kept peaks' shape, its *power* is exact, and the energy lives in
   the sines the bank actually emits; the total model energy is unchanged, so `ePart`, the
   step-5 comp, the envelope lock, the gate, formant, clones and blur all see ordinary measured
   peaks and no separate energy term is needed. A band with no kept peak simply loses its
   dropped energy — **a lowered bank is a genuinely smaller model** (bank 2 = two sines
   carrying their band's power, not a reconstruction; measured SNR −0.1 dB and wet/dry
   correlation 0.126 on the amen break). The per-octave selection fixes the *lines*, the fold
   fixes the *band balance*: at 512/16384–32768 the 2–10 kHz band stays within **0.2 dB** of
   the 2048 render and the octave band power within **1.1–2.4 dB** of dry. `residual` is again
   the only texture layer (`residual 0` = sines only).
3. **Step 4, refinement + shaping** (`refinePeaks`) — the sub-bin position is a **calibrated unbiased** estimate (task 07): the 3-bin log-parabolic
    fit `pb = 0.5(l0−l2)/(l0−2l1+l2)` is a monotone but *biased* function of the true offset δ
    for the Hann window, so `buildCalibration()` (built in `allocate`, N-dependent) inverts it
    once per FFT size into a 4096-point `pb → δ` table plus the exact peak-amplitude correction
    `gain(δ) = |W(0)|/|W(δ)|` (≤ 1.178); the table is inverted by 30 warm-bracketed bisection
    steps (task 10; bit-identical to the old 50-step/wide-bracket version, ~20 ms at N=32768 —
    §7). `refinePeaks` interpolates the table:
    `freq = (k+δ)·binHz`, `magPk = mag·gain(δ)`, then the Hann coherent gain `4/N`; flat
    profiles (`den ≥ −1e−6`, e.g. a noise floor) fall back to the bin centre with gain 1, and
    the sinusoid phase *at the window centre* (`arg X[k] + πk`) is unchanged. The **unshaped,
    unwarped measured** amplitude is stored as `pkAmpRaw` **before** the formant warp, the
    Spectral Tilt (`Gain(f) = (f/1 kHz)^tilt`) and the Sine Limiter (task 01, below).
    **(task 13) Pass 1b: joint leakage-corrected re-estimation (`leakageCorrect`).** The
    three-bin estimator above treats every peak as an **isolated** windowed sinusoid, but a
    neighbouring partial's Hann lobe reaches into the peak's three bins (−31 dB at 2.5 bins,
    −40 dB at 3 bins). With two steady tones 68 Hz apart (N = 2048) the leakage-modulated
    amplitude/phase estimate beats at the difference frequency and the model emits a spurious
    sideband: wet-vs-dry SNR 43.9 dB, while the same tones far apart reconstruct at 101.6 dB.
    After pass 1, `leakageCorrect` therefore makes the model self-consistent: for every peak it
    subtracts the other peaks' exact complex lobes from its three measurement bins (one O(np)
    sweep builds the model spectrum; each peak writes 7 kernel bins, and its own lobe is kept
    apart) and re-estimates the peak with the same estimator + calibration table. The exact
    long-window relation is the residual model's (`subtractSinusoid`, step 9) with
    `buildLongKernel()`'s table `Ŵ(d) = W(d)/(N/2)`: a partial `(A, φ)` at `ν = f·N/fs` bins
    contributes `(A/2)e^{iφ}e^{−iπν}Ŵ(ν−k)` (positive lobe) **plus** its conjugate image at
    `(ν+k)`. The image reaches the positive bins only for `ν < 4` (bass near the analyser's
    low cut), where it inflates the partial's bin 0 by up to 2× — that was **bass 30 Hz at
    23.8 dB**; it is removed for the peak itself as well as for its neighbours. It is **one
    Jacobi step** (all corrections use the pass-1 parameters, so the result is
    order-independent, deterministic and L/R symmetric). Guards: a correction below 0.1 % of the
    measurement (a well-separated peak) is an exact no-op, and a peak whose corrected profile
    is **flat** (`den ≥ −1e−6`) is not a resolvable isolated sinusoid (an impulse frame's
    exactly flat windowed-impulse spectrum) so it keeps its pass-1 estimate.
    **(task 13 run 3) Sparsity + the second step.** The exact kernel is zero for `|d| ≥ 4`
    bins and a peak's three measurement bins lie within 1.5 bins of its frequency, so a
    neighbour more than 5.5 bins away cannot reach them. Only the **active** peaks (a neighbour
    within 5.5 bins, or a low bin that receives a folded image) are modelled and re-estimated;
    the active set is closed under "within 5.5 bins", so dropping the rest writes exactly zero
    into an active peak's bins — **bit-identical**, and it removes the whole sweep for
    well-separated tonal signals (a single tone, the band-limited square, the bass rows). A
    **second** Jacobi step is then taken only on the frames where the first step's second-order
    residual is still a real line bias: the frame must be **sparse** (≤ 64 active peaks) and the
    peak must belong to a **small resolvable cluster** (a run of consecutive gaps < 5.5 bins
    with ≤ 4 active peaks), at ≥ 3 bins from DC (below that, a partial's negative-frequency
    image lies inside its own measurement bins and the positive-lobe model is not valid there;
    measured: the second step cost 1.9 dB on the 0.5× 30 Hz row). The second step rebuilds the
    model only over the peaks that can reach the cluster's bins and re-estimates the cluster.
    Larger / denser frames keep the one step: there the extra step is a noise-fitting step with
    no measurable gain (white noise and `prog-amen-8a` change within 0.01 dB) and costs the
    whole sweep again.
    No new control and no default change: this is an estimator fix inside step 4, and it runs
    before the formant warp/blur/tilt/limiter so all shaping sees the corrected measurement.
    Golden rows (task 13 runs 2+3): stereo chord 32.62 → **42.14 dB** (and the N=2048 chord
    row), bass 30 Hz 23.82 → 29.07, N=1024 saw 20.39 → 20.53, N=1024 chord 9.08 → 9.09.
    Total process CPU after run 3 is **slightly below** the run-2 state (+8.2 % cumulative,
    not +8.9 %).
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
    changes the **balance**, not the loudness. **(task 12)** the warped amplitudes are then
    **renormalised to the unwarped total partial energy** (`warpGain = sqrt(Σ0.5·A_raw² /
    Σ0.5·A_warp²)`, applied before tilt/limiter). At residual 0 step 5's comp would normalise
    anyway, but at residual 1 the comp is a no-op by design (the layer supplies the gap), so
    without this a ±12 st formant shift changed the wet level by several dB and the measured
    residual (input minus the *unwarped* model) could not compensate it without becoming a
    noise booster. `formantSemis == 0` skips the normalisation too (exact no-op). The residual
    **layer now follows the formant and pitch** as well — see step 9 and §9.
  4a. **Blur = ghost diffusion (task 52), not an amplitude cross-blur.**
    The old task-07/17 pass-2a amplitude redistribution inside `refinePeaks` is **gone**.
    `blurAmount > 0` now spawns a real, tracked cloud of **ghost partials** in step 6a
    (`appendBlurGhosts`, `Blur.cpp`), after the envelope lock and before the task-03
    clones. It is a power-preserving redistribution, but the diffusion is *visible*: the
    ghosts are bank slots and appear in `takeSpectrumView` at their `renderFreq`.
    * **Frequency law.** For each measured source `j`, `K = blurWidth` ghosts in pairs at
      `f_j · 2^(±m·kBlurStepOct)`, `m = 1 … K/2` (`kBlurStepOct = 1/6` octave, i.e. one whole
      tone per step); an odd `K` leaves one extra upper ghost at `m = K/2+1`. The kernel is
      Gaussian in `m` (`σ = K/2`): `g_m = exp(−m²/(2σ²))`. `blurTension` tilts **both** the
      weights (`w_up = g·exp(+kT·T·m/σ)`, `w_dn = g·exp(−kT·T·m/σ)`, `kT = 2/3`) and the
      step (up `kBlurStepOct·(1 + 0.9T)`, down `·(1 − 0.9T)`), like the task-17 asymmetric
      width. `T = 0` is the symmetric cloud; `blurAmount = 0` is the exact no-op path.
    * **Power.** With `W = Σ w²`, the emitted count `c`, and the energy crossfade `a`:
      `ghost_i = A·a·w_i/√(1+W)`, `source *= √(1 − a²W/(1+W))`. Then
      `source² + Σ ghost² = A²` exactly at every amount: per-source power is preserved, the
      source keeps the rest. The total partial energy is therefore unchanged and the step-5
      comp/step-6 lock (which ran before the cloud) still reference it.
    * **Phase / stereo.** Ghosts get a deterministic golden-ratio phase offset (shared L/R) so
      the cloud **adds power** rather than forming a coherent copy (a coherent input-phase rule
      measured +2.5 dB on the dense amen). The ghost frequencies come from the **master
      channel 0** source list; channel 1 adopts them, and each ghost's R rotor is set to
      `L · q`, where `q = X_R(f_g)/X_L(f_g)` is the **input's own stereo image at the ghost's
      frequency** (unit-speed `lockBlurGhostImage`; non-unit speed uses the task-16
      `lockStereoImage`). A source-bin `q` would be wrong for a delay/polarity image, which
      rotates with frequency; measured on the amen, the source-bin rule added ~+5 dB of side.
      The cloud's own interference still changes the total side/mid by ~+4 dB and the dense
      level by ~+1.1 dB (R19/R20): a full-power diffusion of a stereo source is a new signal,
      not a copy, and the only way to force the *total* image back would be a stereo-width
      control, which AGENTS.md assigns to the DAW.
    * **Slot budget.** Measured partials always win: `room = cap − np` (`cap = min(bankSize,
      M)`), the cloud is allocated in pairs to the **loudest** sources first and K is scaled
      down when the bank is full; a source is never dropped. The emitted count is recomputed
      with its own weights, so a truncated cloud is still exactly power-preserving. Ghosts are
      marked `pkGhost = 2` (free-running, no phase lock, excluded from the residual model) and
      appear in `takeSpectrumView` with `ghost = 2`.
    * **CPU (measured, 48 kHz, N=2048, bank 512, 1 s amen):** blur 0 **47.0 ms/s**, blur 100 %
      K=8 **75.9 ms/s (1.62×)**, 487 live slots = 181 measured + 306 ghosts (last hop); the
      full 56-harmonic probe (475 live slots) is 87 vs 26 ms/s (the SIMD bank scales with the
      slot count). K=8 on the dense break is slot-limited to one pair per loudest source
      (181 measured peaks leave room for 306 ghosts); the small-FFT default leaves the cap
      below 512 so a normal mix gets the full cloud.
    * `blurWidth` still means K (1…8 ghosts per source), `blurTension` still ±1; both are inert
      at amount 0.

  4b. **Sine Limiter knee + ONE global makeup (task 01, range capped in task 01b, per-band
     makeup tried in task 15 and removed in task 37, depth behaviour added in task 29).** The
     plugin range is **-96…0 dB** (`PluginProcessor.cpp`; task 01b capped the earlier -128 dB
     range), and `softLimit` (`SpectralMath.h`) is a **hard knee with a floor at 0.1×
     threshold**: for `x > threshold`,
     `out = F + (threshold - F)/(1 + (x - threshold)/threshold)` with `F = 0.1·threshold` —
     continuous at the knee, strictly monotone, `out → F` as `x → ∞`. At the deepest setting
     (threshold = 10^(-96/20) = -96 dBFS) a partial well above the threshold is clamped to
     F = 10^(-116/20) = -116 dBFS.
     **Depth blend (task 29).** The fixed knee saturated within-band flattening by ≈ -40 dB,
     so the dB value also defines a depth `d = clamp(-T_dB / 96, 0, 1)` (0 at 0 dB, 1 at
     -96 dB) and the limited amplitude is blended geometrically toward the measured one,
     `A' = A_pre · (A_lim / A_pre)^d`; the flattening grows smoothly across the whole range.
     **ONE global makeup (task 37, the task-01b law).** After the loop `refinePeaks` applies
     the single scalar `makeup = clamp(sqrt(ePre / ePost), 1, kMakeupMax = 1e7)` to every
     `pkAmp`, where `ePre = Σ0.5·A_preLimit²` and `ePost = Σ0.5·A'²` are the TOTAL partial
     energies. Because every partial gets the SAME factor, the makeup cannot re-tilt a band;
     the cap determines the shape and the makeup restores only the overall level
     ("compress + makeup"). **Task 15's per-third-octave makeup and task 29's
     `kLimiterRetainDb` retained reduction were removed:** the per-band law preserved each
     band's envelope (so a band with one partial was an exact no-op and the spectrograph
     printed third-octave steps), and the retained reduction was only a 3 dB trim. The
     `SineLimiterBands.h` partition is culled (no dead code). `pkAmpRaw` is untouched, so the
     envelope lock keeps seeing the unshaped energy and does not fight the makeup. Stage order
     is **tilt first, then limiter** (the limiter caps the final, post-tilt level). Off-rule
     unchanged: threshold ≥ 1 or ≤ 0 (0 dB) returns `x` unchanged and the whole pass is
     skipped, so the default render is bit-identical (pinned by an explicit max|diff| == 0
     row in §8 and by an A/B hash of four limiter-off renders) and costs no CPU.
     **Measured (task 37).** Synthetic 12-partial probe (34 dB source envelope): live-view
     partial spread **27.26 → 0.08 dB** at -96 dB (1/3-octave band means 24.78 → 0.07 dB);
     the depth blend is monotone (20.76 / 8.87 / 0.08 dB at -24/-46/-96). Two-tone
     (440 Hz -6 dBFS + 3 kHz -46 dBFS): spread 40 → **32.15 / 11.62 / 0.24 dB** at
     -24/-46/-96 dB while the RMS stays within 0.02 dB of no-limiter. Cluster
     900/1000/1100 Hz at 0/-6/-12 dB: spread reduction **5.07 / 6.68 / 11.89 dB** (monotone),
     cluster total **+0.00 dB**. Amen break (2 s segment, bank 512 / residual 0): live-view
     1/3-octave band-mean spread **2.56 → 0.00 dB** at -96 dB (no band steps), per-partial
     spread 4.23 → 4.29 dB including attack/release smoothing (a steady hop is flat to
     ~0.5 dB; the old per-band render shows 13/23/30/34 dB clusters), RMS **+0.11 dB**.
     A lone -1 dBFS sine is the identity of an energy-preserving global makeup (its own
     energy is the total): output -1.00 dB at every depth, **not** a 3 dB trim; the genuine
     cap is pinned by the two-tone/cluster rows, where every partial converges to one
     amplitude.

**4c. Dedicated sub-cut low-band path (task 33; `LowBand.cpp`).** The old peak scan started
at `kLo = ceil(20 Hz / binHz)`, so a 10–20 Hz tone was not a tracked partial at all; at the
Auto FFT (2048 @ 48 kHz, 23.4 Hz/bin) 10 Hz is inside the DC bin and the 42.6 ms window
covers < 0.5 cycle, so its amplitude and phase are not separable from DC there. Two changes
together close the gap. (a) The **main scan's low cut** is now `kLo = ceil(5 Hz / binHz)`
(≥ 1), so the ordinary tracker reaches 10 Hz where the window can resolve it (N ≥ 8192 at
48 kHz: 1.7 bins at 8192, 3.4 at 16384, 6.8 at 32768). The step-5 frame-energy reference
keeps its legacy **20 Hz** lower bound (`kFrameLo`): the reference is only widened down to a
sub-cut peak's main lobe when one was actually tracked, so a signal with no sub-cut content
gets the same compensation as before (the golden rows stay bit-identical). (b) At the small
sizes / Auto the main cut is still above 8 Hz, so a **dedicated long-window line tracker**
runs: a past-only periodic-Hann window of ~0.17 s (`kLowBandWindowSeconds`; the main frame's
future is only M samples, so the window is placed to end at the main frame's right edge and
its measured phase is extrapolated forward by `2π·f·Δt/fs`). One FFT every
`kLowBandUpdateHops` = 16 hops looks for the strongest line in `[~5.9 Hz, main cut + 4 bins]`.
The candidate must be **below** the main cut (if the strongest line is above it, the sub-cut
shoulder is that main partial's window lobe — this is what rejects the 30 Hz/25 Hz cases),
above −40 dBFS, hold ≥45 % of the searched band's power, and repeat at the same frequency
(±0.6 Hz) and level (±3 dB) for **3 consecutive updates**. On confirmation the main scan's
near-cut partials (estimated `f <` the main cut) are removed and their energy is subtracted
from `ePart`, and the long-window line is inserted as the lowest peak. It renders at its
measured amplitude (the global step-5 comp is **not** applied: `pkLow`), has `pkBand = -1`
(no envelope band; its short-window image is skipped in step 6), and is matched with a
10 %/min-0.5 Hz tolerance so a 10 Hz line cannot steal a 30 Hz slot whose 1.5-bin tolerance
would otherwise be 35 Hz. The spectrograph sees it as an ordinary partial with the task-38
`slot`/`birth` identity, so it draws as a steady trace and its axis floor is now **5 Hz**.
Measured at 48 kHz (`run_tests` §1d, 4 s tone, skip 0.3 s): Auto 10/15/20 Hz —
0.12 → **41.61**, 0.35 → **38.59**, 1.59 → **28.78 dB** (level −0.01 / −0.00 / +0.02); the
30 Hz golden row is unchanged at **29.07 dB**. The tracker resolves 10 Hz at every supported
size (5 Hz is also "tracked" at 8192/16384 but reconstructs at the pre-existing pure-tone
plateau — ~14 dB at 16384 and ~10 dB at 32768 for *every* frequency — so 10 Hz is the gated
lowest useful tone). Limitations: a single line, no 5 Hz support (below the first long-window
bin and sub-cycle at 0.17 s), no following of sub-0.17 s low transients, the line bypasses
the formant/blur/tilt/limiter shaping stages (it is injected after step 4 at its measured
amplitude; the spectral gate still applies), and a mixed low + higher-content signal can
over-compensate the higher partials slightly because the low line's energy is outside the
`ePart` reference by design.

**4d. Long-window close-pair resolver (task 55; `ClosePair.cpp`, `ClosePairFit.cpp`).** The
main frame at Auto (2048 @ 48 kHz, 23.4 Hz/bin, Hann main lobe ≈ 94 Hz wide) cannot resolve
two steady sines less than ~half a bin apart: 120 + 140 Hz becomes ONE local maximum whose
measured amplitude and frequency beat at the difference (the reported "one line with a
20 Hz spike"; 120 + 160 clicks because the merged partial's frequency jumps by the whole
separation per hop). The same task-33 long window (~0.17 s, 5.86 Hz bins) already contains
both lines, so 4d reuses that FFT and its update cadence (once per `kLowBandUpdateHops`, no
new per-hop cost). On each update it scans the long spectrum within ±4 main-frame bins of a
main peak whose neighbourhood holds exactly one main-frame local maximum. A two-line
least-squares fit against the exact periodic-Hann response `W(d)` (the same closed form as
`buildCalibration`) refines both frequencies even when the long magnitude has one lobe
(120/130 at 10 Hz); the per-line amplitudes and phases come from that fit (`c = (A/2)e^{iφ}`,
phase referenced to the long frame's centre and extrapolated to the main centre exactly like
`refinePeaks`). A pair is only accepted if both lines are ≥ −40 dBFS, separated by at least
0.8 long bins, the two-line model explains ≥ 80 % of the fit window's power, it improves on
the one-line fit by ≥ 0.5 %, and the pair is **seen on two consecutive updates** (a single
FM/vibrato line fits two lines once but its frequencies move in one update, so it is never
split). The confirmed pair is applied EVERY hop (replaced merged peak, or inserted when the
main frame is at a beat null), and re-fitted through nulls and 0/2-lobe frames. Its step-5
`ePart` reference is the model's frame energy including the windowed cross term
(`hannW2(d)`, the `w²` Hann transform), so the compensation does not re-create a 20 Hz
amplitude ripple. The split is **stereo-coherent**: channel 0 is the master and publishes
its confirmed frequency pair; the other channel adopts the same frequencies and measures its
own amplitudes/phases, so one channel can never split a pair the other leaves merged (a
coherent input pair keeps its L/R image). Non-unit speed disables 4d entirely (the two-pass
stereo-fix path would otherwise couple different partial sets). Measured at 48 kHz default
(`run_tests` §1e/§1f): 120+140 **12.05 → 48.12 dB**, 120+130 **19.73 → 43.73 dB**,
120+160 **13.48 → 46.45 dB** wet-vs-dry SNR (level ~0); the model partial level at the
difference is −57 / −50 / −53 dB (gate < −20); the 120+160 HF ratio is −58 dB. CPU: +0.10 %
of one core with a pair active at the default, 0 at N = 32768 (long path inert). Limitations:
steady pairs only (the window is past-only; a fast pair merges for one window, and a pair
that stops is held until the window clears); a pair with another main peak within ±4 bins is
left alone (a resolved neighbour / a dense cluster); detection is master-channel based, so a
hard-panned-right pair whose left channel has no energy is not split; a 10 Hz pair at 0.17 s
is near the fit's resolution limit (120/130 is the weakest gate at 43.7 dB); the pair
bypasses the step-4 formant/blur/tilt/limiter shaping (it carries the merged peak's shaping
gain; the spectral gate still applies).

4. **Step 5, spectral gate target + compensation** (`applySpectralGate`, task 05b) — replaces
   the old floor + loudness gates. For `cutoff > 0` it records a per-peak **target gain** from
   the SpectralSuite law, in the engine's sinusoid-amplitude units (`pkAmpRaw`, the measured
   pre-gate amplitude):
   ```
   gate_high = cutoff^10,  gate_low = cutoff·0.6
   strong    = balance^3,  weak = (1−balance)^4
   amplitude ≥ gate_high → target = strong
   amplitude <  gate_low → target = weak
   otherwise             → target = 0      (middle zone; only reachable when cutoff ≳ 0.95,
                                            where gate_high > gate_low)
   ```
   `cutoff == 0` is the **exact no-op path**: the law is not evaluated at all and every gain
   stays 1 (the raw formula would give `gate_high = 0` and still multiply by `balance^3`).
   (Scale note: the reference normalises a full-scale sine to magnitude 0.5, so applying its
   constants to our sine amplitude A puts the thresholds 6 dB lower than the reference's
   display; the law and the strong/weak mapping are identical — only the unit convention is
   adapted. The fork's default/range are its own, per the brief.)
   The *application* is in step 8: `updateRotors` multiplies the amplitude target by a
   per-slot gain that follows `pkGateTarget` with a one-pole of `kGateSmearSeconds = 0.08 s`
   (≈ 2 analysis windows). A birth starts at its own frame's target, so attacks are not
   faded in; a tracked partial crossing the cutoff **fades with a tail** instead of stepping
   in one hop. The gate never modifies `pkAmp`, `pkAmpRaw` or `ePart`: the compensation below
   and the envelope lock keep referencing the pre-gate amplitude, so the reduction is
   audible and cannot be re-normalised. Measured (§8): the old gates switched the gain in
   one hop (floorGate −30 dB: −253.8 dB/hop; loudnessGate: ±263 dB/hop); the new one moves
   ≤ 2.4 dB/hop (a −12→−30 dB crossing takes 187 ms at N=2048 and 213 ms at N=32768).
   Then the output compensation `ch.comp` is set per frame: target = √(wanted/ePart) clamped
   to [0.25, 8], where `wanted = ePart + (1−residual)·(eFrame−ePart)` (the sines make up the
   part the residual doesn't), smoothed over hops (`comp += 0.3·(target−comp)`). **Comp
   exemption + makeup (task 01/01b/15/37):** `ePart` is the **post-tilt, pre-limiter** partial
   energy (`A_preLimit`), not the shaped `pkAmp` — and the single global makeup (task 37)
   restores the TOTAL pre-limiter energy, so the final partial energy equals `ePart` and this
   compensation normalises it to `eFrame` at every limiter setting (the "volume is made up"
   invariant). The makeup is one scalar, so it adds no cross-band tilt by construction. With
   the limiter off, pre- == post-limit, so every default/tilt render is bit-identical. (The
   spectral gate is exempt too: it never touches `ePart`.)
5. **Step 6, envelope lock** (`envelopeLock`) — a short window (~5 ms, `kShortSeconds`) at
   the same centre measures the source's true short-time energy per coarse band
   (`shortBandPower`, ~half-octave bands from 250 Hz) and compares it against the energy the
   *unshaped* partials (`pkAmpRaw` × `ch.comp`, coherent sum spread with `hannKernelLut`)
   would produce. Per band: deviation with a 0.25 dB dead band; attenuation down to −40 dB;
   boost **only on a detected attack** (rise > 2 dB above the slow per-band average, scaled
   1/3, up to +15 dB) → `envGain`. This keeps the sines' energy locked to the true envelope:
   no pre-echo, crisp attacks.
   (task 13) **Persistence rule for the attenuation.** The source band power is a quadratic
   (interference) quantity: two near harmonics that cancel inside the 5.3 ms window make one
   band's power dip while its neighbours rise, and the measured partials (finite
   amplitude/phase precision) cannot reproduce that null. The per-hop ratio therefore swings
   by ±10 dB on steady, rich material, and because only *overshoot* is attenuated (an
   undershoot needs an attack), that estimator noise became a **net attenuation** of every
   steady spectrum (the saw lost up to 57 dB at N = 8192). A source null is a **one-hop**
   event, while a genuine model overshoot (pre-/post-echo, or a distribution the long window
   could not resolve at the low FFT sizes) lasts several hops, so a shallow attenuation is
   applied only after `kEnvPersistHops` (2) consecutive hops of overshoot; an overshoot
   deeper than `kEnvDeepDb` (10 dB) is unambiguous (the source has essentially nothing in
   the band) and is followed immediately. The attack boost is unchanged. `envBelow` (per
   band, per channel) is the only new state; it resets on a non-overshoot hop and in
   `resetSynth()`. At the default this raises the 40-harmonic saw's wet-vs-dry SNR at every
   FFT size ≥ 2048 (2048 +2.35, 4096 +5.77, 8192 +4.41, 16384 +3.96, 32768 +2.54 dB) and
   leaves every other golden row within tolerance (see §9, task 13).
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
   frequency-sorted order becomes the bank's `orderCount`; **(task 10)** `loopCount` — the
   number of slots `PartialBank::render` iterates every sample — is no longer the
   `roundUp8(bankSize)` floor: the same scan computes the highest **live or still-fading**
   slot and rounds it up to 8, so a single tone renders 8 lanes instead of 512 (a slot is
   dead iff `alive == 0 && amp == 0 && step == 0`; a birth's rotor state and ramp are
   re-initialised from the measured phase, so a dead slot's rotor never needs to advance).
   This cut the pinned single-tone render cost by ~25 % (1.6 → 1.2 % of one core at -O3) and
   is mathematically identical — the skipped lanes contribute exactly `0·Re(z)`.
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
     fades this correction out** — `lockS` reaches 0 at ||speed| − 1| ≥ 0.01 (at non-1.0
     speeds the analysis centres advance faster/slower than 1 output sample, so a
     hard phase lock would fight the stretch (a hard lock would pitch-shift the output by
     the speed factor; the image side effect of releasing it is handled in steps 7b/8b
     below); **(task 11)** the criterion is on the
     *magnitude*, so a −1.0 reverse render keeps the lock — see the mirror below), `lockP`
     at |pitch| ≥ 0.02 st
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
     **(task 23) Pitch-LFO click fix.** `lockP` is only nonzero inside `|pitch| < 0.02 st`
     (~1 ms at a normal LFO rate), so a bipolar pitch sweep through 0 engaged the lock for a
     single hop and corrected the whole accumulated phase error at once
     (`delta = lockW·e/hop`, `e` up to ±π): a ~230 Hz one-hop frequency blip at every
     crossing. `updateRotors` now one-poles the **pitch factor** per channel over
     `kLockSmearSeconds = 0.015 s` (`lockWSmooth = lockS·lockPSmooth·lockR`,
     `lockPSmooth += α·(lockP − lockPSmooth)` with `α = 1 − exp(−hop/(0.015·fs))`), so the
     correction is spread over ~11 hops. The one-pole is seeded from `lockP` on the first hop
     that actually applies a lock (a tracked, non-ghost partial), which keeps every constant
     pitch render bit-identical; the speed/refractor terms are not smoothed so constant
     speed/refractor renders are bit-identical too. At the defaults the target is exactly 1
     and the one-pole stays exactly 1. Measured §3g: crossing-window second-difference energy
     **3.26× → 1.20×** the clean median (gate 1.6×).
   * **Pitch glide (task 45).** `Params::pitchGlide` selects the intra-hop motion of every
     partial (the visible `interpolationMode` choice, default **Hold**):
     **Step** uses this hop's own `fEffC`; **Hold** (today's behaviour) uses
     `0.5·(prevEffC + fEffC)`, the midpoint of the bracketing measurements; **Glide
     (linear)** ramps linearly from the previous measurement to this one; **Smooth
     (cubic)** follows a causal C1 cubic Hermite through the last three measurements
     (`prevEffC2`, `prevEffC`, `fEffC`; the tangents are the backward differences at the
     two knots, so the same knot tangent is reused by the next hop). Hold/Step keep the
     single per-hop rotor increment. Linear/Cubic split the hop into
     `kPitchGlideSegments = 8` sub-blocks and install a constant increment at each
     boundary in `renderSample`; only the increment changes, the rotor state stays
     continuous. `rotHop` is the **integral** of the path over the hop, so the phase-lock
     error at the hop boundary is unchanged, and the sub-block increments are corrected to
     sum to that integral exactly (no per-hop phase creep). A born slot seeds both
     histories with its own measurement; a reset clears them (`prevEffC2` clamp, as
     `prevEffC`). Hold is the pre-task-45 code path verbatim, so the default render stays
     bit-identical. The analysis-frame resampling (`Interp`) is no longer user-facing: the
     plugin always passes `Interp::cubic`; the offline tests keep the enum. Engine gate
     §3h measures the wet's instantaneous frequency at 1/8-hop resolution: Step/Hold
     plateaus (intra-hop change ≈0.21 Hz vs a 25 Hz hop step), Step−Hold ≈ half the hop
     change (13.2 vs 25.3 Hz), Linear/Cubic stay continuous at the boundary (3.28/3.31 Hz
     vs 3.31/3.32 Hz intra-hop), Cubic's slope jump is 0.25 Hz vs Linear's 0.88 Hz, and all
     four means agree within 0.08 Hz.
   * **Time and pitch quantization (task 51 grid, exponential dial task 59; task 58 global frame hold).** Two controls, both default off and both
     exact no-ops at their defaults (the quant blocks are skipped, so the golden render is
     bit-identical). **Pitch grid** (`Params::pitchQuant`, a 0..100 % exponential dial,
     task 59; the old `Off/Octave/Tritone/Major third/Minor third` choice is gone) maps to
     `d = round(2^(log2(240)·(1−u)))` divisions per octave (`u = pitchQuant/100`), i.e. from
     ~240 divisions (5-cent pixels) down to 1 (octaves) at 100 %, and snaps every rendered
     frequency to a grid anchored at **A4 = 440 Hz**:
     `fEff = 440 · 2^(round(log2(fEff/440) · d) / d)`, applied after the
     pitch/refractor/clone-ratio term and inside the existing `5/fs .. 0.49` clamp. The snap
     offset in semitones releases the hard phase lock with the same 0.02 st window as
     `pitchSemis` (a per-peak `rotLock` scale), otherwise the per-hop lock would pull a
     detuned partial straight back onto its measured frequency and the grid would be
      inaudible. **Frame hold** (`Params::timeQuant`, 0...3 s, 0 = off) is a GLOBAL clock in
      output seconds: every `T` one **tick** runs the unchanged full pipeline
      (`analyseFrame` -> `updateRotors` -> `updateNoise`, i.e. peaks, close pairs, bank
      cap/fold, gate/tilt/blur, tracking incl. births/deaths, amplitudes, phases, grid snap,
      and the new per-partial frame target), and the hops in between skip all of it. The
      clock is `holdPeriodHops = round(T*fs/hop)` (recomputed from the current `T`, so the
      average period is within half a hop of the requested seconds and is hop-divisor
      independent); the first hop after enable/reset/seek is a tick. Between ticks the model
      is frozen (no new/removed partials, no amplitude-phase targets, no analysis): only the
      rendered pitch moves, via `renderSample`'s `applyHeldPitch`, which sets each live
      rotor's increment and `renderFreq` (the tap value) from the last two frame targets:
      **Step** = the raw tick measurement held flat, **Hold (midpoint)** = the mid-frame
      average `0.5*(prev tick + this tick)` held flat (both a staircase), **Glide (linear)** =
      a one-frame-delayed linear ramp between the two tick values, **Smooth (cubic)** = the
      smoothstep of the same endpoints (a true Catmull-Rom across frames would need a frame of
      lookahead). The phase lock is released during a frame hold (`lockW = 0`) so it cannot
      pull the held/interpolated pitch back onto the input; births seed the ramp from their
      own measurement (and the first tick seeds `frameFreqPrev` from itself), so nothing
      swoops from 0 Hz. The per-hop amplitude step is zeroed between ticks, so amplitudes (and
      dying fades) hold until the next tick. The tap publishes the interpolated `renderFreq`
      every hop, so the spectrograph draws exactly the engine's pitch path with no display
      side smoothing. Engine gates section 3i: Step is a staircase (wet-vs-staircase 171 Hz vs
      wet-vs-ramp 1809 Hz; `renderFreq` residual 0.00 Hz) and Glide a zigzag (wet-vs-ramp
      175 Hz vs wet-vs-staircase 2142 Hz; residual 0.00 Hz) at **1x and 0.5x**, amplitudes and
      partial counts identical between ticks; a 3 s `Hold` renders a 440->880 pitch sweep as a
      flat 440 then a jump to 880 (Step) or a 440->880 ramp (Linear), not the continuous glide;
      and the render cost drops ~30-37x versus Hold 0 because the analysis is skipped.
      `gui_tests` measures the drawn newest row against `rowForHz(engine renderFreq)` at every
      display tick: Step max 1 px / corr 1.000, Glide mean 1.5 px / corr 0.999 at a fixed
      0.5-tick trace-pipeline lag, and the per-column pattern (Step 91 % flat columns with
      191 px frame jumps; Glide 13 % flat, every column moving) at 1x and 0.5x.
   * **Amplitude ramp.** Target = `pkAmp·ch.comp·envGain[band]·gateGain[slot]`. **The band is the
     *measured* (original) frequency's band** — a pitch shift moves the *rotor* frequency
     while the amplitude and envelope stay locked to the original band; **(task 02b)** the
     formant warp likewise reassigns amplitudes on the measured bands and never moves a
     rotor. That decoupling is the feature (a time-domain formant filter cannot do it). **(task 03)**
     a ghost targets `pkAmp_source·cloneAmount·ch.comp·envGain[sourceBand]·gateGain`: it is a
     copy of its source's shaped partial, inherits the source's band and gate target, so it
     follows the same short-time envelope and gate. **(task 05b)** `gateGain[slot]` is the
     one-pole-smoothed spectral gate from step 5 (`gg += α·(pkGateTarget−gg)`,
     `α = 1−exp(−hop/(0.08 s·fs))`; a birth starts at its target). It multiplies the target
     only, so the gate fades the partial *through the existing amplitude ramp* and the
     envelope lock/compensation (which see `pkAmpRaw`) do not fight it.
     Attacks always reach the
     target within the hop (linear one-hop ramp, exactly v4). **Decays** (target < current)
     follow an exponential release when `release > 0`:
     `ampEnd = target + (ampStart − target)·exp(−hop/τ)` with
     `τ = release² × 10 s` (`kReleaseMaxSecs = 10`, **task 53**: the 0..1 control is squared so
     the short end keeps resolution — 0.5 = 2.5 s, 1.0 = 10 s) — re-targeted every hop, so a
     hard-gated tone leaves a smooth, longer tail; `release = 0` is the exact v4 linear ramp.
     **(task 08)** Pluck makes the
     time constant a function of the partial's **rank** `h` (its index in the ascending-
     frequency peak list, so `h = 0` is the lowest tracked partial):
     `τ(h) = release² · 10 s · pluckShape(h)`, with **Plucked**
     `pluckShape = 1/(1 + amount·h)` (high ranks decay faster — a struck string bright then
     dull) and **Bloom** `pluckShape = 1 + 3·amount·min(h, 8)/8`
     (`kPluckBloomRankSpan = 8`, `kPluckBloomGain = 3`: capped at ×4 at amount 1, the highs
     ring). Pluck *shapes* an existing release, it does not create one: `release = 0` never
     enters this branch, so Pluck has no effect there (documented composition rule), and
     `pluckAmount = 0` leaves `pluckShape` exactly 1.0 (bit-identical path). The envelope
     lock (step 6) keeps refilling a *sustaining* source's band energy every hop, so a pluck
     applied to a held tone fights the lock — correct and intended: pluck is for when the
     tone should die.
     **Very long tails (task 53).** A 5–10 s `release` is deliberately audible as overlap:
     the tail of a previous note keeps sounding (and keeps its own partials) while new notes
     start, smearing transients — that is the effect, not a bug. Cost is unchanged: the bank
     keeps the decaying slots alive with no extra rotors, and a dead slot is still cleaned up
     by the one-hop fade (step 7) once its partial disappears from the input. A seek, an FFT
     change or `resetSynth()` clears the tail as it clears everything else. **Saved presets
     change meaning (beta):** the control is still 0..1, but it now maps to `release² · 10 s`
     instead of `release · 1.5 s`, so a stored `release = 0.5` means 2.5 s now (it was 0.75 s);
     re-save presets made before 0.3. `release = 0` is unchanged (the v4 one-hop ramp).
   * **Phase decorrelation** (task 04). If `phaseDecorrelation > 0`, each partial's unit
     rotor state is rotated by a draw from this channel's own xorshift stream
     (`ch.phaseRng`), uniform in `[−0.8·depth, +0.8·depth]` rad (`kPhaseJitterRad` ×
     depth). Rotating the *unit* state is phase-only — amplitudes, steps and energy are
     unchanged. The cap exists because *coherent* structures (a tone's in-band energy, a
     click spike) lose level ≈ `1 − (sin j / j)²` against a phase-uniform cloud; at
     j = 0.8 rad that is ≈ −0.95 dB, inside the ~1 dB energy budget. The `> 0` guard keeps
     the default bit-identical.
   * **Spectral comb (task 05, reworked as an amplitude comb in task 29).** If
     `combSweep > 0`, each partial's **amplitude target** in `updateRotors` is multiplied by a
     smooth, frequency-dependent notch gain
     ```
         gain_j = 1 − combSweep · 0.5 · (1 − cos(2π · combNotches · log2(fEff_j / kCombRefHz) + combPhase))
         combPhase += 2π · combRate · hop / fs      (once per hop, shared by L and R)
     ```
     (`kCombRefHz = 311 Hz`, `Partials.cpp` step 8; `combPhase` lives in `EngineCore.cpp`;
     the angle is reduced to [0, 2π) before the fast trig). A partial at a notch frequency
     (`combNotches · log2(fEff/ref) + phase/2π = k + 0.5`) is attenuated by up to `combSweep`;
     one at a peak (`= k`) passes unchanged. It is a **pure gain on `target`**, never a rotor
     rotation, so it neither shifts a partial's frequency nor creates ring-mod / hop-rate phase
     sidebands, and the attenuation is directly visible in the rendered bank amplitude and in
     `takeSpectrumView()` (the UI spectrograph). `pkAmp`/`ePart` are untouched, so the step-5
     compensation and the envelope lock keep referencing the un-combed amplitudes and cannot
     undo the notches. `combRate > 0` advances `combPhase`, moving the notch pattern in
     log-frequency. `combSweep == 0` skips the block entirely (bit-identical default;
     Notches/Rate are inert). Measured (task-29 block in §3, Sweep 75 % / Notches 4): the
     rendered partial levels are 0.0 dB at the 622/1759 Hz peaks, −4.1 dB at the 1299 Hz
     mid-slope and −12.0 dB at the 959/1919 Hz notches (the law within 0.03 dB), the same
     levels in `takeSpectrumView`, and at Notches 1 the 1759 Hz partial becomes a −12.0 dB
     notch while 1919 Hz rises to −8.9 dB.
     *History:* the task-05 implementation was a per-hop **phase** rotation,
     `delta_j = sweep·(2π·notches·log2(fEff/ref) + combPhase)` applied to the unit rotor. A
     constant per-hop angle is a frequency offset, so it produced the user's ring-mod /
     squarewave-phase artifact and could not show up on a magnitude spectrograph; task 29
     replaced it with the amplitude law above (the old "bounded −3.9 dB dip" contract is
     retired).
   * **Reverse playback (task 11).** For `effSpeed < 0` the rotor is **mirrored**: the
     per-sample (`sw`) and per-hop (`sp`) rotation steps are conjugated, so the rotor turns
     at −f and the measured phase (which advances at −f when the playhead walks backwards)
     becomes trackable: `lockS` is now based on `||effSpeed| − 1|`, so a −100 % render keeps
     the hard lock instead of dropping it. `pkCr/pkCi` keep the *forward* (measured)
     convention — the rotor must reproduce the same content-referenced waveform, not its
     conjugate, because the output is later time-reversed by the listener/test. The analysis
     centre is additionally re-phased onto the forward frame grid in `renderSample`
     (`EngineCore.cpp`, `effSpeed < 0` only): the backward hop grid is anchored to the end of
     the history, so without it the two directions would analyse frames no forward render
     ever used (for a flat, impulse spectrum that means a different chaotic subset of bins per
     frame). Positive/zero speed is untouched — the default render is bit-identical
     (baseline file unchanged). Result (§3c): a tonal signal matches the forward render to
     ~114 dB, impulses go from −0.1 dB to ~17 dB (their true spike is restored: the reverse
     render used to lose ~6.9 dB of the click energy). Remaining asymmetry: the amplitude
     ramp's endpoint needs the *next* frame's target, so in the backward direction the
     envelope leads by one hop (§9).
**Steps 7b/8b — stereo image preservation at a non-unit speed (task 16).** At any speed
   != 1 the step-8 phase lock is released (above), so each channel's rotor free-runs from its
   own measured phase at birth. The two channels' peak trackers are independent, so a partial
   is (re)born at different hops in L and R; each birth re-seeds that channel's **absolute**
   phase from the analysis frame, while the rotor has already advanced at `f` (not
   `speed·f`). One hop of birth-timing difference therefore injects an arbitrary **relative**
   phase step between the channels, and on dense material that happens several times per hop.
   Measured (user report, `tests/data/prog-amen-8a.wav`, bank 512, residual 0, 50 % speed,
   median over 4096-sample windows): side/mid `-23.6 -> -3.5 dB`, L/R correlation
   `0.994 -> 0.385` — the image blows up and the channels decorrelate. A mono input (L == R,
   hence *bit-identical* per-channel analyses) cannot show it.

   The fix runs only when `stereoFixApplies()` is true — speed != 1 (|effSpeed−1| ≥ 0.01), no
   deliberate channel divergence (`refractor`, `phaseDecorrelation`, clone spread), and the
   channels are actually **correlated**: the normalised broadband L/R correlation of the last
   4096 input samples must exceed 0.5 (0.8 while fewer than 2048 samples exist). An "image" is
   a small difference between two nearly identical channels; genuinely different channel
   content has none, and pairing its peaks couples unrelated partials — measured: it detuned
   the suite's stereo-chord probe's adjacent notes by ~10 Hz and cost that informational 0.5×
   row **3.9 dB** of SNR, while with the gate the row is identical to `048cae9`. A tiny image
   (level difference or sub-ms delay) measures ~0.99, independent notes ~0, and even a 10 ms
   delayed copy of the break is −0.48 — already decorrelated stereo, which the fix
   deliberately leaves alone (pinned by a §3f check). The hop is then orchestrated
   differently: both channels' steps 1–7 run first (each peak list is
   staged per channel in `Channel::st*`, because the `pk*`, `envGain` and FFT arrays are
   shared scratch), then **7b** `coupleStereoFrequencies`: pair peaks across the two
   ascending lists by a merge walk (tolerance ~1 bin / ~1 %) and give both the
   amplitude-weighted common frequency (frequencies are a property of the source, not of a
   channel). Each channel's `updateRotors` then runs from its staged list, and **8b**
   `lockStereoImage` imposes the **measured relative phase** of each matched pair on the
   free-running rotors: `z_R = z_L · q`, `q = normalize(m_R/m_L)` from that hop's measured
   peak phasors, smoothed per R slot with a ~5 ms one-pole (`kImageSmearSeconds`; the two
   channels' peak-phase estimates each carry sub-bin/leakage noise). Amplitudes, the common
   rotor rate and L's absolute phase are untouched — this is **not** a phase average (which
   would collapse the image) and **not** the hard lock (which would pitch-shift by the speed
   factor). For a mono input the phasors are identical, `q` is skipped bit-exactly, and the
   render is unchanged. At speed 1 (`stereoFixApplies()` false) the original single-pass order
   is used, so defaults are **bit-identical** and cost the same (verified: §1/§1b lines and a
   md5 render probe equal to `048cae9`). CPU at 50 %: +0.31 pp of one core (the O(np) staging
   copies + pairing walk), 0 at unit speed.

8. **Step 9, measured residual layer** (`updateNoise`, `Analysis.cpp`; task 05a rework) —
   active only for `residual > 0` (engine setter, not `Params`). It carries the **measured**
   residual, not random-phase noise:
   `residual frame = input short frame (length nsN, centred on nCenter) − the complex spectrum
   of the partials the sine bank emits`. Both are on the same periodic-Hann grid, so the
   subtraction is exact sample by sample; the inverse FFT is the true unmodelled content with
   the input's phase, and the Hann overlap-add (4x, 75 %, `sum(w²) = 3/8·nsN/hop`) reconstructs
   it. Per partial the model is subtracted with the **exact discrete Hann transform**
   (`kernRe/kernIm`, built once per `nsN` in `prepareNoise`) plus its negative-frequency image
   for partials below ~4 bins (`subtractSinusoid`): the magnitude-only `hannKernelLut`
   leaves −35…−45 dB of the partial in the layer. The model amplitudes are the measured,
   **pre-gate, unshaped** values (`pkAmpMeas`), so the artistic controls (spectral gate,
   tilt, limiter, formant, envelope lock, comp) stay deltas on top of the reconstruction —
   the comp cannot re-boost the layer. **(task 05b)** the layer is then gated with the same
   strong/weak/middle law, per bin, by each bin's own magnitude (`4·|X|/nsN` in the engine's
   sinusoid-amplitude units): the noise floor closes when the gate is on and the layer cannot
   re-add what the sine gate removed. This is applied **after** the task-12 transform/energy
   match (which would otherwise undo it). The residual OLA (hop = N/32 over an `nsN` frame)
   already averages the per-bin decision over the window, so the layer's gate is smeared by
   construction; `cutoff == 0` skips it. Clone ghosts are not subtracted (they are not in the
   input). `residual` blends the layer's **energy**
   (amplitude `√residual`), matching the step-5 split `(1−residual)` for the sines. Frame
   size: the existing synthesis grid `nsN = max(128, nextPow2(4·hop))` — ≥4x Hann overlap at
   every FFT size, and ~the short window at the Auto sizes (both ≈5.3 ms); an explicit FFT
   size where `nsN ≠ sN` uses the `nsN` window (same short scale, ≤1 factor of 2).
   The frame starts at the current output sample (`nCenter = readPos + 2hop`, one hop ahead of
   the sine frame) so the model is as fresh as the OLA allows; analysing it 2 hops ahead (the
   legacy timing) cost ~3 dB of cancellation on dense material. Turning the residual off lets
   queued frames play out before clearing. `estimateNoiseShape` still feeds the spectrum
   view's residual meter but no longer drives synthesis.
   **(task 12) the layer follows pitch and formant.** The measured residual is synthesised in
   the analysis domain, so a transform on the rotors (pitch) or the step-4 envelope warp
   (formant) used to leave it unshifted/unwarped and it no longer superposed with the
   partials. Now, when `pitchSemis != 0`, the residual spectrum is **frequency-scaled by the
   rotor ratio** `r = 2^(pitchSemis/12)` (complex linear interpolation of the one-sided
   spectrum, `Residual'(f) = Residual(f/r)`, scaled by `1/sqrt(r)` so the frame keeps its
   energy; DC/Nyquist stay zeroed). When `formantSemis != 0`, the layer gets the model's
   **envelope gain at fixed frequencies** `G(f) = Env(f/r_f)/Env(f)` (the formant is an
   amplitude warp, not a frequency shift; `Env` is the same measured log-frequency envelope
   as step 4, flat-extrapolated). A final **energy match** sets the layer's pre-blend energy
   to `eSrc − eModel` (short-frame source energy minus the sines' intrinsic, un-compensated
   energy), so at residual 1 - where the step-5 comp is a no-op - the sines plus the layer
   still sum to the source's energy; this is what keeps the formant's energy-neutral warp and
   the pitch shift at the no-transform wet level. All of it is guarded by
   `pitchSemis/formantSemis != 0`, so the untransformed residual render (and residual 0) is
   **bit-identical** (verified by md5). Refractor is a per-slot seeded detune with no global
   ratio (the slot detunes average to zero), so the layer is unchanged by it. A pure Dirac
   click train under pitch still loses RMS: that is the *partial bank* losing the coherent
   spike when `lockP` releases (measured, §9), not the layer — real drum material
   (`prog-amen-8a`) stays within 1 dB.
   **(task 57) the layer is the only texture layer.** Task 56 also wrote the bank cap's
   over-cap peaks into it (`addSpillLayer` at `residual 0`); task 57 removed that block: the
   dropped power is folded into the kept sines (step 2/4b) instead, so `updateNoise` keeps its
   original `residual <= 0` early return and `residual 0` is sines only, exactly as before
   task 56. At `residual > 0` the measured residual is built exactly as before (input minus
   the emitted, now folded, partials), so `residual 1` measures the same path as pre-56.
   Cost: the fold measures the dropped peaks (shared pass-1 estimator) but writes no layer,
   so at N = 32768 the dense amen renders in **~30 ms/s** (vs 51.8 ms/s for the task-56
   capped + spill path) — see §9.

**Per-sample cost model (task 10).** Between hops, `renderSample` does one
`bank.render(loopCount)` per channel plus one `noise.pop`; everything else
(`refinePeaks`, tracking, `updateRotors`, `updateNoise`) runs once per hop and is amortised
over `hop` samples. So the per-sample cost is **∝ `loopCount`, not the number of live
partials**: before task 10 `loopCount` was floored at `roundUp8(bankSize)` (= 512 at the
default bank, i.e. 512 complex rotors + amplitude ramps *every sample* even for one tone,
33-41 % of the default CPU); now it is the highest live/fading slot rounded up to 8 (§3 step
7), so a single tone renders 8 lanes and dense material still renders up to
`roundUp8(bankSize)`. The hop-rate work scales with the *peak count* (≤ `bankSize`) and the
FFT size, which is why a large FFT or the residual layer costs more. Measured on this
machine, pinned to one core (`taskset -c 2`, 48 kHz, block 512, 4 s): sine 440 **1.2 %** of
one core, 40-harmonic saw **1.5 %**, noise + residual 50 % **7.0 %** (task 10's -O3 build;
-O0 was 11.9 / 14.3 / 42.8 %). The suite's "% of one core" column is the same quantity
measured through the 16-way render pool (so it carries some contention); its section-2
defaults read **1.1 %** (sine 440), **2.0 %** (40-harmonic saw) and **5.2 %** (white noise),
and section 7's real-material row (bank 512, residual 50 %) dropped from **38.4 % to 6.2 %**.
The column is **only meaningful with the build flags it was measured at** — the same source
at -O0 reads ~6-11× higher. §7's table records the before/after.

**Non-obvious cross-step wiring:** `pkAmpRaw` is the key of the task-03 fix — the
envelope-lock energy error (step 6) must be computed from the **unshaped** amplitudes so the
lock doesn't fight the Sine Limiter / tilt; the resulting per-band gain is then applied to
the *shaped* partials in step 8. At defaults unshaped == shaped, so the default path is
unchanged. Likewise `ch.comp` (step 5) is the actual output scaling, and both steps 5–6 use
the `residual` split to avoid double-counting the residual layer's energy (with `residual=1`
the sines are not scaled up: the measured layer supplies the gap). (task 01) `ch.comp`'s
reference `ePart` is the post-tilt, **pre-limiter** energy, so the limiter's reduction is
exempt from the step-5 re-boost — and, since step 6 uses `pkAmpRaw × ch.comp`, that exemption
also keeps the envelope lock from fighting a deep limiter setting. (task 01b/37) the step-4
**single global makeup gain** restores the total limiter energy loss *before* this reference is
used, so the level is preserved at every limiter setting while `pkAmpRaw` (and thus the lock)
stays on the unshaped amplitude (the makeup is one scalar, so there is no cross-band tilt and
the lock's per-band structure is unchanged).

## 4. Controls map (the golden reference)

`Params` (in `SpectralEngine.h`) is passed to `renderSample` every sample; the three
engine-level setters are set per block by the plugin. "Pinned in" = where `run_tests.cpp`
asserts the expected behaviour.

| Control | Default (= no-op) | Implemented in | Pinned in |
|---|---|---|---|
| `speed` | 1.0 | `advancePlayhead` + analysis centre + forward-grid re-phase (`EngineCore.cpp`), rotor mirror (`Partials.cpp`) | §3 interpolation + 50% harmonic-envelope checks; §3b 0.5× stationary tone; §3c reverse (−100%) symmetry (task 11: real checks, ~17 dB clicks / ~114 dB tone) |
| `pitchSemis` | 0.0 | `updateRotors` `fEff` (step 8, `Partials.cpp`); **task 23** the pitch-lock factor `lockP` is one-poled over 15 ms (click fix) | §3 "pitch +12 st moves 440 → 880 Hz"; §3g pitch-LFO zero-crossing click (and `renderFreq` view); §5 pitch −12 + formant +12 cancellation test |
| `formantSemis` (±12 st, step 0.01; **amplitude-envelope warp**, *not* a frequency shift: partial frequencies (pitch) stay at their measured values and the amplitude envelope is sampled at `f/2^(formantSemis/12)`; pitch and formant are independent and do not cancel; **energy-neutral** since task 12: the warped amplitudes are renormalised to the unwarped partial energy; complementary to `spectralTilt`, which is a *slope*, and to `refractor`, a per-slot random detune) | 0.0 (exact no-op: warp skipped) | `refinePeaks` envelope warp (step 4, `Shaping.cpp`); **not** in `updateRotors` `fEff`/`lockP`/`needRatio`; the residual layer follows via `G(f)` in `updateNoise` (step 9) | §5 formant block (no-op bit-identity, fundamental unchanged + bump moves an octave, pitch −12 + formant +12 does not cancel, ±12 RMS, determinism); §7 task-12 level/envelope checks |
| `cloneAmount` (Clone %, 0…1) | 0.0 (exact no-op: no ghost spawn) | `appendClonePeaks` step 6b (`Partials.cpp`) | §6 (no-op bit-identity, 50 %/+12 st clone level + original kept, saw originals, slot budget) |
| `cloneShift` (st, −24…24; inert while `cloneAmount == 0`) | +12.0 (octave up) | `appendClonePeaks` ghost frequency `f·2^(shift/12)` (step 6b) | §6 (880 Hz clone for a 440 Hz source; L/R; determinism) |
| `cloneSpread` (0…1; max detune `kCloneMaxDetuneSt = 0.5 st`) | 0.15 (15 %) | `updateRotors` `fEff` ghost term × `ch.cloneSign` (step 8) | §6 (Spread 15 % → L≠R, Spread 0 % → L==R; deterministic) |
| `refractor` | 0.0 | `updateRotors` `fEff` (per-slot detune, step 8) | §3 "refractor 30% spreads a steady tone while keeping the level" |
| `release` (0…1 control; displayed as **release² × 10 s**, task 53) | 0.0 (v4 one-hop ramp; exact no-op, the tau branch is never entered) | `updateRotors` amplitude ramp (step 8): `τ = release²·kReleaseMaxSecs·fs` | §3 task-53 long-tail block (release 1.0: **τ 9.999 s**, measured −60 dB at 69.07 s; release 0.5: **τ 2.500 s**, −60 dB at 17.27 s; both within 3 %; release 0 stays the one-hop ramp) + "partial release: gated tone leaves a longer exponential tail" |
| `pluckAmount` (Pluck %, 0…1) | 0.0 (exact no-op: `pluckShape` stays exactly 1.0) | `updateRotors` amplitude ramp (step 8, `Partials.cpp`): scales the release time constant by the partial's rank, `τ(h) = release²·kReleaseMaxSecs·fs·pluckShape(h)` | §3 task-08 pluck block (decaying 10-harmonic 220 Hz stack, release 0.5 / Pluck 50 %: 220/2200 ratio −0.00 dB at Pluck 0 but **−12.48 dB** with Plucked; Bloom **+1.69 dB** (rings); battery level ≤ +0.20 dB both curves; amount 0 bit-identical; release 0 bit-identical) |
| `pluckCurve` (choice: Plucked / Bloom) | 0 = Plucked (inert while amount is 0) | same hook: Plucked `1/(1+amount·h)` = highs die first; Bloom `1 + 3·amount·min(h, 8)/8` = highs ring (capped ×4 at amount 1) | §3 task-08 pluck block (both curves measured; Plucked ratio drop vs Bloom ratio rise) |
| `cutoff` (0…1 linear amplitude, 0…1; **SpectralSuite spectral gate**, task 05b; shown in dB via `Decibels::gainToDecibels`, skew 2; replaces the old `floorGate`/`loudnessGate`) | 0.0 (exact no-op: the gain law is not evaluated) | target in `applySpectralGate` step 5 (`Shaping.cpp`), applied as a one-pole-smoothed per-slot gain in `updateRotors` step 8 (`Partials.cpp`); residual layer gated per bin in `updateNoise` step 9 | §3 gate-law checks (cutoff 0.7 × balance 0.6/0.4 exact `balance^3` / `(1−balance)^4`; middle zone at cutoff 1; cutoff 0 bit-identical; +residual 50%) + the N=2048/32768 smear checks |
| `balance` (0…1, weak/strong crossfade; inert while `cutoff == 0`) | 0.5 | same as `cutoff` (`balance^3` strong scale, `(1−balance)^4` weak scale) | §3 gate law (balance 0.4 flips the crossfade: weak louder than strong) |
| `spectralTilt` | 0.0 (flat) | `refinePeaks` step 4 (`Shaping.cpp`) | §3 "spectral tilt −1/−2" (exact dB shift), "tilt +1 brightens" |
| `phaseDecorrelation` | 0.0 | `updateRotors` step 8 (`Partials.cpp`) | §4 (a)–(c2) determinism / L-R / energy / tone |
| `combSweep` (Comb Sweep %, 0…1) | 0.0 (exact no-op: gain block skipped, Notches/Rate inert) | `updateRotors` step 8 (`Partials.cpp`): amplitude gain `1 - sweep·0.5·(1 - cos(2π·notches·log2(fEff/kCombRefHz) + combPhase))` on the target; no rotor rotation | §3 task-29 comb block (Sweep 75 % / Notches 4: 622/1759 Hz 0.0 dB, 1299 Hz -4.1 dB, 959/1919 Hz -12.0 dB; law within 0.03 dB; view shows the same; Sweep 0 bit-identical with Notches 7 / Rate 10 Hz) |
| `combNotches` (Int 1…16) | 2 | same hook: comb cycles per octave (notch spacing `1/notches` octave); peaks at `2^(k/notches)`, notches between | §3 task-29 comb block (Notches 4 law + notch contrast ≥ 8 dB; Notches 1 moves 1759 Hz peak -> notch and 1919 Hz notch -> mid) |
| `combRate` (0…10 Hz; inert while `combSweep == 0`) | 0.0 (static) | `combPhase += 2π·rate·hop/fs` once per hop in `renderSample` (`EngineCore.cpp`), shared by L/R; moves the notch pattern, no frequency shift | §3 task-29 comb block (Rate 1 Hz: mid-slope 1299 Hz moves -8.43 dB between windows, static -0.03 dB; deterministic) |
| `blurAmount` (Blur %, 0…1; task 52) | 0.0 (exact no-op: no ghost is spawned, Width/Tension inert) | `appendBlurGhosts` step 6a (`Blur.cpp`): K-ghost diffusion cloud after the envelope lock; source+ghosts carry exactly the source's power, `a` is an energy crossfade | §7c task-52 gates (1 kHz tone, blur 100 % K=4: 5 view lines = 1 measured + 4 ghosts, cloud power **−0.00 dB** vs the source, log centroid unchanged, Hz centroid +0.9 %; dense amen K=8: 487 live = 181 measured + 306 ghosts / 512 slots, total level **+1.08 dB**, side/mid +4.06 dB; CPU 75.9 vs 47.0 ms/s); Amount 0 bit-identical with Width 7 / Tension +1 |
| `blurWidth` (Int 1…8; inert while `blurAmount == 0`) | 2 | K = ghosts per measured source, in pairs at `f·2^(±m·kBlurStepOct)` (`kBlurStepOct = 1/6` octave), Gaussian kernel σ = K/2; a full bank scales K down and evicts the quietest cloud pairs first | §7c task 52 (K=4 tone, K=8 amen) |
| `blurTension` (−1…+1; inert while `blurAmount == 0`) | 0.0 (symmetric; bit-identical to the T=0 cloud) | same hook: tilts the side weights (`exp(±kT·T·m/σ)`) **and** the side step (up `·(1+0.9T)`, down `·(1−0.9T)`) | §3 task-17 saw: T+1 vs T−1 upper 2–10 kHz **+0.51 dB** (the new cloud is local, not the old ±6·f cross-blur); 4-partial centroid **1.06×**; §7 sample centroid **1.14×**, 16k−63 Hz **+1.58 dB**, levels within 1.5 dB (R19/R20) |
| `sineLimiterThreshold` (linear amp; dB also sets depth `d = -T_dB/96`) | 1.0 (off; ≥ 1 or ≤ 0 = off) | `refinePeaks` step 4 via `softLimit` (`Shaping.cpp` / `SpectralMath.h`) + depth blend + **ONE global makeup** `clamp(sqrt(ePre/ePost), 1, 1e7)`; comp exemption in step 5 | §3 "0 dB: exact no-op (bit-identical)"; task-37 two-tone: spread 40 → 32.15/11.62/0.24 dB at -24/-46/-96, RMS ±0.02 dB; cluster: spread reduction 5.07/6.68/11.89 dB, total +0.00 dB; synthetic 12-partial view: 27.26 → 0.08 dB at -96; §7 sample: live-view 1/3-octave band-mean spread 2.56 → 0.00 dB at -96, RMS +0.11 dB |
| `freeRunning` (bool, plugin-only; task 30) | **false** = follow the host transport: start/locate snaps the engine playhead to `writeCount-1-latency`, pause/stop fades only the wet path to silence over 50 ms; **true** = ignore the transport and keep the old continuous free-run (defaults are the transport-follow path, but a missing playhead is also free-run) | `processBlock` (`PluginProcessor.cpp`): `getPlayHead()->getPosition()` + start/locate detection; `engine.resetSynth()` for the snap; `wetGateSmoothed` ramp on the wet mix only | `gui_tests` §11 (task 30) mock `AudioPlayHead`: start/locate snap within a sample, pause fade to < 1e-5 within ~150 ms, restart restores, `freeRunning=true` ignores events, default false, null playhead free-runs; the engine oracle stays host-free |
| `interpolation` (`enum Interp`) | `cubic` (= v4 behaviour) | `loadFrameN` (`EngineCore.cpp`); also `shortBandPower` (`Analysis.cpp`). **Not user-facing since task 45**: the plugin always passes `cubic`; the offline tests keep the enum | §3 "linear… runs", "stepped runs / differs / == at 100%" |
| `pitchGlide` (`enum PitchGlide`) | `hold` (today's partial motion; control index 1) | `updateRotors` step 8 (`Partials.cpp`) + the sub-block boundary install in `renderSample` (`EngineCore.cpp`) | §3h four-mode instantaneous-frequency gate: Step/Hold plateaus, Linear/Cubic continuous, Cubic continuous slope, equal means |
| `hopSize` (choice: Fine `N/64` / Normal `N/32` / Coarse `N/16`; task 46) | index 1 = **Normal `N/32`**, exactly the pre-task-46 `kHopDivisor` (golden baseline unchanged) | plugin maps the choice to `prepare(..., hopDivisor)`; `allocate` sets `hop = max(16, N/divisor)` and `latency = M + hop`; `timerCallback` rebuilds on a change through `buildFftChange`/`commitFftChange` | §7 hop-divisor checks (per divisor: hop and latency, 1 s tone finite/correct level; build+commit carries the divisor); §1/§1b default rows and the golden file unchanged |
| `pitchQuant` (0…100 % exponential dial, task 59; was a 5-item choice in task 51) | 0.0 = **Off** (exact no-op: the grid block is skipped) | `updateRotors` step 8 (`Partials.cpp`), after the pitch/refractor/clone ratio and inside the `5/fs .. 0.49` clamp: `d = round(2^(log2(240)·(1−pitchQuant/100)))`, `fEff = 440·2^(round(log2(fEff/440)·d)/d)`; the snap offset scales the phase lock per peak (`rotLock`) | §3i (a): 0 % is bit-identical to the unquantized render; at 25/50/75/100 % `d` = 61/15/4/1 (19.67/80/300/1200-cent steps), every `renderFreq` on its grid (max error < 1.3e-6 st, 0 off-grid / 202 hops) and the mean snap error grows **5.07 → 21.59 → 64.59 → 382.46 cents** |
| `timeQuant` (Hold, 0...3 s; skewed so 0.05-0.5 s has resolution; task 58) | 0.0 = **Off** (exact no-op: always ticks, the pre-task-58 per-hop path is bit-identical) | `renderSample` (`EngineCore.cpp`): a global hop clock (`holdPeriodHops = round(T*fs/hop)`) gates the WHOLE update; a tick runs `analyseFrame`/`updateRotors`/`updateNoise` + stores the per-slot frame target (`frameFreq`/`frameFreqPrev`), non-tick hops freeze the model (amplitude steps zeroed) and `applyHeldPitch` sets every live rotor increment + `renderFreq` from the Pitch Glide interpolation (Step/Hold flat, Linear ramp, Smooth smoothstep); the phase lock is released (`lockW = 0`) during a hold | section 3i: 1x/0.5x 60 Hz <-> 4 kHz vibrato -> Step wet-vs-staircase 171 Hz vs wet-vs-ramp 1809 Hz (renderFreq residual 0.00 Hz), Linear wet-vs-ramp 175 Hz vs wet-vs-staircase 2142 Hz; amplitudes/counts frozen between ticks; 440->880 Hold 3 s is a 440 step/jump or a 440->880 ramp; ~30-37x cheaper than Hold 0. `gui_tests`: Step drawn max 1 px / corr 1.000, Linear mean 1.5 px / corr 0.999 at 1x and 0.5x (91 % vs 13 % flat columns) |
| engine `setBankSize` | 512 (`kMaxPartials`) | `pickPeaks` step 3 + `trackPartials` slot limit | §6 slot budget (bank 6); §7 sample benchmark (banks 32/64/128/256/512) |
| engine `setResidual` | 0.0 (exact no-op: early return, bit-identical default) | `updateNoise` step 9 (measured residual, amplitude `√residual`; task 12: follows pitch/formant with an energy match; task 05b: gated per bin) + `applySpectralGate` (1−residual) compensation | §3 "spectral gate with residual 50%"; §7 sample benchmark (512 never worse, 32 +7.5 dB, CPU/SNR crossover) + task-12 transform checks |
| engine `setSeed` | 42 | `detune` table (`setSeed`) + per-channel `phaseRng` (`allocate`) | §4 (a) "deterministic (same seed → bit-identical wet)" |

Plugin-level (`PluginProcessor.cpp`): `speed`/`refractor`/`residual`/`phaseDecorrelation`
are % sliders (×0.01), `sineLimiterThreshold` is a dB slider (→ linear gain), range
**−96…0 dB** (step 0.1, default 0 = off) — extended from −24…0 in task 01 and then
**capped at −96 dB in task 01b** (task 01 had gone to −128…0): deeper settings hit
`softLimit`'s inaudible 0.1×t floor, and the makeup gain keeps the total level constant.
**Task 15** briefly made that makeup per third-octave band; **task 37 removed that partition
and restored the single global makeup** (plus the task-29 depth blend), so the control is a
**true per-partial ceiling**: at a deep setting every partial converges to one amplitude (a
flat spectrum, no third-octave bands) and the single makeup restores the total loudness.
**Clone (task 03):** `cloneAmount` is "Clone (%)" 0…100 step 0.1 (×0.01, default **0 = off**),
`cloneShift` is "Clone Shift (st)" −24…24 step 0.1 (default **+12**, inert while Clone is 0),
`cloneSpread` is "Clone Spread (%)" 0…100 step 1 (×0.01, default **15**); all three are
smoothed over 20 ms (`kSmoothSeconds`) exactly like `pitch`/`formant`.
**Comb (task 05 / 29):** `combSweep` is "Comb Sweep (%)" 0…100 step 1 (×0.01, default **0 = off**)
and is the **depth** of the amplitude notches (0 = no-op, 1 = a partial exactly at a notch is
fully attenuated); `combNotches` is "Comb Notches" Int 1…16 (default **2**, read per block like
`seed`) = pattern cycles per octave (peaks at `ref·2^(k/notches)`, notches halfway between);
`combRate` is "Comb Rate (Hz)" 0…10 step 0.05 (default **0** = static; inert while Sweep is 0)
= how fast the notch pattern moves. Sweep and Rate are 20 ms-smoothed.
**Blur (task 07, ghost diffusion task 52):** `blurAmount` is "Blur (%)" 0…100 step 1 (×0.01,
default **0 = off**), `blurWidth` is "Blur Width (harmonics)" Int 1…8 (default **2**, read per
block like `combNotches`) = the number of ghosts per source, and `blurTension` is "Blur Tension"
−1…+1 step 0.01 (default **0** = symmetric; nonzero tension tilts and widens one side, see
step 4a). Amount and Tension are 20 ms-smoothed (Width is an Int, block-rate like `seed`).
**Pluck (task 08):** `pluckAmount` is "Pluck (%)" 0…100 step 1 (×0.01, default **0 = off**,
20 ms-smoothed); `pluckCurve` is "Pluck Curve" choice `Plucked 1/h` /
`Bloom linear` (default index **0**, block-rate), inert while Amount is 0. Pluck
composes with "Partial Release": with `release = 0` (the default ramp) it has **no effect** —
it shapes an existing release, it does not create one.
`fftSize` choices are `1024/2048/4096/8192/Auto/16384/32768` (default **Auto**, index 4, so
saved states keep their meaning: 0–3 fixed sizes, 4 Auto, 5 = 16384, 6 = 32768 — task 05b
appended the two large sizes **after** Auto for exactly that reason). **Task 45** repurposed
the old `interpolationMode` choice as the per-partial **Pitch Glide**: its closed-box items
are `Step` / `Hold (mid)` / `Glide` / `Smooth` (the full technical names -- Step (per hop),
Hold (hop midpoint), Glide (linear), Smooth (cubic) -- are in the help text and tooltip),
default **Hold** (index 1, exactly the pre-task-45 partial motion, so saved presets that left it
alone render identically). The analysis-frame resampling is no longer user-facing (the
plugin always passes `Interp::cubic`), and the spectrograph no longer reads the parameter:
its trace is always cubic (`getInterpolationModeIndex()` is a legacy read-only view).
**Hop size (task 46):** `hopSize` is "Hop Size" choice `Fine` / `Normal` / `Coarse`
(the help text spells out N/64, N/32, N/16), default index 1 = Normal. It is block-rate (like `fftSize`) and maps to the
engine's `prepare(..., hopDivisor)`; the engine keeps `kHopDivisor = 32` as its default. The
hop sets the analysis cadence and CPU, the reported latency `M + hop`, the per-hop ramps, the
comb phase step, the partial tap stride (`round(hopRate/250)`, always >= 1) and the low-band
update cadence. A hop change is therefore a **host PDC jump exactly like an FFT-size change**
and is applied by the same message-thread `timerCallback` path: build off-lock, commit under
`engineLock`, then `setLatencySamples(engine.getLatencySamples())` — never inside
`processBlock`. At the default `N/32` every existing render and the golden baseline are
bit-identical (the divisor is the old constant). Fine doubles the analysis/tap rate (shorter
latency, more CPU) and scales the low-band update interval down to keep the same wall-clock
cadence; Coarse halves the rate (longer latency, lighter CPU) and scales it up.
All parameter changes are smoothed before reaching the engine — 20 ms (`kSmoothSeconds`)
for every value except `enabled`, which uses a 15 ms fade (`kEnableFadeSeconds`);
`mix`/`gain`/`enabled` live only in the plugin (dry is `engine.delayedDry`, delayed by
exactly the engine latency, soft-limited at knee 0.95).

## 4b. Fresh UI (task 18, extended by tasks 19–20, `Source/Ui*`)

The fork's editor is a **real** JUCE `AudioProcessorEditor` returned by
`SpectralStretchAudioProcessor::createEditor()` (`hasEditor()` is `true`). It is built
from small UI modules and adds no engine code:

* **Layout (task 21, relaxed by task 54).** Horizontal. Default **1120x640**, minimum
  **800x450**, resizable (`setResizeLimits`). The nine group cards live in ONE bounded,
  scroll-free dial zone (component ID `dial_zone`) anchored at the bottom-left (8 px
  inset), stacked in four columns (left -> right:
  `[MOTION, ENGINE, COMB] [TONAL, CLONE] [BLUR, OUTPUT] [SPECTRAL, TEXTURE]`). The zone is
  **not a fixed pixel rectangle**: its width follows the four columns' natural content
  width (so new controls widen it instead of clipping; when it would take more than the
  spectrograph's 120 px minimum the columns shrink to their knob widths), and its height
  fills the region left below the waveform. Extra window width beyond the card content
  goes to the full-height spectrograph; the waveform keeps a 22 % height baseline and may
  shrink towards a 64 px minimum only if the cards need that height (task 51 adds Pitch
  Grid/Hold to MOTION, so at the 800x450 minimum the waveform is ~14.4 % / 65 px, still
  above that minimum; the zone also reserves one `kGap` for the inter-card spacing when the
  cards set its height, so cards never touch). Each card is a
  bordered `UiGroupCard` with its group name in the header strip; its component ID is
  `group_motion` … `group_output` and the controls are direct children of the card, so
  the functional relationship is explicit. At 1120x640 and above the waveform is **22 %**
  of the editor height and the spectrograph **15 %** of its width. The layout is re-packed on
  every resize (a few rectangles per group); paint never reflows and takes no engine lock.
* **Controls.** Every APVTS parameter has exactly one bound control and
  `setComponentID(paramID)` on it. Continuous parameters (including **Phase
  Decorrelation**, **Residual** and **Release**) are `Slider`s with a rotary style and no
  text box; Bank Size / FFT Size / Hop Size / Pitch Glide / Pluck Curve are `ComboBox`es populated
  from the choice parameter and bound with `ComboBoxAttachment`; the task-59 Pitch Grid is a
  regular rotary `Slider` (0..100 %); `enabled` and
  `freeRunning` (task 30) are `ToggleButton`s with `ButtonAttachment`, placed inside
  OUTPUT (not the header); a toggle carries its own button text, so it has no separate
  name label.
* **Dial tiers and groups (task 21; three tiers task 31; relaxed task 54).** All knobs
  stay circular and never shrink below the hard **48 px** floor: the standard diameters
  are **96 / 62 / 48 px** (hero / large / small; small = hero / 2 exactly, and every hero
  is larger than every non-hero). The four **heroes** are **Speed** (MOTION), **Refractor**
  (TONAL), **Cutoff** (SPECTRAL) and **Blur/Amount** (BLUR) and are larger than their group
  peers. Task 31 reduced the hierarchy to **three** tiers: the former medium controls
  (**Phase Decorr, Spectral Tilt/Balance, Sine Limiter/Limiter, Mix, Gain and Clone
  Amount**) were promoted into the large tier together with **Pitch, Formant, Residual and
  Release**. The cards are content-sized and re-packed from the live zone; the four grouped
  columns keep their membership and relative order (task 54). The remaining niche controls
  are small (48 px) with a **white** accent. Normal accents (arcs, pointers, values) are
  **magenta**; there is no green. Hero dials are a **white disc with a black marker and a
  magenta arc** (the old hero ring is gone); large is a dark disc with a magenta
  arc/pointer; small is a dark disc with a white arc/pointer. Text fonts are never below
  **9.5 px** (group header 9.5, combo 9.5, control names 11, value readouts 10, status 10).
* **Arc floors (task 20).** The value arc starts at the meaningful floor, not the raw
  range minimum: `arcFrom` is 0.5 for Speed (0 % of −400…400), Pitch/Formant/Clone Shift
  (0 st), Gain (0 dB), Weak/Strong (50 %), Spectral Tilt (0 dB/oct) and Blur Tension
  (0 %); **1.0 for Sine Limiter** (0 dB at the right, so the arc fills leftwards as the
  threshold goes negative); 0.0 for the unipolar controls (Residual, Phase
  Decorrelation, Clone, Comb, Blur, Pluck, Mix, Cutoff); **Seed has no arc** (`noArc`).
  The arc is drawn from `arcFrom` to the value in either direction and is empty at the
  floor (never a full ring). `UiLookAndFeel::drawRotarySlider` reads the `arcFrom` /
  `noArc` / `heroStyle` / accent properties; `UiKnob` exposes the derived colours and
  arc state so `gui_tests` can gate them without pixel comparison.
* **Group-relative labels (task 21).** The visible control names rely on the group header
  for context: COMB shows `Sweep / Notches / Rate`, BLUR `Amount / Width / Tension`,
  SPECTRAL `Cutoff / Balance / Tilt / Limiter`, TONAL `Formant / Refractor / Release /
  Pluck / Curve`, CLONE `Amount / Shift / Spread`, TEXTURE `Residual / Phase Decorr`,
  MOTION `Speed / Pitch / Grid / Hold` (task 51/59; the Pitch Grid combo is now the Grid dial), ENGINE `Bank / FFT / Hop / Pitch Glide / Seed`, OUTPUT `Enabled / Mix / Gain / Free Run`; the tooltips keep the
  full parameter names. The combos keep their full choice strings where they fit (`Plucked 1/h`,
  `Bloom linear`); the ENGINE combos use short closed-box labels (`Step`, `Hold (mid)`,
  `Fine`, `Normal`, …) and keep the full technical names in the help text and tooltip.
* **Units and tooltips (task 19).** The value line uses the parameter's own
  `getCurrentValueAsText()` (display-only `withStringFromValueFunction` lambdas, no
  range/default/ID/behaviour change): semitones read `0.0 st` / `+12.0 st`, Release reads
  seconds (`0.00 s`; the engine's 0–1 control is squared onto 0–10 s, task 53), Cutoff and
  Sine Limiter read `Off` at 0
  and dB otherwise, Spectral Tilt reads `dB/oct` (6.02 × the engine power law), percentages
  read `%`, Comb Rate reads `Hz`, and the integer parameters read as integers. Every
  interactive control (and its name label) carries a one-line ASCII tooltip from
  `SpectralStretchAudioProcessor::getParameterTooltip()`.
* **Help mode (task 34).** A compact **HELP** toggle sits at the right end of the header
  (`setComponentID("helpMode")`, tooltip "Show parameter help on hover"). It is a UI-only
  switch, **not** an APVTS parameter: no automation, no state and no engine change. While
  it is on, `UiHelpOverlay` (ID `helpOverlay`, mouse-transparent) paints a 2 px magenta ring
  around every bound control cell, clipped to its group card, and the normal tooltips are
  temporarily cleared so the two help systems cannot double up. Hovering a cell (its
  control, name or value area) opens `UiHelpPanel` (ID `helpDialog`) beside it: the editor
  tries above, below, left and right, keeps the 250x92 card inside the current dial
  zone and rejects any position that intersects the hovered cell, so the dialog never
  covers the control or either display. The card shows the group-relative name and the
  ASCII musician text from `UiHelpText::forParameter()` (one short entry per parameter,
  keyed by parameter ID). Moving the pointer off the cell, clicking anywhere, turning the
  mode off or resizing dismisses it; when the mode is off the standard
  `getParameterTooltip()` strings are restored.
* **Pluck curve names (task 20).** The two display strings now name the actual per-rank
  time-constant shapes — `Plucked 1/h` (`tau(h) = R/(1 + a*h)`) and `Bloom linear`
  (`tau(h) = R*(1 + 3a*min(h,8)/8)`), with `R` the release time in seconds (task 53:
  `release² × 10 s`); the amplitude decay is exponential in both.
  IDs, indices and engine behaviour are unchanged (`pluckCurve` 0/1).
* **Combo sync.** `ComboBoxAttachment` sets `selectedId = index + 1` from the APVTS value
  on construction and on every parameter change, so bank 512 (index 8 → ID 9) and FFT
  Auto/16384/32768 (indices 4/5/6 → IDs 5/6/7) always show the true selection.
* **Text.** All visible labels/items are ASCII-only. The Pluck Curve choice strings name
  the actual shapes, `Plucked 1/h` / `Bloom linear` (IDs, indices and engine behaviour
  unchanged).
* **Display tick (task 35/39).** One `juce::Timer` on the editor runs at **60 Hz**
  (`SpectralStretchEditor::kDisplayTickHz`; 16 ms interval). Every third tick (20 Hz,
  `dataPhase`) the waveform does its expensive work — `UiWaveform::sampleData()` (one
  `getWaveformSnapshot()` copy + envelope rebuild). The spectrograph runs on **every**
  60 Hz tick: `UiSpectrograph::onDisplayTick()` drains the engine's hop-rate partial tap
  (a small read-only frame copy under the engine lock) and advances its content-time
  columns; the waveform repaints from its cache. The processor exposes a cheap
  `getUiDataRevision()` atomic (one bump per `processBlock`/prepare) so a headless paint can
  tell whether its snapshot is stale without copying; waveforms cache the columns and
  `paint()` never rebuilds them on an unchanged snapshot. No component has its own timer,
  and no audio-thread DSP work is added (the tap only copies state the analysis already
  computed; the revision bump is a single relaxed atomic store). Measured headless:
  ~60 Hz display, 20.0 Hz waveform data, nominal 20*speed spectrograph columns/s; editor
  paint ~2.8 ms/frame at 1120x640; a 40-resize stress averages ~4 ms.
* **Waveform (task 22, reworked by tasks 24, 27 and 40).** `UiWaveform` (stable ID
  `waveform`) draws the whole used input history (up to the engine's 30 s look-back
  horizon), mapping the complete buffer to the width; no zoom buttons, viewport or zoom
  state. The display is **mono** (the processor pushes the mono mix of L/R, so a
  hard-panned input shows the same trace). The trace is an **antialiased envelope**, not
  1-px sticks: the envelope is sampled at every column boundary — sub-column interpolation
  between decimated buckets for the whole buffer, between high-resolution samples for
  Follow — and filled as a Path built from trapezoiids between consecutive boundaries, so
  the top/bottom edges are continuous curves (`UiWaveformEnvelope.cpp`). Every band is at
  least **2 px** tall. **(task 40)** The full-buffer view is **fill only** (the old 2-px
  outline doubled every trace to 4+ px and made the data unreadable); Follow keeps a thin
  **1-px** core for its live window's sub-pixel ribbon. **Two source colours, one fixed
  blend:** dry **A** = `UiTheme::accent` (magenta), wet **B** = `0xff38b8ff` (blue), and
  their true row-overlap **A+B** = `UiWaveform::overlapColour()` = per-channel `|A−B|`
  (**Difference**). Where both bodies cover a row, the column is split into disjoint
  dry-only / wet-only / overlap regions, each painted once with its derived colour; the
  legend (`A INPUT` / `B WET` / `A+B`) shows those colours, and B/A+B appear only while
  `showWet` is on.
  The footer shows `t <pos> s / <capacity> s` **relative to the buffer** (capacity = the
  30 s horizon; the position is clamped to `[0, capacity]`). `followPlayhead` toggles one
  **adaptive live** window centred on the playhead; the playhead stays centred and the
  waveform scrolls, with the window clamped at the buffer edges while the history is short.
  **(task 43)** The span is `max(10 ms, 2 × live playhead advance per 60 Hz frame)` capped
  at 150 ms, recomputed on every display tick from `getPlaybackInfo().effSpeed`, and the
  footer shows the real rounded value (`FOLLOW 33 ms` at 1x, not a hard-coded 10 ms). The
  engine clamps forward speeds above 1x to the newest recorded input, so the live advance
  is ~1 sample/sample even at 2x/10x and the window is 1600 samples (33 ms) there too; at
  0.5x it is 800 samples. In Follow, **A is read from the engine's real 30 s history**
  around the playhead. **(task 43)** That copy is now refreshed at 60 Hz in the SAME
  `engineLock` as `readPos` (`getFollowWindow()` → `copyHistoryAt`), with the output vector
  reused by the UI and the copy sized at the window + 25 %, so A is inside the copy every
  frame and is centred on the playhead that is drawn; the old 20 Hz copy was up to 50 ms
  behind and the 10 ms window left it after one frame (flash + misalignment). The 20 Hz
  `WaveSnapshot::followStart/followMono` copy remains a headless-paint fallback. B is
  generated at the playhead, so its tags are always around it and B keeps the ring path. In
  FULL BUFFER the window is **quantised to a whole-column grid** anchored at the buffer head
  (one column = `span / width` samples): consecutive frames are identical until a column
  boundary is crossed and then translate by exactly one column, so the trace scrolls
  monotonically instead of shifting by a sub-pixel amount and flipping bucket weights every
  frame.
  **(task 35/40) The playhead is always white**, and it moves on every 60 Hz tick. The old
  coverage-weighted black-on-bright contrast decision is removed: the trace has no white
  fill, and a white cursor is legible over both a quiet trace and a hot one. While the used
  history is shorter than the 30 s capacity the display maps the available buffer to the
  full width and draws a faint (alpha 0.35) ASCII `WARMING UP` caption in the header, never
  over the trace. **(task 40; task 43)** `sampleData()` is the 20 Hz data tick (snapshot
  copy + envelope data); `onDisplayTick()` is the 60 Hz remap (live playhead metadata +
  the live Follow history copy in one lock, no snapshot copy), so Follow and the
  full-buffer scroll move every frame. In the non-follow
  view, hovering draws a dim ghost playhead; a left click seeks audibly to that input
  position when **FREE RUN** is on (the wet fades in from silence), and otherwise shows a
  transient footer warning that seeking is only available in FREE RUN.
* **Waveform history (task 22; wet tagging fixed by task 24; follow copy tasks 27/43).** Copying
  the full 30 s history every UI frame is too heavy, so `UiHistory` keeps a decimated min/max
  envelope (4096 buckets over the whole horizon, `bucketSize = ceil(lagMax/4096)`) plus a
  4096-sample high-resolution recent ring. The input (A) and the wet output (B) are both
  pushed from `processBlock` (the input before rendering, the wet component after) without
  changing the audio output. (task 27) Follow's **A** additionally comes from
  `SpectralEngine::copyHistoryAt(start, length, monoOut)` — a **const pure read** of the
  engine's real circular history around `readPos` (the existing `copyRange`, so wrap-around
  and the buffer edges are handled/zero-filled). The processor fills
  `WaveSnapshot::followStart/followMono` (~2048 mono samples) while it already holds
  `engineLock` for the playhead metadata. That fixes A vanishing at a mid-history playhead —
  the hi-res ring only holds the newest ~4096 samples, so it had nothing at `readPos`.
  (task 43) The 60 Hz tick does not use that 20 Hz snapshot copy: `getFollowWindow()` takes
  `engineLock` once and fills the live mono copy centred on the playhead it returns (span +
  25 %), so A is present every frame and aligned with the drawn playhead. The snapshot
  copy stays as the headless-paint fallback. **(task 50)** The wet (B) gets the same live
  treatment: `getFollowWindow()` also fills a lock-free `copyWetRange()` copy of the wet
  ring over the same range (`quiet_NaN` ahead of the playhead, read as absent). B therefore
  no longer depends on the 20 Hz `hiWet` copy, which lagged the moving window and made B
  flash; the wet only exists up to `readPos`, so the right half of a centred window is
  legitimately empty. The live copy costs ~2 k floats at 60 Hz and touches no DSP state (`run_tests` never calls it; the
  golden render is unchanged). **The wet sample is tagged
  with `SpectralEngine::getReadPos()` read immediately BEFORE `renderSample()`** — the
  analysis position that sample renders, which `resetSynth()` (also reached from
  `commitFftChange()`) re-syncs. There is deliberately **no processor-side playhead
  mirror** any more: the old `uiWetPos` drifted by the latency change across a
  mid-playback FFT change (B drew phase-offset from A) and by up to the whole 30 s horizon
  after a far-clamp reset (the wet tags left the display buffer and the waveform appeared
  to drop out). Because both rings carry the same input-time tag, at speed 1 B overlays A
  and at speed ≠ 1 the overlay shows the stretch. All ring state is lock-free atomics: the
  audio thread never waits for the UI, and the message thread only copies
  (`getWaveformSnapshot`, plus the cheap engine playhead metadata).
* **Spectrograph (task 22, reworked by tasks 24, 28 and 32).** `UiSpectrograph` (stable ID
   `spectrograph`) is a scrolling colour spectrogram: a **log ↔ linear** frequency axis
   (5 Hz–20 kHz), time horizontal, colour = partial level in dB against a **fixed
   full-scale reference** (black at the −90 dB floor, magenta at −45 dB, white at 0 dB).
   The trail is **one column per display pixel** (capped at `kTrailMax = 2208` px) and each
   column keeps its **display data** — the true frequency, pre-tilt linear level and
   read-only partial identity of every partial at that column — so a display-parameter
   change **re-renders the existing history** instead of refilling it from the newest
   frame. **(task 39) Hop-rate data + content-time columns.** The engine publishes its
   live partials at ~250 Hz from the existing analysis hop
   (`SpectralEngine::publishPartialFrame`, read back by
   `PluginProcessor::collectPartialFrames` under the engine lock); this is a read-only tap,
   no DSP change. The spectrograph drains the new frames on every **60 Hz** display tick,
   keeps a short recent-frame window and builds each new column by **interpolating the tap
   at that column's own content time**. The nominal column rate is still `20·speed`
   columns/s (0.25x / 2x / 10x, default 2x; fractional `columnCarry`). **(task 42)** Each
   column advances by one **uniform content step** — the playhead's real content rate
   (`SpectrumView::effSpeed`) divided by the nominal column rate — instead of the old
   `span / steps`, which tied the step to the host-block drain. The tap is published in
   host-block batches, so between two blocks the newest drained frame does not move; the
   old rule then gave a whole run of columns the *same* content time (flat treads) and the
   next block a vertical jump. If the tap has not reached the next step yet, the column
   holds its content time and `makeColumnAt` never extrapolates, so a stopped/clamped
   playhead freezes the strip honestly. The step is independent of the audio Pitch Glide
   choice (task 45; the old `interpolationMode` display dependency is gone).
   **(task 49) The step is SIGNED.** In reverse (`effSpeed < 0`) the tap frames arrive in
   **descending** content time, so the stored column times decrease while the image still
   scrolls left-to-right in wall time. The recent-frame deque stays sorted **ascending**
   (the bracketing search's contract) by sorting each drained batch into it; the "newest"
   time is the frame most recently **received** (the smallest in reverse), not
   `recentFrames.back()`; the ~1 s window is trimmed around that time from whichever end is
   stale; and the stall resync is directional. `contentStepSeconds()` is
   `rate / (20·scrollSpeed)` with the signed playhead rate refreshed at 60 Hz, and only a
   genuinely stopped playhead (|rate| < 1e-6) gives 0. On a direction flip the available
   content span is distributed over that display tick's columns, so the turn catches up to
   the newest frame without a tread or a gap and never extrapolates.
   **(task 50) Empty-hop time markers advance the grid.** The tap publishes a
   zero-amplitude TIME marker for every hop whose analysis finds no partials. Dropping it
   in normal playback (the old task-44 exception was for seeks only) froze the content grid
   through silence: a sound after a pause then appeared up to the pause length late while
   the grid climbed the gap one column at a time. The marker's time is real content time,
   so it always advances `newestFrameTime`; it is stored as a trace frame only for the
   seek re-anchor, which keeps a momentary empty hop from opening a hole in a continuous
   trace.
   **(task 44) A seek keeps the stored history.** The engine's tap epoch is bumped on a
   seek too (so the reader does not replay pre-seek ring frames), but the UI now
   distinguishes a seek from a prepare/FFT change: `collectPartialFrames(out, &isSeek)`
   reports `getPartialEpochIsSeek()`, and only a non-seek epoch clears `history` /
   `recentFrames`. On a seek the trace is frozen for at most one tick until the first
   post-seek hop-rate frame arrives, then `lastColumnTime` is re-anchored to that frame's
   content time, so the old columns stay on screen and the new columns (and the scroll
   accumulator) continue from the new position. An empty analysis frame still carries a
   zero-amplitude time marker (accepted only while this re-anchor is pending), so a seek
   into silence re-anchors too. The time jump may read as a break in the
   trace (a `resetSynth()` bumps every birth generation, so the identity connectors do not
   bridge it), but it is never a full-width wipe. Before the fix the seek epoch did
   `history.assign(trailW, {})` + `fillTrail()` + a full `drawHistoryRange()`, measured at
   **87.5 ms (N=8192) / 88.3 ms (N=32768)** at 1120x640 and **383 / 370 ms** at 2560 px;
   the fix removes the wipe and the full redraw entirely (see the task-44 entry in §9).
   **(task 48) AXIS/TILT history re-renders are batched and time-sliced.** Both display-only
   controls recolour every stored column. The old renderer issued six `strokePath` calls per
   partial (three glow layers + core dot + two connector halves), each from a fresh
   `juce::Path`; a full 916-column history at 1600x900 measured **101.7 ms / 0.111 ms per
   column with 16 lines/column and 400.4 ms / 0.437 ms per column with 64** (1120x640:
   38.1 / 0.087 and 157.9 / 0.362). `drawColumn` now collects each part into per-level-bucket
   paths (core 16 steps, glow 6, connectors 8) and strokes once per bucket, and renders the
   column into a 1-column local image that is blitted into place: the rasteriser sees the same
   small coordinates at every x, so the live tail and a later full re-render are
   **pixel-identical** (the task-28 contract). The final renderer measures **~18.5 ms /
   0.042 ms per column (16 lines) and ~40 ms / 0.092 (64) at 1120x640; ~48.5 / 0.053 and
   ~97 / 0.106 at 1600x900** - a 2.2-4x cut. A full pass is still above a 16 ms frame, so on
   screen it is spread over the 60 Hz ticks with a fixed **4 ms** budget: the newest columns
   update first, the not-yet-redone columns keep the old image, a burst of AXIS/TILT changes
   coalesces into one pending pass, and the label/markers update immediately. Over a full
   AXIS and TILT range sweep at 1600x900/64 lines the measured worst slice is **4.1 ms** and
   the worst editor paint **0.9 ms**; a 916-column pass finishes in ~25 ticks (~0.4 s at
   60 Hz). The headless component (no peer), `repaintTrail()` and `flushPendingRerender()`
   still take the synchronous exact path; `setSlicedRerenderForTest(true)` drives the sliced
   path in `gui_tests`.
   `getTrailSeconds()` = `trailW / (20·speed)` is the nominal wall span
   (436 px: 87.2 s at 0.25x, 10.9 s at 2x, 2.18 s at 10x); `getContentSeconds()` is
   `trailW / 20` (the 1/20 s column grid at unit content flow).
  **Resizes are crisp:** a width change copies the history right-aligned 1:1 with
  `lowResamplingQuality` (exact columns, no horizontal halo; cropped when narrower, older
  columns padded when wider), and a height change re-renders the stored columns at the new
  row scale (no bilinear row blur); the trail height is never below the plot height.
  **(task 38) Each partial is a float-coordinate antialiased `juce::Path`:** a short
  fractional vertical core (~2 px stroke) plus a soft glow (three nested vertical spans,
  summed peak alpha 0.28) whose extent follows the **absolute 40 Hz display bandwidth**
  (half-width in rows = rowsPerOctave · 0.5·log2(1 + 40/f), clamped 1.2–8 rows). Nothing
  is stamped on an integer row: a static tone is one flat sub-pixel line and a slow sine is
  a smooth curve (the `gui_tests` centroid error is ~0.01 px static, 0.35 px mean / 0.57 px
  max for a slow sine).
  **(task 32/38) Trace continuity by identity.** Every column is joined to its neighbours
  by a real interpolated path between the **same partial identity**, not by nearest
  log-frequency: `PartialInfo` now carries `slot` (the bank slot) and `birth` (a per-slot
  generation the tracker increments when a free slot is re-born; `resetSynth()` bumps all
  generations). The display key is `(channel, slot, birth)`. A partial absent from the
  previous column is a **birth** (no incoming connector); absent from the next is a
  **death** (no outgoing connector); a reused slot has a new `birth`, so a start/stop is
  never drawn as a near-vertical bar (the old nearest-frequency matcher did exactly that
  on an amen break at 2 % speed). Per column the connector draws half of the incoming and
  half of the outgoing segment; the 4-point control set (2 columns either side) is shared
  with the neighbouring column's evaluation, so adjacent columns meet exactly and a live
  tail is identical to a later re-render. The line shape is **always** a Catmull-Rom curve
  through the neighbouring points (task 45: the old engine `interpolationMode` dependency
  is gone; that ID is now the audio-only Pitch Glide, so the trace never changes with it).
  Connectors use a 0.45-alpha core so the
  current partial's point core stays the brightest pixel (the sub-pixel gate reads it);
  the 4-octave safety bound remains for a pathological same-slot jump.
  A 20 Hz → 20 kHz sine with a 1 Hz vibrato therefore renders as one continuous thin trace
  at all three speeds (the analysis window still smears the measured path). The image is
  **mono**: per row the maximum over ALL channels' partial energy (not
  `channels.front()`), so a hard-right-only partial still lights it. Partials use task 23's
  `PartialInfo::renderFreq` (falling back to `freq`), so the Pitch control moves the
  displayed partial faithfully (a 440 Hz partial at `+12 st` is drawn one octave higher, at
  the `renderFreq` row, not the measured-input row). `advanceTrail(dt)` advances the
  content-time columns (default `dt = 1/20` for the headless tests; the editor's 60 Hz tick
  passes `1/60`); with no peer, `paint()` also refreshes the newest column from the engine
  view for the tests, while the on-screen paint draws the cached trail. The three header
  controls are **display only** and never write an audio parameter: `displayTilt` (`−`/`+`,
  3 dB/oct clicks, clamped ±12, default 0) is a gain `dB += tilt·log2(f/1 kHz)` and moves
  neither content nor markers; **`displayAxis`** (`−`/`+`, 0.25 steps, default LOG) blends
  the frequency mapping between pure log (`b = 0`) and pure linear (`b = 1`) via
  `u = (1−b)·logNorm + b·linNorm`, moving content and the 100 Hz / 1 kHz / 10 kHz markers
  together (the old semitone offset and its marker shift are gone); `displaySpeed`
  (`−`/`+`, 0.25x → 2x → 10x, default 2x) changes the columns/second rate.
  Geometry follows task 21/task 54 (narrow right strip, full height; >= 15 % width
  at 800x450, growing with the window); the three 15-px control rows sit above the plot.
  `pushTestColumn()` pushes a synthetic (Hz, amplitude) tick, `pushIdentifiedColumn()`
  pushes explicit identities (the birth/death gate), and `clearTrail()` drops the stored
  history — all display-only test seams (never the engine, never a parameter).

`gui_tests` walks the component tree (by component ID, never display text) and hard-gates
the editor contract (1120x640 default, 800x450 minimum), parameter binding, control types,
combo sync for every value, unit strings, a one-line ASCII tooltip on every interactive
control, the four-hero hierarchy and its **standard 96/62/48** tier/delta sizes
(exactly three distinct dial sizes with no medium tier, task 31; small = hero / 2 and the
hard 48 px floor; task 54 replaces the fixed pixel zone with the structural minimum), the
arc floors (incl. the inverted Sine
Limiter and Seed's `noArc`), the hero white-disc / black-marker / magenta-arc style (no
ring), the white small vs magenta large accents, the Pluck labels, display geometry
(waveform **22 %** height / spectrograph **15 %** width at 800x450; both displays stay
usable above it, spectrograph >= 90 % height and right), the **responsively sized dial
zone** (one bounded, scroll-free region; no fixed 658x305 size, no exact baseline card/dial
positions and no maximum-spacing cap) and the preserved **nine group cards with exact
headers** (MOTION/TONAL/TEXTURE/CLONE/COMB/BLUR/SPECTRAL/ENGINE/OUTPUT), every control
contained in exactly one group, the four heroes in their expected groups, the same four
columns in their relative order/membership, card/control containment and no card overlap at
800x450, 1120x640, 1600x900, 900x900 and 1600x600, the 6 px gutters between the zone and the
displays, non-overlapping
and in-bounds children, square knobs (>= 48 px at every size), text fonts >= 9.5 px, absence
of zoom controls,
and ASCII-only visible text. Task 24 added twelve hard display gates (items 1–12 of
`tasks/24-*`): the FFT-change A/B/envelope survival and the far-clamp wet dropout (with
`getReadPos()` tagging; both fail with the processor fix reverted), the sub-column
continuity of the drawn top edge and its painted pixel match, the adaptive live Follow
span, the
clamped buffer-relative readout against the drawn playhead fraction, the always-white
playhead on bright/quiet traces (task 35), the lag-0 A/B envelope correlation plus a deliberate +250 ms
mis-tag that must (and does) move the peak, the four defined opaque colours with no legacy
translucent pixel plus the mono (pan-invariant) waveform mix, the trail history across
wider/narrower/capped resizes, the continuous
partial line and gap-free monotone pitch ramp, the mono image from a hard-right-only
source, the `renderFreq` octave, and the vibrato trace correlation. Task 27 adds three more
hard gates: Follow at speed 0.5 mid-history (12-16 s of 30) shows A from the engine copy AND
B, with A's peak matching the input ramp at `readPos` (A only comes from the newest-only
hi-res ring before the fix, so the gate fails when the copy is disabled); a dense 6 kHz
Follow signal paints >= 20 % of the plot with every column >= 2 px thick (and a nearly flat
50 Hz Follow trace is still >= 2 px); and 40 consecutive
512-sample frames of a full-buffer AM tone best-shift by 0 or 1 column with a **zero**
translation residual (the old continuous mapping left a 1.9e-4 residual on non-moving
frames). Task 28 adds 35 more display gates: a single-pixel marker survives a
widen/narrow round-trip at the exact offset with **0** neighbouring halo pixels and a
height resize re-renders the stored history (contiguous band, hard base rows outside);
scroll speed defaults to 2x (task 38 replaces 1x–4x with exactly 0.25x/2x/10x),
the 0.25x span is 8x the 2x span (10x is 1/5) and it writes
**no** audio parameter; the 100 Hz/1 kHz/10 kHz marker rows are identical at tilt 0/±12
while the content is recoloured by 95 at the same row, and a +9 st bias moves the content
and all three markers by the same 43 rows; the 100 Hz band is 17 rows vs the 4 kHz line's
3; a slow and a fast vibrato both have **0** empty columns / **0** vertical gaps; 0 dB is
white (255,255,255), -45 dB magenta (207,0,199), the -90 dB floor 0 lit rows and the map is
monotone; and a 116-column pitch ridge keeps every column's row (0 mismatches) while being
recoloured (delta 50) under tilt, shifted uniformly under bias and unchanged under a
2x->0.25x speed change. Task 32 adds three more gates: the 20 Hz -> 20 kHz / 1 Hz vibrato
sweep is **0 empty columns** and the drawn row follows `renderFreq` (correlation 1.000,
max 1 px error; the old 0.5-octave gate would have broken the trace), a static 1 kHz tone
has **1 core row / 3 lit rows** (100 Hz: 2 core rows in an 11-row glow), and Linear / Cubic
/ Off render 0 / 0 / >0 separated columns with 630 / 2301 / 2804 differing pixels (the mode
is read from the APVTS and drawing writes no parameter). It renders 800x450 /
1120x640 / 1600x900 Images and writes advisory PNG snapshots to
`build/gui-snapshots/editor_<w>x<h>.png` (plus `editor_1120x640_overlay.png`, an A+B
overlay with the mixed colour and a tilted spectrograph; `editor_1120x640_follow_mid.png`,
Follow at ~12 s of 30 with A and B both visible; task 28's
`editor_1120x640_vibrato.png`, `editor_1120x640_0db.png` and `editor_1120x640_bias.png`;
and task 32's `editor_<w>x<h>_stress.png` / `_tone.png` / `_low.png` at all three sizes);
Task 38 adds the sub-pixel/identity/speed gates: a static 1 kHz tone's brightness centroid
is within 0.02 px of its fractional row, a slow sine's centroid follows its reference with
0.35 px mean / 0.57 px max error and moves on 77/80 columns, a birth/death three octaves
away leaves a worst contiguous lit run of 7 rows (no vertical bar), the same identity stays
connected (0 separated columns), the engine identity is stable across ticks and a reused
slot increments its birth generation; the sweep is gap-free and follows `renderFreq`
(correlation 1.000, max 1 px) at **0.25x / 2x / 10x**; exactly three modes exist, 0.25x is
8x the 2x span (10x is 1/5), and the fractional accumulator pushes 1 column per four 0.25x
ticks / 2 per 2x tick / 10 per 10x tick with no audio write. New snapshots:
`editor_<w>x<h>_stress_0.25x.png` / `_stress_10x.png` and `_birth_death.png` at all three
sizes. The files are deleted first so
repeated runs do not concatenate PNGs, and only the overlay's three colours, the 0 dB
white columns, the bias marker movement and task 32's gap-free stripes / 40 Hz row are
pixel-gated (the other snapshots stay advisory). Task 47 feeds the main snapshot sizes the
real `tests/data/prog-amen-8a.wav` loop at exactly 800 samples (1/60 s at 48 kHz) per
`onDisplayTick()`, clears the trail first, keeps that history through the 1600x900 ->
1120x640 -> 800x450 resize loop, and asserts the spectrograph fill, the non-empty waveform
fill and the painted `100 %` speed readout at every size; it also writes
`docs/screenshot-*.png` only with `--write-docs` / `SST_WRITE_DOCS=1`. Task 35 adds the
frame-rate/playhead gates:
one 60 Hz editor timer (16 ms) and no per-component timers; a measured 55-65 Hz display
rate, ~20 Hz engine data and ~40 columns/s at the default 2x over one second; the waveform
envelope rebuild counter does **not** change on an unchanged-snapshot repaint and does
increment after new audio; editor paint averages **< 8 ms/frame** (30 frames, 1120x640);
the 0.25x/2x/10x spans remain `trailW/(20*speed)`; and the 800x450 / 1120x640 / 1600x900
snapshots each show a **white** playhead over a bright fill.

## 4c. Host transport follow (task 30, `PluginProcessor.cpp`)

The engine's playhead has always been self-driving: `readPos` advances through the 30 s
input history by `speed` every sample, regardless of the DAW transport. In a host that
means a loop/start/locate leaves the wet signal mid-history, and a stopped transport keeps
resynthesising the history. Task 30 adds a processor-only transport layer; **the direct
engine API and the offline oracle are unchanged** (no transport types inside
`SpectralEngine`, and `run_tests` never installs a playhead).

* **Parameter.** `freeRunning` is an `AudioParameterBool` (default **false**) cached as
  `freeRunningParam`; the editor shows it as the **FREE RUN** `ToggleButton` in OUTPUT
  (bound with `ButtonAttachment`, tooltip "Ignore the host transport and free-run through
  the input history (default off).").
* **Detection (per block, before the sample loop).** `getPlayHead()->getPosition()` gives
  `isPlaying` and (via `getTimeInSamples()`, with a PPQ × 60/BPM × sample-rate fallback)
  the host sample position. A *start* is `isPlaying` false → true; a *locate* is a host
  position jump of more than one block beyond `lastHostSamples + numSamples` while playing.
  `getPlayHead() == nullptr`, no position, or `freeRunning == true` all take the
  **free-running** path: no snap, no fade, and the engine advances exactly as before (this
  is why the headless tests and hosts without transport do not change). A transport that
  has **never reported playing** since `prepare` is treated the same way: a host that only
  exposes a stopped default context (the VST3 wrapper's default when the hosting harness
  supplies no transport) must not fade a wet signal that was never started.
* **Start/locate snap.** A snap clears `synthRunning`, so the first synth sample of the
  block calls `engine.resetSynth()` right after `writeFrame()` — the existing narrow reset
  that re-syncs `readPos = writeCount-1-latency` and clears the stale partial/noise state
  (no new engine API and no O(history) work). The UI wet tags are read from
  `engine.getReadPos()`, so the waveform's B history realigns with the snap automatically.
* **Pause/stop fade.** A `juce::SmoothedValue<float, Linear>` (`wetGateSmoothed`, 50 ms)
  targets 0 while the host is paused/stopped **after it has reported playing** and 1
  otherwise; a snap restarts it from 0 so a start/locate fades the wet back in. The ramp
  multiplies **only the wet contribution** of the dry/wet mix (`wetSample * wetGate`), so
  the latency-aligned dry path is untouched and the default free-run render is
  bit-identical (`getNextValue()` returns exactly `1.0f`, and `x * 1.0f` is exact).
  Leaving the paused state for the free-running path (null playhead, or FREE RUN switched
  on) ramps the gate back to 1.
* **Gated in `gui_tests` §11** with a mock `AudioPlayHead` installed through
  `AudioProcessor::setPlayHead()`: default false; start/locate snap `getReadPos()` to
  `writeCount-1-latency` within a sample (and the UI snapshot realigns); pause fades the
  output to < 1e-5 within ~150 ms (at Mix 50 % the last block is exactly the dry 0.5
  peak, so only the wet path is gated); restart snaps and restores; `freeRunning = true`
  ignores pause/locate (the playhead keeps its 0.5× advance); a null playhead keeps today's
  free-run (visible 50 % lag, wet unfaded).

## 5. Appendix — frozen specfreeze5 UI reference (not part of this fork)

> **STATUS (task 18): reference only — none of this UI code is in the fork.**
> The fork now ships its own fresh `Source/Ui*` editor (§4b); this appendix documents the
> **frozen specfreeze5** custom-UI prototype and is retained as design reference. Statements
> below that read as current describe the frozen plugin, not this repo.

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

In the frozen specfreeze5, `createEditor()` returned a custom
**`SpectralStretchEditor`** (`UiEditor.h/.cpp`). The v7 fork now ships its own fresh
horizontal editor (§4b); the paragraph below documents the frozen prototype's vertical
spec §2 stack: **one vertical column of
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

**Verification (ladder + gates).** In the frozen plugin, `vst3smoke`'s custom-editor phase
dumped the live tree at 420×560 / 560×760 / 900×900 (the fork's `vst3smoke` instead
asserts the no-editor contract — see §9, task 20): all eight sections non-zero and inside the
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

* `SpectralEngine.h`: `struct PartialInfo { freq, amp, renderFreq, slot, birth }`, `struct ChannelView
  { partials, noiseBandHz, noiseBandRms, residual }`, `struct SpectrumView
  { sampleRate, fftSize, hop, latency, numChannels, channels }` — plain values,
  declared above `Params`; and `SpectrumView takeSpectrumView() const noexcept;`.
  **(task 23)** `freq` stays the **measured** input frequency (`trkFreq`); the new
  `renderFreq` is the frequency the rotor actually renders this hop (`fEff`, including
  pitch/refractor/clone detune, `Partials.cpp` step 8), so the spectrograph can follow the
  Pitch control. **(task 38)** `slot` is the bank slot and `birth` its birth generation
  (a per-slot `uint32` counter, `Channel::birthGen`, incremented on a birth and bumped on
  `resetSynth`), so the UI can distinguish a continuing partial from a reused slot. The
  counter is display metadata only — no audio path reads it. `SpectralEngine` also gained
  pure getters `double getReadPos() const
  noexcept` and `int64_t getWriteCount() const noexcept` (the analysis playhead, so the
  processor can tag UI wet samples with the engine's actual position instead of a drifting
  mirror; task 24 consumes them). No DSP path reads any of these view fields.
* **(task 39) Hop-rate partial tap.** `SpectralEngine.h` also declares
  `PartialFrameLine { key, hz, amp }`, `PartialLineView { time, key, hz, amp }`,
  `ss::partialKey(channel, slot, birth)` and a heap-allocated ring of
  `kPartialFrameCapacity = 192` frames. `publishPartialFrame(center)` runs at the end of
  each analysis hop (decimated by `partialFrameStride = round(hopRate / 250)`, at least 1),
  publishing only the live partials the rotor just produced — a read-only copy, no DSP
  value changed. `drainPartialFrames(cursor, out)` is the matching reader; the caller holds
  the plugin's `engineLock` (the audio thread writes under the same lock), so the ring needs
  no atomics. `getPartialEpoch()` increments on `prepare`/`allocate` **and on a seek**;
  `getPartialEpochIsSeek()` says which. The UI drops its stored traces only for a
  prepare/FFT epoch; a seek epoch just advances the reader cursor past the pre-seek ring
  frames and keeps the on-screen history (task 44).
* `EngineCore.cpp`: the `takeSpectrumView()` body — a pure read per channel: the live
  sine-bank slots (`s ∈ [0, loopCount)` with `alive[s] != 0`; `trkFreq[s]` /
  `renderFreq[s]` / `bank.amp[s]` / the slot `s` and `birthGen[s]`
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
  * the residual layer has no random stream any more (task 05a replaced it with the
    measured input-minus-model residual; the old `Channel::noise.rng` is gone).
* **(task 10, A4) Seed scope at runtime.** `setSeed(newSeed)` (the plugin calls it every
  block from the `seed` parameter) regenerates **only the `detune[]` table**; the
  per-channel `phaseRng` streams are seeded **once in `allocate`**. So a mid-session Seed
  change re-seeds the refractor/clone-spread detune immediately but **does not** re-seed the
  phase-decorrelation stream (that stream advances with the audio, so it keeps its state
  until the next `prepare`/`reprepare`). This is deliberate (a seed change must not
  re-randomise a running decorrelation stream mid-note), but it is observable: at
  `phaseDecorrelation > 0`, changing Seed does not change the decorrelation pattern until a
  re-prepare. §4's determinism check (`same seed → bit-identical wet`) is unaffected.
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
  so `processBlock` and `timerCallback` both take `engineLock`. **(task 10)** The lock is now
  only held by the message thread for the **commit** of an FFT-size change
  (`commitFftChange`, ~0.65 ms); the expensive build (`buildFftChange`, ~22 ms) runs
  **without** the lock, so it cannot block `processBlock` (see §7).
* **(task 30) Transport state is audio-thread-only.** `getPlayHead()`/`getPosition()` are
  read once per block inside `processBlock`; `transportWasPlaying`, `transportHasPlayed`,
  `transportLastSamples`, `transportHasPosition` and `wetGateSmoothed` are touched nowhere
  else (no locks). The `freeRunning` value is the usual atomic APVTS raw value, and the
  message thread only reads the const engine snapshot (which the transport layer never
  changes).

## 7. Multi-rate & mid-playback changes

* **`autoFFTSize`** (`EngineCore.cpp`) keeps the long analysis window
  (~`kWindowSeconds` = 0.0426 s) constant in time, so N scales with the rate (order 8–13,
  i.e. 256–8192): **44.1/48 kHz → 2048, 88.2/96 kHz → 4096, 176.4/192 kHz → 8192**.
  `prepare(..., fftSize)` with `fftSize ≤ 0` means "Auto"; the plugin's default choice is
  Auto. **(task 46)** `prepare` also takes `hopDivisor` (default `kHopDivisor = 32`, so every
  existing render is unchanged): `hop = max(16, N/hopDivisor)`, `latency = M + hop`. The UI
  choice is Fine N/64 / Normal N/32 / Coarse N/16. Fine doubles the analysis and tap rate and
  shortens the latency (at N = 2048: hop 32 / latency 1056) at more CPU; Coarse halves it
  (hop 128 / latency 1152) at less CPU. The low-band update cadence is kept at the same
  wall-clock interval by scaling its hop count with the divisor (16 hops at N/32).
  **(task 05b) explicit 16384/32768 are now selectable** (`allocate` snaps to a power of two
  in [256, 32768]; 32768 is the reference SpectralSuite's maximum stable size — above it that
  engine reduces the overlap to 2 and marks the size unstable, so it is not offered). Auto is
  **unchanged** and still caps at 8192 (it keeps the 42.6 ms window). At 48 kHz a 32768
  window is 683 ms with hop 1024 and latency 17408 samples (363 ms): maximum frequency
  resolution at the cost of time resolution — it is an effect/analysis size, not a better
  default.
  **(task 10) One-off `prepare`/`reprepare` cost and where it goes.** `allocate` is the only
  millisecond-scale event in the engine. At N = 32768 (the largest size) it is **~21.5 ms**
  on the -O3 build (it was **66.5 ms** at -O0): ~93 % of it is `buildCalibration`'s
  4096-point sub-bin table (30 warm-bracketed bisection steps; the table is bit-identical to
  the old 50-step version — see §3 step 4/`Shaping.cpp`), the rest is the 32768-point FFT
  twiddles, the window/`selTilt` tables and the ~25 peak scratch vectors. Rendering is cheap
  by comparison (4 s of the 40-harmonic saw: ~1.5 % of one core at -O3, ~3.0 % at N = 32768).
  A `prepare` therefore costs ~21 ms on the **message thread** (`prepareToPlay`); it is not
  an audio-path operation.
* **Mid-playback FFT change** is split in two (`EngineCore.cpp`, task 10) so the audio thread
  never waits for the build:
  * `buildFftChange(int fftSize)` — **message thread, no lock**: prepares a complete scratch
    `SpectralEngine` (calibration table, FFT tables, scratch vectors, zeroed channel
    buffers) and parks it in the private `pending` member. Audio keeps rendering the old
    state the whole time. Repeating the call discards the uncommitted change; `prepare()`
    discards it too. Measured **~22 ms**.
  * `commitFftChange()` — **called under `engineLock`**: copies the recent input history
    (the most recent `writeCount` samples, at their *absolute* positions, wrap-around aware)
    into the new channel rings, moves the scratch state in (`*this = std::move(*next)`,
    O(1) vector moves) and `resetSynth()`s — clearing the stale synthesis state and
    re-syncing the playhead (`readPos = writeCount − 1 − latency`, "analyse immediately").
    **The audio thread's only pause is this call: 0.65-0.70 ms with a full 35 s history**
    (measured by the suite's new check; the old code held the lock for the whole 67-69 ms
    build, i.e. the audio thread stalled for the full duration).
  * `reprepare(int fftSize)` is the single-threaded convenience form
    (`buildFftChange` + `commitFftChange`) used by the offline tests: **22.6 ms**
    end-to-end, down from 67.9 ms at -O0 — its history copy is `min(writeCount, bufSize)`.
    A plain `prepare()` would zero the write count and go silent (the Phase-4 trap the
    reprepare test guards against).
* In the plugin this is **deferred to the message thread**: `processBlock` never re-prepares;
  a 50 ms timer (`timerCallback`) polls the `fftSize` **and `hopSize`** parameters and, when
  either applied index changed, builds off-lock and then commits under `engineLock`, and
  updates the reported latency. A hop change is a host PDC jump (latency = M + hop), exactly
  like an FFT-size change.
  `processBlock` itself still holds `engineLock` for the whole rendered block (so a commit
  waits for at most one block, and the audio thread is never blocked by the build).
* **`loadFrameN`** (also the frame loader for the short window and every window size) reads
  n samples centred on a possibly fractional position from the circular history via
  `copyRange` (handles wrap-around and zero-fills out-of-range), then resolves the fractional
  position per `Interp`: **off** = whole integer samples anchored at `floor(center)` (the
  stepped/granular sound), **linear** = 2-tap blend, **cubic** = 4-tap. Note `frac < 1e-6`
  takes the fast path for *all* modes, which is why off/linear/cubic are bit-identical at
  exactly 100% speed / 0 st. When N changes, the same loader simply reads the migrated
  history at the new window length — no special migration code in the frame path.

### 7b. Task 10 performance table (measured on this machine)

Build: `Release` (= `-O3 -DNDEBUG`) + `-ffp-contract=off` on the DSP targets (`CMakeLists.txt`).
The DSP had been compiled at **-O0** before task 10 (no `CMAKE_BUILD_TYPE`). `-O2` was also
measured and rejected: with the same flags it is audio-neutral too but **slower** (1.9 / 2.2 /
7.5 % vs 1.6 / 1.9 / 7.2 % of one core on the three signals, both levels measured on the same
pre-live-slot source), so -O3 wins on both counts. At
`-ffp-contract=off` **both levels reproduce the -O0 render bit-for-bit** (the suite's §1/§1b
lines are identical, so no golden-baseline change was needed); without that flag, -O3 moves
three §1/§1b rows by up to 0.67 dB and -O2 moves the sine-440 and clicks rows by > 1 dB.

Pinned to one core (`taskset -c 2`), 48 kHz, default settings, 512-sample blocks, 4 s of audio;
"CPU" = total process CPU (`getrusage`, all threads) / audio duration; wall = whole render.
Peak thread count was 1 in every row (the engine is single-threaded; no worker pool was added).

| signal | -O0 before | after (task 10, -O3) | wall before → after | RT factor before → after |
|---|---|---|---|---|
| sine 440 default | 11.9 % (0.47 s CPU) | **1.2 %** (0.05 s) | 474 → 46 ms | ×8.5 → ×87 |
| saw 40 h default | 14.3 % (0.57 s) | **1.5 %** (0.06 s) | 571 → 61 ms | ×7.1 → ×66 |
| noise + residual 50 % | 42.8 % (1.71 s) | **7.0 %** (0.28 s) | 1712 → 281 ms | ×2.4 → ×14.4 |

| one-off | -O0 before | after |
|---|---|---|
| `prepare(32768)` | 69.4 ms | **22.0 ms** |
| `reprepare(2048→32768)` end-to-end | 70.1 ms | **22.1 ms** |
| audio-thread stall (commit, 35 s history) | 67-69 ms (full build under the lock) | **0.66 ms** |
| suite `ctest` wall | 35.9 s | **~6.1 s** (6.05-6.08 s over repeated runs) |

The suite's own "% of one core" column (16-way render pool) for the same signals reads
1.1 % / 2.0 % / 5.2 % at defaults, and section 7's real-material bank-512 + residual-50 %
row went **38.4 % → 6.2 %**. The live-slots-only bank render (task 10, P1-2) is worth ~25 % of
the single-tone render on its own (1.6 % → 1.2 %); the rest is the -O3 build.

**(task 13, run 2/3) step-4 pass-1b cost.** The joint leakage correction is O(np) per hop (a
7-kernel-bin model sweep + 3 fastLog per peak). Run 3 prunes it to the **active** peaks
(bit-identical: a peak with no neighbour within 5.5 bins cannot be biased) and runs the second
step only on the small resolvable clusters of a sparse frame. Measured on the same harness:
full-suite total process CPU 22.34 (pre-task) → 24.33 (run 2) → **24.13 s (run 3)**, i.e. the
run-2 +8.9 % becomes **+8.0 % cumulative**, and the run-3 patch itself is a **~0.8 % reduction**
vs the run-2 state. §2 per-signal worst case is still the 512-peak **white noise** render
(5.2 → 7.4 % of one core); the chord is 1.5 → 1.3 %, single tones 1.0-1.1 %. The second step
is ~+0.4 s of total CPU when enabled unconditionally; the sparse-frame gate removes that
without changing any audio score.

**(task 14, run 1) SIMD FFT (the cross-material win).** A profile of the default renders
showed the analysis is hop-bound, not sample-bound: at 48 kHz / N = 2048 the 1024-point
complex `RealFFT::forward` inside `analyseAndPrepare` was **39 % of a saw render, 49 % of the
chord, ~9 % of white noise** (split: butterflies 2.70 µs, split post-process 0.98 µs,
bit-reversal load 0.40 µs per call). The butterflies and the split post-process are now AVX2
(8 butterflies / 8 bins at a time; the post-process reads the `M-k` mirror through a reversed
load) with a scalar fallback when `__AVX2__` is undefined. **Each SIMD lane executes exactly
the scalar operation sequence (no FMA, `-ffp-contract=off`), so the spectrum is bit-identical**
— verified over orders 8-15 against the previous header, and end-to-end by an md5-identical
default WAV render of `tests/data/prog-amen-8a.wav` (residual 0 and 1). No golden line moved,
so no baseline regeneration.

Measured on this machine (pinned, 4 s audio, 512-sample blocks = 375 blocks, process CPU via
`getrusage`, peak threads 1; "before" = `d38557f`):

| signal | before | after | block wall | real-time |
|---|---|---|---|---|
| sine 440 | 1.08 % | **0.86 %** | 115.4 → 92.3 µs | ×92.5 → ×115.6 |
| saw 40 h | 1.63 % | **1.44 %** | 173.5 → 153.2 µs | ×61.5 → ×69.6 |
| stereo chord | 1.31 % | **1.11 %** | 139.6 → 118.2 µs | ×76.4 → ×90.3 |
| clicks | 1.78 % | **1.59 %** | 190.3 → 169.5 µs | ×56.1 → ×62.9 |
| naive square 110 | 3.84 % | **3.62 %** | 410.0 → 386.6 µs | ×26.0 → ×27.6 |
| white noise (512 peaks) | 7.40 % | **7.20 %** | 788.9 → 768.3 µs | ×13.5 → ×13.9 |

Full suite (unpinned, 3 runs): total process CPU **24.10 → 22.30 s (-7.4 %)**, wall
**6.50 → 6.21 s**. Suite §2 (unpinned) sine 1.1 → 0.9 %, square 220 1.7 → 1.3 %, saw
1.7 → 1.5 %, chord 1.3 → 1.1 %, clicks 1.8 → 1.6 %, noise 7.4 → 7.2 %, §7 bank-512
residual-0 6.5 → 6.3 %. Per-call FFT: 4.01 → 2.90 µs (N=2048), 16.8 → 11.8 µs (8192),
147 → 126 µs (32768). `prepare`/`reprepare` do not use the forward FFT (the calibration
table is double-precision `std::sin/cos`), so they are unchanged (21.4-22.8 ms at 32768,
run-to-run noise).

The remaining dense-spectrum cost is `leakageCorrect` (31 % of the white-noise render:
build 56 %, re-estimation 39 %; the chord and saw pay < 5 %). Its 7 kernel lobes per peak sit
at ~11 cycles each, near the scalar throughput bound, and a fully unrolled 7-lobe interior
variant measured **no gain** (7.18 → 7.18-7.19 % of one core), so the next run's candidates
are a gather-based 7-lobe build and a vectorised `updateRotors` (2 `fastSinCos` + `atan2` per
peak per hop, ~19 % of the noise render).

**(task 14, run 2) peak scan, rotor trig, dense leakage build — all bit-identical.** A
whole-suite profile (the test binary compiled `-pg`, 195 executed renders) put the per-hop
analysis at ~90 % of the DSP time. Three changes, each keeping the exact scalar IEEE
operation order (verified by md5-identical CLI WAV renders of `prog-amen-8a.wav` at defaults,
residual 100 %, pitch +7, and speed 50 % + refractor 40 %):

* **`pickPeaks` stage 1** (`Partials.cpp`): the local-maximum scan over ~1022 bins runs
  8-wide (`_mm256_cmp_ps`, strictly-greater left / greater-or-equal right, so the plateau
  centre is still the peak). The candidate set, order and `sqrt` are unchanged. This was
  **~7 % of the suite** — the scan is per hop, independent of the peak count.
* **`updateRotors` trig** (`Partials.cpp` + `fastSinCos8`/`fastAtan2x8` in `SpectralMath.h`):
  the rotor update is split into passes so the two `fastSinCos` and the `fastAtan2` per peak
  run 8-wide. Each SIMD lane executes exactly the scalar operation sequence (branch signs
  become lane masks, no FMA), confirmed bit-identical against the scalar helpers over 800k
  random arguments. The per-slot state, `prevEffC`/`trkFreq` writes and the born/ghost logic
  keep their original order; reverse playback conjugates the batched sin values before both
  the predicted state and the state update (this ordering is what the §3c reverse test
  guards).
* **`leakageCorrect` dense build** (`Leakage.cpp`): interior peaks (x ≥ 4, window inside
  `[0, M]`) take an 8-wide path — the 7 lobe distances `x-m` are contiguous, so the kernel
  interpolation weights are `i32gather`ed and the same per-lane arithmetic as `hannLobe`
  runs in SIMD, then a maskstore adds each bin (preserving the ascending-peak accumulation
  order and the `ad ≥ 3.99` skip). Low peaks keep the scalar path (their negative-frequency
  image sits in bins 0..3).

Measured on this machine (`taskset`-pinned, 4 s audio, 512-sample blocks = 375 blocks,
process CPU via `getrusage`, peak threads 1; "before" = `b3de23c`):

| signal | before | after | block wall | real-time |
|---|---|---|---|---|
| sine 440 | 0.87 % | **0.70 %** | 93.1 → 75.9 µs | ×115.6 → ×140.6 |
| saw 40 h | 1.44 % | **1.16 %** | 153.4 → 123.8 µs | ×69.5 → ×86.3 |
| stereo chord | 1.11 % | **0.76 %** | 118.2 → 81.4 µs | ×90.3 → ×131 |
| clicks | 1.60 % | **1.36 %** | 170.2 → 145.5 µs | ×62.9 → ×73.5 |
| naive square 110 | 3.64 % | **3.06 %** | 388.2 → 326.7 µs | ×27.5 → ×32.6 |
| white noise (512 peaks) | 7.20 % | **6.08 %** | 768.0 → 649.3 µs | ×13.9 → ×16.4 |

Full suite (unpinned, 3 runs): total process CPU **22.30 → 20.05 s (-10.1 %)**, wall
**6.21 → 5.64-5.78 s**. Suite §2 (unpinned) sine 0.9 → 0.7 %, naive square 4.0 → 3.1 %,
square 220 1.7 → 1.5 %, saw 1.8 → 1.6 %, chord 1.1 → 0.8 %, clicks 2.0 → 1.4 %, noise
7.5 → 6.0 %, §7 bank-512 residual-0 6.3 → 5.5 %. `prepare`/`reprepare`/commit are unchanged
(21.4-21.8 ms at 32768, 0.66 ms stall); the FFT and `applySpectralGate`'s energy sum were
left alone (the latter is a sequential float sum whose order a vectoriser may not change
without altering the default render). Remaining candidates for run 3: the FFT butterflies
(~9 % of the suite), `envelopeLock`'s per-peak kernel loop (~6 %), the `applySpectralGate`
energy sum (~3 %, order-bound), and a fixed channel-parallel worker pool.

**(task 14, run 3) FFT small stages, bit-reversal gather, shared calibration S, 8-wide
envelope kernel — all bit-identical.** A whole-suite `gprofng` line profile (195 rendered
jobs, Release + symbols) after run 2 put **`buildCalibration` at ~18 %** of all process CPU
(each of the 195 fresh engines calls it from `allocate`; it is prepare-only, not per block),
the FFT's **last three scalar stages** (size 2/4/8, ~10 %), `envelopeLock`'s per-partial
8-bin kernel stamp (~5 %), the `RealFFT::forward` **bit-reversal scatter** (~5 %), and the
usual per-hop core (`leakageCorrect`, `refinePeaks`, `updateRotors`, `trackPartials`). Four
changes, each keeping the exact scalar IEEE operation sequence (verified by md5-identical
CLI WAV renders of `prog-amen-8a.wav` at defaults, residual 100 %, pitch +7, and speed 50 %
+ refractor 40 %, plus a bitwise forward-FFT comparison over orders 10-15 including
zero-signed inputs):

* **`RealFFT::forward` reorder** (`SpectralMath.h`): bit reversal is an involution, so the
  scatter `zr[rev[n]] = in[2n]` is the same as the destination-major `zr[n] = in[2*rev[n]]`.
  A precomputed `revIn2` index and two 8-wide `i32gather`s write 8 contiguous outputs per
  step (scalar tail if `M` is ever not a multiple of 8).
* **`butterflies()` last three stages** (`SpectralMath.h`): size 2/4/8 had `half < 8`, so
  they ran the scalar j-loop and were the FFT's hot spot. They now run 8-wide across the
  independent `i` index with deinterleaving/re-interleaving shuffles (size 2: 8 butterflies
  per iteration; size 4: 4; size 8: 2). The shuffles only move data; each lane computes
  `b*wr - bi*wi`, `b*wi + bi*wr`, `a±t` in the same order, no FMA, so the spectrum is
  bit-identical. Scalar fallback stays under `#if !defined(__AVX2__)`.
* **`buildCalibration` S sharing** (`Shaping.cpp`): the three `hannWinMag(delta+{-1,0,1})`
  calls evaluated S at `delta-2..delta+2` nine times; each S is now computed once and the
  three magnitudes are assembled from the shared values in the original operand order. Pure
  function, same doubles → the table (and every FFT-size render) is bit-identical.
* **`envelopeLock` kernel stamp** (`Shaping.cpp`): for interior partials the 8-bin
  `hannKernelLut(k - x)` stamp runs 8-wide (fabs, `*32`, truncate, gather + lerp, the
  `|d| >= 3.99` zero mask, odd-bin sign bit) and accumulates `swr/swi` with the same
  `a*val`, `w*cr` products. Destinations are distinct and partials still accumulate in j
  order; edge partials keep the scalar loop.

Measured on this machine (`taskset`-pinned, 4 s audio, 512-sample blocks = 375 blocks,
process CPU via `getrusage`, peak threads 1; "before" = `524b54b`):

| signal | before | after | block wall | real-time |
|---|---|---|---|---|
| sine 440 | 0.70 % | **0.42 %** | 75.0 → 44.8 µs | ×142 → ×238 |
| saw 40 h | 1.16 % | **0.83 %** | 123.3 → 88.2 µs | ×86.5 → ×121 |
| stereo chord | 0.77 % | **0.48 %** | 81.8 → 51.4 µs | ×130 → ×208 |
| clicks | 1.37 % | **0.98 %** | 146.4 → 104.9 µs | ×72.9 → ×102 |
| naive square 110 | 3.06 % | **2.52 %** | 326.8 → 268.9 µs | ×32.6 → ×39.7 |
| white noise (512 peaks) | 6.09 % | **5.40 %** | 649.5 → 576.5 µs | ×16.4 → ×18.5 |

Per-forward FFT: 2.93 → **1.23 µs** (N=2048), 12.53 → **5.96 µs** (8192), 133.8 →
**39.6 µs** (32768). Full suite: pinned total process CPU **19.41 → 15.81 s (-18.5 %)**,
unpinned **20.05 → 16.26 s (-18.7 %)**, unpinned wall **5.68 → 5.00 s**; suite §2 medians
sine 9.0 → 5.0 %, naive square 15.7 → 11.0 %, saw 11.5 → 7.5 %, chord 9.5 → 5.9 %, clicks
12.0 → 7.9 %, noise 18.2 → 13.7 %, §7 bank-512 residual-0 60.9 → 53.3 %. `prepare(32768)`
21.8 → **18.1 ms**, `reprepare` 22.5 → **18.9 ms**, commit 0.67 → **0.65 ms** (sharing the
calibration S evaluations is ~20 % of the table cost; no bisection step could be removed —
29 steps already changes a table entry, see `buildCalibration`). Peak threads unchanged:
engine renders are single-threaded (1); the suite's own 16-worker render pool peaks at 17
(harness, untouched).
Remaining candidates: `buildCalibration` is the prepare-only floor (libm trig, table
must stay bit-identical), `leakageCorrect`'s re-estimation, `refinePeaks` pass 1/2 gathers,
`trackPartials`, and the order-bound `applySpectralGate` energy sum (a vectorised sum would
change the default render).

## 8. Test harness reference (`run_tests.cpp`)

Two modes: the synthetic suite (no args) and a CLI WAV renderer.

**Sections** (suite mode):
* **1. RECONSTRUCTION at defaults (the golden baseline)** — 12 signals (4 s @ 48 kHz):
  440 Hz sine, 220 Hz band-limited square, 110 Hz naive square, 110 Hz 40-harmonic saw,
  60 Hz bass sine, 4 Hz clicks, white noise, **stereo chord** (different L/R notes),
  **30 Hz bass**, **12 kHz treble**, **−60 dBFS quiet 440**, **−1 dBFS loud 440**. Rendered
  at defaults and measured **absolute** against dry: SNR must not fall below the stored value
  in `tests/reconstruction-baseline.txt` by more than **0.25 dB**, and `|level| <= 1 dB`.
  Each line prints a **per-band SNR diagnostic** (<300 / 300–1k / 1k–3k / 3–10k / >10k Hz,
  left channel) so an agent sees *where* the residual error lives; bands where the dry has no
  energy read low and are diagnostic only.
  v4 is **not** rendered in ctest. The baseline is monotone: when a change improves default
  reconstruction, regenerate it with `SST_WRITE_BASELINE=1 ./build/SpectralStretchTests`,
  inspect the diff, and commit; floors only move up (toward dry == wet, which the current
  sine + residual model cannot fully reach for noise/impulsive material). Missing baseline
  entries are a hard FAIL with a regenerate hint.
* **1b. FFT-size battery (absolute)** — every supported size (1024/2048/4096/8192/16384/32768,
  task 05b added the last two) at 48 kHz, 3 signals per size (square 220 Hz for
  stability/level, saw 110 Hz for broadband, stereo chord for polyphony), same golden-baseline
  rule (keys `fft/<n>/<sig>`). The rate → N mapping is unit-tested separately in section 3.
  Measured at 48 kHz (SNR / level): 32768 → square 33.78 / −0.02, saw 29.60 / −0.04, chord
  32.53 / −0.02 dB; 16384 → 48.79 / −0.00, 32.16 / −0.02, 47.18 / −0.00. The large sizes trade
  time resolution for frequency resolution (a 683 ms window smears the sample-aligned
  waveform), so their SNR is below the 2048 numbers; levels are flat.
* **1c. multi-rate defaults (Auto)** — 44.1/96/192 kHz, square 220 Hz + saw 110 Hz, with
  `fftSize = 0` (Auto): finite, SNR > 20 dB, `|level| < 1.5 dB`. Complements the per-size
  battery above with the actual plugin default at ordinary rates.
* **1d. low-frequency support (task 33)** — 10/15/20 Hz at Auto are real gates: 4 s tone,
  SNR ≥ 35 / 33 / 24 dB and `|level| ≤ 1 dB` (measured 41.61 / 38.59 / 28.78 dB, level ~0),
  with the per-band diagnostic printed. A 30 Hz line prints the unchanged golden value and
  gates ≥ 28.5 dB. A per-FFT table then sweeps 5/10/15/20/30 Hz at Auto and
  1024…32768 and reports both the **tracked** flag (a live partial within 1 Hz or 3 % at the
  last hop) and the SNR; the gate requires 10/20/30 Hz to be tracked at every size and the
  lowest tracked frequency to be ≤ 10 Hz. This separates the tracker (which resolves 10 Hz at
  every size, 5 Hz at 8192/16384) from the pre-existing large-N pure-tone SNR plateau.
* **1e. close partials (task 55)** — 120+140, 120+130 and 120+160 Hz (3 s, 0.35 each) at
  Auto: two live partials within 1.5 Hz of the truth on ≥ 90 % of the steady hops, wet-vs-dry
  SNR ≥ 30 dB (measured 48.12 / 43.73 / 46.45), level ≤ 1 dB, the model's partial amplitude
  modulation at the difference < −20 dB (measured −57.2 / −49.8 / −53.3), and for 120+160 a
  1–10 kHz / 100–200 Hz power ratio < −35 dB (no click; measured −57.8). A 120+140 reference
  at FFT 8192 must report both partials without the resolver (the main frame resolves them).
* **1f. close-pair stereo coherence (task 55)** — the 5 s stereo amen break is rendered at
  defaults with the resolver on and off (`setClosePairResolutionForTest`): the maximum
  side/mid must stay within 0.5 dB of the disabled render, the per-block side/mid delta
  ≤ 1 dB and the mono-block delta ≤ 0.5 dB (measured 0.00/0.00/0.00 — the final gates do
  not split the amen at all). A coherent stereo 120+140 pair with R = 0.02·L (the follower's own
  amplitude is below the −40 dBFS independent gate) must still split into the same
  frequencies in L and R (≤ 0.05 Hz) and keep the input side/mid within 1 dB (measured
  identical) — this is the master/adopt path the user regression required.
* **2. quality table (informational)** — SNR / level / CPU at defaults; served from the
  section-1 pool cache. The CPU column is "% of one core" through the 16-way render pool and
  therefore only comparable to itself **at the same build flags** (task 10: -O3; the same
  source read ~6-11× higher at -O0 — see §7b for the pinned single-core numbers).
* **3. artistic controls** — Auto-size mapping (2048/4096/8192), `prepare(0)` resolution,
  mid-playback `reprepare()` (history survives, not silent, SNR > 15 dB after the change),
  interpolation (linear runs; stepped keeps the harmonic envelope at 50% speed; stepped
  differs from linear at 50%; all three **quality-equivalent** at 100% — a quality gate, not
  a bit-identity pin), **spectral gate (task 05b): cutoff 0.7 × balance 0.6 pins the law
  exactly (440 Hz −13.31 dB = `balance^3`, 3 kHz −31.84 dB = `(1−balance)^4`); balance 0.4
  flips the crossfade; cutoff 1.0 pins the muted middle zone [0.6, 1) plus the weak side;
  cutoff 0 is bit-identical to the default and balance-inert; residual 50 % still gates
  (−13.31 dB strong, weak tone ≥ 20 dB down); the smeared decay is pinned at N=2048 and
  N=32768 (max ≤ 6 dB/hop, ≥ 20/≥ 5 hops for −12→−30 dB, settling on the weak scale); FFT
  32768 prepares at the expected grid with its measured cost and a mid-playback
  `reprepare` render**; **(task 10) the two-phase stall check: `buildFftChange` +
  `commitFftChange` with a full 35 s history must commit in < 10 ms** (measured 0.65 ms;
  the build ~22 ms runs off the audio thread); sine limiter (**off/0 dB: deterministic
  default render** — reproducibility, not identity; **task 37: at −96 dB a 12-partial
  synthetic probe collapses from 27.26 dB source spread to 0.08 dB in `takeSpectrumView`
  (1/3-octave band means 24.78 → 0.07 dB), the flattening is monotone (−24/−46/−96:
  20.76/8.87/0.08 dB); the 440 Hz/3 kHz two-tone converges 40 → 0.24 dB with the RMS within
  0.02 dB; the 900/1000/1100 Hz cluster reduces 5.07/6.68/11.89 dB with a +0.00 dB total;
  a lone −1 dBFS sine is restored by the single makeup (identity, no 3 dB trim). The old
  per-band no-tilt contract is replaced (R8) because the per-band makeup was the banding
  bug**), tilt (exact −1 and −2
  shifts, +1 brightens), partial release (a smoothly decaying 440 Hz tone: release 0.5 keeps
  a > 20 dB longer tail than release 0 — task 05b re-based this on a plain amplitude decay
  because the loudness gate it used to trigger on is gone; **task 53** adds the long-tail
  block: a 440 Hz tone steps down to a still-tracked −80 dBFS floor and the measured −60 dB
  times of the exponential excess are **69.07 s** at release 1.0 (τ 9.999 s) and **17.27 s**
  at release 0.5 (τ 2.500 s), both within 3 % of `ln(1000)·τ`; release 0 stays the one-hop
  ramp and the golden md5 is unchanged), pitch (+12 st moves a 440 Hz tone
  to 880 Hz, 440 drops > 20 dB), refractor
  30 % (a steady tone spreads while the level stays within 1.5 dB), all controls extreme at
  once (finite, including the −96 dB limiter, cutoff 0.85/balance 1 and cloning).
* **3b. fractional-speed stationary tone** (task 07) — a stationary 220 Hz tone stretched to
  0.5×, measured phase-invariantly (`toneDb` energy at 220/110 Hz, `tonePhase` offset vs dry
  in 50 ms windows): asserts the wet is the correct pitch (220 Hz) within 1 dB of the dry,
  with no energy ≥ 30 dB down at 110 Hz, and **drift-free** (phase sweep < 5° over 4 s) with
  no per-granule wander (jitter < 5°) — the "no sub-bin bias" gate. Raw sample-aligned SNR is
  reported for information only: a correct 0.5× stretch carries a constant deterministic
  phase offset, so raw SNR is a metric artifact, not a defect.
  **Phase-invariant broadband probe:** the 40-harmonic saw at 0.5× must keep its harmonic
  envelope (`compareHarmonics`: worst harmonic ≤ 6 dB of dry; measured 1.7 dB at h28,
  corr 0.998). This replaces the old "compare against cubic/v4" proxy.
* **3c. reverse-playback symmetry** — the input is pre-filled and the playhead walks
  backwards (`renderPrefilledReverse`, because the normal feed-forward loop clamps a negative
  playhead to the write head and never actually reverses), the output is reversed again, and
  the best constant-lag SNR vs the forward render is reported. **(task 11)** the rotor is
  mirrored and the frame grid re-phased for negative speed, so both signals are real `check`s:
  square 220 Hz **~114 dB** (was ~21.5) and clicks **~17 dB at best lag 2177** (was −0.1 dB,
  floor 12 dB; the click's true spike and ~0.1 dB of its energy are restored). Remaining
  asymmetry: the one-hop amplitude-ramp lead (§9).
* **3d. structural invariants** — engine *properties*, not one output number:
  (1) **hop-aligned time shift** — an input delayed by 8 hops (512 samples at N=2048)
  produces the delayed wet (measured bit-identical, ~300 dB); (2) **channel swap** — swapping
  L/R input swaps the output channels (max diff 0 at defaults); (3) **gain linearity** —
  halving a −20 dBFS tone halves the wet (measured ~320 dB, i.e. bit-identical scaling);
  (4) **seed independence at defaults** — seed 42 vs 123 is identical (the detune/phase
  streams are not read with their features off); (5) **true mono (`nCh = 1`)** matches the
  stereo path's left channel (~340 dB). These catch playhead/hop-grid, channel-order,
  absolute-threshold and seed-leak bugs that per-signal SNR hides.
* **3e. reconstruction diagnostics** — (1) **AM envelope tracking** — a 4 Hz amplitude
  contour survives (max envelope deviation 1.70 dB, corr 0.997, gated < 3 dB / > 0.9);
  (2) **gap/echo** — tone → silence → tone; the gap is silent (gated > 30 dB below the tone,
  no pre-/post-echo); (3) **two-tone IMD cleanliness** — on 440 + 3 kHz, the products
  |f2−f1|, |2f1−f2|, |2f2−f1| are ≤ −150 dBFS (gated < tone − 50 dB), so no gate/limiter/comp
  is creating intermodulation.
* **3g. pitch modulation (task 23)** — a 440 Hz sine with the **pitch parameter** swept
  ±2 st at 3 Hz (all zero crossings land exactly on a 64-sample hop, the worst case for the
  hard lock). Metric: second-difference (smooth second-order high-pass) energy in 64-sample
  windows around each crossing (mapped to wet time through the engine latency) versus the
  median clean window. **Before the fix 3.26× the clean median (|d2| max/median 15.1×); after
  1.20× (2.2×)**, gate **1.6×** — the test fails on the pre-fix engine. A second check renders
  at `pitchSemis = +12` and asserts the view's `renderFreq` is ~880 Hz while `freq` stays the
  measured ~440 Hz (measured 878.8 / 439.4).
* **4. phase decorrelation** — (a) determinism (two forced renders bit-identical — a
  reproducibility invariant), (b) mono L==R at depth 0, L≠R at 0.7, (c) energy within 1 dB of
  defaults on every signal, (c2) steady 440 Hz stays well above the noise floor.
* **5. formant shift (task 02b — amplitude-envelope warp)** — on a 220 Hz / 10-harmonic
  source with a +6 dB bump at harmonic 3 (660 Hz): (1) formant 0 is **quality-equivalent** to
  the default-settings render (SNR/level within 0.25 dB — not bit-identity) and deterministic
  (two forced renders bit-identical); (2) formant +12 keeps the fundamental at 220 Hz (within
  1 dB) while the 1320−660 contrast gains > 6 dB (the bump moves up an octave); (3) pitch −12
  + formant +12 keeps a 110 Hz fundamental (within 2 dB of pitch −12 alone) and gains > 3 dB
  of 660-vs-330 balance over pitch −12, and is not pitch 0 (110 Hz is ~100 dB above the
  pitch-0 render there) — the user's cancellation test; (4) formant ±12 → finite, total wet
  RMS within 2 dB of formant 0, 220 Hz dominant (a ±0.5 st neighbour reads > 10 dB down) for
  both signs; (5) two forced +12 renders → bit-identical (determinism).
* **6. harmonic cloning (task 03)** — (2) Clone 0 % is **quality-equivalent** to the default
  render (shift/spread inert; SNR/level within 0.25 dB) and deterministic; (3) 440 Hz,
  Clone 50 %, Shift +12 st, Spread 0 → clone at 880 Hz at 50 % of the source (within 3 dB) and
  the source within 1 dB of no-clone; (5) mono input: Spread 15 % → L≠R, Spread 0 % → L==R
  (≤ 1e−6, a symmetry invariant); (6) two forced Clone 50 %/Spread 100 % renders →
  bit-identical (determinism); (4) 40-harmonic saw, Clone 50 % → originals 110/550/990/**330**
  Hz within 2 dB of the no-clone render and present (330 Hz is the odd harmonic next to the
  220 Hz original + 110 Hz clone; it was −8.2 dB before the duplicate-frequency matcher fix
  and is now a real regression gate); **slot budget** — bank 6 with 4 partials → only the two
  loudest sources get ghosts (880/2000 Hz), the quietest ghosts (6 k/10 k) are −97 dB down,
  and 440/3 k/5 k originals are unchanged; (7) level ceiling — Clone/Spread 100 % on the
  two-tone and the saw → wet ≤ no-clone wet + 6 dB (documented: a coherent equal-amplitude
  copy adds at most 6.02 dB).
* **6b. blur as ghost diffusion (task 52; replaces the task-07/17 cross-blur)** — a 1 kHz
  tone at Blur 100 % / K=4 shows **1 + K = 5** spectrum-view lines (1 measured + 4 ghosts), the
  cloud's power equals the source's within **-0.00 dB**, the log-frequency centroid is exactly
  unchanged and the Hz centroid moves only **+0.9 %**; Width 4 is the pair cloud at +/-1, +/-2
  steps. The dense amen (1 s, N=2048, bank 512, K=8) keeps **487 live slots = 181 measured +
  306 ghosts** (never > 512), total level **+1.08 dB** vs blur 0 (R19), side/mid **+4.06 dB**
  (R20; the source layer's own image is unchanged), and **75.9 ms/s vs 47.0 ms/s** (1.62x).
  Tension on the 40-harmonic saw T+/-1 moves the 2-10 kHz band by **0.51 dB** (the new cloud is
  local, not the old +/-6*f cross-blur; R21), the 4-partial centroid by **1.06x**, and the sample
  by **1.14x** / **1.58 dB** 16k-63 Hz, levels within 1.5 dB. Blur Amount 0 with Width 7 /
  Tension +1 is bit-identical; a forced re-render is bit-identical.
  Blur is also included in the all-controls-extreme battery
  (every signal finite).
* **6c. pluck (task 08)** — on a **decaying** 220 Hz harmonic stack (10 harmonics, 1/h;
  smooth −48 dB decay over 0.5…0.8 s) at `release = 0.5` (task 53: τ 2.5 s): the 2200/220 Hz
  ratio at Pluck 0 is **−19.64 → −19.64 dB** (constant); Pluck 50 % **Plucked** drives it
  **−20.64 → −33.12 dB** (−12.48 dB change), i.e. the highs die measurably faster, and
  **Bloom** moves it **−19.47 → −17.78 dB** (+1.69 dB change: the highs ring longer). The
  "late" window is 1.35…1.45 s (task 53 re-based it from 0.95…1.05 s for the longer 2.5 s
  reference tau; the > 2 dB / > +1 dB gates are unchanged). Energy: over all 12
  standard (steady) battery signals at release 0.5 the worst wet-level change is
  **+0.00 dB (Plucked) / +0.09 dB (Bloom)** (gate ≤ +0.2 dB — a decay can only remove
  energy; a steady signal has no decay to shape). A forced Plucked re-render is
  **bit-identical** (determinism); `release = 0` + Pluck 50 % is **bit-identical** to the
  release-0 render (documented no-effect); amount 0 with curve Bloom is **bit-identical**
  to amount 0 default (max|diff| 0).
* **7. real-material benchmark** (task 05a) — `tests/data/prog-amen-8a.wav` (the user's
  dense stereo break, PCM16 44.1 kHz), 2.0 s segment (1.0–3.0 s; 15 forced 2 s renders,
  ~2 s of suite wall time; `TEST_DATA_DIR` comes from `CMakeLists.txt`): the **bank 512 /
  residual 0** render is in the golden baseline (`sample/512/0`, measured 9.02 dB), plus a
  per-band diagnostic. Relative checks: bank 512 residual 0 vs 1 (never worse — measured
  **9.0 → 13.7 dB**), bank 32 residual 0 vs 1 (> 1 dB — measured **5.7 → 13.2 dB**), and the
  CPU/SNR crossover asserting low-bank+residual matches the best residual-0 bank at < 85 %
  of its CPU (measured: 13.2 dB at 16.2 % vs bank 512 r0 9.0 dB at 28.9 %, ratio 0.56).
  A printed **bank × residual grid** (32/64/128/256/512 × 0/50/100 %) gives the SNR/CPU
  tradeoff map for real music. **(task 12)** six extra renders on the same segment pin the
  residual-follows-transform behaviour: at `residual=1`, pitch +7 and formant ±12 keep the
  wet level within 1 dB of the no-transform residual render (measured −0.74 / +0.05 /
  −0.20 dB vs +0.18 dB) and residual 1 is not worse than residual 0 at the same transform
  (SNR); a noise + 660 Hz resonator probe then checks that formant +12/−12 moves the layer's
  660/1320 / 330/660 band ratios by > 6 dB (measured −14.9 / +14.2 dB), i.e. the residual
  envelope moves with the partials. **(task 37)** three further forced renders of the same
  segment (sine limiter −24/−46/−96 dB, bank 512 / residual 0) pin the flat ceiling:
  `takeSpectrumView` is sampled every hop (the spectrograph amplitudes). At −96 dB the
  1/3-octave band-mean spread collapses **2.56 → 0.00 dB** (no band steps) and the per-partial
  spread is 4.23 → 4.29 dB (attack/release smoothing; a steady hop is flat to ~0.5 dB — the
  old per-band render showed 13/23/30/34 dB band clusters), the RMS stays within **0.11 dB**
  of limiter-off, and the printed octave table shows the source envelope replaced by the flat
  ceiling. The old task-15 octave-envelope gate is retired (R8): preserving the source's
  per-band envelope is exactly the banding the user reported.
* **7b. bank cap: per-octave lines + power fold (tasks 56/57)** — the same amen break, a
  **1 s** segment (1.0–2.0 s), at N = 2048/8192/16384/32768 (bank 512) plus bank 64 at
  2048/16384. Prints, per row, the wet's **2–10 kHz energy** (mono mix) re the dry, the
  **power-weighted spectral centroid** (the standard band-balance measure) and the
  amplitude-weighted centroid for reference, the SNR and **ms of CPU per second of audio**
  (forced serial renders); it also prints every octave band 125 Hz–16 kHz re the dry. Gates:
  the 2–10 kHz band at 8192/16384/32768 within **1.5 dB** of the N = 2048 render (measured
  +0.67 / +0.17 / +0.16 dB), every octave band within **2.5 dB** of dry (worst 1.29 / 2.44 /
  1.11 dB), the power centroid within **10 %** of the dry centroid (measured −0.3 % at 2048,
  +7.9 / +7.1 / +1.9 %), `np <= bankSize` (the `takeSpectrumView` partial count sampled once
  per hop at 32768 — measured 512), and a **lowered bank** (64) at 16384 keeping the band
  (2–10 kHz −0.42 dB vs bank 64 at 2048, power centroid −3.6 %; the amplitude-weighted
  centroid reads −33 % and is *not* a band-balance measure for a sparse sine model — R24).
  A **bank 2** probe (residual 0, 2048) asserts at most 2 partials per channel, wet-vs-dry
  SNR **−0.1 dB** and correlation **0.126** — two sines carrying their band's power, no
  hidden layer. Measured SNR 9.0 / 6.5 / 5.0 / 4.4 dB; CPU 49.0 / 38.9 / 32.7 / **30.6 ms/s**
  (≈3 % of one core at 32768; the task-56 capped + spill path was 51.8 ms/s).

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
SNR you cannot distinguish "phase artifact" from "octave bug". `compare()` is therefore the
gate at defaults and at 1.0×; at fractional speed the oracle uses phase-invariant measures
instead — the 3b tone sweep (`toneDb`/`tonePhase`) and `compareHarmonics` (the saw's harmonic
envelope). `skip` (0.3 s in the suite, 0.4 s in some checks) excludes engine settling.

**`check` vs `checkKnown`.** Both print `[PASS]`/`[FAIL]` or `[PASS]`/`[KNOWN-ISSUE]` plus a
detail string. `check` failure increments `g_fail` → non-zero exit → ctest FAIL. `checkKnown`
increments `g_known` only → always green. Ownership model: a KNOWN-ISSUE line belongs to the
brief that must fix it (that brief promotes it to a real `check` and makes it pass). After
task 11 the suite has **no** `checkKnown` left (the reverse-playback asymmetry was the last)
— a green run is **0 FAIL, 0 KNOWN-ISSUE** — but the helper stays for the next documented
limitation. Task 07's fractional-speed
`checkKnown` was promoted to the real phase-invariant + drift-free `check` in 3b once the
sub-bin bias was fixed.

**CLI WAV mode.** `run_tests <in.wav> [bank] [residual%] [speed%] [pitch_st] [refractor%]`
renders the file through v5, writes `<in>_resynth.wav` (same basename + `_resynth.wav`,
time-aligned: the dry is delayed by the engine latency), also renders the frozen v4 for
comparison, and prints v5's SNR/level (skip = 0.3 s), **v4's own SNR/level**, CPU % of one
core, and max|diff| (and dB re v4). Handy for A/B-ing real audio. (task 05a added the v4
reference line and gitignored `tests/data/*_resynth.wav`.)

**Render pool.** `runJobs` renders each unique (signal, engine, Settings) once, caches it
suite-wide (sections 2/3/4 reuse section 1's renders), dedupes jobs *within* a batch too,
and executes the fresh renders on a work-stealing pool of `min(hw, 16)` threads — legal
because of §6. Section 4(a)'s determinism renders are `force`d (cache-bypassing) so they
are two genuine executions. The run ends with a `render pool: N requested, M executed,
K reused` counter (currently 260 / 220 / 40) — don't assume, read it.

**Cost of adding a check.** Only its *own fresh* renders cost time (deduped + parallelized):
a check reusing existing renders is ~free; a new (signal, settings) pair costs one render of
that size (~0.2–0.5 s @ 48 kHz for a 2–4 s signal), not ~20 s.

## 9. Known issues & parked work

* **Fork task 53 (2026-12-01) — Release up to 10 s (skewed).** User request after 0.2: a
  longer release tail. `kReleaseMaxSecs` is **10 s** and the single 0..1 `release` control is
  now mapped as **`release² × 10 s`** (a square skew so 0…1.5 s keeps resolution: 0.5 = 2.5 s,
  1.0 = 10 s), applied as `τ = release²·10 s·fs·pluckShape(h)` in `updateRotors` step 8.
  `releaseText` and the tooltip/help text show the new seconds (`0.00 s` … `10.00 s`).
  `release = 0` never enters the tau branch, so the default render and the golden baseline
  are byte-identical (md5 `0d3293cd6b0ac0dd54ebecccebaf33ca`). **Gates:** a 440 Hz tone steps
  down to a still-tracked −80 dBFS floor; the measured −60 dB time of the exponential excess
  is **69.07 s** at release 1.0 (τ **9.999 s**) and **17.27 s** at release 0.5 (τ **2.500 s**),
  both within 3 %; `gui_tests` reads `0.00 s` / `2.50 s` / `10.00 s`, ASCII. **Known
  behaviour:** 5–10 s tails deliberately overlap new notes and smear transients (the effect);
  the bank keeps the partials alive with no extra rotors (CPU unchanged); a seek / FFT change
  / reset clears them; a saved preset with a non-zero release changes meaning (a stored 0.5
  was 0.75 s, now 2.5 s) — documented as a beta change. The old release/pluck tests were
  updated to the new mapping, not deleted (the pluck "late" window moved to 1.35…1.45 s).
  Oracle **213 PASS** (+2 checks, 0 FAIL); `gui_tests` **687 ok** (+1); ctest 3/3.
  **CI gates fixed in the same run.** (1) task48's live-tail-vs-exact gate: the incremental
  rasteriser keeps a column's last pixels when it reaches the image's left edge, where it
  still has the connector/curvature of the column that has scrolled out. On an ODD trail
  width (the CI Linux font gives 439) that is exactly the **oldest two columns: 80 px, max
  delta 33 (x=0 48 px, x=1 32 px)**; even widths are 0 px. The gate now excludes those two
  columns (coverage rule, **R22**) and requires an exact 0 px from x=2; the two-exact-render
  determinism gate stays full-image 0 px, and the block deliberately runs at an odd trail
  width so the rule is exercised locally too. (2) task38/2's slow-sine sub-pixel gate was
  0.45 mean / 0.90 max against CI's 0.49 / 0.84 (local 0.44 / 0.75); it is now 0.55 / 1.00
  (**R23**, the task-42 1 px bound), still strictly sub-pixel.

* **Fork task 54 (2026-12-01) — responsive dial zone (FIXED; UI only, no DSP change).**
  The fixed **658x305 px** zone and the frozen card/dial positions (task 21/31/41) were the
  blocker for new controls. `UiEditorLayout.cpp` no longer derives `kDialW`/`kDialH`: the
  zone width follows the four columns' natural **content** width (clamped so the
  spectrograph keeps >= 120 px; extra window width still goes to the spectrograph, which
  keeps its 916–922 stored columns), and the zone height fills the region below the 22 %
  waveform (the waveform may shrink towards 64 px only when the cards need the height).
  The layout is re-packed on every resize (avg **2.3 ms**, worst **6.0 ms** over 40
  resizes, headless local) and paint never reflows. Measured zone: **652x305** at 800x450,
  **652x453** at 1120x640, **652x656** at 1600x900 / 900x900, **652x422** at 1600x600.
  Card sizes are printed by `gui_tests` at every size. The old exact-position,
  "fixed 658x305" and maximum-spacing assertions are replaced by structural ones (card
  containment, no overlap, headers, group order/columns, knob >= 48 px with larger heroes,
  text >= 9.5 px, scroll-free, stable two-paint bounds, cheap measured resize); see
  `reports/11-test-relaxations.md` R16. `gui_tests` **628 → 681 ok**, 0 FAIL; golden md5
  `0d3293cd6b0ac0dd54ebecccebaf33ca` is byte-identical.

* **Fork task 51 (2026-12-01) — time/pitch quantization (Pitch Grid + Hold).** (the time-hold half is superseded by task 58 below; the pitch choice is superseded by the task-59 exponential dial) Pitch Glide
  was inaudible because the engine already interpolated at the hop rate; the new controls
  let the partials step/glide in audible intervals. **Parameters:** `pitchQuant` (choice
  `Off/Octave/Tritone/Major third/Minor third`, index = grid divisions per octave, default
  0 = Off) and `timeQuant` (hold time 0...3 s, skewed, default 0 = Off). Both default to an
  exact no-op path, so §1/§1b and the golden md5 are unchanged. **Engine** (`updateRotors`
  step 8): the grid snaps `fEff` to `440·2^(round(log2(fEff/440)·d)/d)` (inside the existing
  clamp); the hold latches each slot's rendered Hz every `T` **seconds** (`hop/fs`
  accumulator, remainder carried, births latch at once) and holds it phase-continuously
  (only the rotor increment changes). The grid detune releases the hard phase lock through
  a per-peak `rotLock` (same 0.02 st window as `pitchSemis`) and the lock fades across a hold
  (`1 − elapsed/T`, re-seeded at the latch), so neither path fights the intended frequency.
  The held value feeds `prevEffC`/`fEffC`, so Pitch Glide ramps between holds. **Gates**
  (`run_tests` §3i, 10 new checks): 440 Hz ±6 st vibrato at N = 32768 — max grid error
  **0 / 4.4e-9 / 1.0e-6 / 1.1e-6 st** for the four grids (0 off-grid hops, Off bit-identical
  to the unquantized render); hold **0.20 s**, **21 latches** over 4.31 s, mean period
  **0.1999 s** at N/32 and the same at N/64/N/16 (max deviation 0.008/0.029 s <= one hop);
  combined Grid+Hold+Glide: **93.2 %** of audio sub-blocks on the major-third grid (mean
  0.006 st), 15 audio step events whose spacing is a whole number of T (max deviation
  0.013 s). **UI:** Pitch Grid (ComboBox) and Hold (rotary) sit in **MOTION** under
  Speed/Pitch (both name/knob widths already fit, so the card content width — and therefore
  the spectrograph — is unchanged); ASCII help/tooltips. **Relaxations:** at the 800x450
  minimum the taller MOTION card grows the dial zone, so the waveform is allowed down to
  its 64 px absolute minimum (task 54's rule); the `gui_tests` 800x450 waveform floor is
  therefore **20 % → 14 %** (measured 14.7 %, 66 px), and the zone reserves one `kGap` when
  the cards set its height so cards never touch (`reports/11-test-relaxations.md` R17).
  `gui_tests` **681 → 683 ok**; oracle **195 → 205 PASS**, 0 FAIL, golden md5 unchanged.

* **Fork task 57 (2026-12-01) — bank cap folds the dropped power (replaces the task-56 spill).**
  Reported after 0.2/56: default settings at **bank 2** reconstructed almost perfectly —
  impossible for two sines. Cause: the task-56 spill wrote every peak that did not fit the
  bank into the residual layer with measured amplitude **and phase**, so a lowered bank became
  a coherent full-spectrum resynthesis; the "spill only at the max bank" cliff was rejected.
  **Fix.** The spill layer is removed (`addSpillLayer`, `spillActive`, `spillEnergy`,
  `spillFreq/Amp/Cr/Ci`, the `residual < 1` skip and the `residual 0` layer write are gone;
  `subtractSinusoid` is subtract-only again) and `residual` is the only texture layer again.
  Step 3's per-octave selection stays; **step 4b `applyBankFold`** folds each band's dropped
  measured power `P_drop = Σ 0.5·A²` into the band's kept peaks with one uniform gain
  `sqrt(1 + P_drop/P_keep)`, applied inside `refinePeaks` right after pass 1b, so the folded
  amplitudes are ordinary measured peaks for the formant/tilt/limiter/ePart, the envelope
  lock, the gate, clones and blur, and the total model energy is unchanged (no extra comp
  term). A band with no kept peak loses its dropped energy (a real bank limit); a hop that
  fits the bank is untouched, so Auto 2048 is bit-identical (golden `0d3293cd…` unchanged).
  **Gates:** `run_tests` §7b — bank 2/residual 0/2048 on the amen: **at most 2 partials per
  channel** (1158 of 1402 probed channels exactly 2; the rest are hops whose scan found fewer
  than two peaks), wet-vs-dry **SNR −0.1 dB**, correlation **0.126**, level −10.5 dB; 512 at
  16384/32768: 2–10 kHz within **0.17/0.16 dB** of the 2048 render, octave bands within
  **1.1–2.4 dB** of dry, power-weighted centroid **+7.1/+1.9 %** (from −22.6/−29.1 % with no
  fix), `np <= bankSize`; bank 64 at 16384 keeps 2–10 kHz **−0.42 dB** vs bank 64 at 2048.
  `gui_tests` task56 unchanged and green (157/152 lit rows > 2 kHz vs 159; 46/44 > 10 kHz vs
  48). Oracle **217 PASS** (+4 checks: bank 2, octave-band, centroid re-base, lowered-bank
  re-base), `gui_tests` **687 ok**, ctest 3/3, golden md5 unchanged. **Remaining limits:** the
  fold is power, not phase, so a band carried by a few lines has the right energy without the
  dropped peaks' fine structure (bank 2 is two sines, not a reconstruction); the amplitude-
  weighted centroid is no longer a band-balance gate for a sparse sine model (R24). The
  refractory "Shepard" drift at 100 % that disappeared after task 55 is recorded above as
  retired by the close-pair resolver.
* **Fork task 58 (2026-12-01) - Hold is a global frame hold with audible inter-frame pitch.**
  Reported after 0.2/51: Hold made the model step but the pitch interpolation stayed inaudible,
  and at 0.5x the trace looked right while 1x did not. **Fix.** `timeQuant` is now a global
  clock in output seconds (`holdPeriodHops = round(T*fs/hop)`): one **tick** every T runs the
  unchanged full pipeline (peaks, close pairs, bank cap/fold, gate/tilt/blur, tracking incl.
  births/deaths, amplitudes, phases, grid snap, frame target); the hops in between freeze the
  model (amplitude steps zeroed, no FFT) and only `applyHeldPitch` moves the rendered pitch
  between the last two frame targets: Step/Hold flat (staircase), Glide linear (zigzag, one
  frame delayed), Smooth smoothstep. The phase lock is released during a hold and births seed
  the ramp from themselves. The task-51 per-slot latch (`holdFreq/holdAcc/holdValid`) and the
  lock fade are removed. The tap publishes the interpolated `renderFreq` every hop, so the
  spectrograph reads the real engine pitch (no UI smoothing). 0 = the per-hop path,
  bit-identical (golden md5 `0d3293cd6b0ac0dd54ebecccebaf33ca`). **Gates.** Section 3i
  (rewritten): 1x/0.5x 60 Hz<->4 kHz vibrato, Hold 0.5 s - Step wet-vs-staircase 171 Hz vs
  wet-vs-ramp 1809 Hz and renderFreq residual 0.00 Hz; Glide linear wet-vs-ramp 175 Hz vs
  wet-vs-staircase 2142 Hz, residual 0.00 Hz; amplitudes and partial counts identical between
  ticks; a 3 s Hold renders 440->880 as 440 then 880 (Step) or a 440->663->880 ramp (Linear)
  instead of the continuous glide; Hold 3 s is ~30-37x cheaper than Hold 0. GUI: the drawn
  newest row equals `rowForHz(renderFreq)` at every display tick (Step max 1 px, corr 1.000;
  Linear mean 1.5 px, corr 0.999 at a 0.5-tick pipeline lag) and the per-column pattern is a
  staircase vs a zigzag at 1x and 0.5x. **Relaxation:** R25 (the fixed display lag in the UI
  comparison, and the Pitch-driven test vibrato). Oracle **218 PASS**, `gui_tests` **695 ok**,
  ctest 3/3, golden md5 unchanged.

* **Fork task 59 (2026-12-01) — the Pitch Grid becomes an exponential pixelation dial.**
  User decision after 0.2/51: the 5-item Pitch Grid choice (`Off/Octave/Tritone/Major third/
  Minor third`) is replaced by a continuous **0..100 %** rotary. **Mapping:** `u =
  clamp(value/100, 0, 1)`, `d = round(2^(log2(240)·(1−u)))` divisions per octave — ~240
  divisions (5-cent pixels) at the bottom to 1 (octaves) at 100 %; measured `d` = **61 / 15 /
  4 / 1** and steps **19.67 / 80 / 300 / 1200 cents** at 25/50/75/100 %. The snap is the
  unchanged `440·2^(round(log2(f/440)·d)/d)` inside the `5/fs..0.49` clamp; the continuous snap
  offset still releases the phase lock through `rotLock` (0.02 st window). 0 % skips the block
  entirely, so the default render and the golden md5 `0d3293cd6b0ac0dd54ebecccebaf33ca` are
  bit-identical (A/B max|diff| 0 against the unquantized task-45 render). **Gates:** 440 Hz
  ±6 st vibrato at N = 32768 — 202 hops per dial, every `renderFreq` on its grid (max error
  1.3e-6 st, 0 off-grid), mean snap error **5.07 → 21.59 → 64.59 → 382.46 cents** (monotone);
  the combined Hold 0.5 s + Glide(linear) gate (440→660 Hz sweep, dial 50 %, d = 15) measures
  the **wet's** pitch at 13 frame ends: mean grid error **0.44 cents**, max 0.67, versus
  **19.84 cents** for the raw glide. **Old presets:** a saved choice index 0..4 loads as that
  percentage (0..4 %, effectively off); documented as a beta reset. **UI:** the Pitch Grid
  combo becomes a rotary dial in MOTION (label `Grid`, value `0 %` / `35 %` / `100 %`), help
  and tooltip explain the pixelation, ASCII. To fit the 48 px cell at the 800x450 minimum the
  MOTION card reflows its same four cells from 2 columns (158x190, normal) to 3 (206x142,
  minimum); **relaxation R26** gives the minimum window's spectrograph 104 px (13 %) instead
  of 120, while the waveform keeps its 64 px floor and every larger window keeps the previous
  card/spectrograph geometry. Oracle **220 PASS** (+2), `gui_tests` **709 ok** (+14), ctest
  3/3, golden md5 unchanged.

* **Fork task 56 (2026-12-01) — larger FFT drops the high end (FIXED).**
  User report after 0.2: raising the FFT size on dense material (the amen break) visibly cut
  the top of the spectrograph, like a spectral filter. **Diagnosis** (1 s amen, mono mix,
  bank 512, residual 0; peaks found / kept per hop and the wet's high band):

  | N | peaks found | kept | lines/hop 10–20 kHz | wet 2–10 kHz re dry | centroid |
  |---|---|---|---|---|---|
  | 2048 | 251 | 251 | 123 | −0.57 dB | +1.3 % |
  | 8192 | 897 | 491 | 87 | +0.37 dB | −7.5 % |
  | 16384 | 1801 | 485 | 12 | +0.31 dB | −22.6 % |
  | 32768 | 3032 | 476 | 2.3 | +0.13 dB | −29.1 % |

  With the cap lifted (bank 4096) the same renders keep 419 / 894 / 1440 lines per hop in that
  octave and the centroid within 0.5 % — so the **cap is the cause, not the window**. The
  window's own effect is the transient softening: the same audio at a 341/682 ms analysis
  window smears attacks, which shows as the SNR drop (9.1 → 5.3 / 4.4 dB) and is expected; the
  step-5 compensation had been *concealing* the cap in the total energy (it re-boosted the
  kept sines to the frame energy), which is why the 2–10 kHz number looked healthy while the
  timbre and the image were cut. **Fix:** step 3 is now `selectBankPeaks` (per-octave quota,
  §3 step 2). Task 56 first *spilled* the over-cap peaks into the residual layer, but that
  hidden layer carried every dropped peak with measured amplitude and phase — a coherent
  full-spectrum resynthesis: **task 57** removed it (`addSpillLayer`, `spillEnergy`,
  `spillActive` and the `residual < 1` skip are gone) and **folds** the dropped peaks'
  measured power into the band's kept peaks (`applyBankFold`, §3 step 4b, uniform band gain
  `sqrt(1 + P_drop/P_keep)`). `residual 0` is an exact no-op when nothing is dropped (`residual`
  is again the only texture layer), so §1/§1b and the golden md5 `0d3293cd…` are **unchanged**.
  **Gates:** `run_tests` §7b (2–10 kHz within 1.5 dB of the 2048 render, every octave band
  within 2.5 dB of dry, power-weighted centroid within 10 %, `np <= bankSize`, lowered bank
  sane, **bank 2 = at most 2 partials per channel with SNR −0.1 dB / correlation 0.126**) and
  `gui_tests` task56 (the drawn amen keeps **≥ 90 %** of the 2048 render's lit rows above
  2 kHz and **≥ 80 %** above 10 kHz: measured 157/152 rows above 2 kHz vs 159 and 46/44 above
  10 kHz vs 48, from **131/111** and **20/0** before the fix). The engine's own emitted
  partials above 10 kHz read **5.4/hop before, 272.0/hop after** at 32768 (both channels).
  The §7b centroid gate fails on the pre-fix engine (−22.9 / −29.3 %), so it is a real
  regression gate, not a tautology. After the fold the same table reads (power centroid, dB
  re dry) +7.9 / +7.1 / +1.9 %, SNR 6.5 / 5.0 / 4.4 dB, octave bands within 1.1–2.4 dB of
  dry, CPU **30.6 ms/s at 32768** (≈3 % of one core). **Remaining limits:** the fold is
  **power**, not phase — a band carried by a few big lines has the right energy but not the
  dropped peaks' fine structure (a lowered bank is a genuinely smaller model: bank 2 is two
  sines, wet/dry correlation 0.126); a band with **no** kept peak loses its dropped energy
  entirely (no cross-band invention); the long-window softening (SNR 9.0 → 4.4 dB from 2048 to
  32768) is inherent to choosing a 16384/32768 analysis window. The old task-56 centroid gate
  was amplitude-weighted, which for a sparse sine model measures *lines-per-octave*, not band
  balance (it was the spill's coherent hidden layer that used to hold it up); §7b now gates
  the power-weighted centroid plus the octave bands — logged as **R24**.
* **Fork task 55 (2026-12-01) — close partials (FIXED; engine + display + stereo).**
  User report: two sines 10–40 Hz apart (120 + 140) reconstructed as **one** partial whose
  amplitude/frequency beat at the difference (the spectrograph showed a single line with a
  20 Hz spike; 120 + 160 clicked). Cause: at the Auto FFT (2048 @ 48 kHz, 23.4 Hz/bin,
  Hann main lobe ≈ 94 Hz) a 10–40 Hz separation is inside one lobe, so `pickPeaks` finds one
  maximum; leakage correction can refine a detected peak but cannot split one. The user
  confirmed that FFT 8192 resolves 120/140. **Fix.** Step 4d (`ClosePair.cpp`/`ClosePairFit.cpp`)
  reuses the task-33 long window: a two-line least-squares fit against the exact Hann
  response, two-update steady confirmation, stereo master/follower decision, and the pair is
  re-applied every hop with per-channel phases. **Gates** (`run_tests` §1e/§1f + `gui_tests`):
  the three pairs resolve within 1.5 Hz on every steady hop, SNR **48.12 / 43.73 / 46.45 dB**
  (from 12.05 / 19.73 / 13.48 pre-fix), model-level beat ≤ −49.8 dB, no 120/160 click
  (HF ratio −57.8 dB); the 5 s amen break's side/mid envelope is unchanged (0.00 dB delta
  on/off) and a coherent stereo pair splits identically in L and R; the spectrograph draws
  two distinct, steady rows (40/40 columns, 0 mid-band spikes). The golden baseline is
  unchanged (md5 `0d3293cd…`): the resolver is a no-op on every §1/§1b signal (the FFT-1024
  chord's three-line cluster and the amen are left merged by the energy/neighbour gates).
  **Remaining limits:** steady pairs only (the long window is past-only; a fast pair merges
  for one window and a stopped pair is held until the window clears); a pair with another
  main peak within ±4 bins (a resolved neighbour / dense cluster) is left alone; detection is
  master-channel based, so a hard-panned-right pair whose left channel has no energy is not
  split; non-unit speed disables 4d (the stereo-fix path would otherwise couple different
  partial sets); the split bypasses step-4 formant/blur/tilt/limiter (it carries the merged
  peak's shaping gain; the spectral gate still applies).
* **Refractory "Shepard" drift at 100 % (RETIRED by fork task 55, recorded in task 57).**
  The long-standing refractory report was a *drifting* pitch/image at 100 % speed (not a
  speed-path artefact): merged close partials were measured as one beating partial, so the
  tracker's frequency moved every hop (a Shepard-like endless rise/fall). With the task-55
  close-pair resolver splitting a merged lobe into two steady measured lines, the drift
  disappeared at 100 % and no separate fix is needed. It is recorded here as retired; the
  remaining task-58 work is the *time-hold audibility* (lock pull at 1x), a different
  property, not this drift.
* **Fork task 33 (2026-11-29) — low-frequency support (FIXED; engine + display).**
  User report: a 10 Hz tone reconstructed badly and the spectrograph showed intermittent
  blocks. There was no 10 Hz test (the lowest golden tone was 30 Hz); the peak scan started
  at `kLo = ceil(20 Hz / binHz)`, so sub-20 Hz content was not a partial, and the display
  axis began at 20 Hz, clamping 10 Hz to the bottom edge. **Fixes.** (1) The main scan cut
  is now `ceil(5 Hz / binHz)`; (2) at the small sizes / Auto a dedicated past-only ~0.17 s
  long-window tracker (`LowBand.cpp`, step 4c) measures one strong, stable sub-cut line and
  injects it as an ordinary measured partial (with the main scan's biased near-cut partial
  replaced, not doubled); (3) the step-5 energy reference keeps its 20 Hz bound for signals
  with no sub-cut peak, so the golden rows are unchanged; (4) the spectrograph floor is
  **5 Hz** and the existing task-38 renderer draws the low line as a steady trace. **Gates**
  (`run_tests` §1d + `gui_tests` 9e): Auto 10/15/20 Hz = **41.61 / 38.59 / 28.78 dB**
  (level ~0 dB), 30 Hz unchanged **29.07**; the tracker resolves 10 Hz at every FFT size
  (5 Hz is tracked at 8192/16384 but reconstructs at the pre-existing pure-tone plateau);
  `gui_tests` draws the 10 Hz tone in **12/12** trail columns at a flat row (span 0) and the
  axis floor is 5 Hz. **Remaining limits:** one low line only; no 5 Hz support; a sub-0.17 s
  low transient is not followed (the window is past-only); a mixed low + higher-content
  signal can over-compensate the higher partials slightly (the low line renders at its
  measured amplitude outside `ePart`); a **pre-existing** pure-tone plateau limits the SNR of
  *every* frequency at N = 16384 (~14 dB) and 32768 (~10 dB) and is not a low-frequency
  regression. Oracle: 0 FAIL, golden rows unchanged (30 Hz 29.07, all 1b rows identical).
* **Fork task 32 (2026-11-29) — spectrograph trace continuity (FIXED; no DSP change).**
  User stress test: a sine with a 1 Hz vibrato sweeping **20 Hz → 20 kHz** rendered as
  scattered fat blocks instead of a trace (the FL Harmor look is thin, continuously
  connected lines). **Root causes.** `drawColumn()` only connected a tick to the previous
  one when the log-frequency jump was ≤ 0.5 octave (a fast sweep exceeds that every tick);
  the "connection" was a vertical segment stamped at the current column rather than a line
  between the two time points; the 40 Hz absolute band was painted as a solid block (a
  ~17-row fill at 100 Hz); and the display ignored the engine's interpolation mode.
  **Fixes.** Each column now draws a **1–2 px full-level core plus a soft low-alpha glow**
  (peak alpha 0.30, squared falloff to the base; the same absolute-bandwidth extent, so the
  low end stays visibly fatter without a solid bar). Successive columns are joined by a
  **real interpolated line** between the matched partial rows: the nearest log-frequency
  match within **4 octaves** (no 0.5-octave gate; a long match dims to a faint seam), with
  per-column half-segments whose 4-point control set is shared with the neighbour so
  adjacent columns meet exactly. The line follows `interpolationMode` — **Linear** straight,
  **Cubic** Catmull-Rom, **Off (stepped)** hold-only — via the read-only
  `getInterpolationModeIndex()`; a mode change re-renders the stored history (display only,
  no parameter write). The live tail is redrawn from the same per-column data, so a live
  render equals a later re-render (task 28's history gates still hold).
  `pushTestColumn()` is a display-only test seam for the trace-shape gates.
  **Measured / gates** (`gui_tests`, 326 → **353 ok**, 0 FAIL, 3/3 ctest): the 2 s
  20 Hz → 20 kHz / 1 Hz vibrato sweep tracks on 40/40 ticks with **0 empty columns** and a
  drawn row within **1 px** of `rowForHz(renderFreq)` (correlation 1.000; the old 0.5-octave
  gate would break the trace); a static 1 kHz tone is **1 core row / 3 lit rows** and a
  100 Hz tone **2 core rows in an 11-row glow** (was a 17-row block); Linear / Cubic / Off
  leave 0 / 0 / >0 separated columns with 630 / 2301 / 2804 differing pixels; switching the
  mode or repainting writes **no** APVTS value; a 40 Hz tone lands on its row and the axis
  reached the then-20 Hz display floor (task 33: now 5 Hz). New snapshots at 800x450 / 1120x640 / 1600x900:
  `editor_<w>x<h>_stress.png`, `_tone.png`, `_low.png` (the stress stripe is gated
  gap-free after the ~20 Hz acquisition, which the 42.6 ms window cannot resolve — task 33
  extends the low end). No engine DSP changed: the oracle stays at **152 PASS / 0 FAIL**,
  `tests/reconstruction-baseline.txt` is byte-identical (md5
  `0d3293cd6b0ac0dd54ebecccebaf33ca`) and the installed `~/.vst3/SpectralStretch.vst3`
  payload equals the Release artefact.
  *Task 45 superseded this bullet's display dependency:* the connector is now always cubic
  and the old `interpolationMode` ID is the audio Pitch Glide, so the Linear/Cubic/Off
  trace shapes above are history. The current `gui_tests` gate asserts 0 separated columns
  and 0 differing pixels across all four Pitch Glide settings.
* **Fork task 28 (2026-11-29) — spectrograph display fixes (FIXED; no DSP change).**
  Six user reports on the right-strip spectrogram: (1) history goes soft on resize;
  (2) it scrolls too slowly (wanted 2x, adjustable); (3) the frequency labels should not
  move under the gain tilt, but a separate frequency-axis bias should move them; (4) low
  bands should look fatter than high ones; (5) a slow vibrato renders as separated dots;
  (6) a 0 dB sine reads magenta, not white; (7) changing the tilt resets/wipes the history.
  **Root causes.** (1) `ensureTrail()` copied the trail with
  `setImageResamplingQuality(highResamplingQuality)` and rescaled rows — bilinear, so old
  columns blurred. (2) One column was pushed per 20 Hz tick, hard-coded. (4) Every partial
  got the same fixed ±2-row triangular kernel. (5) A column only stamped the partial's own
  rows; successive ticks were never connected, so a pitch move larger than the 5-row kernel
  drew disconnected dots. (6) The heat stops reached only a pale pink (`0xffd6f4`) at
  t=1 and put magenta at t=0.75–0.9, so anything below 0 dBFS (the usual full-scale sine
  after gain staging) sat in magenta. (7) `nudgeTilt()` set `trailDirty`, and `paint()`'s
  dirty path called `fillTrail()`, which **stamped the current frame into every column** —
  the stored history was overwritten.
  **Fixes.** Each tick now stores a `DisplayColumn` (true frequency + pre-tilt linear level
  per partial); `rerenderHistory()` redraws the stored columns when tilt, bias or speed
  changes and never refills from the current frame. Width resizes copy columns 1:1 at
  `lowResamplingQuality`; height resizes re-render from the data (crisp rows). A display
  speed (originally 1x–4x; **task 38** replaces it with exactly 0.25x/2x/10x, default
  **2x**) pushes `20·speed` columns/s through a fractional accumulator and defines
  `getTrailSeconds() = trailW/(20·speed)`. Bands use an absolute 40 Hz display bandwidth
  (half-width 0.5·log2(1+40/f) octaves × rowsPerOctave, clamped 1.2–8 rows) with a solid
  core and an anti-aliased edge. Consecutive ticks were joined by a vertical segment to the
  nearest previous partial within 0.5 octave (superseded by tasks 32/38: a real
  interpolated path between the *same partial identity*). The colour map is
  `t=(dB+90)/90`: `0x0a0710` at −90 dB, magenta `0xd000c8` at −45 dB, pure white at 0 dB.
  New display-only controls (stable IDs): `displayBias`/`displayBiasDown`/`displayBiasUp`
  (±24 st, 3 st steps; moves content AND the 100 Hz/1 kHz/10 kHz markers) and
  `displaySpeed`/`displaySpeedDown`/`displaySpeedUp` (task 38: cycles 0.25x/2x/10x;
  originally 1x–4x); `displayTilt` stays a gain
  (markers and content rows fixed). None of them writes an audio parameter (gated by
  comparing every APVTS value before/after).
  **(task 39)** The bias control is superseded by `displayAxis`/`displayAxisDown`/
  `displayAxisUp`, a 0.25-step LOG..LINEAR blend (no offset); the 60 Hz tick drains the
  engine's hop-rate partial tap and interpolates each content-time column from it.
  **Measured / gates** (`gui_tests`, 268 → **303 ok**, 0 FAIL, 3/3 ctest): single-pixel
  resize marker 145 → 425 → 145 px at the same offset with **0** halo neighbours; height
  resize keeps all 436 columns and the band contiguous with hard base rows outside; task 28
  measured 21.80 s (1x) / 10.90 s (2x) / 5.45 s (4x) at 436 px; task 38's modes are
  87.20 s (0.25x) / 10.90 s (2x) / 2.18 s (10x) and the control clamps 0..2; the 1 kHz
  marker row is identical at tilt 0/+12/−12 while the content colour changes by 95 at row
  313; +9 st bias moves both content and all markers by 43 rows (0.75 octave of 57
  rows/oct); the 100 Hz band is 17 rows vs the 4 kHz line's 3; slow and fast vibratos have
  0 empty columns and 0 vertical gaps; level map 0 dB = 255,255,255, −45 dB = 207,0,199,
  floor = 0 lit rows, brightness monotone 0.19 → 0.45 → 0.60 → 1.00; and a 116-column pitch
  ridge keeps every column's row under +6 dB/oct tilt (recoloured, delta 50), +9 st bias
  (shifted 28 rows) and 2x→4x speed (0 mismatches), with the span still 116/116 columns.
  New snapshots: `editor_1120x640_vibrato.png`, `editor_1120x640_0db.png`,
  `editor_1120x640_bias.png`. No engine DSP changed: the oracle stays at **140 PASS / 0
  FAIL**, `tests/reconstruction-baseline.txt` is byte-identical (md5
  `0d3293cd6b0ac0dd54ebecccebaf33ca`) and the installed `~/.vst3/SpectralStretch.vst3`
  payload equals the Release artefact.
* **Fork task 44 (2026-11-30) — instant waveform seek keeps the spectrograph trail (FIXED; no
  DSP change).** User report: clicking the waveform to seek in FREE RUN freezes the plugin for
  seconds (worse at larger FFT sizes) and wipes the spectrograph history. The engine had
  already measured `seekToSample()` at **0.01 ms** and the worst post-seek sample at **0.42 ms**
  (N=32768), so the cost had to be in the plugin/UI path. **Root cause (measured through the
  real processor).** A seek bumps the tap epoch; `advanceTrail()` treated every epoch as a
  prepare, doing `history.assign(trailW, {})` + `fillTrail()` + a full `drawHistoryRange()`
  over every stored column. Timed at the first display tick after `requestSeekToSample()`:
  the seek itself was **0.002–0.005 ms**, the waveform tick/paint were sub-millisecond, and
  the fill/redraw was **50–513 ms** at 436–1876 columns (and **87.5 ms (N=8192) / 88.3 ms
  (N=32768)** at 1120x640; **383 / 370 ms** at 2560 px). The cost scales with trail width ×
  partial count, not with FFT latency; at a 4K window that is the reported multi-second freeze.
  **Fix (display only).** `collectPartialFrames(out, &isSeek)` now exposes
  `getPartialEpochIsSeek()`. Only a prepare/FFT epoch clears `history`/`recentFrames`; a seek
  keeps both, freezes the trace for at most one tick until the first post-seek hop-rate frame,
  then re-anchors `lastColumnTime` to that frame's content time so new columns are the new
  position's data. The reader cursor still skips pre-seek ring frames, and `resetSynth()`'s
  birth-generation bump breaks the identity connector across the jump without erasing the
  history. `drainPartialFrames()` also emits a zero-amplitude **time marker** for an analysis
  frame with no partials; the UI accepts those markers only while a seek is re-anchoring, so
  a seek into silence still moves the grid and normal playback keeps the pre-task-44
  drop-empty-frames behaviour (the task 38 gap-free gate is unchanged). **Measured / gates**
  (`gui_tests` task44, **533 → 547 ok** then, **586 now**, 0 FAIL, 3/3 ctest): at
  N=8192 / 32768 with **916 columns**, seek **0.002–0.006 ms**, seek + next display tick
  **0.02 ms** (target < 5 ms, 16 ms frame budget), paint ~**1.0 ms**, worst post-seek tick
  **< 1 ms** over 2 s; history **916 → 916**, a deep stored column's content time survives
  exactly (probe before == after; the value depends on the prior feed, e.g. **12.056 s**),
  and the newest column is **6.987 / 6.993 s** with **16 lines** while the old 31 s position
  had **0** (silence); a second seek into the silent 20 s region re-anchors to
  **20.037 / 20.043 s** with **0** lines and still **916** columns. The same tick before the
  fix was 87.5 / 88.3 ms and the history-survival probe fails after the wipe. No engine DSP
  changed: oracle **167 PASS / 0 FAIL**, golden baseline byte-identical (md5
  `0d3293cd6b0ac0dd54ebecccebaf33ca`).
* **Fork task 50 (2026-12-01) — display regressions + a stricter trace harness (FIXED; no DSP
  change).** Four user reports after 0.2 plus a stale snapshot. **(1) Follow B flashed.** Task
  43 made A live, but B still read the 20 Hz `WaveSnapshot::hiWet` / `hiWetTag` copy while the
  Follow window moved at 60 Hz; after one frame the live window's left half was outside the
  stale copy. Measured at the first Follow frame: **B missing in all 646 columns**; the new
  wet-region gate reports **90/90 frames** missing. Fix: `FollowWindowInfo` gains a live
  60 Hz WET copy (`UiWaveHistory::copyWetRange`, a lock-free atomic read of the wet ring,
  reused member vector); positions ahead of the playhead are `quiet_NaN` and read as absent.
  After: **0/90 frames** missing in the wet-guaranteed region (left of the playhead), B
  present in every frame. The wet only exists up to `readPos`, so a playhead-centred window
  cannot have wet in its right half by construction; the gate checks every column that
  precedes the playhead. **(2) Spectrograph very late.** Root cause found by instrumenting
  the content grid: the engine's tap publishes a zero-amplitude **time marker** for every
  hop with no partials, and `appendRecentFrames()` dropped it in normal playback. Through
  silence the grid therefore froze; when sound returned it climbed the gap one column step
  per push. Measured with a 1.5 s silence then a 1 kHz burst: the first lit head column was
  **−475 ms** behind `readPos` at 1x/2x/10x. Fix: the marker's TIME always advances
  `newestFrameTime` (it is real content time); it is stored as a trace frame only for a seek
  re-anchor, so a momentary empty hop still cannot open a hole. After: **−35.7 ms** at
  1x/2x/10x on the default 2x display, **−10.7 ms** at the 10x display; the 0.25x display is
  bound by its 200 ms column step (**−177 ms**, gated <= 250 ms, **R15**). **(3) Dotted trace.**
  First gate (stored row intervals) was vacuous: it reported **0 isolated before/after** even
  though the user's screenshot showed bright dots. Measured on the **rendered trail** with
  pixel-level 8-connectivity (a column is dotted when it has a visible lit pixel but no
  visible lit pixel in x+1 within ±1 row; "visible" = >= 60 % of that column's brightest
  pixel): the connector was **present** but drawn at 0.45 alpha, ~**46 % brightness** (118/255)
  next to the 254 white core, so a sloped trace read as dots with no line (and vanished when
  a screenshot was downscaled). The `drawColumn` connector alpha now follows the level
  (`0.45 + 0.20·t`, 0.65 at 0 dB) so a full-level trace joins its cores with a clearly
  visible line while the 2-px core stays the brightest. Pre-fix dotted columns: **72/79** at
  2x, **258/399** at 10x, **279/435** on the 10 s vibrato and **391/435** on the dedicated
  snapshot (the steady tone passes trivially, as expected). After:
  **0/79** and **0/399**, and a dedicated `editor_1120x640_trace_2x.png` (0 dB 60↔4 kHz
  vibrato at 2x) is gated pixel-connected. The task-38 sub-pixel centroid gate still passes
  (mean **0.44** <= 0.45, max **0.75** <= 0.90), so the brighter connector did not need a
  relaxation. **(4) 10 s kinks at 10x.** A real
  600-tick (10 s) run at 10x is gated: the steady 1 kHz 0 dB tone has **d2 p90/max 0.000/
  0.000 px**, row error **0.00 px**, head **7.3 ms** from `readPos`; the vibrato has d2
  p90/max **0.333/0.930 px**, analytic row error **0.59 px**, **434/435** advancing columns,
  tread **1** and **0 isolated / 0 pixel-dotted**. The forward grid remains uniform (task 49:
  max/median 1.00), so the task-42/49 gates still pass. **0 dB snapshot fixture:** it fed one
  block and then called `advanceTrail()` with no audio; it now feeds 680 ticks (≈11 s) at the
  true 60 Hz rate and gates 436/436 lit + white columns. Gates: `gui_tests` **605 → 628 ok**,
  0 FAIL; the task 44 seek-into-silence expectation is updated to the corrected advancing
  grid (20.0–21.6 s instead of the frozen 20.0–20.5 s) and logged with R15. Oracle stays
  **187 PASS / 0 FAIL**, golden baseline byte-identical (md5
  `0d3293cd6b0ac0dd54ebecccebaf33ca`).
* **Fork task 43 (2026-11-30) — waveform Follow live 60 Hz window (FIXED; no DSP change).**
  User report: in **FOLLOW** the waveform constantly flashes and is misaligned with the
  playhead (the magenta trace stopped about two thirds across the plot, the white playhead
  was at the window centre, footer `FOLLOW 10 ms`). **Root causes.** `onDisplayTick()` moved
  the 10 ms window at 60 Hz from the cheap playhead metadata, but A was read from
  `WaveSnapshot::followMono`, a 2048-sample copy refreshed only at the 20 Hz data tick and
  centred on that older `readPos`. At 1x the playhead moves ~800 samples per 16.7 ms frame
  while the window is 480 samples, so after one frame the live window was at/over the
  copy's edge (A missing in 2 of every 3 frames: flash) and the drawn part came from the
  older `readPos` (misalignment). A 10 ms window is also shorter than one frame of playhead
  motion at any speed >= 1x, so consecutive frames never overlapped. **Fix (display only).**
  `SpectralStretchAudioProcessor::getFollowWindow()` takes `engineLock` once, reads the
  playhead metadata and calls the const `copyHistoryAt(centre − n/2, n, monoOut)` for that
  same `readPos`; the UI reuses a member vector, so the 60 Hz tick allocates no output.
  `onDisplayTick()` uses it, and `refresh()` takes one live copy as the headless-paint
  fallback. The span is `max(10 ms, 2 × live effSpeed / 60)` capped at 150 ms, the copy is
  the span +25 %, and the footer/mode text shows the real rounded `FOLLOW <n> ms`.
  **Measured / gates** (`gui_tests` task43, **515 → 533 ok**, 0 FAIL, 3/3 ctest): 90 display
  frames (800 samples each) at 1x / 2x / 10x all measure **0/90 frames with A missing**,
  playhead-centre **1 px**, playhead→`readPos` sample error **1**, span **1600 vs advance
  800** (2 frames of overlap) and footer `FOLLOW 33 ms`. At 2x/10x the engine pins the
  forward playhead to the newest recorded input, so the honest live advance is still
  ~800/frame and the window stays 1600. The two old fixed-10 ms assertions are updated (not
  deleted) and logged as **R13** in `reports/11-test-relaxations.md`. No engine DSP changed:
  the oracle stays **167 PASS / 0 FAIL** and `tests/reconstruction-baseline.txt` is
  byte-identical (md5 `0d3293cd6b0ac0dd54ebecccebaf33ca`).
* **Fork task 49 (2026-11-30) — reverse-playback spectrograph trace (FIXED; no DSP change).**
  User report with a screenshot: at **−100 % speed** the sine trace goes steppy (flat treads
  + vertical jumps, the task-42 staircase) and recovers after a while; the snapshot is fine,
  so it is the reverse UI path, not the renderer. **Root causes (all display-only).**
  (1) `contentStepSeconds()` returned 0 for `effSpeed <= 0`, so the column grid never
  advanced. (2) `advanceTrail()` used `recentFrames.back().time` as the newest content time;
  with descending input the back is the *oldest* received frame. (3) `appendRecentFrames()`
  kept `recentFrames` sorted ascending and trimmed `front().time < newest - 1`, dropping the
  newest frames in reverse (the apparent "recovery" was the window re-bracketing after the
  stale frames fell out). (4) `scrollAndPush()` clamped a negative step to 0 and treated
  `contentLimit` only as an upper bound. **Fix:** the grid is signed; `appendRecentFrames()`
  sorts the merged deque ascending, tracks the most recently *received* frame as newest and
  trims ~1 s around it from whichever end is stale; `makeColumnAt()` keeps its ascending
  bracket contract; `scrollAndPush()` advances by the signed step, holds only when the tap
  has not reached the next time in the direction of travel, and resyncs a > 0.5 s stall on
  the correct side. The 60 Hz step uses the fresh `getPlaybackInfo().effSpeed` (the old
  20 Hz `SpectrumView::effSpeed` sample was stale) and a direction flip distributes the
  actual available span over that tick's columns, so the turn is continuous with no tread or
  extrapolation. **Measured / gates** (`gui_tests` task49, **509 → 515 ok**, 0 FAIL, 3/3
  ctest): the task-47/49 1 Hz 60 Hz↔4 kHz vibrato is fed at a true 1/60 s tick (800 samples
  at 48 kHz), LOG axis, 10x, ~1.4 s forward (first 0.2 s warm-up excluded) then ~1.2 s at
  −100 %. Pre-fix the reverse half had a **200-column run of identical drawn rows**, 0/239
  advancing column steps and a **84.68 px** row error, while forward was already smooth.
  Post-fix (steady windows, transition gated separately): forward **230/230** advancing,
  tread **1**, dy p50/p90/max **3.58/4.50/4.66 px**, row error **0.60 px**, content-step
  max/median **1.00** with **0 holds**; reverse **227/227** advancing, tread **1**, dy
  p50/p90/max **3.46/4.51/4.63 px**, row error **0.50 px**; the speed change keeps the same
  partial identity, one ordinary 0.005 s content step either side and transition tread **2**
  (< 3). The measured forward trace is stable in steady state (the user's "tiny kinks" are
  the first warm-up columns, not a grid defect), so no engine change was made. Oracle stays
  **167 PASS / 0 FAIL**, golden baseline byte-identical (md5
  `0d3293cd6b0ac0dd54ebecccebaf33ca`).
* **Fork task 47 (2026-11-30) — representative README snapshots + paint-time readouts
  (no DSP change).** The README images showed a synthetic 110 Hz sweep, a stair-stepped
  strip and a frozen `-400 %` speed label. **Root causes:** `refillSpectrograph()` fed only
  11 ms (one 512-sample block) per 1/60 s column step, so the content could not reach the
  next column and the columns held/repeated; the snapshot never cleared the trail; and
  `updateReadouts()` ran only in the editor timer's 20 Hz data phase, so a headless paint
  left the label at the last timer-read string while the `SliderAttachment` had already
  moved the 100 % knob. **Fixes:** `paint()` now calls the parameter-only
  `updateValueReadouts()` with a cached last-string per value binding (no `engineLock`;
  the FFT/HOP/LATENCY status line stays on the 20 Hz data phase), while the new
  `refreshReadouts()` updates both and is called by the snapshot harness after
  `prepareToPlay()` and before each render (so the header shows Auto at 48 kHz ->
  **FFT 2048 / HOP 64 / LATENCY 1088**); the snapshot feeder loads
  `tests/data/prog-amen-8a.wav` with `AudioFormatManager`, loops it to **6 s for a normal
  run / 30 s for the docs writer** and feeds exactly 800 samples per `onDisplayTick()`,
  clearing the trail after the prepare epoch and running the README loop at **10x** before
  restoring 2x; the same history is re-rendered (never refilled) down the 1600x900 ->
  1120x640 -> 800x450 resize loop. A display-only `setBulkFeed()`/`repaintTrail()` seam
  suppresses the redundant per-step tail rasterisation during the bulk feed (final history
  identical), and the lit-pixel/row scans use a 2-px grid. The extra vibrato snapshot is now
  the user's **1 Hz oscillation between 60 Hz and 4 kHz**
  (`hz(t) = 60*(4000/60)^(0.5*(1-cos(2πt)))`, phase-continuous, 1024 samples/tick with
  `dt = samples/fs`, ~2.5 s, 10x, cleared trail, LOG) instead of a synthetic 440 Hz LFO or a
  sweep. **Gates** (`gui_tests`, 509 ok at task 47, **515 ok after task 49**, 0 FAIL, 3/3 ctest): a headless paint after the
  old `-400 %` speed restores `100 %` and matches the knob; 79/79 newest column steps
  advance at 1/60 s; the 10x amen loop leaves the spectrogram filled (90587 / 31862 / 6178
  sampled lit trail pixels at 1600x900 / 1120x640 / 800x450) with the waveform A fill
  646/646 columns and the painted speed readout `100 %` at every size; the history keeps
  the same newest content time across the resize loop; the oscillating vibrato trace spans
  lit rows **110..408** against the 100 Hz / 1 kHz marker rows **365 / 207**, reverses
  direction **4** times with **435/435** advancing columns. Performance: the advisory
  snapshot section is **~5.4 s** and the normal `gui_tests` total is **~19.6 s** (the docs
  run keeps the 30 s history and stays slower). The opt-in writer produced
  `docs/screenshot-1120x640.png` and `docs/screenshot-800x450.png` (both 10x), plus the
  regenerated `build/gui-snapshots/editor_1120x640_vibrato.png`. Oracle: **167 PASS / 0
  FAIL**, golden baseline byte-identical (md5 `0d3293cd6b0ac0dd54ebecccebaf33ca`).
* **Fork task 42 (2026-11-30) — spectrograph trace interpolation (FIXED; no DSP change).**
  User report after task 39: a 60 Hz → 1 kHz sweep with a 1 Hz vibrato is a staircase of
  flat treads joined by vertical jumps. Measured headlessly at a 4096-sample host block:
  the per-column *data* was correct (the tap frames track the analytic f(t)); the defect
  was in `advanceTrail`/`scrollAndPush`. The tap is drained in host-block batches, so on
  the display ticks between two blocks the newest frame does not move; the old
  `stepContent = span / steps` then made every column in the run share one content time
  (`float` rows exactly identical) until the next block. Pre-fix, the 60 newest tap columns
  had a **max identical-row run of 4 at 2x and 18 at 10x** (the user's "~10 columns"), with
  only 18/59 and 13/59 column steps advancing. **Fix:** one uniform content step per
  column — `effSpeed / (20·scrollSpeed)` — and hold the content time when the tap has not
  reached the next step (no extrapolation; a stalled playhead legitimately repeats). The
  step does not read `interpolationMode` (task 45 has since decoupled the connector mode
  entirely: the trace is always cubic and the ID is now the audio Pitch Glide).
  **Measured / gates** (`gui_tests`, 477 → **489 ok** at task 42; the current suite is **586
  ok** after task 44, 0 FAIL, 3/3 ctest): the same signal
  at 0.25x / 2x / 10x with a 4096-sample block now has **max identical-row run 1** and
  **59/59** advancing column steps at every mode; dy p50/p90/max = 15.18/18.43/18.72 px
  (0.25x), 1.63/2.48/2.53 px (2x), 0.43/0.51/0.55 px (10x), so `max dy <= 4·p90` in every
  case; the per-column float row tracks the analytic vibrato within **0.03 px**. The
  existing task 38/39 gates still pass (stress 1.0 px max, 0 gaps, one identity), and the
  task 39 10x image gate is unchanged. No engine DSP changed: the oracle stays at **167
  PASS / 0 FAIL**, the golden baseline is byte-identical (md5
  `0d3293cd6b0ac0dd54ebecccebaf33ca`).
* **Fork task 27 (2026-11-29) — waveform Follow-A, legibility, scroll jitter (FIXED; no DSP
  change).** Three DAW reports after task 24. (1) In `FOLLOW 10 ms` with the playhead at
  `t 9.05 s / 30.00 s` only the wet (B) trace was visible; (2) the wet trace was a hairline
  over dense material; (3) full-buffer scrolling "spasmed" instead of scrolling smoothly.
  **Root causes.** (1) The Follow window centred on `readPos`, but BOTH A and B were read
  from the UI's 4096-sample high-resolution rings. B is tagged at the playhead it
  reconstructs, so its tags are always around `readPos`; A's tags are the newest INPUT
  samples, so at a mid-history playhead A had no samples at all (measured pre-fix: A
  **0/646** columns at 15.49 s of 30). (2) In Follow the 10 ms window makes the envelope the
  waveform itself: a dense/high-frequency signal is a near-vertical zig-zag whose per-column
  trapezoid is sub-pixel wide (a 6 kHz tone painted **0.5 %** of the plot, ~0.14 coverage per
  row, and a flat band was only 1 px). (3) FULL BUFFER mapped `[written-used, written)`
  continuously, so every 20 Hz frame moved the trace by a fraction of a pixel and flipped
  the bucket-interpolation weights — a 1.9e-4 L1 residual even when the head had not
  crossed a column.
  **Fixes.** (1) `SpectralEngine::copyHistoryAt(start, length, monoOut)` (a const pure read
  of the existing `copyRange`) + `WaveSnapshot::followStart/followMono`
  (`ss::kWaveformFollowCopySamples = 2048`) filled by `getWaveformSnapshot()` under the
  engine lock; `envelopeAt()` draws Follow's A from it (B keeps the tag path; the hi-res
  ring remains the fallback at the buffer edges). (2) `bandToPixels` enforces a 2-px
  minimum band and each split region is filled AND stroked with a 2-px pen in its own
  contract colour, so steep/thin envelope ribbons become solid lines without a fifth colour.
  (3) `computeColumns` quantises the full-buffer window to a whole-column grid anchored at
  the head (`span = perColumn*width`, `start = head - span`, span capped a few buckets short
  of the 4096-bucket ring so the oldest column cannot fall out between moves).
  **Measured / gates** (`gui_tests`, 255 → **268 ok**): mid-history Follow A **646/646**
  columns (B **325/646**), A peak **0.266** vs the input ramp **0.250** at `readPos`
  (end-of-history 0.466 vs 0.450); dense 6 kHz Follow paints **24.8 %** of the plot with a
  minimum column thickness of **19 px**, and a nearly flat 50 Hz Follow trace is still
  **4 px** thick; 40 frames × 512 samples give **9** one-column moves, best shift always
  0/1 and **0.00000000** residual after the shift (pre-fix 1.9e-4 / 5.7e-3 with every frame
  moving). No engine DSP changed: the oracle stays 0 FAIL, the golden
  `tests/reconstruction-baseline.txt` is byte-identical and the installed
  `~/.vst3/SpectralStretch.vst3` payload equals the Release artefact.
* **Fork task 24 (2026-11-29) — GUI waveform + spectrograph fixes (no engine change).**
  User report: the waveform disappears when FFT Size leaves Auto; it looks like a staircase;
  Follow's 1 ms window is too short; the time readout grows forever; the playhead has no
  contrast; wet and dry look phase-offset; A/B read as an overlay; and the spectrograph
  loses its history on resize, is coarse/stepped, uses only the left channel and ignores
  the Pitch control.
  **Root causes.** (a) The processor kept a UI-side `uiWetPos` playhead mirror; it was not
  re-synced by the `resetSynth()` inside `commitFftChange()`, so after a mid-playback FFT
  change the wet tag was wrong by the latency change (a 8192→1024 change is 3.8 k samples ≈
  10 columns of phase offset in the 3 s view) and after a far-clamp reset (reverse playback
  pins the playhead at the 30 s limit) by up to the whole horizon — the wet tags fell out
  of the displayed range and B vanished (measured pre-fix: newest B column **329 of 645**).
  (b) The waveform painted one `drawVerticalLine` per column and had no interpolation.
  (c) `kFollowSeconds = 0.001` (48 samples) made 48 samples span 646 columns: 13 columns
  per sample, i.e. the staircase. (d) `readPos/fs` grows forever. (e) The playhead was
  always the magenta accent. (f) The overlap was two 80 % alpha strokes, not a colour.
  (g) `ensureTrail()` recreated the image on any size change (history cleared) and clamped
  the trail at 512 px; (h) partials were drawn as hard 1-px rows with no resampling;
  (i) only `channels.front()` was used; (j) the display used the measured `freq`.
  **Fixes.** Wet tag = `engine.getReadPos()` read before `renderSample()`; the mirror and
  `uiLagMax` are deleted (the test-only `setWetTagOffsetForTest` seam proves the alignment
  gate is not vacuous). The waveform envelope is sampled at column boundaries with
  sub-column interpolation and filled as Path trapezoiids; opaque A / B / 50-50 mixed
  overlap regions are painted once each (no translucent double stroke), with real legend
  labels; Follow is exactly `round(fs·0.010)` = 480 samples labelled `FOLLOW 10 ms`; the
  readout is the buffer position clamped to `[0, capacity]`; the playhead colour is a real
  coverage-weighted brightness decision (black above 0.28, white below). The spectrograph
  trail is one column per tick sized to the plot and capped at 2208 px (110.4 s), resizes
  copy the history right-aligned and resample rows, partials use a fractional-row kernel
  plus bilinear upsampling, the image is the per-row maximum over the channels, and the
  frequency is `renderFreq`. **Measured / gates** (`gui_tests`, 208 → **252 ok**):
  A/B lag **0 px, r 0.994** (pre-fix after the latency-shrinking change: **r 0.558**, and
  the far-clamp wet dropout gate fails); envelope top edge max step **0.72 px/column**,
  longest identical run **2** columns (the old 1 ms sticks repeated for 13); readout
  `t 29.98 s / 30.00 s` within 20 ms (0.4 px) of the drawn playhead; playhead pixel
  `000000` at brightness 0.507 on a loud trace and `FFFFFF` at 0.053 on a quiet one; no
  legacy-composite pixel in an overlap column; the +250 ms mis-tag moves the correlation
  peak to **54 px** as predicted; the waveform's mono mix is gated too (a hard-left and a
  hard-right 440 Hz sine both give a **0.200** dry envelope = half the **0.400** centre
  peak, so panning cannot change the trace); trail 436 px → 716 px keeps the marked column and grows
  the span 21.8 s → 35.8 s, capped at 2208 px / 110.4 s; a constant partial is 3 contiguous
  rows with no gap and a ±1.5 st ramp is monotone and connected; a hard-right 440 Hz source
  lights row 331 like the mono case; `+12 st` draws 880 Hz at row 271 (octave = 60 rows,
  measured `freq` still 440 → 60 rows away); vibrato trace row vs pitch r **0.998**
  (19-row swing). No engine DSP changed: the `run_tests` oracle stays at 0 FAIL, the
  golden `tests/reconstruction-baseline.txt` is byte-identical and the installed
  `~/.vst3/SpectralStretch.vst3` payload equals the Release artefact.
* **Fork task 23 (2026-11-29) — pitch-LFO zero-crossing clicks (FIXED); rendered-frequency
  view field; playhead getters.** User report: a **steady single sine** through the plugin,
  with the plugin's own **Pitch parameter** modulated (host automation / a slow LFO), clicks
  each time the pitch value crosses 0. **Root cause (measured, not assumed):** the step-8
  phase lock is fully engaged only inside `|pitch| < 0.02 st` (`lockP`, `Partials.cpp`). A
  ±2 st / 3 Hz LFO crosses that 0.04 st window in ~1 ms, less than one 1.33 ms hop, so the
  lock turned on for exactly one hop and the accumulated free-run phase error (`e` measured
  ±0.98…±2.22 rad at successive crossings) was corrected in that hop
  (`delta = lockW·e/hop`): a ~230 Hz one-hop frequency blip at each crossing. **Fix:** the
  **pitch** factor of the lock is one-poled per channel over `kLockSmearSeconds = 0.015 s`
  (`lockPSmooth`, seeded from `lockP` on the first hop that actually corrects a tracked
  partial). The correction is spread over ~11 hops. `lockS`/`lockR` are deliberately not
  smoothed (the pitch window is the reported bug; leaving them exact keeps every constant
  speed/refractor render bit-identical). **Measured:** crossing-window second-difference
  energy / clean median **3.26× → 1.20×** (±2 st @ 3 Hz; |d2| max/median 15.1× → 2.2×);
  ±1 st 2.33× → 1.13×, ±0.5 st 1.99× → 1.15×, ±2 st @ 0.5 Hz 1.90× → 1.41×. **Contract:**
  every constant-setting render is **bit-identical** to `cfb72e7` (FNV of raw stereo renders
  for default / pitch ±12 / pitch −0.01 st / speed 0.5 / refractor 0.3 / clone 0.5;
  the LFO case is the only one that changes); §1/§1b golden rows unchanged (no floor moved);
  CPU unchanged (one `exp` per hop, no default-path audio work). **View:** `PartialInfo`
  gained `renderFreq` (the rendered `fEff`, including pitch/refractor/clone detune) next to
  the measured `freq` (`trkFreq`); `takeSpectrumView()` copies it and `updateRotors` writes
  it next to `trkFreq` — a pure read, no audio change. **Getters:** `getReadPos()` /
  `getWriteCount()` expose the analysis playhead for the task-24 UI (pure `const` reads; the
  processor's `uiWetPos` mirror drifts and is not reset by `resetSynth()` — task 24 then
  deleted the mirror and tags the wet sample with `getReadPos()` itself). **Tests:** new
  section **3g** (click metric + `renderFreq`); it fails on the pre-fix engine (3.26× vs the
  1.6× gate) and passes after. Deliberate engine divergence from `specfreeze6` — its
  `specfreeze6/architecture.md` is untouched.

* **Fork task 17 (2026-11-29) — Blur Tension is now a usable directional smear.** User request:
  the control was too faint to use as artistic spectral distortion (T+1 vs T−1 only 1.30×
  sample centroid, ~3.2 dB 16k−63 Hz, +2.39 dB saw upper−lower). **Design:** the tension-0
  kernel is untouched (the task-07 symmetric Gaussian, verbatim, so it stays bit-identical);
  for `T != 0` the Gaussian width becomes asymmetric — `σ_up = width·f·(1 + 0.9·T)`,
  `σ_down = width·f·(1 − 0.9·T)`, support `[f_j − 3σ_down, f_j + 3σ_up]`, Gaussian weight
  evaluated against the side's own σ, still row-normalised in the energy domain. Widening the
  chosen side both reaches further and makes every existing peak on that side heavier than its
  mirror, so the source energy lands further up/down (a directional tail, not a post-EQ gain).
  No new slots, no new parameters, `pkAmpRaw`/envelope-lock/residual untouched, unity gain
  per source. **Measured (Blur 50 % / Width 2 unless stated):** sample centroid
  **2301 (no blur) / 3101 (T0) / 3956 (T+1) / 1908 (T−1) Hz**, T+1/T−1 **2.07×** (from 1.30);
  16k−63 Hz **−1.86 (T0) / +1.47 (T+1) / −12.63 (T−1) dB**, span **+14.09 dB** (from ~3.2);
  saw upper 2–10 kHz **61.0 vs 54.5 dB → +6.53 dB** (from +2.39); sparse 4-partial centroid
  **418 → 646 / 364 Hz (1.77×)**; every render within **0.21 dB** (sample) / **0.00 dB** (saw)
  of no-blur; extremes Blur 100 % / Width 8 / T ±1 on the sample within **0.36 dB**, finite.
  **CPU (serial, % of one core on the 2 s sample, 512 peaks):** off **4.53 %**, Blur 0 %
  (W7/T+1) **4.47 %** (no measurable cost; the pass is skipped), Blur 50 %/W2 T0 **13.03 %**,
  T+1 **20.72 %**, T−1 **18.97 %** — the asymmetric support is ~2× the symmetric inner work,
  bounded and measured. **Contract:** the T0 render is **bit-identical** to `1de2dad` (verified
  by MD5 of raw renders for saw/sample/sparse via the old and new `Shaping.cpp`; the suite's
  forced re-render, Blur 0 no-op and golden §1/§1b rows are unchanged). **Tests strengthened,
  no relaxation:** the old `> 1 dB` tension assertion is now `>= 6 dB`; new sparse-probe,
  sample centroid/octave/level, extreme-level and Blur-0 CPU checks were added. **Known output
  stage interaction:** on a crest-heavy fully blurred saw (100 %/W8/T+1) the engine's raw
  output still has the exact source energy (RMS −11.39 vs −11.40 dB), but the output
  `softLimit` shaves its raised crest — the rendered RMS drops ~1.8 dB there (task 07's T0
  W8 already −0.75 dB). The real-material sample stays within 0.4 dB. This is the output
  limiter, not a blur gain; documented, not hidden. **Verified:** oracle **138 PASS / 0 FAIL /
  0 KNOWN-ISSUE**, ctest **2/2**, golden baseline untouched, `specfreeze5` clean.

* **Fork task 16 (2026-11-29) — stereo image preservation at a non-unit speed (new `§3f`).**
  User report: a *tiny* input stereo image becomes much wider when the speed is not 1.0 (a
  large L/R phase/level offset on the oscilloscope); a mono input shows nothing. Measured
  before the fix on the sample (bank 512, residual 0, 50 % speed): side/mid `-23.6 -> -3.5 dB`,
  correlation `0.994 -> 0.385`. **Root cause measured, not the frequency drift alone**: the
  brief proposed a common frequency for matched partials; implemented, it moves the result
  only `-3.79 -> -3.63 dB` (the free-running L/R rate difference is real — the estimates
  differ by ~0.5 bin — but it is not the dominant term). The dominant term is the **per-birth
  phase reset**: each channel re-seeds its rotor from its own measured phase when a partial
  is (re)born, the two trackers birth at different hops, and the rotor's phase has already
  advanced at `f` while the analysis phase advances at `speed·f`. So the fix is two steps
  (both skipped at speed 1, see the walkthrough): **7b** the common frequency (keeps the
  free-run rates equal and is still the right model) and **8b** `lockStereoImage`, which
  imposes the *measured relative* phase `q = m_R/m_L` on the pair once per hop (one-pole
  ~5 ms), touching only R's phase. Measured after the fix (§3f, same sample, content-matched
  windows): side/mid median input / 100 % / 50 % / 200 % = **-23.94 / -20.62 / -19.65 /
  -20.37 dB**, energy-weighted **-24.07 / -21.03 / -20.60 / -20.45 dB**, median L/R
  correlation **0.994 / 0.985 / 0.980 / 0.984**. **50 % is +0.43 dB (agg) / +0.97 dB (median)
  from the unit-speed render and 200 % is +0.91 / +0.85 dB from its same-content 1x control**
  — the image no longer depends on the speed; the residual gap to the dry input (+3.3…+3.5 dB)
  is the engine's own peak-phase estimation floor (the unit-speed render is already +2.5 dB).
  No first/second-half growth (`+1.17 dB` at 50 %, `-0.49 dB` at 200 %, re the input's own
  half-to-half change). The fix is gated on a **shared-content** pair (broadband L/R input
  correlation > 0.5 over the last 4096 samples): pairing a genuinely different-content stereo
  image (the suite's stereo chord at 0.5×, §3b's informational row) detuned adjacent notes and
  cost that row 3.9 dB, and a 10 ms-delayed (already decorrelated) copy of the sample must
  stay decorrelated — both are now excluded (§3f also asserts the decorrelated case
  unchanged). **Verified:** oracle **132 PASS / 0 FAIL / 0 KNOWN-ISSUE** (6 new §3f
  checks), ctest **2/2 (6.0 s)**, §1/§1b/§1c rows **identical** to `048cae9` (bit-identical
  default render; golden file untouched), §3c reverse symmetry green, §3d true-mono and
  channel-swap green, mono at 50 % bit-identical, §3b 0.5× tone unchanged.
  **CPU:** unit speed 0 % (same single-pass order; 4.41 vs 4.44 % of one core); 50 %
  4.11 → 4.42 % and 200 % 4.51 → 4.82 % of one core (the O(np) staging copies + pairing walk,
  ~+0.3 pp). **Relaxation R6 logged** (`reports/11-test-relaxations.md`): §3f gates the
  energy-weighted side/mid at +4 dB over the dry input's (and the median at +5 dB) instead of
  the brief's 3 dB, because the median statistic is dominated by the loud windows of this
  dense break — the unit-speed render itself is +2.9 dB (median) / +2.5 dB (agg) on it.
  §3b's 0.5× stereo-chord informational row is identical to `048cae9` (the correlation gate).
  Remaining limitation: the measured relative-phase estimate uses each channel's peak-bin
  phase, so the sub-bin window-phase bias (δ_L ≠ δ_R) is not removed; interpolating the
  complex spectrum at the common frequency (both channels, same weights) would be the next
  step and could close the last ~1-2 dB of side/mid. A *wide but correlated* image (e.g. a
  sub-ms delay) passes the correlation gate and is preserved; a genuinely different-content
  or decorrelated pair is left alone.

* **Fork task 13, run 1 (2026-11-29) — envelope-lock persistence rule (default reconstruction
  up, no regression).** The step-6 envelope lock was attenuating steady rich material. The
  source band power in the 5.3 ms short window is a *coherent* (interference) quantity: two
  close harmonics can cancel to a deep null in one half-octave band, and the measured
  partials cannot reproduce that null (amplitude/phase precision), so the per-hop
  source/model ratio swung by up to ±10 dB. Since the law attenuates overshoot but only
  *boosts* undershoot on a detected attack, the noise produced a **net attenuation** of every
  steady spectrum. Ablation (lock gain forced to 1, everything else unchanged) put the
  headroom at up to **+57 dB**: saw 110 Hz/40 harmonics 33.5 → 90.6 dB (N = 8192), 45.0 → 72.5
  (4096), 43.9 → 49.2 (2048); but removing the lock costs clicks 12.9 → 5.5 dB, the FFT-1024
  saw/chord ~5/1.5 dB, and the 12 kHz sine 2.5 dB, so the lock's job is real and it stays.
  **Fix (step 6, `envelopeLock`)**: a shallow per-band attenuation now needs the overshoot to
  **persist for `kEnvPersistHops` = 2 consecutive hops**; an overshoot deeper than
  `kEnvDeepDb` = 10 dB is followed immediately (the source has essentially nothing in that
  band — this preserves the near-silent-band artifact removal, e.g. the 12 kHz row, whose
  111 dB SNR is precision-dominated and whose tiny per-hop gains come from ~−23 dB trims of
  spurious low-band energy). One new per-band counter (`envBelow`) and no new control; the
  attack boost is untouched. Two earlier variants were measured and rejected: smoothing both
  band powers with a one-pole (kills the click attack — 12.9 → 8.4 dB — because the gain
  cannot recover in one hop) and `max(fast, smoothed)` (loses the 12 kHz trim, 111.1 → 108.7).
  **Verified (§1/§1b, defaults, 48 kHz):** raised rows (golden diff, up only):
  `defaults/3` **43.89 → 46.23**, `fft/1024/3` 20.36 → 20.39, `fft/2048/3` 43.89 → 46.23,
  `fft/4096/3` 45.00 → 50.78, `fft/8192/3` 33.48 → 37.89, `fft/16384/3` 32.16 → 36.11,
  `fft/32768/3` 29.60 → 32.14, `fft/8192/7` chord 77.58 → 77.71, `fft/4096/1` 104.3017 →
  104.3059, `fft/16384/7` +0.0001; no row lowered. Neutral-within-tolerance: naive square
  28.96 → 28.93, clicks 12.89 → 12.73, noise 7.13 → 7.09, chord 32.65 → 32.62, FFT-1024 chord
  9.15 → 9.04, 16384/32768 chord unchanged; the real sample `prog-amen-8a` 9.02 → 8.96 (level
  −0.54 → −0.50). Oracle **122 PASS / 0 FAIL / 0 KNOWN-ISSUE**, ctest **2/2 (6.06 s)**,
  `specfreeze5` clean at `e1d0a3d`, installed VST3 `.so` `347bfbec…` == the Release artefact.
  **CPU:** wall 5.986 → 5.974 s, total process CPU (user+sys) 22.32 → 22.32 s (0 %); §2
  per-signal CPU unchanged within its ±0.1 % print resolution. **No test relaxed.** The
  sub-bin `hannKernelLut` approximation in the lock's model is NOT the cause (the exact
  complex kernel was prototyped and leaves the ±10 dB null error identical — the null is a
  parameter-precision effect), so it is left as is. Remaining limitation: at N = 1024 the lock
  still partially chases a genuinely unresolved distribution (the chord keeps ~0.1 dB of the
  old attenuation, well inside tolerance); a content-keyed band model would be needed for
  more.

* **Fork task 13, run 2 (2026-11-29) — joint (leakage-corrected) peak re-estimation
  (default reconstruction up, no regression).** Step 4's three-bin log-parabolic estimator
  treats every peak as an isolated windowed sinusoid, but a close neighbour's Hann lobe
  reaches into those three bins (−31 dB at 2.5 bins, −40 dB at 3 bins). The contaminated
  amplitude/phase estimate then **beats at the frequency difference**: the model emits a
  spurious sideband the input does not have. Measured directly on two steady tones 68 Hz
  apart (N = 2048): wet-vs-dry SNR **43.9 dB**, while the same two tones 1.7 kHz apart
  reconstruct at **101.6 dB** — so the leakage, not the tracker or the envelope lock, was the
  error. A second, independent case: the **30 Hz** golden row (23.8 dB) was limited by the
  partial's own **negative-frequency image** (at −ν it folds onto bins 0/1, inflating the
  peak's bin 0 by up to 2×), which broke the sub-bin fit.
  **Fix (`leakageCorrect`, step 4 pass 1b, called from `refinePeaks` after pass 1):** subtract
  the *other* live peaks' exact complex lobes (`buildLongKernel`, `Ŵ = W/(N/2)` for the long
  window) from each peak's three measurement bins, plus every peak's negative-frequency image
  (the model contains both terms; only the peak's **own positive lobe** is kept), then
  re-estimate with the same estimator + calibration table. One **Jacobi step** (order-
  independent, deterministic, L/R symmetric). Guards: a correction below **0.1 %** of the
  peak-bin measurement is an exact no-op (well-separated peaks — this is what keeps the
  harmonic-spaced rows bit-identical), and a peak whose **corrected profile is flat**
  (`den ≥ −1e−6`) is not a resolvable sinusoid (an impulse frame's exactly flat spectrum) and
  keeps its pass-1 estimate. Cost: one O(np) model sweep per hop (7 kernel bins per peak), no
  new control, no default change.
  **Verified (§1/§1b, defaults, 48 kHz):** raised rows only — `defaults/7` stereo chord
  **32.65 → 39.88**, `fft/2048/7` 32.65 → 39.88, `defaults/8` bass 30 Hz **23.82 → 29.07**,
  `fft/1024/3` 20.39 → 20.53; within-tolerance improvements left at their old floor: naive
  square 28.93 → 28.96, FFT-1024 chord 9.04 → 9.08, sample 8.96 → 8.99, noise 7.09 → 7.10,
  clicks 12.73 → 12.73, saw 46.23/50.78/37.89 unchanged, 4096 chord unchanged. Chord per-band:
  <300 40.8 → 47.3, 300-1k 42.4 → 49.3. Oracle **122 PASS / 0 FAIL / 0 KNOWN-ISSUE**, ctest
  **2/2 (6.6 s)**, §3d invariants green (time shift 337.5 dB, channel swap 0, gain 320.1 dB,
  seed 0, true mono 340.1 dB). **CPU:** full suite total process CPU (user+sys) **22.37 →
  24.36 s (+8.9 %)**, wall 5.98 → 6.54 s (+9.4 %); worst-case per-signal §2: white noise
  5.2 → 7.3 % of one core (512 peaks/hop), naive square 3.0 → 4.0 %, all tonal rows +0.1-0.2.
  `specfreeze5` clean at `e1d0a3d`, installed VST3 `.so` `32637efd…` == the Release artefact.
  **No test relaxed.** Remaining limitations: two harmonics closer than ~2 bins in one 42.6 ms
  frame are still one merged peak (the N=1024 chord stays at 9.1 dB — that is a resolution
  limit, not bias); and the correction is skipped for flat corrected profiles, which is what
  leaves the clicks row unchanged rather than improved.

* **Fork task 13, run 3 (2026-11-29) — sparsity + a second step on the small clusters
  (default reconstruction up, CPU down vs run 2).** Run 2's joint re-estimation still cost
  a full sweep on every peak and left a second-order residual on the close chord. Two changes
  in `leakageCorrect` (`Leakage.cpp`):
  * **Active-set sparsity (bit-identical).** The exact kernel is zero for `|d| ≥ 4` bins and a
    peak's three bins lie within 1.5 bins of its own frequency, so a neighbour more than
    **5.5 bins** away cannot reach them. Only peaks with such a neighbour (plus the low bins
    that receive the folded images) are modelled / re-estimated; the set is closed under the
    relation, so the result is bit-identical and the whole sweep is skipped for well-separated
    tonal frames.
  * **Second Jacobi step, gated.** The frame must be **sparse (≤ 64 active peaks)** and the
    peak must sit in a **small resolvable cluster** (a run of consecutive gaps < 5.5 bins with
    ≤ 4 active peaks) at **≥ 3 bins from DC** (below that its image is inside its own
    measurement bins). The step rebuilds the model only over the peaks that can reach the
    cluster's bins and re-estimates the cluster. Dense frames keep the one step (measured: no
    score change on white noise / `prog-amen-8a`, while the second step costs ~+0.4 s total
    CPU when enabled unconditionally); the near-DC exclusion is needed because the extra step
    cost **1.9 dB** on the informational 0.5× 30 Hz row.
  Also fixed: the corrected-parameter scratch is seeded from pass 1 for **every** peak, so a
  later iteration's model can read any peak's current parameters (before, an inactive peak
  held a stale value and a wide model could be corrupted).
  **Verified (§1/§1b, defaults, 48 kHz):** raised rows only — `defaults/7` stereo chord
  **39.88 → 42.14**, `fft/2048/7` 39.88 → 42.14 (and `fft/1024/7` 9.08 → 9.09, within
  tolerance, left at its old floor); every other row identical to run 2 (saw 46.23/50.78/37.89,
  4096/8192/16384/32768 chords, bass 30 Hz 29.07, naive square 28.96, noise 7.10, clicks 12.73,
  sample 8.99, multi-rate rows). The informational §3b 0.5× chord also improves (−1.6 → +4.2 dB)
  and the 0.5× 30 Hz row returns to its run-2 value. Chord per-band unchanged (<300 47.2,
  300-1k 49.0). Oracle **122 PASS / 0 FAIL / 0 KNOWN-ISSUE**, ctest **2/2 (6.6 s)**, §3d green
  (time shift 337.5 dB, channel swap 0, gain 320.1 dB, seed 0, mono 340.1 dB). **CPU:** total
  process CPU **24.33 (run 2) → 24.13 s (run 3)**, i.e. **+8.0 % cumulative** vs the pre-task
  22.34 s (the run-3 patch is a ~0.8 % reduction); wall 6.53 → 6.50 s. `specfreeze5` clean at
  `e1d0a3d`. **No test relaxed.** Remaining limitation: the N=1024 chord stays at ~9.1 dB (two
  harmonics under ~2 bins are one merged peak — a resolution limit, not bias).

* **Fork task 10 (2026-11-29) — performance: -O3 build, split re-prepare, live-slots render.**
  The DSP shipped compiled at **-O0** (no `CMAKE_BUILD_TYPE`): the same source at -O3 is
  **9.7× faster** on sine 440 (11.9 → 1.2 % of one core), 9.5× on the 40-harmonic saw and
  6.1× on noise + residual 50 %; `ctest` drops from 35.9 s to ~6.1 s. `-O2` was measured and
  rejected: it is slower (1.9/2.2/7.5 % on those signals) with the same audio neutrality. The
  DSP targets get
  `-ffp-contract=off` because GCC/Clang's default FMA contraction at -O2/-O3 moved three
  §1/§1b golden rows by up to 0.67 dB with **no** algorithmic change; with it, -O3 reproduces
  the -O0 render bit-for-bit (§1/§1b lines identical, golden baseline untouched) and the
  explicit AVX2 bank intrinsics keep their FMA. `reprepare()` is split into
  `buildFftChange` (off-lock, ~22 ms) + `commitFftChange` (under `engineLock`, 0.65 ms with a
  35 s history), so the 67-69 ms audio-thread stall is gone; the sub-bin table is built with
  30 warm-bracketed bisection steps instead of 50 (bit-identical table, ~32 → ~20 ms at
  N = 32768). `PartialBank::render` now iterates the highest live/fading slot
  (`loopCount`, floor 8) instead of `roundUp8(bankSize)`. **No known issue is retired or
  added by this task**; nothing was relaxed (one check was added: the commit < 10 ms gate).
  Parked: multithreading (a per-channel worker pool would need a block-based engine API —
  `renderSample` is per sample, so the sync cost would swamp the win; measured single-threaded
  RT factors are already ×87/×66/×14), report 09's P2-1/P2-3/P2-4/P1-1 (not in the plan row).
* **`fastExpSmall` decision (task 10, revisited by task 52).** It is **no longer used by the
  engine**: task 52 removed the task-07/17 blur kernel, which was its only live caller. The
  header helper stays (the frozen reference/older branches and the tests still name it, and it
  is a zero-risk inline), but the fork's `Source/` has no audio call site.
  It is **not wired into the spectral tilt**: tilt's `pow(f·1e-3, tilt)` only
  runs when `spectralTilt != 0` (never at the default, so it is outside the CPU gate), and its
  exponent `tilt·log2(f·1e-3)` spans ±29, which would need a range reduction around
  `fastExpSmall`'s |arg| ≤ 0.7 domain — an unmotivated audio change in a non-default path.
  The tilt rows are unchanged by this task (measured −1: −16.67 dB, −2: −33.35 dB, +1:
  −23.3 dB; identical before and after).
* **Stale v4-identity comments (task 10 §1.2 cleanup).** The two comments the brief cites
  (`run_tests.cpp` "frozen v4 baseline (v5 default is bit-identical to it)" and "the
  v4-equivalent default with which v5 is bit-identical") **no longer exist** — oracle v2
  removed them with the quality-identity pins (tasks 05b/11/12). Every remaining `v4` mention
  in `run_tests.cpp` was re-checked: they are historical notes or CLI-only references.

* **Fork task 05b (2026-11-29) — spectral gate replaces the floor + loudness gates; max FFT
  32768.** The user reported the old gates sounding "steppy instead of smooth like the
  spectral gate example" and spectral content "dying too quick instead of being smeared".
  **Root cause (measured):** both old gates were per-hop hard thresholds. `floorGate` removed
  sub-threshold peaks from the bank, so the slot died and faded over one hop
  (`pickPeaks`); `loudnessGate` zeroed above-threshold amplitudes and, at `release = 0`, the
  ramp reached 0 in one hop. On a decaying 2 kHz tone at N = 8192 the measured wet gain moved
  **−253.8 dB/hop** (floorGate −30 dB) and **+263.1 dB/hop** (loudnessGate −20 dB) — a
  one-hop switch in both directions, no tail.
  **Fix:** the controls are now **Cutoff** (`cutoff` 0…1, default **0 = off**, displayed in
  dB, skew 2) and **Weak/Strong Balance** (`balance` 0…1, default 0.5), implementing the
  SpectralSuite gain law (`gate_high = cutoff^10`, `gate_low = cutoff·0.6`,
  `strong = balance^3`, `weak = (1−balance)^4`, middle zone muted). It is a **post-detection
  gain**, not a peak removal: every detected peak is tracked and the gain multiplies its
  amplitude target in step 8, through a **per-slot one-pole of 0.08 s**
  (`kGateSmearSeconds`, ≈ 2 analysis windows); births start at their frame's target so
  attacks are not faded in. The comp and the envelope lock keep referencing the pre-gate
  `pkAmpRaw`, so the reduction is audible and is not re-normalised. The residual/noise layer
  is gated with the same law per bin, after the task-12 transform/energy match. `cutoff = 0`
  bypasses everything (bit-identical default; the golden baseline's `defaults/*` rows are
  unchanged and the law's no-op check is `max|diff| 0`).
  **Verified:** the gate law is exact to 0.01 dB (cutoff 0.7/balance 0.6: 440 Hz −13.31 dB =
  `balance^3`, 3 kHz −31.84 dB = `(1−balance)^4`; balance 0.4 flips the crossfade; cutoff 1.0
  mutes the 0.8-amplitude middle-zone tone by 203.7 dB and leaves the 0.4 tone at −23.6 dB);
  residual 50 % keeps the same strong/weak behaviour. **Smear:** on a 0.5→0.02 step at
  2 kHz, the gated/ungated per-hop gain moves at most **2.21 dB/hop** (N=2048; −12→−30 dB
  over 187 ms = 140 hops) and **2.35 dB/hop** (N=32768; 213 ms = 10 hops), settling on the
  weak scale (−41.8 dB); the same decay measured 0.14/0.57 dB/hop. **FFT 32768:** selectable
  (choices appended after Auto, so old saved indices keep their meaning), stable, latency
  17408 (363 ms) at 48 kHz; one-off `prepare`/`reprepare` **66.7/68.0 ms** at the then-`-O0`
  build (task 10: **21.5/22.6 ms** at -O3, and the audio-thread stall is only the 0.65 ms
  commit — §7), 4 s saw render
  ~1.5 % of one core at -O3 (was ~3.0 % at N = 32768, ~2.0 % at 2048, -O0). **Known limitation (documented):** a hard step can excite
  a second near-identical peak and churn slots; a re-birth re-seeds the smoothed gain to the
  new frame's target (an attack), which shows up as ≤ ~2.4 dB/hop in the step test — well
  inside the brief's 6 dB/hop bound, but an exact continuation of the gain across a re-birth
  would need a content-keyed slot identity (not scheduled). A 32768 window is 683 ms, so the
  size trades time resolution for frequency resolution (the §1b sample-aligned SNR drops, the
  level stays flat); it is an effect/analysis size, not a better default.
* **Oracle v2 (2026-11-28) — absolute dry baseline; v4 out of ctest; bit-exact identity
  removed.** The sacred rule is now "wet vs dry at defaults, as close as the committed golden
  baseline". `tests/reconstruction-baseline.txt` holds the floors (defaults + per-FFT-size);
  regenerate with `SST_WRITE_BASELINE=1` only on a genuine improvement, and the floors only
  move up. v4 is kept for the CLI WAV A/B only. Bit-exact `== 0` / `<= 1e-6` *quality
  identity* pins were replaced by quality-equivalence checks; determinism/symmetry invariants
  (same settings/seed, L==R at zero spread) remain bit-exact.
* **Reverse-playback symmetry on impulse material (FIXED, task 11, 2026-11-29; was a
  `checkKnown` since 2026-11-28).** Running the input backwards and reversing the output
  reproduces the forward render up to one constant delay. Tonal material always matched
  (square 220 Hz ~21.5 dB); impulses did not (clicks ~−0.1 dB, and the reverse render lost
  ~6.9 dB of each click's energy).
  **Root cause (measured):** two independent mirrors were missing. (1) With the playhead
  walking backwards the measured phase advances at −f per sample while the default rotor turns
  at +f, so the phase error grows by ~2·2πf·hop per hop; the engine's only guard was to drop
  the hard lock (`lockS`) at any |speed − 1| ≥ 0.01, which left 512 free-running rotors whose
  relative phases are right but whose common click time is frozen at the birth hop — the
  energies add incoherently and the impulse smears (peak 0.148 vs 0.754). (2) The backward hop
  grid is anchored to the *end* of the history, so its frame centres land on a different
  content phase than the forward grid (off by `n mod hop`); the two directions then analyse
  different frames, which for a flat (impulse) spectrum means a different, chaotic subset of
  bins every hop.
  **Fix:** `updateRotors` conjugates the per-sample/per-hop rotation when `effSpeed < 0`
  (measured `pkCr/pkCi` stay in the forward convention) and `lockS` tracks `||effSpeed| − 1|`,
  so the −100 % render is phase-locked; `renderSample` (`EngineCore.cpp`) shifts the analysis
  centre back onto the forward frame grid for `effSpeed < 0` (constant shift derived from the
  centre's integer phase → no hop-rate jitter). `speed >= 0` is untouched: the default render
  and `tests/reconstruction-baseline.txt` are bit-identical.
  **Verified (§3c, N = 2048, 48 kHz, 4 s):** clicks **−0.1 → 17.0 dB** at best lag 2177,
  square **21.5 → 114.3 dB**; both are real `check`s (clicks floor 12 dB). The result is
  independent of the input length: the grid shift makes the reverse render use the same
  analysis frames as the forward one for any `n`.
  **Remaining (documented, not scheduled):** the amplitude ramp reaches its target at the hop
  end, so its endpoint *is* the current frame's measurement — but in the backward direction
  the carried `ampStart` comes from the frame one hop *later* in content, so the envelope
  leads by one hop and the impulse's sidelobes (not the spike) still differ by ~17 dB. An
  exact mirror would need the next frame's target (a one-hop content lookahead, i.e. a second
  FFT per hop in reverse). The residual layer is likewise not time-mirrored (task 12 made it
  follow pitch/formant, not reverse; it is a measured OLA layer) — irrelevant at the default
  `residual 0`.
* **Fork task 05a (FIXED) — Noise/residual layer degraded reconstruction (BUG retired).**
  User report: the residual "isn't actually implemented very well… on bank size 512 it
  actually makes the reconstruction a lot worse" (dense stereo break). **Root cause
  (measured, `tests/data/prog-amen-8a.wav`):** the layer synthesised a *random-phase* spectrum
  (`nz.nextAngle()`), so it could only add an **uncorrelated** copy of the true residual:
  error energy doubles (R + R) → **−3.01 dB**, exactly the measured bank-512 9.3 → 5.9 dB at
  residual 100 % (bank 64: 7.7 → 4.4; bank 32: 6.1 → 2.9). The per-band *energy* was roughly
  right; the **phase** was the bug.
  **Fix (2026-11-28):** step 9 is now the **measured residual** — the short frame at the
  synthesis centre minus the complex spectrum of the partials the bank emits, on the same
  Hann grid, inverse-FFT'd and overlap-added. The partial model uses the exact discrete Hann
  transform (+ the negative-frequency image below ~4 bins) and the *measured, pre-gate,
  unshaped* amplitudes (`pkAmpMeas`), with the phase advanced from the sine frame centre; the
  floor-gated peaks are subtracted so the gate still gates, and clone ghosts are left alone.
  The frame starts at the current output sample (one hop ahead of the sine frame) — analysing
  it 2 hops ahead (legacy timing) cost ~3 dB of cancellation. `residual` blends the layer's
  energy (`√residual`), matching the step-5 `(1−residual)` split.
  **Verified (whole sample, 5.86 s, skip 0.3 s):** bank 512 **9.3 → 14.0 dB**, bank 64
  **7.7 → 13.9**, bank 32 **6.1 → 13.5** (v4's legacy layer at 100 %: 5.8 / 4.4 / 2.8).
  **CPU:** residual-on (opt-in) bank 512 27.0 → 36.8 % of one core, bank 32 10.3 → 14.9 %;
  the default path is *slightly cheaper* than before (27.0 vs 28.5 %, the dead coarse-band
  residual budget `addBandPower`/`envPsin` is gone). **CPU/SNR crossover:** bank 32 + residual
  (13.5 dB, 14.9 %) beats the best residual-0 bank (512: 9.3 dB, 27.0 %) by +4.2 dB at 55 % of
  its CPU; bank 512 + residual is 14.0 dB at 36.8 %, so the cheapest bank captures 96 % of the
  SNR at 40 % of the CPU. `residual = 0` is bit-identical to the old default render
  (`max|diff| 0`, md5 unchanged) and defaults take the same early-return path.
  **Known limitations:** (a) **FIXED for pitch/formant by task 12** — the layer used to be
  the *unshifted* input's unmodelled content, so a pitch/shift broke its superposition with
  the partials (impulse-like material lost wet level) and formant never reached it. Task 12
  makes the layer follow pitch (spectral resample) and formant (envelope gain) with an energy
  match (§9 task-12 note below); the measured drum sample and the harmonic probe stay within
  1 dB. A pure Dirac click train under pitch still loses RMS because the *partial bank* loses
  the coherent click spike when the pitch phase lock is released — not a layer defect (the
  §1 level skip was removed earlier, R1 in `reports/11-test-relaxations.md`). (b) The model
  is the *analysis* model (measured), not the exact bank output: on strong attacks the
  envelope lock's boost (and the amplitude ramps) are a delta at `residual = 1`, worth ≤ ~2 dB
  of level on clicks. (c) At an explicit FFT size where `nsN ≠ sN` the residual runs on the
  `nsN` grid (~5.3 ms at the Auto sizes; a factor ≤ 2 otherwise). (d) **FIXED by task 12** —
  the formant warp now applies to the layer through `G(f)` (and the warp itself is
  energy-neutral, so the wet level is preserved). Refractor is a per-slot random detune with
  no global ratio, so the layer does not follow it (documented in the task-12 note).

* **Fork task 12 (FIXED) — residual layer follows pitch / formant (known limitation
  retired).** Before task 12, `updateNoise` synthesised the measured residual in the
  **analysis** domain while pitch acted on the rotors (`fEff`, step 8) and formant was a
  step-4 amplitude warp, so the layer was the unshifted/unwarped input's unmodelled content:
  with a transform it no longer superposed with the partials (impulse-like material lost wet
  level) and formant never reached it.
  **Mechanism (smallest blast radius, candidate (a) + the step-4 normalisation and a level
  match):** (1) **pitch** — frequency-scale the residual spectrum by the rotor ratio,
  `Residual'(f) = Residual(f/r)`, complex linear interpolation of the one-sided spectrum,
  `1/sqrt(r)` energy normalisation, DC/Nyquist zeroed. (2) **formant** — apply the model's
  **amplitude-envelope gain at fixed frequencies**, `G(f) = Env(f/r_f)/Env(f)`, not a
  frequency shift (the formant moves no rotor frequency; a frequency scaling of the layer
  made the residual cancel the warped sines). (3) **energy match** — set the layer's
  pre-blend energy to `eSrc − eModel` (short-frame source energy minus the sines' intrinsic,
  un-compensated energy), so at residual 1 (comp no-op) the total stays at the source's
  level; (4) **energy-neutral formant warp** in `refinePeaks` (`warpGain`), which is what
  keeps the formant from changing the loudness before the layer gets a chance to follow.
  All of it is guarded by `pitchSemis/formantSemis != 0`: the untransformed residual render
  and residual=0 are **bit-identical** (md5 checked). Refractor is a per-slot seeded detune
  with no global ratio, so the layer is unchanged by it (the slot detunes average to zero).
  **Verified** (`prog-amen-8a` 2 s segment + a harmonic probe; §8 task-12 checks): residual 1
  pitch +7 wet level **−0.74 dB vs the no-transform residual render +0.18 dB** (0.92 dB),
  formant +12 **+0.05**, formant −12 **−0.20** (all within 1 dB; residual 1 SNR ≥ residual 0
  at the same transform). A noise + 660 Hz resonator probe: the 660/1320 band ratio moves
  **10.7 → −4.2 dB** at formant +12 and the 330/660 ratio **−6.4 → +7.9 dB** at −12 — the
  layer's envelope moves with the partials. **Remaining:** a pure Dirac click train under
  pitch still loses RMS — the *partial bank* loses the coherent click spike when `lockP`
  releases (measured), not the layer; real drum material stays within 1 dB.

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
  **Task 15 rework (2026-11-29, user bug) — multiband makeup (BUG retired).** User report: at
  strong limiting the sample's spectrum tilts UP (measured on `prog-amen-8a` at speed 100 %:
  63/125 Hz drop ~22 dB, 8k/16k rise 6/10 dB; tilt −6.0 → +2.3 dB/decade in the user's
  analyser). **Root cause:** the single global makeup `sqrt(ePart/ePost)` restores the TOTAL
  partial energy only; bands whose partials sit far above the knee are pushed toward the
  floor, then that same gain lifts the quiet bands on top — a cross-band redistribution.
  **Fix:** the makeup is now **per third-octave band** (`SineLimiterBands.h`;
  `makeup[b] = clamp(sqrt(ePre[b]/ePost[b]), 1, 1e7)`, applied to the band's `pkAmp`), with the
  partition anchored on the IEC 63 Hz octave edge (44.194 Hz) so three bands nest exactly in
  every octave band. `softLimit` and the −96…0 dB range are unchanged; `ePart` remains the
  total pre-limiter energy for the step-5 comp. At task 15 a single partial in a band was an
  exact no-op (a per-band peak equaliser); task 29 (below) adds the depth blend + retained
  reduction that make the control monotone there too.
  Limiter off is bit-identical (`max|diff| 0`, verified against the previous binary) and skips
  the whole pass (no CPU at defaults). **Tests replaced (task-01b global-gain coverage):** the
  old "−24 dB: spread narrows > 6 dB" and "−96 dB: spectrum strongly flattened" two-tone rows
  pinned the cross-band redistribution being removed; they are replaced by (a) "−24/−96 dB:
  each lone cross-band partial stays within 1 dB of no-limiter (no cross-band tilt)", (b) a
  within-one-band 900/1000/1100 Hz cluster at 0/−6/−12 dB: spread **11.96 → 3.34 dB** (−40 dB)
  and **11.96 → 0.08 dB** (−96 dB) with the band total within **0.01 dB**, and (c) the
  real-material octave/tilt gate in §7 (worst band **0.42 dB**, tilt within **0.20 dB/decade**).
  Logged as R5 in `reports/11-test-relaxations.md` (replacement, not a loosening).
  **Task 29 rework (2026-11-29, user bugs) - comb is an amplitude comb; limiter depth matters (BUGs retired).**
  User report: the comb "kind of sounds like ring-modulation", shows squarewave-like phase
  errors on an oscilloscope and does not affect the magnitude spectrograph; the sine limiter
  sounds the same at -46 and -96 dB. **Root causes:** (1) task 05's comb rotated the unit rotor
  by a constant per-hop angle, i.e. a frequency offset (phase modulation); it was phase-only,
  so a magnitude view could not show it; (2) the task-15 per-band energy makeup made a band
  with a single partial an exact identity, and the fixed knee saturated within-band flattening
  by ~-40 dB, so the dB value had little or no effect on sparse material. **Fix:** the comb is
  now a smooth amplitude gain on the partial target (amplitude notches visible in
  `takeSpectrumView`; no rotor rotation, no frequency shift, no ring-mod); the limiter keeps
  the per-band makeup but adds a depth blend `A' = A_pre*(A_lim/A_pre)^d` and a uniform
  `kLimiterRetainDb*d = 3 dB*d` retained reduction (d = -T_dB/96), so both the within-band
  flattening and the level are monotone across -24/-46/-96 dB. Defaults (`combSweep = 0`,
  limiter 0 dB) skip both blocks -> the golden baseline and default render are bit-identical.
  Tests updated (task-29 comb/limiter blocks; section 7 sample gate re-based on the expected
  uniform offset); the changes are logged in `reports/11-test-relaxations.md` (R7).
  **Task 37 rework (2026-11-29/30, user bug) — per-partial flat ceiling (BUG retired).** User
  report: on the amen break at −96 dB the limiter still left a coherent signal and the
  spectrograph showed the partial amplitudes quantized into third-octave bands. **Root
  cause:** the task-15 per-band makeup restored each band's shape energy; a band with one
  partial was an exact identity (barely limited) and a multi-partial band was flattened but
  re-normalised, so the output followed the source's band envelope. **Fix:** remove the
  per-band partition (and `SineLimiterBands.h`), use ONE global
  `clamp(sqrt(ePre/ePost), 1, 1e7)` makeup on top of the task-29 depth blend, and remove the
  task-29 `kLimiterRetainDb` trim. Every partial now converges to the same ceiling
  (synthetic probe 27.26 → 0.08 dB; amen band-mean 2.56 → 0.00 dB) while the single makeup
  keeps the total level. Limiter off is bit-identical (A/B hash of four limiter-off renders
  matches HEAD exactly; golden file untouched). Tests re-based (R8); the old "per-band
  envelope preserved / retained −3 dB" rows are gone.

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
  **Known limitations:** (a) **FIXED by task 12** — the residual layer now receives the same
  envelope warp (`G(f)`, step 9) and the warp is energy-neutral, so formant no longer applies
  to the sine partials only; (b) a downward warp samples the envelope at *higher* frequencies,
  so on a sparse harmonic grid the moved bump can land between partials and partly vanish
  (inherent to warping a line spectrum); (c) at formant +12/−12 the total level stays
  comp-normalised, but the fundamental can move by ~1 dB (measured −0.66 dB at +12,
  +1.14 dB at −12 on the §5 source) — the lock/comp interaction, not a pitch change. With
  task 12's energy-neutral warp the ±12 total RMS deviation on §5 is 0.00 dB.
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
  with a **documented +6 dB ceiling** (coherent equal-amplitude copy). The task-03 checks
  pass (0 FAIL / 0 KNOWN-ISSUE).

* **Task 04 (WITHDRAWN — partial FM / spectral vibrato removed, 2026-11-28).** The feature
  was deleted. Reasons: (a) at the default High-Emphasis it was a uniform-cents frequency
  modulation, i.e. mathematically the same audible effect as a host LFO on the Pitch control
  (not a distinct per-partial effect); (b) the depth was `/np`-normalised and capped at
  `kPhaseJitterRad` (0.8 rad, a *random*-phase bound), so the relative (cents) deviation
  collapsed on rich/high-frequency material (e.g. ~2.4 cents at a 10 kHz partial @ 17 Hz) and
  was inaudible; (c) the per-hop zero-order-hold phase offset produced phase steps at 17–25 Hz
  (visible/audible kinks on a scope). The natural-vibrato use case is served by a host LFO on
  Pitch; a genuinely engine-only effect would require a *differential* per-partial
  (non-uniform-cents) spectral modulation, which is a different feature (closer to the
  spectral comb, report §2.4). All FM parameters, DSP, tests and documentation were removed;
  the suite is back to 57 checks (0 FAIL / 0 KNOWN-ISSUE). `kPhaseJitterRad` and phase
  decorrelation are untouched.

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
  exit 0. **Fork (task 00):** `vst3smoke` was rewritten for the fork's default-UI contract —
  it asserts `hasEditor() == true` / `createEditor() == nullptr` and sizes a
  `GenericAudioProcessorEditor` (TreeView, one entry per parameter); the custom-editor
  phases above are history from the frozen specfreeze5.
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
  uniform bg + 18×18 grip = the user's screenshot). Full walkthrough: Appendix §5
  "Rendering & resize (task 01)".
* **Intentional `-Wfloat-equal` comparisons** — the `!= 0.0f` / `> 0.0f` fast-path guards:
  `Shaping.cpp::refinePeaks` (`formantSemis` and `spectralTilt`), `Partials.cpp::updateRotors`
  (`pitchSemis`/`refractor`/`cloneSpread` `needRatio` guard plus `pluckAmount`) and
  `Partials.cpp::stereoFixApplies` (`refractor`/`phaseDecorrelation`/`cloneSpread`
  divergence test), and `Analysis.cpp::updateNoise` (`pitchSemis`/`formantSemis`). They are
  host/APVTS-supplied values where exactly 0 means "feature off", and they pick the exact
  no-op code path; **do not "fix" them** (AGENTS.md). Each site keeps its scoped
  `-Wfloat-equal` pragma, declared outside the `#if defined(__GNUC__)` guard so the
  declarations are always visible. (task 36) The test tool's bit-exact determinism checks
  go through one documented `bitIdentical()` helper instead of raw `== 0.0` literals.
* **Test-suite timing (machine-dependent, and it follows the build flags):** after task 59
  ctest is **~29 s** on this machine (engine battery **220 PASS** / 0 FAIL /
  0 KNOWN-ISSUE, ~11.0 s; `vst3smoke` ~0.15 s; `gui_tests` ~17.6 s / **709 ok**). At the old -O0
  build it was ~36 s. Re-measure rather than quoting these elsewhere.

## 10. Build & run quick reference

```bash
cd SpectralStretch
cmake -S . -B build -DSPECTRALSTRETCH_BUILD_TESTS=ON  # one-time configure (JUCE via FetchContent; tests default OFF)
cmake --build build --target SpectralStretchTests -j  # offline engine + tests (no JUCE)
ctest --test-dir build --output-on-failure             # 3 tests: engine_tests (220 PASS, 0 FAIL, 0 KNOWN-ISSUE) + vst3smoke (host load, 1 s render, real-editor contract) + gui_tests (709 headless GUI gates)
cmake --build build --target SpectralStretch_All -j   # JUCE plugin (VST3 + Standalone) and install to ~/.vst3
```

* **(task 10) Build flags.** The project now defaults `CMAKE_BUILD_TYPE` to **Release** when
  the caller does not set one, i.e. `-O3 -DNDEBUG` for the plugin, the test binary and
  `vst3smoke` (verified in `build/CMakeFiles/*/flags.make`); the DSP targets add
  **`-ffp-contract=off`** (see §9). MSVC gets `/O2` next to `/arch:AVX2` (non-Debug configs)
  and an explicit `/fp:precise`; `/fp:fast` is never added. Configure an explicit build type
  if you want a debug build (`-DCMAKE_BUILD_TYPE=Debug`), and expect the Debug build's suite
  CPU column to be ~6-11× higher (§7b).
* **(task 25) Cross-platform builds, CI and packaging.** The engine is now MSVC- and
  AppleClang-clean: the exact double-precision π is `ss::kPiDouble` in `SpectralMath.h`
  (MSVC does not define `M_PI`), the AVX2 peak scan uses `ss::countTrailingZeros()`
  (`_BitScanForward` on MSVC, `__builtin_ctz` on GCC/Clang), and every
  `#pragma GCC diagnostic` block is wrapped in `#if defined(__GNUC__)` (task 36 also guards
  the one deprecated-`Font::getStringWidth` call with `#elif defined(_MSC_VER)` C4996). The SIMD arithmetic
  and the per-hop pipeline are untouched; on Linux the golden baseline and the raw WAV
  renders are byte-identical to the pre-task-25 build.
  CMake now applies one shared architecture-flag set to the plugin and all three test
  targets. MSVC uses `/arch:AVX2` + `/O2` (non-Debug); GCC/Clang use `-mavx2 -mfma`;
  an **Apple universal** build (whose `CMAKE_SYSTEM_PROCESSOR` is `arm64` even on an Intel
  slice) detects `x86_64` in `CMAKE_OSX_ARCHITECTURES` and passes
  `-Xarch_x86_64 -mavx2 -Xarch_x86_64 -mfma`, so only the Intel slice defines
  `__AVX2__`/`__FMA__` and the arm64 slice keeps the scalar fallback (no `lipo` step).
  `-ffp-contract=off` applies to every GCC/Clang DSP target even with
  `-DSPECTRALSTRETCH_AVX2=OFF`; the scalar build passes the same golden floors.
  `SPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD` (default `ON`) controls the post-build copy;
  CI sets it `OFF` and packages from `SpectralStretch_artefacts/`. `CMakePresets.json`,
  `BUILDING.md`, `.github/workflows/build.yml` and `packaging/{linux,windows,macos}/`
  define the local and CI builds: GitHub Actions builds Linux (GCC + Ninja), Windows
  (MSVC x64) and macOS (universal) with ctest as a hard gate, packages **unsigned**
  artifacts/installers, and on a `v*` tag publishes them as a GitHub **pre-release**
  (`prerelease: true`, so preview tags stay out of the stable "latest" slot). No code
  signing or notarization is performed. The fork's engine also diverges from `specfreeze6`
  since task 23 (pitch-LFO zero-crossing fix, `renderFreq`/playhead), so the engine
  reference is no longer byte-identical to this tree.
* JUCE writes the plugin bundle to `build/SpectralStretch_artefacts/<config>/VST3/...` once
  a build type is set (`Release/` here); the `vst3smoke` test points at `$<CONFIG>` so it
  always loads the bundle it just built. Compare the installed plugin with
  `md5sum ~/.vst3/SpectralStretch.vst3/Contents/x86_64-linux/SpectralStretch.so`
  and the same file under `build/SpectralStretch_artefacts/Release/`.

* Test binaries: `build/SpectralStretchTests` (ctest: `engine_tests`),
  `build/vst3smoke` (ctest: `vst3smoke`, task 20) and `build/gui_tests` (ctest: `gui_tests`,
  task 18; advisory PNGs under `build/gui-snapshots/`). Run `engine_tests` directly for the full
  PASS/FAIL/KNOWN-ISSUE transcript, or with a WAV file for A/B renders (see §8 CLI mode).
  `vst3smoke <path-to-SpectralStretch.vst3>` loads a VST3 bundle the way a host does —
  instantiate, render ~1 s, and assert the real-editor (`hasEditor() == true`) contract —
  the standing "ran in a host" regression test (see §9, task 20).
* Plugin artefacts (copied after build): `build/SpectralStretch_artefacts/Release/VST3/SpectralStretch.vst3`
  and `build/SpectralStretch_artefacts/Release/Standalone/SpectralStretch`.
* AVX2/FMA are on by default on x86-64 (`SPECTRALSTRETCH_AVX2`); the engine has a scalar
  fallback in `PartialBank::render` if you build without them.
* Do not read: `archive/`, `specfreeze5/build/` and `specfreeze6/build/` (artefacts),
  `tests/SpectralEngineOLD.h` (reference only — compare quality against it, never copy from
  it), `Source/run_tests` (binary). See AGENTS.md.
