#pragma once

// SpectralEngine.h
// ----------------------------------------------------------------------------
// Sinusoidal-model resynthesis engine for SpectralStretch: API + state.
// Plain C++17, no JUCE dependency (so it can be unit-tested on its own).
//
// Pipeline (per channel):
//   input -> circular history buffer
//   every hop: centred Hann FFT frame -> peak picking -> partial tracking
//              -> per-partial amplitude ramp + phase-locked rotor
//   per sample: bank of complex rotors (SIMD) [+ optional noise layer]
//   short (~5 ms) analysis at the same centre keeps the sines' energy locked to the
//   source's true short-time envelope (no pre-echo, crisp attacks)
//
// Implementation is split by concern so each file stays small (on purpose):
//   SpectralMath.h   shared fast math + real FFT
//   PartialBank.h    SIMD sine bank + noise layer
//   EngineCore.cpp   setup, reset, per-sample render, playhead, frame loading
//   Analysis.cpp     short-window/noise analysis setup, noise layer update
//   Partials.cpp     peak picking, partial tracking, rotor/amplitude updates
//   Shaping.cpp      v5 artistic stages: limiter, gates, tilt, envelope lock
// ----------------------------------------------------------------------------

#include "SpectralMath.h"
#include "PartialBank.h"

#include <cstdint>
#include <memory>
#include <random>
#include <vector>

namespace ss
{

// All per-sample parameters in one struct. speed/pitch/refractor are v4 controls;
// every artistic control is an exact identity at its default:
//   formantSemis (0), release (0), floorGate dB (<= -90 = built-in gate only),
//   loudnessGate dB (>= 0 = off), spectralTilt (0 = flat),
//   phaseDecorrelation (0), sineLimiterThreshold linear amplitude (>= 1 or <= 0 = off),
//   interpolation (cubic = v4 behaviour).
// Interpolation of the analysis frames: off = stepped (no interpolation, granular sound),
// linear, cubic (default, v4 behaviour).
// ============================================================================
// Read-only analysis snapshot for the UI (task 17, spec §3).
// A plain copy of existing per-channel state for the editor's spectrograph —
// the live partials being synthesized and the smoothed noise-floor shape.
// NO new engine state and NO behaviour change: `takeSpectrumView()` (below)
// is a `const noexcept` pure read of the members the audio path already
// writes (EngineCore.cpp), so the audio path and the ctest oracle are
// structurally unaffected. This is the guardrail's one exception (spec §8).
// ============================================================================
struct PartialInfo
{
    float freq = 0.0f;   // Hz
    float amp = 0.0f;    // linear amplitude (already shaped by comp/envGain)
};

struct ChannelView
{
    std::vector<PartialInfo> partials;   // live partials, in render order
    std::vector<float> noiseBandHz;      // fine-band centre Hz
    std::vector<float> noiseBandRms;     // smoothed noise-floor shape (linear)
    float residual = 0.0f;               // engine residual, 0..1
};

struct SpectrumView
{
    double sampleRate = 0.0;
    int fftSize = 0;
    int hop = 0;
    int latency = 0;
    int numChannels = 0;
    std::vector<ChannelView> channels;

    // ---- playhead / buffer fields (task 18, spec §4) ----------------------
    // Filled by extendWithPlayhead() (below); zero/empty until then.
    int64_t writeCount = 0;     // head of the input history
    double  readPos      = 0.0; // analysis playhead (sample index into history)
    double  effSpeed     = 1.0; // actual playhead advance last hop
    double  lagMax       = 0.0; // lookback horizon (maxZoneSeconds * fs)
    std::vector<float> historyL;   // chan[0].buf, last H samples
    std::vector<float> historyR;   // chan[1].buf, last H samples (empty if mono)
    int historyLength = 0;         // H (the number of samples copied)
};

enum class Interp { off, linear, cubic };
struct Params
{
    float speed = 1.0f;
    float pitchSemis = 0.0f;
    float formantSemis = 0.0f;   // (task 02b) amplitude-envelope warp in st; 0 = exact no-op (no frequency change)
    float refractor = 0.0f;
    float release = 0.0f;
    float floorGate = -120.0f;
    float loudnessGate = 0.0f;
    float spectralTilt = 0.0f;
    float phaseDecorrelation = 0.0f;
    float sineLimiterThreshold = 1.0f;
    // (task 03) Harmonic cloning: duplicate the live partial set at a fixed shift, at a
    // per-clone amplitude, with a small stable per-clone detune. cloneAmount 0 = exact
    // no-op (no ghost is spawned at all). cloneSpread 0 = clones land exactly on the shift.
    float cloneAmount = 0.0f;      // 0..1 (plugin % · 0.01); 0 = off
    float cloneShift = 12.0f;      // semitones, -24..24; ghost freq = f · 2^(shift/12)
    float cloneSpread = 0.15f;     // 0..1 (plugin % · 0.01); stable per-clone detune depth
    // (task 04) Partial FM: coherent, rate-controlled per-partial phase modulation. Every
    // partial (measured + clone ghost) gets the SAME phase offset sin(φ) from one shared
    // accumulator, scaled by its rank (High-Emphasis). Phase-only (unit rotor rotation), so
    // energy is invariant. fmDepth 0 = exact no-op (no sin, no rotation); fmRate and
    // fmHighEmp are then inert.
    float fmDepth = 0.0f;     // 0..1 (plugin % · 0.01); 0 = off
    float fmRate = 5.0f;      // Hz, 0.1..25 (coherent vibrato rate)
    float fmHighEmp = 1.0f;   // 0..1 (plugin % · 0.01); 1 = full rank emphasis, 0 = flat
    Interp interpolation = Interp::cubic;
};

// ============================================================================
// The engine
// ============================================================================
class SpectralEngine
{
public:
    // ---- tuning constants -------------------------------------------------
    static constexpr int    kMaxPartials   = 512;
    static constexpr int    kMaxChannels   = 2;
    static constexpr double kWindowSeconds = 0.0426;  // long analysis window (frequency resolution)
    static constexpr int    kHopDivisor    = 32;      // hop = window / 32 (smoother amplitude ramps)
    static constexpr double kShortSeconds  = 0.0053;  // short analysis window (time resolution)
    static constexpr float  kEnvDeadDb     = 0.25f;   // short/long energy mismatch ignored below this (hysteresis)
    static constexpr float  kEnvMaxBoostDb = 15.0f;   // max boost applied on a detected attack
    static constexpr float  kEnvMinDb      = -40.0f;  // max attenuation (pre-/post-echo removal)
    static constexpr float  kEnvRiseDb     = 2.0f;    // rise above recent average that counts as an attack
    static constexpr float  kReleaseMaxSecs = 1.5f;   // release = 1 -> this exponential decay time constant
    // Phase decorrelation: per-hop jitter half-width (radians) at depth 1. Coherent structures
    // (a click spike, a tone's in-band energy) lose level ~(1 - (sin j / j)^2), so j is capped
    // where that stays inside the ~1 dB energy budget: j = 0.8 rad -> -0.95 dB at full depth.
    static constexpr float  kPhaseJitterRad = 0.8f;
    // (task 03) Clone spread: max detune (semitones) at cloneSpread 1. Drawn from the seeded
    // per-slot detune[] stream, mirrored per channel (ch.cloneSign) so L != R when spread > 0.
    static constexpr float  kCloneMaxDetuneSt = 0.5f;
    // (task 01b) Sine-limiter makeup-gain cap. At the deepest setting (-96 dB, threshold
    // 10^(-96/20) = 1.585e-5) a full-scale partial is limited to ~0.1*t = 1.585e-6, so the
    // amplitude ratio can reach ~6.3e5 (~116 dB). 1e7 (140 dB) leaves margin for a partial far
    // above the threshold and bounds a near-silent ePost (division safety).
    static constexpr float  kMakeupMax = 1.0e7f;

    // (task 04) Per-rank FM emphasis. rank is the 0-based ascending-frequency index of a
    // peak, nPartials the current peak count. With High-Emphasis 1 the emphasis is the
    // linear rank (rank+1)/nPartials (highest partial = 1.0, lowest = 1/nPartials); with 0
    // it is flat 1.0. The effective peak phase deviation of partial j is then
    //   δ_j = kPhaseJitterRad · fmDepth · fmEmphasis(j, np, fmHighEmp)
    // so at fmDepth 1 / High-Emphasis 1 the highest partial peaks at exactly
    // kPhaseJitterRad (0.8 rad), reusing the bounded decorrelation cap.
    static float fmEmphasis (int rank, int nPartials, float highEmp) noexcept;

    // ------------------------------------------------------------------ setup
    void prepare (double sampleRate, int numChannels, int fftSize, double maxZoneSeconds = 30.0);

    // Re-select the FFT size mid-playback WITHOUT wiping the input history or losing the
    // playhead (a plain prepare() would zero writeCount and recreate the channel buffers).
    // Preserves the most recent input samples and the write count; clears the (now stale)
    // synthesis state via resetSynth(). Safe to call from a non-audio thread while audio
    // continues, provided it is excluded from the audio thread (see the plugin's lock).
    void reprepare (int fftSize);

    // v4's rate-based FFT sizing (the "Auto" default): keeps the long analysis window
    // (~kWindowSeconds) constant in time, so N scales with the sample rate.
    //   44.1/48 kHz -> 2048,  88.2/96 kHz -> 4096,  176.4/192 kHz -> 8192.
    static int autoFFTSize (double sampleRate);

    // Clears all synthesis state (not the input history) and re-syncs the playhead.
    // Call it right AFTER writeFrame() of the current sample.
    void resetSynth();

    int getLatencySamples() const noexcept { return latency; }
    int getFFTSize() const noexcept { return N; }
    int getHopSize() const noexcept { return hop; }

    // Read-only UI snapshot (task 17, spec §3): copies the live partials
    // (freq/amp per channel) + the smoothed noise-floor shape. Pure reads of
    // existing members — no state writes, no non-const calls, no engine-state
    // allocation (only the returned copy allocates). See EngineCore.cpp.
    SpectrumView takeSpectrumView() const noexcept;

    // Read-only UI snapshot extension (task 18, spec §4): fills the
    // playhead/buffer fields of a SpectrumView — writeCount, readPos,
    // effSpeed, lagMax, plus the last `historyLength` samples of the input
    // history per channel, via the existing const copyRange (it already
    // handles ring wrap-around and zero-fills out-of-range). Pure reads of
    // existing members — no state writes, no non-const calls, no new state
    // (only the caller's view copy allocates). See EngineCore.cpp.
    void extendWithPlayhead (SpectrumView& v, int historyLength) const noexcept;

    void setSeed (int newSeed, bool force = false);
    void setBankSize (int n) noexcept { bankSize = std::clamp (n, 2, kMaxPartials); }
    void setResidual (float r01) noexcept { residual = std::clamp (r01, 0.0f, 1.0f); }

    // ------------------------------------------------------------------ audio
    // Call once per sample, BEFORE renderSample / delayedDry.
    void writeFrame (const float* in) noexcept
    {
        const size_t idx = static_cast<size_t> (writeCount & mask);
        for (int c = 0; c < nCh; ++c)
            chan[static_cast<size_t> (c)]->buf[idx] = in[c];
        ++writeCount;
    }

    // Input delayed by exactly getLatencySamples() (aligned with the wet signal).
    float delayedDry (int c) const noexcept
    {
        const int64_t i = writeCount - 1 - latency;
        if (i < 0) return 0.0f;
        return chan[static_cast<size_t> (c)]->buf[static_cast<size_t> (i & mask)];
    }

    void renderSample (const Params& p, float* wetOut);

private:
    struct Channel
    {
        std::vector<float> buf;
        PartialBank bank;
        std::vector<float> trkFreq;     // last measured Hz of each slot
        std::vector<float> prevEffC;    // last effective cycles/sample of each slot
        std::vector<uint8_t> alive, matched;
        std::vector<int> order, newOrder;
        int orderCount = 0;
        int loopCount = 8;
        NoiseLayer noise;
        uint32_t phaseRng = 1u;   // per-channel stream for phase decorrelation (seeded per channel, so L != R)
        float cloneSign = 1.0f;   // (task 03) +1 (L) / -1 (R): mirrors the clone-spread detune per channel (L != R)
        // (task 04 fix) The coherent FM offset is a TEMPORARY per-hop rotation of the unit rotor
        // state: applied for the hop, then undone at the start of the next updateRotors BEFORE
        // the phase-lock prediction. Without the undo the lock both amplifies the offset (it
        // reads the previous hop's δ as phase error at lockW = 1) and, wherever lockW == 0
        // (speed != 1, pitch != 0, free-running ghosts), integrates it into a runaway vibrato.
        // Stored per slot as the applied (cos, sin); identity (1, 0) = no pending offset.
        std::vector<float> fmPrevCos, fmPrevSin;
        bool fmPrevActive = false;   // any slot carries a pending rotation from the last hop
        float comp = 1.0f;
        bool compInit = false;
        std::vector<float> bandRms;     // smoothed noise-floor shape (fine bands)
        std::vector<float> envSlow;     // slow average of the short-window band energy
    };

    // EngineCore.cpp
    void allocate (int fftSize);   // (re)creates all N-dependent state; leaves history/playhead alone
    void advancePlayhead (double speed) noexcept;
    void copyRange (const Channel& ch, int64_t start, int count, float* dst) const noexcept;
    void loadFrameN (const Channel& ch, double center, int n, const float* win, float* dst, Interp interp);

    // Partials.cpp
    void analyseAndPrepare (Channel& ch, double center, double nCenter, const Params& p);
    int  pickPeaks (const Params& p);
    // (task 03) step 6b: append one ghost peak per (budgeted) live peak, at cloneShift.
    int  appendClonePeaks (int np, const Params& p);
    void trackPartials (Channel& ch, int np, const Params& p);
    void updateRotors (Channel& ch, int np, const Params& p);

    // Shaping.cpp
    void refinePeaks (const float* P, const float* R, const float* I, int np, const Params& p, float& ePart);
    void buildCalibration();   // step 4: inverts the biased 3-bin sub-bin fit (task 07); called from allocate()
    void applyLoudnessGate (Channel& ch, const float* P, int np, float& ePart, const Params& p);
    void envelopeLock (Channel& ch, double center, int np, const Params& p);

    // Analysis.cpp
    float hannKernelLut (float d) const noexcept;
    void addBandPower (int bin, float a, float* out) const noexcept;
    void shortBandPower (const Channel& ch, double center, float* out, Interp interp = Interp::cubic);
    void estimateNoiseShape (Channel& ch, int np);
    void updateNoise (Channel& ch, int np, double nCenter);

    // One-time setup (Analysis.cpp)
    void prepareShortAnalysis();
    void prepareNoise();

    // ------------------------------------------------------------------ data
    double fs = 48000.0;
    int nCh = 2;
    int N = 2048, M = 1024, hop = 64, latency = 1088;
    float binHz = 23.4375f;
    int kLo = 1, kHi = 1000;
    float gateM2 = 0.0f;

    int bufSize = 0;
    int64_t mask = 0;
    int64_t writeCount = 0;
    int64_t outCount = 0;
    double readPos = 0.0;
    double effSpeed = 1.0;
    double maxZoneSeconds = 30.0;   // playback look-back horizon (kept stable across re-prepares)
    double lagMax = 0.0;
    int hopCounter = 0;
    // (task 04) Shared FM phase accumulator (radians). Advanced ONCE per hop in renderSample
    // (not per channel), so both channels read the same φ: the vibrato is coherent (L == R
    // for a mono input). A pure function of hop count + the rate stream -> deterministic.
    double fmPhase = 0.0;

    int seed = 42;
    int bankSize = kMaxPartials;
    float residual = 0.0f;

    RealFFT fft;
    std::vector<float> window, frame, tmp, re, im, m2, selTilt;
    std::vector<uint8_t> tonal;

    std::vector<int> candBin, pkBin, pkSlot, pkBand;
    std::vector<float> candMag, pkMag, pkScore, scoreTmp, pkFreq, pkAmp, pkAmpRaw, pkCr, pkCi;
    std::vector<uint8_t> pkBorn;
    std::vector<float> detune;

    // (task 03) Clone bookkeeping. pkGhost[j] = 1 marks a peak appended by appendClonePeaks
    // (a free-running clone; step 8 disables its phase lock), 0 = a measured live partial.
    // cloneSrc is the candidate-source scratch for the slot budget; mergePeaks is the
    // ascending-frequency merge buffer (originals + ghosts) copied back into the pk* arrays.
    struct MergePeak { float freq, amp, cr, ci; int bin, band; uint8_t ghost; };
    std::vector<uint8_t> pkGhost;
    std::vector<int> cloneSrc;
    std::vector<MergePeak> mergePeaks;

    // Step-4 sub-bin calibration (task 07): table inversion of the 3-bin log-parabolic fit
    // against the exact periodic-Hann window response (see Shaping.cpp buildCalibration).
    // N-dependent, rebuilt in allocate(). calibDelta[i] = true offset delta for the
    // pb value -0.5 + i/(kCalibPoints-1); calibGain[i] = |W(0)|/|W(delta)| amplitude correction.
    static constexpr int kCalibPoints = 4096;
    std::vector<float> calibDelta, calibGain;

    // short analysis / coarse bands
    int sN = 256, sM = 128, nEnv = 0;
    float sBinHz = 187.5f;
    RealFFT sfft;
    std::vector<float> swin, sframe, sre, sim;
    std::vector<float> envEdgeHz, envPsrc, envPsrcN, envPwet, envPsin, envGain, envBudget, envFineP, envKern, kernLut, swr, swi;
    std::vector<int> envLoBin, envHiBin;

    // noise layer
    std::vector<int> bandLoBin, bandHiBin, envOfFine, nsBinBand;
    std::vector<float> bandLoHz, bandHiHz, fineBw, noiseRms;
    int nsN = 256, ringSize = 1024;
    RealFFT nsFFT;
    std::vector<float> nsWin, nsRe, nsIm, nsOut;

    std::unique_ptr<Channel> chan[kMaxChannels];
};

} // namespace ss
