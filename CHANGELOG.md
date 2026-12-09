# Changelog

All notable changes to SpectralStretch. The current release is **v1.0.2**; the earlier
**v1.0.1**, **v1.0**, `v0.1`/`v0.2` betas and the `v7.0.0-prealpha` tag are historical.

## v1.0.2 — 2026-12-09

A stabilisation release for speed changes and the Hold tick, with a wider optional bank and
an honest large-FFT measurement.

### Fixed
- **Speed-change clicks.** Moving the playback speed across 0 %, ±100 % (either direction),
  or hitting the 1.0x write-head clamp no longer steps the model. The 0 % reversal conjugates
  the rotor state so the rendered value and slope are continuous; the ±100 %/clamp phase-lock
  factor is smoothed and the correction rate capped, so the stored phase error becomes a short
  glide instead of a one-hop jump. The new regression probes cover 1 kHz and 1+2 kHz through
  0 %, ±100 %, the buffered 200 % case, the streaming 50→200 % clamp, and the 1×/2×/3×/4×
  controls.
- **Hold 1/16 right-biased tick click.** The frame-hold tick now takes the correlated stereo
  path (frequency coupling + shared-pair image lock) and applies the accumulated phase/image
  correction through the rotor increment of the first held hops, instead of a one-hop state
  write. On the deep-bass excerpt the 0.8x right tick peak falls from 17,746x to 1,113x (left
  1,155x); the 0.5x high second-difference event is the intended bass note transition, not a
  phase step.

### Improved
- **Hold 1/16 bass image.** The hold-off / hold tick image is substantially closer: at 100 %
  side/mid +6.62 → +3.75 dB and correlation 0.218 → 0.614; at 80 % +1.38 → −0.05 dB and
  0.559 → 0.717; at 50 % the side/mid stays within +0.5 dB. The 100 % frozen-frame image is
  still wider than Hold Off; the committed check runs at the documented +4 dB/0.60 bound.
- **Slow-speed deep-bass stereo width.** Mutual-nearest L/R peak pairing, a band-aware
  matching tolerance and a content-time q one-pole replace the greedy fixed-tolerance merge.
  At 80 % the width is +2.16 → +1.91 dB over the 100 % render (correlation 0.738 → 0.789,
  92.6 % of the matched 100 % reference); at 50 % +2.03 → +1.69 dB and 0.818 → 0.915. The pan,
  amen and no-added-click gates are unchanged.

### Added
- **Bank choices 1024 and 2048** (default stays **512**). The extra slots reduce the
  bank-cap fold on dense material at high FFT sizes: at 32768 / Bank 2048 the dense-sample
  SNR rises ~1.5 dB and the top-octave SNR ~5x. The scan is still ~87 % saturated on very
  dense material, and the cost is CPU (~+37 ms/s at 32768 on the test machine) and a bounded
  spectrograph display ring; 2048 is optional, not a new default.

### Tests
- The large-N measurement now uses a latency-fed `probeLowTone` and a mid-signal window, so
  the old "pure-tone plateau" is gone. The 16384/32768 reconstruction floors were raised
  (square/chord ~93–99 dB; 10–30 Hz tones 88–98 dB). This is a measurement correction: the
  default audio renders and the golden default rows are unchanged.
- Suite: 502 engine checks, 938 GUI checks, 0 FAIL, 0 KNOWN-ISSUE.

### Compatibility
- No change to host support, preset format, parameter IDs or plugin identity (`SpectralStretch`,
  code `SpS7`). Bank indices 0–8 (2…512) keep their meaning; 1024/2048 are appended.
- Defaults are unchanged: the reconstruction baseline's default rows are the same audio; only
  the large-N measurement windows and floors changed.

## v1.0.1 — 2026-12-04

A patch release for the Blur **Tension** control at its maximum setting.

### Fixed
- **Blur Tension at 100 %** no longer collapses the ghost cloud into the harsh,
  over-focused sound it produced in v1.0. The exact full collapse is now deliberately
  unreachable: the effective tension tops out at **99.99 %** while the control still
  displays **100 %**. At that setting the ghosts sit on the source frequency to within a
  few hundredths of a cent, keep their normal weights, and stay **audible partials** in the
  ordinary diffused cloud — the same musical blur as the rest of the dial, without the
  coherent-copy phase/level artefacts of a true step-0 collapse.
- The engine clamps the value itself as well, so presets and automation cannot reach the
  unreachable setting even if they carry an out-of-range tension.

### Changed
- Blur Tension's range, default, preset compatibility and displayed readout are unchanged;
  only the effective maximum is capped. A Tension parameter that reads `1.0` (100 %) in an
  old preset now resolves to the capped, musical setting.
- Version bumped to **1.0.1**. Plugin identity is unchanged (`SpectralStretch`, code
  `SpS7`), so it upgrades in place and still coexists with `SpectralStretch5`/`6`.

### Docs
- README, BUILDING, DEVELOPING and architecture now describe the capped tension and the
  v1.0.1 release.
- README carries an explicit note that the project is fully AI-generated.

### Compatibility
- No change to the reconstruction path at default settings: the golden wet-vs-dry floors,
  the engine battery (381 checks) and the GUI contract (932 checks) are unchanged and pass.
- No change to hosts, preset format, parameter IDs or plugin identity.
