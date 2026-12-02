# Developing SpectralStretch: build, test and hack on the engine

SpectralStretch is the active GUI fork of the SpectralStretch engine: a real-time
sine-partial + residual time-stretcher/resynthesiser with a fresh horizontal editor
(`Source/Ui*.{h,cpp}`). The DSP lives in `Source/`; [architecture.md](architecture.md) is
the engine reference, and `tests/reconstruction-baseline.txt` holds the golden wet-vs-dry
floors. Plugin identity: product `SpectralStretch`, manufacturer `Cust`, plugin code `SpS7`,
version 0.2.0 — so it coexists with `SpectralStretch5` (`SpSt`, frozen prototype) and
`SpectralStretch6` (`SpS6`, engine-only reference).

**Just want to use the plugin?** See the user guide in [README.md](README.md): what it
sounds like, what every control does, and the download link. This guide is for building,
testing and modifying it.

This guide covers a clean Linux build. **Windows and macOS universal builds, the CI
matrix and unsigned downloads are documented in [BUILDING.md](BUILDING.md).** The plugin
builds as **VST3** and **Standalone** on Linux, Windows (MSVC x64) and macOS
(universal arm64 + x86_64); AVX2/FMA is an x86-64 fast path and a portable scalar build
also exists (see [Options](#5-options)). Tagged releases attach **unsigned** Windows and
macOS installers (Gatekeeper/SmartScreen warning: see
[BUILDING.md](BUILDING.md#5-unsigned-artifacts-gatekeeper--smartscreen)).

---

## 1. Requirements

- **CMake ≥ 3.22**, a **C++17** compiler, **git**, `pkg-config`, and **network access on the
  first configure** (CMake fetches JUCE **8.0.4** via `FetchContent`).
- An **x86-64 CPU with AVX2/FMA** for the fast DSP path (2013 or newer). The engine still
  builds and runs without AVX2 via `-DSPECTRALSTRETCH_AVX2=OFF`.
- Linux audio/graphics headers for the plugin + standalone host.

**Arch / EndeavourOS**
```bash
sudo pacman -S --needed base-devel cmake git alsa-lib libx11 libxcomposite libxcursor \
  libxext libxinerama libxrandr libxrender freetype2 fontconfig
```

**Ubuntu / Debian**
```bash
sudo apt update
sudo apt install build-essential cmake git libasound2-dev libx11-dev \
  libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev \
  libxrender-dev libfreetype6-dev libfontconfig1-dev
```

**Fedora**
```bash
sudo dnf install gcc-c++ cmake git pkg-config alsa-lib-devel libX11-devel \
  libXcomposite-devel libXcursor-devel libXext-devel libXinerama-devel libXrandr-devel \
  libXrender-devel freetype-devel fontconfig-devel
```

---

## 2. Clean build (VST3 + Standalone + tests)

From the `SpectralStretch/` directory:

```bash
# start from scratch (safe: only removes the build tree)
rm -rf build

# configure; Release (-O3) is the default in CMakeLists.txt
cmake -S . -B build -DSPECTRALSTRETCH_BUILD_TESTS=ON

# build everything (VST3, Standalone, engine battery, vst3smoke, gui_tests)
cmake --build build -j"$(nproc)"
```

The first configure clones JUCE 8.0.4 into `build/_deps/juce-src` (a few minutes). Later
builds reuse it. Without network access, point at an existing checkout:

```bash
cmake -S . -B build -DSPECTRALSTRETCH_BUILD_TESTS=ON \
  -DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/juce-src
```

If you only want the plugin (skip the offline tests):

```bash
cmake -S . -B build
cmake --build build --target SpectralStretch_All -j"$(nproc)"
```

> `SpectralStretch` on its own is only the shared-code static library. The plugin targets are
> **`SpectralStretch_VST3`**, **`SpectralStretch_Standalone`**, or **`SpectralStretch_All`**.

---

## 3. Outputs

| Artefact | Path |
|---|---|
| VST3 bundle | `build/SpectralStretch_artefacts/Release/VST3/SpectralStretch.vst3` |
| Standalone app | `build/SpectralStretch_artefacts/Release/Standalone/SpectralStretch` |
| Engine battery | `build/SpectralStretchTests` |
| GUI contract test | `build/gui_tests` |
| GUI snapshots (advisory) | `build/gui-snapshots/editor_<w>x<h>.png` |

`COPY_PLUGIN_AFTER_BUILD` is enabled in `CMakeLists.txt`, so building the VST3 also copies
the bundle to:

```
~/.vst3/SpectralStretch.vst3
```

A VST3 bundle is a **directory**, not a zip. Verify the installed binary matches the fresh
artefact:

```bash
md5sum ~/.vst3/SpectralStretch.vst3/Contents/x86_64-linux/SpectralStretch.so \
       build/SpectralStretch_artefacts/Release/VST3/SpectralStretch.vst3/Contents/x86_64-linux/SpectralStretch.so
```

If the automatic copy did not run (e.g. `~/.vst3` not writable), copy it manually:

```bash
mkdir -p ~/.vst3
cp -r build/SpectralStretch_artefacts/Release/VST3/SpectralStretch.vst3 ~/.vst3/
```

Then rescan plugins in your host. The standalone app can be launched directly for a quick
check (the fresh SpectralStretch editor opens).

---

## 4. Run the tests

```bash
ctest --test-dir build --output-on-failure
```

Expected: **3/3** (`engine_tests`, `vst3smoke`, `gui_tests`). The run prints the exact
PASS/`ok` counts; do not treat a count copied into a document as a contract.

1. `engine_tests` — the engine battery: absolute wet-vs-dry reconstruction against
   `tests/reconstruction-baseline.txt`, per-FFT-size rows, multi-rate, structural invariants,
   feature checks, and the real-material benchmark `tests/data/prog-amen-8a.wav`.
2. `vst3smoke` — a headless in-process VST3 host: discovers, instantiates, round-trips
   parameters, renders 1 s, checks `hasEditor() == true`, and creates/sizes/paints the real
   editor into an Image.
3. `gui_tests` — the headless GUI contract. It walks the component tree by component ID
   (never display text) and gates the editor size and resizability, one bound control per
   APVTS parameter, control types, combo selection sync, the dial tiers and hero styling,
   arc floors, the responsive card/dial geometry, ASCII-only text, and the live displays
   driven through `prepareToPlay()`/`processBlock()`: the waveform's A/B envelope, Follow
   window and playhead, and the spectrograph's trail, axis, tilt, scroll speed,
   continuity and colour map. The PNGs in `build/gui-snapshots/` are advisory artefacts;
   only the pixel-gated facts (overlay colours, the 0 dB and -45 dB bands, the marker
   movement) are hard gates.

The battery prints `PASS` / `FAIL` / `KNOWN-ISSUE` lines; only `FAIL` fails the run.

### Warning audit (project sources)

A normal build enables JUCE's recommended warning set on the plugin, `vst3smoke` and
`gui_tests`. To surface **our** warnings with the full local set (GCC/Clang: `-Wall -Wextra
-Wshadow -Wunused-parameter -Wpedantic -Wfloat-equal`; MSVC: `/W4`), build a separate tree
with the flags on the compiler and grep only `Source/`:

```bash
cmake -S . -B build-warn -DCMAKE_BUILD_TYPE=Release -DSPECTRALSTRETCH_BUILD_TESTS=ON \
      -DSPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD=OFF \
      -DCMAKE_CXX_FLAGS="-Wall -Wextra -Wshadow -Wunused-parameter -Wpedantic -Wfloat-equal"
cmake --build build-warn -j 2>&1 | grep 'warning:' | grep 'SpectralStretch/Source/'
```

Expected: **no output** (`Source/` is warning-free under that set). Two families of
warnings are intentional and are **not** fixed: JUCE/third-party warnings (including the
`lto-wrapper` serial-compilation note) and the frozen `tests/SpectralEngineOLD.h` v4 CLI
reference, which is a verbatim copy kept only for the manual WAV A/B. Do not add a blanket
`-Werror` across the JUCE targets.

---

## 5. Options

| CMake option | Default | Meaning |
|---|---|---|
| `CMAKE_BUILD_TYPE` | `Release` (set by `CMakeLists.txt`) | `Release` = `-O3 -DNDEBUG`. Keep it for a usable plugin. |
| `SPECTRALSTRETCH_BUILD_TESTS` | `OFF` | Build `SpectralStretchTests`, `vst3smoke`, `gui_tests` and register ctest. |
| `SPECTRALSTRETCH_AVX2` | `ON` | AVX2/FMA DSP path. Set `OFF` for a portable build (slower; no AVX2 CPU requirement). |
| `SPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD` | `ON` | Copy the built VST3/Standalone into the user plugin folder. Set `OFF` for CI/packaging from the artefacts tree. |

Examples:

```bash
# portable / older CPU
cmake -S . -B build -DSPECTRALSTRETCH_AVX2=OFF
cmake --build build --target SpectralStretch_All -j"$(nproc)"

# debug build (not bit-identical to Release; for debugging only)
cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug -DSPECTRALSTRETCH_BUILD_TESTS=ON
cmake --build build-debug -j"$(nproc)"
```

> **Do not add `-ffast-math`.** The project uses `-ffp-contract=off` deliberately: at `-O3`
> that is what keeps the output bit-identical to the unoptimised build and the golden
> reconstruction floors stable. `-march=native` is likewise not used.

---

## 6. Rebuilding after a source change

```bash
cmake --build build -j"$(nproc)"
```

The VST3 is re-copied to `~/.vst3` automatically. If a host has the plugin loaded, close the
host (or its plugin host process) before replacing the `.so`.

---

## 7. Troubleshooting

- **Configure fails while fetching JUCE** — no network/proxy access. Either allow
  `github.com`, or point CMake at a local JUCE 8.0.4 checkout:
  ```bash
  cmake -S . -B build -DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE-8.0.4
  ```
- **Missing `alsa/asoundlib.h`, `X11/...`, `ft2build.h`** — install the dev packages listed
  in [Requirements](#1-requirements) for your distro.
- **Plugin does not appear in the host** — confirm
  `~/.vst3/SpectralStretch.vst3/Contents/x86_64-linux/SpectralStretch.so` exists, then
  rescan. Some hosts cache plugin lists; restart the host after a rebuild.
- **Illegal instruction on an old CPU** — rebuild with `-DSPECTRALSTRETCH_AVX2=OFF`.

---

## 8. Where things are

| Path | Purpose |
|---|---|
| `Source/SpectralEngine.h` | API, `Params`, state, tuning constants |
| `Source/EngineCore.cpp` | prepare/reset, render loop, playhead, frame loading |
| `Source/Analysis.cpp` | short-window/noise setup, measured residual (step 9) |
| `Source/Partials.cpp` | peak picking, bank cap, tracking, rotors, phase lock, clones (steps 1–3, 6b, 7, 8) |
| `Source/Leakage.cpp` | leakage-corrected peak re-estimation (step 4 pass 1b) |
| `Source/Shaping.cpp` | sub-bin refinement, formant warp, tilt, limiter, gate, envelope lock (steps 4–6) |
| `Source/LowBand.cpp` | dedicated sub-cut low-band tracker (step 4c) |
| `Source/ClosePair.cpp`, `ClosePairFit.{h,cpp}` | long-window close-pair resolver and its fit helpers (step 4d) |
| `Source/Blur.cpp` | blur as ghost diffusion (step 6a) |
| `Source/PluginProcessor.{h,cpp}` | JUCE processor, parameter layout, real editor factory |
| `Source/UiControlSpec.h` | display metadata: hero tiers, labels, arc floors |
| `Source/UiLookAndFeel.{h,cpp}` | dark flat theme, circular rotary knobs, arc floors + hero style |
| `Source/UiEditor.{h,cpp}` | horizontal editor (header + waveform + spectrograph + bounded responsive dial zone), one HELP toggle and one bound control per APVTS parameter |
| `Source/UiEditorLayout.cpp` | responsive dial-zone packing: content-driven zone size, four card columns, standard dial tiers 96/62/48 (all >= 48 px) |
| `Source/UiEditorHelp.cpp` | help-mode behaviour: hover hit-testing, ring refresh, nearby dialog placement |
| `Source/UiGroupCard.{h,cpp}` | one bordered functional-group card + header strip |
| `Source/UiHelp.{h,cpp}`, `UiHelpText.h` | help overlay + dialog components and the per-parameter musician text map |
| `Source/UiHistory.h` | UI-only lock-free input/wet history: decimated 30 s envelope + live adaptive Follow copy |
| `Source/UiWaveform.{h,cpp}` | full-buffer waveform, antialiased envelope, always-white playhead, buffer-relative readout, adaptive live Follow, A/B overlay + Difference legend, WARMING UP, 60 Hz playhead remap, FREE RUN-only hover/seek |
| `Source/UiWaveformEnvelope.cpp` | sub-column envelope sampling, dry/wet/Difference-overlap region split, filled envelope Paths (fill-only full buffer, 1 px Follow core) |
| `Source/UiSpectrograph.{h,cpp}` | narrow right colour spectrogram strip: control/host half (layout, 60 Hz hop-rate tap tick, display-only tilt/axis/speed, cached paint) |
| `Source/UiSpectroTrail.cpp` | spectrogram trail data: per-column history, resize-safe image, scroll accumulator, test seams, log-frequency mapping, pending/sliced AXIS/TILT re-render |
| `Source/UiSpectroTrailDraw.cpp` | float-coordinate antialiased trace + identity connector drawing, batched per level bucket in a 1-column local image |
| `Source/UiSpectroTrace.h` | internal display constants + colour/mapping primitives shared by the three spectrograph TUs |
| `Source/run_tests.cpp` | the offline oracle / WAV renderer |
| `Source/vst3smoke.cpp` | headless VST3 host harness (real editor) |
| `Source/gui_tests.cpp` | headless GUI contract + advisory snapshots |
| `tests/reconstruction-baseline.txt` | committed golden wet-vs-dry floors |
| `architecture.md` | [engine reference](architecture.md), pipeline walkthrough, known issues |

---

## See also

- [README.md](README.md) - the user guide: what the plugin does and every control explained.
- [BUILDING.md](BUILDING.md) - Windows/macOS builds, presets, packaging, CI and releases.
- [architecture.md](architecture.md) - the engine reference (pipeline, tuning, known issues).
- [CMakePresets.json](CMakePresets.json) - the `linux-release`, `windows-release` and
  `macos-universal-release` presets (they turn the test suites on; the README's
  "Build it yourself" blocks are the plugin-only path).
