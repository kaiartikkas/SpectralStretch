# Changelog

All notable changes to SpectralStretch. The current release is **v1.0.1**; the earlier
**v1.0**, `v0.1`/`v0.2` betas and the `v7.0.0-prealpha` tag are historical.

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
