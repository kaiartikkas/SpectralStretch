# Building SpectralStretch on Linux, Windows and macOS

SpectralStretch builds as a **VST3** and a **Standalone** application from the same CMake
project. The DSP is portable C++17; AVX2/FMA is an optional fast path (x86-64 only) and the
engine has a scalar fallback. The offline tests (`engine_tests`, `vst3smoke`, `gui_tests`) are
a **hard gate** on every platform.

The canonical repository is **https://github.com/kaiartikkas/SpectralStretch**, branch
`main`. This v7 fork is an **internal pre-alpha**; the **public build remains v1**.
Prebuilt unsigned downloads would be attached to the tag releases at
<https://github.com/kaiartikkas/SpectralStretch/releases> (`v*` tags), but nothing is
tagged or published from this tree until the maintainer explicitly decides to.

> **This fork's engine diverges from `specfreeze6` since task 23** (pitch-LFO zero-crossing
> fix and the exposed render frequency / playhead). Do not assume the `specfreeze6` engine
> reference still matches this tree byte for byte; `tests/reconstruction-baseline.txt` in
> this repository is the golden baseline for this fork.

---

## 1. Requirements

Common: **CMake ≥ 3.22**, **git**, a **C++17** compiler, and network access on the first
configure (CMake fetches **JUCE 8.0.4** with `FetchContent`).

- **Linux:** GCC or Clang, `pkg-config`, and the ALSA/X11/freetype development headers.
  - Arch: `sudo pacman -S --needed base-devel cmake git alsa-lib libx11 libxcomposite libxcursor libxext libxinerama libxrandr libxrender freetype2 fontconfig`
  - Debian/Ubuntu: `sudo apt install build-essential cmake git libasound2-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libfreetype6-dev libfontconfig1-dev`
- **Windows:** Visual Studio 2022 with the *Desktop development with C++* workload
  (MSVC x64). CMake is included with VS; Inno Setup 6 (`iscc`) is only needed to build the
  installer and is preinstalled on the GitHub `windows-latest` runners.
- **macOS:** Xcode Command Line Tools (`xcode-select --install`) and CMake. Builds are
  **universal** (arm64 + x86_64) by default in the preset/CI.

If you have an existing JUCE 8.0.4 checkout, avoid the download with
`-DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/juce-src`.

---

## 2. Local build commands

All commands are run from the `SpectralStretch/` directory. `Release` is the default build
type (`-O3 -DNDEBUG`); the DSP must not ship unoptimised.

### Linux

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSPECTRALSTRETCH_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The post-build copy installs the plugin to `~/.vst3/SpectralStretch.vst3`. Add
`-DSPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD=OFF` to build only into the artefacts tree.

Portable scalar build (no AVX2/FMA; needed only for pre-2013 x86-64 CPUs or for the
scalar-path check):

```bash
cmake -S . -B build-scalar -DCMAKE_BUILD_TYPE=Release \
      -DSPECTRALSTRETCH_BUILD_TESTS=ON -DSPECTRALSTRETCH_AVX2=OFF \
      -DSPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD=OFF
cmake --build build-scalar --parallel
ctest --test-dir build-scalar --output-on-failure
```

The golden reconstruction floors must pass with AVX2 off as well; task 25 verified this on
Linux (see the session report / `architecture.md` §10).

### Windows (MSVC x64)

From a *Developer PowerShell for VS 2022* (or any shell with `cmake` and the MSVC
environment):

```powershell
# one line (PowerShell does not use cmd.exe's ^ continuation):
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DSPECTRALSTRETCH_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
``` The VST3 bundle is written to
`build\SpectralStretch_artefacts\Release\VST3\SpectralStretch.vst3`, the standalone to
`build\SpectralStretch_artefacts\Release\Standalone\SpectralStretch.exe`.

Package (zip + unsigned Inno Setup installer; requires Inno Setup 6):

```powershell
.\packaging\windows\package.ps1 -BuildDir build -Config Release -OutDir dist -Version 7.0.0
```

Outputs:
- `dist\SpectralStretch-7.0.0-windows-x64.zip` — the `.vst3` bundle and the standalone `.exe`
- `dist\SpectralStretch-7.0.0-windows-x64-setup.exe` — unsigned installer
  (`{commonpf}\VST3\SpectralStretch.vst3`, `{autopf}\SpectralStretch\SpectralStretch.exe`)

### macOS universal (arm64 + x86_64)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
      -DSPECTRALSTRETCH_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Package (unsigned universal `.pkg`):

```bash
bash packaging/macos/package.sh build dist 7.0.0
```

Output: `dist/SpectralStretch-7.0.0-macos-universal.pkg`, containing
`/Applications/SpectralStretch.app` and
`/Library/Audio/Plug-Ins/VST3/SpectralStretch.vst3`. The script runs `lipo -archs` on both
binaries and fails if either slice is missing.

**AVX2 on the universal build.** `CMAKE_SYSTEM_PROCESSOR` is `arm64` on an Apple-Silicon
runner, so the old processor check would have disabled AVX2 for both slices. The project
now detects `x86_64` from `CMAKE_OSX_ARCHITECTURES` and applies
`-Xarch_x86_64 -mavx2 -Xarch_x86_64 -mfma`; AppleClang passes those options to the Intel
slice only (where they define `__AVX2__`/`__FMA__`), while the arm64 slice keeps the
engine's scalar fallback. One compile produces one universal binary — no separate `lipo`
step. `-ffp-contract=off` stays on for both slices, and MSVC explicitly gets `/fp:precise`
(never `/fp:fast`).

### Presets

`CMakePresets.json` mirrors the commands above:

```bash
cmake --list-presets
cmake --preset linux-release && cmake --build --preset linux-release && ctest --preset linux-release
# Windows:        cmake --preset windows-release        ... ctest --preset windows-release
# macOS universal: cmake --preset macos-universal-release ... ctest --preset macos-universal-release
# scalar Linux:   cmake --preset linux-release-scalar   ... ctest --preset linux-release-scalar
```

Local presets leave the post-build copy **on**; CI adds
`-DSPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD=OFF` so packaging reads only the artefacts tree.

---

## 3. Tests

```bash
ctest --test-dir build --output-on-failure     # Linux/macOS
ctest --test-dir build -C Release --output-on-failure   # Windows (multi-config)
```

Expected: **3/3**

1. `engine_tests` — the offline oracle: absolute wet-vs-dry reconstruction against
   `tests/reconstruction-baseline.txt` (140 PASS lines), per-FFT-size rows, structural
   invariants, feature checks, and the real-material benchmark. Only `FAIL` fails the run.
2. `vst3smoke` — headless in-process VST3 host load: discover, instantiate, parameters,
   1 s render, real editor created/sized/painted.
3. `gui_tests` — headless GUI contract (255 `ok` lines plus advisory PNG snapshots).

The golden baseline is monotone and must never regress: a change that lowers a §1/§1b row
is a failure, not a baseline update.

---

## 4. CI and releases

`.github/workflows/build.yml` runs on `push` to `main`, on `pull_request`, on
`workflow_dispatch`, and on `v*` tags. Tests are a hard gate on every platform.

| Job | Runner | Build | Artifact |
|---|---|---|---|
| `linux` | `ubuntu-latest` | GCC, Ninja, Release, AVX2 | `SpectralStretch-<v>-linux-x86_64.tar.gz` (VST3 + standalone) |
| `windows` | `windows-latest` | MSVC x64 (VS 2022), Release, `/arch:AVX2` | zip + unsigned Inno Setup `setup.exe` |
| `macos` | `macos-14` | AppleClang, Release, `arm64;x86_64` universal | unsigned universal `.pkg` |

Steps per job: checkout → install host dependencies → cache JUCE (`build/_deps`, keyed on
the pinned 8.0.4) → configure with `-DSPECTRALSTRETCH_BUILD_TESTS=ON` and
`-DSPECTRALSTRETCH_COPY_PLUGIN_AFTER_BUILD=OFF` → build → `ctest` → package → upload
artifacts.

**Tag releases (dormant).** The `release` job **is present but dormant**: it only runs
when the maintainer explicitly creates and pushes a `v*` tag (after the three platform
jobs pass), and then it downloads all artifacts and creates/updates a GitHub Release with
`softprops/action-gh-release` using the built-in `GITHUB_TOKEN`. Normal work on this v7
fork never tags or publishes anything: it is an **internal pre-alpha** and the public
build remains **v1**. No signing secrets are used and no artifact is signed.

---

## 5. Unsigned artifacts (Gatekeeper / SmartScreen)

The user decision is **no code signing and no notarization** (too much process for the
number of users). Everything published is unsigned:

- **macOS:** the `.pkg` is unsigned and un-notarized. Gatekeeper will refuse a plain
  double-click. Either right-click the `.pkg` (or the installed app) → **Open**, or clear
  the quarantine attribute:
  ```bash
  xattr -dr com.apple.quarantine ~/Downloads/SpectralStretch-7.0.0-macos-universal.pkg
  # after installing, if the app is still quarantined:
  xattr -dr com.apple.quarantine /Applications/SpectralStretch.app
  ```
  The plugin bundle has the same caveat; the host may need the same treatment.
- **Windows:** the installer and executables are unsigned, so SmartScreen shows
  "Windows protected your PC" → **More info** → **Run anyway**. If a DAW refuses to load
  the plugin, right-click the `.vst3`/`.exe` → **Properties** → **Unblock**, or run
  `Unblock-File` on the downloaded archive before extracting.
- **Linux:** no signing gate; the tarball is unsigned too.

---

## 6. Repository, branch and first push

The GitHub repository is **https://github.com/kaiartikkas/SpectralStretch** (branch
`main`). Its current `main` is an "Initial commit" with **no common ancestor** with this
local history, so the first push must replace it:

```bash
git remote add github https://github.com/kaiartikkas/SpectralStretch.git   # if missing
git push --force github main        # user action; this task cannot push
# Only when the maintainer decides to cut a pre-alpha release (never automatic):
git tag v7.0.0 && git push github v7.0.0
```

A tag push is what would build and attach release artifacts for the README's "Releases
page" link. The `v*` job stays dormant until then; this v7 fork is an internal pre-alpha
and nothing is tagged by the normal workflow. Force-pushing `main` after every local
rebase would drop the previous GitHub history; do it deliberately.

---

## 7. Outputs cheat sheet

| Platform | VST3 | Standalone |
|---|---|---|
| Linux | `build/SpectralStretch_artefacts/Release/VST3/SpectralStretch.vst3` | `.../Release/Standalone/SpectralStretch` |
| Windows | `build\SpectralStretch_artefacts\Release\VST3\SpectralStretch.vst3` | `...\Release\Standalone\SpectralStretch.exe` |
| macOS | `build/SpectralStretch_artefacts/Release/VST3/SpectralStretch.vst3` | `.../Release/Standalone/SpectralStretch.app` |

Verify the installed Linux bundle matches the fresh artefact:

```bash
md5sum ~/.vst3/SpectralStretch.vst3/Contents/x86_64-linux/SpectralStretch.so \
       build/SpectralStretch_artefacts/Release/VST3/SpectralStretch.vst3/Contents/x86_64-linux/SpectralStretch.so
```
