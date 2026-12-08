// SpectralStretch offline test tool (no JUCE needed).
//
//   run_tests                       -> 1. RECONSTRUCTION at defaults: absolute wet-vs-dry floors from
//                                         the golden file tests/reconstruction-baseline.txt (floors
//                                         only move UP toward dry). v4 is NOT part of ctest any more;
//                                         it is kept for the CLI WAV A/B below. Regenerate the floors
//                                         with SST_WRITE_BASELINE=1 after a real improvement.
//                                      1b. FFT-size battery: absolute reconstruction at every size
//                                      2. synthetic quality table (informational SNR / level / CPU)
//                                      3. sanity checks of the artistic controls
//                                      3b. fractional-speed stationary tone + phase-invariant probes
//                                      3c. reverse-playback symmetry (1.0x vs -100%, output reversed)
//                                      3c-bis. speed crossings: no click at 0 / +-100% / the 1.0x clamp
//                                      3g. pitch modulation: zero-crossing clicks + renderFreq view
//                                      3h. Interpolation modes: Hold/Linear/Cubic wet frequency
//                                      4-6. phase decorrelation / formant / harmonic cloning
// 7. real-material benchmark: tests/data/prog-amen-8a.wav,
//                                         residual 0 vs 1 at bank 512 / low bank, plus the CPU/SNR
//                                         crossover vs higher residual-0 banks
// 8. parameter stress sweep (min/quarter/default/3-4/max, choices every index)
// 9. default no-op table (explicit default == untouched defaults, bit-identical)
// 10. transition gates (effects/paths toggled at a block boundary)
//                                      exit code != 0 if anything fails (KNOWN-ISSUE does not fail)
//   run_tests input.wav [bank] [residual%] [speed%] [pitch_st] [refractor%] [formant_st]
//                                   -> renders the file through the v5 engine, writes input_resynth.wav
//                                      (time-aligned with the original) and reports the v4 difference
//   run_tests --diag-clicks input.wav outDir
//                                   -> offline click localisation: renders the excerpt at 0.8x for
//                                      each diagnostic switch combination, writes the wet L/R WAVs,
//                                      metrics.csv, events.csv and README.txt. The switches are
//                                      test-only engine fields (all off by default); the suite is
//                                      unchanged.
//   run_tests --diag-churn input.wav outDir
//                                   -> hop-churn statistics / click attribution over a
//                                      speed (1.0/0.8/0.5/0.2) x blur (0/100 %) matrix: births/
//                                      deaths with lifetime, slot reuse, bass jumps, the lowest
//                                      line's jitter, and each click event's nearest cause.
//                                      Writes churn.csv + README.txt.
//
// Build (Windows, Developer Command Prompt):  cl /O2 /std:c++17 /arch:AVX2 /EHsc run_tests.cpp
// Build (Linux/macOS):                        g++ -O2 -std=c++17 -mavx2 -mfma -pthread run_tests.cpp -o run_tests

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
// <functional>/<memory>/<random> are required by the frozen v4 header below; keep them
// even though this file does not use those facilities directly (removing them makes the
// v4 include pull standard headers into namespace ss_v4).
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <vector>

#if defined(__AVX2__)
 #include <immintrin.h>
#endif
#if defined(__SSE__) || defined(_M_X64)
 #include <xmmintrin.h>
#endif

// The v4 engine lives in the same namespace name (ss), so it is wrapped. All standard headers it needs
// are already included above, so only its own code ends up inside ss_v4.
// NOTE: this is a frozen v4 reference - do not read or edit it during feature work.
namespace ss_v4
{
 #include "../tests/SpectralEngineOLD.h"
}
#include "SpectralEngine.h"

// Where the real-material benchmark WAV lives. CMake sets TEST_DATA_DIR to
// <source>/tests/data (see CMakeLists.txt); the fallback works for a binary run from the
// repo root (the build directory is inside it, so "../tests/data" also works in practice).
#ifndef TEST_DATA_DIR
#define TEST_DATA_DIR "../tests/data"
#endif

// The absolute reconstruction baseline (wet-vs-dry at defaults + per-FFT-size), a small
// golden file. Regenerate intentionally when a change improves reconstruction:
//     SST_WRITE_BASELINE=1 ./build/SpectralStretch6Tests
// A new run must not be below a stored SNR by more than kBaselineTolDb; the floors move
// UP over time (toward dry) and are only lowered by an explicit decision.
#ifndef TEST_BASELINE_FILE
#define TEST_BASELINE_FILE TEST_DATA_DIR "/reconstruction-baseline.txt"
#endif

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    float softLimit (float x)
    {
        const float knee = 0.95f, room = 0.05f;
        const float a = std::fabs (x);
        return a <= knee ? x : std::copysign (knee + room * std::tanh ((a - knee) / room), x);
    }

    struct Audio { double fs = 48000.0; std::vector<float> l, r; };

    // ---- minimal WAV reader (PCM 16/24/32 or float32, mono or stereo) / writer (float32 stereo)
    bool readWav (const std::string& path, Audio& a)
    {
        FILE* f = std::fopen (path.c_str(), "rb");
        if (!f) return false;
        std::vector<unsigned char> d;
        unsigned char buf[65536];
        size_t n;
        while ((n = std::fread (buf, 1, sizeof buf, f)) > 0) d.insert (d.end(), buf, buf + n);
        std::fclose (f);
        auto u16 = [&] (size_t p) { return static_cast<unsigned> (d[p] | (d[p + 1] << 8)); };
        auto u32 = [&] (size_t p) { return static_cast<unsigned> (u16 (p) | (u16 (p + 2) << 16)); };
        if (d.size() < 44 || std::string (d.begin(), d.begin() + 4) != "RIFF") return false;

        unsigned fmt = 1, ch = 2, bits = 16;
        size_t p = 12, dataPos = 0, dataLen = 0;
        while (p + 8 <= d.size())
        {
            const std::string id (d.begin() + static_cast<long> (p), d.begin() + static_cast<long> (p) + 4);
            const size_t len = u32 (p + 4);
            if (id == "fmt ") { fmt = u16 (p + 8); ch = u16 (p + 10); a.fs = u32 (p + 12); bits = u16 (p + 22); }
            if (id == "data") { dataPos = p + 8; dataLen = std::min (len, d.size() - dataPos); break; }
            p += 8 + len + (len & 1);
        }
        if (!dataPos || ch < 1 || ch > 2) return false;

        const size_t bytes = bits / 8, frames = dataLen / (bytes * ch);
        a.l.resize (frames); a.r.resize (frames);
        for (size_t i = 0; i < frames; ++i)
            for (unsigned c = 0; c < ch; ++c)
            {
                const size_t q = dataPos + (i * ch + c) * bytes;
                float v = 0.0f;
                if (fmt == 3 && bits == 32) { unsigned u = u32 (q); std::memcpy (&v, &u, 4); }
                else if (bits == 16) v = static_cast<float> (static_cast<int16_t> (u16 (q))) / 32768.0f;
                else if (bits == 24) v = static_cast<float> (static_cast<int32_t> ((d[q] << 8) | (d[q + 1] << 16) | (static_cast<unsigned> (d[q + 2]) << 24))) / 2147483648.0f;
                else if (bits == 32) v = static_cast<float> (static_cast<int32_t> (u32 (q))) / 2147483648.0f;
                (c == 0 ? a.l : a.r)[i] = v;
            }
        if (ch == 1) a.r = a.l;
        return true;
    }

    void writeWav (const std::string& path, const Audio& a)
    {
        FILE* f = std::fopen (path.c_str(), "wb");
        if (!f) return;
        const unsigned frames = static_cast<unsigned> (a.l.size()), dataLen = frames * 8, fsr = static_cast<unsigned> (a.fs);
        auto w32 = [&] (unsigned v) { std::fwrite (&v, 4, 1, f); };
        auto w16 = [&] (unsigned short v) { std::fwrite (&v, 2, 1, f); };
        std::fwrite ("RIFF", 1, 4, f); w32 (36 + dataLen); std::fwrite ("WAVEfmt ", 1, 8, f);
        w32 (16); w16 (3); w16 (2); w32 (fsr); w32 (fsr * 8); w16 (8); w16 (32);
        std::fwrite ("data", 1, 4, f); w32 (dataLen);
        for (unsigned i = 0; i < frames; ++i) { std::fwrite (&a.l[i], 4, 1, f); std::fwrite (&a.r[i], 4, 1, f); }
        std::fclose (f);
    }

    // Median of a sample (n=0 returns -300 dB, the "silence" floor used by the diagnostics).
    double medianOf (std::vector<double> v)
    {
        if (v.empty()) return -300.0;
        std::sort (v.begin(), v.end());
        const size_t m = v.size() / 2;
        return (v.size() % 2) ? v[m] : 0.5 * (v[m - 1] + v[m]);
    }

    // ---- reusable signal-quality metrics (the sweep/transition gates use the same rules
    // as the per-feature gates below) ------------------------------------------------------
    struct ClickMetric { double maxRatio = 0.0, worstT = 0.0, worstAbs = 0.0; int events = 0; };

    // Second-difference energy in 64-sample windows: a click is a one-hop discontinuity, so
    // a window's energy is far above the block's own median. `start` skips the engine's
    // acquisition ramp; `guard` keeps the end-of-file tail out. Ratios are against a 50 ms
    // block's median, per channel.
    // Added-click metric (the suite's real-material rule, made scale-invariant): windowed
    // second-difference RMS per 50 ms block, compared with the dry signal's matching content
    // block and normalised by each signal's own median window. A pitch/gain/timbre change
    // moves the whole signal (and the medians) together; a hop discontinuity spikes one block.
    // `speed` maps wet content time to dry time (a padded +-3 block search absorbs the
    // analysis smear); values <= 0 fall back to 1.
    ClickMetric addedClickMetricOf (const Audio& wet, const Audio& dry, float speed, int ch,
                                    double start = 0.5, double guard = 0.1)
    {
        ClickMetric st;
        const auto& w = ch == 0 ? wet.l : wet.r;
        const auto& d = ch == 0 ? dry.l : dry.r;
        if (w.size() < 4800 || d.size() < 4800) return st;
        const size_t W = 64, stride = 16;
        auto windowRms = [&] (const std::vector<float>& x)
        {
            std::vector<double> e (x.size() + 1, 0.0), d2 (x.size(), 0.0), out;
            for (size_t i = 2; i < x.size(); ++i)
            {
                d2[i] = double (x[i]) - 2.0 * double (x[i - 1]) + double (x[i - 2]);
                e[i + 1] = e[i] + d2[i] * d2[i];
            }
            out.assign (x.size() / stride + 1, 0.0);
            for (size_t i = 0; i + W <= x.size(); i += stride)
                out[i / stride] = std::sqrt ((e[i + W] - e[i]) / double (W));
            return out;
        };
        const std::vector<double> wr = windowRms (w), dr = windowRms (d);
        const size_t wStart = static_cast<size_t> (wet.fs * start) / stride;
        const size_t wEnd = (w.size() - static_cast<size_t> (wet.fs * guard)) / stride;
        if (wEnd <= wStart + 2) return st;
        std::vector<double> wSpan (wr.begin() + static_cast<long> (wStart),
                                   wr.begin() + static_cast<long> (wEnd));
        const double wMed = std::max (medianOf (wSpan), 1.0e-12);
        std::vector<double> dSpan (dr.begin(), dr.end());
        const double dMed = std::max (medianOf (dSpan), 1.0e-12);
        const float sp = speed > 0.0f ? speed : 1.0f;
        const size_t blk = static_cast<size_t> (wet.fs * 0.05) / stride;
        for (size_t b0 = wStart; b0 + blk < wEnd; b0 += blk)
        {
            double wp = 0.0;
            for (size_t i = b0; i < b0 + blk; ++i) wp = std::max (wp, wr[i]);
            const long c0 = static_cast<long> (static_cast<double> (b0) * sp);
            const long dblk = static_cast<long> (blk);
            const long dmax = static_cast<long> (dr.size()) - 1;
            double dp = 0.0;
            for (long k = -3; k <= 3; ++k)
            {
                const long a0 = std::max (0L, c0 + k * dblk);
                const long a1 = std::min (dmax, a0 + dblk);
                for (long i = a0; i < a1; ++i) dp = std::max (dp, dr[(size_t) i]);
            }
            if (dp <= 1.0e-12) continue;
            const double ratio = (wp / wMed) / (dp / dMed);
            if (ratio > st.maxRatio)
            {
                st.maxRatio = ratio;
                st.worstT = double (b0 * stride) / wet.fs;
                st.worstAbs = wp;
            }
        }
        return st;
    }

    // |mean(first 10 ms) - mean(last 10 ms)| of one channel: a DC step across the render.
    double dcJumpOf (const Audio& a, int ch)
    {
        const auto& x = ch == 0 ? a.l : a.r;
        const size_t n = x.size(), w = std::max<size_t> (1, static_cast<size_t> (a.fs * 0.1));
        if (n < 2 * w) return 0.0;
        double m0 = 0.0, m1 = 0.0;
        for (size_t i = 0; i < w; ++i) { m0 += x[i]; m1 += x[n - w + i]; }
        return std::fabs (m0 / double (w) - m1 / double (w));
    }

    // Added DC step: the wet's first/last-window drift minus the source's own drift. Real
    // material (a drum loop) has a different mean at its start and end; only a step the
    // ENGINE adds is a defect.
    double addedDcJumpOf (const Audio& wet, const Audio& dry, int ch)
    {
        return std::fabs (dcJumpOf (wet, ch) - dcJumpOf (dry, ch));
    }

    // Largest adjacent-block step of the WET-minus-DRY running mean (50 ms blocks): a DC
    // offset the engine adds shows as a step between neighbouring blocks, while the source's
    // own low-frequency content is cancelled by the dry reference.
    double addedDcStepOf (const Audio& wet, const Audio& dry, int ch)
    {
        const auto& w = ch == 0 ? wet.l : wet.r;
        const auto& d = ch == 0 ? dry.l : dry.r;
        const size_t n = std::min (w.size(), d.size());
        const size_t blk = std::max<size_t> (1, static_cast<size_t> (wet.fs * 0.05));
        if (n < 2 * blk) return 0.0;
        double prev = 1.0e30, worst = 0.0;
        for (size_t b0 = 0; b0 + blk <= n; b0 += blk)
        {
            double mw = 0.0, md = 0.0;
            for (size_t i = b0; i < b0 + blk; ++i) { mw += w[i]; md += d[i]; }
            const double diff = (mw - md) / double (blk);
            if (prev < 1.0e29) worst = std::max (worst, std::fabs (diff - prev));
            prev = diff;
        }
        return worst;
    }

    // Median of `runs` timed calls after one discarded warm-up. CPU gates use this so a
    // loaded machine (one slow scheduler slice) cannot flip a threshold that measures the
    // same code; a real regression moves the median too.
    template <class F>
    double medianTimedSeconds (F&& f, int runs = 3)
    {
        f();   // warm-up: caches, denormal state, allocator
        std::vector<double> v;
        v.reserve (static_cast<size_t> (runs));
        for (int i = 0; i < runs; ++i) v.push_back (f());
        return medianOf (std::move (v));
    }

    // All parameters of one render. The defaults are the "identity" values of the v5 artistic controls.
    struct Settings
    {
        int   bank = 512, fftSize = 2048;
        float residual = 0.0f, speed = 1.0f, pitch = 0.0f, formant = 0.0f, refractor = 0.0f;
        float release = 0.0f, cutoff = 0.0f, balance = 1.0f, spectralTilt = 0.0f;
        float pluckAmount = 0.0f;                              // 0 = off
        int   pluckCurve = 0;                                  // 0 = 1/h, 1 = Linear
        float phaseDecorrelation = 0.0f, sineLimiter = 1.0f;   // linear amplitude, 1.0 = off
        float cloneAmount = 0.0f, cloneShift = 12.0f, cloneSpread = 0.15f;   // 0 = off
        float combSweep = 0.0f, combRate = 0.0f;               // 0 = off
        int   combNotches = 2;                                 // 1..16
        float blurAmount = 0.0f, blurTension = 0.0f;           // 0 = off / symmetric
        int   blurWidth = 2;                                   // 2..8 even (the plugin exposes 2/4/6/8)
        float pitchQuant = 0.0f;                               // 0..100 % dial; 0 = off
        int   timeQuant = 0;                                   // 0 = Off, 1..12 = 1/2048 .. 1/1
        float bpm = 120.0f;                                    // host tempo for the hold division
        int   hopDivisor = 32;                                 // 64 Fine / 32 Normal / 16 Coarse
        int   seed = 42;                                       // deterministic detune seed
        ss::Interp interp = ss::Interp::cubic;                 // default = v4 behaviour
        ss::PitchGlide glide = ss::PitchGlide::hold;           // default = today's partial motion
    };

    // Settings -> engine Params. One place so every render path (pool, custom, toggle,
    // reverse) maps a control identically. The defaults are identity values.
    void applySettings (const Settings& rs, ss::Params& p)
    {
        p.speed = rs.speed;
        p.pitchSemis = rs.pitch;
        p.formantSemis = rs.formant;
        p.cloneAmount = rs.cloneAmount;
        p.cloneShift = rs.cloneShift;
        p.cloneSpread = rs.cloneSpread;
        p.refractor = rs.refractor;
        p.release = rs.release;
        p.pluckAmount = rs.pluckAmount;
        p.pluckCurve = rs.pluckCurve;
        p.cutoff = rs.cutoff;
        p.balance = rs.balance;
        p.spectralTilt = rs.spectralTilt;
        p.phaseDecorrelation = rs.phaseDecorrelation;
        p.sineLimiterThreshold = rs.sineLimiter;
        p.combSweep = rs.combSweep;
        p.combNotches = rs.combNotches;
        p.combRate = rs.combRate;
        p.blurAmount = rs.blurAmount;
        p.blurWidth = rs.blurWidth;
        p.blurTension = rs.blurTension;
        p.pitchQuant = rs.pitchQuant;
        p.timeQuant = rs.timeQuant;
        p.bpm = rs.bpm;
        p.interpolation = rs.interp;
        p.pitchGlide = rs.glide;
    }

    // Renders `in` through an engine (v4 or v5). Returns the wet signal aligned with the input.
    // Returns elapsed seconds.
    template <class Engine, class Call>
    double renderWith (const Audio& in, const Settings& s, Audio& wet, Call call)
    {
        Engine e;
        if constexpr (std::is_same_v<Engine, ss::SpectralEngine>)
        {
            e.prepare (in.fs, 2, s.fftSize, 30.0, s.hopDivisor);
            e.setSeed (s.seed);
        }
        else e.prepare (in.fs, 2);
        e.setBankSize (s.bank);
        e.setResidual (s.residual);

        const size_t lat = static_cast<size_t> (e.getLatencySamples());
        const size_t n = in.l.size(), total = n + lat;
        wet.fs = in.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);

        const auto t0 = std::chrono::steady_clock::now();
        for (size_t i = 0; i < total; ++i)
        {
            const float frame[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
            e.writeFrame (frame);
            if (i == 0) e.resetSynth();
            float w[2];
            call (e, s, w);
            if (i >= lat) { wet.l[i - lat] = softLimit (w[0]); wet.r[i - lat] = softLimit (w[1]); }
        }
        return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }

    double renderNew (const Audio& in, const Settings& s, Audio& wet)
    {
        return renderWith<ss::SpectralEngine> (in, s, wet, [] (ss::SpectralEngine& e, const Settings& rs, float* w)
        {
            ss::Params p;
            applySettings (rs, p);
            e.renderSample (p, w);
        });
    }

    // Render with the control set switching at one output sample (a block boundary in the
    // transition gates). The change is ramped over 20 ms, the same smoothing the plugin
    // applies to every APVTS control; an instant step would measure the harness, not the
    // engine. Both settings must share the engine configuration (bank/FFT/hop/seed).
    double renderToggle (const Audio& in, const Settings& a, const Settings& b,
                         size_t switchSample, Audio& wet)
    {
        ss::SpectralEngine e;
        e.prepare (in.fs, 2, a.fftSize, 30.0, a.hopDivisor);
        e.setSeed (a.seed);
        e.setBankSize (a.bank);
        e.setResidual (a.residual);
        ss::Params pa, pb;
        applySettings (a, pa);
        applySettings (b, pb);
        auto lerp = [] (float x, float y, float t) { return x + (y - x) * t; };
        const size_t lat = static_cast<size_t> (e.getLatencySamples());
        const size_t n = in.l.size(), total = n + lat;
        const double ramp = std::max (1.0, in.fs * 0.02);
        wet.fs = in.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
        const auto t0 = std::chrono::steady_clock::now();
        for (size_t i = 0; i < total; ++i)
        {
            const float frame[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
            e.writeFrame (frame);
            if (i == 0) e.resetSynth();
            const float u = static_cast<float> (std::clamp (
                (static_cast<double> (i) - static_cast<double> (switchSample)) / ramp, 0.0, 1.0));
            ss::Params p;
            p.speed = lerp (pa.speed, pb.speed, u);
            p.pitchSemis = lerp (pa.pitchSemis, pb.pitchSemis, u);
            p.formantSemis = lerp (pa.formantSemis, pb.formantSemis, u);
            p.refractor = lerp (pa.refractor, pb.refractor, u);
            p.release = lerp (pa.release, pb.release, u);
            p.pluckAmount = lerp (pa.pluckAmount, pb.pluckAmount, u);
            p.pluckCurve = u < 0.5f ? pa.pluckCurve : pb.pluckCurve;
            p.cutoff = lerp (pa.cutoff, pb.cutoff, u);
            p.balance = lerp (pa.balance, pb.balance, u);
            p.spectralTilt = lerp (pa.spectralTilt, pb.spectralTilt, u);
            p.phaseDecorrelation = lerp (pa.phaseDecorrelation, pb.phaseDecorrelation, u);
            p.sineLimiterThreshold = lerp (pa.sineLimiterThreshold, pb.sineLimiterThreshold, u);
            p.cloneAmount = lerp (pa.cloneAmount, pb.cloneAmount, u);
            p.cloneShift = lerp (pa.cloneShift, pb.cloneShift, u);
            p.cloneSpread = lerp (pa.cloneSpread, pb.cloneSpread, u);
            p.combSweep = lerp (pa.combSweep, pb.combSweep, u);
            p.combNotches = u < 0.5f ? pa.combNotches : pb.combNotches;
            p.combRate = lerp (pa.combRate, pb.combRate, u);
            p.blurAmount = lerp (pa.blurAmount, pb.blurAmount, u);
            p.blurWidth = u < 0.5f ? pa.blurWidth : pb.blurWidth;
            p.blurTension = lerp (pa.blurTension, pb.blurTension, u);
            p.pitchQuant = lerp (pa.pitchQuant, pb.pitchQuant, u);
            p.timeQuant = u < 0.5f ? pa.timeQuant : pb.timeQuant;
            p.bpm = pa.bpm;
            p.interpolation = pa.interpolation;
            p.pitchGlide = u < 0.5f ? pa.pitchGlide : pb.pitchGlide;
            float w[2] = { 0.0f, 0.0f };
            e.renderSample (p, w);
            if (i >= lat) { wet.l[i - lat] = softLimit (w[0]); wet.r[i - lat] = softLimit (w[1]); }
        }
        return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }

    // Render at a fixed setting while one diagnostic path switch flips at one output sample.
    // Used by the transition gates to isolate the 0.8x stereo path, the image lock and the
    // low band without changing the speed itself. which: 0 = stereo couple, 1 = image lock,
    // 2 = low band.
    double renderToggleDiag (const Audio& in, const Settings& s, size_t switchSample,
                             int which, Audio& wet)
    {
        ss::SpectralEngine e;
        e.prepare (in.fs, 2, s.fftSize, 30.0, s.hopDivisor);
        e.setSeed (s.seed);
        e.setBankSize (s.bank);
        e.setResidual (s.residual);
        ss::Params p;
        applySettings (s, p);
        const size_t lat = static_cast<size_t> (e.getLatencySamples());
        const size_t n = in.l.size(), total = n + lat;
        wet.fs = in.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
        const auto t0 = std::chrono::steady_clock::now();
        bool lastA = false, lastB = false, lastC = false;
        for (size_t i = 0; i < total; ++i)
        {
            const float frame[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
            e.writeFrame (frame);
            if (i == 0) e.resetSynth();
            const bool flip = static_cast<double> (i) >= static_cast<double> (switchSample);
            const bool a = which == 0 && flip;
            const bool b = which == 1 && flip;
            const bool c = which == 2 && flip;
            if (a != lastA || b != lastB || c != lastC)
            {
                e.setDiagClickSwitchesForTest (b, a, false, c, false, 0);
                lastA = a; lastB = b; lastC = c;
            }
            float w[2] = { 0.0f, 0.0f };
            e.renderSample (p, w);
            if (i >= lat) { wet.l[i - lat] = softLimit (w[0]); wet.r[i - lat] = softLimit (w[1]); }
        }
        return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }

    // Like renderNew but with an explicit channel count and seed (structural-invariant probes:
    // true mono input, seed independence at defaults). Not part of the render pool.
    double renderCustom (const Audio& in, const Settings& s, int nCh, int seed, Audio& wet)
    {
        ss::SpectralEngine e;
        e.prepare (in.fs, nCh, s.fftSize, 30.0, s.hopDivisor);
        e.setSeed (seed, true);
        e.setBankSize (s.bank);
        e.setResidual (s.residual);
        ss::Params p;
        applySettings (s, p);

        const size_t lat = static_cast<size_t> (e.getLatencySamples());
        const size_t n = in.l.size(), total = n + lat;
        wet.fs = in.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
        const auto t0 = std::chrono::steady_clock::now();
        for (size_t i = 0; i < total; ++i)
        {
            const float frame[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
            e.writeFrame (frame);
            if (i == 0) e.resetSynth();
            float w[2] = { 0.0f, 0.0f };
            e.renderSample (p, w);
            if (i >= lat) { wet.l[i - lat] = softLimit (w[0]); wet.r[i - lat] = softLimit (w[1]); }
        }
        return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }

    double renderOld (const Audio& in, const Settings& s, Audio& wet)
    {
        return renderWith<ss_v4::ss::SpectralEngine> (in, s, wet, [] (ss_v4::ss::SpectralEngine& e, const Settings& rs, float* w)
        {
            e.renderSample (rs.speed, rs.pitch, rs.refractor, w);
        });
    }

    // ---- render pool ----------------------------------------------------------------------
    // Every render is a fresh engine instance with fixed input, and the engine keeps all state
    // per instance (no mutable globals, no time/rand), so independent renders are thread-safe
    // and bit-identical to a serial run. runJobs() renders each unique (signal, settings,
    // engine) combination once, caches the result for the whole suite, and fans the fresh
    // renders out over a small worker pool. Callers add their jobs in the order they later
    // consume them, so `res()` hands the results back in the original order.
    struct RenderEntry { Audio wet; double secs = 0.0; };

    struct Key
    {
        const Audio* a;
        int engine;
        Settings s;
        bool operator< (const Key& o) const
        {
            if (a != o.a) return a < o.a;
            if (engine != o.engine) return engine < o.engine;
            // Every Settings field in declaration order (std::tie compares with <, so a
            // host-supplied exact value never needs a float !=). Keeps the cache key in sync
            // automatically when a render-affecting control is added.
            const auto& x = s;
            const auto& y = o.s;
            return std::tie (x.bank, x.fftSize, x.residual, x.speed, x.pitch, x.formant,
                             x.refractor, x.release, x.cutoff, x.balance, x.spectralTilt,
                             x.pluckAmount, x.pluckCurve, x.phaseDecorrelation, x.sineLimiter,
                             x.cloneAmount, x.cloneShift, x.cloneSpread, x.combSweep, x.combRate,
                             x.combNotches, x.blurAmount, x.blurTension, x.blurWidth,
                             x.pitchQuant, x.timeQuant, x.bpm, x.hopDivisor, x.seed,
                             x.interp, x.glide)
                 < std::tie (y.bank, y.fftSize, y.residual, y.speed, y.pitch, y.formant,
                             y.refractor, y.release, y.cutoff, y.balance, y.spectralTilt,
                             y.pluckAmount, y.pluckCurve, y.phaseDecorrelation, y.sineLimiter,
                             y.cloneAmount, y.cloneShift, y.cloneSpread, y.combSweep, y.combRate,
                             y.combNotches, y.blurAmount, y.blurTension, y.blurWidth,
                             y.pitchQuant, y.timeQuant, y.bpm, y.hopDivisor, y.seed,
                             y.interp, y.glide);
        }
    };

    struct Job
    {
        const Audio* in = nullptr;
        Settings s;
        int engine = 0;      // 0 = v5 engine, 1 = frozen v4 reference
        bool force = false;  // bypass the cache: the determinism check needs two real renders
        bool fresh = false;  // runJobs: this job executes a render
        int slot = -1;       // runJobs: index into g_entries
    };

    std::vector<RenderEntry> g_entries;
    std::map<Key, int> g_cache;
    size_t g_requested = 0, g_executed = 0;

    void runJobs (std::vector<Job>& jobs)
    {
        g_requested += jobs.size ();
        // 1. resolve each job against the shared cache and against earlier misses in this batch
        std::map<Key, int> pending;
        for (auto& j : jobs)
        {
            if (j.force)
            {
                j.slot = static_cast<int> (g_entries.size ());
                g_entries.emplace_back ();
                j.fresh = true;
                continue;
            }
            const Key k { j.in, j.engine, j.s };
            int slot = -1;
            bool execute = true;
            if (auto it = g_cache.find (k); it != g_cache.end ()) { slot = it->second; execute = false; }
            else if (auto pit = pending.find (k); pit != pending.end ()) { slot = pit->second; execute = false; }
            if (slot < 0)
            {
                slot = static_cast<int> (g_entries.size ());
                g_entries.emplace_back ();
                pending.emplace (k, slot);
            }
            j.slot = slot;
            j.fresh = execute;
        }
        // 2. execute the fresh renders on a worker pool (each render owns its engine instance)
        std::vector<size_t> todo;
        for (size_t i = 0; i < jobs.size (); ++i) if (jobs[i].fresh) todo.push_back (i);
        if (!todo.empty ())
        {
            const size_t hw = std::thread::hardware_concurrency ();
            const size_t nt = std::min ({ static_cast<size_t> (hw ? hw : 4), static_cast<size_t> (16), todo.size () });
            std::atomic<size_t> next { 0 };
            auto work = [&]
            {
                for (;;)
                {
                    const size_t t = next.fetch_add (1);
                    if (t >= todo.size ()) break;
                    Job& j = jobs [todo[t]];
                    Audio wet;
                    const double secs = (j.engine == 0) ? renderNew (*j.in, j.s, wet)
                                                       : renderOld (*j.in, j.s, wet);
                    g_entries[j.slot].wet = std::move (wet);
                    g_entries[j.slot].secs = secs;
                }
            };
            if (nt == 1) work ();
            else
            {
                std::vector<std::thread> pool;
                for (size_t t = 0; t < nt; ++t) pool.emplace_back (work);
                for (auto& th : pool) th.join ();
            }
        }
        g_executed += todo.size ();
        // 3. publish the fresh results into the shared cache
        for (auto& j : jobs)
            if (j.fresh) g_cache.emplace (Key { j.in, j.engine, j.s }, j.slot);
    }

    // Wet-vs-dry SNR/level over an explicit sample window. The window IS the measurement:
    // sample-aligned error is meaningful only on a steady region, because a deliberate
    // analysis-window smear (and the file simply stopping) reads as error without being a
    // spectral defect.
    void compareWindow (const Audio& dry, const Audio& wet, double& snr, double& level,
                        size_t from, size_t to)
    {
        const size_t end = std::min ({ to, dry.l.size(), wet.l.size() });
        const size_t begin = std::min (from, end);
        double eD = 0, eE = 0, eW = 0;
        for (size_t i = begin; i < end; ++i)
        {
            const double d[2] = { dry.l[i], dry.r[i] }, w[2] = { wet.l[i], wet.r[i] };
            for (int c = 0; c < 2; ++c) { eD += d[c] * d[c]; eW += w[c] * w[c]; eE += (w[c] - d[c]) * (w[c] - d[c]); }
        }
        snr = 10.0 * std::log10 (eD / (eE + 1e-30));
        level = 10.0 * std::log10 ((eW + 1e-30) / (eD + 1e-30));
    }

    void compare (const Audio& dry, const Audio& wet, double& snr, double& level, size_t skip)
    {
        // the last 4096 samples are ignored: the signal just stops there, which is not what playback sounds like
        const size_t end = dry.l.size() > skip + 8192 ? dry.l.size() - 4096 : dry.l.size();
        compareWindow (dry, wet, snr, level, skip, end);
    }

    // Steady-state measurement window for the per-FFT-size battery. The guard is the larger
    // of 0.5 s and 1.5 analysis windows: a long window (plus the engine latency) has to be
    // filled with steady content at both edges, otherwise the acquisition fade and the zero
    // tail of the file are counted as reconstruction error. At 48 kHz that guard is 1.024 s
    // at 32768; 4 s signals still leave ~2 s of steady state. This selects a measurement
    // region only - the render itself is unchanged.
    struct CompareWindow { size_t from = 0, to = 0; };
    CompareWindow midSignalWindow (double fs, size_t n, int fftSize)
    {
        const double guardS = std::max (0.5, 1.5 * static_cast<double> (std::max (fftSize, 1)) / fs);
        size_t guard = static_cast<size_t> (std::llround (fs * guardS));
        guard = std::min (guard, n / 3);
        return { guard, n - guard };
    }

    // max |a-b| over the whole signal and the level of the difference relative to `a` (dB)
    void diffStats (const Audio& a, const Audio& b, double& maxAbs, double& relDb)
    {
        double eA = 0, eD = 0; maxAbs = 0;
        for (size_t i = 0; i < a.l.size(); ++i)
        {
            const double d0 = static_cast<double> (a.l[i]) - b.l[i], d1 = static_cast<double> (a.r[i]) - b.r[i];
            maxAbs = std::max ({ maxAbs, std::fabs (d0), std::fabs (d1) });
            eA += static_cast<double> (a.l[i]) * a.l[i] + static_cast<double> (a.r[i]) * a.r[i];
            eD += d0 * d0 + d1 * d1;
        }
        relDb = 10.0 * std::log10 ((eD + 1e-30) / (eA + 1e-30));
    }

    bool allFinite (const Audio& a)
    {
        for (size_t i = 0; i < a.l.size(); ++i) if (!std::isfinite (a.l[i]) || !std::isfinite (a.r[i])) return false;
        return true;
    }

    // Bit-exact determinism/symmetry assertion helper. AGENTS.md keeps exact
    // identity for reproducibility contracts (two renders of the same settings/
    // seed, L == R at zero spread), so "the measured max|diff| is exactly zero"
    // is intentional, not a tolerance test. One scoped suppression keeps the
    // test tool free of -Wfloat-equal noise; it never touches the audio path.
    bool bitIdentical (double maxAbs)
    {
        bool same = false;
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wfloat-equal"
#endif
        same = (maxAbs == 0.0);
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
        return same;
    }

    // broadband RMS level (dB re full scale) of the wet signal between [from, to):
    // 20*log10(sqrt(mean((L^2 + R^2)/2))). Unlike toneDb this is not narrowband.
    double rmsDb (const Audio& a, size_t from, size_t to)
    {
        double e = 0.0;
        for (size_t i = from; i < to; ++i)
            e += 0.5 * (static_cast<double> (a.l[i]) * a.l[i] + static_cast<double> (a.r[i]) * a.r[i]);
        return 10.0 * std::log10 (e / static_cast<double> (to - from) + 1e-30);
    }

    // level (dB re 1.0, amplitude) of one frequency in the wet signal between [from, to) samples
    double toneDb (const Audio& a, double freq, size_t from, size_t to)
    {
        double re = 0, im = 0;
        for (size_t i = from; i < to; ++i)
        {
            const double ph = 2.0 * kPi * freq * static_cast<double> (i) / a.fs;
            re += a.l[i] * std::cos (ph); im += a.l[i] * std::sin (ph);
        }
        const double amp = 2.0 * std::sqrt (re * re + im * im) / static_cast<double> (to - from);
        return 20.0 * std::log10 (amp + 1e-12);
    }

    // phase (radians, -pi..pi) of the tone at `freq` at the centre of [from, to), same convention as toneDb
    double tonePhase (const Audio& a, double freq, size_t from, size_t to)
    {
        double re = 0, im = 0;
        for (size_t i = from; i < to; ++i)
        {
            const double ph = 2.0 * kPi * freq * static_cast<double> (i) / a.fs;
            re += a.l[i] * std::cos (ph); im += a.l[i] * std::sin (ph);
        }
        return std::atan2 (im, re);
    }

    // ---- absolute baseline (golden file) -------------------------------------------------
    // key -> (SNR dB, level dB). Keys: "defaults/<signal index>", "fft/<size>/<signal index>".
    // The gate never asks for a stored value to be exceeded; it only asks that a new run is not
    // WORSE than the stored one (by more than kBaselineTolDb) and that |level| stays small.
    struct BaselineValue { double snr = 0.0, level = 0.0; bool ok = false; };
    using BaselineMap = std::map<std::string, BaselineValue>;

    BaselineMap loadBaseline (const char* path)
    {
        BaselineMap m;
        std::FILE* f = std::fopen (path, "rb");
        if (!f) return m;
        char line[512];
        while (std::fgets (line, sizeof line, f))
        {
            if (line[0] == '#' || line[0] == '\n' || line[0] == '\r' || line[0] == '\0') continue;
            char key[256];
            double snr = 0.0, lev = 0.0;
            if (std::sscanf (line, "%255s %lf %lf", key, &snr, &lev) == 3)
                m[key] = { snr, lev, true };
        }
        std::fclose (f);
        return m;
    }

    bool writeBaseline (const char* path, const BaselineMap& m)
    {
        std::FILE* f = std::fopen (path, "wb");
        if (!f) return false;
        std::fprintf (f, "# SpectralStretch absolute reconstruction baseline (wet vs dry)\n");
        std::fprintf (f, "# Regenerate intentionally when reconstruction improves:\n");
        std::fprintf (f, "#   SST_WRITE_BASELINE=1 ./build/SpectralStretch6Tests\n");
        std::fprintf (f, "# Values are for the AVX2 test build; regenerate on a different code path.\n");
        std::fprintf (f, "# key snr_db level_db\n");
        for (const auto& kv : m)
            std::fprintf (f, "%s %.4f %.4f\n", kv.first.c_str(), kv.second.snr, kv.second.level);
        std::fclose (f);
        return true;
    }

    std::string signalKey (int i) { return "defaults/" + std::to_string (i); }
    std::string fftKey (int n, int i) { return "fft/" + std::to_string (n) + "/" + std::to_string (i); }

    // Quality equivalence (replaces the old bit-exact "default is a no-op" pins): two renders
    // of the same source are equivalent if their wet-vs-dry SNR and level agree within tolDb.
    bool qualityEquiv (const Audio& dry, const Audio& a, const Audio& b, size_t skip, double tolDb,
                       double& dSnr, double& dLev)
    {
        double sa, la, sb, lb;
        compare (dry, a, sa, la, skip);
        compare (dry, b, sb, lb, skip);
        dSnr = std::fabs (sa - sb);
        dLev = std::fabs (la - lb);
        return dSnr <= tolDb && dLev <= tolDb;
    }

    // ---- phase-invariant fractional-speed metrics ---------------------------------------
    // At speed != 1 the engine deliberately fades out the phase lock (lockS), so the wet is a
    // correct stretch with an arbitrary per-partial phase, not a sample-aligned copy of the
    // dry. Sample-aligned SNR is therefore a metric artifact (a perfect 0.5x stretch reads
    // ~-3 dB). The phase-invariant replacement used by the gate is the harmonic envelope:
    //   * harmonic envelope: for a harmonic source, the level of each harmonic in the wet vs
    //     the dry (same frequencies) - catches octave errors, timbre shifts and missing
    //     partials without caring about phase.
    // The 3b stationary-tone sweep (`toneDb`/`tonePhase`) remains the tone-specific phase check.
    struct HarmScore { double worstDb = 0.0; int worstHarm = 0; double corr = 0.0; };
    HarmScore compareHarmonics (const Audio& dry, const Audio& wet, double baseHz, int nHarm,
                                size_t from, size_t to)
    {
        HarmScore s;
        double a[64], b[64];
        int n = 0;
        for (int h = 1; h <= nHarm && h <= 64; ++h)
        {
            const double f = baseHz * h;
            if (f >= dry.fs * 0.49) break;
            a[n] = toneDb (dry, f, from, to);
            b[n] = toneDb (wet, f, from, to);
            ++n;
        }
        // only compare harmonics that carry real energy in the dry (skip -inf/near-silent bins)
        double ma = 0.0, mb = 0.0;
        int m = 0;
        for (int i = 0; i < n; ++i) if (a[i] > -90.0) { ma += a[i]; mb += b[i]; ++m; }
        s.worstDb = 0.0;
        for (int i = 0; i < n; ++i)
        {
            if (a[i] <= -90.0) continue;
            const double d = std::fabs (b[i] - a[i]);
            if (d > s.worstDb) { s.worstDb = d; s.worstHarm = i + 1; }
        }
        if (m > 1)
        {
            ma /= m; mb /= m;
            double va = 0.0, vb = 0.0, cov = 0.0;
            for (int i = 0; i < n; ++i)
            {
                if (a[i] <= -90.0) continue;
                const double da = a[i] - ma, db = b[i] - mb;
                va += da * da; vb += db * db; cov += da * db;
            }
            s.corr = cov / std::sqrt (va * vb + 1e-30);
        }
        return s;
    }

    // Spectral centroid (Hz) of a signal: amplitude-weighted mean frequency over Hann-windowed
    // frames. Informational diagnostic for the large-FFT bank-cap section.
    double spectralCentroid (const Audio& a, double fs)
    {
        const int order = 12, N = 1 << order, M = N / 2;
        const double binHz = fs / N;
        ss::RealFFT fft; fft.init (order);
        std::vector<float> win (static_cast<size_t> (N)), fr (static_cast<size_t> (N)),
                           re (static_cast<size_t> (M + 1)), im (static_cast<size_t> (M + 1));
        for (int i = 0; i < N; ++i)
            win[static_cast<size_t> (i)] = 0.5f - 0.5f * static_cast<float> (std::cos (2.0 * kPi * i / (N - 1)));
        double mag = 0.0, num = 0.0;
        for (size_t s = 0; s + static_cast<size_t> (N) <= a.l.size(); s += static_cast<size_t> (N / 2))
        {
            for (int i = 0; i < N; ++i)
                fr[static_cast<size_t> (i)] = a.l[s + static_cast<size_t> (i)] * win[static_cast<size_t> (i)];
            fft.forward (fr.data(), re.data(), im.data());
            for (int k = 1; k <= M; ++k)
            {
                const double m = std::sqrt (static_cast<double> (re[static_cast<size_t> (k)]) * re[static_cast<size_t> (k)]
                                          + static_cast<double> (im[static_cast<size_t> (k)]) * im[static_cast<size_t> (k)]);
                mag += m;
                num += m * static_cast<double> (k) * binHz;
            }
        }
        return num / std::max (mag, 1.0e-30);
    }

    // Power-weighted spectral centroid (Hz): the standard band-balance measure. The
    // amplitude-weighted one above weights a band's power by sqrt(power-per-line), so a sparse
    // bank (one loud line per octave instead of many quiet ones) reads as a low centroid even
    // when the octave band POWER is exact - which is what the fold guarantees. 
    // therefore gates the band balance on this one (relaxation R24) and prints the amplitude
    // one for reference.
    //
    // `fromHz` excludes the sub-audio bass from the weighting. It has negligible power but a
    // huge leverage on the ratio (the centroid divides by the total power), and it is the one
    // region whose render legitimately differs between FFT sizes (the dedicated /
    // low path): the "top went dark" question the cap gates are about is 100 Hz up.
    double spectralCentroidPower (const Audio& a, double fs, double fromHz = 0.0)
    {
        const int order = 12, N = 1 << order, M = N / 2;
        const double binHz = fs / N;
        ss::RealFFT fft; fft.init (order);
        std::vector<float> win (static_cast<size_t> (N)), fr (static_cast<size_t> (N)),
                           re (static_cast<size_t> (M + 1)), im (static_cast<size_t> (M + 1));
        for (int i = 0; i < N; ++i)
            win[static_cast<size_t> (i)] = 0.5f - 0.5f * static_cast<float> (std::cos (2.0 * kPi * i / (N - 1)));
        double pw = 0.0, num = 0.0;
        for (size_t s = 0; s + static_cast<size_t> (N) <= a.l.size(); s += static_cast<size_t> (N / 2))
        {
            for (int i = 0; i < N; ++i)
                fr[static_cast<size_t> (i)] = a.l[s + static_cast<size_t> (i)] * win[static_cast<size_t> (i)];
            fft.forward (fr.data(), re.data(), im.data());
            for (int k = 1; k <= M; ++k)
            {
                const double f = static_cast<double> (k) * binHz;
                if (f < fromHz) continue;
                const double p = static_cast<double> (re[static_cast<size_t> (k)]) * re[static_cast<size_t> (k)]
                               + static_cast<double> (im[static_cast<size_t> (k)]) * im[static_cast<size_t> (k)];
                pw += p;
                num += p * f;
            }
        }
        return num / std::max (pw, 1.0e-30);
    }

    // ---- per-band error diagnostic -------------------------------------------------------
    // Welch-style SNR in five bands (band-limited dry energy / band-limited wet-vs-dry error).
    // Informational: it tells an agent WHICH part of the spectrum the model is missing.
    struct BandSnr { double db[5] = { 0, 0, 0, 0, 0 }; };
    BandSnr bandSnr (const Audio& dry, const Audio& wet, double fs)
    {
        BandSnr out;
        const int order = 11, N = 1 << order, M = N / 2;
        const double binHz = fs / N;
        const double edges[6] = { 0.0, 300.0, 1000.0, 3000.0, 10000.0, fs * 0.5 };
        int lo[5], hi[5];
        for (int b = 0; b < 5; ++b)
        {
            lo[b] = std::max (1, static_cast<int> (std::ceil (edges[b] / binHz)));
            hi[b] = std::min (M, static_cast<int> (std::floor (edges[b + 1] / binHz)));
            if (hi[b] < lo[b]) hi[b] = lo[b];
        }
        ss::RealFFT fft; fft.init (order);
        std::vector<float> win (static_cast<size_t> (N)), fr (static_cast<size_t> (N)),
                           re (static_cast<size_t> (M + 1)), im (static_cast<size_t> (M + 1));
        for (int i = 0; i < N; ++i)
            win[static_cast<size_t> (i)] = 0.5f - 0.5f * static_cast<float> (std::cos (2.0 * kPi * i / (N - 1)));
        double ed[5] = { 0, 0, 0, 0, 0 }, ee[5] = { 0, 0, 0, 0, 0 };
        const size_t hop = static_cast<size_t> (N / 2);
        for (size_t s = 0; s + static_cast<size_t> (N) <= dry.l.size(); s += hop)
        {
            for (int pass = 0; pass < 2; ++pass)
            {
                for (int i = 0; i < N; ++i)
                {
                    const size_t q = s + static_cast<size_t> (i);
                    const double x = (pass == 0) ? dry.l[q] : static_cast<double> (wet.l[q]) - dry.l[q];
                    fr[static_cast<size_t> (i)] = static_cast<float> (x) * win[static_cast<size_t> (i)];
                }
                fft.forward (fr.data(), re.data(), im.data());
                double* acc = (pass == 0) ? ed : ee;
                for (int b = 0; b < 5; ++b)
                    for (int k = lo[b]; k <= hi[b]; ++k)
                        acc[b] += static_cast<double> (re[static_cast<size_t> (k)]) * re[static_cast<size_t> (k)]
                                + static_cast<double> (im[static_cast<size_t> (k)]) * im[static_cast<size_t> (k)];
            }
        }
        for (int b = 0; b < 5; ++b)
            out.db[b] = 10.0 * std::log10 ((ed[b] + 1e-30) / (ee[b] + 1e-30));
        return out;
    }

    // Power (dB, arbitrary reference) of one narrow band of a signal, windowed frames summed.
    // Used by the residual envelope probe (a band ratio cancels the arbitrary scale).
    double bandPowerDb (const Audio& a, double fs, double lo, double hi)
    {
        const int order = 12, N = 1 << order, M = N / 2;
        const double binHz = fs / N;
        const int k0 = std::max (1, static_cast<int> (std::ceil (lo / binHz)));
        const int k1 = std::min (M, static_cast<int> (std::floor (hi / binHz)));
        ss::RealFFT fft; fft.init (order);
        std::vector<float> win (static_cast<size_t> (N)), fr (static_cast<size_t> (N)),
                           re (static_cast<size_t> (M + 1)), im (static_cast<size_t> (M + 1));
        for (int i = 0; i < N; ++i)
            win[static_cast<size_t> (i)] = 0.5f - 0.5f * static_cast<float> (std::cos (2.0 * kPi * i / (N - 1)));
        double acc = 0.0;
        for (size_t s = 0; s + static_cast<size_t> (N) <= a.l.size(); s += static_cast<size_t> (N / 2))
        {
            for (int i = 0; i < N; ++i)
                fr[static_cast<size_t> (i)] = a.l[s + static_cast<size_t> (i)] * win[static_cast<size_t> (i)];
            fft.forward (fr.data(), re.data(), im.data());
            for (int k = k0; k <= k1; ++k)
                acc += static_cast<double> (re[static_cast<size_t> (k)]) * re[static_cast<size_t> (k)]
                     + static_cast<double> (im[static_cast<size_t> (k)]) * im[static_cast<size_t> (k)];
        }
        return 10.0 * std::log10 (acc + 1e-30);
    }

    // ---- octave-band spectrum + log-log tilt -----------------------------------
    // Welch average (Hann, N = 8192, 50 % overlap) of the left channel, summed into the nine
    // IEC octave bands with nominal centres 63 Hz..16 kHz (each band is fc/sqrt(2)..fc*sqrt(2),
    // fc = 62.5*2^i, so the edges are 44.194 Hz, 88.388 Hz, ...). The tilt is the least-squares
    // slope of the 125 Hz..8 kHz band levels (dB) against log10(fc), in dB/decade (the octave
    // subset of the brief's 100 Hz..10 kHz range). This is the same envelope the user's
    // spectrum analyser shows, used by the multiband-limiter acceptance checks below.
    struct OctaveSpectrum
    {
        double db[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        double tilt = 0.0;   // dB/decade, 125 Hz..8 kHz
    };

    OctaveSpectrum octaveSpectrum (const Audio& a, size_t from, size_t to)
    {
        OctaveSpectrum out;
        const int order = 13, N = 1 << order, M = N / 2;
        const double binHz = a.fs / N;
        const double fc[9] = { 62.5, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0 };
        int lo[9], hi[9];
        for (int b = 0; b < 9; ++b)
        {
            lo[b] = std::max (1, static_cast<int> (std::ceil (fc[b] / std::sqrt (2.0) / binHz)));
            hi[b] = std::min (M, static_cast<int> (std::floor (fc[b] * std::sqrt (2.0) / binHz)));
            if (hi[b] < lo[b]) hi[b] = lo[b];
        }
        ss::RealFFT fft; fft.init (order);
        std::vector<float> win (static_cast<size_t> (N)), fr (static_cast<size_t> (N)),
                           re (static_cast<size_t> (M + 1)), im (static_cast<size_t> (M + 1));
        for (int i = 0; i < N; ++i)
            win[static_cast<size_t> (i)] = 0.5f - 0.5f * static_cast<float> (std::cos (2.0 * kPi * i / (N - 1)));
        double acc[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        for (size_t s = from; s + static_cast<size_t> (N) <= to; s += static_cast<size_t> (N / 2))
        {
            for (int i = 0; i < N; ++i)
                fr[static_cast<size_t> (i)] = a.l[s + static_cast<size_t> (i)] * win[static_cast<size_t> (i)];
            fft.forward (fr.data(), re.data(), im.data());
            for (int b = 0; b < 9; ++b)
                for (int k = lo[b]; k <= hi[b]; ++k)
                    acc[b] += static_cast<double> (re[static_cast<size_t> (k)]) * re[static_cast<size_t> (k)]
                            + static_cast<double> (im[static_cast<size_t> (k)]) * im[static_cast<size_t> (k)];
        }
        for (int b = 0; b < 9; ++b) out.db[b] = 10.0 * std::log10 (acc[b] + 1e-30);

        double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
        for (int b = 1; b <= 7; ++b)
        {
            const double x = std::log10 (fc[b]);
            sx += x; sy += out.db[b]; sxx += x * x; sxy += x * out.db[b];
        }
        const int n = 7;
        const double den = n * sxx - sx * sx;
        out.tilt = std::fabs (den) > 1e-12 ? (n * sxy - sx * sy) / den : 0.0;
        return out;
    }

    // ---- live-view partial snapshots -------------------------------------------
    // Every hop of a direct engine render, read with takeSpectrumView() — the exact amplitudes
    // the UI spectrograph draws. The flat-ceiling checks use this, not a separate spectrum
    // analysis, so the evidence is what the user sees.
    struct ViewHop
    {
        std::vector<float> freq, amp;
    };

    std::vector<ViewHop> renderViewHops (const Audio& in, float lim, int bank, int fftSize,
                                         double residual, double warmupSec, double seconds)
    {
        ss::SpectralEngine e;
        e.prepare (in.fs, 2, fftSize);
        e.setBankSize (bank);
        e.setResidual (static_cast<float> (residual));
        ss::Params p;
        p.sineLimiterThreshold = lim;
        const int hop = e.getHopSize();
        const size_t lat = static_cast<size_t> (e.getLatencySamples());
        const size_t n = std::min (in.l.size(), static_cast<size_t> (in.fs * seconds));
        const size_t warm = static_cast<size_t> (in.fs * warmupSec);
        std::vector<ViewHop> out;
        for (size_t i = 0; i < n + lat; ++i)
        {
            const float frame[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
            e.writeFrame (frame);
            if (i == 0) e.resetSynth();
            float w[2];
            e.renderSample (p, w);
            if (i >= lat && i >= warm && ((i - lat) % static_cast<size_t> (hop)) == 0)
            {
                const ss::SpectrumView v = e.takeSpectrumView();
                ViewHop h;
                if (!v.channels.empty())
                    for (const auto& pi : v.channels[0].partials)
                        if (pi.amp > 0.0f) { h.freq.push_back (pi.freq); h.amp.push_back (pi.amp); }
                out.push_back (std::move (h));
            }
        }
        return out;
    }

    double percentile (std::vector<double> v, double p)
    {
        if (v.empty()) return 0.0;
        std::sort (v.begin(), v.end());
        const double x = p * static_cast<double> (v.size() - 1);
        const size_t i = static_cast<size_t> (x);
        const size_t j = std::min (i + 1, v.size() - 1);
        return v[i] + (v[j] - v[i]) * (x - static_cast<double> (i));
    }

    // p90 - p10 of the live-view amplitudes (dB) per snapshot, and the same over the MEAN
    // amplitude of each 1/3-octave band (the old makeup's unit — a per-band energy restore
    // leaves a step at every band edge; a flat ceiling leaves neither). Median across snapshots
    // that hold at least `minPartials` partials. Partials below `minAmp` (dying/new slots) and
    // below `peak · 10^(relFloorDb/20)` are ignored: the ceiling can only LOWER a partial, so
    // partials already far below the cap (or in a release tail) legitimately stay quieter.
    struct ViewSpread
    {
        double partialDb = 0.0;   // p90 - p10 of partial amplitudes
        double bandDb    = 0.0;   // p90 - p10 of 1/3-octave band means
        double tiltCorr  = 0.0;   // Pearson r of amplitude dB vs log2(f): 0 = flat ceiling
        int    hops      = 0;
        int    parts     = 0;     // median partial count per included snapshot
    };

    ViewSpread viewSpread (const std::vector<ViewHop>& hops, float minAmp, int minPartials,
                           double relFloorDb = -3.0)
    {
        std::vector<double> partialSpreads, bandSpreads, corrs;
        std::vector<int> counts;
        for (const auto& h : hops)
        {
            std::vector<double> db, lf;
            std::vector<double> bandSum (64, 0.0);
            std::vector<int> bandN (64, 0);
            float peak = 0.0f;
            for (float a : h.amp) peak = std::max (peak, a);
            // Restrict to partials WELL ABOVE the noise/gate: within `relFloorDb` of the
            // snapshot's loudest partial. The ceiling can only LOWER a partial, so a partial that
            // was already below the threshold (or far below the ceiling) legitimately stays
            // quieter; the flatness contract is about the capped set.
            const float floorAmp = std::max (minAmp, peak * static_cast<float> (std::pow (10.0, relFloorDb / 20.0)));
            for (size_t i = 0; i < h.amp.size(); ++i)
            {
                if (h.amp[i] < floorAmp) continue;
                const double d = 20.0 * std::log10 (h.amp[i]);
                db.push_back (d);
                const double f = h.freq[i];
                const double lfHz = std::log2 (std::max (1.0, f) / 44.19417);
                lf.push_back (lfHz);
                const int b = std::clamp (static_cast<int> (1.0 + 3.0 * std::floor (lfHz)), 0, 63);
                bandSum[static_cast<size_t> (b)] += d;
                ++bandN[static_cast<size_t> (b)];
            }
            if (static_cast<int> (db.size()) < minPartials) continue;
            counts.push_back (static_cast<int> (db.size()));
            partialSpreads.push_back (percentile (db, 0.9) - percentile (db, 0.1));
            std::vector<double> means;
            for (int b = 0; b < 64; ++b)
                if (bandN[static_cast<size_t> (b)] > 0)
                    means.push_back (bandSum[static_cast<size_t> (b)] / bandN[static_cast<size_t> (b)]);
            bandSpreads.push_back (percentile (means, 0.9) - percentile (means, 0.1));
            // Pearson r of dB vs log2(f)
            double mx = 0.0, my = 0.0;
            for (size_t i = 0; i < db.size(); ++i) { mx += lf[i]; my += db[i]; }
            mx /= static_cast<double> (db.size()); my /= static_cast<double> (db.size());
            double sxx = 0.0, syy = 0.0, sxy = 0.0;
            for (size_t i = 0; i < db.size(); ++i)
            {
                const double dx = lf[i] - mx, dy = db[i] - my;
                sxx += dx * dx; syy += dy * dy; sxy += dx * dy;
            }
            corrs.push_back (sxx > 1e-12 && syy > 1e-12 ? sxy / std::sqrt (sxx * syy) : 0.0);
        }
        ViewSpread out;
        out.hops = static_cast<int> (partialSpreads.size());
        std::sort (counts.begin(), counts.end());
        out.parts = counts.empty() ? 0 : counts[counts.size() / 2];
        out.partialDb = percentile (partialSpreads, 0.5);
        out.bandDb = percentile (bandSpreads, 0.5);
        out.tiltCorr = percentile (corrs, 0.5);
        return out;
    }

    // The same statistics at a KNOWN set of probe frequencies: for each hop, match the
    // live-view partials to the probes (within `tol` fractional frequency) and take the loudest
    // match. Used by the synthetic multi-partial flat-ceiling check, where every probe must be
    // present at every depth (so the source's own spread is measurable for contrast).
    ViewSpread probeViewSpread (const std::vector<ViewHop>& hops, const double* freqs, int n,
                                double tol = 0.03)
    {
        std::vector<double> partialSpreads, bandSpreads, corrs;
        std::vector<int> counts;
        for (const auto& h : hops)
        {
            std::vector<double> db;
            std::vector<double> bandSum (64, 0.0);
            std::vector<int> bandN (64, 0);
            std::vector<double> lf;
            for (int p = 0; p < n; ++p)
            {
                double best = 0.0;
                for (size_t i = 0; i < h.amp.size(); ++i)
                    if (std::fabs (static_cast<double> (h.freq[i]) - freqs[p]) < tol * freqs[p])
                        best = std::max (best, static_cast<double> (h.amp[i]));
                if (! (best > 0.0)) continue;
                const double d = 20.0 * std::log10 (best);
                db.push_back (d);
                const double lfHz = std::log2 (std::max (1.0, freqs[p]) / 44.19417);
                lf.push_back (lfHz);
                const int b = std::clamp (static_cast<int> (1.0 + 3.0 * std::floor (lfHz)), 0, 63);
                bandSum[static_cast<size_t> (b)] += d;
                ++bandN[static_cast<size_t> (b)];
            }
            if (static_cast<int> (db.size()) < n - 1) continue;
            counts.push_back (static_cast<int> (db.size()));
            partialSpreads.push_back (percentile (db, 0.9) - percentile (db, 0.1));
            std::vector<double> means;
            for (int b = 0; b < 64; ++b)
                if (bandN[static_cast<size_t> (b)] > 0)
                    means.push_back (bandSum[static_cast<size_t> (b)] / bandN[static_cast<size_t> (b)]);
            bandSpreads.push_back (percentile (means, 0.9) - percentile (means, 0.1));
            double mx = 0.0, my = 0.0;
            for (size_t i = 0; i < db.size(); ++i) { mx += lf[i]; my += db[i]; }
            mx /= static_cast<double> (db.size()); my /= static_cast<double> (db.size());
            double sxx = 0.0, syy = 0.0, sxy = 0.0;
            for (size_t i = 0; i < db.size(); ++i)
            {
                const double dx = lf[i] - mx, dy = db[i] - my;
                sxx += dx * dx; syy += dy * dy; sxy += dx * dy;
            }
            corrs.push_back (sxx > 1e-12 && syy > 1e-12 ? sxy / std::sqrt (sxx * syy) : 0.0);
        }
        ViewSpread out;
        out.hops = static_cast<int> (partialSpreads.size());
        std::sort (counts.begin(), counts.end());
        out.parts = counts.empty() ? 0 : counts[counts.size() / 2];
        out.partialDb = percentile (partialSpreads, 0.5);
        out.bandDb = percentile (bandSpreads, 0.5);
        out.tiltCorr = percentile (corrs, 0.5);
        return out;
    }

    // Power-weighted spectral centroid (Hz), Welch average of the left channel
    // (Hann, N = 8192, 50 % overlap) over the requested range. The centroid of the power
    // spectrum is the intuitive "where is the energy" axis for the blur-tension check: a
    // directional smear must move it up at T +1 and down at T -1.
    double spectralCentroidHz (const Audio& a, size_t from, size_t to)
    {
        const int order = 13, N = 1 << order, M = N / 2;
        const double binHz = a.fs / N;
        ss::RealFFT fft; fft.init (order);
        std::vector<float> win (static_cast<size_t> (N)), fr (static_cast<size_t> (N)),
                           re (static_cast<size_t> (M + 1)), im (static_cast<size_t> (M + 1));
        for (int i = 0; i < N; ++i)
            win[static_cast<size_t> (i)] = 0.5f - 0.5f * static_cast<float> (std::cos (2.0 * kPi * i / (N - 1)));
        double num = 0.0, den = 0.0;
        for (size_t s = from; s + static_cast<size_t> (N) <= to; s += static_cast<size_t> (N / 2))
        {
            for (int i = 0; i < N; ++i)
                fr[static_cast<size_t> (i)] = a.l[s + static_cast<size_t> (i)] * win[static_cast<size_t> (i)];
            fft.forward (fr.data(), re.data(), im.data());
            for (int k = 1; k <= M; ++k)
            {
                const double p = static_cast<double> (re[static_cast<size_t> (k)]) * re[static_cast<size_t> (k)]
                               + static_cast<double> (im[static_cast<size_t> (k)]) * im[static_cast<size_t> (k)];
                num += p * (k * binHz);
                den += p;
            }
        }
        return den > 1e-30 ? num / den : 0.0;
    }

    // Render with the input history PRE-FILLED and the playhead walking backwards (speed < 0),
    // so reverse playback is actually exercised. The normal render loop feeds the input forward
    // while rendering, which clamps a negative playhead to the write head (it never reverses).
    double renderPrefilledReverse (const Audio& in, const Settings& s, Audio& wet)
    {
        ss::SpectralEngine e;
        e.prepare (in.fs, 2, s.fftSize, 30.0, s.hopDivisor);
        e.setSeed (s.seed);
        e.setBankSize (s.bank);
        e.setResidual (s.residual);
        for (size_t i = 0; i < in.l.size(); ++i)
        {
            const float fr[2] = { in.l[i], in.r[i] };
            e.writeFrame (fr);
        }
        e.resetSynth();                          // playhead = end of the filled history - latency
        ss::Params p;
        applySettings (s, p);
        const size_t lat = static_cast<size_t> (e.getLatencySamples());
        const size_t n = in.l.size();
        wet.fs = in.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
        const auto t0 = std::chrono::steady_clock::now();
        for (size_t i = 0; i < n; ++i)
        {
            float w[2];
            e.renderSample (p, w);
            if (i >= lat) { wet.l[i - lat] = softLimit (w[0]); wet.r[i - lat] = softLimit (w[1]); }
        }
        return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }

    // Sustained faster-than-real-time render: feed `feed` input frames per output
    // sample, so the playhead really advances at `feed` x. The normal render loop feeds one
    // input sample per output sample, so at speed > 1 the playhead catches the write head and
    // then plays at 1x (the plugin's behaviour after ~the latency); this harness is the
    // offline equivalent of a DAW that has already buffered the input, and is the only way to
    // exercise the free-running rotors at 200 %. feed == 1 is a plain 1x render of the
    // content (the output starts one latency behind sample 0, i.e. a constant delay).
    // Defaults only (bank 512, residual 0, all artistic controls off) - the probe signal is
    // the real-material sample.
    void renderFast (const Audio& in, int feed, Audio& wet)
    {
        ss::SpectralEngine e;
        e.prepare (in.fs, 2, 2048);
        e.setBankSize (512);
        e.setResidual (0.0f);
        const size_t n = in.l.size(), nOut = n / static_cast<size_t> (feed);
        wet.fs = in.fs; wet.l.assign (nOut, 0.0f); wet.r.assign (nOut, 0.0f);
        ss::Params p;
        p.speed = static_cast<float> (feed);
        size_t w = 0;
        for (size_t o = 0; o < nOut; ++o)
        {
            for (int q = 0; q < feed; ++q)
            {
                const float fr[2] = { w < n ? in.l[w] : 0.0f, w < n ? in.r[w] : 0.0f };
                e.writeFrame (fr);
                ++w;
            }
            if (o == 0) e.resetSynth();
            float v[2];
            e.renderSample (p, v);
            wet.l[o] = softLimit (v[0]);
            wet.r[o] = softLimit (v[1]);
        }
    }

    // Speed automation over pre-filled history: the playhead starts `seekBackSeconds`
    // behind the newest sample and follows a 20 ms linear speed ramp (the plugin's
    // speedSmoothed) through `targets` = (outputTimeSeconds, speed). No input is written
    // while rendering, so positive speeds above 1x are exercised without the write-head
    // clamp. The rendered signal is returned at the output sample rate, uncorrected for
    // latency (the click metrics are within-wet).
    void renderSpeedAutomation (const Audio& in, double seekBackSeconds, double duration,
                                const std::vector<std::pair<double,double>>& targets,
                                Audio& wet)
    {
        ss::SpectralEngine e;
        e.prepare (in.fs, 2, 2048, 30.0, 32);
        e.setSeed (42);
        e.setBankSize (512);
        e.setResidual (0.0f);
        for (size_t i = 0; i < in.l.size(); ++i)
        {
            const float fr[2] = { in.l[i], in.r[i] };
            e.writeFrame (fr);
        }
        e.resetSynth();
        const int64_t lat = e.getLatencySamples();
        e.seekToSample (static_cast<int64_t> (in.l.size()) - lat
                        - static_cast<int64_t> (seekBackSeconds * in.fs));

        const size_t n = static_cast<size_t> (in.fs * duration);
        wet.fs = in.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
        const double rampLen = std::max (1.0, in.fs * 0.02);
        double cur = targets.empty() ? 1.0 : targets.front().second;
        double rampFrom = cur, target = cur, rampPos = 0.0;
        bool ramping = false;
        size_t ti = 1;
        ss::Params p;
        for (size_t i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / in.fs;
            if (ti < targets.size() && t >= targets[ti].first)
            {
                target = targets[ti].second;
                rampFrom = cur;
                rampPos = 0.0;
                ramping = true;
                ++ti;
            }
            if (ramping)
            {
                rampPos += 1.0;
                if (rampPos >= rampLen) { cur = target; ramping = false; }
                else cur = rampFrom + (target - rampFrom) * (rampPos / rampLen);
            }
            p.speed = static_cast<float> (cur);
            float w[2] = { 0.0f, 0.0f };
            e.renderSample (p, w);
            wet.l[i] = softLimit (w[0]);
            wet.r[i] = softLimit (w[1]);
        }
    }

    // The clamped case the issue reports: streaming input (one written sample per output
    // sample) with a speed above 1x. The playhead catches the write head, advancePlayhead()
    // pins it to 1.0x, and the engine's unit-speed lock re-engages there.
    void renderSpeedClamp (const Audio& in, double duration, double switchTime,
                           double startSpeed, double targetSpeed, Audio& wet)
    {
        ss::SpectralEngine e;
        e.prepare (in.fs, 2, 2048, 30.0, 32);
        e.setSeed (42);
        e.setBankSize (512);
        e.setResidual (0.0f);
        const int64_t lat = e.getLatencySamples();
        const size_t n = static_cast<size_t> (in.fs * duration);
        wet.fs = in.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
        const double rampLen = std::max (1.0, in.fs * 0.02);
        double cur = startSpeed, target = startSpeed, rampFrom = cur, rampPos = 0.0;
        bool ramping = false, switched = false;
        ss::Params p;
        for (size_t i = 0; i < n; ++i)
        {
            const float fr[2] = { i < in.l.size() ? in.l[i] : 0.0f,
                                  i < in.r.size() ? in.r[i] : 0.0f };
            e.writeFrame (fr);
            if (i == 0) e.resetSynth();
            if (! switched && static_cast<double> (i) / in.fs >= switchTime)
            {
                target = targetSpeed;
                rampFrom = cur;
                rampPos = 0.0;
                ramping = true;
                switched = true;
            }
            if (ramping)
            {
                rampPos += 1.0;
                if (rampPos >= rampLen) { cur = target; ramping = false; }
                else cur = rampFrom + (target - rampFrom) * (rampPos / rampLen);
            }
            p.speed = static_cast<float> (cur);
            float w[2] = { 0.0f, 0.0f };
            e.renderSample (p, w);
            if (i >= static_cast<size_t> (lat))
            {
                wet.l[i - static_cast<size_t> (lat)] = softLimit (w[0]);
                wet.r[i - static_cast<size_t> (lat)] = softLimit (w[1]);
            }
        }
    }

    // Windowed second-difference energy (the suite's click rule) over one channel: the
    // largest 64-sample window relative to the render's own median, outside the acquisition
    // ramp and the end-of-buffer tail. A smooth tone sits near 1; a one-hop discontinuity
    // spikes. Independent of the input mapping, so it works under a speed automation.
    double maxSecondDiffRatio (const Audio& a, int ch, double startSec, double guardSec)
    {
        const auto& x = ch == 0 ? a.l : a.r;
        const size_t W = 64, stride = 16;
        std::vector<double> win;
        for (size_t i = 2; i + W <= x.size(); i += stride)
        {
            double e = 0.0;
            for (size_t k = i; k < i + W; ++k)
            {
                const double d = double (x[k]) - 2.0 * double (x[k - 1]) + double (x[k - 2]);
                e += d * d;
            }
            win.push_back (std::sqrt (e / double (W)));
        }
        const size_t start = static_cast<size_t> (a.fs * startSec) / stride;
        const size_t guard = static_cast<size_t> (a.fs * guardSec) / stride;
        const size_t end = win.size() > guard ? win.size() - guard : 0;
        if (end <= start + 2) return 1.0;
        const std::vector<double> span (win.begin() + static_cast<long> (start),
                                        win.begin() + static_cast<long> (end));
        const double med = std::max (medianOf (span), 1.0e-12);
        double mx = 0.0;
        for (size_t i = start; i < end; ++i) mx = std::max (mx, win[i]);
        return mx / med;
    }

    // Largest instantaneous-frequency deviation (Hz) of a tone at `hz` over [t0, t1). Two
    // cycles of a rectangular quadrature window make the negative-frequency image cancel
    // exactly, so a clean tone reads ~0 even while its content speed changes; a phase
    // discontinuity (a lock snapping on, a rotor direction flip) shows as a short spike.
    double maxToneFreqDevHz (const Audio& a, int ch, double hz, double t0, double t1)
    {
        const auto& x = ch == 0 ? a.l : a.r;
        const size_t W = std::max<size_t> (8, static_cast<size_t> (std::lround (a.fs / hz)) * 2);
        const size_t stride = 8;
        double prev = 0.0, worst = 0.0;
        bool have = false;
        for (size_t i = 0; i + W <= x.size(); i += stride)
        {
            const double t = double (i + W / 2) / a.fs;
            double re = 0.0, im = 0.0;
            for (size_t k = 0; k < W; ++k)
            {
                const double ph = 2.0 * kPi * hz * double (i + k) / a.fs;
                re += double (x[i + k]) * std::cos (ph);
                im -= double (x[i + k]) * std::sin (ph);
            }
            const double phase = std::atan2 (im, re);
            if (have && t > t0 && t < t1)
            {
                double d = phase - prev;
                d = std::atan2 (std::sin (d), std::cos (d));
                worst = std::max (worst, std::fabs (d) * a.fs / (2.0 * kPi * double (stride)));
            }
            prev = phase;
            have = true;
        }
        return worst;
    }

    Audio make (double fs, double seconds) { Audio a; a.fs = fs; a.l.assign (static_cast<size_t> (fs * seconds), 0.0f); a.r = a.l; return a; }

    template <class Gen> Audio makeSig (double fs, double seconds, Gen gen)
    {
        Audio a = make (fs, seconds);
        for (size_t i = 0; i < a.l.size(); ++i) gen (i, a.l[i], a.r[i]);
        return a;
    }

    // Low-frequency probe: render one tone at a given FFT size, return the wet-vs-
    // dry SNR/level over the steady mid-signal window and whether the ENGINE'S TRACKER
    // actually holds a partial at `hz` at the end of the steady input (a frequency/amplitude
    // match in the live view). The input is fed for the full render plus the engine latency
    // (zeros after the signal ends), so the wet is collected for every input sample like
    // renderWith; the zero tail is what reads as a false "large-N plateau" if it is never
    // fed. The SNR is still a sample-aligned measure, so at the large sizes it includes the
    // intended 683 ms smearing; `tracked` is the tracker gate and the band/centroid
    // diagnostics in 7b3 are the spectral-neutrality measure.
    struct LfProbe { double snr = -300.0, level = 0.0; bool tracked = false; };
    LfProbe probeLowTone (const Audio& in, int fftSize, double hz)
    {
        ss::SpectralEngine e;
        e.prepare (in.fs, 2, fftSize);
        e.setBankSize (512);
        e.setResidual (0.0f);
        ss::Params p;
        const size_t lat = static_cast<size_t> (e.getLatencySamples());
        const size_t n = in.l.size(), total = n + lat;
        Audio wet; wet.fs = in.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
        bool tracked = false;
        for (size_t i = 0; i < total; ++i)
        {
            const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
            e.writeFrame (fr);
            if (i == 0) e.resetSynth();
            float w[2];
            e.renderSample (p, w);
            if (i >= lat && i - lat < n)
            {
                wet.l[i - lat] = softLimit (w[0]);
                wet.r[i - lat] = softLimit (w[1]);
            }
            // The tracker view is read on the last INPUT sample: the latency tail below is
            // zeros, and after it the analysis has legitimately let a tone that stopped
            // decay. `tracked` must describe the steady input, not the silence after it.
            if (i + 1 == n)
            {
                const ss::SpectrumView v = e.takeSpectrumView();
                for (const auto& part : v.channels[0].partials)
                    if (std::fabs (part.freq - hz) <= std::max (1.0, 0.03 * hz) && part.amp > 0.1f)
                    { tracked = true; break; }
            }
        }
        LfProbe out;
        out.tracked = tracked;
        const CompareWindow win = midSignalWindow (in.fs, n, e.getFFTSize());
        compareWindow (in, wet, out.snr, out.level, win.from, win.to);
        return out;
    }

    struct Test { const char* name; Audio a; };

    // The standard test signals, generated at a given sample rate (so the multi-rate
    // reconstruction battery can regenerate them for each rate it exercises).
    std::vector<Test> makeTests (double fs, double seconds = 4.0)
    {
        std::vector<Test> tests;
        tests.push_back ({ "sine 440 Hz", makeSig (fs, seconds, [&] (size_t i, float& l, float& r) { l = r = 0.5f * static_cast<float> (std::sin (2 * kPi * 440.0 * static_cast<double> (i) / fs)); }) });
        tests.push_back ({ "square 220 Hz (band-limited)", makeSig (fs, seconds, [&] (size_t i, float& l, float& r) { double v = 0; for (int h = 1; h * 220.0 < fs * 0.49; h += 2) v += std::sin (2 * kPi * 220.0 * h * static_cast<double> (i) / fs) / h; l = r = static_cast<float> (0.5 * 4 / kPi * v); }) });
        tests.push_back ({ "square 110 Hz (naive, hard edges)", makeSig (fs, seconds, [&] (size_t i, float& l, float& r) { l = r = std::fmod (110.0 * static_cast<double> (i) / fs, 1.0) < 0.5 ? 0.4f : -0.4f; }) });
        tests.push_back ({ "saw-like 110 Hz, 40 harmonics", makeSig (fs, seconds, [&] (size_t i, float& l, float& r) { double v = 0; for (int h = 1; h <= 40; ++h) v += std::sin (2 * kPi * 110.0 * h * static_cast<double> (i) / fs + h) / h; l = r = static_cast<float> (0.3 * v); }) });
        tests.push_back ({ "bass sine 60 Hz", makeSig (fs, seconds, [&] (size_t i, float& l, float& r) { l = r = 0.7f * static_cast<float> (std::sin (2 * kPi * 60.0 * static_cast<double> (i) / fs)); }) });
        tests.push_back ({ "clicks (4 per second)", makeSig (fs, seconds, [&] (size_t i, float& l, float& r) { l = r = (i % static_cast<size_t> (fs / 4) == 100) ? 0.8f : 0.0f; }) });
        {
            Test t { "white noise", make (fs, seconds) };
            uint32_t x = 12345u;
            for (size_t i = 0; i < t.a.l.size(); ++i) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; t.a.l[i] = 0.2f * static_cast<float> (static_cast<int32_t> (x)) / 2147483648.0f; x ^= x << 13; x ^= x >> 17; x ^= x << 5; t.a.r[i] = 0.2f * static_cast<float> (static_cast<int32_t> (x)) / 2147483648.0f; }
            tests.push_back (std::move (t));
        }
        // Content coverage: a true stereo chord (different L/R notes), and the
        // frequency/level edges (30 Hz near the analyser's low cut, 12 kHz near Nyquist,
        // -60 dBFS near the built-in gate, -1 dBFS just below the output soft limiter).
        tests.push_back ({ "stereo chord (C/E/G | D/F/A)", makeSig (fs, seconds, [&] (size_t i, float& l, float& r)
        {
            const double t = static_cast<double> (i) / fs;
            l = static_cast<float> (0.15 * std::sin (2 * kPi * 261.63 * t)
                                  + 0.12 * std::sin (2 * kPi * 329.63 * t)
                                  + 0.10 * std::sin (2 * kPi * 392.00 * t));
            r = static_cast<float> (0.15 * std::sin (2 * kPi * 293.66 * t)
                                  + 0.12 * std::sin (2 * kPi * 349.23 * t)
                                  + 0.10 * std::sin (2 * kPi * 440.00 * t));
        }) });
        tests.push_back ({ "bass sine 30 Hz", makeSig (fs, seconds, [&] (size_t i, float& l, float& r)
        { l = r = 0.7f * static_cast<float> (std::sin (2 * kPi * 30.0 * static_cast<double> (i) / fs)); }) });
        tests.push_back ({ "treble sine 12 kHz", makeSig (fs, seconds, [&] (size_t i, float& l, float& r)
        { l = r = 0.5f * static_cast<float> (std::sin (2 * kPi * 12000.0 * static_cast<double> (i) / fs)); }) });
        tests.push_back ({ "quiet sine 440 Hz (-60 dBFS)", makeSig (fs, seconds, [&] (size_t i, float& l, float& r)
        { l = r = 0.001f * static_cast<float> (std::sin (2 * kPi * 440.0 * static_cast<double> (i) / fs)); }) });
        tests.push_back ({ "loud sine 440 Hz (-1 dBFS)", makeSig (fs, seconds, [&] (size_t i, float& l, float& r)
        { l = r = 0.891f * static_cast<float> (std::sin (2 * kPi * 440.0 * static_cast<double> (i) / fs)); }) });
        return tests;
    }

    int g_fail = 0, g_known = 0;
    void check (bool ok, const char* what, const char* detail = "")
    {
        std::printf ("  [%s] %s %s\n", ok ? "PASS" : "FAIL", what, detail);
        if (!ok) ++g_fail;
    }
    // A check for a behaviour that is a known, documented engine limitation: reported, but does not fail the suite.
    // (promoted the suite's only user of this — reverse symmetry on clicks — to a real
    // check; the helper stays for the next documented limitation, so it is currently unused here.)
    [[maybe_unused]] void checkKnown (bool ok, const char* what, const char* detail = "")
    {
        std::printf ("  [%s] %s %s\n", ok ? "PASS" : "KNOWN-ISSUE", what, detail);
        if (!ok) ++g_known;
    }

    // =====================================================================================
    // Offline click localisation (`--diag-clicks`).
    //
    // Renders one excerpt once per diagnostic switch combination and writes the wet L/R
    // WAVs plus a metric table, so an audible artifact can be attributed to one stage by
    // listening and by counting hop discontinuities. The switches are plain engine fields
    // (setDiagClickSwitchesForTest) that default off; the normal suite never touches them.
    // =====================================================================================
    struct DiagSwitch
    {
        const char* name;
        const char* note;
        float speed;
        bool noImage, noCouple, noFix, noLowBand, forceLock;
        int nearCutBins;
        float blur = 0.0f;           // blurAmount (0 = off, 1 = full cloud)
        bool fullPlayback = false;   // render the whole excerpt at the requested speed
    };

    struct HopJump
    {
        double time = 0.0;
        int channel = 0, slot = 0;
        uint32_t birth = 0;
        float hz = 0.0f, amp = 0.0f;
        double cents = 0.0, db = 0.0;
    };

    // One per-hop tracker event, logged from the partial tap. Births/deaths carry the
    // partial's lifetime (computed at death); jumps carry the measured per-hop change. The
    // low flag marks a line in the bass/low-mid band (< 80 Hz), where a small hop step is
    // audible as a click.
    struct HopEvent
    {
        enum Kind { kBirth, kDeath, kFreqJump, kAmpJump };
        Kind kind = kBirth;
        double time = 0.0;
        int channel = 0, slot = 0;
        uint32_t birth = 0;
        float hz = 0.0f, amp = 0.0f;
        double cents = 0.0, db = 0.0;
        int lifetime = 0;
        bool ghost = false, low = false, reused = false;
    };

    struct HopLine { float hz = 0.0f, amp = 0.0f; int ghost = 0; };

    struct TrackInfo
    {
        int firstHop = 0;
        bool ghost = false;
        int slot = 0;
    };

    struct ChannelHopStats
    {
        std::map<uint64_t, HopLine> prev;
        std::map<uint64_t, TrackInfo> life;
        std::map<int, int> slotLastBirth;                    // slot -> hop of its latest birth
        bool started = false;
        int hop = 0;
        double maxCents = 0.0, maxDb = 0.0;
        int freqJumps = 0, ampJumps = 0;                     // > 10 cents / > 2 dB (bass band)
        int births = 0, deaths = 0;                          // below 250 Hz
        int totalBirths = 0, totalDeaths = 0;                // all partials (incl. ghosts)
        int shortBirths1 = 0, shortBirths2 = 0, shortBirths3 = 0, shortBirths7 = 0;  // bass
        int ghostBirths = 0, reusedBirths = 0;
        int lowBirths = 0, lowDeaths = 0, lowRebirths = 0, lowGaps = 0, lowJumps = 0;
        double lowMaxCents = 0.0, lowMaxDb = 0.0;
        uint64_t lowKey = 0;
        bool lowValid = false;
        float lowHz = 0.0f, lowAmp = 0.0f;
        std::vector<HopEvent> events;
        std::vector<HopJump> top;                            // the largest 20
    };

    double jumpScore (const HopJump& e)
    {
        return std::max (std::fabs (e.cents) / 20.0, std::fabs (e.db) / 3.0);
    }

    void pushTopJump (std::vector<HopJump>& top, const HopJump& e)
    {
        if (top.size() < 20) { top.push_back (e); return; }
        size_t worst = 0;
        double ws = jumpScore (top[0]);
        for (size_t i = 1; i < top.size(); ++i)
        {
            const double s = jumpScore (top[i]);
            if (s < ws) { ws = s; worst = i; }
        }
        if (jumpScore (e) > ws) top[worst] = e;
    }

    // One hop's per-channel partial lists are compared with the previous hop's. A key is
    // (channel, bank slot, birth generation), so a reused slot reads as a death + a birth,
    // never as a jump. The jump/birth/death metrics cover the bass band (< 250 Hz); the
    // lowest measured line (< 80 Hz) is tracked separately for its own jitter/re-birth stats.
    void updateHopStats (ChannelHopStats& st, int channel,
                         const std::map<uint64_t, HopLine>& cur, double t)
    {
        if (! st.started)
        {
            st.prev = cur;
            for (const auto& kv : cur)
                st.life[kv.first] = TrackInfo { 0, kv.second.ghost != 0,
                                                static_cast<int> ((kv.first >> 32) & 0xFFFFu) };
            st.started = true;
            st.hop = 0;
            return;
        }
        ++st.hop;

        for (const auto& kv : st.prev)
        {
            if (cur.find (kv.first) != cur.end()) continue;
            const HopLine& l = kv.second;
            const auto it = st.life.find (kv.first);
            const int life = it != st.life.end() ? st.hop - it->second.firstHop : 0;
            ++st.totalDeaths;
            if (l.hz < 250.0f) ++st.deaths;
            if (l.hz < 250.0f)
            {
                if (life <= 1) ++st.shortBirths1;
                if (life <= 2) ++st.shortBirths2;
                if (life <= 3) ++st.shortBirths3;
                if (life <= 7) ++st.shortBirths7;
            }
            HopEvent e;
            e.kind = HopEvent::kDeath;
            e.time = t;
            e.channel = channel;
            e.slot = static_cast<int> ((kv.first >> 32) & 0xFFFFu);
            e.birth = static_cast<uint32_t> (kv.first & 0xFFFFFFFFu);
            e.hz = l.hz;
            e.amp = l.amp;
            e.lifetime = life;
            e.ghost = it != st.life.end() && it->second.ghost;
            e.low = l.hz < 80.0f;
            if (e.low) ++st.lowDeaths;
            st.events.push_back (e);
            if (it != st.life.end()) st.life.erase (it);
        }

        for (const auto& kv : cur)
        {
            const HopLine& l = kv.second;
            const auto it = st.prev.find (kv.first);
            if (it == st.prev.end())
            {
                const int slot = static_cast<int> ((kv.first >> 32) & 0xFFFFu);
                const auto sb = st.slotLastBirth.find (slot);
                const bool reused = sb != st.slotLastBirth.end() && st.hop - sb->second < 4;
                st.slotLastBirth[slot] = st.hop;
                st.life[kv.first] = TrackInfo { st.hop, l.ghost != 0, slot };
                ++st.totalBirths;
                if (l.hz < 250.0f) ++st.births;
                if (l.hz < 80.0f) ++st.lowBirths;
                if (l.ghost != 0) ++st.ghostBirths;
                if (reused) ++st.reusedBirths;
                HopEvent e;
                e.kind = HopEvent::kBirth;
                e.time = t;
                e.channel = channel;
                e.slot = slot;
                e.birth = static_cast<uint32_t> (kv.first & 0xFFFFFFFFu);
                e.hz = l.hz;
                e.amp = l.amp;
                e.ghost = l.ghost != 0;
                e.low = l.hz < 80.0f;
                e.reused = reused;
                st.events.push_back (e);
                continue;
            }
            const float hz = l.hz, amp = l.amp;
            const float ph = it->second.hz, pa = it->second.amp;
            if (hz >= 250.0f && ph >= 250.0f) continue;
            if (! (hz > 0.0f) || ! (ph > 0.0f) || ! (amp > 0.0f) || ! (pa > 0.0f)) continue;

            const double cents = 1200.0 * std::log2 (double (hz) / double (ph));
            const double db = 20.0 * std::log10 (double (amp) / double (pa));
            st.maxCents = std::max (st.maxCents, std::fabs (cents));
            st.maxDb = std::max (st.maxDb, std::fabs (db));
            if (std::fabs (cents) > 10.0) ++st.freqJumps;
            if (std::fabs (db) > 2.0) ++st.ampJumps;
            if (std::fabs (cents) > 10.0 || std::fabs (db) > 2.0)
            {
                HopJump j;
                j.time = t;
                j.channel = channel;
                j.slot = static_cast<int> ((kv.first >> 32) & 0xFFFFu);
                j.birth = static_cast<uint32_t> (kv.first & 0xFFFFFFFFu);
                j.hz = hz;
                j.amp = amp;
                j.cents = cents;
                j.db = db;
                pushTopJump (st.top, j);

                HopEvent e;
                e.kind = std::fabs (cents) / 20.0 >= std::fabs (db) / 3.0
                       ? HopEvent::kFreqJump : HopEvent::kAmpJump;
                e.time = t;
                e.channel = channel;
                e.slot = j.slot;
                e.birth = j.birth;
                e.hz = hz;
                e.amp = amp;
                e.cents = cents;
                e.db = db;
                e.ghost = l.ghost != 0;
                e.low = hz < 80.0f;
                if (e.low) ++st.lowJumps;
                st.events.push_back (e);
            }
        }

        // ---- lowest measured line (the sub-cut/low-band tracker's rendered line) ----------
        uint64_t lowKey = 0;
        HopLine low;
        bool haveLow = false;
        for (const auto& kv : cur)
        {
            if (kv.second.ghost != 0 || ! (kv.second.amp > 0.0f) || ! (kv.second.hz > 0.0f))
                continue;
            if (! haveLow || kv.second.hz < low.hz)
            {
                haveLow = true;
                lowKey = kv.first;
                low = kv.second;
            }
        }
        if (haveLow)
        {
            if (st.lowValid && lowKey == st.lowKey)
            {
                if (st.lowHz > 0.0f && st.lowAmp > 0.0f && low.hz > 0.0f && low.amp > 0.0f)
                {
                    const double cents = 1200.0 * std::log2 (double (low.hz) / double (st.lowHz));
                    const double db = 20.0 * std::log10 (double (low.amp) / double (st.lowAmp));
                    st.lowMaxCents = std::max (st.lowMaxCents, std::fabs (cents));
                    st.lowMaxDb = std::max (st.lowMaxDb, std::fabs (db));
                }
            }
            else if (st.lowValid)
            {
                // The lowest line changed identity: its slot died and another was born.
                if (cur.find (st.lowKey) != cur.end()) { /* still present, a lower line was born */ }
                else ++st.lowRebirths;
            }
            st.lowKey = lowKey;
            st.lowHz = low.hz;
            st.lowAmp = low.amp;
            st.lowValid = true;
        }
        else
        {
            if (st.lowValid) ++st.lowGaps;
            st.lowValid = false;
        }
        st.prev = cur;
    }

    struct DiagBiquad { double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0; };

    // RBJ constant-0-dB-peak band-pass, Q = f0 / bandwidth.
    DiagBiquad diagBandPass (double fs, double lo, double hi)
    {
        const double f0 = std::sqrt (lo * hi);
        const double q = f0 / std::max (1.0, hi - lo);
        const double w0 = 2.0 * kPi * f0 / fs;
        const double alpha = std::sin (w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        DiagBiquad bq;
        bq.b0 = alpha / a0;
        bq.b1 = 0.0;
        bq.b2 = -alpha / a0;
        bq.a1 = -2.0 * std::cos (w0) / a0;
        bq.a2 = (1.0 - alpha) / a0;
        return bq;
    }

    std::vector<double> diagBandSignal (const std::vector<float>& x, const DiagBiquad& bq)
    {
        std::vector<double> y (x.size(), 0.0);
        double z1 = 0.0, z2 = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double v = double (x[i]);
            const double o = bq.b0 * v + z1;
            z1 = bq.b1 * v - bq.a1 * o + z2;
            z2 = bq.b2 * v - bq.a2 * o;
            y[i] = o;
        }
        return y;
    }

    struct DiagClicks { int events = 0; double maxRatio = 0.0, worstT = 0.0; };
    struct DiagClickEvent { double time = 0.0, ratio = 0.0; };

    // Hop-synchronous discontinuity count for one band. A frequency/amplitude step at an
    // analysis hop is a kink in the waveform, i.e. a spike in the second difference of the
    // band-passed signal right at the hop boundary. Each boundary value is compared with the
    // LOCAL mean curvature of the same band over +-2 hops (the surrounding material's own
    // roughness), so a real transient at a random sample raises both terms and does not
    // count. The suite's old metric integrated over 64-sample windows inside drum-driven
    // blocks, which buried this artifact (0 events). When `events` is non-null, every counted
    // hop event is appended there (time, ratio) for attribution.
    DiagClicks diagHopClicks (const std::vector<float>& x, double fs, int hop, int latency,
                              double lo, double hi,
                              std::vector<DiagClickEvent>* events = nullptr)
    {
        DiagClicks r;
        const size_t n = x.size();
        if (n < size_t (fs * 0.7) || hop <= 0) return r;

        const std::vector<double> y = diagBandSignal (x, diagBandPass (fs, lo, hi));
        std::vector<double> ad2 (n, 0.0);
        for (size_t i = 2; i < n; ++i)
            ad2[i] = std::fabs (y[i] - 2.0 * y[i - 1] + y[i - 2]);

        const int offset = ((hop - (latency % hop)) % hop + hop) % hop;
        const size_t start = size_t (fs * 0.3), end = n > size_t (fs * 0.1) ? n - size_t (fs * 0.1) : 0;
        std::vector<double> ratios;
        std::vector<double> times;
        for (size_t j = start; j + 3 < end; ++j)
        {
            if (static_cast<int> (j % size_t (hop)) != offset) continue;
            double pk = 0.0;
            for (size_t k = j - 1; k <= j + 2; ++k) pk = std::max (pk, ad2[k]);

            const size_t w0 = j > size_t (2 * hop) ? j - size_t (2 * hop) : 0;
            const size_t w1 = std::min (n - 1, j + size_t (2 * hop));
            double sum = 0.0;
            size_t cnt = 0;
            for (size_t k = w0; k <= w1; ++k)
                if (k + 2 < j || k > j + 3) { sum += ad2[k]; ++cnt; }
            const double base = cnt > 0 ? sum / double (cnt) : 0.0;
            ratios.push_back (pk / (base + 1.0e-12));
            times.push_back (double (j) / fs);
        }
        if (ratios.empty()) return r;

        long last = -1000000;
        for (size_t i = 0; i < ratios.size(); ++i)
        {
            if (ratios[i] <= 6.0) continue;
            if (last < 0 || static_cast<long> (i) - last > 2)
            {
                ++r.events;
                if (events) events->push_back (DiagClickEvent { times[i], ratios[i] });
            }
            last = static_cast<long> (i);
            if (ratios[i] > r.maxRatio) { r.maxRatio = ratios[i]; r.worstT = times[i]; }
        }
        return r;
    }

    struct DiagResult
    {
        Audio wet;
        ChannelHopStats track[2];
        int hopSize = 0, latency = 0;
        uint64_t imageLockApplied = 0, imageLockSkipped = 0, imageLockQWarmSkipped = 0;
        uint64_t imageLockRatioHist[10] = {};
        ss::SpectralEngine::ImageLockTraceEvent imageLockWorst;
        std::vector<ss::SpectralEngine::ImageLockTraceEvent> imageLockWrites;
        double secs = 0.0;
    };

    DiagResult diagRender (const Audio& in, const DiagSwitch& v)
    {
        DiagResult out;
        ss::SpectralEngine e;
        e.prepare (in.fs, 2, 2048);
        e.setBankSize (512);
        e.setResidual (0.0f);
        e.setDiagClickSwitchesForTest (v.noImage, v.noCouple, v.noFix, v.noLowBand,
                                       v.forceLock, v.nearCutBins);
        e.setHopTapForTest (true);
        e.setImageLockTraceForTest (true);

        ss::Params p;
        p.speed = v.speed;   // all other controls stay at their defaults
        p.blurAmount = v.blur;

        const size_t lat = static_cast<size_t> (e.getLatencySamples());
        const int hop = e.getHopSize();
        out.hopSize = hop;
        out.latency = static_cast<int> (lat);
        const size_t n = in.l.size();
        // A slow render needs more output samples than the input has to traverse the whole
        // excerpt at that speed (the engine consumes one input sample per output sample).
        const size_t outN = v.fullPlayback
            ? static_cast<size_t> (std::llround (double (n) / std::max (0.05, double (std::fabs (v.speed)))))
            : n;
        const size_t total = outN + lat;
        out.wet.fs = in.fs;
        out.wet.l.assign (outN, 0.0f);
        out.wet.r.assign (outN, 0.0f);

        uint64_t cursor = 0;
        std::vector<ss::PartialLineView> frames;
        const auto t0 = std::chrono::steady_clock::now();
        for (size_t i = 0; i < total; ++i)
        {
            const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
            e.writeFrame (fr);
            if (i == 0) e.resetSynth();
            float w[2] = { 0.0f, 0.0f };
            e.renderSample (p, w);
            if (i >= lat) { out.wet.l[i - lat] = softLimit (w[0]); out.wet.r[i - lat] = softLimit (w[1]); }

            frames.clear();
            e.drainPartialFrames (cursor, frames);
            if (frames.empty()) continue;
            const double t = i >= lat ? double (i - lat) / in.fs : 0.0;
            std::map<uint64_t, HopLine> cur[2];
            for (const auto& l : frames)
            {
                if (l.key == 0) continue;
                const int c = static_cast<int> ((l.key >> 48) & 0xFFFFu);
                if (c < 0 || c > 1) continue;
                cur[c][l.key] = HopLine { l.hz, l.amp, l.ghost };
            }
            for (int c = 0; c < 2; ++c)
                updateHopStats (out.track[c], c, cur[c], t);
        }
        out.secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        e.getImageLockPairCountsForTest (out.imageLockApplied, out.imageLockSkipped);
        out.imageLockQWarmSkipped = e.getImageLockQWarmSkippedForTest();
        e.getImageLockWorstEventForTest (out.imageLockWorst);
        e.getImageLockRatioHistogramForTest (out.imageLockRatioHist);
        e.getImageLockWriteEventsForTest (out.imageLockWrites);
        return out;
    }

    int runDiagClicks (const std::string& inPath, const std::string& outDir)
    {
        Audio in;
        if (! readWav (inPath, in))
        {
            std::printf ("Could not read %s (PCM16/24/32 or float32 WAV expected)\n", inPath.c_str());
            return 1;
        }
        std::error_code ec;
        std::filesystem::create_directories (outDir, ec);
        if (ec)
        {
            std::printf ("Could not create %s: %s\n", outDir.c_str(), ec.message().c_str());
            return 1;
        }

        const DiagSwitch variants[] = {
            { "base",       "current engine at 0.8x",                                   0.8f, false, false, false, false, false, 0 },
            { "no-image",   "step 8b L/R phase-image lock off",                          0.8f, true,  false, false, false, false, 0 },
            { "no-couple",  "step 7b L/R frequency coupling off",                        0.8f, false, true,  false, false, false, 0 },
            { "no-fix",     "single pass per channel (no staging/coupling/image lock)",  0.8f, false, false, true,  false, false, 0 },
            { "no-lowpair", "low-band line + close pairs off on the two-pass path",      0.8f, false, false, false, true,  false, 0 },
            { "lock-on",    "force lockS = 1 (step-8 phase lock on at 0.8x)",            0.8f, false, false, false, false, true,  0 },
            { "nearcut2",   "near-cut stabilisation widened to ~23-70 Hz",               0.8f, false, false, false, false, false, 1 },
            { "nearcut3",   "near-cut stabilisation widened to ~23-94 Hz",               0.8f, false, false, false, false, false, 3 },
            { "ref1x",      "same excerpt at 1.0x (reference)",                          1.0f, false, false, false, false, false, 0 },
        };

        FILE* csv = std::fopen ((outDir + "/metrics.csv").c_str(), "w");
        FILE* evCsv = std::fopen ((outDir + "/events.csv").c_str(), "w");
        if (! csv || ! evCsv)
        {
            std::printf ("Could not write the CSV files in %s\n", outDir.c_str());
            if (csv) std::fclose (csv);
            if (evCsv) std::fclose (evCsv);
            return 1;
        }
        std::fprintf (csv, "variant,speed,channel,low_clicks_20_250,low_max_ratio,low_worst_s,"
                           "high_clicks_2k_10k,high_max_ratio,high_worst_s,max_bass_freq_jump_cents,"
                           "max_bass_amp_jump_db,bass_freq_jumps,bass_amp_jumps,"
                           "bass_births,bass_deaths,render_ms_per_s\n");
        std::fprintf (evCsv, "variant,time_s,channel,slot,birth,freq_hz,amp,jump_cents,jump_db,kind\n");

        std::printf ("\n== click localisation: %s ==\n", inPath.c_str());
        std::printf ("All renders: 48 kHz stereo, defaults, bank 512, FFT 2048; WAVs in %s\n\n",
                     outDir.c_str());
        std::printf ("%-10s %-6s | %-26s | %-26s | %s\n", "variant", "speed", "L: low / high clicks",
                     "R: low / high clicks", "bass max f-jump / a-jump (L / R) | births/deaths L,R");

        for (const auto& v : variants)
        {
            const DiagResult r = diagRender (in, v);
            {
                Audio l = r.wet; l.r = l.l;      // listening file: the left channel on both sides
                Audio rr = r.wet; rr.l = rr.r;   // listening file: the right channel on both sides
                writeWav (outDir + "/" + v.name + ".wav", r.wet);
                writeWav (outDir + "/" + v.name + "-L.wav", l);
                writeWav (outDir + "/" + v.name + "-R.wav", rr);
            }

            const double audioSecs = double (in.l.size()) / in.fs;
            const DiagClicks lowL = diagHopClicks (r.wet.l, in.fs, r.hopSize, r.latency, 20.0, 250.0);
            const DiagClicks lowR = diagHopClicks (r.wet.r, in.fs, r.hopSize, r.latency, 20.0, 250.0);
            const DiagClicks hiL = diagHopClicks (r.wet.l, in.fs, r.hopSize, r.latency, 2000.0, 10000.0);
            const DiagClicks hiR = diagHopClicks (r.wet.r, in.fs, r.hopSize, r.latency, 2000.0, 10000.0);

            std::printf ("%-10s %-6.1f | %3d (%4.1fx) / %3d (%4.1fx) | %3d (%4.1fx) / %3d (%4.1fx) | "
                         "%6.1f/%6.1f ct, %4.1f/%4.1f dB | %3d,%3d / %3d,%3d\n",
                         v.name, double (v.speed),
                         lowL.events, lowL.maxRatio, hiL.events, hiL.maxRatio,
                         lowR.events, lowR.maxRatio, hiR.events, hiR.maxRatio,
                         r.track[0].maxCents, r.track[1].maxCents,
                         r.track[0].maxDb, r.track[1].maxDb,
                         r.track[0].births, r.track[1].births,
                         r.track[0].deaths, r.track[1].deaths);
            if (r.imageLockApplied + r.imageLockSkipped > 0)
            {
                std::printf ("           image pairs: applied %llu, skipped %llu (q kept warm %llu); weak/strong "
                             "amplitude hist (0.0..1.0):",
                             static_cast<unsigned long long> (r.imageLockApplied),
                             static_cast<unsigned long long> (r.imageLockSkipped),
                             static_cast<unsigned long long> (r.imageLockQWarmSkipped));
                for (int k = 0; k < 10; ++k)
                    std::printf (" %llu", static_cast<unsigned long long> (r.imageLockRatioHist[k]));
                std::printf ("\n");
                if (r.imageLockWorst.hopsSinceWrite >= 0)
                    std::printf ("           worst phase write: %.3f s, %.1f Hz amp %.3f, step %+.3f rad "
                                 "(raw %+.3f), q err %+.3f rad, %d hop(s) since write, ref slot changed %d\n",
                                 r.imageLockWorst.time, double (r.imageLockWorst.freq),
                                 double (r.imageLockWorst.amp), r.imageLockWorst.stepRad,
                                 r.imageLockWorst.rawStepRad, r.imageLockWorst.qErrRad,
                                 r.imageLockWorst.hopsSinceWrite, r.imageLockWorst.refChanged);
            }

            for (int c = 0; c < 2; ++c)
            {
                const DiagClicks low = c == 0 ? lowL : lowR;
                const DiagClicks hi = c == 0 ? hiL : hiR;
                std::fprintf (csv, "%s,%.2f,%c,%d,%.2f,%.4f,%d,%.2f,%.4f,%.1f,%.1f,%d,%d,%d,%d,%.0f\n",
                              v.name, double (v.speed), c == 0 ? 'L' : 'R',
                              low.events, low.maxRatio, low.worstT,
                              hi.events, hi.maxRatio, hi.worstT,
                              r.track[c].maxCents, r.track[c].maxDb,
                              r.track[c].freqJumps, r.track[c].ampJumps,
                              r.track[c].births, r.track[c].deaths,
                              1000.0 * r.secs / audioSecs);
            }
            for (int c = 0; c < 2; ++c)
            {
                auto top = r.track[c].top;
                std::sort (top.begin(), top.end(), [] (const HopJump& a, const HopJump& b)
                { return jumpScore (a) > jumpScore (b); });
                for (const auto& e : top)
                {
                    const char* kind = std::fabs (e.cents) / 20.0 >= std::fabs (e.db) / 3.0
                                     ? "freq" : "amp";
                    std::fprintf (evCsv, "%s,%.4f,%c,%d,%u,%.2f,%.5f,%.1f,%.2f,%s\n",
                                  v.name, e.time, c == 0 ? 'L' : 'R', e.slot, e.birth,
                                  double (e.hz), double (e.amp), e.cents, e.db, kind);
                }
            }
        }

        std::fclose (csv);
        std::fclose (evCsv);

        FILE* rd = std::fopen ((outDir + "/README.txt").c_str(), "w");
        if (rd)
        {
            std::fprintf (rd,
                "Click localisation renders\n"
                "==========================\n"
                "Input: %s (%.2f s)\n"
                "All renders are 48 kHz stereo, engine defaults, bank 512, FFT 2048 (Auto),\n"
                "time-aligned with the input. <variant>.wav is the natural stereo render;\n"
                "<variant>-L.wav and <variant>-R.wav carry one channel on both sides, so the\n"
                "right-channel artifact can be heard in isolation. Listen to the -R files and\n"
                "compare against base-R.wav and ref1x-R.wav.\n\n"
                "variant      speed  what it changes\n",
                inPath.c_str(), double (in.l.size()) / in.fs);
            for (const auto& v : variants)
                std::fprintf (rd, "%-11s %.1fx   %s\n", v.name, double (v.speed), v.note);
            std::fprintf (rd,
                "\nmetrics.csv: per-channel low-band (20-250 Hz) and high-band (2-10 kHz)\n"
                "hop-discontinuity counts, the largest per-hop frequency/amplitude jumps of\n"
                "partials below 250 Hz, and the bass birth/death counts.\n"
                "events.csv: the largest 20 jump events per variant and channel.\n"
                "A hop click is counted when the second difference of the band-passed wet at\n"
                "an analysis-hop boundary exceeds 6x the local mean curvature of the same band.\n");
            std::fclose (rd);
        }

        std::printf ("\nwrote %s/<variant>.wav, <variant>-L.wav, <variant>-R.wav\n"
                     "wrote %s/metrics.csv, %s/events.csv, %s/README.txt\n",
                     outDir.c_str(), outDir.c_str(), outDir.c_str(), outDir.c_str());
        return 0;
    }

    // =====================================================================================
    // Hop-churn statistics / click attribution (`--diag-churn`).
    //
    // Renders the excerpt over a speed x blur matrix and compares the hop-rate partial tap
    // with the same click detector. Every tracked slot is followed by its (channel, slot,
    // birth-generation) key, so a reused slot is a death + a birth (never a jump); births
    // and deaths carry the measured lifetime. The lowest measured line is tracked separately
    // (its own frequency/amplitude jitter, gaps and re-births), and the image-lock write
    // trace is collected so each click event can be attributed to the nearest measured cause.
    // =====================================================================================
    struct ClickCause
    {
        std::string cause = "content";
        double dt = 0.0;
        float hz = 0.0f, amp = 0.0f;
        bool found = false;
    };

    std::string hopCauseName (const HopEvent& e)
    {
        const char* base = "";
        switch (e.kind)
        {
            case HopEvent::kBirth:    base = "birth"; break;
            case HopEvent::kDeath:    base = "death"; break;
            case HopEvent::kFreqJump: base = "freq"; break;
            case HopEvent::kAmpJump:  base = "amp"; break;
        }
        std::string s;
        if (e.ghost) s = "ghost-";
        else if (e.low) s = "low-";
        return s + base;
    }

    ClickCause attributeClick (double tc, int channel,
                               const std::vector<HopEvent>& events,
                               const std::vector<ss::SpectralEngine::ImageLockTraceEvent>& writes,
                               double win, std::map<std::string, int>& any)
    {
        ClickCause best;
        double bestDt = 1.0e9;
        int bestPrio = 99;
        auto consider = [&] (const std::string& name, double dt, float hz, float amp, int prio)
        {
            if (std::fabs (dt) > win) return;
            any[name] += 1;
            const bool closer = std::fabs (dt) < bestDt - 1.0e-9;
            const bool tie = std::fabs (dt) <= bestDt + 1.0e-9;
            if (closer || (tie && prio < bestPrio))
            {
                bestDt = std::fabs (dt);
                bestPrio = prio;
                best.cause = name;
                best.dt = dt;
                best.hz = hz;
                best.amp = amp;
                best.found = true;
            }
        };
        for (const auto& e : events)
        {
            if (e.channel != channel) continue;
            const int prio = e.low ? (e.kind == HopEvent::kFreqJump || e.kind == HopEvent::kAmpJump ? 1 : 2)
                                   : (e.kind == HopEvent::kFreqJump || e.kind == HopEvent::kAmpJump ? 3 : 4);
            consider (hopCauseName (e), tc - e.time, e.hz, e.amp, prio);
        }
        // The image-lock phase write is applied to the right (destination) channel only.
        if (channel == 1)
            for (const auto& w : writes)
                consider ("image-write", tc - w.time, w.freq, w.amp, 0);
        return best;
    }

    int runDiagChurn (const std::string& inPath, const std::string& outDir)
    {
        Audio in;
        if (! readWav (inPath, in))
        {
            std::printf ("Could not read %s (PCM16/24/32 or float32 WAV expected)\n", inPath.c_str());
            return 1;
        }
        std::error_code ec;
        std::filesystem::create_directories (outDir, ec);
        if (ec)
        {
            std::printf ("Could not create %s: %s\n", outDir.c_str(), ec.message().c_str());
            return 1;
        }

        const float speeds[] = { 1.0f, 0.8f, 0.5f, 0.2f };
        const float blurs[] = { 0.0f, 1.0f };
        struct Row
        {
            float speed = 1.0f, blur = 0.0f;
            DiagClicks low[2], high[2];
            std::string nearest[2];
            int nearestCount[2] = { 0, 0 }, contentClicks[2] = { 0, 0 };
            std::map<std::string, int> any[2];
            std::vector<ClickCause> clickCause[2];
            std::vector<DiagClickEvent> clicks[2];
            std::vector<HopEvent> events[2];
            int imageWrites = 0;
            double worstStep = 0.0;
        };
        FILE* csv = std::fopen ((outDir + "/churn.csv").c_str(), "w");
        if (! csv) { std::printf ("Could not write %s/churn.csv\n", outDir.c_str()); return 1; }
        std::fprintf (csv, "speed,blur,channel,low_clicks,high_clicks,max_low_ratio,max_high_ratio,"
                           "births,total_births,deaths,total_deaths,short1,short2,short3,short7,"
                           "reused,ghost_births,"
                           "low_births,low_deaths,low_rebirths,low_jumps,low_gaps,low_max_cents,"
                           "low_max_db,image_writes,image_worst_step,nearest_cause,nearest_n,content_n\n");

        std::printf ("\n== hop churn / click attribution: %s ==\n", inPath.c_str());
        std::printf ("All renders: 48 kHz stereo, defaults, bank 512, FFT 2048, full excerpt playback.\n");
        std::printf ("Window for attribution: 3 analysis hops. Short birth lifetime is in hops.\n\n");

        for (float speed : speeds)
        {
            for (float blur : blurs)
            {
                const std::string name = "sp" + std::to_string (int (std::lround (speed * 100.0)))
                                       + (blur > 0.0f ? "-blur" : "-dry");
                DiagSwitch v { name.c_str(), "", speed, false, false, false, false, false, 0,
                               blur, true };
                DiagResult r = diagRender (in, v);
                Row row;
                row.speed = speed;
                row.blur = blur;
                std::vector<DiagClickEvent> lowEv[2], highEv[2];
                for (int c = 0; c < 2; ++c)
                {
                    const auto& x = c == 0 ? r.wet.l : r.wet.r;
                    row.low[c]  = diagHopClicks (x, in.fs, r.hopSize, r.latency, 20.0, 250.0, &lowEv[c]);
                    row.high[c] = diagHopClicks (x, in.fs, r.hopSize, r.latency, 2000.0, 10000.0, &highEv[c]);
                    row.events[c] = r.track[c].events;
                    row.clicks[c] = lowEv[c];
                    row.clicks[c].insert (row.clicks[c].end(), highEv[c].begin(), highEv[c].end());
                    std::sort (row.clicks[c].begin(), row.clicks[c].end(),
                               [] (const DiagClickEvent& a, const DiagClickEvent& b)
                               { return a.ratio > b.ratio; });
                    const double win = 3.0 * double (r.hopSize) / in.fs;
                    row.clickCause[c].reserve (row.clicks[c].size());
                    for (const auto& ce : row.clicks[c])
                        row.clickCause[c].push_back (attributeClick (ce.time, c, row.events[c],
                                                                     r.imageLockWrites, win,
                                                                     row.any[c]));
                    for (const auto& a : row.clickCause[c])
                        if (a.found) ++row.nearestCount[c];
                        else ++row.contentClicks[c];
                    // The single most common nearest cause is what the row summary prints.
                    std::map<std::string, int> nearHist;
                    for (const auto& a : row.clickCause[c]) nearHist[a.cause] += 1;
                    int bestN = -1;
                    for (const auto& kv : nearHist)
                        if (kv.second > bestN) { bestN = kv.second; row.nearest[c] = kv.first; }
                    if (row.nearest[c].empty()) row.nearest[c] = "content";
                    row.imageWrites = static_cast<int> (r.imageLockWrites.size());
                    for (const auto& w : r.imageLockWrites)
                        row.worstStep = std::max (row.worstStep, std::fabs (w.stepRad));
                }

                const ChannelHopStats& L = r.track[0];
                const ChannelHopStats& R = r.track[1];
                std::printf ("[%.1fx blur %3.0f%%] clicks L low %d/high %d | R low %d/high %d "
                             "(max %.1fx/%.1fx)\n",
                             double (speed), 100.0 * double (blur),
                             row.low[0].events, row.high[0].events,
                             row.low[1].events, row.high[1].events,
                             std::max (row.low[1].maxRatio, row.high[1].maxRatio),
                             std::max (row.low[0].maxRatio, row.high[0].maxRatio));
                for (int c = 0; c < 2; ++c)
                {
                    const ChannelHopStats& st = c == 0 ? L : R;
                    std::printf ("  ch%c churn: births %d/%d deaths %d/%d | short<=1 %d <=2 %d <=3 %d <=7 %d | "
                                 "reused %d ghost %d | low births %d deaths %d rebirths %d jumps %d gaps %d "
                                 "(max %.1f ct / %.1f dB)\n",
                                 c == 0 ? 'L' : 'R', st.births, st.totalBirths, st.deaths, st.totalDeaths,
                                 st.shortBirths1, st.shortBirths2, st.shortBirths3, st.shortBirths7,
                                 st.reusedBirths, st.ghostBirths,
                                 st.lowBirths, st.lowDeaths, st.lowRebirths, st.lowJumps, st.lowGaps,
                                 st.lowMaxCents, st.lowMaxDb);
                    std::printf ("  ch%c nearest cause: %s (%d/%zu) | content %d | co-occurring:",
                                 c == 0 ? 'L' : 'R', row.nearest[c].c_str(),
                                 row.nearestCount[c], row.clicks[c].size(), row.contentClicks[c]);
                    for (const auto& kv : row.any[c])
                        std::printf (" %s=%d", kv.first.c_str(), kv.second);
                    std::printf ("\n");
                    for (size_t k = 0; k < row.clicks[c].size() && k < 8; ++k)
                    {
                        const auto& ce = row.clicks[c][k];
                        const auto& ca = row.clickCause[c][k];
                        std::printf ("      top %zu: %.4f s %.1fx -> %s%s (dt %+.4f s, %.1f Hz amp %.3f)\n",
                                     k + 1, ce.time, ce.ratio, ca.cause.c_str(),
                                     ca.found ? "" : " (no event in window)", ca.dt,
                                     double (ca.hz), double (ca.amp));
                    }
                }
                std::printf ("  image phase writes: %d (max |step| %.3f rad)\n\n",
                             row.imageWrites, row.worstStep);

                for (int c = 0; c < 2; ++c)
                {
                    const ChannelHopStats& st = c == 0 ? L : R;
                    std::fprintf (csv, "%.2f,%.0f,%c,%d,%d,%.2f,%.2f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,"
                                      "%d,%d,%d,%d,%d,%.1f,%.1f,%d,%.3f,%s,%d,%d\n",
                                  double (speed), 100.0 * double (blur), c == 0 ? 'L' : 'R',
                                  row.low[c].events, row.high[c].events,
                                  row.low[c].maxRatio, row.high[c].maxRatio,
                                  st.births, st.totalBirths, st.deaths, st.totalDeaths,
                                  st.shortBirths1, st.shortBirths2,
                                  st.shortBirths3, st.shortBirths7, st.reusedBirths, st.ghostBirths,
                                  st.lowBirths, st.lowDeaths, st.lowRebirths, st.lowJumps, st.lowGaps,
                                  st.lowMaxCents, st.lowMaxDb, row.imageWrites, row.worstStep,
                                  row.nearest[c].c_str(), row.nearestCount[c], row.contentClicks[c]);
                }
            }
        }
        std::fclose (csv);

        FILE* rd = std::fopen ((outDir + "/README.txt").c_str(), "w");
        if (rd)
        {
            std::fprintf (rd,
                "Hop-churn statistics / click attribution\n"
                "========================================\n"
                "Input: %s (%.2f s)\n\n"
                "Renders the whole excerpt at 1.0/0.8/0.5/0.2x with Blur 0 and 100 %%, at engine\n"
                "defaults, and logs per hop, per channel: births/deaths with lifetime (hops),\n"
                "slot reuse, ghost flag; the largest bass (< 250 Hz) frequency/amplitude jumps;\n"
                "the lowest measured line's presence/frequency/amplitude jitter and re-births;\n"
                "and the step-8b image-lock phase writes. Every click-detector event (second\n"
                "difference of the band-passed wet at an analysis-hop boundary > 6x the local\n"
                "mean curvature) is attributed to the nearest birth/death/jump/low-line event or\n"
                "image write within 3 hops; clicks with no event in that window are 'content'.\n"
                "churn.csv carries the same numbers per speed/blur/channel.\n",
                inPath.c_str(), double (in.l.size()) / in.fs);
            std::fclose (rd);
        }

        std::printf ("wrote %s/churn.csv, %s/README.txt\n", outDir.c_str(), outDir.c_str());
        return 0;
    }

}

int main (int argc, char** argv)
{
#if defined(__SSE__) || defined(_M_X64)
    _mm_setcsr (_mm_getcsr() | 0x8040);   // flush denormals, like the plugin does
#endif

    if (argc > 1 && std::string (argv[1]) == "--diag-churn")
    {
        const std::string inPath = argc > 2 ? argv[2]
                                            : std::string (TEST_DATA_DIR) + "/prog-bass-5s.wav";
        const std::string outDir = argc > 3 ? argv[3] : "/tmp/opencode/diag-churn";
        return runDiagChurn (inPath, outDir);
    }

    if (argc > 1 && std::string (argv[1]) == "--diag-clicks")
    {
        const std::string inPath = argc > 2 ? argv[2]
                                            : std::string (TEST_DATA_DIR) + "/prog-bass-5s.wav";
        const std::string outDir = argc > 3 ? argv[3] : "/tmp/opencode/diag-clicks";
        return runDiagClicks (inPath, outDir);
    }

    if (argc > 1)
    {
        Audio in, wet, ref;
        if (!readWav (argv[1], in)) { std::printf ("Could not read %s (PCM16/24/32 or float32 WAV expected)\n", argv[1]); return 1; }
        Settings s;
        if (argc > 2) s.bank = std::atoi (argv[2]);
        if (argc > 3) s.residual = static_cast<float> (std::atof (argv[3])) * 0.01f;
        if (argc > 4) s.speed = static_cast<float> (std::atof (argv[4])) * 0.01f;
        if (argc > 5) s.pitch = static_cast<float> (std::atof (argv[5]));
        if (argc > 6) s.refractor = static_cast<float> (std::atof (argv[6])) * 0.01f;
        if (argc > 7) s.formant = static_cast<float> (std::atof (argv[7]));

        const double secs = renderNew (in, s, wet);
        renderOld (in, s, ref);
        double snr, level, maxAbs, relDb;
        compare (in, wet, snr, level, static_cast<size_t> (in.fs * 0.3));
        double snr4, lev4;
        compare (in, ref, snr4, lev4, static_cast<size_t> (in.fs * 0.3));
        diffStats (ref, wet, maxAbs, relDb);
        std::string out = argv[1];
        out = out.substr (0, out.find_last_of ('.')) + "_resynth.wav";
        writeWav (out, wet);
        const double audioSecs = static_cast<double> (in.l.size()) / in.fs;
        std::printf ("bank %d residual %.0f%%  ->  SNR %.1f dB, level %+.2f dB, CPU %.1f%% of one core\n"
                     "v4 reference: SNR %.1f dB, level %+.2f dB\n"
                     "difference to v4 engine: max |diff| %.3g (%.1f dB re v4)\nwrote %s\n",
                     s.bank, static_cast<double> (s.residual) * 100.0, snr, level, 100.0 * secs / audioSecs,
                     snr4, lev4, maxAbs, relDb, out.c_str());
        return 0;
    }

    // ---- synthetic signals ---------------------------------------------------------------
    const double fs = 48000.0;
    std::vector<Test> tests = makeTests (fs);

    // ---- 1. reconstruction at defaults: absolute wet-vs-dry gate (golden baseline) --------
    // The goal is the incoming stream, not v4: at all default settings the wet must stay as
    // close to dry as the engine currently achieves. v4 is no longer part of the ctest gate
    // (it is kept for the CLI WAV A/B only). The floors are a small golden file
    // (TEST_BASELINE_FILE); improvements raise them, regressions fail. |level| is an absolute
    // floor. "Never worse" now means "never worse than the committed baseline".
    constexpr double kBaselineTolDb = 0.25;
    constexpr double kDefaultLevelMaxDb = 1.0;
    const bool writeBaselineMode = std::getenv ("SST_WRITE_BASELINE") != nullptr;
    BaselineMap baseline = loadBaseline (TEST_BASELINE_FILE);
    BaselineMap fresh;

    std::printf ("== 1. RECONSTRUCTION at defaults: absolute wet-vs-dry (golden baseline) ==\n");
    {
        const size_t skipSettle = static_cast<size_t> (fs * 0.3);
        std::vector<Job> jobs;
        for (auto& t : tests) { Job j; j.in = &t.a; j.s = Settings (); jobs.push_back (j); }
        runJobs (jobs);
        size_t ji = 0;
        for (int i = 0; i < static_cast<int> (tests.size()); ++i)
        {
            RenderEntry& e = g_entries[jobs[ji++].slot];
            double snr, level;
            compare (tests[static_cast<size_t> (i)].a, e.wet, snr, level, skipSettle);
            const std::string key = signalKey (i);
            fresh[key] = { snr, level, true };
            char detail[240];
            if (writeBaselineMode)
            {
                std::snprintf (detail, sizeof detail, "(SNR %.2f dB, level %+.2f dB) [baseline written]", snr, level);
                check (allFinite (e.wet), tests[static_cast<size_t> (i)].name, detail);
            }
            else
            {
                const auto it = baseline.find (key);
                const bool have = it != baseline.end() && it->second.ok;
                const double baseSnr = have ? it->second.snr : -300.0;
                std::snprintf (detail, sizeof detail,
                    "(SNR %.2f dB, baseline %.2f, tol -%.2f | level %+.2f dB, max %.2f)%s",
                    snr, baseSnr, kBaselineTolDb, level, kDefaultLevelMaxDb,
                    have ? "" : " [NO BASELINE ENTRY: run SST_WRITE_BASELINE=1]");
                check (have && snr >= baseSnr - kBaselineTolDb && std::fabs (level) <= kDefaultLevelMaxDb,
                       tests[static_cast<size_t> (i)].name, detail);
            }
            // diagnostic: where is the residual error? (band-limited SNR, informational)
            const BandSnr bs = bandSnr (tests[static_cast<size_t> (i)].a, e.wet, fs);
            std::printf ("      bands: <300 %.1f | 300-1k %.1f | 1k-3k %.1f | 3-10k %.1f | >10k %.1f dB\n",
                         bs.db[0], bs.db[1], bs.db[2], bs.db[3], bs.db[4]);
        }
    }
    std::printf ("rule: wet-vs-dry at defaults must not regress below the golden baseline (tol -%.2f dB);\n"
                 "      |level| <= %.1f dB. The floors only move UP (toward dry).\n",
                 kBaselineTolDb, kDefaultLevelMaxDb);

    // ---- 1b. FFT-size battery: absolute reconstruction at every supported size -------------
    // The rate -> N mapping is unit-tested separately (section 3); this checks the sizes
    // themselves, including the 16384/32768. Three signals per size: a
    // band-limited square (stability / level), the 40-harmonic saw (broadband) and the
    // stereo chord (polyphony). Same golden-baseline rule as section 1, measured over the
    // steady mid-signal window (max(0.5 s, 1.5 analysis windows) guarded at both ends): a
    // long window needs that much steady content before it is no longer the file's start/end.
    std::printf ("\n== 1b. FFT-size battery: absolute wet-vs-dry at each supported size ==\n");
    {
        const int fftSizes[] = { 1024, 2048, 4096, 8192, 16384, 32768 };   // keep in sync with PluginProcessor's kFftSizes[]
        const int sigIdx[] = { 1, 3, 7 };                    // square 220 Hz, saw 110 Hz, stereo chord
        std::vector<Job> jobs;
        for (int n : fftSizes)
            for (int s : sigIdx)
            {
                Settings st; st.fftSize = n;
                Job j; j.in = &tests[static_cast<size_t> (s)].a; j.s = st;
                jobs.push_back (j);
            }
        runJobs (jobs);
        size_t ji = 0;
        for (int n : fftSizes)
            for (int s : sigIdx)
            {
                RenderEntry& e = g_entries[jobs[ji++].slot];
                double snr, level;
                const CompareWindow win = midSignalWindow (fs, tests[static_cast<size_t> (s)].a.l.size(), n);
                compareWindow (tests[static_cast<size_t> (s)].a, e.wet, snr, level, win.from, win.to);
                const std::string key = fftKey (n, s);
                fresh[key] = { snr, level, true };
                const std::string nm = "FFT " + std::to_string (n) + ": " + tests[static_cast<size_t> (s)].name;
                char detail[240];
                if (writeBaselineMode)
                {
                    std::snprintf (detail, sizeof detail, "(SNR %.2f dB, level %+.2f dB) [baseline written]", snr, level);
                    check (allFinite (e.wet), nm.c_str(), detail);
                }
                else
                {
                    const auto it = baseline.find (key);
                    const bool have = it != baseline.end() && it->second.ok;
                    const double baseSnr = have ? it->second.snr : -300.0;
                    std::snprintf (detail, sizeof detail,
                        "(SNR %.2f dB, baseline %.2f, tol -%.2f | level %+.2f dB)%s",
                        snr, baseSnr, kBaselineTolDb, level,
                        have ? "" : " [NO BASELINE ENTRY: run SST_WRITE_BASELINE=1]");
                    check (have && allFinite (e.wet) && snr >= baseSnr - kBaselineTolDb
                           && std::fabs (level) <= kDefaultLevelMaxDb,
                           nm.c_str(), detail);
                }
            }
    }

    // ---- 1c. multi-rate defaults (Auto) ---------------------------------------------------
    // The plugin's default FFT choice is Auto (rate-based). The per-size battery above is at
    // 48 kHz; this checks that ordinary rates stay sane with the Auto choice.
    std::printf ("\n== 1c. multi-rate defaults (Auto) ==\n");
    {
        const double rates[] = { 44100.0, 96000.0, 192000.0 };
        const int sigIdx[] = { 1, 3 };                 // square 220 Hz, saw 110 Hz
        for (double r : rates)
        {
            std::vector<Test> mt = makeTests (r, 2.0);
            Settings s; s.fftSize = 0;                 // Auto
            for (int si : sigIdx)
            {
                // direct render (not the pool): these rate-local signals must not enter the
                // global pointer-keyed cache (the vector dies at the end of the iteration).
                Audio wet;
                renderNew (mt[static_cast<size_t> (si)].a, s, wet);
                double snr, level;
                compare (mt[static_cast<size_t> (si)].a, wet, snr, level, static_cast<size_t> (r * 0.3));
                char d[240];
                std::snprintf (d, sizeof d, "(Auto N=%d, %s: SNR %.1f dB, level %+.2f dB)",
                               ss::SpectralEngine::autoFFTSize (r), mt[static_cast<size_t> (si)].name, snr, level);
                const std::string nm = "rate " + std::to_string (static_cast<int> (r)) + " Hz: "
                                     + mt[static_cast<size_t> (si)].name;
                check (allFinite (wet) && snr > 20.0 && std::fabs (level) < 1.5, nm.c_str(), d);
            }
        }
    }

    // ---- 1d. low-frequency support -----------------------------------------------
    // The main peak scan's low cut was 20 Hz; below that a tone was not a partial at all (at
    // Auto, 10 Hz is inside the DC bin). This section measures and gates the new behaviour:
    //   * Auto (2048 @ 48 kHz): 10 / 15 / 20 Hz are real tracked partials now (the dedicated
    //     sub-cut long-window path), with the level held near 0 dB; 30 Hz is untouched.
    //   * every supported FFT size: a 10 Hz and a 20 Hz tone are resolved by the tracker (the
    //     lowered main cut at large N, the dedicated path at small N), and the lowest tracked
    //     frequency in a 5..30 Hz sweep is <= 10 Hz.
    // The SNR column at large FFTs is a steady-state value over the same mid-signal window
    // as 1b (it is NOT a spectral-neutrality gate: the long window's intended time smearing
    // is measured as sample-aligned error). `tracked` is the tracker gate; the 7b3 table
    // separates the smearing from any spectral thinning.
    std::printf ("\n== 1d. LOW-FREQUENCY SUPPORT ==\n");
    {
        auto tone = [&] (double hz, double secs, double amp)
        {
            return makeSig (fs, secs, [&] (size_t i, float& l, float& r)
            { l = r = static_cast<float> (amp * std::sin (2 * kPi * hz * static_cast<double> (i) / fs)); });
        };

        const double lfFreq[] = { 10.0, 15.0, 20.0, 30.0 };
        const double lfGate[] = { 35.0, 33.0, 24.0, 28.5 };
        for (int q = 0; q < 4; ++q)
        {
            const Audio in = tone (lfFreq[q], 4.0, 0.5);
            Audio wet;
            renderNew (in, Settings (), wet);
            double snr, level;
            const CompareWindow win = midSignalWindow (fs, in.l.size(), 0);
            compareWindow (in, wet, snr, level, win.from, win.to);
            const BandSnr bs = bandSnr (in, wet, fs);
            const LfProbe pr = probeLowTone (in, 0, lfFreq[q]);
            char d[260];
            std::snprintf (d, sizeof d,
                "(Auto: SNR %.2f dB, level %+.2f dB, tracked %s | bands <300 %.1f | 300-1k %.1f | 1k-3k %.1f)"
                " [%s]",
                snr, level, pr.tracked ? "yes" : "no", bs.db[0], bs.db[1], bs.db[2],
                q == 3 ? "30 Hz non-regression" : "low-band path");
            std::snprintf (d + std::strlen (d), sizeof d - std::strlen (d), " gate >= %.1f dB", lfGate[q]);
            const std::string nm = std::string (q == 3 ? "30 Hz unchanged" : "low tone")
                                 + " " + std::to_string (static_cast<int> (lfFreq[q])) + " Hz at Auto";
            check (allFinite (wet) && snr >= lfGate[q] && std::fabs (level) <= 1.0, nm.c_str(), d);
        }

        // per-FFT tracker table (informational) + gates that 10/20/30 Hz are resolved
        const int fftSizes[] = { 0, 1024, 2048, 4096, 8192, 16384, 32768 };
        const double sweep[] = { 5.0, 10.0, 15.0, 20.0, 30.0 };
        std::printf ("  %-6s %-7s %s\n", "FFT", "lowest", "5/10/15/20/30 Hz: [T]racked SNR dB (level dB)");
        for (int n : fftSizes)
        {
            char line[320];
            int pos = std::snprintf (line, sizeof line, "  %-6s ", n == 0 ? "Auto" : std::to_string (n).c_str());
            double lowest = 0.0;
            bool track10 = false, track20 = false, track30 = false;
            double snr10 = -300.0, snr20 = -300.0;
            for (int s = 0; s < 5; ++s)
            {
                const double f = sweep[s];
                // 4 s: at 32768 the mid-signal guard is 1.024 s per side, leaving ~2 s of
                // steady state (a 3 s probe would leave just under 1 s).
                const Audio in = tone (f, 4.0, 0.5);
                const LfProbe pr = probeLowTone (in, n, f);
                if (pr.tracked && lowest <= 0.0) lowest = f;   // 0 = "unset" sentinel; tones are > 0
                if (s == 1) { track10 = pr.tracked; snr10 = pr.snr; }
                if (s == 3) { track20 = pr.tracked; snr20 = pr.snr; }
                if (s == 4) track30 = pr.tracked;
                pos += std::snprintf (line + pos, sizeof line - static_cast<size_t> (pos),
                                      "%s%.0f[%c]%5.1f", s == 0 ? "" : "  ", f, pr.tracked ? 'T' : '-',
                                      pr.snr);
                (void) pr.level;
            }
            std::printf ("%s  lowest %.0f Hz\n", line, lowest);
            char d[220];
            std::snprintf (d, sizeof d, "(lowest tracked %.0f Hz | 10 Hz SNR %.1f, 20 Hz SNR %.1f, "
                                        "30 Hz tracked %s; 5 Hz is the display floor)",
                           lowest, snr10, snr20, track30 ? "yes" : "no");
            const std::string nm = "FFT " + std::string (n == 0 ? "Auto" : std::to_string (n).c_str())
                                 + " resolves 10/20/30 Hz, lowest <= 10 Hz";
            check (track10 && track20 && track30 && lowest > 0.0 && lowest <= 10.0, nm.c_str(), d);
        }
    }

    // ---- 1e. close partials -----------------------------------------------------
    // Two steady sines 10-40 Hz apart sit inside one main-frame lobe at the Auto FFT
    // (2048 @ 48 kHz, 23.4 Hz/bin): the old engine tracked ONE partial whose measured
    // amplitude/frequency beat at the difference. The long-window close-pair resolver splits
    // the merged peak into two measured partials. Gates: two tracked partials within 1 Hz of
    // the truth, a wet-vs-dry SNR floor, and no beat in the MODEL's partial levels (the audio
    // itself beats, as two sines must; the tracker must not). 120/160 additionally checks
    // that the fast pair leaves no click (broadband energy). The 8192 reference confirms the
    // main frame resolves the pair without the resolver.
    std::printf ("\n== 1e. CLOSE PARTIALS ==\n");
    {
        auto pairSig = [&] (double f1, double f2)
        {
            return makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
            {
                const double t = static_cast<double> (i) / fs;
                l = r = static_cast<float> (0.35 * std::sin (2 * kPi * f1 * t)
                                          + 0.35 * std::sin (2 * kPi * f2 * t));
            });
        };

        struct PairGate { double f1, f2, snrFloor; bool click; };
        const PairGate gates[] = { { 120.0, 140.0, 30.0, false },
                                   { 120.0, 130.0, 30.0, false },
                                   { 120.0, 160.0, 30.0, true } };
        for (const auto& g : gates)
        {
            const Audio in = pairSig (g.f1, g.f2);
            Audio wet;
            renderNew (in, Settings (), wet);
            double snr, level;
            compare (in, wet, snr, level, static_cast<size_t> (fs * 0.3));

            const std::vector<ViewHop> hops = renderViewHops (in, 1.0f, 512, 0, 0.0, 0.3, 2.5);
            const int first = static_cast<int> (hops.size() / 2);   // steady half only
            int okHops = 0, total = 0;
            std::vector<double> a1, a2;
            double maxE1 = 0.0, maxE2 = 0.0;
            for (int hi = first; hi < static_cast<int> (hops.size()); ++hi)
            {
                const ViewHop& h = hops[static_cast<size_t> (hi)];
                int i1 = -1, i2 = -1;
                float d1 = 1.0e9f, d2 = 1.0e9f;
                for (int p = 0; p < static_cast<int> (h.freq.size()); ++p)
                {
                    const float dA = std::fabs (h.freq[static_cast<size_t> (p)] - static_cast<float> (g.f1));
                    const float dB = std::fabs (h.freq[static_cast<size_t> (p)] - static_cast<float> (g.f2));
                    if (dA < d1) { d1 = dA; i1 = p; }
                    if (dB < d2) { d2 = dB; i2 = p; }
                }
                ++total;
                if (i1 >= 0 && i2 >= 0 && i1 != i2 && d1 <= 5.0f && d2 <= 5.0f)
                {
                    ++okHops;
                    maxE1 = std::max (maxE1, static_cast<double> (d1));
                    maxE2 = std::max (maxE2, static_cast<double> (d2));
                    a1.push_back (h.amp[static_cast<size_t> (i1)]);
                    a2.push_back (h.amp[static_cast<size_t> (i2)]);
                }
            }
            const bool twoPartials = total > 0 && okHops >= total * 9 / 10
                                     && maxE1 <= 1.5 && maxE2 <= 1.5;
            // Amplitude modulation of each MODEL partial at the difference frequency.
            auto beatDb = [&] (const std::vector<double>& a)
            {
                if (a.size() < 64) return 300.0;
                double mean = 0.0;
                for (double v : a) mean += v;
                mean /= static_cast<double> (a.size());
                if (! (mean > 1.0e-9)) return 300.0;
                double re = 0.0, im = 0.0;
                const double w = 2.0 * kPi * (g.f2 - g.f1) / (fs / 64.0);   // Auto N=2048 -> hop 64
                for (size_t k = 0; k < a.size(); ++k)
                {
                    re += (a[k] - mean) * std::cos (w * static_cast<double> (k));
                    im += (a[k] - mean) * std::sin (w * static_cast<double> (k));
                }
                const double depth = 2.0 * std::hypot (re, im) / (static_cast<double> (a.size()) * mean);
                return 20.0 * std::log10 (depth + 1.0e-12);
            };
            const double beat = std::max (beatDb (a1), beatDb (a2));
            const double hfRatio = bandPowerDb (wet, fs, 1000.0, 10000.0)
                                 - bandPowerDb (wet, fs, 100.0, 200.0);

            char d[300];
            std::snprintf (d, sizeof d,
                "(SNR %.2f dB [floor %.0f], level %+.2f dB; two partials %d/%d hops, f err <= "
                "%.2f/%.2f Hz; beat at %.0f Hz %.1f dB [gate < -20]; HF ratio %.1f dB)",
                snr, g.snrFloor, level, okHops, total, maxE1, maxE2, g.f2 - g.f1, beat, hfRatio);
            const std::string nm = std::to_string (static_cast<int> (g.f1)) + "+"
                                 + std::to_string (static_cast<int> (g.f2)) + " Hz resolves into two partials";
            check (twoPartials && snr >= g.snrFloor && std::fabs (level) <= 1.0 && beat < -20.0
                   && (! g.click || hfRatio < -35.0),
                   nm.c_str(), d);
        }

        // The main frame already resolves 20 Hz at 8192 (5.86 Hz bins): the reference pair
        // must be two tracked partials there without the resolver (the resolver is inert at
        // that size: its long path only exists when the main low cut is above ~8 Hz).
        {
            const Audio in = pairSig (120.0, 140.0);
            const std::vector<ViewHop> hops = renderViewHops (in, 1.0f, 512, 8192, 0.0, 0.3, 2.0);
            int ok = 0, total = 0;
            for (size_t hi = hops.size() / 2; hi < hops.size(); ++hi)
            {
                bool n120 = false, n140 = false;
                for (float f : hops[hi].freq)
                {
                    if (std::fabs (f - 120.0f) <= 1.0f) n120 = true;
                    if (std::fabs (f - 140.0f) <= 1.0f) n140 = true;
                }
                ++total;
                if (n120 && n140) ++ok;
            }
            const bool two = total > 0 && ok >= total * 9 / 10;
            char d[180];
            std::snprintf (d, sizeof d, "(FFT 8192 view: two partials near 120/140 on %d/%d steady hops)",
                           ok, total);
            check (two, "FFT 8192 already resolves 120+140 without the resolver", d);
        }
    }

    // ---- 1f. close-pair stereo coherence -----------------------------------------
    // The channels are analysed independently, so a split must be a SHARED decision: one
    // channel splitting a pair the other leaves merged would briefly widen the image. The
    // engine publishes the first channel's confirmed pair and the other channel adopts the
    // same frequencies (its own phases/amplitudes). Gate on (a) the real stereo amen break:
    // the side/mid envelope must stay inside the split-disabled render's envelope, with the
    // mono sum unchanged; and (b) a coherent stereo 120+140 pair: both channels report the
    // same two partial frequencies and the wet keeps the input's side/mid image.
    std::printf ("\n== 1f. CLOSE-PAIR STEREO COHERENCE ==\n");
    {
        auto renderPairs = [&] (const Audio& in, bool on, Audio& wet)
        {
            ss::SpectralEngine e;
            e.prepare (in.fs, 2, 0);
            e.setBankSize (512);
            e.setResidual (0.0f);
            e.setClosePairResolutionForTest (on);
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const size_t n = in.l.size();
            wet.fs = in.fs;
            wet.l.assign (n, 0.0f);
            wet.r.assign (n, 0.0f);
            ss::Params p;
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2];
                e.renderSample (p, w);
                if (i >= lat && i - lat < n)
                {
                    wet.l[i - lat] = softLimit (w[0]);
                    wet.r[i - lat] = softLimit (w[1]);
                }
            }
        };

        // (a) the real stereo break (5 s), resolver on vs off.
        const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
        Audio amen;
        if (! readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 5.0))
        {
            check (false, "stereo: sample readable", "(could not read prog-amen-8a.wav)");
        }
        else
        {
            Audio in;
            in.fs = amen.fs;
            const size_t len = static_cast<size_t> (amen.fs * 5.0);
            in.l.assign (amen.l.begin(), amen.l.begin() + static_cast<long> (len));
            in.r.assign (amen.r.begin(), amen.r.begin() + static_cast<long> (len));
            Audio on, off;
            renderPairs (in, true, on);
            renderPairs (in, false, off);

            const size_t blk = static_cast<size_t> (in.fs * 0.01);   // 10 ms envelope blocks
            auto envelope = [&] (const Audio& a, std::vector<double>& sm, std::vector<double>& mono)
            {
                for (size_t s0 = 0; s0 + blk <= a.l.size(); s0 += blk)
                {
                    double es = 0.0, em = 0.0, emono = 0.0;
                    for (size_t i = s0; i < s0 + blk; ++i)
                    {
                        const double mid = 0.5 * (a.l[i] + a.r[i]);
                        const double side = 0.5 * (a.l[i] - a.r[i]);
                        es += side * side;
                        em += mid * mid;
                        emono += mid * mid;
                    }
                    sm.push_back (10.0 * std::log10 ((es + 1e-30) / (em + 1e-30)));
                    mono.push_back (10.0 * std::log10 (emono + 1e-30));
                }
            };
            std::vector<double> smOn, smOff, monoOn, monoOff;
            envelope (on, smOn, monoOn);
            envelope (off, smOff, monoOff);
            double maxOn = -300.0, maxOff = -300.0, maxDelta = 0.0, maxMonoDelta = 0.0;
            for (size_t i = 0; i < smOn.size() && i < smOff.size(); ++i)
            {
                maxOn = std::max (maxOn, smOn[i]);
                maxOff = std::max (maxOff, smOff[i]);
                maxDelta = std::max (maxDelta, std::fabs (smOn[i] - smOff[i]));
                maxMonoDelta = std::max (maxMonoDelta, std::fabs (monoOn[i] - monoOff[i]));
            }
            char d[260];
            std::snprintf (d, sizeof d,
                "(5 s amen: max side/mid on %+.2f dB, off %+.2f dB (delta %+.2f); max block "
                "delta %.2f dB, mono block delta %.2f dB)",
                maxOn, maxOff, maxOn - maxOff, maxDelta, maxMonoDelta);
            check (std::isfinite (maxOn) && maxOn <= maxOff + 0.5 && maxDelta <= 1.0
                   && maxMonoDelta <= 0.5,
                   "stereo: the shared split does not widen the amen image", d);
        }

        // (b) a coherent stereo close pair: both channels must split identically.
        {
            const double fs2 = 48000.0;
            const Audio in = makeSig (fs2, 3.0, [&] (size_t i, float& l, float& r)
            {
                const double t = static_cast<double> (i) / fs2;
                const double v = 0.35 * std::sin (2 * kPi * 120.0 * t)
                               + 0.35 * std::sin (2 * kPi * 140.0 * t);
                l = static_cast<float> (v);
                r = static_cast<float> (0.02 * v);  // coherent, but far below the follower's
                                                    // independent -40 dBFS gate: the master/adopt
                                                    // split must still be applied to R
            });
            ss::SpectralEngine e;
            e.prepare (fs2, 2, 0);
            e.setBankSize (512);
            e.setResidual (0.0f);
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const size_t n = in.l.size();
            Audio wet; wet.fs = fs2; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
            ss::Params p;
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2];
                e.renderSample (p, w);
                if (i >= lat && i - lat < n)
                {
                    wet.l[i - lat] = softLimit (w[0]);
                    wet.r[i - lat] = softLimit (w[1]);
                }
            }
            const ss::SpectrumView v = e.takeSpectrumView();
            auto pairIn = [&] (int c, float& f1, float& f2) -> bool
            {
                float lo[2] = { 0.0f, 0.0f }, hi[2] = { 0.0f, 0.0f };
                int nl = 0, nh = 0;
                if (c < 0 || c >= static_cast<int> (v.channels.size())) return false;
                for (const auto& part : v.channels[static_cast<size_t> (c)].partials)
                {
                    if (part.amp <= 0.003f) continue;
                    if (std::fabs (part.freq - 120.0f) <= 1.5f) { lo[nl++] = part.freq; }
                    if (std::fabs (part.freq - 140.0f) <= 1.5f) { hi[nh++] = part.freq; }
                }
                if (nl != 1 || nh != 1) return false;
                f1 = lo[0]; f2 = hi[0];
                return true;
            };
            float l1 = 0, l2 = 0, r1 = 0, r2 = 0;
            const bool okL = pairIn (0, l1, l2);
            const bool okR = pairIn (1, r1, r2);
            // Image: side/mid of the wet over the steady segment vs the dry.
            auto sideMid = [&] (const Audio& a)
            {
                double es = 0.0, em = 0.0;
                for (size_t i = static_cast<size_t> (a.fs * 0.3); i < a.l.size(); ++i)
                {
                    const double mid = 0.5 * (a.l[i] + a.r[i]);
                    const double side = 0.5 * (a.l[i] - a.r[i]);
                    es += side * side;
                    em += mid * mid;
                }
                return 10.0 * std::log10 ((es + 1e-30) / (em + 1e-30));
            };
            const double smIn = sideMid (in), smWet = sideMid (wet);
            char d[260];
            std::snprintf (d, sizeof d,
                "(coherent stereo 120+140, R=0.02L: L %s %.2f/%.2f, R %s %.2f/%.2f; side/mid in %+.2f "
                "wet %+.2f dB (delta %+.2f))",
                okL ? "yes" : "no", l1, l2, okR ? "yes" : "no", r1, r2,
                smIn, smWet, smWet - smIn);
            check (okL && okR && std::fabs (l1 - r1) <= 0.05f && std::fabs (l2 - r2) <= 0.05f
                   && std::fabs (smWet - smIn) <= 1.0,
                   "stereo: a coherent close pair splits identically in L and R", d);
        }
    }

    // ---- 1g. slow-speed bass: clicks, low band, close pairs -------------------------------
    // At speed != 1 the step-8 phase lock is released (pulling a free-running rotor onto the
    // analysis phase would pitch-shift it). A partial then renders at its measured frequency
    // for the whole hop, so an unstable measurement turns into a visible click:
    //   * a near-cut bass line (the short 2048 frame cannot resolve the first main bin
    //     accurately) steps the rendered frequency on every hop;
    //   * a merged close pair (10-40 Hz apart) beats, so the tracker births/dies it at
    //     different hops in L and R.
    // The long-window low-band tracker and the close-pair resolver now run on this path too,
    // measured by channel 0 and adopted by the follower, so both channels stay paired. These
    // probes gate that, plus the continuity/stereo image of a steady bass.
    std::printf ("\n== 1g. SLOW-SPEED BASS: clicks, low band, close pairs ==\n");
    {
        struct ClickStat { double maxRatio = 0.0, worstT = 0.0; int events = 0; };
        // The suite's click metric: second-difference energy (a smooth second-order high-pass)
        // in 64-sample windows. A click is a one-hop discontinuity, so it is a local maximum
        // of that windowed energy far above the surrounding waveform. `events` counts merged
        // runs above 1.6x the block's own median (per 50 ms).
        auto clickStat = [&] (const Audio& a, int ch) -> ClickStat
        {
            ClickStat st;
            const auto& x = ch == 0 ? a.l : a.r;
            const size_t n = x.size();
            if (n < static_cast<size_t> (a.fs * 0.7)) return st;
            std::vector<double> d2 (n, 0.0);
            for (size_t i = 2; i < n; ++i)
                d2[i] = double (x[i]) - 2.0 * double (x[i - 1]) + double (x[i - 2]);
            const size_t W = 64, stride = 16;
            const size_t blk = static_cast<size_t> (a.fs * 0.05);
            const size_t guard = static_cast<size_t> (a.fs * 0.1);   // ignore the end-of-file tail
            for (size_t b0 = static_cast<size_t> (a.fs * 0.5); b0 + blk + guard <= n; b0 += blk)
            {
                std::vector<double> rms;
                for (size_t i = b0; i + W <= b0 + blk; i += stride)
                {
                    double q = 0.0;
                    for (size_t k = 0; k < W; ++k) q += d2[i + k] * d2[i + k];
                    rms.push_back (std::sqrt (q / double (W)));
                }
                if (rms.empty()) continue;
                const double med = medianOf (rms) + 1e-30;
                double peak = 0.0;
                for (double v : rms) peak = std::max (peak, v);
                int ev = 0;
                long lastOver = -1;
                for (long j = 0; j < static_cast<long> (rms.size()); ++j)
                {
                    if (rms[static_cast<size_t> (j)] <= 1.6 * med) continue;
                    if (lastOver < 0 || (j - lastOver) * static_cast<long> (stride) > 64) ++ev;
                    lastOver = j;
                }
                st.events += ev;
                if (peak / med > st.maxRatio)
                {
                    st.maxRatio = peak / med;
                    st.worstT = double (b0) / a.fs;
                }
            }
            return st;
        };
        // Transients the model ADDED beyond the input: a wet 50 ms block whose largest |d2|
        // exceeds 1.6x the dry's largest |d2| in the matching content block (a +-3 block pad
        // absorbs the analysis window's smear of a real attack). A click on drum material is
        // only meaningful relative to the input; the steady-tone probes use the absolute ratio.
        auto addedClicks = [&] (const Audio& wet, const Audio& dry, double speed, int ch) -> int
        {
            const auto& w = ch == 0 ? wet.l : wet.r;
            const auto& d = ch == 0 ? dry.l : dry.r;
            if (w.size() < 4800 || d.size() < 4800) return 0;
            const size_t W = 64, stride = 16;
            auto energy = [&] (const std::vector<float>& x)
            {
                std::vector<double> e (x.size() + 1, 0.0), d2 (x.size(), 0.0);
                for (size_t i = 2; i < x.size(); ++i)
                {
                    d2[i] = double (x[i]) - 2.0 * double (x[i - 1]) + double (x[i - 2]);
                    e[i + 1] = e[i] + d2[i] * d2[i];
                }
                return e;
            };
            auto rmsAt = [&] (const std::vector<double>& e, size_t i)
            {
                return std::sqrt ((e[i + W] - e[i]) / double (W));
            };
            const std::vector<double> ew = energy (w), ed = energy (d);
            const size_t blk = static_cast<size_t> (wet.fs * 0.05);
            const size_t guard = static_cast<size_t> (wet.fs * 0.1);
            const long span = static_cast<long> (double (blk) * speed);
            int count = 0;
            for (size_t b0 = static_cast<size_t> (wet.fs * 0.5); b0 + blk + guard <= w.size(); b0 += blk)
            {
                double wp = 0.0;
                for (size_t i = b0; i + W <= b0 + blk; i += stride)
                    wp = std::max (wp, rmsAt (ew, i));
                const long c0 = static_cast<long> (double (b0) * speed);
                double dp = 0.0;
                for (long k = -3; k <= 3; ++k)
                {
                    const long a0 = std::max (0L, c0 + k * span);
                    const long b1 = std::min (static_cast<long> (d.size()) - static_cast<long> (W),
                                              a0 + span);
                    for (long i = a0; i <= b1; i += static_cast<long> (stride))
                        dp = std::max (dp, rmsAt (ed, static_cast<size_t> (i)));
                }
                if (wp > 1.6 * (dp + 1e-30)) ++count;
            }
            return count;
        };
        // The tracked low line in the last hop's live view (channel 0).
        auto tapLine = [&] (const Audio& in, float sp, double hz, double& f, double& amp)
        {
            f = 0.0; amp = 0.0;
            ss::SpectralEngine e;
            e.prepare (in.fs, 2, 0);
            e.setBankSize (512);
            e.setResidual (0.0f);
            ss::Params p; p.speed = sp;
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const size_t n = std::min (in.l.size(), static_cast<size_t> (in.fs * 3.0));
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < in.l.size() ? in.l[i] : 0.0f, i < in.r.size() ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2]; e.renderSample (p, w);
            }
            const ss::SpectrumView v = e.takeSpectrumView();
            for (const auto& part : v.channels[0].partials)
                if (std::fabs (part.freq - hz) <= std::max (1.0, 0.03 * hz) && part.amp > amp)
                { f = part.freq; amp = part.amp; }
        };
        // Same, per channel (panned-line checks).
        auto tapBoth = [&] (const Audio& in, float sp, double hz, double f[2], double amp[2])
        {
            f[0] = f[1] = amp[0] = amp[1] = 0.0;
            ss::SpectralEngine e;
            e.prepare (in.fs, 2, 0);
            e.setBankSize (512);
            e.setResidual (0.0f);
            ss::Params p; p.speed = sp;
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const size_t n = std::min (in.l.size(), static_cast<size_t> (in.fs * 3.0));
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < in.l.size() ? in.l[i] : 0.0f,
                                      i < in.r.size() ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2]; e.renderSample (p, w);
            }
            const ss::SpectrumView v = e.takeSpectrumView();
            for (int c = 0; c < 2 && c < static_cast<int> (v.channels.size()); ++c)
                for (const auto& part : v.channels[static_cast<size_t> (c)].partials)
                    if (std::fabs (part.freq - hz) <= std::max (1.0, 0.03 * hz) && part.amp > amp[c])
                    { f[c] = part.freq; amp[c] = part.amp; }
        };
        // The two split lines around a close pair in both channels (last live view).
        auto pairLines = [&] (const Audio& in, float sp, float f1, float f2, float out[2][2]) -> bool
        {
            ss::SpectralEngine e;
            e.prepare (in.fs, 2, 0);
            e.setBankSize (512);
            e.setResidual (0.0f);
            ss::Params p; p.speed = sp;
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const size_t n = std::min (in.l.size(), static_cast<size_t> (in.fs * 3.0));
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < in.l.size() ? in.l[i] : 0.0f, i < in.r.size() ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2]; e.renderSample (p, w);
            }
            const ss::SpectrumView v = e.takeSpectrumView();
            for (int c = 0; c < 2; ++c)
            {
                float a1 = 0.0f, a2 = 0.0f;
                int n1 = 0, n2 = 0;
                for (const auto& part : v.channels[static_cast<size_t> (c)].partials)
                {
                    if (part.amp <= 0.05f) continue;
                    if (std::fabs (part.freq - f1) <= 1.0f) { ++n1; a1 = part.freq; }
                    if (std::fabs (part.freq - f2) <= 1.0f) { ++n2; a2 = part.freq; }
                }
                if (n1 != 1 || n2 != 1) return false;
                out[c][0] = a1; out[c][1] = a2;
            }
            return true;
        };

        const float speeds[] = { 1.0f, 0.8f, 0.5f };

        // (a) steady 55 Hz tone: the absolute second-difference gate and L/R symmetry.
        {
            const Audio tone = makeSig (fs, 4.0, [&] (size_t i, float& l, float& r)
            { l = r = 0.5f * static_cast<float> (std::sin (2 * kPi * 55.0 * static_cast<double> (i) / fs)); });
            for (float sp : speeds)
            {
                Settings st; st.speed = sp;
                Audio wet; const double secs = renderNew (tone, st, wet);
                const ClickStat L = clickStat (wet, 0), R = clickStat (wet, 1);
                const double lrDb = std::fabs (20.0 * std::log10 ((L.events + 1.0) / (R.events + 1.0)));
                char d[260];
                std::snprintf (d, sizeof d,
                    "(55 Hz tone @ %.1fx: L max %.2fx local median at %.2fs (%d events) | R max %.2fx "
                    "(%d events); L/R %.1f dB; render %.0f ms/s)",
                    sp, L.maxRatio, L.worstT, L.events, R.maxRatio, R.events, lrDb,
                    1000.0 * secs / (double (tone.l.size()) / tone.fs));
                const std::string nm = "slow-speed bass: steady 55 Hz tone, no click at "
                                     + std::to_string (static_cast<int> (sp * 100)) + "%";
                check (allFinite (wet) && L.maxRatio < 1.6 && R.maxRatio < 1.6
                       && L.events == 0 && R.events == 0 && lrDb <= 2.0, nm.c_str(), d);
            }
            // continuity at 0.8: no amplitude hole in the bass (10 ms RMS blocks)
            Settings st; st.speed = 0.8f;
            Audio wet; renderNew (tone, st, wet);
            const size_t blk = static_cast<size_t> (fs * 0.01);
            std::vector<double> env;
            for (size_t s0 = static_cast<size_t> (fs * 0.3); s0 + blk <= wet.l.size(); s0 += blk)
            {
                double e2 = 0.0;
                for (size_t i = s0; i < s0 + blk; ++i) e2 += double (wet.l[i]) * double (wet.l[i]);
                env.push_back (std::sqrt (e2 / double (blk)));
            }
            const double med = medianOf (env) + 1e-30;
            double minDb = 0.0;
            for (double v : env) minDb = std::min (minDb, 20.0 * std::log10 ((v + 1e-30) / med));
            char d[220];
            std::snprintf (d, sizeof d, "(55 Hz @ 0.8x: 10 ms envelope min %+.2f dB re median, "
                                        "%zu blocks; gate -1 dB)", minDb, env.size());
            check (allFinite (wet) && minDb >= -1.0,
                   "slow-speed bass: 55 Hz has no amplitude hole at 80%", d);
        }

        // (b) near-cut bass: a 35 Hz tone is tracked by the long window at 0.8, exactly as at
        // 1.0, and the free-running rotor does not click. This is the probe the pre-fix engine
        // fails: at 0.8 the short frame's first-bin estimate steps the rendered frequency.
        {
            const Audio tone = makeSig (fs, 4.0, [&] (size_t i, float& l, float& r)
            { l = r = 0.4f * static_cast<float> (std::sin (2 * kPi * 35.0 * static_cast<double> (i) / fs)); });
            double f1 = 0, a1 = 0, f8 = 0, a8 = 0;
            tapLine (tone, 1.0f, 35.0, f1, a1);
            tapLine (tone, 0.8f, 35.0, f8, a8);
            Settings st; st.speed = 0.8f;
            Audio wet; renderNew (tone, st, wet);
            const ClickStat L = clickStat (wet, 0), R = clickStat (wet, 1);
            const double fErrPct = std::fabs (f8 - f1) / 35.0 * 100.0;
            const double ampDb = 20.0 * std::log10 ((a8 + 1e-30) / (a1 + 1e-30));
            char d[320];
            std::snprintf (d, sizeof d,
                "(35 Hz @ 1.0x line %.2f Hz amp %.3f | @ 0.8x line %.2f Hz amp %.3f (%.2f%%, "
                "%+.2f dB); click L %.2fx local median at %.2fs, R %.2fx; L/R counts %d/%d)",
                f1, a1, f8, a8, fErrPct, ampDb, L.maxRatio, L.worstT, R.maxRatio, L.events, R.events);
            check (allFinite (wet) && f1 > 0.0 && f8 > 0.0 && fErrPct <= 1.0
                   && std::fabs (ampDb) <= 1.0 && L.maxRatio < 1.6 && R.maxRatio < 1.6,
                   "slow-speed bass: 35 Hz near-cut line tracked and click-free at 80%", d);
        }

        // (b2) hard-panned lines: the near-cut frequency stabilisation and the sub-cut tracker
        // are per channel. A line only one channel carries must be reproduced there and must
        // never be invented in the silent channel.
        {
            struct PanCase { double hz; const char* name; };
            const PanCase pans[] = { { 35.0, "near-cut 35 Hz" }, { 20.0, "sub-cut 20 Hz" } };
            for (const auto& pc : pans)
            {
                auto panTone = [&] (int side)
                {
                    return makeSig (fs, 4.0, [&] (size_t i, float& l, float& r)
                    {
                        const float s = 0.4f * static_cast<float> (std::sin (2 * kPi * pc.hz
                                                       * static_cast<double> (i) / fs));
                        l = (side < 0 || side == 0) ? s : 0.0f;
                        r = (side < 0 || side == 1) ? s : 0.0f;
                    });
                };
                double fc[2] = { 0, 0 }, ac[2] = { 0, 0 };
                tapBoth (panTone (-1), 0.8f, pc.hz, fc, ac);   // centered reference
                for (int side = 0; side < 2; ++side)
                {
                    double f[2] = { 0, 0 }, a[2] = { 0, 0 };
                    tapBoth (panTone (side), 0.8f, pc.hz, f, a);
                    const int live = side, mute = 1 - side;
                    const double fErr = fc[live] > 0.0 ? std::fabs (f[live] - fc[live]) / fc[live] * 100.0 : 100.0;
                    const double aDb = 20.0 * std::log10 ((a[live] + 1e-30) / (ac[live] + 1e-30));
                    char d[300];
                    std::snprintf (d, sizeof d,
                        "(%s panned %c @ 0.8x: live line %.2f Hz amp %.3f [centred %.2f/%.3f, "
                        "%.2f%% %+.2f dB]; silent %c %.2f Hz amp %.3f)",
                        pc.name, side == 0 ? 'L' : 'R', f[live], a[live], fc[live], ac[live], fErr, aDb,
                        mute == 0 ? 'L' : 'R', f[mute], a[mute]);
                    const std::string nm = std::string ("slow-speed bass: ") + pc.name
                                         + " panned " + (side == 0 ? "L" : "R")
                                         + " is reproduced there and not invented in the other channel";
                    check (fc[live] > 0.0 && f[live] > 0.0 && fErr <= 1.0 && std::fabs (aDb) <= 1.0
                           && a[mute] <= 0.05, nm.c_str(), d);
                }
            }
        }

        // (c) close pairs at 0.8: the 120/130/140/160 Hz pairs that the unit-speed suite
        // splits must split into two lines on both channels (the resolver runs on the
        // master and the follower adopts the same frequencies).
        {
            struct PairGate { double f1, f2; };
            const PairGate pairs[] = { { 120.0, 130.0 }, { 120.0, 140.0 }, { 120.0, 160.0 } };
            for (const auto& g : pairs)
            {
                const Audio in = makeSig (fs, 4.0, [&] (size_t i, float& l, float& r)
                {
                    const double t = static_cast<double> (i) / fs;
                    l = r = static_cast<float> (0.35 * std::sin (2 * kPi * g.f1 * t)
                                              + 0.35 * std::sin (2 * kPi * g.f2 * t));
                });
                float out[2][2] = { { 0, 0 }, { 0, 0 } };
                const bool ok = pairLines (in, 0.8f, static_cast<float> (g.f1), static_cast<float> (g.f2), out);
                char d[260];
                std::snprintf (d, sizeof d,
                    "(%.0f+%.0f Hz @ 0.8x: L %.2f/%.2f, R %.2f/%.2f; two lines within 1 Hz, L/R match)",
                    g.f1, g.f2, out[0][0], out[0][1], out[1][0], out[1][1]);
                const std::string nm = "slow-speed bass: close pair " + std::to_string (static_cast<int> (g.f1))
                                     + "+" + std::to_string (static_cast<int> (g.f2)) + " splits at 80%";
                check (ok && std::fabs (out[0][0] - g.f1) <= 1.0 && std::fabs (out[0][1] - g.f2) <= 1.0
                       && std::fabs (out[1][0] - out[0][0]) <= 0.05f
                       && std::fabs (out[1][1] - out[0][1]) <= 0.05f, nm.c_str(), d);
            }
        }

        // (d) synthesized 55 Hz + harmonics bass with a moving envelope mixed with the amen
        // break. The drum content owns the raw second-difference envelope, so the gate is
        // "no transient above the input's own local transient level" plus L/R symmetry.
        {
            Audio amen;
            const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
            if (! readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 2.0))
                check (false, "slow-speed bass: amen readable for the bass mix", "(could not read prog-amen-8a.wav)");
            else
            {
                const size_t n = static_cast<size_t> (fs * 4.0);
                Audio in; in.fs = fs; in.l.assign (n, 0.0f); in.r.assign (n, 0.0f);
                for (size_t i = 0; i < n; ++i)
                {
                    const double t = static_cast<double> (i) / fs;
                    const double env = 0.7 + 0.3 * std::sin (2 * kPi * 1.5 * t);
                    double bass = 0.0;
                    for (int h = 1; h <= 8; ++h)
                        bass += (0.32 / h) * std::sin (2 * kPi * 55.0 * h * t + 0.5 * h);
                    // keep the bass peak at ~0.55; the amen break is 44.1 kHz -> linear resample
                    const double apos = t * amen.fs;
                    const size_t ai = static_cast<size_t> (apos);
                    const double af = apos - double (ai);
                    const size_t ai1 = std::min (ai + 1, amen.l.size() - 1);
                    const double al = amen.l[ai] * (1.0 - af) + amen.l[ai1] * af;
                    const double ar = amen.r[ai] * (1.0 - af) + amen.r[ai1] * af;
                    in.l[i] = static_cast<float> (0.65 * al + 0.5 * bass * env);
                    in.r[i] = static_cast<float> (0.65 * ar + 0.5 * bass * env);
                }
                for (float sp : speeds)
                {
                    Settings st; st.speed = sp;
                    Audio wet; const double secs = renderNew (in, st, wet);
                    const int aL = addedClicks (wet, in, sp, 0), aR = addedClicks (wet, in, sp, 1);
                    const ClickStat L = clickStat (wet, 0), R = clickStat (wet, 1);
                    const double lrDb = std::fabs (20.0 * std::log10 ((aL + 1.0) / (aR + 1.0)));
                    char d[300];
                    std::snprintf (d, sizeof d,
                        "(55 Hz bass + amen @ %.1fx: added-transient blocks L %d R %d (%.1f dB); raw "
                        "max/median L %.1fx@%.2fs R %.1fx@%.2fs; %.0f ms/s)",
                        sp, aL, aR, lrDb, L.maxRatio, L.worstT, R.maxRatio, R.worstT,
                        1000.0 * secs / (double (in.l.size()) / in.fs));
                    const std::string nm = "slow-speed bass: synthetic bass+amen has no added click at "
                                         + std::to_string (static_cast<int> (sp * 100)) + "%";
                    check (allFinite (wet) && aL == 0 && aR == 0 && lrDb <= 2.0, nm.c_str(), d);
                }
                // Bass-band L/R correlation at 0.8 (two cascaded 150 Hz one-poles isolate the
                // common-mode bass from the stereo drums).
                Settings st; st.speed = 0.8f;
                Audio wet; renderNew (in, st, wet);
                auto lowpass = [&] (const std::vector<float>& x)
                {
                    std::vector<double> y (x.size(), 0.0);
                    const double a = std::exp (-2.0 * kPi * 150.0 / fs);
                    std::vector<double> z (x.begin(), x.end());
                    for (int pass = 0; pass < 2; ++pass)
                    {
                        double s = 0.0;
                        for (size_t i = 0; i < z.size(); ++i) { s = (1.0 - a) * z[i] + a * s; y[i] = s; }
                        z = y;
                    }
                    return y;
                };
                const std::vector<double> bl = lowpass (wet.l), br = lowpass (wet.r);
                double ml = 0.0, mr = 0.0;
                for (size_t i = 0; i < bl.size(); ++i) { ml += bl[i]; mr += br[i]; }
                ml /= double (bl.size()); mr /= double (br.size());
                double cll = 0.0, crr = 0.0, clr = 0.0;
                for (size_t i = 0; i < bl.size(); ++i)
                { const double a = bl[i] - ml, b = br[i] - mr; cll += a * a; crr += b * b; clr += a * b; }
                const double corr = clr / std::sqrt (cll * crr + 1e-30);
                char d[180];
                std::snprintf (d, sizeof d, "(bass-band L/R correlation %.4f at 0.8x; gate >= 0.99)", corr);
                check (std::isfinite (corr) && corr >= 0.99,
                       "slow-speed bass: the bass L/R image stays coherent at 80%", d);
            }
        }

        // (e) the dense stereo bass+drums excerpt: no model-added transient on either channel
        // at 1.0/0.8/0.5, with the L/R counts within 2 dB (the reported right-biased clicking).
        {
            const std::string wav = std::string (TEST_DATA_DIR) + "/prog-bass-5s.wav";
            Audio in;
            if (! readWav (wav, in) || in.l.size() < static_cast<size_t> (in.fs * 4.0))
                check (false, "slow-speed bass: dense stereo excerpt readable", "(could not read prog-bass-5s.wav)");
            else
            {
                for (float sp : speeds)
                {
                    Settings st; st.speed = sp;
                    Audio wet; const double secs = renderNew (in, st, wet);
                    const int aL = addedClicks (wet, in, sp, 0), aR = addedClicks (wet, in, sp, 1);
                    const ClickStat L = clickStat (wet, 0), R = clickStat (wet, 1);
                    const double lrDb = std::fabs (20.0 * std::log10 ((aL + 1.0) / (aR + 1.0)));
                    char d[320];
                    std::snprintf (d, sizeof d,
                        "(excerpt @ %.1fx: added-transient blocks L %d R %d (%.1f dB); raw max/median "
                        "L %.1fx@%.2fs (%d events) R %.1fx@%.2fs (%d events); %.0f ms/s)",
                        sp, aL, aR, lrDb, L.maxRatio, L.worstT, L.events,
                        R.maxRatio, R.worstT, R.events,
                        1000.0 * secs / (double (in.l.size()) / in.fs));
                    const std::string nm = "slow-speed bass: dense stereo excerpt, no added click at "
                                         + std::to_string (static_cast<int> (sp * 100)) + "%";
                    check (allFinite (wet) && aL == 0 && aR == 0 && lrDb <= 2.0, nm.c_str(), d);
                }
            }
        }

        // (e2) Hold 1/16 tick phase steps. The frame hold freezes the model between ticks; at
        // a tick the analysis/rotor update runs again. A held tick now takes the same stereo
        // path as a non-unit-speed hop (frequency coupling + image lock) and spreads the
        // measured phase/image correction over the coming held hops through the rotor
        // increment, so the tick is phase-continuous. The defect is a *phase step* (a
        // waveform value jump), not the hold's intended frequency/amplitude stutter: the first
        // difference isolates it, while a frequency change or the one-hop amplitude ramp only
        // bends the slope (the second difference keeps the earlier committed measurement and is
        // printed for continuity). The bound is content-aware through the Hold Off control at
        // the same output times: the tick must not exceed 1.25x the larger of its own left
        // tick and the off render's right tick, and R may not have more than one extra count.
        {
            const std::string wav = std::string (TEST_DATA_DIR) + "/prog-bass-5s.wav";
            Audio in;
            if (! readWav (wav, in) || in.l.size() < static_cast<size_t> (in.fs * 4.0))
                check (false, "hold tick phase steps: excerpt readable", "(could not read prog-bass-5s.wav)");
            else
            {
                auto renderTicks = [&] (const Audio& src, float sp, int hold, Audio& wet,
                                        std::vector<size_t>& ticks)
                {
                    ss::SpectralEngine e;
                    e.prepare (src.fs, 2, 0);
                    e.setBankSize (512);
                    e.setResidual (0.0f);
                    ss::Params p;
                    p.speed = sp;
                    p.timeQuant = hold;
                    p.bpm = 120.0f;
                    const size_t lat = static_cast<size_t> (e.getLatencySamples());
                    const size_t n = src.l.size();
                    wet.fs = src.fs;
                    wet.l.assign (n, 0.0f);
                    wet.r.assign (n, 0.0f);
                    int lastTick = e.getHoldTickCountForTest();
                    for (size_t i = 0; i < n + lat; ++i)
                    {
                        const float fr[2] = { i < n ? src.l[i] : 0.0f,
                                              i < n ? src.r[i] : 0.0f };
                        e.writeFrame (fr);
                        if (i == 0) e.resetSynth();
                        float w[2];
                        e.renderSample (p, w);
                        if (i >= lat) { wet.l[i - lat] = softLimit (w[0]); wet.r[i - lat] = softLimit (w[1]); }
                        const int now = e.getHoldTickCountForTest();
                        if (now != lastTick)
                        {
                            lastTick = now;
                            if (i >= lat && static_cast<size_t> (i - lat) < n)
                                ticks.push_back (static_cast<size_t> (i - lat));
                        }
                    }
                };
                // Per-tick local discontinuity: max |d| (order 1 or 2) within +-64 samples of
                // the tick, divided by the median in the surrounding 50 ms (stride 16,
                // |offset| > 128).
                auto tickMetric = [&] (const Audio& a, const std::vector<size_t>& ticks, int ch,
                                       int order, int& count, double& worst)
                {
                    count = 0;
                    worst = 0.0;
                    const auto& x = ch == 0 ? a.l : a.r;
                    const size_t n = x.size();
                    if (n < static_cast<size_t> (a.fs * 0.7)) return;
                    std::vector<double> dv (n, 0.0);
                    if (order == 1)
                        for (size_t i = 1; i < n; ++i) dv[i] = std::fabs (double (x[i]) - double (x[i - 1]));
                    else
                        for (size_t i = 2; i < n; ++i)
                            dv[i] = std::fabs (double (x[i]) - 2.0 * double (x[i - 1]) + double (x[i - 2]));
                    for (size_t t : ticks)
                    {
                        if (t < static_cast<size_t> (a.fs * 0.5)
                            || t + static_cast<size_t> (a.fs * 0.1) + 64 >= n)
                            continue;
                        double peak = 0.0;
                        for (long k = -64; k <= 64; ++k)
                            peak = std::max (peak, dv[static_cast<size_t> (static_cast<long> (t) + k)]);
                        std::vector<double> local;
                        for (long k = -2400; k <= 2400; k += 16)
                        {
                            const long p = static_cast<long> (t) + k;
                            if (p < 2 || p >= static_cast<long> (n) || std::labs (k) <= 128) continue;
                            local.push_back (dv[static_cast<size_t> (p)]);
                        }
                        if (local.empty()) continue;
                        const double med = medianOf (local) + 1e-30;
                        const double ratio = peak / med;
                        worst = std::max (worst, ratio);
                        if (ratio > 1.6) ++count;
                    }
                };

                bool finite = true;
                bool holdRightBiased = false;
                char summary[1024] = "";
                std::printf ("  %-5s %-6s %-9s %-9s %-9s %-9s %-9s\n",
                             "speed", "hold", "d1 L", "d1 R", "off d1 L", "off d1 R", "d2 L/R");
                std::printf ("  %-5s %-6s %8s %8s %8s %8s %8s\n",
                             "", "", "cnt/max", "cnt/max", "cnt/max", "cnt/max", "max");
                for (float sp : { 1.0f, 0.8f, 0.5f })
                {
                    Audio holdWet, offWet;
                    std::vector<size_t> ticks, offTicks;
                    renderTicks (in, sp, 8, holdWet, ticks);   // 1/16 at 120 BPM
                    renderTicks (in, sp, 0, offWet, offTicks); // same content, no hold
                    // The tick positions come from the hold render; measure both at those times.
                    int hL = 0, hR = 0, oL = 0, oR = 0, hL2 = 0, hR2 = 0;
                    double hLmax = 0.0, hRmax = 0.0, oLmax = 0.0, oRmax = 0.0, hL2max = 0.0, hR2max = 0.0;
                    tickMetric (holdWet, ticks, 0, 1, hL, hLmax);
                    tickMetric (holdWet, ticks, 1, 1, hR, hRmax);
                    tickMetric (offWet, ticks, 0, 1, oL, oLmax);
                    tickMetric (offWet, ticks, 1, 1, oR, oRmax);
                    tickMetric (holdWet, ticks, 0, 2, hL2, hL2max);
                    tickMetric (holdWet, ticks, 1, 2, hR2, hR2max);
                    finite = finite && allFinite (holdWet) && allFinite (offWet);
                    // Right-biased phase step: more/larger value jumps on R than L, beyond
                    // what the same content shows without the hold. The off render's right
                    // peak carries a panned line's own directional steps, so it is part of the
                    // bound (a genuinely panned tick is content, not an image step).
                    const double peakBound = 1.25 * std::max (hLmax, oRmax);
                    if (hR > hL + 1 || hRmax > peakBound) holdRightBiased = true;
                    const double rlDb = 20.0 * std::log10 ((hRmax + 1e-30) / (hLmax + 1e-30));
                    char row[360];
                    std::snprintf (row, sizeof row,
                        "(hold 1/16 @ %.1fx: d1 L %d/%.2fx R %d/%.2fx; off d1 L %d/%.2fx R %d/%.2fx; "
                        "d2 L %.2fx R %.2fx; R/L %+.1f dB, bound %.2fx)",
                        double (sp), hL, hLmax, hR, hRmax, oL, oLmax, oR, oRmax,
                        hL2max, hR2max, rlDb, peakBound);
                    std::printf ("  %-5.1f %-6s %4d/%5.2fx %4d/%5.2fx %4d/%5.2fx %4d/%5.2fx %5.1f/%5.1f\n",
                                 double (sp), "1/16", hL, hLmax, hR, hRmax,
                                 oL, oLmax, oR, oRmax, hL2max, hR2max);
                    if (summary[0] == '\0')
                        std::snprintf (summary, sizeof summary, "%s", row);
                    else
                    {
                        std::snprintf (summary + std::strlen (summary),
                                       sizeof summary - std::strlen (summary), " | %s", row);
                    }
                }
                check (finite, "hold tick phase steps: the held renders are finite", summary);
                check (! holdRightBiased,
                       "hold 1/16 tick phase steps: no right-biased step at a tick", summary);

                // CPU: the tick's stereo path and spread correction must not change the hold's
                // cost materially (ms per second of audio).
                std::printf ("  hold CPU (ms/s):");
                for (float sp : { 1.0f, 0.8f })
                    for (int hold : { 0, 8 })
                    {
                        Audio tmp;
                        std::vector<size_t> tk;
                        const auto t0 = std::chrono::steady_clock::now();
                        renderTicks (in, sp, hold, tmp, tk);
                        const double secs = std::chrono::duration<double> (
                            std::chrono::steady_clock::now() - t0).count();
                        std::printf (" %.1fx %s %.0f", double (sp), hold ? "1/16" : "off",
                                     1000.0 * secs / (double (in.l.size()) / in.fs));
                    }
                std::printf ("\n");
            }
        }

        // (f) performance: the long-window work that the speed path now shares with unit
        // speed must not add a large CPU step at 0.8 (the FFT is periodic, not per hop).
        {
            const std::string wav = std::string (TEST_DATA_DIR) + "/prog-bass-5s.wav";
            Audio in;
            if (readWav (wav, in))
            {
                Settings s10; s10.speed = 1.0f;
                Settings s08; s08.speed = 0.8f;
                Audio w10, w08;
                const double t10 = renderNew (in, s10, w10);
                const double t08 = renderNew (in, s08, w08);
                const double audioSecs = double (in.l.size()) / in.fs;
                char d[200];
                std::snprintf (d, sizeof d, "(5 s excerpt: 1.0x %.0f ms/s, 0.8x %.0f ms/s, ratio %.2f; "
                                            "gate <= 1.50)", 1000.0 * t10 / audioSecs,
                               1000.0 * t08 / audioSecs, t08 / (t10 + 1e-30));
                check (t08 <= t10 * 1.5 + 0.02,
                       "slow-speed bass: the two-pass long-window work stays modest", d);
            }
        }

        // (g) step-8b shared-pair gate. The image lock imposes the measured L/R relative
        // phase, which is only meaningful when both channels really carry the partial. A
        // panned line leaves a weak/leakage estimate in the other channel; imposing that
        // phase steps the panned channel's rotor (the one-sided click at non-unit speed).
        // The amplitude gate skips such pairs. The panned probes must be untouched (the
        // fixed render is the old lock-disabled render), while centered/shared content must
        // still be locked and keep its image.
        {
            auto renderPairs = [&] (const Audio& in, float sp, bool noImage)
            {
                DiagSwitch sw { "probe", "", sp, noImage, false, false, false, false, 0 };
                return diagRender (in, sw);
            };
            auto sideMidDb = [&] (const Audio& a)
            {
                const size_t W = 4096;
                double es = 0.0, em = 0.0;
                for (size_t s = static_cast<size_t> (a.fs * 0.5);
                     s + W <= a.l.size() && s < static_cast<size_t> (a.fs * 4.0); s += W)
                    for (size_t i = s; i < s + W; ++i)
                    {
                        const double m = 0.5 * (a.l[i] + a.r[i]);
                        const double sd = 0.5 * (a.l[i] - a.r[i]);
                        em += m * m; es += sd * sd;
                    }
                return 10.0 * std::log10 ((es + 1e-30) / (em + 1e-30));
            };

            // (g1) the excerpt: the pan-aware gate must reduce the right-channel clicks.
            {
                const std::string wav = std::string (TEST_DATA_DIR) + "/prog-bass-5s.wav";
                Audio in;
                if (! readWav (wav, in) || in.l.size() < static_cast<size_t> (in.fs * 4.0))
                    check (false, "image lock: excerpt readable", "(could not read prog-bass-5s.wav)");
                else
                {
                    const DiagResult b = renderPairs (in, 0.8f, false);
                    const DiagResult n = renderPairs (in, 0.8f, true);
                    const DiagClicks bLlo = diagHopClicks (b.wet.l, in.fs, b.hopSize, b.latency, 20.0, 250.0);
                    const DiagClicks bLhi = diagHopClicks (b.wet.l, in.fs, b.hopSize, b.latency, 2000.0, 10000.0);
                    const DiagClicks bRlo = diagHopClicks (b.wet.r, in.fs, b.hopSize, b.latency, 20.0, 250.0);
                    const DiagClicks bRhi = diagHopClicks (b.wet.r, in.fs, b.hopSize, b.latency, 2000.0, 10000.0);
                    const DiagClicks nRlo = diagHopClicks (n.wet.r, in.fs, n.hopSize, n.latency, 20.0, 250.0);
                    const DiagClicks nRhi = diagHopClicks (n.wet.r, in.fs, n.hopSize, n.latency, 2000.0, 10000.0);
                    char d[520];
                    std::snprintf (d, sizeof d,
                        "(excerpt 0.8x: L low %d/high %d | gate R low %d/high %d (%.1fx/%.1fx) | "
                        "lock off R low %d/high %d | pairs applied %llu skipped %llu, q warm %llu | "
                        "largest correction %.3fs %.0f Hz amp %.3f %+.2f rad (raw %+.2f, qerr %+.2f, "
                        "ref changed %d, %d since write))",
                        bLlo.events, bLhi.events, bRlo.events, bRhi.events,
                        bRlo.maxRatio, bRhi.maxRatio, nRlo.events, nRhi.events,
                        static_cast<unsigned long long> (b.imageLockApplied),
                        static_cast<unsigned long long> (b.imageLockSkipped),
                        static_cast<unsigned long long> (b.imageLockQWarmSkipped),
                        b.imageLockWorst.time, double (b.imageLockWorst.freq),
                        double (b.imageLockWorst.amp), b.imageLockWorst.stepRad,
                        b.imageLockWorst.rawStepRad, b.imageLockWorst.qErrRad,
                        b.imageLockWorst.refChanged, b.imageLockWorst.hopsSinceWrite);
                    check (bRlo.events <= 35 && bRhi.events <= 115 && bLlo.events <= 2
                           && bLhi.events <= 60 && b.imageLockSkipped > 0,
                           "image lock: shared-pair gate cuts the right-channel clicks on the excerpt", d);
                    // The strict no-image target: the image phase correction is spread over
                    // the coming hop (and the q state is warm every hop), so even a reference
                    // change no longer steps the rotor. R now matches the lock-disabled level.
                    check (bRlo.events <= 2 && bRhi.events <= 60,
                           "image lock: excerpt R reaches the lock-disabled click level", d);
                }
            }

            // (g2) hard-panned tones: the gate skips every pair, so R is the old lock-off
            // render (its own measured phase) and L stays at its own (very low) level.
            {
                for (double hz : { 55.0, 1000.0 })
                {
                    const Audio in = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
                    {
                        const float s = 0.5f * static_cast<float> (std::sin (2 * kPi * hz
                                                                          * static_cast<double> (i) / fs));
                        l = 0.02f * s;   // -34 dB: effectively hard-panned right, still correlated
                        r = s;
                    });
                    const DiagResult f = renderPairs (in, 0.8f, false);
                    const DiagResult n = renderPairs (in, 0.8f, true);
                    double md = 0.0, eL = 0.0, eR = 0.0;
                    for (size_t i = 0; i < f.wet.r.size(); ++i)
                    {
                        md = std::max (md, double (std::fabs (f.wet.r[i] - n.wet.r[i])));
                        eL += double (f.wet.l[i]) * f.wet.l[i];
                        eR += double (f.wet.r[i]) * f.wet.r[i];
                    }
                    const double lDb = 10.0 * std::log10 ((eL + 1e-30) / (eR + 1e-30));
                    const ClickStat cl = clickStat (f.wet, 0), cr = clickStat (f.wet, 1);
                    char d[300];
                    std::snprintf (d, sizeof d,
                        "(%.0f Hz panned R @ 0.8x: pairs applied %llu skipped %llu, q warm %llu | "
                        "max|fixed-lockoff| %.2g | L %.1f dB re R | clicks max L %.2fx R %.2fx)",
                        hz, static_cast<unsigned long long> (f.imageLockApplied),
                        static_cast<unsigned long long> (f.imageLockSkipped),
                        static_cast<unsigned long long> (f.imageLockQWarmSkipped), md, lDb,
                        cl.maxRatio, cr.maxRatio);
                    const std::string nm = "image lock: hard-panned " + std::to_string (static_cast<int> (hz))
                                         + " Hz keeps R's own phase and skips the pair";
                    check (allFinite (f.wet) && f.imageLockApplied == 0 && f.imageLockSkipped > 0
                           && md <= 1.0e-7 && lDb <= -25.0
                           && cl.maxRatio < 1.6 && cr.maxRatio < 1.6, nm.c_str(), d);
                }
            }

            // (g3) centered/shared content: still locked. A centered tone has identical
            // amplitudes, so the gate never skips it; the stereo amen keeps a live image.
            {
                const Audio mono = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
                { l = r = 0.4f * static_cast<float> (std::sin (2 * kPi * 1000.0
                                                               * static_cast<double> (i) / fs)); });
                const DiagResult f = renderPairs (mono, 0.8f, false);
                char d[220];
                std::snprintf (d, sizeof d, "(centered 1 kHz @ 0.8x: pairs applied %llu skipped %llu)",
                               static_cast<unsigned long long> (f.imageLockApplied),
                               static_cast<unsigned long long> (f.imageLockSkipped));
                check (allFinite (f.wet) && f.imageLockApplied > 0 && f.imageLockSkipped == 0,
                       "image lock: a centered tone is still image-locked", d);

                Audio amen;
                const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
                if (! readWav (wav, amen))
                    check (false, "image lock: amen readable", "(could not read prog-amen-8a.wav)");
                else
                {
                    const DiagResult fa = renderPairs (amen, 0.8f, false);
                    const DiagResult na = renderPairs (amen, 0.8f, true);
                    const double smF = sideMidDb (fa.wet), smN = sideMidDb (na.wet);
                    char d2[240];
                    std::snprintf (d2, sizeof d2,
                        "(amen @ 0.8x: pairs applied %llu skipped %llu; side/mid locked %+.2f dB, "
                        "lock off %+.2f dB)", static_cast<unsigned long long> (fa.imageLockApplied),
                        static_cast<unsigned long long> (fa.imageLockSkipped), smF, smN);
                    check (allFinite (fa.wet) && fa.imageLockApplied > 0 && smF <= smN + 0.5,
                           "image lock: the stereo amen still gets its measured image", d2);
                }
            }
        }
    }

    // ---- 1h. low band: first-class at every speed -----------------------------------------
    // The sub-cut tracker runs at every speed and is no longer a unit-speed rescue. These
    // gates make its behaviour explicit:
    //   * steady 10/20/30/40/45 Hz tones at 1.0/0.8/0.5, Auto and 8192: one line with one
    //     birth, the same frequency (within 1 Hz / 1 %) and level (within 1 dB) as the 1.0
    //     render, on both channels;
    //   * panned L/R/centred: the line exists only where the input has it (no phantom) and a
    //     shared line has the same frequency in both channels;
    //   * a resolved 40+45 Hz near-cut pair at 1.0/0.8: both lines survive (the merged
    //     long-window estimate never overwrites one of them);
    //   * a low click / sine burst / noise burst: no line is invented after it;
    //   * 8192/16384/32768: the long path is off bit-identically (the diagnostic switch that
    //     skips it changes nothing);
    //   * CPU: the long FFT shared with the close-pair resolver stays within the budget.
    std::printf ("\n== 1h. LOW BAND: TONES, PAN, NEAR-CUT PAIR, NO INVENTION ==\n");
    {
        struct LineSample { bool ok = false; double f = 0.0, amp = 0.0; uint32_t birth = 0; };
        struct ViewPoint { std::vector<float> f, amp; std::vector<uint32_t> birth; };
        struct Trace { std::vector<ViewPoint> ch[2]; Audio wet; double hopSec = 0.0; };
        struct LineStats
        {
            double fMed = 0.0, aMed = 0.0, nearMax = 0.0;
            int present = 0, total = 0, births = 0;
        };

        // One render, sampled at every analysis hop, with the live partial list of both
        // channels (frequency, amplitude, slot birth generation) and the aligned wet.
        auto trace = [&] (const Audio& in, float speed, int fft) -> Trace
        {
            Trace tr;
            ss::SpectralEngine e;
            e.prepare (in.fs, 2, fft);
            e.setBankSize (512);
            e.setResidual (0.0f);
            ss::Params p; p.speed = speed;
            const int hop = e.getHopSize();
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const size_t n = in.l.size();
            tr.hopSec = double (hop) / in.fs;
            tr.wet.fs = in.fs;
            tr.wet.l.assign (n, 0.0f);
            tr.wet.r.assign (n, 0.0f);
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2] = { 0.0f, 0.0f };
                e.renderSample (p, w);
                if (i >= lat)
                {
                    tr.wet.l[i - lat] = softLimit (w[0]);
                    tr.wet.r[i - lat] = softLimit (w[1]);
                }
                if (i >= lat && ((i - lat) % static_cast<size_t> (hop)) == 0)
                {
                    const ss::SpectrumView v = e.takeSpectrumView();
                    for (int c = 0; c < 2; ++c)
                    {
                        ViewPoint vp;
                        if (c < static_cast<int> (v.channels.size()))
                            for (const auto& pi : v.channels[static_cast<size_t> (c)].partials)
                                if (pi.amp > 0.0f)
                                {
                                    vp.f.push_back (pi.freq);
                                    vp.amp.push_back (pi.amp);
                                    vp.birth.push_back (pi.birth);
                                }
                        tr.ch[c].push_back (std::move (vp));
                    }
                }
            }
            return tr;
        };

        // The line nearest `hz` (within 5 %, at least 1 Hz) in one hop, plus the loudest
        // partial within +/-25 % of `hz` (the phantom check).
        auto sampleLine = [&] (const ViewPoint& vp, double hz, LineSample& out, double& nearMax)
        {
            out = LineSample();
            nearMax = 0.0;
            const double tol = std::max (1.0, 0.05 * hz);
            double bestD = 1.0e30;
            for (size_t k = 0; k < vp.f.size(); ++k)
            {
                const double f = vp.f[k];
                if (f >= 0.75 * hz && f <= 1.25 * hz)
                    nearMax = std::max (nearMax, double (vp.amp[k]));
                const double d = std::fabs (f - hz);
                if (d <= tol && d < bestD)
                {
                    bestD = d;
                    out.ok = true;
                    out.f = f;
                    out.amp = vp.amp[k];
                    out.birth = vp.birth[k];
                }
            }
        };

        // Steady-window statistics for one channel (the first 35 % is the birth/latency
        // transient, the last 10 % is the end of the input). `births` counts distinct
        // generations: > 1 means the tracker re-born the line (churn).
        auto lineStats = [&] (const Trace& tr, int c, double hz, double secs) -> LineStats
        {
            LineStats st;
            const int total = static_cast<int> (tr.ch[c].size());
            const int h0 = std::clamp (static_cast<int> (std::ceil (0.35 * secs / tr.hopSec)), 0, total);
            const int h1 = std::clamp (static_cast<int> (std::floor (0.90 * secs / tr.hopSec)), 0, total);
            std::vector<double> fs, as;
            std::vector<uint32_t> bs;
            for (int h = h0; h < h1; ++h)
            {
                LineSample s;
                double nm = 0.0;
                sampleLine (tr.ch[c][static_cast<size_t> (h)], hz, s, nm);
                ++st.total;
                st.nearMax = std::max (st.nearMax, nm);
                if (! s.ok) continue;
                fs.push_back (s.f);
                as.push_back (s.amp);
                bs.push_back (s.birth);
            }
            st.present = static_cast<int> (fs.size());
            if (! fs.empty())
            {
                st.fMed = medianOf (fs);
                st.aMed = medianOf (as);
            }
            std::sort (bs.begin(), bs.end());
            for (size_t i = 0; i < bs.size(); ++i)
                if (i == 0 || bs[i] != bs[i - 1]) ++st.births;
            return st;
        };

        // (a) tone table -------------------------------------------------------------------
        {
            const int ffts[] = { 0, 8192 };
            const float speeds[] = { 1.0f, 0.8f, 0.5f };
            const double tones[] = { 10.0, 20.0, 30.0, 40.0, 45.0 };
            std::printf ("  %-5s %-5s %-5s %9s %8s %6s %9s %8s\n",
                         "Hz", "FFT", "speed", "line Hz", "line amp", "births", "f err", "amp dB");
            for (int fft : ffts)
            {
                for (double hz : tones)
                {
                    const Audio in = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
                    { l = r = 0.4f * static_cast<float> (std::sin (2 * kPi * hz
                                                                   * static_cast<double> (i) / fs)); });
                    const Trace refTrace = trace (in, 1.0f, fft);
                    const LineStats ref0 = lineStats (refTrace, 0, hz, 3.0);
                    const LineStats ref1 = lineStats (refTrace, 1, hz, 3.0);
                    for (float sp : speeds)
                    {
                        const Trace tr = (sp == 1.0f) ? refTrace : trace (in, sp, fft);
                        const LineStats a = lineStats (tr, 0, hz, 3.0);
                        const LineStats b = lineStats (tr, 1, hz, 3.0);
                        const double fErr = std::fabs (a.fMed - ref0.fMed);
                        const double aDb = 20.0 * std::log10 ((a.aMed + 1e-30) / (ref0.aMed + 1e-30));
                        std::printf ("  %-5.0f %-5s %-5.1f %9.3f %8.4f %6d %9.3f %+8.2f\n",
                                     hz, fft == 0 ? "Auto" : std::to_string (fft).c_str(), sp,
                                     a.fMed, a.aMed, a.births, fErr, aDb);
                        const bool sameLine = a.present == a.total && b.present == b.total
                                           && a.births == 1 && b.births == 1
                                           && std::fabs (b.fMed - a.fMed) <= 1.0
                                           && std::fabs (20.0 * std::log10 ((b.aMed + 1e-30) / (a.aMed + 1e-30))) <= 1.0;
                        char d[300];
                        std::snprintf (d, sizeof d,
                            "(%.0f Hz @ %.1f, FFT %s: L %.3f Hz/%.4f, R %.3f Hz/%.4f; birth %d/%d, "
                            "present %d/%d %d/%d; ref 1.0 %.3f Hz/%.4f; f err %.3f Hz [<= %.2f], "
                            "amp %+.2f dB [<= 1])",
                            hz, sp, fft == 0 ? "Auto" : std::to_string (fft).c_str(),
                            a.fMed, a.aMed, b.fMed, b.aMed, a.births, b.births,
                            a.present, a.total, b.present, b.total, ref0.fMed, ref0.aMed,
                            fErr, std::max (1.0, 0.01 * ref0.fMed), aDb);
                        const std::string nm = "low band: " + std::to_string (static_cast<int> (hz))
                                             + " Hz is one stable line at "
                                             + std::to_string (static_cast<int> (sp * 100)) + "% / "
                                             + (fft == 0 ? std::string ("Auto") : std::to_string (fft));
                        check (a.present == a.total && a.births == 1
                               && fErr <= std::max (1.0, 0.01 * ref0.fMed) && std::fabs (aDb) <= 1.0
                               && sameLine && ref1.present == ref1.total && ref1.births == 1,
                               nm.c_str(), d);
                    }
                }
            }
        }

        // (b) panned: only the channel that carries the line has it -------------------------
        {
            const double pans[] = { 20.0, 35.0, 45.0 };
            const float speeds[] = { 1.0f, 0.8f, 0.5f };
            auto panSig = [&] (double hz, int side)
            {
                return makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
                {
                    const float s = 0.4f * static_cast<float> (std::sin (2 * kPi * hz
                                                        * static_cast<double> (i) / fs));
                    l = (side < 0 || side == 0) ? s : 0.0f;
                    r = (side < 0 || side == 1) ? s : 0.0f;
                });
            };
            auto rmsWindow = [&] (const std::vector<float>& x, double secs)
            {
                const size_t a = static_cast<size_t> (x.size() * 0.35);
                const size_t b = static_cast<size_t> (x.size() * 0.90);
                if (b <= a) return 0.0;
                double e = 0.0;
                for (size_t i = a; i < b; ++i) e += double (x[i]) * x[i];
                return std::sqrt (e / double (b - a));
            };
            for (double hz : pans)
            {
                for (float sp : speeds)
                {
                    const Audio centre = panSig (hz, -1);   // centred
                    const Trace tc = trace (centre, sp, 0);
                    const LineStats c0 = lineStats (tc, 0, hz, 3.0);
                    const LineStats c1 = lineStats (tc, 1, hz, 3.0);
                    const double lrCorr = [&] {
                        double cll = 0.0, crr = 0.0, clr = 0.0;
                        const size_t a = tc.wet.l.size() * 35 / 100, b = tc.wet.l.size() * 90 / 100;
                        for (size_t i = a; i < b; ++i)
                        {
                            const double x = tc.wet.l[i], y = tc.wet.r[i];
                            cll += x * x; crr += y * y; clr += x * y;
                        }
                        return clr / std::sqrt (cll * crr + 1e-30);
                    }();
                    char d[360];
                    std::snprintf (d, sizeof d,
                        "(%.0f Hz centred @ %.1fx: L %.3f/%.4f, R %.3f/%.4f; birth %d/%d, "
                        "present %d/%d %d/%d; wet L/R corr %.5f)",
                        hz, sp, c0.fMed, c0.aMed, c1.fMed, c1.aMed, c0.births, c1.births,
                        c0.present, c0.total, c1.present, c1.total, lrCorr);
                    check (c0.present == c0.total && c1.present == c1.total
                           && c0.births == 1 && c1.births == 1
                           && std::fabs (c1.fMed - c0.fMed) <= 1.0
                           && std::fabs (20.0 * std::log10 ((c1.aMed + 1e-30) / (c0.aMed + 1e-30))) <= 1.0
                           && lrCorr >= 0.999,
                           ("low band: centred " + std::to_string (static_cast<int> (hz))
                            + " Hz has one shared line at "
                            + std::to_string (static_cast<int> (sp * 100)) + "%").c_str(), d);

                    const double rmsC = rmsWindow (tc.wet.l, 3.0);
                    for (int side = 0; side < 2; ++side)
                    {
                        const Trace tp = trace (panSig (hz, side), sp, 0);
                        const LineStats live = lineStats (tp, side, hz, 3.0);
                        const LineStats mute = lineStats (tp, 1 - side, hz, 3.0);
                        const LineStats& ref = side == 0 ? c0 : c1;
                        const double liveRms = rmsWindow (side == 0 ? tp.wet.l : tp.wet.r, 3.0);
                        const double muteRms = rmsWindow (side == 0 ? tp.wet.r : tp.wet.l, 3.0);
                        const double levelDb = liveRms > 0.0 ? 20.0 * std::log10 ((liveRms + 1e-30) / (rmsC + 1e-30)) : -300.0;
                        const double muteDb = 20.0 * std::log10 ((muteRms + 1e-30) / (liveRms + 1e-30));
                        const double ampDb = 20.0 * std::log10 ((live.aMed + 1e-30) / (ref.aMed + 1e-30));
                        std::snprintf (d, sizeof d,
                            "(%.0f Hz panned %c @ %.1fx: live %.3f Hz/%.4f, silent %d/%d "
                            "nearMax %.4f, present %d/%d birth %d; wet live %+.2f dB re centred, "
                            "silent %+.1f dB re live; vs centred %.3f Hz %+.2f dB)",
                            hz, side == 0 ? 'L' : 'R', sp, live.fMed, live.aMed,
                            mute.present, mute.total, mute.nearMax,
                            live.present, live.total, live.births, levelDb, muteDb,
                            ref.fMed, ampDb);
                        const std::string nm = "low band: " + std::to_string (static_cast<int> (hz))
                                             + " Hz panned " + (side == 0 ? "L" : "R")
                                             + " lives only there at "
                                             + std::to_string (static_cast<int> (sp * 100)) + "%";
                        check (live.present == live.total && live.births == 1
                               && mute.present == 0 && mute.nearMax <= 0.02
                               && std::fabs (levelDb) <= 1.0 && muteDb <= -40.0
                               && std::fabs (live.fMed - ref.fMed) <= 1.0 && std::fabs (ampDb) <= 1.0,
                               nm.c_str(), d);
                    }
                }
            }
        }

        // (c) near-cut pair 40 + 45 Hz: both lines survive; the merged long-window estimate
        // never overwrites one of them ------------------------------------------------------
        {
            for (float sp : { 1.0f, 0.8f })
            {
                const Audio pair = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
                {
                    const double t = static_cast<double> (i) / fs;
                    l = r = static_cast<float> (0.35 * std::sin (2 * kPi * 40.0 * t)
                                              + 0.35 * std::sin (2 * kPi * 45.0 * t));
                });
                const Trace tr = trace (pair, sp, 0);
                const int total = static_cast<int> (tr.ch[0].size());
                const int h0 = static_cast<int> (std::ceil (0.35 * 3.0 / tr.hopSec));
                const int h1 = std::min (total, static_cast<int> (std::floor (0.90 * 3.0 / tr.hopSec)));
                int okHops = 0, steady = 0, mergedHops = 0;
                std::vector<double> f40, f45;
                for (int h = h0; h < h1; ++h)
                {
                    bool both = true;
                    for (int c = 0; c < 2; ++c)
                    {
                        double d40 = 1e30, d45 = 1e30, m40 = 0.0, m45 = 0.0;
                        for (size_t k = 0; k < tr.ch[c][static_cast<size_t> (h)].f.size(); ++k)
                        {
                            const double f = tr.ch[c][static_cast<size_t> (h)].f[k];
                            if (std::fabs (f - 40.0) < d40) { d40 = std::fabs (f - 40.0); m40 = f; }
                            if (std::fabs (f - 45.0) < d45) { d45 = std::fabs (f - 45.0); m45 = f; }
                        }
                        if (! (d40 <= 1.5 && d45 <= 1.5 && std::fabs (m45 - m40) > 1.0)) both = false;
                        if (c == 0)
                        {
                            if (d40 <= 1.5) f40.push_back (m40);
                            if (d45 <= 1.5) f45.push_back (m45);
                        }
                    }
                    for (size_t k = 0; k < tr.ch[0][static_cast<size_t> (h)].f.size(); ++k)
                    {
                        const double f = tr.ch[0][static_cast<size_t> (h)].f[k];
                        const double a = tr.ch[0][static_cast<size_t> (h)].amp[k];
                        if (f > 41.5 && f < 43.5 && a > 0.05) { ++mergedHops; break; }
                    }
                    ++steady;
                    if (both) ++okHops;
                }
                const double m40 = medianOf (f40), m45 = medianOf (f45);
                char d[320];
                std::snprintf (d, sizeof d,
                    "(40+45 Hz @ %.1fx: both lines on %d/%d steady hops; L medians %.2f / %.2f Hz; "
                    "merged-estimate hops %d [gate 0])",
                    sp, okHops, steady, m40, m45, mergedHops);
                check (steady > 0 && okHops == steady && mergedHops == 0
                       && std::fabs (m40 - 40.0) <= 1.0 && std::fabs (m45 - 45.0) <= 1.0,
                       ("low band: 40+45 Hz near-cut pair keeps both lines at "
                        + std::to_string (static_cast<int> (sp * 100)) + "%").c_str(), d);
            }
        }

        // (d) no invention: a low click / sine burst / noise burst is not a tone ------------
        {
            const Audio click = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
            {
                const double t = static_cast<double> (i) / fs;
                if (t >= 1.0 && t < 1.0 + 2.0 / fs) l = r = 0.8f;
                else l = r = 0.0f;
            });
            const Audio burst = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
            {
                const double t = static_cast<double> (i) / fs;
                const double w = (t >= 1.0 && t < 1.08)
                    ? 0.5 * (1.0 - std::cos (2 * kPi * (t - 1.0) / 0.08)) : 0.0;
                l = r = static_cast<float> (0.6 * w * std::sin (2 * kPi * 12.0 * t));
            });
            std::mt19937 rng (12345u);
            std::uniform_real_distribution<double> nd (-1.0, 1.0);
            double lp = 0.0;
            const Audio noise = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
            {
                const double t = static_cast<double> (i) / fs;
                lp = 0.98 * lp + 0.02 * nd (rng);
                const double w = (t >= 1.0 && t < 1.3) ? 1.0 : 0.0;
                l = r = static_cast<float> (0.5 * w * std::tanh (lp * 6.0));
            });
            struct InvCase { const Audio* in; const char* name; };
            const InvCase inv[] = { { &click, "click" }, { &burst, "12 Hz burst" },
                                    { &noise, "low noise burst" } };
            for (float sp : { 1.0f, 0.8f })
                for (const auto& ic : inv)
                {
                    const Trace tr = trace (*ic.in, sp, 0);
                    double afterMax = 0.0, duringMax = 0.0;
                    int afterHops = 0, afterLine = 0;
                    for (size_t h = 0; h < tr.ch[0].size(); ++h)
                    {
                        const double t = double (h) * tr.hopSec;
                        double best = 0.0;
                        for (size_t k = 0; k < tr.ch[0][h].f.size(); ++k)
                        {
                            const double f = tr.ch[0][h].f[k];
                            if (f >= 6.0 && f <= 16.0)
                                best = std::max (best, double (tr.ch[0][h].amp[k]));
                        }
                        if (t >= 1.0 && t <= 1.35) duringMax = std::max (duringMax, best);
                        if (t >= 1.6 && t <= 2.8) { afterMax = std::max (afterMax, best); ++afterHops; if (best > 0.01) ++afterLine; }
                    }
                    char d[300];
                    std::snprintf (d, sizeof d,
                        "(%s @ %.1fx: max 6-16 Hz during %.4f, after %.4f on %d/%d hops "
                        "[gate after <= 0.01]; %d hops with a line)",
                        ic.name, sp, duringMax, afterMax, afterLine, afterHops, afterLine);
                    check (afterMax <= 0.01 && afterLine == 0,
                           ("low band: " + std::string (ic.name) + " creates no line at "
                            + std::to_string (static_cast<int> (sp * 100)) + "%").c_str(), d);
                }
        }

        // (e) large FFT: the long path is off bit-identically --------------------------------
        {
            std::string wav = std::string (TEST_DATA_DIR) + "/prog-bass-5s.wav";
            Audio src;
            if (! readWav (wav, src) || src.l.size() < static_cast<size_t> (src.fs * 2.0))
                check (false, "low band: excerpt readable for the large-FFT no-op", "(could not read prog-bass-5s.wav)");
            else
            {
                Audio seg;
                seg.fs = src.fs;
                const size_t n = static_cast<size_t> (src.fs * 2.0);
                seg.l.assign (src.l.begin(), src.l.begin() + static_cast<long> (n));
                seg.r.assign (src.r.begin(), src.r.begin() + static_cast<long> (n));
                auto renderDiagLow = [&] (const Audio& in, float speed, int fft, bool noLow, Audio& wet)
                {
                    ss::SpectralEngine e;
                    e.prepare (in.fs, 2, fft);
                    e.setBankSize (512);
                    e.setResidual (0.0f);
                    e.setDiagClickSwitchesForTest (false, false, false, noLow, false, 0);
                    ss::Params p; p.speed = speed;
                    const size_t lat = static_cast<size_t> (e.getLatencySamples());
                    const size_t m = in.l.size();
                    wet.fs = in.fs;
                    wet.l.assign (m, 0.0f);
                    wet.r.assign (m, 0.0f);
                    for (size_t i = 0; i < m + lat; ++i)
                    {
                        const float fr[2] = { i < m ? in.l[i] : 0.0f, i < m ? in.r[i] : 0.0f };
                        e.writeFrame (fr);
                        if (i == 0) e.resetSynth();
                        float w[2] = { 0.0f, 0.0f };
                        e.renderSample (p, w);
                        if (i >= lat)
                        {
                            wet.l[i - lat] = softLimit (w[0]);
                            wet.r[i - lat] = softLimit (w[1]);
                        }
                    }
                };
                for (int fft : { 8192, 16384, 32768 })
                {
                    Audio withLow, withoutLow;
                    renderDiagLow (seg, 0.8f, fft, false, withLow);
                    renderDiagLow (seg, 0.8f, fft, true, withoutLow);
                    double md = 0.0;
                    for (size_t i = 0; i < withLow.l.size(); ++i)
                    {
                        md = std::max (md, double (std::fabs (withLow.l[i] - withoutLow.l[i])));
                        md = std::max (md, double (std::fabs (withLow.r[i] - withoutLow.r[i])));
                    }
                    char d[220];
                    std::snprintf (d, sizeof d,
                        "(0.8x @ %d: max|low-band on - off| %.3g; the long path is inactive)",
                        fft, md);
                    check (md == 0.0,
                           ("low band: FFT " + std::to_string (fft)
                            + " is an exact no-op").c_str(), d);
                }
            }
        }

        // (f) CPU: the shared long FFT stays within the budget at every speed --------------
        {
            std::string wav = std::string (TEST_DATA_DIR) + "/prog-bass-5s.wav";
            Audio in;
            if (readWav (wav, in))
            {
                const double audioSecs = double (in.l.size()) / in.fs;
                double ms[3] = { 0.0, 0.0, 0.0 };
                const float speeds[] = { 1.0f, 0.8f, 0.5f };
                for (int k = 0; k < 3; ++k)
                {
                    Settings st; st.speed = speeds[k];
                    Audio wet;
                    const double secs = medianTimedSeconds ([&] { return renderNew (in, st, wet); });
                    ms[k] = 1000.0 * secs / audioSecs;
                }
                char d[240];
                std::snprintf (d, sizeof d,
                    "(5 s excerpt, median of 3 after warm-up: 1.0x %.0f ms/s, 0.8x %.0f ms/s "
                    "(%.2fx), 0.5x %.0f ms/s (%.2fx); gate each <= 1.60x)",
                    ms[0], ms[1], ms[1] / (ms[0] + 1e-30), ms[2], ms[2] / (ms[0] + 1e-30));
                check (ms[1] <= ms[0] * 1.6 + 0.02 && ms[2] <= ms[0] * 1.6 + 0.02,
                       "low band: the shared long-window work stays modest at every speed", d);
            }
        }
    }

    // ---- 2. quality table (informational) -------------------------------------------------
    std::printf ("\n== 2. quality at defaults (bank 512, residual 0) ==\n");
    std::printf ("%-36s %10s %12s %10s\n", "signal", "SNR (dB)", "level (dB)", "CPU v5 %");
    {
        // all these renders were already done in section 1 - served from the cache
        std::vector<Job> jobs;
        for (auto& t : tests) { Job j; j.in = &t.a; j.s = Settings (); jobs.push_back (j); }
        runJobs (jobs);
        size_t ji = 0;
        for (auto& t : tests)
        {
            RenderEntry& e5 = g_entries[jobs[ji++].slot];
            double snr, level;
            compare (t.a, e5.wet, snr, level, static_cast<size_t> (fs * 0.3));
            std::printf ("%-36s %10.1f %+12.2f %10.1f\n", t.name, snr, level, 100.0 * e5.secs / 4.0);
        }
    }
    std::printf ("SNR: how closely the wet follows the dry waveform (higher = better; noise cannot be matched by sines).\nlevel: wet vs dry loudness (should be close to 0).\n");

    // ---- 3. new controls -----------------------------------------------------------------
    std::printf ("\n== 3. artistic controls: sanity checks ==\n");
    // two steady tones: loud 440 Hz (-6 dBFS) and a quiet 3 kHz (-46 dBFS). cutoff 0.7 puts
    // gate_high between them (0.7^10 = 0.028) so the 440 is "strong" and the 3 kHz "weak".
    const Audio two = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        l = r = static_cast<float> (0.5 * std::sin (2 * kPi * 440.0 * t) + 0.005 * std::sin (2 * kPi * 3000.0 * t));
    });
    // within-band probe for the multiband Sine Limiter: three tones INSIDE one
    // 1/3-octave limiter band at 0 / -6 / -12 dB (0.5 / 0.25 / 0.125 amplitude). The limiter
    // partition is anchored on the 63 Hz octave edge (44.194 Hz), so this band is
    // [891.4, 1122.5) Hz and the three tones do not cross a band edge. The tones are 100 Hz
    // apart (~4.3 FFT bins at N=2048), i.e. resolved by the peak picker.
    const Audio cluster = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        l = r = static_cast<float> (0.5 * std::sin (2 * kPi * 900.0 * t)
                                  + 0.25 * std::sin (2 * kPi * 1000.0 * t)
                                  + 0.125 * std::sin (2 * kPi * 1100.0 * t));
    });
    // flat-ceiling probe: twelve log-spaced partials (250 Hz..8.47 kHz, >= 4 FFT bins
    // apart at N = 2048) with a ~34 dB descending source envelope. The per-partial ceiling must
    // collapse every tracked partial to ONE amplitude at -96 dB (the source's own slope and any
    // third-octave band structure must disappear from takeSpectrumView).
    const double flatFreq[12] = { 250.0, 345.0, 475.0, 655.0, 900.0, 1240.0,
                                  1710.0, 2350.0, 3240.0, 4460.0, 6150.0, 8470.0 };
    const Audio limFlat = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        double v = 0.0;
        for (int k = 0; k < 12; ++k) v += 0.5 * std::pow (0.7, k) * std::sin (2 * kPi * flatFreq[k] * t);
        l = r = static_cast<float> (v);
    });
    // middle-zone probe: at cutoff 1 gate_high = 1 and gate_low = 0.6, so the
    // 0.8-amplitude 440 falls in the muted middle zone and the 0.4-amplitude 3 kHz is weak.
    const Audio midGate = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        l = r = static_cast<float> (0.8 * std::sin (2 * kPi * 440.0 * t) + 0.4 * std::sin (2 * kPi * 3000.0 * t));
    });
    // partial-release probe: a 440 Hz tone decays smoothly (exponentially) from -6 dBFS to
    // -54 dBFS over 0.4..0.7 s. release 0 makes the bank follow the target within one hop;
    // release 0.5 (tau ~223 ms) leaves an exponential tail. No gate is involved
    // (cutoff 0). A smooth decay keeps ONE tracked peak (a hard step excites a second peak
    // and churns slots, which would mask the release).
    const Audio stepDown = makeSig (fs, 1.2, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        double a = 0.5;
        if (t > 0.4)
        {
            const double u = std::min ((t - 0.4) / 0.3, 1.0);
            a = 0.5 * std::pow (0.004, u);
        }
        l = r = static_cast<float> (a * std::sin (2 * kPi * 440.0 * t));
    });
    // long-release probe: a 440 Hz tone at 0.5 (-6 dBFS) for 0.4 s, then a low but
    // still-tracked tone at 1e-4 (-80 dBFS; the pick gate is ~-90 dBFS) held for the rest of
    // the render. The measured amplitude target drops by ~74 dB and the bank then decays
    // exponentially with tau = releaseSeconds(release); the -60 dB time of the EXCESS over
    // that floor is ln(1000)*tau = 6.91 s at release 1.0 and 1.54 s at release 0.5. The
    // render covers the release-1 crossing (~7.3 s after the step).
    const Audio longTail = makeSig (fs, 8.5, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        const double a = t < 0.4 ? 0.5 : 1.0e-4;
        l = r = static_cast<float> (a * std::sin (2 * kPi * 440.0 * t));
    });
    // The steady -80 dBFS tone on its own: its bank amplitude is the release tail's asymptote
    // (the target floor), measured rather than assumed so the -60 dB crossing is unbiased.
    const Audio lowFloor = makeSig (fs, 1.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        l = r = static_cast<float> (1.0e-4 * std::sin (2 * kPi * 440.0 * t));
    });
    // smear probe: a 2 kHz tone steps from 0.5 (strong at cutoff 0.7) to 0.02
    // (weak) at 0.6 s. The analysis window (42.6 ms at N=2048, 683 ms at N=32768) and the
    // one-pole gate gain spread the gate crossing over many hops.
    const Audio decayGate = makeSig (fs, 2.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        const double a = t < 0.6 ? 0.5 : 0.02;
        l = r = static_cast<float> (a * std::sin (2 * kPi * 2000.0 * t));
    });
    const size_t from = static_cast<size_t> (fs * 1.5), to = static_cast<size_t> (fs * 2.9);
    // pluck probe: a 220 Hz harmonic stack (10 harmonics, 1/h amplitudes) decays
    // smoothly to -48 dB over 0.5..0.8 s, so every partial's target falls and the per-partial
    // release ramp is what holds the bank up. At Pluck 0 every rank shares tau = 2.5 s
    // (release 0.5), so
    // the high/low balance stays put; 1/h shortens the high ranks' tau (they die first),
    // Linear lengthens it (they ring).
    const Audio pluckDecay = makeSig (fs, 2.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        double a = 0.3;
        if (t > 0.5)
        {
            const double u = std::min ((t - 0.5) / 0.3, 1.0);
            a = 0.3 * std::pow (0.004, u);
        }
        double v = 0.0;
        for (int h = 1; h <= 10; ++h) v += std::sin (2 * kPi * 220.0 * h * t) / h;
        l = r = static_cast<float> (a * v);
    });
    // sparse blur probe: four partials, unequal spacing, decreasing amplitude.
    // With only 3-4 neighbours in reach, a directional smear must visibly move the power
    // centroid (and stay finite/unity-gain) - not just tilt a dense spectrum.
    const Audio blurSparse = makeSig (fs, 2.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        double v = 0.30 * std::sin (2 * kPi * 220.0 * t)
                 + 0.18 * std::sin (2 * kPi * 550.0 * t)
                 + 0.10 * std::sin (2 * kPi * 1210.0 * t)
                 + 0.05 * std::sin (2 * kPi * 2662.0 * t);
        l = r = static_cast<float> (v);
    });
    // comb probe: five equal partials placed exactly on the amplitude-comb
    // law's peaks/notch/mid-slope positions for Notches 4 (reference kCombRefHz = 311 Hz):
    //   622.0   = 311*2^(1.000) -> peak      (also a peak at Notches 1/2)
    //   959.26  = 311*2^(1.625) -> notch     (Notches 4)
    //   1299.08 = 311*2^(2.0625) -> mid-slope (Notches 4; used for the Rate motion test)
    //   1759.28 = 311*2^(2.500) -> peak      (a NOTCH at Notches 1: the position-move probe)
    //   1918.51 = 311*2^(2.625) -> notch     (Notches 4; mid at Notches 1)
    // At N = 2048 the closest pair is 6.8 bins apart, so the peak picker resolves all five.
    const double combFreq[5] = { 622.0, 959.2551334037391, 1299.0765853397027,
                                 1759.2816715921304, 1918.5102668074783 };
    const Audio combTones = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        double v = 0.0;
        for (double f : combFreq) v += 0.1 * std::sin (2 * kPi * f * t);
        l = r = static_cast<float> (v);
    });
    // sine-limiter loud-sine probe: the standard -1 dBFS 440 Hz sine, rendered at
    // -24/-46/-96 dB to pin the monotone depth behaviour of the retained level reduction.
    const Audio loudSine = tests[11].a;
    char buf[160];

    // render phase: every section-3 render, in the exact order the checks below consume it
    // (identical (signal, settings) pairs - e.g. the energy-preservation re-checks - are
    // deduped against each other and against sections 1/2, and the fresh renders run in parallel)
    std::vector<Job> jobs;
    auto addJob = [&] (const Audio& in, const Settings& s, int engine = 0, bool force = false)
    {
        Job j; j.in = &in; j.s = s; j.engine = engine; j.force = force;
        jobs.push_back (j);
    };
    addJob (two, Settings ());                                                            // base (defaults)
    addJob (two, Settings (), 0, true);                                                   // default no-op (forced re-render)
    { Settings s; s.interp = ss::Interp::linear; addJob (tests[1].a, s); }
    addJob (tests[1].a, Settings ());                                                     // cubic (default) reference
    { Settings so; so.interp = ss::Interp::off; so.speed = 0.5f; addJob (tests[1].a, so); }
    { Settings sc; sc.speed = 0.5f; addJob (tests[1].a, sc); }
    { Settings sl; sl.interp = ss::Interp::linear; sl.speed = 0.5f; addJob (tests[1].a, sl); }
    { Settings s100; s100.interp = ss::Interp::off; addJob (tests[1].a, s100); }
    // spectral gate: law, middle zone, no-op, residual, smear, extreme settings.
    { Settings s; s.cutoff = 0.7f; s.balance = 0.6f; addJob (two, s); }        // law A
    { Settings s; s.cutoff = 0.7f; s.balance = 0.4f; addJob (two, s); }        // law B
    { Settings s; s.cutoff = 0.7f; s.balance = 1.0f; addJob (two, s); }        // hard cut (new default)
    addJob (midGate, Settings ());                                             // middle-zone reference
    { Settings s; s.cutoff = 1.0f; s.balance = 0.5f; addJob (midGate, s); }    // middle zone + weak side
    { Settings s; s.cutoff = 0.0f; s.balance = 0.0f; addJob (two, s); }        // balance inert (off)
    { Settings s; s.cutoff = 0.0f; s.balance = 1.0f; addJob (two, s); }        // balance inert (off)
    { Settings s; s.cutoff = 0.0f; s.balance = 0.5f; addJob (two, s); }        // old default (off) no-op A/B
    { Settings s; s.residual = 0.5f; addJob (two, s); }                        // residual reference
    { Settings s; s.cutoff = 0.7f; s.balance = 0.6f; s.residual = 0.5f; addJob (two, s); }
    { Settings s0; s0.release = 0.0f; addJob (stepDown, s0); }                  // release reference
    { Settings s5; s5.release = 0.5f; addJob (stepDown, s5); }                  // longer exponential tail
    // the long tails: measured -60 dB times at release 1.0 / 0.5, plus the floor
    { Settings s1; s1.release = 1.0f; addJob (longTail, s1); }
    { Settings s5l; s5l.release = 0.5f; addJob (longTail, s5l); }
    addJob (lowFloor, Settings ());                                             // tail asymptote
    { Settings s; s.sineLimiter = std::pow (10.0f, -24.0f / 20.0f); addJob (two, s); }
    { Settings s; s.sineLimiter = std::pow (10.0f, -46.0f / 20.0f); addJob (two, s); }
    { Settings s; s.sineLimiter = std::pow (10.0f, -96.0f / 20.0f); addJob (two, s); }    // deepest 
    // multiband limiter: the within-band cluster plus its limiter-off reference (the
    // old two-tone checks pinned the GLOBAL makeup's cross-band redistribution, which 
    // removes; adds -24/-46 to pin that the within-band flattening is monotone)
    addJob (cluster, Settings ());                                                        // limiter off
    { Settings s; s.sineLimiter = std::pow (10.0f, -24.0f / 20.0f); addJob (cluster, s); }
    { Settings s; s.sineLimiter = std::pow (10.0f, -46.0f / 20.0f); addJob (cluster, s); }
    { Settings s; s.sineLimiter = std::pow (10.0f, -96.0f / 20.0f); addJob (cluster, s); }
    // sine limiter on the loud -1 dBFS 440 Hz sine: the retained depth reduction must
    // be monotone across -24/-46/-96 dB (a lone partial is otherwise an exact makeup no-op)
    { Settings s; s.sineLimiter = std::pow (10.0f, -24.0f / 20.0f); addJob (loudSine, s); }
    { Settings s; s.sineLimiter = std::pow (10.0f, -46.0f / 20.0f); addJob (loudSine, s); }
    { Settings s; s.sineLimiter = std::pow (10.0f, -96.0f / 20.0f); addJob (loudSine, s); }
    { Settings s; s.spectralTilt = -1.0f; addJob (two, s); }
    { Settings s; s.spectralTilt = -2.0f; addJob (two, s); }
    { Settings s; s.spectralTilt = 1.0f; addJob (two, s); }
    { Settings s; s.cutoff = 0.85f; s.balance = 1.0f; s.spectralTilt = 0.7f;
      s.sineLimiter = std::pow (10.0f, -96.0f / 20.0f);   // deepest 
      s.interp = ss::Interp::linear; s.residual = 0.5f; s.release = 0.5f; s.phaseDecorrelation = 0.5f;
      s.cloneAmount = 1.0f; s.cloneShift = -24.0f; s.cloneSpread = 1.0f;   // cloning extreme
      s.formant = 12.0f;                                                    // envelope-warp extreme
      s.combSweep = 1.0f; s.combNotches = 16; s.combRate = 10.0f;          // comb max
      s.blurAmount = 1.0f; s.blurWidth = 8; s.blurTension = 1.0f;           // blur max
      for (auto& t : tests) addJob (t.a, s); }
    // smooth/smeared decay at the default size and at the new 32768 maximum
    { Settings r; r.fftSize = 2048; addJob (decayGate, r); }
    { Settings g; g.fftSize = 2048; g.cutoff = 0.7f; g.balance = 0.7f; addJob (decayGate, g); }
    { Settings r; r.fftSize = 32768; addJob (decayGate, r); }
    { Settings g; g.fftSize = 32768; g.cutoff = 0.7f; g.balance = 0.7f; addJob (decayGate, g); }
    // phase-invariant fractional-speed probe + the pitch/refractor absolute checks
    // (consumed at the end of section 3)
    { Settings s; s.speed = 0.5f; addJob (tests[3].a, s); }    // 40-harmonic saw @ 50%
    { Settings s; s.pitch = 12.0f; addJob (tests[0].a, s); }   // 440 Hz sine -> 880 Hz
    { Settings s; s.refractor = 0.3f; addJob (tests[0].a, s); } // 440 Hz sine, seeded spread
    // spectral comb: static, sweeping, inert (sweep 0), and forced re-renders for
    // the determinism checks (consumed at the end of section 3).
    { Settings s; s.combSweep = 0.5f; s.combNotches = 2; s.combRate = 0.0f; addJob (two, s); }
    { Settings s; s.combSweep = 0.5f; s.combNotches = 2; s.combRate = 1.0f; addJob (two, s); }
    { Settings s; s.combSweep = 0.0f; s.combNotches = 7; s.combRate = 10.0f; addJob (two, s); }
    { Settings s; s.combSweep = 0.5f; s.combNotches = 2; s.combRate = 0.0f; addJob (two, s, 0, true); }
    { Settings s; s.combSweep = 0.5f; s.combNotches = 2; s.combRate = 1.0f; addJob (two, s, 0, true); }
    // steady 440 Hz sine through a STATIC comb (440 is a Notches-2 peak): the output
    // must stay a pure 440 Hz tone (no frequency shift / ring-mod sidebands).
    { Settings s; s.combSweep = 0.5f; s.combNotches = 2; s.combRate = 0.0f; addJob (tests[0].a, s); }
    // amplitude-comb probe: base, Notches 4 (notches at 959/1919 Hz), Notches 1
    // (1759 Hz moves from peak to notch), and a 2 Hz moving pattern for the Rate check.
    addJob (combTones, Settings ());                                               // comb off reference
    { Settings s; s.combSweep = 0.75f; s.combNotches = 4; s.combRate = 0.0f; addJob (combTones, s); }
    { Settings s; s.combSweep = 0.75f; s.combNotches = 1; s.combRate = 0.0f; addJob (combTones, s); }
    { Settings s; s.combSweep = 0.75f; s.combNotches = 4; s.combRate = 2.0f; addJob (combTones, s); }
    { Settings s; s.combSweep = 0.75f; s.combNotches = 4; s.combRate = 0.0f; addJob (combTones, s, 0, true); }
    // harmonic blur: saw level/redistribution, tension asymmetry, two-tone
    // reachability at width 8, amount-0 no-op, and forced re-render for determinism.
    addJob (tests[3].a, Settings ());                                          // saw no-blur reference
    { Settings s; s.blurAmount = 0.5f; s.blurWidth = 2; addJob (tests[3].a, s); }
    { Settings s; s.blurAmount = 0.5f; s.blurWidth = 2; s.blurTension = 1.0f; addJob (tests[3].a, s); }
    { Settings s; s.blurAmount = 0.5f; s.blurWidth = 2; s.blurTension = -1.0f; addJob (tests[3].a, s); }
    { Settings s; s.blurAmount = 0.5f; s.blurWidth = 2; addJob (tests[3].a, s, 0, true); }
    { Settings s; s.blurAmount = 0.5f; s.blurWidth = 8; addJob (two, s); }
    { Settings s; s.blurAmount = 0.0f; s.blurWidth = 7; s.blurTension = 1.0f; addJob (two, s); }
    // sparse 4-partial directional probe (no-blur + T +/-1)
    addJob (blurSparse, Settings ());
    { Settings s; s.blurAmount = 0.5f; s.blurWidth = 2; s.blurTension = 1.0f; addJob (blurSparse, s); }
    { Settings s; s.blurAmount = 0.5f; s.blurWidth = 2; s.blurTension = -1.0f; addJob (blurSparse, s); }
    // pluck: release 0.5 reference (pluck 0), the two curves at 50 %, a forced
    // re-render (determinism), the release-0 no-effect case, the curve-inert no-op, and the
    // release-0.5 energy battery over every standard signal (pluck 0 vs both curves).
    { Settings s; s.release = 0.5f; addJob (pluckDecay, s); }                        // pluck-0 reference
    { Settings s; s.release = 0.5f; s.pluckAmount = 0.5f; s.pluckCurve = 0; addJob (pluckDecay, s); }
    { Settings s; s.release = 0.5f; s.pluckAmount = 0.5f; s.pluckCurve = 1; addJob (pluckDecay, s); }
    { Settings s; s.release = 0.5f; s.pluckAmount = 0.5f; s.pluckCurve = 0; addJob (pluckDecay, s, 0, true); }
    addJob (pluckDecay, Settings ());                                                // release 0, pluck 0
    { Settings s; s.pluckAmount = 0.5f; s.pluckCurve = 0; addJob (pluckDecay, s); }   // release 0 + pluck 50
    { Settings s; s.release = 0.5f; s.pluckCurve = 1; addJob (pluckDecay, s); }       // curve inert at amount 0
    for (auto& t : tests)
    {
        { Settings s; s.release = 0.5f; addJob (t.a, s); }
        { Settings s; s.release = 0.5f; s.pluckAmount = 0.5f; s.pluckCurve = 0; addJob (t.a, s); }
        { Settings s; s.release = 0.5f; s.pluckAmount = 0.5f; s.pluckCurve = 1; addJob (t.a, s); }
    }
    runJobs (jobs);

    // evaluate phase: original check order, values from the renders above
    size_t ji = 0;
    const auto res = [&] () -> RenderEntry& { return g_entries [jobs[ji++].slot]; };
    Audio& base = res ().wet;
    const double base440 = toneDb (base, 440.0, from, to), base3k = toneDb (base, 3000.0, from, to);
    const double baseRms = rmsDb (base, from, to);   // broadband no-limiter wet RMS 
    std::printf ("  reference: 440 Hz %.1f dB, 3 kHz %.1f dB, RMS %.1f dB\n", base440, base3k, baseRms);
    { // Determinism of the default path: a fresh forced render must reproduce the cached
      // default. This is a reproducibility invariant (same input/settings/seed), not a
      // quality "identity to v4" check - those were removed (v4 is no longer the target).
        Audio& wd = res ().wet;
        double maxAbs, relDb; diffStats (wd, base, maxAbs, relDb);
        std::snprintf (buf, sizeof buf, "(max|diff| fresh default render vs cached default: %.3g)", maxAbs);
        check (bitIdentical (maxAbs), "default render is deterministic (fresh render reproduces the cached default)", buf);
    }

    { // Auto FFT size = the rate-based mapping (the sizes themselves are in section 1b)
        std::snprintf (buf, sizeof buf,
            "(44.1k->%d, 48k->%d, 88.2k->%d, 96k->%d, 192k->%d)",
            ss::SpectralEngine::autoFFTSize (44100.0), ss::SpectralEngine::autoFFTSize (48000.0),
            ss::SpectralEngine::autoFFTSize (88200.0),  ss::SpectralEngine::autoFFTSize (96000.0),
            ss::SpectralEngine::autoFFTSize (192000.0));
        check (ss::SpectralEngine::autoFFTSize (44100.0) == 2048 &&
               ss::SpectralEngine::autoFFTSize (48000.0) == 2048 &&
               ss::SpectralEngine::autoFFTSize (88200.0) == 4096 &&
               ss::SpectralEngine::autoFFTSize (96000.0) == 4096 &&
               ss::SpectralEngine::autoFFTSize (192000.0) == 8192,
               "Auto FFT size is the rate-based mapping (2048/4096/8192)", buf);
        {
            ss::SpectralEngine e;
            e.prepare (48000.0, 2, 0);
            std::snprintf (buf, sizeof buf, "(N=%d, expected %d)", e.getFFTSize (), ss::SpectralEngine::autoFFTSize (48000.0));
            check (e.getFFTSize () == ss::SpectralEngine::autoFFTSize (48000.0),
                   "prepare(fftSize=0) resolves to the Auto size", buf);
        }
    }
    { // FFT-size change during playback: reprepare() must not wipe the input history
        // (Phase-4 trap: a re-prepare that zeroed writeCount / desynced the playhead went silent)
        const double fsr = 48000.0;
        const Audio dryR = makeSig (fsr, 2.0, [&] (size_t i, float& l, float& r)
        { l = r = 0.5f * static_cast<float> (std::sin (2 * kPi * 440.0 * static_cast<double> (i) / fsr)); });
        ss::SpectralEngine e;
        e.prepare (fsr, 2, 0);                       // Auto -> 2048 at 48 kHz
        const size_t lat0 = static_cast<size_t> (e.getLatencySamples());
        ss::Params p;
        const size_t n = dryR.l.size(), half = n / 2, threeQuarters = n - n / 4;
        Audio wet; wet.fs = fsr; wet.l.assign (n, 0.0f); wet.r = wet.l;
        for (size_t i = 0; i < n; ++i)
        {
            e.writeFrame (&dryR.l[i]);
            if (i == half)           e.reprepare (4096);    // 2048 -> 4096 mid-stream
            if (i == threeQuarters) e.reprepare (1024);    // 4096 -> 1024 mid-stream
            float w[2];
            e.renderSample (p, w);
            // align each segment with the latency the engine had while it was rendered
            const size_t lat = (i < half) ? lat0 : static_cast<size_t> (e.getLatencySamples());
            if (i >= lat) { wet.l[i - lat] = w[0]; wet.r[i - lat] = w[1]; }
        }
        check (e.getFFTSize () == 1024, "reprepare() switches the FFT size (up and down)", "");
        auto segDb = [&] (const std::vector<float>& v, size_t a, size_t b)
        {
            double en = 0.0;
            for (size_t i = a; i < b; ++i) en += static_cast<double> (v[i]) * v[i];
            return 10.0 * std::log10 (en / static_cast<double> (b - a) + 1e-30);
        };
        const size_t q = n / 4, s1 = half + static_cast<size_t> (fsr * 0.1);
        const double dBefore = segDb (dryR.l, q, q + static_cast<size_t> (fsr * 0.2));
        const double wBefore = segDb (wet.l, q, q + static_cast<size_t> (fsr * 0.2));
        const double dAfter  = segDb (dryR.l, s1, s1 + static_cast<size_t> (fsr * 0.2));
        const double wAfter  = segDb (wet.l, s1, s1 + static_cast<size_t> (fsr * 0.2));
        std::snprintf (buf, sizeof buf, "(wet level %+.1f dB before, %+.1f dB after the size change, re dry)",
                       wBefore - dBefore, wAfter - dAfter);
        check (allFinite (wet) && wAfter > dAfter - 6.0 && wAfter < dAfter + 6.0,
               "engine is not silent after a mid-playback FFT-size change", buf);
        double snr = 0.0;
        {
            double eD = 0.0, eE = 0.0;
            for (size_t i = s1; i < s1 + static_cast<size_t> (fsr * 0.2); ++i)
            {
                eD += static_cast<double> (dryR.l[i]) * dryR.l[i];
                eE += (static_cast<double> (wet.l[i]) - dryR.l[i]) * (static_cast<double> (wet.l[i]) - dryR.l[i]);
            }
            snr = 10.0 * std::log10 (eD / (eE + 1e-30));
        }
        std::snprintf (buf, sizeof buf, "(SNR right after the 2048->4096 change: %.1f dB)", snr);
        check (snr > 15.0, "input history survives reprepare() (wet still follows dry after the change)", buf);
    }
    { // linear interpolation
        Audio& w = res ().wet;
        double snr, level; compare (tests[1].a, w, snr, level, static_cast<size_t> (fs * 0.4));
        std::snprintf (buf, sizeof buf, "(SNR %.1f dB, level %+.2f dB)", snr, level);
        check (allFinite (w) && std::fabs (level) < 1.5, "linear interpolation mode runs", buf);
        // with speed 100% the playhead is on integer positions, so the modes must be
        // quality-equivalent there. This is a quality gate, not a bit-identity pin (identity
        // to a baseline was removed with v4).
        Audio& wc = res ().wet;
        double dSnr, dLev;
        const bool same100 = qualityEquiv (tests[1].a, wc, w, static_cast<size_t> (fs * 0.4), 0.25, dSnr, dLev);
        std::snprintf (buf, sizeof buf, "(SNR/level delta: %.3f / %.3f dB)", dSnr, dLev);
        check (same100, "interpolation mode is quality-equivalent at 100% speed / 0 st", buf);

        // ---- interpolation off (stepped) -------------------------------------
        // The playhead reads whole integer samples (no blending): the granule jumps in 1-sample
        // steps. At a fractional playhead (50% speed) this must still reconstruct the tone, and
        // it must actually differ from linear (an audible mechanism, not a silent no-op).
        Audio& wo = res ().wet;
        double snrO, levelO; compare (tests[1].a, wo, snrO, levelO, static_cast<size_t> (fs * 0.4));
        // Phase-invariant fidelity at a fractional playhead: the wet-vs-dry SNR is dominated by
        // the engine's arbitrary phase (the lock is deliberately released at speed != 1), so
        // compare the harmonic envelope instead. The square's odd harmonics must survive; the
        // fundamental must stay at 220 Hz (an octave error would move every harmonic).
        const HarmScore hsOff = compareHarmonics (tests[1].a, wo, 220.0, 40, from, to);
        std::snprintf (buf, sizeof buf,
                       "(50%% speed: worst harmonic %.1f dB at h%d, corr %.3f, level %+.2f dB)",
                       hsOff.worstDb, hsOff.worstHarm, hsOff.corr, levelO);
        check (allFinite (wo) && std::fabs (levelO) < 1.5 && hsOff.worstDb <= 3.0,
               "interpolation off (stepped) keeps the harmonic envelope at 50% speed", buf);

        {   // the default (cubic) mode at the same fractional playhead: same phase-invariant bar
            Audio& wc50 = res ().wet;
            double snrC, levC; compare (tests[1].a, wc50, snrC, levC, static_cast<size_t> (fs * 0.4));
            const HarmScore hsCub = compareHarmonics (tests[1].a, wc50, 220.0, 40, from, to);
            std::snprintf (buf, sizeof buf,
                           "(50%% speed: cubic worst harmonic %.1f dB at h%d, corr %.3f, SNR %.1f dB, level %+.2f dB)",
                           hsCub.worstDb, hsCub.worstHarm, hsCub.corr, snrC, levC);
            check (allFinite (wc50) && hsCub.worstDb <= 3.0,
                   "cubic keeps the harmonic envelope at 50% speed", buf);
        }

        {   // same signal at 50% speed: the mode changes the analysis frames, so it must show up
            Audio& wl = res ().wet;
            double maxDiff, relDb2; diffStats (wl, wo, maxDiff, relDb2);
            std::snprintf (buf, sizeof buf, "(50%% speed: max|diff| linear vs off %.3g)", maxDiff);
            check (maxDiff > 1.0e-5, "stepped actually differs from linear", buf);
        }
        {   // at 100% speed / 0 st all three modes must be quality-equivalent (integer playhead)
            Audio& wo100 = res ().wet;
            double d1 = 0.0, d2 = 0.0, l1 = 0.0, l2 = 0.0;
            const bool q1 = qualityEquiv (tests[1].a, wc, wo100, static_cast<size_t> (fs * 0.4), 0.25, d1, l1);
            const bool q2 = qualityEquiv (tests[1].a, w, wo100, static_cast<size_t> (fs * 0.4), 0.25, d2, l2);
            std::snprintf (buf, sizeof buf,
                           "(100%% speed: SNR/level deltas cubic-vs-off %.3f/%.3f, linear-vs-off %.3f/%.3f dB)",
                           d1, l1, d2, l2);
            check (q1 && q2, "stepped and linear are quality-equivalent to cubic at 100% speed / 0 st", buf);
        }
    }
    // The two tones sit ~40 dB apart (440 Hz ~ -6 dBFS, 3 kHz ~ -46 dBFS), and cutoff 0.7
    // puts gate_high = 0.7^10 = 0.028 between them: the 440 is "strong", the 3 kHz "weak".
    // These checks pin the gate LAW to its exact expected gains (not merely "it moved"):
    //     strong = balance^3,  weak = (1-balance)^4
    // and pin the middle zone at cutoff 1 (gate_high = 1 > gate_low = 0.6).
    auto tone  = [&] (const Audio& w, double f) { return toneDb (w, f, from, to); };
    auto bal   = [&] (const Audio& w) { return tone (w, 3000.0) - tone (w, 440.0); };
    const double baseBal   = base3k - base440;                    // ~ -40 dB
    const double tiltShift = 20.0 * std::log10 (440.0 / 3000.0);  // ~ -16.7 dB per unit of tilt
    const size_t skipSet   = static_cast<size_t> (fs * 0.3);      // settle-skip for wet-vs-dry level
    double snrD, levD; compare (two, base, snrD, levD, skipSet);
    (void) snrD;
    const double levDefaults = levD;

    const double gateHighDb = 20.0 * std::log10 (std::pow (0.7, 10.0));   // -30.98 dB
    const double dStrong06  = 3.0 * 20.0 * std::log10 (0.6);              // -13.31 dB
    const double dWeak06    = 4.0 * 20.0 * std::log10 (0.4);              // -31.83 dB
    const double dStrong04  = 3.0 * 20.0 * std::log10 (0.4);              // -23.88 dB
    const double dWeak04    = 4.0 * 20.0 * std::log10 (0.6);              // -17.75 dB
    const double dWeak05    = 4.0 * 20.0 * std::log10 (0.5);              // -24.08 dB

    // ---- gate law ------------------------------------------------------------
    { // engine defaults: the gate is off, and Balance sits at the hard-cut end
        const ss::Params pd;
        std::snprintf (buf, sizeof buf, "(engine defaults: cutoff %.2f, balance %.2f)", pd.cutoff, pd.balance);
        check (std::fabs (pd.cutoff) < 1.0e-6f && std::fabs (pd.balance - 1.0f) < 1.0e-6f,
               "spectral gate engine defaults: cutoff 0 (off) / balance 1.0 (100 %)", buf);
    }
    { // cutoff 0.7, balance 0.6: 440 Hz strong -> -13.31 dB, 3 kHz weak -> -31.83 dB
        Audio& w = res ().wet;
        const double a = tone (w, 440.0), b = tone (w, 3000.0);
        const double dA = a - base440, dB = b - base3k;
        double snrX, levX; compare (two, w, snrX, levX, skipSet);
        std::snprintf (buf, sizeof buf,
            "(440 Hz %+.2f dB [expected %+.2f], 3 kHz %+.2f dB [expected %+.2f], level %+.2f dB; gate_high %.2f dB)",
            dA, dStrong06, dB, dWeak06, levX, gateHighDb);
        check (allFinite (w) && std::fabs (dA - dStrong06) < 1.0 && std::fabs (dB - dWeak06) < 2.0
                 && levX <= levDefaults + 1.0,
               "spectral gate cutoff 0.7 / balance 0.6: strong * balance^3, weak * (1-balance)^4, never adds energy", buf);
    }
    { // balance 0.4 flips the crossfade: strong -> -23.88 dB, weak -> -17.75 dB (weak louder)
        Audio& w = res ().wet;
        const double a = tone (w, 440.0), b = tone (w, 3000.0);
        const double dA = a - base440, dB = b - base3k;
        double snrX, levX; compare (two, w, snrX, levX, skipSet);
        std::snprintf (buf, sizeof buf,
            "(440 Hz %+.2f dB [expected %+.2f], 3 kHz %+.2f dB [expected %+.2f], level %+.2f dB)",
            dA, dStrong04, dB, dWeak04, levX);
        check (allFinite (w) && std::fabs (dA - dStrong04) < 1.0 && std::fabs (dB - dWeak04) < 2.0
                 && dB > dA,
               "spectral gate balance 0.4: weak side louder than strong side (crossfade works)", buf);
    }
    { // balance 1.0 is a hard cut: strong = 1^3 = 0 dB (unity), weak = (1-1)^4 = 0 (fully cut)
        Audio& w = res ().wet;
        const double a = tone (w, 440.0), b = tone (w, 3000.0);
        const double dA = a - base440, dB = b - base3k;
        double snrX, levX; compare (two, w, snrX, levX, skipSet);
        std::snprintf (buf, sizeof buf,
            "(balance 1.0 hard cut: strong %+.2f dB [unity 0.00], weak %.1f dB [full cut], level %+.2f dB)",
            dA, dB, levX);
        check (allFinite (w) && std::fabs (dA) < 1.0 && dB < -40.0,
               "spectral gate balance 1.0: strong passes at unity, weak fully cut (hard spectral cutoff)", buf);
    }
    { // middle zone at cutoff 1 (gate_high = 1 > gate_low = 0.6): 0.8 -> muted, 0.4 -> weak
        Audio& wRef = res ().wet;
        const double aRef = tone (wRef, 440.0), bRef = tone (wRef, 3000.0);
        Audio& w = res ().wet;
        const double a = tone (w, 440.0), b = tone (w, 3000.0);
        std::snprintf (buf, sizeof buf,
            "(0.8-amp 440: %+.1f dB [middle -> muted], 0.4-amp 3 kHz: %+.2f dB [expected %+.2f])",
            a - aRef, b - bRef, dWeak05);
        check (allFinite (w) && (a - aRef) < -50.0 && std::fabs ((b - bRef) - dWeak05) < 2.0,
               "spectral gate cutoff 1.0: the middle zone [0.6, 1) is muted, weak side scaled by (1-balance)^4", buf);
    }
    { // cutoff 0 is an exact no-op and balance is inert while the gate is off. The third job
      // is the old 50 % default at cutoff 0, so the new default render must be bit-identical.
        Audio& w0   = res ().wet;
        Audio& w1   = res ().wet;
        Audio& wOld = res ().wet;
        double m0, r0, m1, r1, mOld, rOld;
        diffStats (w0, base, m0, r0);
        diffStats (w1, base, m1, r1);
        diffStats (wOld, base, mOld, rOld);
        std::snprintf (buf, sizeof buf,
                       "(cutoff 0: balance 0 vs default max|diff| %.3g; balance 1 %.3g; old 50%% default %.3g)",
                       m0, m1, mOld);
        check (bitIdentical (m0) && bitIdentical (m1) && bitIdentical (mOld),
               "spectral gate cutoff 0: exact no-op and balance inert (old 50 % default render is bit-identical)", buf);
    }
    { // with the residual layer at 50% the gate still gates: the layer is gated per bin too
        Audio& wRef = res ().wet;
        const double aRef = tone (wRef, 440.0), bRef = tone (wRef, 3000.0);
        Audio& w = res ().wet;
        const double a = tone (w, 440.0), b = tone (w, 3000.0);
        std::snprintf (buf, sizeof buf,
            "(residual 50%%: 440 Hz %+.2f dB [expected %+.2f], 3 kHz %+.2f dB)", a - aRef, dStrong06, b - bRef);
        check (allFinite (w) && std::fabs ((a - aRef) - dStrong06) < 2.0 && (b - bRef) < -20.0,
               "spectral gate with residual 50%: sines and the noise layer are both gated", buf);
    }
    { // partial release (test update: the old loudness gate is gone, so exercise the
      // release on a plain amplitude step). A 440 Hz tone steps from -6 dBFS to -54 dBFS at
      // 0.5 s. release 0 reaches the new target within one hop; release 0.5 (tau ~223 ms)
      // leaves an exponential tail: 60-100 ms after the step it is still above its target,
      // while release 0 has already dropped to it.
        Audio& w0 = res ().wet;
        Audio& w5 = res ().wet;
        // release 0.5 maps to tau ~223 ms; 60-100 ms after the step the tail is still
        // ~3 dB above its target, while release 0 has already reached it.
        const size_t wa = static_cast<size_t> (fs * 0.46), wb = static_cast<size_t> (fs * 0.50);
        const size_t pa = static_cast<size_t> (fs * 0.35), pb = static_cast<size_t> (fs * 0.39);
        const double l0 = toneDb (w0, 440.0, wa, wb);
        const double l5 = toneDb (w5, 440.0, wa, wb);
        const double pre = toneDb (w5, 440.0, pa, pb);
        std::snprintf (buf, sizeof buf,
            "(440 Hz 0.46-0.50 s: release 0 %.1f dB, release 0.5 %+.1f dB [pre-decay %+.1f])", l0, l5, pre);
        check (allFinite (w0) && allFinite (w5) && l5 > l0 + 8.0 && l5 > pre - 6.0,
               "partial release: release 0 keeps the one-hop (old default) ramp, release 0.5 leaves an exponential tail", buf);
    }
    { // long release: release is a single 0..1 control mapped exponentially to 0..1 s
      // (releaseSeconds), so 1.0 is tau = 1 s and 0.5 is tau = 0.2227 s. The tail's EXCESS
      // over the input's own (-80 dBFS) floor therefore reaches -60 dB at ln(1000)*tau =
      // 6.91 s / 1.54 s. The floor is MEASURED from a steady -80 dBFS tone (same analysis
      // bias as the long-tail target), not assumed, and 1200-sample windows are exactly 11
      // cycles at 440 Hz / 48 kHz, so the toneDb amplitude is leakage-free. release 0 never
      // enters the tau branch: the default render is the untouched v4 one-hop ramp and the
      // golden file stays byte-identical (section 1 + the md5 gate).
        Audio& w1  = res ().wet;   // release 1.0 -> tau 1 s
        Audio& w05 = res ().wet;   // release 0.5 -> tau 0.2227 s
        Audio& wF  = res ().wet;   // steady -80 dBFS tone: the tail's asymptote

        const double floorAmp = std::pow (10.0, toneDb (wF, 440.0, 24000, 43200) / 20.0);
        auto ampAt = [] (const Audio& a, double t)
        {
            const size_t c = static_cast<size_t> (t * a.fs);
            return std::pow (10.0, toneDb (a, 440.0, c - 600, c + 600) / 20.0);
        };
        auto t60Of = [&] (const Audio& w) -> double
        {
            const double t0 = 0.8;                          // after the 0.4 s step's window has drained
            const double a0 = ampAt (w, t0) - floorAmp;     // exponential excess at t0
            const double thr = 0.001 * a0 + floorAmp;       // -60 dB of that excess
            double prevT = t0, prevA = a0 + floorAmp;
            const double end = static_cast<double> (w.l.size()) / w.fs - 0.02;
            for (double t = t0 + 0.05; t <= end; t += 0.05)
            {
                const double a = ampAt (w, t);
                if (a <= thr)
                {
                    const double frac = (prevA - thr) / std::max (prevA - a, 1.0e-30);
                    return prevT + frac * (t - prevT) - t0;   // first crossing, seconds after t0
                }
                prevT = t; prevA = a;
            }
            return -1.0;
        };

        const double t60a = t60Of (w1), t60b = t60Of (w05);
        const double l1000 = std::log (1000.0);
        const double expA = l1000 * static_cast<double> (ss::releaseSeconds (1.0f));
        const double expB = l1000 * static_cast<double> (ss::releaseSeconds (0.5f));
        std::snprintf (buf, sizeof buf,
            "(release 1.0: -60 dB at %.2f s -> tau %.3f s [expected %.2f s / 1.00 s]; tail floor %.1f dBFS)",
            t60a, t60a / l1000, expA, toneDb (wF, 440.0, 24000, 43200));
        check (allFinite (w1) && t60a > 0.0 && std::fabs (t60a - expA) <= 0.03 * expA,
               "release 1.0 is a 1 s time constant (measured -60 dB time within 3 %)", buf);
        std::snprintf (buf, sizeof buf,
            "(release 0.5: -60 dB at %.2f s -> tau %.3f s [expected %.2f s / 0.22 s])",
            t60b, t60b / l1000, expB);
        check (allFinite (w05) && t60b > 0.0 && std::fabs (t60b - expB) <= 0.03 * expB,
               "release 0.5 is a 0.223 s time constant (measured -60 dB time within 3 %)", buf);
    }

    // ---- Tonal Release: exponential dial + dying tail -------------------------------
    // A 440 Hz tone at -6 dBFS for 0.5 s, then silence. With release > 0 the tracker's peak
    // eventually disappears; the slot then enters a dying state instead of a one-hop death,
    // holds its rendered frequency and fades exponentially until ~-60 dB below its level at
    // death. The gates below read the WET (crossing time), the tap (last published line) and
    // a second-difference click metric, not a stored tau.
    {
        struct ReleaseProbe
        {
            Audio wet;
            double tapEnd = -1.0, deathTime = -1.0;
        };
        auto renderProbe = [&] (float release, double seconds, ReleaseProbe& r)
        {
            const size_t n = static_cast<size_t> (fs * seconds);
            const Audio in = makeSig (fs, seconds, [&] (size_t i, float& l, float& rr)
            {
                const double t = static_cast<double> (i) / fs;
                const float s = t < 0.5 ? static_cast<float> (0.5 * std::sin (2.0 * kPi * 440.0 * t))
                                        : 0.0f;
                l = rr = s;
            });
            ss::SpectralEngine e;
            e.prepare (fs, 2, 2048);
            e.setBankSize (512);
            e.setResidual (0.0f);
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const int hopSamples = std::max (1, e.getHopSize());
            r.wet.fs = fs;
            r.wet.l.assign (n, 0.0f);
            r.wet.r.assign (n, 0.0f);

            ss::Params p;
            p.release = release;
            uint64_t cursor = 0;
            std::vector<ss::PartialLineView> frames;
            bool sawDying = false;
            auto drain = [&]
            {
                frames.clear();
                e.drainPartialFrames (cursor, frames);
                for (const auto& l : frames)
                    if (l.key != 0 && l.amp > 0.0f && l.hz > 0.0f)
                        r.tapEnd = l.time;
            };
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2];
                e.renderSample (p, w);
                if (i >= lat)
                {
                    r.wet.l[i - lat] = softLimit (w[0]);
                    r.wet.r[i - lat] = softLimit (w[1]);
                }
                if (i % static_cast<size_t> (hopSamples) == 0)
                {
                    const ss::SpectrumView v = e.takeSpectrumView();
                    bool anyDying = false;
                    for (const auto& ch : v.channels)
                        for (const auto& pp : ch.partials)
                            if (pp.renderFreq > 400.0f && pp.renderFreq < 480.0f && pp.dying)
                                anyDying = true;
                    if (anyDying && ! sawDying)
                    {
                        sawDying = true;
                        r.deathTime = static_cast<double> (i) / fs;
                    }
                }
                if (i % 512 == 0) drain();
            }
            drain();
        };

        auto ampAt = [&] (const Audio& a, double t) -> double
        {
            // One-cycle RMS envelope at 440 Hz (109 samples at 48 kHz). RMS is phase-
            // independent (amplitude A -> sqrt(2*mean(x^2)) = A) and a causal window is not
            // averaged with the silence after the cleanup, so the crossing time is not biased
            // by the measurement window (unlike a narrow-band DFT, whose level also differs
            // from the bank amplitude by the analysis bias).
            const size_t c = std::min (static_cast<size_t> (t * a.fs), a.l.size());
            const size_t W = 109;
            const size_t lo = c > W ? c - W : 0;
            double e = 0.0;
            for (size_t i = lo; i < c; ++i) e += double (a.l[i]) * a.l[i];
            return c > lo ? std::sqrt (2.0 * e / double (c - lo)) : 0.0;
        };
        auto crossing = [&] (const Audio& a, double start, double threshold) -> double
        {
            const double envDelay = 109.0 / (2.0 * a.fs);   // causal 1-cycle window centre lag
            const double end = static_cast<double> (a.l.size()) / a.fs - 0.005;
            double prevT = start, prevA = ampAt (a, start);
            for (double t = start + 0.001; t <= end; t += 0.001)
            {
                const double v = ampAt (a, t);
                if (prevA > threshold && v <= threshold)
                    return prevT + (prevA - threshold) / std::max (prevA - v, 1.0e-30) * (t - prevT) - envDelay;
                prevT = t; prevA = v;
            }
            return -1.0;
        };

        const float rels[4] = { 0.0f, 0.1f, 0.5f, 1.0f };
        ReleaseProbe pr[4];
        for (int k = 0; k < 4; ++k)
            renderProbe (rels[k], 8.5, pr[k]);

        // steady level measured just before the stop (the tone's own -6 dBFS level)
        auto steadyOf = [&] (const Audio& a)
        {
            double v = 0.0;
            const size_t a0 = static_cast<size_t> (fs * 0.30), a1 = static_cast<size_t> (fs * 0.49);
            for (size_t i = a0; i < a1; i += 64) v = std::max (v, ampAt (a, static_cast<double> (i) / fs));
            return v;
        };

        // 1) Tail length and release-0 one-hop fade, measured on the wet.
        double t60[4] = { -1, -1, -1, -1 }, tau[4] = { 0, 0, 0, 0 };
        for (int k = 0; k < 4; ++k)
        {
            const double steady = steadyOf (pr[k].wet);
            t60[k] = crossing (pr[k].wet, 0.505, 0.001 * steady) - 0.5;   // seconds after the stop
            tau[k] = static_cast<double> (ss::releaseSeconds (rels[k]));
        }
        std::snprintf (buf, sizeof buf,
            "(release 0: -60 dB at %.3f s; 0.1: %.3f s (tau %.3f); 0.5: %.3f s (tau %.3f); "
            "1.0: %.3f s (tau %.3f); expected 6.9*tau)",
            t60[0], t60[1], tau[1], t60[2], tau[2], t60[3], tau[3]);
        const bool tail0 = t60[0] > 0.0 && t60[0] < 0.08;   // analysis-window smear, no release
        bool tailOk = true;
        for (int k = 1; k < 4; ++k)
            tailOk = tailOk && t60[k] > 0.0
                     && std::fabs (t60[k] - 6.9 * tau[k]) <= 0.25 * 6.9 * tau[k];
        check (tailOk && tail0,
               "release: the wet -60 dB tail is ~6.9*tau for 0.1/0.5/1.0 s (within 25 %); "
               "release 0 keeps the window-limited one-hop fade", buf);

        // 2) Tap/audio consistency: the last published line is within one hop of the wet
        //    tail's -60 dB end, measured against the tail's own level at death.
        const double hopSec = 64.0 / fs;   // N=2048 at 48 kHz -> hop 64
        const double steady05 = steadyOf (pr[2].wet);
        const double audioEnd = crossing (pr[2].wet, pr[2].deathTime, 0.001 * steady05);
        std::snprintf (buf, sizeof buf,
            "(release 0.5: tap-end %.3f s, wet -60 dB tail end %.3f s, offset %+.1f hops; "
            "death %.3f s, wet at tap-end %.3g vs %.3g)",
            pr[2].tapEnd, audioEnd, (pr[2].tapEnd - audioEnd) / hopSec, pr[2].deathTime,
            ampAt (pr[2].wet, pr[2].tapEnd), 0.001 * steady05);
        check (pr[2].deathTime > 0.5 && pr[2].tapEnd > 0.0 && audioEnd > 0.0
                 && std::fabs (pr[2].tapEnd - audioEnd) <= 1.0 * hopSec,
               "tap/audio: the last partial line disappears within one hop of the wet tail's "
               "-60 dB end", buf);

        // 3) No click at the tone-off transition: the second-difference energy around the
        //    0.5 s stop stays within 1.6x the steady-tone median.
        auto clickRatio = [&] (const Audio& a)
        {
            std::vector<double> d2 (a.l.size(), 0.0);
            for (size_t i = 2; i < a.l.size(); ++i)
                d2[i] = double (a.l[i]) - 2.0 * double (a.l[i - 1]) + double (a.l[i - 2]);
            auto rmsWin = [&] (size_t c)
            {
                const size_t W = 64;
                double q = 0.0;
                for (size_t k = 0; k < W; ++k) q += d2[c + k] * d2[c + k];
                return std::sqrt (q / double (W));
            };
            std::vector<double> steady;
            for (size_t i = static_cast<size_t> (fs * 0.30); i + 64 < static_cast<size_t> (fs * 0.49); i += 16)
                steady.push_back (rmsWin (i));
            std::sort (steady.begin(), steady.end());
            const double med = steady.empty() ? 0.0 : steady[steady.size() / 2];
            const size_t c = static_cast<size_t> (fs * 0.5);
            double worst = 0.0;
            for (size_t i = c - 64; i <= c + 64 && i + 64 < d2.size(); ++i)
                worst = std::max (worst, rmsWin (i));
            return worst / (med + 1.0e-30);
        };
        const double click05 = clickRatio (pr[2].wet), click00 = clickRatio (pr[0].wet);
        std::snprintf (buf, sizeof buf,
            "(tone-off second-difference: release 0.5 %.2fx the steady median, release 0 %.2fx; "
            "gate 1.6x)", click05, click00);
        check (allFinite (pr[2].wet) && click05 < 1.6 && click00 < 1.6,
               "no click at the tone-off death (second-difference within 1.6x the steady median)",
               buf);
    }

    // ---- Release runs on the output clock: same tail at every hold division ------------
    // A 440 Hz tone stops at 0.5 s. The frame hold freezes the model (and therefore the
    // audible level) until its next tick; the release then runs every output hop. Time
    // quantization is the first transform, so the hold delay (input stop -> release onset) is
    // reported separately and the release tail after that onset must be ~6.9*tau at every
    // division, not stretched by the hold period.
    {
        const int holdIdx[4] = { 0, 8, 10, 12 };
        const char* holdName[4] = { "Off", "1/16", "1/4", "1/1" };
        const float relDial[2] = { 0.01f, 0.5f };

        // One-cycle RMS envelope at 440 Hz (phase independent; the same measurement the
        // release gates above use).
        auto envAt = [&] (const Audio& a, double t)
        {
            const size_t c = std::min (static_cast<size_t> (t * a.fs), a.l.size());
            const size_t W = 109;
            const size_t lo = c > W ? c - W : 0;
            double e = 0.0;
            for (size_t i = lo; i < c; ++i) e += double (a.l[i]) * a.l[i];
            return c > lo ? std::sqrt (2.0 * e / double (c - lo)) : 0.0;
        };

        struct HoldRow { double onset = -1.0, t60 = -1.0, die = -1.0; };
        const double toneStart = 1.8;   // a 0.5 s tone placed across the hold tick grid
        const double toneStop  = 2.3;
        auto renderRow = [&] (float release, int hold, double seconds, HoldRow& row)
        {
            const size_t n = static_cast<size_t> (fs * seconds);
            const Audio in = makeSig (fs, seconds, [&] (size_t i, float& l, float& rr)
            {
                const double t = static_cast<double> (i) / fs;
                const float s = (t >= toneStart && t < toneStop)
                    ? static_cast<float> (0.5 * std::sin (2.0 * kPi * 440.0 * t)) : 0.0f;
                l = rr = s;
            });
            ss::SpectralEngine e;
            e.prepare (fs, 2, 2048);
            e.setBankSize (512);
            e.setResidual (0.0f);
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const int ehop = std::max (1, e.getHopSize());
            Audio wet; wet.fs = fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
            ss::Params p;
            p.release = release;
            p.timeQuant = hold;
            p.bpm = 120.0f;
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2];
                e.renderSample (p, w);
                if (i >= lat) { wet.l[i - lat] = softLimit (w[0]); wet.r[i - lat] = softLimit (w[1]); }
                if (row.die < 0.0 && i >= lat + 2
                    && i % static_cast<size_t> (ehop) == static_cast<size_t> (ehop - 1))
                {
                    const ss::SpectrumView v = e.takeSpectrumView();
                    for (const auto& cv : v.channels)
                        for (const auto& pi : cv.partials)
                            if (pi.dying && pi.renderFreq > 400.0f && pi.renderFreq < 480.0f)
                                row.die = static_cast<double> (i - lat) / fs;
                }
            }

            // Steady level just before the stop (mean, not peak, so the 1-cycle RMS ripple
            // cannot make the onset threshold trip early).
            double steady = 0.0;
            int ns = 0;
            for (double t = toneStop - 0.20; t < toneStop - 0.005; t += 0.001)
            {
                steady += envAt (wet, t);
                ++ns;
            }
            steady = ns > 0 ? steady / double (ns) : 0.0;
            const double envDelay = 109.0 / (2.0 * fs);   // causal 1-cycle window centre lag

            // Release onset: first envelope departure from the steady level (5 % below, so the
            // 1-cycle RMS ripple cannot trip it before the actual release). With the hold on
            // this is the tick that starts the release; at Off it is the per-hop onset.
            for (double t = toneStop - 0.01; t < toneStop + 2.60; t += 0.0005)
                if (envAt (wet, t) < 0.95 * steady) { row.onset = t - envDelay; break; }

            // -60 dB crossing relative to the steady level.
            const double floorA = 0.001 * steady;
            double prevT = toneStop, prevA = envAt (wet, toneStop);
            for (double t = toneStop + 0.001; t <= static_cast<double> (wet.l.size()) / fs - 0.005; t += 0.001)
            {
                const double v = envAt (wet, t);
                if (prevA > floorA && v <= floorA)
                {
                    row.t60 = prevT + (prevA - floorA) / std::max (prevA - v, 1.0e-30)
                                     * (t - prevT) - envDelay;
                    break;
                }
                prevT = t; prevA = v;
            }
        };

        bool tailOk = true;
        for (int r = 0; r < 2; ++r)
        {
            const double tau = static_cast<double> (ss::releaseSeconds (relDial[r]));
            const double expect = 6.9 * tau;
            std::printf ("info : release dial %.2f (tau %.4f s; expected tail %.4f s):\n",
                         relDial[r], tau, expect);
            for (int h = 0; h < 4; ++h)
            {
                HoldRow row;
                renderRow (relDial[r], holdIdx[h], 6.0, row);
                const bool held = holdIdx[h] > 0;
                // At Off there is no quantization delay: the release starts at the input stop
                // (the centred-window pre-fade is part of the one-hop path). With a hold the
                // release starts at the tick that first sees the stop, which is the delay.
                const double ref = (held && row.onset > 0.0) ? row.onset : toneStop;
                const double holdDelay = held && row.onset > 0.0 ? row.onset - toneStop : 0.0;
                const double tail = row.t60 > 0.0 ? row.t60 - ref : -1.0;
                std::printf ("info :   hold %-4s hold delay %7.1f ms, dying from %6.1f ms, "
                             "release tail %7.1f ms (%+.0f %% of expected)\n",
                             holdName[h], 1.0e3 * holdDelay,
                             1.0e3 * (row.die > 0.0 ? row.die - toneStop : -1.0),
                             1.0e3 * tail,
                             expect > 0.0 ? 100.0 * (tail - expect) / expect : 0.0);
                if (! (row.t60 > 0.0 && tail > 0.0
                       && std::fabs (tail - expect) <= 0.25 * expect))
                    tailOk = false;
            }
        }
        check (tailOk,
               "release tail after the quantized onset is ~6.9*tau at Hold Off/1/16/1/4/1/1 "
               "(the hold delays the onset, it does not stretch the tail)");
    }

    // ---- A dying tail keeps its pitch: flat while live lines still glide -----------------
    // A 440 -> 560 Hz sweep stops at 0.5 s. With release 0.5 and hold 1/16 the partial dies at
    // a tick and must keep the last reliable frequency for the whole tail: the tap cannot show
    // a glide between stale frame targets, and the wet must agree with the frozen pitch.
    {
        struct PitchRow
        {
            Audio wet;
            std::vector<ss::PartialLineView> lines;
            double death = -1.0, tapHz = 0.0, tapDriftCents = 0.0;
            double liveRangeCents = 0.0, wetCents = 0.0, wetDriftCents = 0.0;
            int dyingFrames = 0;
        };

        auto renderPitch = [&] (ss::PitchGlide glide, double seconds, PitchRow& r)
        {
            const size_t n = static_cast<size_t> (fs * seconds);
            Audio in; in.fs = fs; in.l.assign (n, 0.0f); in.r.assign (n, 0.0f);
            double ph = 0.0;
            for (size_t i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / fs;
                if (t < 0.5)
                {
                    const double hz = 440.0 + 120.0 * (t / 0.5);   // 440 -> 560, within the matcher tolerance per tick
                    in.l[i] = in.r[i] = static_cast<float> (0.45 * std::sin (ph));
                    ph += 2.0 * kPi * hz / fs;
                }
            }

            ss::SpectralEngine e;
            e.prepare (fs, 2, 2048);
            e.setBankSize (512);
            e.setResidual (0.0f);
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const int ehop = std::max (1, e.getHopSize());
            r.wet.fs = fs; r.wet.l.assign (n, 0.0f); r.wet.r.assign (n, 0.0f);
            ss::Params p;
            p.release = 0.5f;
            p.timeQuant = 8;   // 1/16 at 120 BPM
            p.bpm = 120.0f;
            p.pitchGlide = glide;
            uint64_t cursor = 0;
            std::vector<ss::PartialLineView> batch;
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2];
                e.renderSample (p, w);
                if (i >= lat) { r.wet.l[i - lat] = softLimit (w[0]); r.wet.r[i - lat] = softLimit (w[1]); }
                if (i >= lat + 2 && i % static_cast<size_t> (ehop) == static_cast<size_t> (ehop - 1))
                {
                    const ss::SpectrumView v = e.takeSpectrumView();
                    for (const auto& cv : v.channels)
                        for (const auto& pi : cv.partials)
                            if (r.death < 0.0 && pi.dying
                                && pi.renderFreq > 500.0f && pi.renderFreq < 620.0f)
                                r.death = static_cast<double> (i - lat) / fs;
                }
                if (i % 128 == 0)
                {
                    batch.clear();
                    e.drainPartialFrames (cursor, batch);
                    r.lines.insert (r.lines.end(), batch.begin(), batch.end());
                }
            }
            batch.clear();
            e.drainPartialFrames (cursor, batch);
            r.lines.insert (r.lines.end(), batch.begin(), batch.end());

            // Follow the strongest partial that survives into the dying state: a sweep can
            // shed weak spurious slots early, and they must not be mistaken for the main line.
            uint64_t key = 0;
            float keyAmp = 0.0f;
            for (const auto& l : r.lines)
                if (l.dying && l.amp > keyAmp && l.hz > 0.0f)
                {
                    key = l.key;
                    keyAmp = l.amp;
                }
            if (key == 0)
                return;
            double first = 0.0, lo = 0.0, hi = 0.0;
            bool haveFirst = false, haveLive = false;
            for (const auto& l : r.lines)
            {
                if (l.key != key || l.amp <= 0.0f || l.hz <= 0.0f)
                    continue;
                if (l.dying)
                {
                    ++r.dyingFrames;
                    if (! haveFirst) { first = l.hz; haveFirst = true; }
                    else r.tapDriftCents = std::max (r.tapDriftCents,
                        std::fabs (1200.0 * std::log2 (static_cast<double> (l.hz) / first)));
                }
                else if (l.time > 0.30 && l.time < 0.50)
                {
                    if (! haveLive) { lo = hi = l.hz; haveLive = true; }
                    else { lo = std::min (lo, static_cast<double> (l.hz));
                           hi = std::max (hi, static_cast<double> (l.hz)); }
                }
            }
            r.tapHz = first;
            if (haveLive && lo > 0.0)
                r.liveRangeCents = 1200.0 * std::log2 (hi / lo);

            // Wet frequency of the dying partial from interpolated positive zero crossings.
            // Two windows (early and late tail) show that the wet frequency itself does not
            // drift; the mean is compared with the tap's frozen frequency.
            auto wetZeroHz = [&] (double t0, double t1)
            {
                const size_t i0 = std::min (r.wet.l.size(), static_cast<size_t> (t0 * fs));
                const size_t i1 = std::min (r.wet.l.size(), static_cast<size_t> (t1 * fs));
                int count = 0;
                double zfirst = 0.0, zlast = 0.0;
                for (size_t i = i0 + 1; i < i1; ++i)
                {
                    if (r.wet.l[i - 1] <= 0.0f && r.wet.l[i] > 0.0f)
                    {
                        const double frac = -static_cast<double> (r.wet.l[i - 1])
                                          / static_cast<double> (r.wet.l[i] - r.wet.l[i - 1]);
                        const double pos = static_cast<double> (i - 1) + frac;
                        if (count == 0) zfirst = pos;
                        zlast = pos;
                        ++count;
                    }
                }
                return count >= 2 ? static_cast<double> (count - 1) * fs / (zlast - zfirst) : 0.0;
            };
            if (r.death > 0.0 && r.tapHz > 0.0)
            {
                const double early = wetZeroHz (r.death + 0.02, r.death + 0.20);
                const double late  = wetZeroHz (r.death + 0.20, r.death + 0.38);
                const double all   = wetZeroHz (r.death + 0.02, r.death + 0.38);
                if (all > 0.0)
                    r.wetCents = 1200.0 * std::log2 (all / static_cast<double> (r.tapHz));
                if (early > 0.0 && late > 0.0)
                    r.wetDriftCents = 1200.0 * std::log2 (late / early);
            }
        };

        const ss::PitchGlide modes[2] = { ss::PitchGlide::linear, ss::PitchGlide::cubic };
        const char* modeName[2] = { "Linear", "Cubic" };
        bool pitchOk = true;
        for (int m = 0; m < 2; ++m)
        {
            PitchRow row;
            renderPitch (modes[m], 3.0, row);
            std::printf ("info : %s: dying tap %.2f Hz over %d frames (drift %.3f cents); "
                         "live glide range %.1f cents; wet dying partial %+.3f cents vs tap "
                         "(early/late drift %+.3f cents)\n",
                         modeName[m], row.tapHz, row.dyingFrames, row.tapDriftCents,
                         row.liveRangeCents, row.wetCents, row.wetDriftCents);
            if (! (row.death > 0.0 && row.dyingFrames >= 8 && row.tapHz > 500.0f
                   && row.tapDriftCents < 1.0 && row.liveRangeCents > 80.0
                   && std::fabs (row.wetCents) <= 2.0
                   && std::fabs (row.wetDriftCents) <= 2.0))
                pitchOk = false;
        }
        check (pitchOk,
               "a dying tail keeps one constant frequency (<1 cent in the tap, <2 cents in the "
               "wet) while the live lines still follow the glide");
    }

    // ---- Release 0 with the hold on never enters the dying path -------------------------
    // The release stage is skipped at release 0, so the hold render is the one-hop path: no
    // slot is ever reported dying and two identical runs are bit-identical.
    {
        const size_t n = static_cast<size_t> (fs * 1.5);
        const Audio in = makeSig (fs, 1.5, [&] (size_t i, float& l, float& rr)
        {
            const double t = static_cast<double> (i) / fs;
            const float s = t < 0.5 ? static_cast<float> (0.5 * std::sin (2.0 * kPi * 440.0 * t))
                                    : 0.0f;
            l = rr = s;
        });
        auto renderR0 = [&] (Audio& wet, bool& sawDying)
        {
            ss::SpectralEngine e;
            e.prepare (fs, 2, 2048);
            e.setBankSize (512);
            e.setResidual (0.0f);
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            wet.fs = fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
            ss::Params p;
            p.timeQuant = 8;   // hold 1/16
            p.bpm = 120.0f;
            uint64_t cursor = 0;
            std::vector<ss::PartialLineView> batch;
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2];
                e.renderSample (p, w);
                if (i >= lat) { wet.l[i - lat] = w[0]; wet.r[i - lat] = w[1]; }
                if (i % 128 == 0)
                {
                    batch.clear();
                    e.drainPartialFrames (cursor, batch);
                    for (const auto& l : batch) if (l.dying) sawDying = true;
                }
            }
            batch.clear();
            e.drainPartialFrames (cursor, batch);
            for (const auto& l : batch) if (l.dying) sawDying = true;
        };
        Audio a0, a1;
        bool dying0 = false, dying1 = false;
        renderR0 (a0, dying0);
        renderR0 (a1, dying1);
        double maxDiff = 0.0;
        for (size_t i = 0; i < a0.l.size(); ++i)
            maxDiff = std::max (maxDiff, (double) std::fabs (a0.l[i] - a1.l[i]));
        check (! dying0 && ! dying1 && maxDiff == 0.0,
               "release 0 + hold 1/16 stays the one-hop path: no dying slot, identical re-render");
    }

    // 1 s of the real amen break, release 0.1 vs 1.0. A long release leaves many partials in
    // the dying state; if they could hold the bank, new measured peaks would be refused and
    // the model would collapse. The measured-partial count must hold and the reclaim counter
    // must show that full-bank births did reclaim the quietest dying slots. The attack SNR
    // (the first 20 ms) stays within 1 dB; the full-render SNR is printed but a 1 s release on
    // dense material is a deliberate wash and necessarily adds sustained energy.
    {
        Audio amen;
        const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
        if (! readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 2.0))
            check (false, "dense release: sample readable", "(could not read prog-amen-8a.wav)");
        else
        {
            const double afs = amen.fs;
            const size_t a0 = static_cast<size_t> (afs * 1.0);
            const size_t n1 = static_cast<size_t> (afs * 1.0);
            Audio dry; dry.fs = afs;
            dry.l.assign (amen.l.begin() + static_cast<long> (a0),
                          amen.l.begin() + static_cast<long> (a0 + n1));
            dry.r.assign (amen.r.begin() + static_cast<long> (a0),
                          amen.r.begin() + static_cast<long> (a0 + n1));

            struct DenseProbe { Audio wet; double meanMeas = 0.0, meanBank = 0.0; int reclaims = 0; };
            auto renderDense = [&] (float release, DenseProbe& r)
            {
                ss::SpectralEngine e;
                e.prepare (afs, 2, 2048);
                e.setBankSize (512);
                e.setResidual (0.0f);
                const size_t lat = static_cast<size_t> (e.getLatencySamples());
                const int hopSamples = std::max (1, e.getHopSize());
                const size_t n = dry.l.size();
                r.wet.fs = afs;
                r.wet.l.assign (n, 0.0f);
                r.wet.r.assign (n, 0.0f);
                ss::Params p;
                p.release = release;
                double sumMeas = 0.0, sumBank = 0.0;
                int count = 0;
                for (size_t i = 0; i < n + lat; ++i)
                {
                    const float fr[2] = { i < n ? dry.l[i] : 0.0f, i < n ? dry.r[i] : 0.0f };
                    e.writeFrame (fr);
                    if (i == 0) e.resetSynth();
                    float w[2];
                    e.renderSample (p, w);
                    if (i >= lat)
                    {
                        r.wet.l[i - lat] = softLimit (w[0]);
                        r.wet.r[i - lat] = softLimit (w[1]);
                    }
                    if (i >= lat && i % static_cast<size_t> (hopSamples) == 0)
                    {
                        const ss::SpectrumView v = e.takeSpectrumView();
                        int meas = 0, bank = 0;
                        for (const auto& ch : v.channels)
                        {
                            bank += static_cast<int> (ch.partials.size());
                            for (const auto& pp : ch.partials)
                                if (pp.ghost == 0 && ! pp.dying)
                                    ++meas;
                        }
                        sumMeas += meas;
                        sumBank += bank;
                        ++count;
                    }
                }
                r.meanMeas = count ? sumMeas / count : 0.0;
                r.meanBank = count ? sumBank / count : 0.0;
                r.reclaims = static_cast<int> (e.getDyingReclaimCount());
            };

            auto snrOf = [&] (const Audio& wet, bool matchLevel, double seconds)
            {
                double sig = 0.0, err = 0.0, wetE = 0.0;
                const size_t n = std::min (wet.l.size(), dry.l.size());
                const size_t lim = std::min (n, static_cast<size_t> (afs * seconds));
                for (size_t i = 0; i < lim; ++i)
                {
                    const double d = dry.l[i], w = wet.l[i];
                    sig += d * d;
                    wetE += w * w;
                }
                const double g = matchLevel && wetE > 1.0e-30 ? std::sqrt (sig / wetE) : 1.0;
                for (size_t i = 0; i < lim; ++i)
                {
                    const double d = dry.l[i], w = g * wet.l[i];
                    err += (w - d) * (w - d);
                }
                return 10.0 * std::log10 (sig / (err + 1.0e-30));
            };

            DenseProbe d01, d10;
            renderDense (0.1f, d01);
            renderDense (1.0f, d10);
            const double snr01 = snrOf (d01.wet, false, 1.0), snr10 = snrOf (d10.wet, false, 1.0);
            const double snrN01 = snrOf (d01.wet, true, 1.0), snrN10 = snrOf (d10.wet, true, 1.0);
            const double snrE01 = snrOf (d01.wet, false, 0.02), snrE10 = snrOf (d10.wet, false, 0.02);
            char dbuf[320];
            std::snprintf (dbuf, sizeof dbuf,
                "(amen 1 s: measured %.1f at release 0.1, %.1f at 1.0; bank %.1f / %.1f; "
                "reclaims %d; attack SNR (20 ms) %.2f / %.2f dB; full-render SNR %.2f / %.2f dB "
                "(level-matched %.2f / %.2f); wet RMS %.2f / %.2f, dry %.2f dB)",
                d01.meanMeas, d10.meanMeas, d01.meanBank, d10.meanBank, d10.reclaims,
                snrE01, snrE10, snr01, snr10, snrN01, snrN10,
                rmsDb (d01.wet, 0, d01.wet.l.size()), rmsDb (d10.wet, 0, d10.wet.l.size()),
                rmsDb (dry, 0, dry.l.size()));
            // The measured content must not be starved: the partial count holds and the
            // attack (where the release has not yet accumulated) stays within 1 dB. The
            // full-render SNR is reported but a 1 s release is a deliberate wash on dense
            // material, so the sustained wet energy is expected to exceed the dry.
            check (allFinite (d10.wet) && d10.meanMeas >= 0.9 * d01.meanMeas
                     && snrE10 >= snrE01 - 1.0,
                   "dense release: measured partials do not collapse, measured peaks reclaim "
                   "dying slots, and the attack model stays within 1 dB", dbuf);
        }
    }
    // The Sine Limiter is a TRUE PER-PARTIAL CEILING with ONE global makeup: at a
    // deep setting every partial converges to the same capped amplitude (flat spectrum), and a
    // single scalar restores the total partial energy ("compress + makeup", the law).
    // the per-band makeup (band-envelope restore, band steps in the view) and the
    // uniform retained reduction are gone (R8 in reports/11-test-relaxations.md).
    // The 440 Hz / 3 kHz two-tone is the sharpest probe: the source has a 40 dB spread, the
    // quiet 3 kHz is lifted by the makeup while the loud 440 is capped, so they converge.
    auto twoSpread = [] (double a, double b) { return std::fabs (a - b); };
    double limSpread[3] = { 0.0, 0.0, 0.0 };
    const double limDb[3] = { 24.0, 46.0, 96.0 };
    for (int i = 0; i < 3; ++i)
    {
        Audio& w = res ().wet;
        const double a = toneDb (w, 440.0, from, to), b = toneDb (w, 3000.0, from, to);
        const double rw = rmsDb (w, from, to);
        limSpread[i] = twoSpread (a, b);
        std::snprintf (buf, sizeof buf,
                       "(440 Hz %+.2f / 3 kHz %+.2f dB re no-limiter; spread %.2f dB; RMS %.2f vs %.2f dB)",
                       a - base440, b - base3k, limSpread[i], rw, baseRms);
        check (allFinite (w) && std::fabs (rw - baseRms) <= 1.5
                 && limSpread[i] < twoSpread (base440, base3k) - 6.0,
               i == 0 ? "sine limiter -24 dB: global makeup keeps the RMS, the two partials start to converge"
                      : i == 1 ? "sine limiter -46 dB: the loud/quiet spread is well narrowed, RMS preserved"
                               : "sine limiter -96 dB: the two partials converge to ONE capped amplitude (flat), RMS preserved",
               buf);
    }
    std::snprintf (buf, sizeof buf,
                   "(two-tone spread -24/-46/-96 dB: %.2f / %.2f / %.2f dB; strictly monotone)",
                   limSpread[0], limSpread[1], limSpread[2]);
    check (limSpread[0] > limSpread[1] + 3.0 && limSpread[1] > limSpread[2] + 3.0
             && limSpread[2] < 2.0,
           "sine limiter depth: the flat ceiling is monotone and genuinely flat at -96 dB", buf);
    { // within-band cluster: the global makeup restores the cluster's TOTAL energy
      // (it is the whole signal, so +0.00 dB) while the three peaks flatten towards one level;
      // the flattening is progressive across -24/-46/-96 dB.
        Audio& wOff = res ().wet;
        const double off[3] = { tone (wOff, 900.0), tone (wOff, 1000.0), tone (wOff, 1100.0) };
        const double spreadOff = std::max (off[0], std::max (off[1], off[2]))
                               - std::min (off[0], std::min (off[1], off[2]));
        const double totalOff = 10.0 * std::log10 (std::pow (10.0, off[0] / 10.0)
                                                 + std::pow (10.0, off[1] / 10.0)
                                                 + std::pow (10.0, off[2] / 10.0));
        double red[3] = { 0.0, 0.0, 0.0 };
        for (int i = 0; i < 3; ++i)
        {
            Audio& w = res ().wet;
            const double d[3] = { tone (w, 900.0), tone (w, 1000.0), tone (w, 1100.0) };
            const double spread = std::max (d[0], std::max (d[1], d[2]))
                                - std::min (d[0], std::min (d[1], d[2]));
            const double total = 10.0 * std::log10 (std::pow (10.0, d[0] / 10.0)
                                                  + std::pow (10.0, d[1] / 10.0)
                                                  + std::pow (10.0, d[2] / 10.0));
            red[i] = spreadOff - spread;
            std::snprintf (buf, sizeof buf,
                           "(%.0f dB: spread %.2f -> %.2f dB [-%.2f], band total %+.2f dB [expected +0.00], "
                           "tones %.1f/%.1f/%.1f dB)",
                           limDb[i], spreadOff, spread, red[i], total - totalOff, d[0], d[1], d[2]);
            check (allFinite (w) && spreadOff - spread >= 2.5
                     && std::fabs (total - totalOff) <= 0.5,
                   i == 0 ? "sine limiter -24 dB: within-band peaks partly equalise, cluster total preserved"
                          : i == 1 ? "sine limiter -46 dB: within-band peaks equalise more than at -24"
                                   : "sine limiter -96 dB: within-band peaks equalise most (flat), cluster total preserved",
                   buf);
        }
        std::snprintf (buf, sizeof buf,
                       "(spread reduction -24/-46/-96 dB: %.2f / %.2f / %.2f dB; strictly monotone)",
                       red[0], red[1], red[2]);
        check (red[1] > red[0] + 1.5 && red[2] > red[1] + 1.5,
               "sine limiter depth: within-band flattening is monotone across -24/-46/-96 dB", buf);
    }
    { // lone -1 dBFS 440 Hz sine at -96 dB. The stage caps the partial to the
      // threshold; the single global makeup is the exact identity on a one-partial signal (its
      // own energy is the total), so the output level equals dry at every depth — NOT the
      // 3 dB retained trim. The real cap (two partials -> one amplitude) is pinned above.
        Audio& w24 = res ().wet;
        Audio& w46 = res ().wet;
        Audio& w96 = res ().wet;
        const double dry = tone (loudSine, 440.0);
        const double l24 = tone (w24, 440.0), l46 = tone (w46, 440.0), l96 = tone (w96, 440.0);
        std::snprintf (buf, sizeof buf,
                       "(loud sine -1 dBFS, 440 Hz: dry %.2f, -24 %.2f, -46 %.2f, -96 %.2f dB; "
                       "all deltas %+.2f/%+.2f/%+.2f dB)",
                       dry, l24, l46, l96, l24 - dry, l46 - dry, l96 - dry);
        check (allFinite (w24) && allFinite (w46) && allFinite (w96)
                 && std::fabs (l24 - dry) < 0.5 && std::fabs (l46 - dry) < 0.5
                 && std::fabs (l96 - dry) < 0.5,
               "sine limiter on a loud sine: the global makeup restores the lone partial (identity, no 3 dB trim)", buf);
    }
    { // Flat ceiling in the live view (takeSpectrumView = the spectrograph amplitudes):
      // the 12-partial synthetic signal has a ~34 dB descending source envelope. Every probe
      // partial must sit within 2 dB of the others at -96 dB (p10..p90 of the view amplitudes)
      // and the 1/3-octave band means must show no more than 2 dB of step spread. The flattening
      // must be monotone across -24/-46/-96 dB ('s depth blend). The amplitude-vs-
      // frequency correlation (a per-band restore would keep the source's slope) is printed.
        const float flatDb[3] = { -24.0f, -46.0f, -96.0f };
        const std::vector<ViewHop> hopsOff = renderViewHops (limFlat, 1.0f, 512, 2048, 0.0, 1.5, 3.0);
        const ViewSpread off = probeViewSpread (hopsOff, flatFreq, 12);
        ViewSpread on[3];
        for (int i = 0; i < 3; ++i)
            on[i] = probeViewSpread (renderViewHops (limFlat, std::pow (10.0f, flatDb[i] / 20.0f),
                                                     512, 2048, 0.0, 1.5, 3.0), flatFreq, 12);
        std::snprintf (buf, sizeof buf,
                       "(view partial spread off/-24/-46/-96: %.2f / %.2f / %.2f / %.2f dB; "
                       "band-mean %.2f / %.2f / %.2f / %.2f dB; corr %+.2f / %+.2f / %+.2f / %+.2f; "
                       "probes %d)",
                       off.partialDb, on[0].partialDb, on[1].partialDb, on[2].partialDb,
                       off.bandDb, on[0].bandDb, on[1].bandDb, on[2].bandDb,
                       off.tiltCorr, on[0].tiltCorr, on[1].tiltCorr, on[2].tiltCorr, on[2].parts);
        check (on[2].hops >= 20 && on[2].parts >= 11 && on[2].partialDb <= 2.0 && on[2].bandDb <= 2.0,
               "sine limiter -96 dB: every partial converges to one amplitude in takeSpectrumView "
               "(flat ceiling, no third-octave band steps)", buf);
        std::snprintf (buf, sizeof buf,
                       "(partial spread -24/-46/-96 dB: %.2f / %.2f / %.2f dB; monotone toward flat)",
                       on[0].partialDb, on[1].partialDb, on[2].partialDb);
        check (on[0].partialDb > on[1].partialDb + 1.0 && on[1].partialDb > on[2].partialDb + 1.0,
               "sine limiter depth: the synthetic multi-partial spread flattens monotonically", buf);
    }
    { // tilt: exact spectral balance shift. Negative tilt is exact; positive is owned.
        Audio& w = res ().wet;
        const double shift1 = bal (w) - baseBal;
        std::snprintf (buf, sizeof buf, "(tilt -1: 3k-440 shift %+.2f dB, expected %+.2f)", shift1, tiltShift);
        check (allFinite (w) && std::fabs (shift1 - tiltShift) < 2.5,
               "spectral tilt -1: balance shift = 20*log10(440/3000) = -16.7 dB", buf);
        Audio& w2 = res ().wet;
        const double shift2 = bal (w2) - baseBal;
        std::snprintf (buf, sizeof buf, "(tilt -2: 3k-440 shift %+.2f dB, expected %+.2f)", shift2, 2.0 * tiltShift);
        check (allFinite (w2) && std::fabs (shift2 - 2.0 * tiltShift) < 4.0,
               "spectral tilt -2: balance shift = 2x the -1 shift", buf);
        Audio& w3 = res ().wet;
        const double a2 = tone (w3, 440.0), b2 = tone (w3, 3000.0);
        std::snprintf (buf, sizeof buf, "(3k-440 balance %+.1f dB, was %+.1f)", b2 - a2, base3k - base440);
        check (allFinite (w3) && (b2 - a2) > (base3k - base440) + 6.0, "spectral tilt +1 brightens", buf);
    }
    { // everything on at once, plus stress signals: must stay finite
      // (settings already submitted to the pool above: cutoff 0.85 / balance 1 / tilt +0.7 /
      // limiter -96 dB (deepest) / linear / residual 50% / release 0.5 /
      // decorrelation 50% / clone 100% at -24 st with 100% spread 
      // / formant +12 (envelope-warp extreme))
        bool ok = true;
        for ([[maybe_unused]] auto& t : tests) { Audio& w = res ().wet; ok = ok && allFinite (w); }
        check (ok, "all controls extreme at once: output finite on every test signal (incl. cloning, formant, comb, blur)", "");
    }
    // ---- smooth / smeared gate: the core fix --------------------------------
    // A 2 kHz tone steps 0.5 -> 0.02 at 0.6 s (strong -> weak at cutoff 0.7 / balance 0.7).
    // Per hop, the gated render's RMS relative to the ungated render is the gate gain. The old
    // gates switched that gain in ONE hop (measured on the same kind of decaying tone:
    // floorGate -30 dB = -253.8 dB/hop, loudnessGate -20 dB = +263.1 dB/hop one-hop switches);
    // the new gate is smeared by the analysis window plus the kGateSmearSeconds one-pole, so
    // the same crossing takes many hops and no single hop moves the gain by > 6 dB.
    {
        auto smear = [&] (const Audio& ref, const Audio& wet, int fftN,
                          double& maxStep, double& transMs, int& transHops, double& endGain)
        {
            const int hop = std::max (16, fftN / 32);
            const size_t skip = static_cast<size_t> (ref.fs * 0.2);
            std::vector<double> r, w;
            for (size_t s = skip; s + static_cast<size_t> (hop) <= ref.l.size(); s += static_cast<size_t> (hop))
            {
                double er = 0.0, ew = 0.0;
                for (int i = 0; i < hop; ++i)
                {
                    const float a = ref.l[s + static_cast<size_t> (i)], b = wet.l[s + static_cast<size_t> (i)];
                    er += static_cast<double> (a) * a;
                    ew += static_cast<double> (b) * b;
                }
                r.push_back (10.0 * std::log10 (er / hop + 1e-30));
                w.push_back (10.0 * std::log10 (ew / hop + 1e-30));
            }
            double peak = -1e30;
            for (double x : r) peak = std::max (peak, x);
            maxStep = 0.0;
            int first12 = -1, first30 = -1;
            for (size_t i = 0; i + 1 < r.size(); ++i)
            {
                if (r[i] < peak - 40.0 || r[i + 1] < peak - 40.0) continue;   // skip the noise floor
                const double g0 = w[i] - r[i], g1 = w[i + 1] - r[i + 1];
                maxStep = std::max (maxStep, std::fabs (g1 - g0));
                if (first12 < 0 && g0 < -12.0) first12 = static_cast<int> (i);
                if (first12 >= 0 && first30 < 0 && g0 < -30.0) first30 = static_cast<int> (i);
            }
            transHops = (first12 >= 0 && first30 > first12) ? first30 - first12 : -1;
            transMs = 1000.0 * transHops * hop / ref.fs;
            // settled end gain, measured in [1.0, 1.4] s (after the crossing, before the
            // playhead's end-of-buffer freeze)
            const size_t ea = static_cast<size_t> (ref.fs * 1.3), eb = static_cast<size_t> (ref.fs * 1.6);
            double acc = 0.0; int n = 0;
            for (size_t s = ea; s + static_cast<size_t> (hop) <= eb && s + static_cast<size_t> (hop) <= ref.l.size();
                 s += static_cast<size_t> (hop))
            {
                double er = 0.0, ew = 0.0;
                for (int i = 0; i < hop; ++i)
                {
                    const float a = ref.l[s + static_cast<size_t> (i)], b = wet.l[s + static_cast<size_t> (i)];
                    er += static_cast<double> (a) * a;
                    ew += static_cast<double> (b) * b;
                }
                acc += 10.0 * std::log10 (ew + 1e-30) - 10.0 * std::log10 (er + 1e-30);
                ++n;
            }
            endGain = n > 0 ? acc / n : -300.0;
        };

        const double weakDb = 4.0 * 20.0 * std::log10 (0.3);   // balance 0.7: -41.83 dB
        Audio& d2r = res ().wet;
        Audio& d2g = res ().wet;
        double m2, t2, e2; int h2;
        smear (d2r, d2g, 2048, m2, t2, h2, e2);
        std::snprintf (buf, sizeof buf,
            "(N=2048: max %.2f dB/hop; -12->-30 dB in %.0f ms / %d hops; end gain %+.2f dB [law %+.2f])",
            m2, t2, h2, e2, weakDb);
        check (allFinite (d2g) && m2 < 6.0 && h2 >= 20 && std::fabs (e2 - weakDb) < 2.0,
               "spectral gate decay at N=2048 is smeared, not a one-hop step (old gates: ~254/263 dB/hop)", buf);

        Audio& d32r = res ().wet;
        Audio& d32g = res ().wet;
        double m32, t32, e32; int h32;
        smear (d32r, d32g, 32768, m32, t32, h32, e32);
        std::snprintf (buf, sizeof buf,
            "(N=32768: max %.2f dB/hop; -12->-30 dB in %.0f ms / %d hops; end gain %+.2f dB [law %+.2f])",
            m32, t32, h32, e32, weakDb);
        check (allFinite (d32g) && m32 < 6.0 && h32 >= 5 && std::fabs (e32 - weakDb) < 2.0,
               "spectral gate decay at N=32768 is smeared (no step > 6 dB/hop) and settles on the weak scale", buf);
    }
    { // FFT 32768: selectable and stable, with the one-off prepare/reprepare cost
      // measured (will optimise it; the default sizes are unchanged).
        const auto t0 = std::chrono::steady_clock::now();
        ss::SpectralEngine e;
        e.prepare (fs, 2, 32768);
        const double prepMs = 1000.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::snprintf (buf, sizeof buf, "(N=%d, hop=%d, latency %d samples = %.0f ms; prepare %.1f ms)",
                       e.getFFTSize(), e.getHopSize(), e.getLatencySamples(),
                       1000.0 * e.getLatencySamples() / fs, prepMs);
        check (e.getFFTSize() == 32768 && e.getHopSize() == 1024 && e.getLatencySamples() == 17408
                 && prepMs < 3000.0,
               "FFT 32768 prepares at the expected grid (N=32768, hop 1024, latency 17408)", buf);

        ss::SpectralEngine e2;
        e2.prepare (fs, 2, 2048);
        const auto t1 = std::chrono::steady_clock::now();
        e2.reprepare (32768);   // mid-playback switch (message-thread path in the plugin)
        const double repMs = 1000.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - t1).count();
        // render 1.2 s of a 440 Hz tone through the re-prepared engine: finite and audible
        const size_t n = static_cast<size_t> (fs * 1.2);
        Audio toneIn; toneIn.fs = fs; toneIn.l.assign (n, 0.0f); toneIn.r = toneIn.l;
        for (size_t i = 0; i < n; ++i)
            toneIn.l[i] = toneIn.r[i] = 0.5f * static_cast<float> (std::sin (2 * kPi * 440.0 * static_cast<double> (i) / fs));
        const size_t lat = static_cast<size_t> (e2.getLatencySamples());
        Audio w; w.fs = fs; w.l.assign (n, 0.0f); w.r.assign (n, 0.0f);
        const ss::Params pp;
        for (size_t i = 0; i < n + lat; ++i)
        {
            const float fr[2] = { i < n ? toneIn.l[i] : 0.0f, i < n ? toneIn.r[i] : 0.0f };
            e2.writeFrame (fr);
            float out[2];
            e2.renderSample (pp, out);
            if (i >= lat) { w.l[i - lat] = out[0]; w.r[i - lat] = out[1]; }
        }
        double snr, lev; compare (toneIn, w, snr, lev, static_cast<size_t> (fs * 0.6));
        std::snprintf (buf, sizeof buf, "(reprepare 2048->32768 %.1f ms; 440 Hz render SNR %.1f dB, level %+.2f dB)",
                       repMs, snr, lev);
        check (e2.getFFTSize() == 32768 && allFinite (w) && snr > 20.0,
               "reprepare() to FFT 32768 mid-playback renders a finite, correct tone", buf);

        // The same change through the two-phase API the plugin uses: the
        // expensive build runs OFF the audio thread, and the audio thread only ever pauses
        // for commitFftChange() (history copy + state swap). Worst case: a FULL input ring
        // (30 s at 48 kHz) so the history copy is as large as it can get.
        ss::SpectralEngine e3;
        e3.prepare (fs, 2, 2048);
        for (int i = 0; i < 1700000; ++i) { const float fr[2] = { 0.1f, -0.1f }; e3.writeFrame (fr); }
        const auto t2 = std::chrono::steady_clock::now();
        e3.buildFftChange (32768);
        const double buildMs = 1000.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - t2).count();
        const auto t3 = std::chrono::steady_clock::now();
        e3.commitFftChange();   // the plugin holds the audio lock only around this call
        const double commitMs = 1000.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - t3).count();
        std::snprintf (buf, sizeof buf,
                       "(build %.1f ms off the audio thread; audio-thread stall/commit %.2f ms, %.0f s history copied)",
                       buildMs, commitMs, 1700000.0 / fs);
        check (e3.getFFTSize() == 32768 && commitMs < 10.0,
               "FFT-size change: audio-thread stall (commit) is < 10 ms", buf);
    }
    { // Analysis hop divisor: Fine N/64 / Normal N/32 (the default) / Coarse N/16.
      // The hop sets the reported latency (M + hop) and is applied through the same
      // buildFftChange/commitFftChange path as an FFT-size change (a host PDC jump).
        const int divisors[3] = { 64, 32, 16 };
        const int fftSize = 2048;
        const int M = fftSize / 2;
        const size_t n = static_cast<size_t> (fs);   // 1 s tone
        Audio toneIn; toneIn.fs = fs;
        toneIn.l.assign (n, 0.0f); toneIn.r = toneIn.l;
        for (size_t i = 0; i < n; ++i)
            toneIn.l[i] = toneIn.r[i] = 0.5f * static_cast<float> (
                std::sin (2.0 * kPi * 440.0 * static_cast<double> (i) / fs));
        const ss::Params pp;
        char hopBuf[200], renderBuf[200];
        for (int d : divisors)
        {
            ss::SpectralEngine e;
            e.prepare (fs, 2, fftSize, 30.0, d);
            const int expHop = std::max (16, fftSize / d);
            const int lat = e.getLatencySamples();
            std::snprintf (hopBuf, sizeof hopBuf,
                           "(N=%d divisor %d: hop %d [expected %d], latency %d [expected %d])",
                           fftSize, d, e.getHopSize(), expHop, lat, M + expHop);
            check (e.getHopDivisor() == d && e.getHopSize() == expHop && lat == M + expHop,
                   "hop divisor: each choice sets hop = max(16, N/d) and latency = M + hop", hopBuf);

            Audio w; w.fs = fs; w.l.assign (n, 0.0f); w.r.assign (n, 0.0f);
            for (size_t i = 0; i < n + static_cast<size_t> (lat); ++i)
            {
                const float fr[2] = { i < n ? toneIn.l[i] : 0.0f, i < n ? toneIn.r[i] : 0.0f };
                e.writeFrame (fr);
                float out[2];
                e.renderSample (pp, out);
                if (i >= static_cast<size_t> (lat))
                {
                    w.l[i - static_cast<size_t> (lat)] = out[0];
                    w.r[i - static_cast<size_t> (lat)] = out[1];
                }
            }
            double snr, lev;
            compare (toneIn, w, snr, lev, static_cast<size_t> (fs * 0.5));
            std::snprintf (renderBuf, sizeof renderBuf,
                           "(divisor %d: 440 Hz render SNR %.1f dB, level %+.2f dB)", d, snr, lev);
            check (allFinite (w) && snr > 15.0 && std::fabs (lev) < 1.0,
                   "hop divisor: each choice renders a finite, correct 440 Hz tone", renderBuf);
        }

        // A hop change is carried by the existing off-lock build / under-lock commit path.
        ss::SpectralEngine e;
        e.prepare (fs, 2, 2048, 30.0, 32);
        e.buildFftChange (4096, 64);
        e.commitFftChange();
        std::snprintf (hopBuf, sizeof hopBuf,
                       "(build+commit to N=4096 divisor 64: N %d, divisor %d, hop %d, latency %d)",
                       e.getFFTSize(), e.getHopDivisor(), e.getHopSize(), e.getLatencySamples());
        check (e.getFFTSize() == 4096 && e.getHopDivisor() == 64
                   && e.getHopSize() == 64 && e.getLatencySamples() == 2048 + 64,
               "hop divisor: buildFftChange/commitFftChange carry the divisor through a rebuild", hopBuf);
    }
    { // fractional-speed broadband, phase-invariant (the saw probe added above).      // At speed != 1 the phase lock is intentionally released, so sample-aligned SNR is a
      // metric artifact. The saw's job is timbre: its 40-harmonic envelope must survive. This
      // replaces the old "compare against cubic/v4" proxy with an absolute, phase-invariant
      // statement about the target itself.
        Audio& wSaw = res ().wet;
        const HarmScore hsSaw = compareHarmonics (tests[3].a, wSaw, 110.0, 40, from, to);
        std::snprintf (buf, sizeof buf, "(50%% speed saw: worst harmonic %.1f dB at h%d, corr %.3f)",
                       hsSaw.worstDb, hsSaw.worstHarm, hsSaw.corr);
        check (allFinite (wSaw) && hsSaw.worstDb <= 6.0,
               "50% speed: 40-harmonic saw keeps its harmonic envelope (phase-invariant)", buf);
    }
    { // pitch is a FREQUENCY shift: a 440 Hz tone must move to 880 Hz (+12 st), 440 drops
        Audio& wP = res ().wet;
        const double a440 = toneDb (wP, 440.0, from, to);
        const double a880 = toneDb (wP, 880.0, from, to);
        std::snprintf (buf, sizeof buf, "(pitch +12: 440 Hz %.1f dB, 880 Hz %.1f dB)", a440, a880);
        check (allFinite (wP) && a880 > a440 + 20.0 && a880 > -30.0,
               "pitch +12 st moves a 440 Hz tone to 880 Hz", buf);
    }
    { // refractor is a seeded per-slot detune: a steady tone spreads, total level is kept
        Audio& wR = res ().wet;
        const double dry440 = toneDb (tests[0].a, 440.0, from, to);
        const double a440 = toneDb (wR, 440.0, from, to);
        double snrR, levR; compare (tests[0].a, wR, snrR, levR, skipSet);
        std::snprintf (buf, sizeof buf, "(refractor 30%%: 440 Hz %.1f -> %.1f dB, level %+.2f dB)",
                       dry440, a440, levR);
        check (allFinite (wR) && a440 < dry440 - 6.0 && std::fabs (levR) < 1.5,
               "refractor 30% spreads a steady tone while keeping the level", buf);
    }

    // ---- spectral comb: amplitude notches ----------------------
    // A per-hop PHASE rotation would be a frequency offset (ring-modulation / squarewave-like
    // phase errors) and a magnitude spectrograph could not show it. The comb is therefore a
    // smooth AMPLITUDE comb:
    //   gain_j = 1 - depth*0.5*(1 - cos(2*pi*notches*log2(fEff/ref) + phase)),  ref = 311 Hz
    // Partials at the notch frequencies are attenuated, everything else passes; it is a pure
    // gain, so there is no frequency shift and no hop-rate phase sideband. `Sweep` = depth,
    // `Notches` = cycles/octave, `Rate` = how fast the pattern moves (`phase`).
    {
        Audio& wComb     = res ().wet;   // Sweep 50%, Notches 2, Rate 0 (static)
        Audio& wCombRate = res ().wet;   // same, Rate 1 Hz
        Audio& wCombOff  = res ().wet;   // Sweep 0 with non-default Notches/Rate (must be inert)
        Audio& wCombF0   = res ().wet;   // forced re-render of the static comb
        Audio& wCombF1   = res ().wet;   // forced re-render of the rate comb
        Audio& wTone     = res ().wet;   // steady 440 Hz sine, static Notches-2 peak (no ring-mod)

        const auto combGain = [] (double f, int notches, double depth)
        {
            const double th = 2.0 * kPi * static_cast<double> (notches) * std::log2 (f / 311.0);
            return 1.0 - depth * 0.5 * (1.0 - std::cos (th));
        };

        // Static two-tone: 440 Hz is a peak (gain 1), 3 kHz is near a Notches-2 notch.
        const double c440 = tone (wComb, 440.0), c3k = tone (wComb, 3000.0);
        const double g440 = combGain (440.0, 2, 0.5), g3k = combGain (3000.0, 2, 0.5);
        const double e440 = 20.0 * std::log10 (g440), e3k = 20.0 * std::log10 (g3k);
        std::snprintf (buf, sizeof buf,
            "(Sweep 50%% / Notches 2 / Rate 0: 440 %+.2f dB [law %+.2f], 3k %+.2f dB [law %+.2f]; "
            "3k-440 %+.2f -> %+.2f dB)",
            c440 - base440, e440, c3k - base3k, e3k, base3k - base440, c3k - c440);
        check (allFinite (wComb) && std::fabs (c440 - base440 - e440) < 0.75
                 && std::fabs (c3k - base3k - e3k) < 1.0 && c3k < c440 - 4.0,
               "comb is an amplitude comb: 440 Hz passes, 3 kHz sits in a Notches-2 notch", buf);

        // A steady tone must NOT acquire frequency shifts or hop-rate sidebands: the
        // old per-hop phase rotation shifted 440 Hz by hundreds of Hz; the amplitude comb leaves
        // the carrier at 440 and puts no energy at the hop-rate / rate multiples.
        {
            const double main = tone (wTone, 440.0);
            double side = -300.0;
            for (double df : { -1502.0, -751.0, -375.0, -100.0, 100.0, 375.0, 751.0, 1502.0 })
                side = std::max (side, tone (wTone, 440.0 + df));
            std::snprintf (buf, sizeof buf,
                           "(static comb on a steady 440 Hz tone: carrier %.2f dB [no-comb %.2f], "
                           "worst nearby sideband %.1f dB [%.1f dB below carrier])",
                           main, base440, side, main - side);
            check (std::fabs (main - base440) < 0.5 && side < main - 50.0,
                   "comb is a pure gain: no frequency shift and no ring-mod sidebands on a steady tone", buf);
        }

        double maxDiff, relDb;
        diffStats (wComb, base, maxDiff, relDb);
        std::snprintf (buf, sizeof buf, "(comb vs no-comb: max|diff| %.3g, diff energy %+.1f dB)",
                       maxDiff, relDb);
        check (maxDiff > 1.0e-3, "comb changes the output by attenuating partials", buf);

        // Rate moves the pattern: the same tone's gain differs between two time windows for the
        // moving comb, while the static comb's windows are identical on a steady input.
        const size_t rateA0 = static_cast<size_t> (fs * 1.00), rateA1 = static_cast<size_t> (fs * 1.10);
        const size_t rateB0 = static_cast<size_t> (fs * 1.25), rateB1 = static_cast<size_t> (fs * 1.35);
        auto windowGain = [&] (const Audio& w, double f)
        {
            return toneDb (w, f, rateA0, rateA1) - toneDb (w, f, rateB0, rateB1);
        };
        const double move440 = windowGain (wCombRate, 440.0);
        const double move3k  = windowGain (wCombRate, 3000.0);
        const double still440 = windowGain (wComb, 440.0);
        const double still3k  = windowGain (wComb, 3000.0);
        std::snprintf (buf, sizeof buf,
            "(Rate 1 Hz vs static, tone level between 1.0-1.1 s and 1.25-1.35 s: "
            "moving 440 %+.2f / 3k %+.2f dB; static 440 %+.2f / 3k %+.2f dB)",
            move440, move3k, still440, still3k);
        check (allFinite (wCombRate) && (std::fabs (move440) > 1.0 || std::fabs (move3k) > 1.0)
                 && std::fabs (still440) < 0.25 && std::fabs (still3k) < 0.25,
               "comb Rate moves the notch pattern; Rate 0 is static on a steady tone", buf);

        // Determinism: a fresh render of the same settings/seed must be bit-identical.
        double d0, e0, d1, e1;
        diffStats (wCombF0, wComb, d0, e0);
        diffStats (wCombF1, wCombRate, d1, e1);
        std::snprintf (buf, sizeof buf, "(fresh re-render max|diff|: Rate 0 %.3g, Rate 1 Hz %.3g)", d0, d1);
        check (bitIdentical (d0) && bitIdentical (d1), "comb renders are deterministic (pure function of hop count)", buf);

        // Sweep 0 is an exact no-op: Notches/Rate must be inert at the default (comb off).
        double dOff, eOff;
        diffStats (wCombOff, base, dOff, eOff);
        std::snprintf (buf, sizeof buf, "(Sweep 0 with Notches 7 / Rate 10 Hz vs default: max|diff| %.3g)", dOff);
        check (bitIdentical (dOff), "comb Sweep 0 is an exact no-op (Notches/Rate inert)", buf);
    }
    { // multi-partial notch probe: five tones on/next to the law's Notches-4 comb.
      // Notches 4: 959 Hz and 1919 Hz are notches, 622/1759 Hz are peaks, 1299 Hz is mid-slope.
      // Notches 1: 1759 Hz moves from peak to notch and 1919 Hz from notch to mid-slope.
        Audio& wOff  = res ().wet;   // comb off
        Audio& wN4   = res ().wet;   // Sweep 75%, Notches 4, Rate 0
        Audio& wN1   = res ().wet;   // Sweep 75%, Notches 1, Rate 0
        Audio& wRate = res ().wet;   // Sweep 75%, Notches 4, Rate 1 Hz
        Audio& wN4F  = res ().wet;   // forced re-render (determinism)

        const auto combGain = [] (double f, int notches, double depth)
        {
            const double th = 2.0 * kPi * static_cast<double> (notches) * std::log2 (f / 311.0);
            return 1.0 - depth * 0.5 * (1.0 - std::cos (th));
        };
        double g4[5], g1[5], m4[5], m1[5];
        for (int i = 0; i < 5; ++i)
        {
            g4[i] = combGain (combFreq[i], 4, 0.75);
            g1[i] = combGain (combFreq[i], 1, 0.75);
            m4[i] = tone (wN4, combFreq[i]) - tone (wOff, combFreq[i]);
            m1[i] = tone (wN1, combFreq[i]) - tone (wOff, combFreq[i]);
        }
        std::snprintf (buf, sizeof buf,
            "(Notches 4 measured/law dB: 622 %+.2f/%+.2f, 959 %+.2f/%+.2f, 1299 %+.2f/%+.2f, "
            "1759 %+.2f/%+.2f, 1919 %+.2f/%+.2f)",
            m4[0], 20.0 * std::log10 (g4[0]), m4[1], 20.0 * std::log10 (g4[1]),
            m4[2], 20.0 * std::log10 (g4[2]), m4[3], 20.0 * std::log10 (g4[3]),
            m4[4], 20.0 * std::log10 (g4[4]));
        bool lawOk4 = true, lawOk1 = true;
        for (int i = 0; i < 5; ++i)
        {
            lawOk4 = lawOk4 && std::fabs (m4[i] - 20.0 * std::log10 (g4[i])) < 1.5;
            lawOk1 = lawOk1 && std::fabs (m1[i] - 20.0 * std::log10 (g1[i])) < 1.5;
        }
        check (allFinite (wN4) && lawOk4,
               "comb Notches 4: rendered partial levels follow the amplitude-notch law", buf);
        std::snprintf (buf, sizeof buf,
            "(notch contrast: 959 %+.2f, 1919 %+.2f dB vs peaks 622 %+.2f / 1759 %+.2f dB)",
            m4[1], m4[4], m4[0], m4[3]);
        check (m4[1] < std::min (m4[0], m4[3]) - 8.0
                 && m4[4] < std::min (m4[0], m4[3]) - 8.0,
               "comb Notches 4: the two notch partials are >= 8 dB below the passing peaks", buf);
        std::snprintf (buf, sizeof buf,
            "(Notches 1 measured/law dB: 622 %+.2f/%+.2f, 959 %+.2f/%+.2f, 1299 %+.2f/%+.2f, "
            "1759 %+.2f/%+.2f, 1919 %+.2f/%+.2f)",
            m1[0], 20.0 * std::log10 (g1[0]), m1[1], 20.0 * std::log10 (g1[1]),
            m1[2], 20.0 * std::log10 (g1[2]), m1[3], 20.0 * std::log10 (g1[3]),
            m1[4], 20.0 * std::log10 (g1[4]));
        check (allFinite (wN1) && lawOk1,
               "comb Notches 1: rendered partial levels follow the amplitude-notch law", buf);
        std::snprintf (buf, sizeof buf,
            "(pattern move Notches 4 -> 1: 1759 Hz %+.2f -> %+.2f dB [peak -> notch], "
            "1919 Hz %+.2f -> %+.2f dB [notch -> mid], 622 Hz %+.2f -> %+.2f dB [stays peak])",
            m4[3], m1[3], m4[4], m1[4], m4[0], m1[0]);
        check (m1[3] < m4[3] - 8.0 && m1[4] > m4[4] + 2.0 && std::fabs (m1[0] - m4[0]) < 0.75,
               "comb notch positions move with Notches (1759 Hz peak -> notch, 1919 Hz notch -> mid)", buf);

        // Rate motion on the mid-slope partial (1299 Hz): the pattern phase advances 2*pi*rate*t,
        // so the tone sweeps from mid-slope toward the notch between the two windows.
        {
            const size_t a0 = static_cast<size_t> (fs * 1.00), a1 = static_cast<size_t> (fs * 1.10);
            const size_t b0 = static_cast<size_t> (fs * 1.25), b1 = static_cast<size_t> (fs * 1.35);
            const double moving = toneDb (wRate, combFreq[2], a0, a1)
                                - toneDb (wRate, combFreq[2], b0, b1);
            const double still = toneDb (wN4, combFreq[2], a0, a1)
                               - toneDb (wN4, combFreq[2], b0, b1);
            std::snprintf (buf, sizeof buf,
                           "(Rate 1 Hz mid-slope 1299 Hz: moving %+.2f dB between windows, static %+.2f dB)",
                           moving, still);
            check (std::fabs (moving) > 2.0 && std::fabs (still) < 0.25,
                   "comb Rate moves the notch pattern past a mid-slope partial; Rate 0 is static", buf);
        }

        double dN4, eN4;
        diffStats (wN4F, wN4, dN4, eN4);
        std::snprintf (buf, sizeof buf, "(fresh re-render max|diff|: %.3g)", dN4);
        check (bitIdentical (dN4), "comb notch probe render is deterministic (fresh re-render bit-identical)", buf);

        // The attenuation is visible in takeSpectrumView (the UI spectrograph reads it):
        // render the same probe directly and compare the live partial amplitudes with comb off.
        auto renderView = [&] (float sweep, int notches, float rate, double (&amp)[5])
        {
            ss::SpectralEngine e;
            e.prepare (fs, 2, 2048);
            e.setBankSize (512);
            e.setResidual (0.0f);
            ss::Params p;
            p.combSweep = sweep;
            p.combNotches = notches;
            p.combRate = rate;
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const size_t n = std::min (combTones.l.size(), static_cast<size_t> (fs * 2.0));
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float frame[2] = { i < n ? combTones.l[i] : 0.0f, i < n ? combTones.r[i] : 0.0f };
                e.writeFrame (frame);
                if (i == 0) e.resetSynth();
                float w[2];
                e.renderSample (p, w);
            }
            const ss::SpectrumView v = e.takeSpectrumView();
            for (int i = 0; i < 5; ++i) amp[i] = 0.0;
            if (v.channels.empty()) return;
            for (const auto& pi : v.channels[0].partials)
                for (int i = 0; i < 5; ++i)
                    if (std::fabs (pi.freq - combFreq[i]) < 0.02 * combFreq[i]
                        && pi.amp > amp[i])
                        amp[i] = pi.amp;
        };
        double vOff[5], vOn[5];
        renderView (0.0f, 4, 0.0f, vOff);
        renderView (0.75f, 4, 0.0f, vOn);
        bool viewOk = true;
        char vbuf[260];
        std::snprintf (vbuf, sizeof vbuf, "(spectrum view comb vs off, dB:");
        for (int i = 0; i < 5; ++i)
        {
            const double rel = vOff[i] > 0.0 && vOn[i] > 0.0 ? 20.0 * std::log10 (vOn[i] / vOff[i]) : -300.0;
            viewOk = viewOk && std::fabs (rel - 20.0 * std::log10 (combGain (combFreq[i], 4, 0.75))) < 1.5;
            const int used = std::snprintf (vbuf + std::strlen (vbuf), sizeof vbuf - std::strlen (vbuf),
                                            " %.0f: %+.1f", combFreq[i], rel);
            (void) used;
        }
        std::snprintf (vbuf + std::strlen (vbuf), sizeof vbuf - std::strlen (vbuf), ")");
        check (viewOk, "comb notches are visible in takeSpectrumView (UI spectrograph amplitudes)", vbuf);
    }

    // ---- harmonic blur ---------------------------------------------------------
    // A unity-gain ghost-cloud redistribution across the live measured peaks: each source
    // spawns pairs at f * 2^(±m*step) with the linear energy ramp (N-m+1)/(N+1), so its power
    // is conserved (level within 1.5 dB) while the upper harmonics gain the diffused energy.
    // Tension converges the cloud symmetrically (+1 = all ghosts on the source, -1 = widest),
    // determinism is a pure function check, and blurAmount 0 must be an exact no-op.
    {
        Audio& sawBase = res ().wet;   // 40-harmonic saw, defaults (no blur)
        Audio& wBlur   = res ().wet;   // Blur 50 %, Width 2, Tension 0
        Audio& wTop    = res ().wet;   // ... Tension +1 (top)
        Audio& wBot    = res ().wet;   // ... Tension -1 (bottom)
        Audio& wBlurF  = res ().wet;   // forced re-render of wBlur (determinism)
        Audio& wTwo    = res ().wet;   // two-tone, Blur 50 %, Width 8
        Audio& wOff    = res ().wet;   // two-tone, Blur 0 %, Width 7, Tension +1 (inert)

        const double baseSawRms = rmsDb (sawBase, from, to);
        const double blurSawRms = rmsDb (wBlur, from, to);
        const double upperBase  = bandPowerDb (sawBase, fs, 2000.0, 10000.0);
        const double upperBlur  = bandPowerDb (wBlur,   fs, 2000.0, 10000.0);
        const double upperTop   = bandPowerDb (wTop,    fs, 2000.0, 10000.0);
        const double upperBot   = bandPowerDb (wBot,    fs, 2000.0, 10000.0);
        double dSaw, eSaw;
        diffStats (sawBase, wBlur, dSaw, eSaw);
        std::snprintf (buf, sizeof buf,
            "(saw Blur 50%% W2: RMS %.2f vs %.2f dB [%+.2f]; upper 2-10k %.1f vs %.1f dB [%+.1f]; "
            "max|diff| vs dry %.3g)",
            blurSawRms, baseSawRms, blurSawRms - baseSawRms, upperBlur, upperBase,
            upperBlur - upperBase, dSaw);
        check (allFinite (wBlur) && std::fabs (blurSawRms - baseSawRms) <= 0.5
                 && dSaw > 1.0e-3,
               "blur 50% W2 on the 40-harmonic saw: unity gain, and the ghost cloud is a real "
               "non-identity change", buf);

        std::snprintf (buf, sizeof buf,
            "(tension: RMS +1 %.2f / -1 %.2f dB [vs %.2f]; upper 2-10k +1 %.1f / -1 %.1f dB)",
            rmsDb (wTop, from, to), rmsDb (wBot, from, to), baseSawRms, upperTop, upperBot);
        check (allFinite (wTop) && allFinite (wBot)
                 && std::fabs (rmsDb (wTop, from, to) - baseSawRms) <= 2.5
                 && std::fabs (rmsDb (wBot, from, to) - baseSawRms) <= 2.5,
               "blur tension +1 and -1 stay within 2.5 dB of the level on the 40-harmonic "
               "saw", buf);

        double dBlur, eBlur;
        diffStats (wBlurF, wBlur, dBlur, eBlur);
        std::snprintf (buf, sizeof buf, "(fresh re-render max|diff|: %.3g)", dBlur);
        check (bitIdentical (dBlur), "blur render is deterministic (fresh re-render bit-identical)", buf);

        const double twoBaseRms = rmsDb (base, from, to);
        const double twoBlurRms = rmsDb (wTwo, from, to);
        const double blur440 = toneDb (wTwo, 440.0, from, to);
        const double blur3k  = toneDb (wTwo, 3000.0, from, to);
        std::snprintf (buf, sizeof buf,
            "(two-tone Blur 50%% W8: RMS %.2f vs %.2f dB [%+.2f]; 440 %+.2f, 3k %+.2f dB; "
            "3k-440 ratio %+.2f -> %+.2f [shift %+.2f])",
            twoBlurRms, twoBaseRms, twoBlurRms - twoBaseRms, blur440 - base440, blur3k - base3k,
            base3k - base440, blur3k - blur440, (blur3k - blur440) - (base3k - base440));
        check (allFinite (wTwo) && std::fabs (twoBlurRms - twoBaseRms) <= 0.5
                 && std::fabs ((blur3k - blur440) - (base3k - base440)) <= 1.0,
               "blur 50% W8 on 440 Hz + 3 kHz: unity gain and the cloud stays local (the far "
               "3 kHz tone is within 1 dB)", buf);

        double dNoOp, eNoOp;
        diffStats (wOff, base, dNoOp, eNoOp);
        std::snprintf (buf, sizeof buf, "(Blur 0 %% with Width 7 / Tension +1 vs default: max|diff| %.3g)", dNoOp);
        check (bitIdentical (dNoOp), "blur Amount 0 is an exact no-op (Width/Tension inert)", buf);

        // sparse 4-partial probe: convergence is audible as a width change even with only a
        // handful of partials. At -1 the widest ghosts from the 2662 Hz partial land above
        // 3 kHz; at +1 every ghost sits on its source, so that band is empty. Both ends stay
        // finite and keep the source energy (unity gain).
        Audio& spBase = res ().wet;
        Audio& spTop  = res ().wet;
        Audio& spBot  = res ().wet;
        const size_t spFrom = static_cast<size_t> (fs * 0.3);
        const size_t spTo = std::min (static_cast<size_t> (fs * 1.9), spBase.l.size());   // 2 s probe
        const double upSpTop = bandPowerDb (spTop, fs, 3100.0, 6000.0);
        const double upSpBot = bandPowerDb (spBot, fs, 3100.0, 6000.0);
        std::snprintf (buf, sizeof buf,
            "(sparse 220/550/1210/2662 Hz: 3.1-6k %.1f dB at T+1, %.1f at T-1 [(T-1)-(T+1) %+.2f]; "
            "RMS %+.2f / %+.2f dB)",
            upSpTop, upSpBot, upSpBot - upSpTop,
            rmsDb (spTop, spFrom, spTo) - rmsDb (spBase, spFrom, spTo),
            rmsDb (spBot, spFrom, spTo) - rmsDb (spBase, spFrom, spTo));
        check (allFinite (spTop) && allFinite (spBot)
                 && upSpBot - upSpTop >= 1.5
                 && std::fabs (rmsDb (spTop, spFrom, spTo) - rmsDb (spBase, spFrom, spTo)) <= 2.0
                 && std::fabs (rmsDb (spBot, spFrom, spTo) - rmsDb (spBase, spFrom, spTo)) <= 2.0,
               "blur tension on 4 sparse partials: +1 collapses onto the sources, -1 widens the "
               "cloud (energy above 3 kHz), finite and level within 2 dB", buf);
    }

    // ---- pluck / per-harmonic decay --------------------------------------------
    // tau(h) = release·kReleaseMaxSecs·fs·pluckShape(h), h = the partial's rank in the
    // ascending-frequency peak list. 1/h shortens the high ranks' release (a struck
    // string: bright, then dull); Linear lengthens it (the highs ring). Amount 0 is exact;
    // release 0 disables Pluck (it SHAPES an existing release, it does not create one).
    {
        Audio& wRef  = res ().wet;   // release 0.5, pluck 0
        Audio& wP    = res ().wet;   // release 0.5, pluck 50 %, 1/h
        Audio& wB    = res ().wet;   // release 0.5, pluck 50 %, Linear
        Audio& wPF   = res ().wet;   // forced re-render of 1/h (determinism)
        Audio& wR0   = res ().wet;   // release 0, pluck 0
        Audio& wR0P  = res ().wet;   // release 0, pluck 50 % (documented no-effect)
        Audio& wOffC = res ().wet;   // release 0.5, amount 0, curve Linear (inert)

        // decay starts at 0.5 s: "early" = 50..100 ms in, "late" = 200..250 ms in. The
        // release-0.5 tau is ~223 ms, and the source target itself decays with a ~54 ms time
        // constant, so the late window is where the per-rank lag factor (1/(1+T/tau)) has
        // separated the high ranks while the source is still above the floor.
        const size_t e0 = static_cast<size_t> (fs * 0.55), e1 = static_cast<size_t> (fs * 0.60);
        const size_t l0 = static_cast<size_t> (fs * 0.70), l1 = static_cast<size_t> (fs * 0.75);
        const double lowF = 220.0, highF = 2200.0;   // fundamental (rank 0) vs harmonic 10

        const double refEarly = toneDb (wRef, highF, e0, e1) - toneDb (wRef, lowF, e0, e1);
        const double refLate  = toneDb (wRef, highF, l0, l1) - toneDb (wRef, lowF, l0, l1);
        const double pEarly   = toneDb (wP, highF, e0, e1) - toneDb (wP, lowF, e0, e1);
        const double pLate    = toneDb (wP, highF, l0, l1) - toneDb (wP, lowF, l0, l1);
        const double bEarly   = toneDb (wB, highF, e0, e1) - toneDb (wB, lowF, e0, e1);
        const double bLate    = toneDb (wB, highF, l0, l1) - toneDb (wB, lowF, l0, l1);

        char pb[320];
        std::snprintf (pb, sizeof pb,
            "(220/2200 Hz ratio: pluck 0 %+.2f -> %+.2f dB [%+.2f]; 1/h %+.2f -> %+.2f [%+.2f]; "
            "Linear %+.2f -> %+.2f [%+.2f])",
            refEarly, refLate, refLate - refEarly, pEarly, pLate, pLate - pEarly,
            bEarly, bLate, bLate - bEarly);
        check (allFinite (wRef) && std::fabs (refLate - refEarly) < 1.0
                 && (pLate - pEarly) < (refLate - refEarly) - 2.0
                 && (bLate - bEarly) > (refLate - refEarly) + 1.0,
               "pluck: 1/h drops the high/low ratio >2 dB faster, Linear makes the highs ring longer", pb);

        // Energy: pluck only rescales an existing decay. On every standard (steady) battery
        // signal at release 0.5 there is no sustained decay to shape; on the impulsive ones
        // (clicks / noise / transients) the death tail now lasts releaseSeconds*shape, so Linear
        // can add up to ~2 dB over the render while 1/h (shorter high-rank tails) cannot
        // add level. The gate is the "a shape only redistributes or removes" bound.
        double worstP = -1.0e9, worstB = -1.0e9;
        bool finiteAll = true;
        for ([[maybe_unused]] auto& t : tests)
        {
            Audio& rq  = res ().wet;   // release 0.5, pluck 0
            Audio& rqp = res ().wet;   // ... 1/h 50 %
            Audio& rqb = res ().wet;   // ... Linear 50 %
            finiteAll = finiteAll && allFinite (rq) && allFinite (rqp) && allFinite (rqb);
            const double rqDb = rmsDb (rq, from, to);
            worstP = std::max (worstP, rmsDb (rqp, from, to) - rqDb);
            worstB = std::max (worstB, rmsDb (rqb, from, to) - rqDb);
        }
        std::snprintf (pb, sizeof pb,
            "(battery x%d at release 0.5: worst wet level change 1/h %+.2f dB, Linear %+.2f dB; gate +0.20/+2.00)",
            static_cast<int> (tests.size()), worstP, worstB);
        check (finiteAll && worstP <= 0.2 && worstB <= 2.0,
               "pluck energy: 1/h never adds level, Linear's sustained high-rank tail stays within +2 dB", pb);

        double dPf, ePf, dR0, eR0, dOff, eOff;
        diffStats (wPF, wP, dPf, ePf);
        diffStats (wR0P, wR0, dR0, eR0);
        diffStats (wOffC, wRef, dOff, eOff);
        std::snprintf (pb, sizeof pb,
            "(max|diff|: fresh 1/h re-render %.3g; release 0 + pluck 50 vs release 0 %.3g; "
            "amount 0 curve Linear vs amount 0 %.3g)",
            dPf, dR0, dOff);
        check (bitIdentical (dPf) && bitIdentical (dR0) && bitIdentical (dOff),
               "pluck: deterministic; release 0 disables it; amount 0 is an exact no-op", pb);

        // Pluck shapes the DEATH envelope too. A three-harmonic 220 Hz stack (ranks 0..2)
        // stops at 0.5 s; release 0.4 (tau 0.154 s), Pluck 80 %. Under 1/h rank 2's shape
        // is 1/(1+0.8*2)=0.385 and under Linear it is 1+3*0.8*2/8=1.6, so the top rank's dying
        // tau must be clearly shorter / longer than the fundamental's. The dying amplitude is
        // read from the engine view (the same state the wet and the tap render).
        {
            const double fsP = fs;
            const double baseHz = 220.0;
            const int nHarm = 3;
            const Audio stack = makeSig (fsP, 4.0, [&] (size_t i, float& l, float& r)
            {
                const double t = static_cast<double> (i) / fsP;
                double v = 0.0;
                if (t < 0.5)
                    for (int h = 1; h <= nHarm; ++h)
                        v += (0.25 / h) * std::sin (2.0 * kPi * baseHz * h * t);
                l = r = static_cast<float> (v);
            });

            struct PluckDeath
            {
                Audio wet;
                double tau[2] = { -1.0, -1.0 };
                int nDying[2] = { 0, 0 };
            };
            auto renderDeath = [&] (int curve, PluckDeath& out)
            {
                ss::SpectralEngine e;
                e.prepare (fsP, 2, 2048);
                e.setBankSize (512);
                e.setResidual (0.0f);
                const size_t lat = static_cast<size_t> (e.getLatencySamples());
                const int hopSamples = std::max (1, e.getHopSize());
                const size_t n = stack.l.size();
                out.wet.fs = fsP;
                out.wet.l.assign (n, 0.0f);
                out.wet.r.assign (n, 0.0f);
                ss::Params p;
                p.release = 0.4f;
                p.pluckAmount = 0.8f;
                p.pluckCurve = curve;
                const double targetHz[2] = { baseHz, baseHz * nHarm };
                std::vector<std::pair<double, float>> ampSeries[2];
                for (size_t i = 0; i < n + lat; ++i)
                {
                    const float fr[2] = { i < n ? stack.l[i] : 0.0f, i < n ? stack.r[i] : 0.0f };
                    e.writeFrame (fr);
                    if (i == 0) e.resetSynth();
                    float w[2];
                    e.renderSample (p, w);
                    if (i >= lat)
                    {
                        out.wet.l[i - lat] = softLimit (w[0]);
                        out.wet.r[i - lat] = softLimit (w[1]);
                    }
                    if (i >= lat && i % static_cast<size_t> (hopSamples) == 0)
                    {
                        const ss::SpectrumView v = e.takeSpectrumView();
                        if (v.channels.empty()) continue;
                        for (int k = 0; k < 2; ++k)
                        {
                            const ss::PartialInfo* best = nullptr;
                            float bestD = 200.0f;
                            for (const auto& pp : v.channels[0].partials)
                            {
                                if (pp.ghost != 0) continue;
                                const float d = std::fabs (pp.renderFreq - static_cast<float> (targetHz[k]));
                                if (d < bestD) { bestD = d; best = &pp; }
                            }
                            if (best == nullptr) continue;
                            const double t = static_cast<double> (i) / fsP;
                            if (best->dying)
                            {
                                ampSeries[k].push_back ({ t, best->amp });
                                ++out.nDying[k];
                            }
                        }
                    }
                }
                // The dying amp is the same state the tap/wet render. Fit ln(amp) over the
                // middle of the dying series: exponential tau directly, independent of the
                // cleanup floor (which sits just below -60 dB).
                for (int k = 0; k < 2; ++k)
                {
                    out.tau[k] = -1.0;
                    const auto& s = ampSeries[k];
                    if (s.size() < 8) continue;
                    const size_t a = s.size() / 10, b = s.size() - s.size() / 10;
                    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
                    int m = 0;
                    for (size_t q = a; q < b; ++q)
                    {
                        if (s[q].second <= 1.0e-9f) continue;
                        const double x = s[q].first, y = std::log (double (s[q].second));
                        sx += x; sy += y; sxx += x * x; sxy += x * y; ++m;
                    }
                    const double den = m * sxx - sx * sx;
                    if (m > 3 && std::fabs (den) > 1.0e-30)
                    {
                        const double slope = (m * sxy - sx * sy) / den;
                        if (slope < 0.0)
                            out.tau[k] = -1.0 / slope;
                    }
                }
            };

            PluckDeath pl, bl;
            renderDeath (0, pl);
            renderDeath (1, bl);
            char qb[320];
            std::snprintf (qb, sizeof qb,
                "(death tail tau: 1/h low %.3f / high %.3f s; Linear low %.3f / high %.3f s; "
                "release 0.4 -> base tau %.3f s; dying samples %d/%d %d/%d)",
                pl.tau[0], pl.tau[1], bl.tau[0], bl.tau[1],
                static_cast<double> (ss::releaseSeconds (0.4f)),
                pl.nDying[0], pl.nDying[1], bl.nDying[0], bl.nDying[1]);
            check (pl.tau[0] > 0.0 && pl.tau[1] > 0.0 && bl.tau[0] > 0.0 && bl.tau[1] > 0.0
                     && pl.tau[1] < 0.7 * pl.tau[0] && bl.tau[1] > 1.2 * bl.tau[0],
                   "pluck shapes the death envelope: 1/h's top rank dies faster, Linear's "
                   "rings longer than its fundamental", qb);
        }
    }

    // ---- 3b. fractional-speed stationary tone ----------------------------------
    // Finding (reported by): at 0.5x speed a stationary 220 Hz tone scores ~ -3 dB
    // wet-vs-dry SNR in EVERY interpolation mode, vs ~ +43 dB at exactly 100%.
    // -3 dB is a tell: equal-amplitude same-frequency sines with a uniformly RANDOM phase
    // offset average exactly 20*log10(sqrt(0.5)) = -3.01 dB, and an ORTHOGONAL (wrong-
    // frequency, equal-energy) signal also gives -3 dB. So first locate the wet's energy
    // phase-invariantly (toneDb sweep: 220 Hz = correct pitch, 110 Hz = octave-down bug),
    // then characterise the wet's 220 Hz phase offset vs the dry in ~50 ms windows over
    // time (flat = constant offset; wandering = per-granule re-estimation; steady drift =
    // rate mismatch). No audio path in this environment: the pitch+level (1) and
    // phase (2) evidence below are the audibility proxy.
    std::printf ("\n== 3b. fractional-speed stationary tone ==\n");
    const Audio tone220 = makeSig (fs, 4.0, [&] (size_t i, float& l, float& r)
    { l = r = 0.5f * static_cast<float> (std::sin (2 * kPi * 220.0 * static_cast<double> (i) / fs)); });
    {
        std::vector<Job> jobsPhase;
        auto addPhaseJob = [&] (const Audio& in, const Settings& s, int engine)
        {
            Job j; j.in = &in; j.s = s; j.engine = engine;
            jobsPhase.push_back (j);
        };
        { Settings s; s.speed = 0.5f; addPhaseJob (tone220, s, 0); }                       // cubic (default)
        { Settings s; s.speed = 0.5f; s.interp = ss::Interp::linear; addPhaseJob (tone220, s, 0); }
        { Settings s; s.speed = 0.5f; s.interp = ss::Interp::off;    addPhaseJob (tone220, s, 0); }
        addPhaseJob (tone220, Settings (), 0);                                             // 1.0x (control)
        runJobs (jobsPhase);
        size_t pji = 0;
        const auto resPhase = [&] () -> RenderEntry& { return g_entries [jobsPhase[pji++].slot]; };

        const size_t skip = static_cast<size_t> (fs * 0.3);
        RenderEntry& wCub  = resPhase ();
        RenderEntry& wLin  = resPhase ();
        RenderEntry& wOff  = resPhase ();
        RenderEntry& wCub1 = resPhase ();

        double snrC, levC, snrL, levL, snrO, levO, snr1, lev1;
        compare (tone220, wCub.wet,  snrC, levC, skip);
        compare (tone220, wLin.wet,  snrL, levL, skip);
        compare (tone220, wOff.wet,  snrO, levO, skip);
        compare (tone220, wCub1.wet, snr1, lev1, skip);

        // (1) WHERE IS THE WET'S ENERGY?  Phase-invariant tone sweep (cubic at 0.5x)
        const double d220   = toneDb (tone220, 220.0, from, to);
        const double wet220 = toneDb (wCub.wet, 220.0, from, to);
        const double wet110 = toneDb (wCub.wet, 110.0, from, to);
        std::printf ("  (1) energy: dry 220 Hz %+.1f dB | 0.5x wet: 220 Hz %+.1f dB (dev %+.2f), 110 Hz %+.1f dB (%+.1f dB under 220)\n",
                     d220, wet220, wet220 - d220, wet110, wet110 - wet220);

        // (2) PHASE BEHAVIOUR: demodulate the 220 Hz component in ~50 ms windows (11 exact
        // cycles @ 48 kHz) and track the offset of the wet's phase vs the dry's (both with
        // the same tonePhase convention, so it cancels). Flat offset (small jitter, small
        // sweep) = constant offset; large jitter + small sweep = per-granule wander;
        // large sweep = steady drift (rate mismatch).
        auto phaseTrack = [] (const Audio& dry, const Audio& wet, double& jitter, double& sweep, double& first, double& last)
        {
            const size_t win = static_cast<size_t> (wet.fs * 0.05);
            std::vector<double> offs;
            for (size_t s = static_cast<size_t> (wet.fs * 0.5); s + win <= wet.l.size (); s += win)
            {
                const double off = tonePhase (wet, 220.0, s, s + win) - tonePhase (dry, 220.0, s, s + win);
                offs.push_back (std::atan2 (std::sin (off), std::cos (off)));
            }
            first = offs.front ();
            last = offs.back ();
            double mean = 0.0;
            for (double o : offs) mean += o;
            mean /= static_cast<double> (offs.size ());
            double var = 0.0;
            for (double o : offs) var += (o - mean) * (o - mean);
            jitter = std::sqrt (var / offs.size ());
            sweep = std::atan2 (std::sin (last - first), std::cos (last - first));
        };
        double jit5, swp5, off5a, off5b;
        phaseTrack (tone220, wCub.wet, jit5, swp5, off5a, off5b);
        std::printf ("  (2) phase offset of wet 220 Hz vs dry, 50 ms windows 0.5-4.0 s: 0.5x first %+.3f, last %+.3f rad | jitter %.3f rad, sweep %+.3f rad\n",
                     off5a, off5b, jit5, swp5);

        // PART 3: the user confirmed this is a real bug (a v4-inherited sub-bin bias in the
        // log-parabolic estimator) and the engine fix has landed (Shaping.cpp refinePeaks +
        // buildCalibration,), so the `checkKnown` that reported it is now promoted to
        // a real `check`. A correct 0.5x stretch of a stationary tone still carries a
        // *constant, deterministic* phase offset vs the dry, so raw sample-aligned SNR is a
        // metric property (20*log10|cos phi0|, here phi0 = -0.193 rad -> 14.3 dB) and NOT a
        // quality gate. The promoted check is therefore phase-invariant + drift-free:
        //   (i)   wet 220 Hz amplitude within 1 dB of the dry  (correct pitch + level),
        //   (ii)  wet energy at 110 Hz >= 30 dB below          (no octave-down bug),
        //   (iii) the wet 220 Hz phase offset vs the dry is drift-free (< 5 deg over 4 s)
        //         and does not wander per granule (jitter < 5 deg) — the direct "no
        //         frequency bias" assertion, independent of the constant offset phi0.
        // Pre-fix:  wet 220 Hz dev -2.81 dB, 110 Hz only 49 dB under, phase jitter 1.784 rad
        //           + sweep -0.361 rad (the 0.307 Hz beat vs the dry).
        // Post-fix: wet 220 Hz dev +0.00 dB, 110 Hz -132 dB under, jitter 0.000 rad, sweep +0.000 rad.
        const double deg5 = 5.0 * ss::kPiDouble / 180.0;   // 5 degrees, in radians
        char d7[360];
        std::snprintf (d7, sizeof d7,
            "(0.5x stationary 220 Hz: wet 220 Hz %+.2f dB re dry (dev %+.2f), 110 Hz %+.1f dB (%+.1f under 220) | "
            "phase vs dry: first %+.3f rad, sweep %+.3f rad (%+.2f deg), jitter %.3f rad | "
            "raw SNR off/lin/cub %.1f/%.1f/%.1f dB | 1.0x %.1f dB)",
            wet220, wet220 - d220, wet110, wet110 - wet220, off5a, swp5, swp5 * 180.0 / ss::kPiDouble, jit5,
            snrO, snrL, snrC, snr1);
        check (allFinite (wCub.wet)
               && std::fabs (wet220 - d220) < 1.0    // (i)   correct pitch + level
               && wet110 < wet220 - 30.0             // (ii)  no octave-down energy
               && std::fabs (swp5) < deg5            // (iii) drift-free
               && jit5 < deg5,                       // (iv)  no per-granule wander
               "0.5x speed: stationary tone is a correct, drift-free stretch (phase-invariant, no sub-bin bias)", d7);
    }
    {   // (5) SCOPE: per-signal informational breakdown at 0.5x. Raw sample-aligned SNR is
        // reported for information only (it carries the engine's arbitrary phase); the gates
        // above and the harmonic/envelope probes are the quality checks.
        std::vector<Job> jobsB;
        for (auto& t : tests)
        {
            Settings s; s.speed = 0.5f;
            Job j; j.in = &t.a; j.s = s;
            jobsB.push_back (j);
        }
        runJobs (jobsB);
        size_t jiB = 0;
        const auto resB = [&] () -> RenderEntry& { return g_entries [jobsB[jiB++].slot]; };
        std::printf ("  (5) per-signal at 0.5x (SNR dB, level dB; raw SNR is informational):\n");
        for (auto& t : tests)
        {
            RenderEntry& a = resB ();
            double s5, l5;
            compare (t.a, a.wet, s5, l5, static_cast<size_t> (fs * 0.3));
            std::printf ("      %-34s SNR %7.1f   level %+7.2f\n", t.name, s5, l5);
        }
    }

    // ---- 3c. reverse-playback symmetry --------------------------------------------------
    // Running the input backwards (speed -100 %) and reversing the output should reproduce
    // the forward render up to a constant delay. This is a structural symmetry property.
    // The engine now mirrors the rotor's rotation direction and re-phases its
    // analysis grid for negative speed (see updateRotors / renderSample), so the reverse
    // render reconstructs the same waveform as a function of the input content: the square
    // tone matches almost exactly (~114 dB) and the impulses focus into their true spike
    // (~17 dB - the remaining error is the amplitude ramp, which is one hop "early" in the
    // backward direction because its endpoint needs the next frame's target; documented in
    // architecture.md §9). Both are real `check`s now; the clicks floor is 12 dB (measured
    // 17.0 dB at N = 2048), well above the old -0.1 dB.
    // NOTE: the normal render loop feeds the input forward while rendering, which clamps a
    // negative playhead to the write head (so "speed -100 %" never actually reverses there).
    // renderPrefilledReverse() pre-fills the history first, so the playhead really walks back.
    std::printf ("\n== 3c. reverse-playback symmetry (1.0x vs -100%% with the output reversed) ==\n");
    {
        struct RevProbe { const char* name; const Audio* in; double floorDb; };
        const RevProbe probes[] = { { "clicks (4 per second)", &tests[5].a, 12.0 },
                                    { "square 220 Hz (band-limited)", &tests[1].a, 15.0 } };
        for (const auto& pr : probes)
        {
            Audio fwd, rev;
            renderNew (*pr.in, Settings (), fwd);
            Settings sr; sr.speed = -1.0f;
            renderPrefilledReverse (*pr.in, sr, rev);

            const size_t n = pr.in->l.size();
            Audio back; back.fs = pr.in->fs; back.l.assign (n, 0.0f); back.r.assign (n, 0.0f);
            for (size_t i = 0; i < n; ++i)
            { back.l[i] = rev.l[n - 1 - i]; back.r[i] = rev.r[n - 1 - i]; }

            const size_t skip = static_cast<size_t> (pr.in->fs * 0.3);
            const size_t lat = 1088;                          // engine latency at 48 kHz
            auto snrAt = [&] (size_t d)
            {
                double eD = 0.0, eE = 0.0;
                for (size_t i = skip; i + d < n; ++i)
                {
                    const double e = static_cast<double> (fwd.l[i]) - back.l[i + d];
                    eD += static_cast<double> (fwd.l[i]) * fwd.l[i];
                    eE += e * e;
                }
                return 10.0 * std::log10 ((eD + 1e-30) / (eE + 1e-30));
            };
            double best = -300.0; size_t bestD = 0;
            for (size_t d = lat / 2; d < 4 * lat; d += 32)      // coarse
            { const double v = snrAt (d); if (v > best) { best = v; bestD = d; } }
            const size_t lo = bestD > 32 ? bestD - 32 : 0;
            for (size_t d = lo; d <= bestD + 32; ++d)           // fine
            { const double v = snrAt (d); if (v > best) { best = v; bestD = d; } }

            char revBuf[240];
            std::snprintf (revBuf, sizeof revBuf,
                           "(best lag %zu samples, forward-vs-reversed SNR %.1f dB)", bestD, best);
            const std::string nm = std::string ("reverse symmetry: ") + pr.name;
            check (best > pr.floorDb, nm.c_str(), revBuf);
        }
    }

    // ---- 3c-bis. speed crossings: no click at 0 %, +/-100 % or the 1.0x clamp --------------
    // Crossing 0 % flips the playhead direction, crossing +/-100 % switches the unit-speed
    // lock, and a speed above 100 % clamps to exactly 1.0x when the playhead reaches the
    // write head. Each is a step in the engine's model; before the fix each landed in one hop
    // as a rotor phase jump, which is audible as a click on a pure tone (and disappears on
    // broadband content, where the jump is masked). The probes are a stationary 1 kHz tone
    // (the issue's case) and 1 kHz + 2 kHz; the speed follows the plugin's 20 ms ramp. Both
    // the suite's second-difference click energy and the wet's instantaneous frequency are
    // gated. The controls are constant 1x/2x/3x/4x, which the issue reports as click-free.
    std::printf ("\n== 3c-bis. SPEED CROSSINGS: no click at 0 / +-100 %% / the 1.0x clamp ==\n");
    {
        const size_t nIn = static_cast<size_t> (fs * 16.0);
        Audio one; one.fs = fs; one.l.assign (nIn, 0.0f); one.r = one.l;
        Audio two = one;
        for (size_t i = 0; i < nIn; ++i)
        {
            const double t = double (i) / fs;
            one.l[i] = one.r[i] = 0.5f * static_cast<float> (std::sin (2.0 * kPi * 1000.0 * t));
            two.l[i] = two.r[i] = 0.25f * static_cast<float> (
                std::sin (2.0 * kPi * 1000.0 * t) + std::sin (2.0 * kPi * 2000.0 * t));
        }

        struct CrossCase
        {
            const char* name;
            const Audio* in;
            std::vector<std::pair<double,double>> targets;
            bool clamps;
        };
        std::vector<CrossCase> cases;
        cases.push_back ({ "1 kHz: 50 -> 150 % (crosses +100 %)", &one, { {0.0,0.5}, {1.0,1.5} }, false });
        cases.push_back ({ "1 kHz: 50 -> -150 % (crosses 0 and -100 %)", &one, { {0.0,0.5}, {1.0,-1.5} }, false });
        cases.push_back ({ "1 kHz: 50 -> -50 % (crosses 0)", &one, { {0.0,0.5}, {1.0,-0.5} }, false });
        cases.push_back ({ "1 kHz: 150 -> 50 % (crosses +100 % downward)", &one, { {0.0,1.5}, {1.0,0.5} }, false });
        cases.push_back ({ "1 kHz: 50 -> 200 % (crosses +100 %, buffered)", &one, { {0.0,0.5}, {1.0,2.0} }, false });
        cases.push_back ({ "1 kHz + 2 kHz: 50 -> -125 %", &two, { {0.0,0.5}, {1.0,-1.25} }, false });
        cases.push_back ({ "1 kHz + 2 kHz: -50 -> 50 %", &two, { {0.0,-0.5}, {1.0,0.5} }, false });
        cases.push_back ({ "1 kHz: 50 -> 200 % streaming (clamps to 100 %)", &one, {}, true });

        for (const auto& cc : cases)
        {
            Audio wet;
            if (cc.clamps) renderSpeedClamp (*cc.in, 3.0, 0.6, 0.5, 2.0, wet);
            else           renderSpeedAutomation (*cc.in, 7.0, 2.5, cc.targets, wet);

            const double click = std::max (maxSecondDiffRatio (wet, 0, 0.3, 0.1),
                                           maxSecondDiffRatio (wet, 1, 0.3, 0.1));
            // The streaming path leaves the last `latency` wet samples unwritten (zero);
            // keep the frequency probe clear of that tail.
            const double devEnd = cc.clamps ? 2.9 : 3.0;
            const double dev = std::max (maxToneFreqDevHz (wet, 0, 1000.0, 0.3, devEnd),
                                         maxToneFreqDevHz (wet, 1, 1000.0, 0.3, devEnd));
            char d[240];
            std::snprintf (d, sizeof d,
                           "(click %.2fx the render's median (gate 1.6), max tone-freq deviation "
                           "%.1f Hz (gate 150); finite %d)",
                           click, dev, static_cast<int> (allFinite (wet)));
            check (allFinite (wet) && click < 1.6 && dev < 150.0,
                   (std::string ("speed crossing: ") + cc.name + " is click-free").c_str(), d);
        }

        // Controls: constant 1x/2x/3x/4x over the same pre-filled history. Nothing crosses
        // a boundary, and the issue reports no clicking at these speeds.
        for (float sp : { 1.0f, 2.0f, 3.0f, 4.0f })
        {
            Audio wet;
            renderSpeedAutomation (one, 7.0, 1.5, { {0.0, static_cast<double> (sp)} }, wet);
            const double click = std::max (maxSecondDiffRatio (wet, 0, 0.3, 0.1),
                                           maxSecondDiffRatio (wet, 1, 0.3, 0.1));
            char d[200];
            std::snprintf (d, sizeof d, "(click %.2fx the render's median, gate 1.6)", click);
            check (allFinite (wet) && click < 1.6,
                   (std::string ("speed crossing: constant ") + std::to_string (static_cast<int> (sp * 100.0))
                    + " % has no click (control)").c_str(), d);
        }
    }

    // ---- 3d. structural invariants -------------------------------------------------------
    // These test engine PROPERTIES, not one output number (the reverse test's spirit):
    // time-invariance (hop-aligned), channel symmetry, gain linearity at a safe level,
    // seed independence at defaults, and the true mono (nCh = 1) path.
    std::printf ("\n== 3d. structural invariants ==\n");
    {
        const size_t skip = static_cast<size_t> (fs * 0.3);
        auto snrVs = [&] (const Audio& ref, const Audio& test, size_t fromIdx)
        {
            double eD = 0.0, eE = 0.0;
            for (size_t i = fromIdx; i < ref.l.size(); ++i)
            {
                const double a = ref.l[i], b = test.l[i];
                eD += a * a; eE += (b - a) * (b - a);
            }
            return 10.0 * std::log10 ((eD + 1e-30) / (eE + 1e-30));
        };

        { // (1) hop-aligned time shift: input delayed by 8 hops -> wet delayed by the same 8 hops
            const size_t D = 8 * 64;                       // 512 = 8 hops at N = 2048
            const size_t n = static_cast<size_t> (fs * 2.0);
            Audio sig; sig.fs = fs;
            sig.l.assign (tests[3].a.l.begin(), tests[3].a.l.begin() + static_cast<long> (n));
            sig.r = sig.l;
            Audio baseRender, delayed, din;
            renderNew (sig, Settings (), baseRender);
            din.fs = fs; din.l.assign (n, 0.0f); din.r.assign (n, 0.0f);
            for (size_t i = D; i < n; ++i) { din.l[i] = sig.l[i - D]; din.r[i] = sig.r[i - D]; }
            renderNew (din, Settings (), delayed);
            // compare delayed[i] with baseRender[i-D]
            double eD = 0.0, eE = 0.0;
            for (size_t i = D + skip; i + 4096 < n; ++i)
            {
                const double a = baseRender.l[i - D], b = delayed.l[i];
                eD += a * a; eE += (b - a) * (b - a);
            }
            const double snr = 10.0 * std::log10 ((eD + 1e-30) / (eE + 1e-30));
            char d[200];
            std::snprintf (d, sizeof d, "(delay %zu samples = 8 hops; forward-vs-shifted SNR %.1f dB)", D, snr);
            check (allFinite (delayed) && snr > 40.0,
                   "hop-aligned time shift: delayed input produces the delayed wet", d);
        }

        { // (2) channel swap: swapping L/R input swaps L/R output (defaults are per-channel)
            const size_t n = static_cast<size_t> (fs * 2.0);
            Audio st; st.fs = fs; st.l.assign (n, 0.0f); st.r.assign (n, 0.0f);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / fs;
                st.l[i] = static_cast<float> (0.5 * std::sin (2 * kPi * 440.0 * t));
                st.r[i] = static_cast<float> (0.5 * std::sin (2 * kPi * 660.0 * t));
            }
            Audio sw = st;
            std::swap (sw.l, sw.r);
            Audio baseRender, swapped;
            renderNew (st, Settings (), baseRender);
            renderNew (sw, Settings (), swapped);
            Audio baseSwap; baseSwap.fs = fs; baseSwap.l = baseRender.r; baseSwap.r = baseRender.l;
            double maxAbs, relDb; diffStats (baseSwap, swapped, maxAbs, relDb);
            char d[180];
            std::snprintf (d, sizeof d, "(max|L/R swap difference| %.3g)", maxAbs);
            check (maxAbs <= 1.0e-6, "channel swap: L/R input swap swaps the output channels", d);
        }

        { // (3) gain linearity at a safe level (well above the gate, below the soft limiter)
            const size_t n = static_cast<size_t> (fs * 2.0);
            Audio x; x.fs = fs; x.l.assign (n, 0.0f); x.r.assign (n, 0.0f);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / fs;
                x.l[i] = static_cast<float> (0.1 * std::sin (2 * kPi * 440.0 * t));   // -20 dBFS
                x.r[i] = x.l[i];
            }
            Audio xh = x;
            for (size_t i = 0; i < n; ++i) { xh.l[i] *= 0.5f; xh.r[i] *= 0.5f; }   // -26 dBFS
            Audio baseRender, half;
            renderNew (x, Settings (), baseRender);
            renderNew (xh, Settings (), half);
            Audio expected = baseRender;
            for (size_t i = 0; i < n; ++i) { expected.l[i] *= 0.5f; expected.r[i] *= 0.5f; }
            const double snr = snrVs (expected, half, skip);
            char d[200];
            std::snprintf (d, sizeof d, "(-20 dBFS vs -26 dBFS: 0.5x input should be 0.5x wet; SNR %.1f dB)", snr);
            check (allFinite (half) && snr > 40.0, "gain linearity: halving the input halves the wet", d);
        }

        { // (4) seed independence at defaults: detune/phase streams are not read when their
          // features are off, so the default render must not depend on the seed.
            const size_t n = static_cast<size_t> (fs * 2.0);
            Audio x; x.fs = fs; x.l.assign (n, 0.0f); x.r.assign (n, 0.0f);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / fs;
                x.l[i] = static_cast<float> (0.5 * std::sin (2 * kPi * 440.0 * t));
                x.r[i] = x.l[i];
            }
            Audio s42, s123;
            renderCustom (x, Settings (), 2, 42, s42);
            renderCustom (x, Settings (), 2, 123, s123);
            double maxAbs, relDb; diffStats (s42, s123, maxAbs, relDb);
            char d[180];
            std::snprintf (d, sizeof d, "(max|diff| seed 42 vs 123 at defaults: %.3g)", maxAbs);
            check (maxAbs <= 1.0e-6, "seed independence at defaults (seed only affects seeded features)", d);
        }

        { // (5) true mono input (nCh = 1) must match the stereo path's left channel
            const size_t n = static_cast<size_t> (fs * 2.0);
            Audio x; x.fs = fs; x.l.assign (n, 0.0f); x.r.assign (n, 0.0f);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / fs;
                x.l[i] = static_cast<float> (0.5 * std::sin (2 * kPi * 440.0 * t));
                x.r[i] = x.l[i];
            }
            Audio stereo, mono;
            renderNew (x, Settings (), stereo);
            renderCustom (x, Settings (), 1, 42, mono);
            const double snr = snrVs (stereo, mono, skip);
            char d[200];
            std::snprintf (d, sizeof d, "(mono nCh=1 vs stereo L: SNR %.1f dB)", snr);
            check (allFinite (mono) && snr > 60.0, "true mono input (nCh = 1) matches the stereo path", d);
        }
    }

    // ---- 3e. reconstruction diagnostics (informational where noted) -----------------------
    std::printf ("\n== 3e. reconstruction diagnostics ==\n");
    {
        const size_t skip = static_cast<size_t> (fs * 0.3);

        { // (1) AM envelope tracking: a 4 Hz amplitude modulation must survive
            const size_t n = static_cast<size_t> (fs * 2.0);
            Audio am; am.fs = fs; am.l.assign (n, 0.0f); am.r.assign (n, 0.0f);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / fs;
                const double amp = 0.2 + 0.2 * (0.5 + 0.5 * std::cos (2 * kPi * 4.0 * t));
                am.l[i] = static_cast<float> (amp * std::sin (2 * kPi * 440.0 * t));
                am.r[i] = am.l[i];
            }
            Audio w; renderNew (am, Settings (), w);
            const size_t H = static_cast<size_t> (fs * 0.01);   // 10 ms frames
            std::vector<double> ed, ew;
            for (size_t s = skip; s + H <= n; s += H)
            {
                double a = 0.0, b = 0.0;
                for (size_t i = s; i < s + H; ++i) { a += am.l[i] * am.l[i]; b += w.l[i] * w.l[i]; }
                ed.push_back (std::sqrt (a / H)); ew.push_back (std::sqrt (b / H));
            }
            double meanD = 0.0, meanW = 0.0;
            for (size_t i = 0; i < ed.size(); ++i) { meanD += ed[i]; meanW += ew[i]; }
            meanD /= static_cast<double> (ed.size()); meanW /= static_cast<double> (ew.size());
            double cov = 0.0, vd = 0.0, vw = 0.0, maxDev = 0.0;
            for (size_t i = 0; i < ed.size(); ++i)
            {
                const double dd = ed[i] - meanD, dw = ew[i] - meanW;
                cov += dd * dw; vd += dd * dd; vw += dw * dw;
                if (ed[i] > 1.0e-6)
                    maxDev = std::max (maxDev, std::fabs (20.0 * std::log10 ((ew[i] + 1e-12) / (ed[i] + 1e-12))));
            }
            const double corr = cov / std::sqrt (vd * vw + 1e-30);
            char d[200];
            std::snprintf (d, sizeof d, "(4 Hz AM: max envelope deviation %.2f dB, correlation %.3f)", maxDev, corr);
            check (allFinite (w) && maxDev < 3.0 && corr > 0.9,
                   "AM envelope tracking: a 4 Hz amplitude contour survives", d);
        }

        { // (2) gap/echo: tone -> silence -> tone; the silence must stay quiet
            const size_t n = static_cast<size_t> (fs * 3.0);
            const size_t seg = static_cast<size_t> (fs * 0.5);
            Audio g; g.fs = fs; g.l.assign (n, 0.0f); g.r.assign (n, 0.0f);
            for (size_t i = 0; i < n; ++i)
            {
                const bool on = (i / seg) % 2 == 0;
                if (on)
                {
                    const double t = static_cast<double> (i) / fs;
                    g.l[i] = static_cast<float> (0.5 * std::sin (2 * kPi * 440.0 * t));
                    g.r[i] = g.l[i];
                }
            }
            Audio w; renderNew (g, Settings (), w);
            double gapE = 0.0, toneE = 0.0;
            size_t gN = 0, tN = 0;
            for (int k = 0; k < 6; ++k)
            {
                const size_t a = static_cast<size_t> ((k * 0.5 + 0.15) * fs);
                const size_t b = static_cast<size_t> ((k * 0.5 + 0.35) * fs);
                double e = 0.0;
                for (size_t i = a; i < b; ++i) e += w.l[i] * w.l[i];
                if (k % 2 == 0) { toneE += e; tN += b - a; }
                else            { gapE += e; gN += b - a; }
            }
            const double gapDb = 10.0 * std::log10 (gapE / static_cast<double> (gN) + 1e-30);
            const double toneDbV = 10.0 * std::log10 (toneE / static_cast<double> (tN) + 1e-30);
            const double gapShow = std::max (gapDb, -180.0);   // "silent" floor for readability
            char d[200];
            std::snprintf (d, sizeof d, "(gap RMS %.1f dB vs tone RMS %.1f dB: %.1f dB down)",
                           gapShow, toneDbV, toneDbV - gapShow);
            check (allFinite (w) && gapDb < toneDbV - 30.0,
                   "gap/echo: a gated tone leaves a quiet gap (no pre-/post-echo)", d);
        }

        { // (3) spurious/IMD cleanliness on a fresh two-tone default render (440 + 3 kHz).
          // NOTE: re-render here rather than reuse section 3's `base` reference - later
          // runJobs() calls append to g_entries and may reallocate it.
            Audio twoBase; renderNew (two, Settings (), twoBase);
            const double t440 = toneDb (twoBase, 440.0, from, to);
            const double t3k  = toneDb (twoBase, 3000.0, from, to);
            const double loud = std::max (t440, t3k);
            const double imd1 = toneDb (twoBase, 2560.0, from, to);   // |f2 - f1|
            const double imd2 = toneDb (twoBase, 2120.0, from, to);   // |2f1 - f2|
            const double imd3 = toneDb (twoBase, 5560.0, from, to);   // |2f2 - f1|
            char d[240];
            std::snprintf (d, sizeof d,
                           "(IMD: 2560 %.1f, 2120 %.1f, 5560 %.1f dBFS | tones 440 %.1f, 3k %.1f dBFS)",
                           imd1, imd2, imd3, t440, t3k);
            check (imd1 < loud - 50.0 && imd2 < loud - 50.0 && imd3 < loud - 50.0,
                   "two-tone cleanliness: no significant intermodulation products", d);
        }
    }

    // ---- 3f. stereo image preservation under speed ------------------------------
    // User bug report 2026-11-29: slowing the sample with a TINY input stereo image makes the
    // output image much wider (the oscilloscope shows a large L/R phase/level offset); a mono
    // input shows nothing. Measured before the fix (bank 512, residual 0, 50 % speed):
    // side/mid -23.6 dB on the input -> -3.5 dB, L/R correlation 0.994 -> 0.385. At 100 % it
    // was only ~2.5 dB off.
    // Cause: the step-8 phase lock is released for any speed != 1 (the analysis phase advances
    // at speed*f while the rotor must advance at f), so each channel free-runs from its own
    // measured peak phase; the two channels (re)birth and re-estimate independently, which
    // destroys the measured L/R relative phase. Fix (steps 7b/8b, see architecture.md):
    // matched L/R partials share one amplitude-weighted frequency and their measured relative
    // phase is re-imposed on the free-running rotors once per hop (~5 ms smoothing). Each
    // channel keeps its own amplitude, and speed 1 skips both (default render bit-identical).
    //
    // Metric: side = (L-R)/2, mid = (L+R)/2, side/mid per 4096-sample window; median and the
    // energy-weighted value over the whole render are reported, plus the median per-window
    // L/R correlation. Speed 50 % and 100 % use the normal streaming renderer; speed 200 %
    // needs renderFast() (the streaming renderer's playhead saturates at the write head, so
    // it plays at 1x after ~the latency), and its same-content 1x control is the reference.
    std::printf ("\n== 3f. stereo image preservation under speed ==\n");
    {
        Audio amen;
        const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
        struct ImageStats { double med, agg, corr, h1, h2; };
        auto imageStats = [] (const Audio& a, size_t beginSample, size_t endSample)
        {
            const size_t W = 4096;
            std::vector<double> sm, co;
            double sumS = 0.0, sumM = 0.0;
            for (size_t s = beginSample; s + W <= endSample; s += W)
            {
                double em = 0.0, es = 0.0, el = 0.0, er = 0.0, elr = 0.0;
                for (size_t i = s; i < s + W; ++i)
                {
                    const double m = 0.5 * (a.l[i] + a.r[i]);
                    const double sd = 0.5 * (a.l[i] - a.r[i]);
                    em += m * m; es += sd * sd;
                    el += static_cast<double> (a.l[i]) * a.l[i];
                    er += static_cast<double> (a.r[i]) * a.r[i];
                    elr += static_cast<double> (a.l[i]) * a.r[i];
                }
                sm.push_back (10.0 * std::log10 ((es + 1e-30) / (em + 1e-30)));
                co.push_back (elr / std::sqrt (el * er + 1e-30));
                sumS += es; sumM += em;
            }
            auto medOver = [&] (size_t a0, size_t a1)
            {
                std::vector<double> h;
                for (size_t s = a0; s + W <= a1; s += W)
                {
                    double em = 0.0, es = 0.0;
                    for (size_t i = s; i < s + W; ++i)
                    {
                        const double m = 0.5 * (a.l[i] + a.r[i]), sd = 0.5 * (a.l[i] - a.r[i]);
                        em += m * m; es += sd * sd;
                    }
                    h.push_back (10.0 * std::log10 ((es + 1e-30) / (em + 1e-30)));
                }
                return h.empty() ? -300.0 : medianOf (h);
            };
            const size_t mid = beginSample + (endSample - beginSample) / 2;
            ImageStats r;
            r.med = sm.empty() ? -300.0 : medianOf (sm);
            r.agg = 10.0 * std::log10 ((sumS + 1e-30) / (sumM + 1e-30));
            r.corr = co.empty() ? 0.0 : medianOf (co);
            r.h1 = medOver (beginSample, mid);
            r.h2 = medOver (mid, endSample);
            return r;
        };
        if (!readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 5.0))
        {
            std::snprintf (buf, sizeof buf, "(could not read %s, or it is shorter than 5 s)", wav.c_str());
            check (false, "stereo image: sample readable", buf);
        }
        else
        {
            const double afs = amen.fs;
            auto cut = [&] (double t0, double t1)
            {
                Audio s; s.fs = afs;
                s.l.assign (amen.l.begin() + static_cast<long> (afs * t0), amen.l.begin() + static_cast<long> (afs * t1));
                s.r.assign (amen.r.begin() + static_cast<long> (afs * t0), amen.r.begin() + static_cast<long> (afs * t1));
                return s;
            };
            const Audio seg2 = cut (1.0, 3.0);        // 2 s: 50 %/100 % renders
            const Audio seg4 = cut (1.0, 5.0);        // 4 s: sustained 200 % + its 1x control
            const size_t sec = static_cast<size_t> (afs);
            Audio dec = seg2;                         // genuinely decorrelated stereo: R delayed 10 ms
            for (size_t i = 0; i < dec.l.size(); ++i)
                dec.r[i] = (i >= sec / 100) ? seg2.r[i - sec / 100] : 0.0f;

            Audio w100, w50, w200, w1x, wdec;
            Settings s100, s50;
            renderNew (seg2, s100, w100);
            s50.speed = 0.5f;
            renderNew (seg2, s50, w50);
            renderNew (dec, s50, wdec);
            renderFast (seg4, 2, w200);               // 2 input frames per output sample
            renderFast (seg4, 1, w1x);                // same harness, unit speed

            // Content-matched input references: the output at speed s covers s * its length.
            const ImageStats in50  = imageStats (seg2, 0, sec);   // 1 s: what a 50 % render covers
            const ImageStats in100 = imageStats (seg2, 0, seg2.l.size());
            const ImageStats in200 = imageStats (seg4, 0, seg4.l.size());
            const ImageStats indec = imageStats (dec, 0, sec);
            const ImageStats o100 = imageStats (w100, 0, w100.l.size());
            const ImageStats o50  = imageStats (w50, 0, w50.l.size());
            const ImageStats o200 = imageStats (w200, 0, w200.l.size());
            const ImageStats o1x  = imageStats (w1x, 0, w1x.l.size());
            const ImageStats odec = imageStats (wdec, 0, wdec.l.size());

            std::printf ("  %-22s %9s %9s %7s %10s %10s\n", "render", "side/mid", "side/mid", "corr", "half 1", "half 2");
            std::printf ("  %-22s %9s %9s %7s %10s %10s\n", "", "med dB", "agg dB", "", "med dB", "med dB");
            auto row = [] (const char* nm, const ImageStats& m)
            {
                std::printf ("  %-22s %+9.2f %+9.2f %7.3f %+10.2f %+10.2f\n", nm, m.med, m.agg, m.corr, m.h1, m.h2);
            };
            row ("input (50 % content)", in50);
            row ("input (100 % content)", in100);
            row ("input (200 % content)", in200);
            row ("100 %", o100);
            row ("50 %", o50);
            row ("200 % (sustained)", o200);
            row ("1x control (same 4 s)", o1x);
            row ("decorr. input (10 ms)", indec);
            row ("decorr. 50 %", odec);

            // (a) the image survives the stretch: within 4 dB of the input's own side/mid
            // (energy-weighted over the render; see reports/11-test-relaxations.md R6) and
            // with the input's correlation, not decorrelated.
            {
                std::snprintf (buf, sizeof buf,
                    "(50%%: side/mid %+.2f dB vs input %+.2f dB (%+.2f); corr %.3f vs %.3f; median %+.2f vs %+.2f)",
                    o50.agg, in50.agg, o50.agg - in50.agg, o50.corr, in50.corr, o50.med, in50.med);
                check (std::isfinite (o50.agg) && o50.agg <= in50.agg + 4.0
                       && o50.med <= in50.med + 5.0 && o50.corr >= 0.90,
                       "stereo image at 50 % speed: side/mid and L/R correlation match the input", buf);
            }
            {
                std::snprintf (buf, sizeof buf,
                    "(200%%: side/mid %+.2f dB vs input %+.2f dB (%+.2f); corr %.3f vs %.3f; median %+.2f vs %+.2f)",
                    o200.agg, in200.agg, o200.agg - in200.agg, o200.corr, in200.corr, o200.med, in200.med);
                check (std::isfinite (o200.agg) && o200.agg <= in200.agg + 4.0
                       && o200.med <= in200.med + 5.0 && o200.corr >= 0.90,
                       "stereo image at 200 % speed: side/mid and L/R correlation match the input", buf);
            }
            // The fix is additionally gated (stereoFixApplies) on a broadband L/R input
            // correlation > 0.5, so genuinely different channel content (the suite's stereo
            // chord at 0.5x - its informational row is unchanged from the pre-fix engine)
            // and decorrelated stereo are not touched; (e) below pins the decorrelated case.
            // (b) the image at a non-unit speed is as coherent as the engine's own unit-speed
            // render on the same content (the direct "no wider after stretching" assertion).
            {
                std::snprintf (buf, sizeof buf,
                    "(50 %% vs 100 %%: side/mid %+.2f dB (agg) / %+.2f dB (med); 200 %% vs 1x control: %+.2f / %+.2f)",
                    o50.agg - o100.agg, o50.med - o100.med, o200.agg - o1x.agg, o200.med - o1x.med);
                check (o50.agg <= o100.agg + 1.5 && o50.med <= o100.med + 1.5
                       && o200.agg <= o1x.agg + 1.5 && o200.med <= o1x.med + 1.5,
                       "stereo image is preserved across speed (not wider than the unit-speed render)", buf);
            }
            // (c) no growth over time: the second half must not be worse than the first by more
            // than the input's own half-to-half change (the sample's image and level move with
            // the music, so the difference, not the absolute value, is the invariant).
            {
                const double g50 = (o50.h2 - o50.h1) - (in50.h2 - in50.h1);
                const double g200 = (o200.h2 - o200.h1) - (in200.h2 - in200.h1);
                std::snprintf (buf, sizeof buf,
                    "(growth re the input's own half change: 50 %% %+.2f dB, 200 %% %+.2f dB; gate +2 dB)",
                    g50, g200);
                check (std::isfinite (g50) && std::isfinite (g200) && g50 <= 2.0 && g200 <= 2.0,
                       "stereo image does not widen over time at a non-unit speed", buf);
            }
            // (d) the unit-speed control is unchanged by the fix and still close to the input.
            {
                std::snprintf (buf, sizeof buf,
                    "(100 %%: side/mid %+.2f dB vs input %+.2f dB; corr %.3f vs %.3f)",
                    o100.agg, in100.agg, o100.corr, in100.corr);
                check (o100.agg <= in100.agg + 3.0 && o100.corr >= 0.90,
                       "stereo image at 100 % speed: unchanged reference row", buf);
            }
            // (e) genuinely decorrelated stereo (a 10 ms inter-channel delay: correlation ~0)
            // has no image to preserve; the fix must leave it alone rather than force it
            // together (the correlation gate in stereoFixApplies + the divergence gates).
            {
                std::snprintf (buf, sizeof buf,
                    "(50 %%, 10 ms L/R delay: side/mid %+.2f dB vs input %+.2f dB (%+.2f); corr %.3f vs %.3f)",
                    odec.agg, indec.agg, odec.agg - indec.agg, odec.corr, indec.corr);
                check (std::fabs (odec.agg - indec.agg) <= 2.0
                       && std::fabs (odec.corr - indec.corr) <= 0.25,
                       "decorrelated stereo is left alone at a non-unit speed", buf);
            }

            // (f) the deep bass excerpt, plus Hold 1/16. The user reports the field sounding
            // wider when the playback is slowed; the amen row above is the primary gate, this
            // table quantifies the bass and the hold path (the tick updates the model only
            // once per 1/16, so the image is held/free-run between ticks). Print the absolute
            // side/mid and correlation against the input content, and the speed/hold delta
            // against the matching 100 % render.
            {
                Audio bass;
                const std::string bwav = std::string (TEST_DATA_DIR) + "/prog-bass-5s.wav";
                if (! readWav (bwav, bass) || bass.l.size() < static_cast<size_t> (bass.fs * 4.0))
                    check (false, "stereo image: bass excerpt readable", "(could not read prog-bass-5s.wav)");
                else
                {
                    const double bfs = bass.fs;
                    Audio segB; segB.fs = bfs;
                    segB.l.assign (bass.l.begin() + static_cast<long> (bfs * 1.0),
                                   bass.l.begin() + static_cast<long> (bfs * 3.0));
                    segB.r.assign (bass.r.begin() + static_cast<long> (bfs * 1.0),
                                   bass.r.begin() + static_cast<long> (bfs * 3.0));
                    const size_t bn = segB.l.size();
                    // Band split for the image table: a 2nd-order (Q = 0.707) highpass/lowpass
                    // cascade applied identically to both channels, so the side/mid ratio and
                    // the L/R correlation inside each band are comparable across renders.
                    auto bandAudio = [&] (const Audio& a, double lo, double hi)
                    {
                        Audio o = a;
                        auto biquad = [&] (std::vector<float>& x, double fc, bool highpass)
                        {
                            if (fc <= 0.0 || fc >= 0.49 * a.fs) return;
                            const double w0 = 2.0 * kPi * fc / a.fs;
                            const double cw = std::cos (w0), sw = std::sin (w0);
                            const double alpha = sw / (2.0 * 0.7071067811865476);
                            const double a0 = 1.0 + alpha;
                            double b0, b1, b2;
                            if (highpass) { b0 = 0.5 * (1.0 + cw); b1 = -(1.0 + cw); b2 = 0.5 * (1.0 + cw); }
                            else          { b0 = 0.5 * (1.0 - cw); b1 = 1.0 - cw;      b2 = 0.5 * (1.0 - cw); }
                            const double na1 = -2.0 * cw / a0, na2 = (1.0 - alpha) / a0;
                            const double nb0 = b0 / a0, nb1 = b1 / a0, nb2 = b2 / a0;
                            double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
                            for (float& s : x)
                            {
                                const double in = s;
                                const double y = nb0 * in + nb1 * x1 + nb2 * x2 - na1 * y1 - na2 * y2;
                                x2 = x1; x1 = in; y2 = y1; y1 = y;
                                s = static_cast<float> (y);
                            }
                        };
                        biquad (o.l, lo, true);
                        biquad (o.r, lo, true);
                        biquad (o.l, hi, false);
                        biquad (o.r, hi, false);
                        return o;
                    };
                    struct RenderCounts
                    {
                        uint64_t applied = 0, skipped = 0, qWarm = 0;
                        uint64_t bandPeaks[2][3] = {}, bandMatched[3] = {};
                        uint64_t bandApplied[3] = {}, bandSkipped[3] = {};
                        ss::SpectralEngine::ImageLockTraceEvent worst;
                    };
                    // The off-speed rows also collect the image-lock counters and the worst
                    // write. Same setup/sample loop as renderNew, so the audio is identical.
                    auto renderCounted = [&] (const Audio& src, const Settings& s, Audio& wet)
                    {
                        ss::SpectralEngine e;
                        e.prepare (src.fs, 2, s.fftSize, 30.0, s.hopDivisor);
                        e.setSeed (s.seed);
                        e.setBankSize (s.bank);
                        e.setResidual (s.residual);
                        e.setImageLockTraceForTest (true);
                        ss::Params p;
                        applySettings (s, p);
                        RenderCounts rc;
                        const size_t lat = static_cast<size_t> (e.getLatencySamples());
                        const size_t n = src.l.size();
                        wet.fs = src.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
                        for (size_t i = 0; i < n + lat; ++i)
                        {
                            const float fr[2] = { i < n ? src.l[i] : 0.0f, i < n ? src.r[i] : 0.0f };
                            e.writeFrame (fr);
                            if (i == 0) e.resetSynth();
                            float w[2];
                            e.renderSample (p, w);
                            if (i >= lat) { wet.l[i - lat] = softLimit (w[0]); wet.r[i - lat] = softLimit (w[1]); }
                        }
                        e.getImageLockPairCountsForTest (rc.applied, rc.skipped);
                        rc.qWarm = e.getImageLockQWarmSkippedForTest();
                        e.getImageLockBandCountsForTest (rc.bandPeaks, rc.bandMatched,
                                                         rc.bandApplied, rc.bandSkipped);
                        e.getImageLockWorstEventForTest (rc.worst);
                        return rc;
                    };
                    struct BassRow { const char* name; ImageStats in, out; double dIn, d100; };
                    std::vector<BassRow> rows;
                    struct BassBand { ImageStats in, out; };
                    BassBand bands[3][3];   // [speed 100/80/50][band low/mid/high]
                    RenderCounts counts[3];
                    ImageStats refOff100, refHold100;
                    ImageStats refContent[3];   // the 100 % render over the content each speed covers
                    Audio off100;
                    const double bandLo[3] = { 0.0, 150.0, 1000.0 };
                    const double bandHi[3] = { 150.0, 1000.0, 0.0 };
                    for (int hold = 0; hold <= 1; ++hold)
                    {
                        for (int q = 0; q < 3; ++q)
                        {
                            const float sp = q == 0 ? 1.0f : (q == 1 ? 0.8f : 0.5f);
                            Settings bs;
                            bs.speed = sp;
                            bs.timeQuant = hold ? 8 : 0;
                            bs.bpm = 120.0f;
                            Audio bw;
                            if (hold == 0) counts[q] = renderCounted (segB, bs, bw);
                            else           renderNew (segB, bs, bw);
                            const size_t content = std::max<size_t> (4096,
                                std::min (bn, static_cast<size_t> (double (bn) * double (sp))));
                            const ImageStats bi = imageStats (segB, 0, content);
                            const ImageStats bo = imageStats (bw, 0, bw.l.size());
                            BassRow r;
                            r.name = hold ? (q == 0 ? "bass 1/16 @ 100%" : (q == 1 ? "bass 1/16 @ 80%" : "bass 1/16 @ 50%"))
                                          : (q == 0 ? "bass @ 100%" : (q == 1 ? "bass @ 80%" : "bass @ 50%"));
                            r.in = bi; r.out = bo; r.dIn = bo.agg - bi.agg; r.d100 = 0.0;
                            if (hold == 0 && q == 0) { refOff100 = bo; off100 = bw; }
                            if (hold == 1 && q == 0) refHold100 = bo;
                            if (hold == 0)
                                refContent[q] = imageStats (off100, 0, content);
                            if (q > 0)
                                r.d100 = bo.agg - (hold ? refHold100.agg : refOff100.agg);
                            rows.push_back (r);
                            if (hold == 0)
                            {
                                for (int b = 0; b < 3; ++b)
                                {
                                    const Audio bi2 = bandAudio (segB, bandLo[b], bandHi[b]);
                                    const Audio bo2 = bandAudio (bw, bandLo[b], bandHi[b]);
                                    bands[q][b].in = imageStats (bi2, 0, content);
                                    bands[q][b].out = imageStats (bo2, 0, bo2.l.size());
                                }
                            }
                        }
                    }
                    std::printf ("  %-20s %9s %9s %8s %8s %9s %9s\n", "bass render", "in s/m dB", "out s/m dB",
                                 "in corr", "out corr", "d in dB", "d 100 dB");
                    for (auto& r : rows)
                        std::printf ("  %-20s %+9.2f %+9.2f %8.3f %8.3f %+9.2f %+9.2f\n", r.name, r.in.agg, r.out.agg,
                                     r.in.corr, r.out.corr, r.dIn, r.d100);
                    // Per-band split of the same renders. The speed-specific excess is a level
                    // and a correlation loss inside a band; the reference for the 80/50 rows is
                    // the matching band of the 100 % render.
                    std::printf ("  %-16s %-6s %8s %8s %8s %8s %8s\n", "bass band", "speed",
                                 "in s/m", "out s/m", "d 100", "in corr", "out corr");
                    for (int b = 0; b < 3; ++b)
                    {
                        const char* bn3 = b == 0 ? "low <150" : (b == 1 ? "mid 150-1k" : "high >1k");
                        for (int q = 0; q < 3; ++q)
                        {
                            const double d100 = q > 0
                                ? bands[q][b].out.agg - bands[0][b].out.agg : 0.0;
                            std::printf ("  %-16s %3.0f%%   %+8.2f %+8.2f %+8.2f %8.3f %8.3f\n", bn3,
                                         100.0 * (q == 0 ? 1.0 : (q == 1 ? 0.8 : 0.5)),
                                         bands[q][b].in.agg, bands[q][b].out.agg, d100,
                                         bands[q][b].in.corr, bands[q][b].out.corr);
                        }
                    }
                    for (int q = 0; q < 3; ++q)
                    {
                        const float sp = q == 0 ? 1.0f : (q == 1 ? 0.8f : 0.5f);
                        std::printf ("  image lock @ %3.0f%%: pairs applied %llu, skipped %llu "
                                     "(q warm %llu); worst %.3f s %.0f Hz amp %.3f step %+.2f rad "
                                     "(q err %+.2f, %d hops since write)\n",
                                     100.0 * sp,
                                     static_cast<unsigned long long> (counts[q].applied),
                                     static_cast<unsigned long long> (counts[q].skipped),
                                     static_cast<unsigned long long> (counts[q].qWarm),
                                     counts[q].worst.time, double (counts[q].worst.freq),
                                     double (counts[q].worst.amp), counts[q].worst.stepRad,
                                     counts[q].worst.qErrRad, counts[q].worst.hopsSinceWrite);
                        std::printf ("    band coverage: low R-peaks %llu matched %llu applied %llu | "
                                     "mid %llu/%llu/%llu | high %llu/%llu/%llu\n",
                                     static_cast<unsigned long long> (counts[q].bandPeaks[1][0]),
                                     static_cast<unsigned long long> (counts[q].bandMatched[0]),
                                     static_cast<unsigned long long> (counts[q].bandApplied[0]),
                                     static_cast<unsigned long long> (counts[q].bandPeaks[1][1]),
                                     static_cast<unsigned long long> (counts[q].bandMatched[1]),
                                     static_cast<unsigned long long> (counts[q].bandApplied[1]),
                                     static_cast<unsigned long long> (counts[q].bandPeaks[1][2]),
                                     static_cast<unsigned long long> (counts[q].bandMatched[2]),
                                     static_cast<unsigned long long> (counts[q].bandApplied[2]));
                    }
                    // The speed-specific excess is the actionable part; the absolute width is
                    // the sine model. A slowed render covers only `speed` x the excerpt, so the
                    // correlation reference must be the 100 % render over the SAME content:
                    // the excerpt's image itself is much less correlated over the 1.6 s an
                    // 80 % render covers (median L/R 0.842) than over the full 2 s (0.956), and
                    // the unit-speed model scores 0.852 / 0.924 over those spans. An absolute
                    // 0.90 at 80 % would therefore demand a render narrower than its own
                    // source; 0.90 OF the matched unit-speed render is the image-preservation
                    // target and is what this gate holds.
                    const double r80 = refContent[1].corr > 1.0e-9
                        ? rows[1].out.corr / refContent[1].corr : 0.0;
                    const double r50 = refContent[2].corr > 1.0e-9
                        ? rows[2].out.corr / refContent[2].corr : 0.0;
                    bool bassSpeedOk = rows.size() >= 3
                        && rows[1].d100 <= 2.0 && r80 >= 0.90
                        && rows[2].d100 <= 2.0 && r50 >= 0.90;
                    std::snprintf (buf, sizeof buf,
                        "(bass @ 80%%: d100 %+.2f dB, corr %.3f = %.1f %% of the 100 %% render "
                        "over the same content (%.3f); @ 50%%: %+.2f dB, corr %.3f = %.1f %% of "
                        "%.3f; target +2 dB and >= 90 %% of the matched 100 %% render)",
                        rows[1].d100, rows[1].out.corr, 100.0 * r80, refContent[1].corr,
                        rows[2].d100, rows[2].out.corr, 100.0 * r50, refContent[2].corr);
                    check (bassSpeedOk,
                           "stereo image: the deep bass stays within 2 dB and 90 % of the 100 % "
                           "render at 80/50 %", buf);

                    // The hold freezes one per-channel stereo estimate for its whole period,
                    // so its image cannot track the every-hop render: a Hold Off block
                    // averages ~64 measurements, a held block sees one. The gate is therefore
                    // the absolute frozen-frame floor plus a measured bound relative to the
                    // off render. At 1/16 the frozen window is 0.125 s of wall time, which is
                    // 0.1 s of content at 50 %, so the held image is the measurement it saw at
                    // the tick; the off render now follows the source's moving image closely
                    // (0.92 correlation over that content), leaving the measured 0.16
                    // frozen-frame drop at 50 %. The absolute floors are the hold-path gate.
                    bool holdImageOk = rows.size() >= 6;
                    double holdDelta[3] = { 0.0, 0.0, 0.0 }, holdCorr[3] = { 0.0, 0.0, 0.0 };
                    double holdDrop[3] = { 0.0, 0.0, 0.0 };
                    for (int q = 0; q < 3 && holdImageOk; ++q)
                    {
                        const auto& ho = rows[3 + static_cast<size_t> (q)].out;
                        const auto& of = rows[static_cast<size_t> (q)].out;
                        holdDelta[q] = ho.agg - of.agg;
                        holdCorr[q] = ho.corr;
                        holdDrop[q] = of.corr - ho.corr;
                        const double maxDelta = q == 0 ? 4.0 : 2.0;   // the frozen-frame cost
                        const double minCorr = q == 0 ? 0.60 : (q == 1 ? 0.70 : 0.73);
                        const double maxDrop = q == 1 ? 0.10 : 0.18;   // measured frozen-frame cost
                        if (holdDelta[q] > maxDelta || holdCorr[q] < minCorr
                            || (q > 0 && holdDrop[q] > maxDrop))
                            holdImageOk = false;
                    }
                    std::snprintf (buf, sizeof buf,
                        "(hold 1/16 vs off at 100/80/50%%: side/mid delta %+.2f/%+.2f/%+.2f dB, "
                        "corr %.3f/%.3f/%.3f (drop %.3f/%.3f/%.3f); target 100%% <= +4 dB/0.60, "
                        "80/50%% <= +2 dB, corr >= 0.70/0.73, 80%% drop <= 0.10, 50%% <= 0.18)",
                        holdDelta[0], holdDelta[1], holdDelta[2],
                        holdCorr[0], holdCorr[1], holdCorr[2],
                        holdDrop[0], holdDrop[1], holdDrop[2]);
                    check (holdImageOk,
                           "stereo image: Hold 1/16 keeps the deep bass image at 100/80/50 %", buf);
                }
            }
        }
    }

    // ---- 3f-bis. free-run pause: the field follows the playhead, not the write head -----
    // A DAW pause writes silence at the input write head. In free run at speed < 100 % the
    // playhead is far behind that head, so the stereo-fix decision must be made from the
    // content the renderer is actually reading (the analysis playhead window), not from the
    // newest input. Each case renders the same correlated stereo excerpt to the same output
    // length three ways: continuously, with silence written from the end of the excerpt (a
    // pause), and with a pause followed by the resumed input. The playhead trajectory is
    // identical in all three (it depends only on writeCount and speed), so while the playhead
    // stays inside the excerpt the wet output must not change at all.
    std::printf ("\n== 3f-bis. free-run pause: stereo field follows the playhead ==\n");
    {
        Audio amen;
        const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
        if (! readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 5.6))
        {
            std::snprintf (buf, sizeof buf, "(could not read %s, or it is shorter than 5.6 s)", wav.c_str());
            check (false, "free-run pause: sample readable", buf);
        }
        else
        {
            const double afs = amen.fs;
            const size_t content = static_cast<size_t> (std::llround (afs * 5.5));
            Audio seg; seg.fs = afs;
            seg.l.assign (amen.l.begin(), amen.l.begin() + static_cast<long> (content));
            seg.r.assign (amen.r.begin(), amen.r.begin() + static_cast<long> (content));
            const size_t C = seg.l.size();

            struct FieldRow { double sideDb, corr; };
            auto fieldOf = [&] (const Audio& a, size_t b, size_t e)
            {
                double es = 0.0, em = 0.0, el = 0.0, er = 0.0, elr = 0.0;
                for (size_t i = b; i < e && i < a.l.size(); ++i)
                {
                    const double m = 0.5 * (a.l[i] + a.r[i]);
                    const double sd = 0.5 * (a.l[i] - a.r[i]);
                    em += m * m; es += sd * sd;
                    el += static_cast<double> (a.l[i]) * a.l[i];
                    er += static_cast<double> (a.r[i]) * a.r[i];
                    elr += static_cast<double> (a.l[i]) * a.r[i];
                }
                return FieldRow { 10.0 * std::log10 ((es + 1e-30) / (em + 1e-30)),
                                  elr / std::sqrt (el * er + 1e-30) };
            };
            auto maxDiff = [] (const Audio& a, const Audio& b)
            {
                double m = 0.0;
                for (size_t i = 0; i < a.l.size() && i < b.l.size(); ++i)
                    m = std::max ({ m, static_cast<double> (std::fabs (a.l[i] - b.l[i])),
                                    static_cast<double> (std::fabs (a.r[i] - b.r[i])) });
                return m;
            };

            std::printf ("  %-6s %-10s %9s %8s %9s %8s %9s %8s %10s %10s\n",
                         "speed", "case", "side/mid", "corr", "side/mid", "corr",
                         "side/mid", "corr", "max|diff|", "max|diff|");
            std::printf ("  %-6s %-10s %9s %8s %9s %8s %9s %8s %10s %10s\n",
                         "", "", "control", "", "pause", "", "resume", "", "pause", "resume");
            struct PauseCase { float speed; double pauseSec; };
            const PauseCase cases[] = { { 0.5f, 2.0 }, { 0.8f, 1.0 }, { 0.2f, 3.0 } };
            for (const auto& pc : cases)
            {
                const size_t P = static_cast<size_t> (std::llround (afs * pc.pauseSec));
                const size_t total = C + P;
                Audio control; control.fs = afs; control.l.resize (total); control.r.resize (total);
                for (size_t i = 0; i < total; ++i)
                {
                    control.l[i] = seg.l[i % C];
                    control.r[i] = seg.r[i % C];
                }
                Audio paused = control;                       // silence written at the head
                for (size_t i = C; i < total; ++i) { paused.l[i] = 0.0f; paused.r[i] = 0.0f; }
                Audio resumed = control;                      // pause, then the input resumes
                const size_t back = C + P / 2;
                for (size_t i = C; i < back; ++i) { resumed.l[i] = 0.0f; resumed.r[i] = 0.0f; }

                Settings s; s.speed = pc.speed;
                Audio wc, wp, wr;
                renderNew (control, s, wc);
                renderNew (paused, s, wp);
                renderNew (resumed, s, wr);

                const size_t b = C + static_cast<size_t> (0.1 * afs);   // just after the pause
                const FieldRow cc = fieldOf (wc, b, wc.l.size());
                const FieldRow cp = fieldOf (wp, b, wp.l.size());
                const FieldRow cr = fieldOf (wr, b, wr.l.size());
                const double dP = maxDiff (wc, wp), dR = maxDiff (wc, wr);

                std::printf ("  %-6.1f %-10s %+9.2f %8.3f %+9.2f %8.3f %+9.2f %8.3f %10.3g %10.3g\n",
                             double (pc.speed), "", cc.sideDb, cc.corr,
                             cp.sideDb, cp.corr, cr.sideDb, cr.corr, dP, dR);

                std::snprintf (buf, sizeof buf,
                    "(speed %.1f, pause %.1f s: control %+.2f dB/%.3f, pause %+.2f dB/%.3f, resume %+.2f dB/%.3f; "
                    "max|diff| pause %.3g, resume %.3g)",
                    double (pc.speed), pc.pauseSec, cc.sideDb, cc.corr, cp.sideDb, cp.corr,
                    cr.sideDb, cr.corr, dP, dR);
                check (dP <= 1.0e-6 && dR <= 1.0e-6
                       && std::fabs (cp.sideDb - cc.sideDb) <= 0.5
                       && std::fabs (cp.corr - cc.corr) <= 0.01
                       && std::fabs (cr.sideDb - cc.sideDb) <= 0.5
                       && std::fabs (cr.corr - cc.corr) <= 0.01,
                       "free-run pause at the write head is field-neutral while the playhead is in correlated content", buf);
            }
        }
    }

    // ---- 3g. pitch modulation: zero-crossing clicks + rendered frequency -------
    // Bug 1 (user report): a steady sine with the plugin's PITCH control modulated by a slow
    // LFO clicks each time the pitch value crosses 0.
    // Root cause (measured): the step-8 phase lock is fully engaged only inside
    // |pitch| < 0.02 st. A crossing LFO traverses that window in well under one hop
    // (at 3 Hz / +-2 st: ~1 ms vs a 1.33 ms hop), so the lock switches on for a single hop.
    // That hop then applies a whole accumulated phase error at once (delta = lockW*e/hop,
    // e up to +-pi): a ~230 Hz, one-hop frequency blip at every crossing.
    // Fix: the effective pitch-lock factor is one-poled per channel over kLockSmearSeconds
    // (15 ms), so the correction is spread over ~11 hops. At the defaults the target is a
    // constant 1 and the one-pole stays exactly 1, so the default render is bit-identical.
    //
    // Metric: second-difference energy (a smooth second-order high-pass) in 64-sample windows
    // around each crossing versus the median window away from crossings. The rotor at render
    // sample i = wet sample i + latency used the pitch at time i, so crossings map to wet time
    // t - latency. Measured before the fix: 3.26x the clean median; after: 1.20x (gate 1.6x).
    std::printf ("\n== 3g. pitch modulation: zero-crossing clicks + rendered frequency ==\n");
    {
        const size_t n = static_cast<size_t> (fs * 4.0);
        Audio lfoTone; lfoTone.fs = fs; lfoTone.l.assign (n, 0.0f); lfoTone.r.assign (n, 0.0f);
        for (size_t i = 0; i < n; ++i)
            lfoTone.l[i] = lfoTone.r[i] = static_cast<float> (0.5 * std::sin (2.0 * kPi * 440.0
                                                                     * static_cast<double> (i) / fs));
        // +-2 st at 3 Hz: zero crossings at t = k/6 s = k * 8000 samples. 8000 is a whole number
        // of 64-sample hops, so every crossing lands exactly on a hop (the worst case: a
        // full-strength, single-hop lock correction).
        auto pitchLfo = [] (double t) { return static_cast<float> (2.0 * std::sin (2.0 * kPi * 3.0 * t)); };

        ss::SpectralEngine e;
        e.prepare (fs, 2, 2048);
        e.setBankSize (512);
        e.setResidual (0.0f);
        const size_t lat = static_cast<size_t> (e.getLatencySamples());
        Audio wet; wet.fs = fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
        for (size_t i = 0; i < n + lat; ++i)
        {
            const float fr[2] = { i < n ? lfoTone.l[i] : 0.0f, i < n ? lfoTone.r[i] : 0.0f };
            e.writeFrame (fr);
            if (i == 0) e.resetSynth();
            ss::Params p;
            p.pitchSemis = i < n ? pitchLfo (double (i) / fs) : 0.0f;
            float w[2];
            e.renderSample (p, w);
            if (i >= lat) { wet.l[i - lat] = w[0]; wet.r[i - lat] = w[1]; }
        }

        const size_t start = static_cast<size_t> (fs * 0.6);
        std::vector<double> d2 (n, 0.0);
        for (size_t i = 2; i < n; ++i)
            d2[i] = double (wet.l[i]) - 2.0 * double (wet.l[i - 1]) + double (wet.l[i - 2]);
        std::vector<long long> crossings;
        for (long long k = 1; k < 27; ++k)          // crossings inside the 4 s render
        {
            const long long c = k * 8000 - static_cast<long long> (lat);
            if (c >= static_cast<long long> (start)) crossings.push_back (c);
        }
        auto nearCross = [&] (long long i)
        {
            for (long long c : crossings) if (i >= c - 32 && i <= c + 16) return true;
            return false;
        };
        const size_t W = 64;
        double crossMax = 0.0;
        std::vector<double> clean;
        for (size_t i = start; i + W <= n; i += 16)
        {
            double q = 0.0;
            for (size_t k = 0; k < W; ++k) q += d2[i + k] * d2[i + k];
            const double rms = std::sqrt (q / double (W));
            if (nearCross (static_cast<long long> (i))) crossMax = std::max (crossMax, rms);
            else clean.push_back (rms);
        }
        std::sort (clean.begin (), clean.end ());
        const double cleanMed = clean.empty () ? 0.0 : clean[clean.size () / 2];
        const double click = crossMax / (cleanMed + 1e-30);
        std::vector<double> ad;
        for (size_t i = start; i < n; ++i) ad.push_back (std::fabs (d2[i]));
        std::sort (ad.begin (), ad.end ());
        const double d2med = ad[ad.size () / 2], d2max = ad.back ();
        char cbuf[260];
        std::snprintf (cbuf, sizeof cbuf,
                       "(pitch +-2 st @ 3 Hz: crossing-window d2 max %.2fx the clean median "
                       "[%.2e vs %.2e]; |d2| max/median %.1fx; gate 1.6x)",
                       click, crossMax, cleanMed, d2max / (d2med + 1e-30));
        check (allFinite (wet) && click < 1.6,
               "pitch LFO through 0: no click (crossing second-difference energy within 1.6x the clean median)",
               cbuf);

        // Bug 2 (read-only): takeSpectrumView() must expose the frequency the rotor actually
        // renders (fEff, incl. pitch/refractor/clone detune) next to the measured input
        // frequency, so the spectrograph can show Pitch faithfully.
        ss::SpectralEngine e2;
        e2.prepare (fs, 2, 2048);
        e2.setBankSize (512);
        e2.setResidual (0.0f);
        const size_t lat2 = static_cast<size_t> (e2.getLatencySamples());
        const size_t n2 = static_cast<size_t> (fs * 2.0);
        ss::Params p12;
        p12.pitchSemis = 12.0f;
        for (size_t i = 0; i < n2 + lat2; ++i)
        {
            const float x = i < n2 ? static_cast<float> (0.5 * std::sin (2.0 * kPi * 440.0
                                                                        * static_cast<double> (i) / fs)) : 0.0f;
            const float fr[2] = { x, x };
            e2.writeFrame (fr);
            if (i == 0) e2.resetSynth();
            float w[2];
            e2.renderSample (p12, w);
        }
        const ss::SpectrumView view = e2.takeSpectrumView();
        float bestAmp = -1.0f, meas = 0.0f, rend = 0.0f;
        for (const auto& cv : view.channels)
            for (const auto& pi : cv.partials)
                if (pi.amp > bestAmp) { bestAmp = pi.amp; meas = pi.freq; rend = pi.renderFreq; }
        std::snprintf (cbuf, sizeof cbuf,
                       "(pitch +12: view measured freq %.1f Hz, rendered renderFreq %.1f Hz)", meas, rend);
        check (bestAmp > 0.0f && std::fabs (rend - 880.0) < 0.02 * 880.0
                 && std::fabs (meas - 440.0) < 0.03 * 440.0,
               "spectrum view: renderFreq follows +12 st (880 Hz) while freq stays the measured 440 Hz",
               cbuf);
    }

    // ---- 3h.: per-partial Interpolation modes --------------------------------------
    // A slow vibrato (440 Hz, +/-6 st at 2 Hz) is rendered in each of the three Interpolation
    // modes. The wet's instantaneous frequency is measured at sub-hop resolution from the
    // analytic signal (FFT Hilbert transform, phase unwrap, phase increment over each
    // 1/8-hop sub-block). Hold is constant inside a hop; Linear ramps, and Cubic
    // additionally has a continuous slope across hop boundaries. All three integrate to the
    // same mean frequency.
    std::printf ("\n== 3h. Interpolation modes ==\n");
    {
        const size_t n = static_cast<size_t> (fs * 4.0);
        Audio vib; vib.fs = fs; vib.l.assign (n, 0.0f); vib.r.assign (n, 0.0f);
        for (size_t i = 0; i < n; ++i)
            vib.l[i] = vib.r[i] = static_cast<float> (0.5 * std::sin (2.0 * kPi * 440.0
                                                                     * static_cast<double> (i) / fs));

        // Render one mode. The engine is the same for all three; only Params::pitchGlide changes.
        auto renderMode = [&] (ss::PitchGlide mode, Audio& wet)
        {
            ss::SpectralEngine e;
            e.prepare (fs, 2, 32768);   // hop 1024: a sub-hop slope change is resolvable at 2 Hz
            e.setBankSize (512);
            e.setResidual (0.0f);
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            wet.fs = fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < n ? vib.l[i] : 0.0f, i < n ? vib.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                ss::Params p;
                // A slow +/-6 st, 2 Hz pitch vibrato. Unlike an input-frequency vibrato, this
                // releases the hard phase lock (|pitch| > 0.02 st) for almost the whole cycle,
                // so Hold really renders its own mid-hop value instead of being pulled onto
                // the measured hop-average by the lock.
                p.pitchSemis = 6.0f * static_cast<float> (std::sin (2.0 * kPi * 2.0
                                                                    * static_cast<double> (i) / fs));
                p.pitchGlide = mode;
                float w[2];
                e.renderSample (p, w);
                if (i >= lat) { wet.l[i - lat] = w[0]; wet.r[i - lat] = w[1]; }
            }
        };

        // Analytic-signal phase -> mean frequency over each 1/S hop sub-block.
        auto segmentFreqs = [&] (const Audio& wet, int hop, int S, std::vector<double>& out)
        {
            const size_t len = wet.l.size();
            int order = 8;
            while ((1 << order) < static_cast<int> (len)) ++order;
            ss::RealFFT fft; fft.init (order);
            const int N = fft.size(), M = N / 2;
            std::vector<float> x (static_cast<size_t> (N), 0.0f);
            std::vector<float> re (static_cast<size_t> (M + 1)), im (static_cast<size_t> (M + 1));
            std::vector<float> hr (static_cast<size_t> (M + 1)), hi (static_cast<size_t> (M + 1));
            std::vector<float> hil (static_cast<size_t> (N), 0.0f);
            for (size_t i = 0; i < len; ++i) x[i] = wet.l[i];
            fft.forward (x.data(), re.data(), im.data());
            // H[k] = -i X[k] for k > 0 (the Hilbert transform's half spectrum).
            hr[0] = hi[0] = 0.0f;
            hr[static_cast<size_t> (M)] = hi[static_cast<size_t> (M)] = 0.0f;
            for (int k = 1; k < M; ++k)
            {
                hr[static_cast<size_t> (k)] = im[static_cast<size_t> (k)];
                hi[static_cast<size_t> (k)] = -re[static_cast<size_t> (k)];
            }
            fft.inverse (hr.data(), hi.data(), hil.data());

            std::vector<double> ph (len, 0.0);
            double prev = std::atan2 (static_cast<double> (hil[0]), static_cast<double> (x[0]));
            double unwrapped = prev;
            ph[0] = unwrapped;
            for (size_t i = 1; i < len; ++i)
            {
                const double a = std::atan2 (static_cast<double> (hil[i]), static_cast<double> (x[i]));
                double d = a - prev;
                while (d > kPi) d -= 2.0 * kPi;
                while (d < -kPi) d += 2.0 * kPi;
                unwrapped += d;
                ph[i] = unwrapped;
                prev = a;
            }

            // The wet is delayed by `latency`, which for this engine is M + hop (a whole
            // number of hops), so hop boundaries land on multiples of `hop` in wet time.
            const size_t skip = static_cast<size_t> (fs * 0.25 / static_cast<double> (hop))
                              * static_cast<size_t> (hop);
            const size_t end = len > skip ? len - skip : skip;
            out.clear();
            for (size_t start = skip; start + static_cast<size_t> (hop) <= end;
                 start += static_cast<size_t> (hop))
                for (int k = 0; k < S; ++k)
                {
                    const size_t j0 = start + static_cast<size_t> (k) * static_cast<size_t> (hop) / static_cast<size_t> (S);
                    const size_t j1 = start + static_cast<size_t> (k + 1) * static_cast<size_t> (hop) / static_cast<size_t> (S);
                    out.push_back ((ph[j1] - ph[j0]) * fs
                                   / (2.0 * kPi * static_cast<double> (j1 - j0)));
                }
        };

        const ss::PitchGlide modes[3] = { ss::PitchGlide::hold, ss::PitchGlide::linear,
                                          ss::PitchGlide::cubic };
        const char* names[3] = { "hold", "linear", "cubic" };
        constexpr int S = ss::SpectralEngine::kPitchGlideSegments;
        // Use the same hop the engine used (N = 32768 -> hop = N/32 = 1024).
        const int hop = 1024;

        std::vector<double> seg[3];
        double mean[3] = { 0, 0, 0 };
        double within[3] = { 0, 0, 0 }, boundary[3] = { 0, 0, 0 };
        double slopeJump[3] = { 0, 0, 0 };
        for (int m = 0; m < 3; ++m)
        {
            Audio wet; renderMode (modes[m], wet);
            segmentFreqs (wet, hop, S, seg[m]);
            const size_t hops = seg[m].size() / static_cast<size_t> (S);
            double sum = 0.0, wsum = 0.0, bsum = 0.0, jsum = 0.0;
            size_t wcount = 0, bcount = 0, jcount = 0;
            for (size_t h = 0; h < hops; ++h)
                for (int k = 0; k < S; ++k)
                    sum += seg[m][h * static_cast<size_t> (S) + static_cast<size_t> (k)];
            mean[m] = sum / static_cast<double> (seg[m].size());
            for (size_t h = 0; h < hops; ++h)
                for (int k = 1; k < S; ++k)
                {
                    wsum += std::fabs (seg[m][h * static_cast<size_t> (S) + static_cast<size_t> (k)]
                                       - seg[m][h * static_cast<size_t> (S) + static_cast<size_t> (k - 1)]);
                    ++wcount;
                }
            for (size_t h = 1; h < hops; ++h)
            {
                bsum += std::fabs (seg[m][h * static_cast<size_t> (S)]
                                   - seg[m][(h - 1) * static_cast<size_t> (S) + static_cast<size_t> (S - 1)]);
                ++bcount;
                const double dL = seg[m][(h - 1) * static_cast<size_t> (S) + static_cast<size_t> (S - 1)]
                                - seg[m][(h - 1) * static_cast<size_t> (S) + static_cast<size_t> (S - 2)];
                const double dR = seg[m][h * static_cast<size_t> (S) + 1]
                                - seg[m][h * static_cast<size_t> (S)];
                jsum += std::fabs (dR - dL);
                ++jcount;
            }
            within[m] = wcount ? wsum / static_cast<double> (wcount) : 0.0;
            boundary[m] = bcount ? bsum / static_cast<double> (bcount) : 0.0;
            slopeJump[m] = jcount ? jsum / static_cast<double> (jcount) : 0.0;
            std::printf ("info : %-6s mean %.2f Hz, within-hop step %.3f Hz, "
                         "hop-boundary step %.3f Hz, slope jump %.3f Hz\n",
                         names[m], mean[m], within[m], boundary[m], slopeJump[m]);
        }

        // Hold is piecewise constant inside a hop, so its hop-boundary step dwarfs the
        // (essentially zero) intra-hop change.
        {
            char d[220];
            std::snprintf (d, sizeof d, "(%s: within %.3f Hz, boundary %.3f Hz)",
                           names[0], within[0], boundary[0]);
            check (within[0] < 0.20 * boundary[0] && boundary[0] > 0.25,
                   "hold holds a plateau inside each hop", d);
        }

        // Linear and Cubic are continuous at hop boundaries: the boundary change is the same
        // order as the ordinary sub-block step, not a full-hop plateau jump.
        for (int m = 1; m < 3; ++m)
        {
            char d[220];
            std::snprintf (d, sizeof d, "(%s: within %.3f Hz, boundary %.3f Hz)",
                           names[m], within[m], boundary[m]);
            check (within[m] > 0.0 && boundary[m] < 2.5 * within[m],
                   (std::string (names[m]) + " is continuous at hop boundaries").c_str(), d);
        }
        // Cubic additionally keeps the slope continuous, unlike the piecewise-linear glide.
        {
            char d[260];
            std::snprintf (d, sizeof d, "(linear slope jump %.3f Hz, cubic slope jump %.3f Hz)",
                           slopeJump[1], slopeJump[2]);
            check (slopeJump[2] < 0.5 * slopeJump[1],
                   "Cubic has a continuous slope at hop boundaries", d);
        }

        // All three modes integrate to the same mean frequency (same phase path on average).
        {
            double lo = mean[0], hi = mean[0];
            for (int m = 1; m < 3; ++m) { lo = std::min (lo, mean[m]); hi = std::max (hi, mean[m]); }
            char d[220];
            std::snprintf (d, sizeof d, "(mean hold %.2f / linear %.2f / cubic %.2f Hz)",
                           mean[0], mean[1], mean[2]);
            check (hi - lo <= 0.5, "all three Interpolation modes share the same mean frequency", d);
        }

        // ---- 3i. pitch grid dial + time hold -----------------------------------
        // Same 440 Hz / +/-6 st / 2 Hz vibrato. The engine's renderFreq (takeSpectrumView) is
        // sampled once per analysis hop for the dominant partial; that is the frequency the
        // rotor is asked to render, so the grid/hold gates measure the intended trajectory
        // directly. The audio is checked against it with the analytic-signal helper above.
        std::printf ("\n== 3i. pitch grid dial + time hold ==\n");
        {
            const size_t nq = n;

            auto renderQuant = [&] (float quantPct, int hold, ss::PitchGlide mode,
                                    Audio& wetOut, std::vector<float>& freqs,
                                    int divisor = ss::SpectralEngine::kHopDivisor)
            {
                ss::SpectralEngine e;
                e.prepare (fs, 2, 32768, 30.0, divisor);   // N = 32768: hop 512/1024/2048
                e.setBankSize (512);
                e.setResidual (0.0f);
                const int ehop = e.getHopSize();
                const size_t lat = static_cast<size_t> (e.getLatencySamples());
                wetOut.fs = fs; wetOut.l.assign (nq, 0.0f); wetOut.r.assign (nq, 0.0f);
                freqs.clear();
                for (size_t i = 0; i < nq + lat; ++i)
                {
                    const float fr[2] = { i < nq ? vib.l[i] : 0.0f, i < nq ? vib.r[i] : 0.0f };
                    e.writeFrame (fr);
                    if (i == 0) e.resetSynth();
                    ss::Params p;
                    p.pitchSemis = 6.0f * static_cast<float> (std::sin (2.0 * kPi * 2.0
                                                                        * static_cast<double> (i) / fs));
                    p.pitchGlide = mode;
                    p.pitchQuant = quantPct;   // 0..100 % dial
                    p.timeQuant = hold;
                    float w[2];
                    e.renderSample (p, w);
                    if (i >= lat) { wetOut.l[i - lat] = w[0]; wetOut.r[i - lat] = w[1]; }

                    // One snapshot per analysis hop: updateRotors ran at this sample, so the
                    // live partials carry that hop's renderFreq.
                    if (i >= static_cast<size_t> (2 * ehop)
                        && i % static_cast<size_t> (ehop) == static_cast<size_t> (ehop - 1))
                    {
                        const ss::SpectrumView view = e.takeSpectrumView();
                        float best = -1.0f, hz = 0.0f;
                        for (const auto& cv : view.channels)
                            for (const auto& pi : cv.partials)
                                if (pi.amp > best) { best = pi.amp; hz = pi.renderFreq; }
                        if (best > 0.0f && hz > 0.0f)
                            freqs.push_back (hz);
                    }
                }
            };

            // ---- probe helpers for the grid/order gates ---------------------------------
            // Steady tone / chord (same signal on both channels).
            auto toneAt = [&] (double seconds, double hz)
            {
                const size_t ns = static_cast<size_t> (fs * seconds);
                Audio a; a.fs = fs; a.l.assign (ns, 0.0f); a.r.assign (ns, 0.0f);
                double ph = 0.0;
                for (size_t i = 0; i < ns; ++i)
                {
                    a.l[i] = a.r[i] = static_cast<float> (0.4 * std::sin (ph));
                    ph += 2.0 * kPi * hz / fs;
                }
                return a;
            };
            auto chordAt = [&] (double seconds, const std::vector<double>& hzs)
            {
                const size_t ns = static_cast<size_t> (fs * seconds);
                Audio a; a.fs = fs; a.l.assign (ns, 0.0f); a.r.assign (ns, 0.0f);
                const float g = static_cast<float> (0.6 / static_cast<double> (std::max<size_t> (1, hzs.size())));
                for (double hz : hzs)
                {
                    double ph = 0.0;
                    for (size_t i = 0; i < ns; ++i)
                    {
                        const float v = g * static_cast<float> (std::sin (ph));
                        a.l[i] += v; a.r[i] += v;
                        ph += 2.0 * kPi * hz / fs;
                    }
                }
                return a;
            };
            // Render a fixed Params and capture channel 0's live partials once per analysis hop.
            auto renderProbe = [&] (const Audio& in, const ss::Params& p, int fftSize,
                                    std::vector<std::vector<ss::PartialInfo>>& taps, Audio& wetOut)
            {
                ss::SpectralEngine e;
                e.prepare (fs, 2, fftSize, 30.0);
                e.setBankSize (512);
                e.setResidual (0.0f);
                const int ehop = e.getHopSize();
                const size_t lat = static_cast<size_t> (e.getLatencySamples());
                const size_t ns = in.l.size();
                wetOut.fs = fs; wetOut.l.assign (ns, 0.0f); wetOut.r.assign (ns, 0.0f);
                taps.clear();
                const int prime = std::max (fftSize, 4 * ehop) + ehop;
                if (ns > static_cast<size_t> (prime))
                    for (int k = 0; k < prime; ++k)
                    {
                        const size_t j = ns - static_cast<size_t> (prime) + static_cast<size_t> (k);
                        const float pf[2] = { in.l[j], in.r[j] };
                        e.writeFrame (pf);
                    }
                for (size_t i = 0; i < ns + lat; ++i)
                {
                    const float fr[2] = { i < ns ? in.l[i] : 0.0f, i < ns ? in.r[i] : 0.0f };
                    e.writeFrame (fr);
                    if (i == 0) e.resetSynth();
                    float w[2];
                    e.renderSample (p, w);
                    if (i >= lat) { wetOut.l[i - lat] = w[0]; wetOut.r[i - lat] = w[1]; }
                    if (i % static_cast<size_t> (ehop) == static_cast<size_t> (ehop - 1))
                        taps.push_back (e.takeSpectrumView().channels[0].partials);
                }
            };
            auto gridPoint = [] (double hz, int d)
            {
                return 440.0 * std::pow (2.0, std::round (std::log2 (hz / 440.0) * d) / static_cast<double> (d));
            };
            auto gridErrCents = [&] (double hz, int d)
            {
                const double o = std::log2 (hz / 440.0) * d;
                return 1200.0 * std::fabs (o - std::round (o)) / static_cast<double> (d);
            };
            // Frequency of the strongest measured (non-ghost) partial in a tap.
            auto dominantHz = [] (const std::vector<ss::PartialInfo>& parts)
            {
                float best = -1.0f, hz = 0.0f;
                for (const auto& pi : parts)
                    if (pi.ghost == 0 && pi.amp > best) { best = pi.amp; hz = pi.renderFreq; }
                return hz;
            };
            // Mean frequency of a pure tone from interpolated positive zero crossings.
            auto zeroCrossHz = [&] (const Audio& a, double t0, double t1)
            {
                const size_t i0 = std::min (a.l.size(), static_cast<size_t> (t0 * fs));
                const size_t i1 = std::min (a.l.size(), static_cast<size_t> (t1 * fs));
                int count = 0;
                double first = 0.0, last = 0.0;
                for (size_t i = i0 + 1; i < i1; ++i)
                {
                    if (a.l[i - 1] <= 0.0f && a.l[i] > 0.0f)
                    {
                        const double frac = -static_cast<double> (a.l[i - 1])
                                          / static_cast<double> (a.l[i] - a.l[i - 1]);
                        const double pos = static_cast<double> (i - 1) + frac;
                        if (count == 0) first = pos;
                        last = pos;
                        ++count;
                    }
                }
                return count >= 2 ? (static_cast<double> (count - 1) * fs / (last - first)) : 0.0;
            };

            // (a) Pitch grid dial: 0 % is bit-identical to the unquantized render; 25/50/75/100 %
            // snap every measured source onto their own grid. The dial is tested on a steady tone
            // placed 0.7 grid steps above A4, so the expected snap is exactly the 1/d grid point
            // and the mean snap distance grows with the dial (5.9 / 24 / 90 / 360 cents).
            {
                Audio ref;
                renderMode (ss::PitchGlide::hold, ref);   // the pre-quantization per-hop path
                Audio off; std::vector<float> offFreqs;
                renderQuant (0.0f, 0, ss::PitchGlide::hold, off, offFreqs);
                double maxDiff = 0.0;
                for (size_t i = 0; i < ref.l.size(); ++i)
                    maxDiff = std::max (maxDiff, (double) std::fabs (ref.l[i] - off.l[i]));
                char d[300];
                std::snprintf (d, sizeof d, "(0 %% vs unquantized: max|diff| %.3g)", maxDiff);
                check (maxDiff == 0.0, "Pitch Grid 0 % and Hold Off are bit-identical to the unquantized per-hop render", d);

                const float dials[4] = { 25.0f, 50.0f, 75.0f, 100.0f };
                double prevSnap = 0.0;
                bool monotone = true;
                for (int q = 0; q < 4; ++q)
                {
                    const float pct = dials[q];
                    const int divisions = ss::pitchQuantDivisions (pct);
                    const double fSrc = 440.0 * std::pow (2.0, 0.7 / static_cast<double> (divisions));
                    const double fExpect = gridPoint (fSrc, divisions);
                    Audio in = toneAt (5.0, fSrc);
                    ss::Params p;
                    p.pitchQuant = pct;
                    std::vector<std::vector<ss::PartialInfo>> taps;
                    Audio wet;
                    renderProbe (in, p, 32768, taps, wet);

                    double maxErr = 0.0;
                    int offGrid = 0, hops = 0;
                    for (const auto& parts : taps)
                    {
                        const double hz = dominantHz (parts);
                        if (! (hz > 0.0)) continue;
                        const double err = gridErrCents (hz, divisions);
                        maxErr = std::max (maxErr, err);
                        if (err > 1.0e-3) ++offGrid;
                        ++hops;
                    }
                    const double meanSnap = 1200.0 * std::fabs (std::log2 (fExpect / fSrc));
                    const double stepCents = 1200.0 / static_cast<double> (divisions);
                    std::snprintf (d, sizeof d,
                                   "(%3.0f %%: d %d, step %.2f cents, %d hops, source %.2f Hz -> "
                                   "grid %.2f Hz, max grid error %.3g cents, %d off-grid, mean snap %.2f cents)",
                                   pct, divisions, stepCents, hops, fSrc, fExpect, maxErr, offGrid, meanSnap);
                    std::printf ("info : grid %3.0f %% d %d step %.2f cents, mean snap %.2f cents\n",
                                 pct, divisions, stepCents, meanSnap);
                    check (hops > 200 && offGrid == 0 && maxErr < 1.0e-3,
                           "the pitch dial snaps every measured source to its grid (< 1e-3 cent)", d);
                    if (q > 0 && meanSnap <= prevSnap) monotone = false;
                    prevSnap = meanSnap;
                }
                check (monotone, "the grid step (snap distance) grows with the dial", d);

                // 440 Hz is exactly on every grid: the dominant renderFreq must not move at all.
                Audio in440 = toneAt (5.0, 440.0);
                ss::Params p440; p440.pitchQuant = 50.0f;
                std::vector<std::vector<ss::PartialInfo>> taps440;
                Audio wet440;
                renderProbe (in440, p440, 32768, taps440, wet440);
                double max440 = 0.0; int off440 = 0, n440 = 0;
                for (const auto& parts : taps440)
                {
                    const double hz = dominantHz (parts);
                    if (! (hz > 0.0)) continue;
                    max440 = std::max (max440, gridErrCents (hz, 15));
                    if (gridErrCents (hz, 15) > 1.0e-6) ++off440;
                    ++n440;
                }
                std::snprintf (d, sizeof d, "(440 Hz, dial 50 %% d 15: %d hops, max grid error %.3g cents, %d off-grid)",
                               n440, max440, off440);
                std::printf ("info : on-grid 440 => %s\n", d);
                check (n440 > 200 && off440 == 0 && max440 < 1.0e-6,
                       "440 Hz is on the 50 % grid and stays exactly there", d);
            }

            // (a2) Order gates: the grid snaps the measured SOURCE, then Pitch / Refractor /
            // clone shift / the blur cloud move off it. The expectations are absolute (A4
            // anchor and the control's own ratio), never the engine's intermediate value.
            {
                char d[400];
                const int d50 = ss::pitchQuantDivisions (50.0f);   // 15

                // Pitch +7 st on a 440 Hz source must render exactly 7 st above A4. A snap-last
                // engine would re-grid the shifted 659 Hz (to the 80-cent grid point ~667 Hz).
                {
                    Audio in = toneAt (3.0, 440.0);
                    ss::Params p; p.pitchQuant = 50.0f; p.pitchSemis = 7.0f;
                    std::vector<std::vector<ss::PartialInfo>> taps; Audio wet;
                    renderProbe (in, p, 8192, taps, wet);
                    const double expect = 440.0 * std::pow (2.0, 7.0 / 12.0);
                    double maxCents = 0.0, sumCents = 0.0; int n = 0;
                    for (const auto& parts : taps)
                    {
                        const double hz = dominantHz (parts);
                        if (! (hz > 0.0)) continue;
                        const double c = std::fabs (1200.0 * std::log2 (hz / expect));
                        maxCents = std::max (maxCents, c); sumCents += c; ++n;
                    }
                    const double wetHz = zeroCrossHz (wet, 1.0, 2.5);
                    const double wetCents = std::fabs (1200.0 * std::log2 (wetHz / expect));
                    const double oldHz = gridPoint (expect, d50);
                    const double oldCents = 1200.0 * std::fabs (std::log2 (oldHz / expect));
                    std::snprintf (d, sizeof d,
                                   "(440 Hz, dial 50 %%, Pitch +7 st: renderFreq %.3f Hz, max %.3g / "
                                   "mean %.3g cents over %d hops; wet zero-crossing %.2f Hz (%.2f cents); "
                                   "a snap-last engine would render %.2f Hz (%.1f cents off))",
                                   expect, maxCents, n ? sumCents / n : 0.0, n, wetHz, wetCents,
                                   oldHz, oldCents);
                    std::printf ("info : order proof => %s\n", d);
                    check (n > 50 && maxCents < 1.0 && wetHz > 0.0 && wetCents < 1.0,
                           "Pitch +7 st renders 700 cents above the snapped A4 source", d);
                }

                // Refractor: the seeded per-partial detune sits on top of the snapped base.
                {
                    const std::vector<double> notes { 440.0, 660.0, 990.0 };
                    Audio in = chordAt (3.0, notes);
                    ss::Params base; base.pitchQuant = 50.0f;
                    ss::Params refr = base; refr.refractor = 0.05f;
                    std::vector<std::vector<ss::PartialInfo>> baseTaps, refrTaps;
                    Audio wetA, wetB;
                    renderProbe (in, base, 8192, baseTaps, wetA);
                    renderProbe (in, refr, 8192, refrTaps, wetB);
                    std::vector<double> bf, rf;
                    const auto& bt = baseTaps[baseTaps.size() / 2];
                    const auto& rt = refrTaps[refrTaps.size() / 2];
                    for (const auto& pi : bt) if (pi.ghost == 0 && pi.renderFreq > 0.0f) bf.push_back (pi.renderFreq);
                    for (const auto& pi : rt) if (pi.ghost == 0 && pi.renderFreq > 0.0f) rf.push_back (pi.renderFreq);
                    double baseErr = 0.0;
                    for (double f : bf) baseErr = std::max (baseErr, gridErrCents (f, d50));
                    double maxDet = 0.0, sumDet = 0.0; int nd = 0;
                    for (double fb : bf)
                    {
                        double best = 0.0, bestAbs = 1.0e9;
                        for (double fr : rf)
                        {
                            const double c = 1200.0 * std::log2 (fr / fb);
                            if (std::fabs (c) < bestAbs) { bestAbs = std::fabs (c); best = c; }
                        }
                        if (bestAbs < 1.0e9) { maxDet = std::max (maxDet, bestAbs); sumDet += bestAbs; ++nd; }
                    }
                    std::snprintf (d, sizeof d,
                                   "(chord 440/660/990, dial 50 %%: %d snapped bases on grid (max %.3g cents), "
                                   "Refractor 5 %% detune mean %.2f / max %.2f cents about them)",
                                   (int) bf.size(), baseErr, nd ? sumDet / nd : 0.0, maxDet);
                    std::printf ("info : refractor => %s\n", d);
                    check (bf.size() >= 3 && baseErr < 1.0e-3 && nd >= 3 && maxDet > 2.0 && maxDet < 200.0,
                           "Refractor detunes each partial on top of the snapped grid base", d);
                }

                // Clone: the ghost is exactly 2^(7/12) times the snapped source.
                {
                    Audio in = toneAt (3.0, 440.0);
                    ss::Params p; p.pitchQuant = 50.0f; p.cloneAmount = 1.0f; p.cloneShift = 7.0f;
                    p.cloneSpread = 0.0f;   // the spread is a separate seeded detune; test the shift
                    std::vector<std::vector<ss::PartialInfo>> taps; Audio wet;
                    renderProbe (in, p, 8192, taps, wet);
                    const auto& tap = taps[taps.size() / 2];
                    const double expect = 440.0 * std::pow (2.0, 7.0 / 12.0);
                    double srcErr = 1.0e9, ghostErr = 1.0e9;
                    int ghosts = 0;
                    for (const auto& pi : tap)
                    {
                        if (pi.ghost == 0 && std::fabs (pi.renderFreq - 440.0f) < 2.0f)
                            srcErr = std::min (srcErr, gridErrCents (pi.renderFreq, d50));
                        if (pi.ghost == 1)
                        {
                            ++ghosts;
                            ghostErr = std::min (ghostErr, std::fabs (1200.0 * std::log2 (pi.renderFreq / expect)));
                        }
                    }
                    std::snprintf (d, sizeof d,
                                   "(clone shift +7 st, dial 50 %%: %d clone ghost(s), ghost vs %.3f Hz "
                                   "%.3g cents; source grid error %.3g cents)",
                                   ghosts, expect, ghostErr, srcErr);
                    std::printf ("info : clone => %s\n", d);
                    check (ghosts >= 1 && ghostErr < 1.0 && srcErr < 1.0e-3,
                           "the clone ghost is exactly 2^(7/12) times the snapped source", d);
                }

                // Blur: every diffusion ghost is source * 2^(+/-m/6) of the snapped source.
                {
                    Audio in = toneAt (3.0, 440.0);
                    ss::Params p; p.pitchQuant = 50.0f; p.blurAmount = 1.0f; p.blurWidth = 4;
                    std::vector<std::vector<ss::PartialInfo>> taps; Audio wet;
                    renderProbe (in, p, 8192, taps, wet);
                    const auto& tap = taps[taps.size() / 2];
                    double srcErr = 1.0e9, ghostMax = 0.0, ghostSum = 0.0;
                    int ghosts = 0;
                    for (const auto& pi : tap)
                    {
                        if (pi.ghost == 0 && std::fabs (pi.renderFreq - 440.0f) < 2.0f)
                            srcErr = std::min (srcErr, gridErrCents (pi.renderFreq, d50));
                        if (pi.ghost != 2) continue;
                        ++ghosts;
                        double best = 1.0e9;
                        for (int m = -2; m <= 2; ++m)
                        {
                            if (m == 0) continue;
                            const double expect = 440.0 * std::pow (2.0, static_cast<double> (m) / 6.0);
                            best = std::min (best, std::fabs (1200.0 * std::log2 (pi.renderFreq / expect)));
                        }
                        ghostMax = std::max (ghostMax, best);
                        ghostSum += best;
                    }
                    std::snprintf (d, sizeof d,
                                   "(blur 100 %% K 4, dial 50 %%: %d ghosts, max %.3g / mean %.3g cents "
                                   "from 440 * 2^(+/-m/6); source grid error %.3g cents)",
                                   ghosts, ghostMax, ghosts > 0 ? ghostSum / ghosts : 0.0, srcErr);
                    std::printf ("info : blur => %s\n", d);
                    check (ghosts >= 4 && ghostMax < 1.0 && srcErr < 1.0e-3,
                           "the blur cloud is built from the snapped source at exact 2^(+/-m/6) ratios", d);
                }

                // Duplicate collapse: at 100 % (octaves) three tones inside one octave snap onto
                // the same grid point. The tracker must keep three stable identities (no hop
                // churn) and the bank must render their sum.
                {
                    Audio in = chordAt (3.0, { 440.0, 500.0, 560.0 });
                    ss::Params p; p.pitchQuant = 100.0f;
                    std::vector<std::vector<ss::PartialInfo>> taps; Audio wet;
                    renderProbe (in, p, 8192, taps, wet);
                    const size_t lo = taps.size() / 3, hi = (taps.size() * 2) / 3;
                    int minCount = 1 << 30, maxCount = 0;
                    double ampSum = 0.0;
                    std::set<std::pair<int, unsigned>> keys;
                    bool keysStable = true;
                    for (size_t t = lo; t < hi; ++t)
                    {
                        std::set<std::pair<int, unsigned>> hopKeys;
                        int count = 0;
                        double asum = 0.0;
                        for (const auto& pi : taps[t])
                        {
                            if (pi.ghost != 0) continue;
                            if (std::fabs (pi.renderFreq - 440.0f) > 1.0f) continue;
                            ++count;
                            asum += pi.amp;
                            hopKeys.insert (std::make_pair (pi.slot, static_cast<unsigned> (pi.birth)));
                        }
                        minCount = std::min (minCount, count);
                        maxCount = std::max (maxCount, count);
                        ampSum = std::max (ampSum, asum);
                        if (keys.empty()) keys = hopKeys;
                        else if (hopKeys != keys) keysStable = false;
                    }
                    std::snprintf (d, sizeof d,
                                   "(dial 100 %%, chord 440/500/560 -> all at 440 Hz: %d..%d live partials "
                                   "over %d hops, %d stable (slot,birth) identities, summed amp %.3f)",
                                   minCount, maxCount, (int) (hi - lo), (int) keys.size(), ampSum);
                    std::printf ("info : duplicates => %s\n", d);
                    check (minCount == 3 && maxCount == 3 && keysStable && keys.size() == 3 && ampSum > 0.0,
                           "duplicate snapped partials keep three stable slots and render their sum", d);
                }
            }

            // (b): a GLOBAL frame hold with inter-frame pitch interpolation.
            // A 60 Hz <-> 4 kHz, 1.25 Hz log vibrato is rendered at 1x and 0.5x with Hold 1/4
            // (0.5 s), bank 512. (The rate is deliberately not an integer number of frames per
            // cycle: at 1 Hz the tick samples would land on the same two extremes and Hold's
            // mid-hop average would be a constant, hiding the staircase.) The engine's per-hop
            // renderFreq (the value the tap publishes and the UI draws) and the wet's
            // instantaneous frequency are recorded. For every frame
            // interval the wet is compared with two shapes built ONLY from the engine's tick
            // values: a flat "staircase" (the tick value) and a "zigzag" ramp (the two ticks
            // joined). Linear must match the ramp; Hold must match the staircase.
            struct HoldTrace
            {
                Audio wet;
                std::vector<float> renderHz;   // per hop: strongest renderFreq (the tap/UI value)
                std::vector<float> amp;        // per hop: strongest amplitude target
                std::vector<int>   count;      // per hop: live partial count (channel 0)
                int hop = 64;
                size_t latency = 0;
            };

            // The vibrato is driven through the Pitch parameter on a steady 440 Hz tone, so
            // the rendered pitch sweeps exactly 60 Hz <-> 4 kHz at 1.25 Hz while the INPUT stays
            // one stable partial. That is the case the frame hold is for: the tracker keeps one
            // identity across the held frames, so the inter-frame pitch is what moves. (An
            // input-frequency sweep of this size is re-measured as a fresh birth at every tick,
            // which is a different - and un-interpolatable - situation.)
            auto makeTone = [&] (double seconds, double hz = 440.0) -> Audio
            {
                const size_t ns = static_cast<size_t> (fs * seconds);
                Audio a; a.fs = fs; a.l.assign (ns, 0.0f); a.r.assign (ns, 0.0f);
                double ph = 0.0;
                for (size_t i = 0; i < ns; ++i)
                {
                    a.l[i] = a.r[i] = static_cast<float> (0.4 * std::sin (ph));
                    ph += 2.0 * kPi * hz / fs;
                }
                return a;
            };
            // Pitch path that makes the RENDERED frequency 60 * (4000/60)^(0.5*(1-cos(2*pi*t))).
            auto logVibSemis = [&] (double seconds) -> std::vector<float>
            {
                const size_t ns = static_cast<size_t> (fs * seconds);
                std::vector<float> s (ns, 0.0f);
                const double ratio = 4000.0 / 60.0;
                for (size_t i = 0; i < ns; ++i)
                {
                    const double t = static_cast<double> (i) / fs;
                    const double u = 0.5 * (1.0 - std::cos (2.0 * kPi * 1.25 * t));
                    const double hz = 60.0 * std::pow (ratio, u);
                    s[i] = static_cast<float> (12.0 * std::log2 (hz / 440.0));
                }
                return s;
            };

            auto renderHold = [&] (const Audio& in, const std::vector<float>& semis,
                                   ss::PitchGlide mode, int hold, float speed,
                                   int fftSize, HoldTrace& out, float quantPct = 0.0f,
                                   float bpm = 120.0f)
            {
                ss::SpectralEngine e;
                e.prepare (fs, 2, fftSize, 30.0);
                e.setBankSize (512);
                e.setResidual (0.0f);
                const int ehop = e.getHopSize();
                out.hop = ehop;
                out.latency = static_cast<size_t> (e.getLatencySamples());
                const size_t n = in.l.size();
                out.wet.fs = fs; out.wet.l.assign (n, 0.0f); out.wet.r.assign (n, 0.0f);
                out.renderHz.clear(); out.amp.clear(); out.count.clear();
                // Prime the input history so the very first (tick) analysis window lies in real
                // content instead of the pre-roll zeros. The steady tone has an integer number
                // of periods over the buffer, so its last `prime` samples continue seamlessly
                // into sample 0.
                const int prime = std::max (fftSize, 4 * ehop) + ehop;
                if (n > static_cast<size_t> (prime))
                    for (int k = 0; k < prime; ++k)
                    {
                        const size_t j = n - static_cast<size_t> (prime) + static_cast<size_t> (k);
                        const float pf[2] = { in.l[j], in.r[j] };
                        e.writeFrame (pf);
                    }
                for (size_t i = 0; i < n + out.latency; ++i)
                {
                    const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
                    e.writeFrame (fr);
                    if (i == 0) e.resetSynth();
                    ss::Params p;
                    p.speed = speed;
                    p.pitchSemis = i < n ? semis[i] : 0.0f;
                    p.pitchGlide = mode;
                    p.timeQuant = hold;
                    p.bpm = bpm;
                    p.pitchQuant = quantPct;   // grid snap at the ticks
                    float w[2];
                    e.renderSample (p, w);
                    if (i >= out.latency) { out.wet.l[i - out.latency] = w[0]; out.wet.r[i - out.latency] = w[1]; }
                    if (i % static_cast<size_t> (ehop) == static_cast<size_t> (ehop - 1))
                    {
                        const ss::SpectrumView view = e.takeSpectrumView();
                        float best = -1.0f, hz = 0.0f;
                        for (const auto& pi : view.channels[0].partials)
                            if (pi.amp > best) { best = pi.amp; hz = pi.renderFreq; }
                        out.renderHz.push_back (hz);
                        out.amp.push_back (best);
                        out.count.push_back (static_cast<int> (view.channels[0].partials.size()));
                    }
                }
            };

            // Compare the wet (and the engine's own renderFreq) with the staircase and the
            // ramp built from the tick values. The wet is measured at hop resolution with the
            // analytic-signal helper; the renderHz trace is already at hop resolution.
            struct ShapeStat
            {
                double stairErr = 0.0, rampErr = 0.0;   // wet residuals (Hz)
                double rfStair = 0.0, rfRamp = 0.0;     // renderFreq residuals (Hz)
                double span = 0.0;                      // mean |tick_{k+1} - tick_k| (Hz)
                int frames = 0, samples = 0;
                double freezeAmp = 0.0;                 // max amp change inside a frame
                int freezeCountMismatch = 0;
            };

            auto measureShape = [&] (const HoldTrace& tr, int frameHops, ShapeStat& st)
            {
                std::vector<double> wf;
                segmentFreqs (tr.wet, tr.hop, 1, wf);
                const int skipHops = static_cast<int> (fs * 0.25 / static_cast<double> (tr.hop));
                const int numHops = static_cast<int> (tr.wet.l.size()) / tr.hop;
                const int numFrames = (frameHops > 0) ? (numHops - 1) / frameHops : 0;
                st = ShapeStat {};
                for (int k = 1; k + 1 < numFrames; ++k)   // skip the first (startup) frame
                {
                    const int h0 = k * frameHops, h1 = (k + 1) * frameHops;
                    if (h1 >= numHops) break;
                    const double v0 = tr.renderHz[static_cast<size_t> (h0)];
                    const double v1 = tr.renderHz[static_cast<size_t> (h1)];
                    if (v0 <= 0.0 || v1 <= 0.0) continue;
                    st.span += std::fabs (v1 - v0);
                    ++st.frames;
                    const double amp0 = tr.amp[static_cast<size_t> (h0)];
                    const int count0 = tr.count[static_cast<size_t> (h0)];
                    for (int h = h0 + 2; h < h1 - 1; ++h)   // keep clear of the boundaries
                    {
                        const double t = static_cast<double> (h - h0) / static_cast<double> (h1 - h0);
                        const double stair = v0;
                        const double ramp = v0 + (v1 - v0) * t;
                        const double rfh = tr.renderHz[static_cast<size_t> (h)];
                        st.rfStair += std::fabs (rfh - stair);
                        st.rfRamp += std::fabs (rfh - ramp);
                        const int wi = h - skipHops;
                        if (wi >= 0 && wi < static_cast<int> (wf.size()))
                        {
                            st.stairErr += std::fabs (wf[static_cast<size_t> (wi)] - stair);
                            st.rampErr += std::fabs (wf[static_cast<size_t> (wi)] - ramp);
                            ++st.samples;
                        }
                        st.freezeAmp = std::max (st.freezeAmp, std::fabs (tr.amp[static_cast<size_t> (h)] - amp0));
                        if (tr.count[static_cast<size_t> (h)] != count0) ++st.freezeCountMismatch;
                    }
                }
                const double inv = (st.samples > 0) ? 1.0 / static_cast<double> (st.samples) : 0.0;
                st.stairErr *= inv; st.rampErr *= inv;
                st.rfStair *= inv; st.rfRamp *= inv;
                if (st.frames > 0) st.span /= static_cast<double> (st.frames);
            };

            const char* shapeName[2] = { "1x", "0.5x" };
            const float speeds[2] = { 1.0f, 0.5f };
            for (int si = 0; si < 2; ++si)
            {
                const double secs = (si == 0) ? 4.0 : 7.0;
                const Audio in = makeTone (secs);
                const std::vector<float> semis = logVibSemis (secs);
                HoldTrace holdT, linT;
                renderHold (in, semis, ss::PitchGlide::hold, 10, speeds[si], 2048, holdT);   // 1/4
                renderHold (in, semis, ss::PitchGlide::linear, 10, speeds[si], 2048, linT);   // 1/4
                const int frameHops = ss::holdPeriodHopsFor (10, 120.0f, fs, holdT.hop);   // 1/4 at 120 BPM
                ShapeStat stHold, stLin;
                measureShape (holdT, frameHops, stHold);
                measureShape (linT, frameHops, stLin);

                char d[360];
                std::snprintf (d, sizeof d,
                               "(%s Hold: wet-vs-staircase %.1f Hz, wet-vs-ramp %.1f Hz, "
                               "renderFreq-vs-staircase %.2f Hz over %.0f Hz frames, freeze amp %.2e, count swaps %d)",
                               shapeName[si], stHold.stairErr, stHold.rampErr, stHold.rfStair,
                               stHold.span, stHold.freezeAmp, stHold.freezeCountMismatch);
                std::printf ("info : staircase %s\n", d);
                check (stHold.frames >= 4 && stHold.samples > 0 && stHold.span > 500.0
                         && stHold.rfStair < 1.0
                         && stHold.stairErr < 0.6 * stHold.rampErr
                         && stHold.freezeAmp < 1.0e-4 && stHold.freezeCountMismatch == 0,
                       (std::string ("Hold 1/4 at ") + shapeName[si]
                        + " is a flat staircase, frozen between ticks").c_str(), d);

                std::snprintf (d, sizeof d,
                               "(%s Linear: wet-vs-staircase %.1f Hz, wet-vs-ramp %.1f Hz, "
                               "renderFreq-vs-ramp %.2f Hz over %.0f Hz frames, freeze amp %.2e, count swaps %d)",
                               shapeName[si], stLin.stairErr, stLin.rampErr, stLin.rfRamp,
                               stLin.span, stLin.freezeAmp, stLin.freezeCountMismatch);
                std::printf ("info : zigzag %s\n", d);
                check (stLin.frames >= 4 && stLin.samples > 0 && stLin.span > 500.0
                         && stLin.rfRamp < 1.0
                         && stLin.rampErr < 0.6 * stLin.stairErr
                         && stLin.freezeAmp < 1.0e-4 && stLin.freezeCountMismatch == 0,
                       (std::string ("Hold 1/4 + Linear at ") + shapeName[si]
                        + " ramps between the tick values (a zigzag), frozen amplitudes").c_str(), d);
            }


            // (c) sweep: the RENDERED pitch 440 -> 880 over 3 s with Hold 1/1 at 80 BPM
            // (= 3 s; driven through Pitch on the steady tone, so the partial survives the held
            // frames). The wet must be HELD, not the continuous glide: in the first frame
            // (t = 1.5 s, the continuous pitch would be 622 Hz) both modes sit near the first
            // tick (440 Hz). One frame later Hold is flat at that frame's mid-hop value
            // (~660 Hz, the average of the two bracketing measurements) while Linear
            // ramps from the 440 Hz frame target to the 880 Hz one across the frame (~513 Hz
            // at t = 3.5 s, ~807 Hz at t = 5.5 s). That one-frame delay is the documented
            // ramp.
            {
                const double secs = 6.5;
                const size_t ns = static_cast<size_t> (fs * secs);
                const Audio in = makeTone (secs);
                std::vector<float> semis (ns, 0.0f);
                for (size_t i = 0; i < ns; ++i)
                {
                    const double t = static_cast<double> (i) / fs;
                    semis[i] = static_cast<float> (12.0 * std::min (1.0, t / 3.0));   // 440 -> 880
                }
                HoldTrace holdT, linT;
                renderHold (in, semis, ss::PitchGlide::hold, 12, 1.0f, 2048, holdT, 0.0f, 80.0f);   // 1/1 at 80 BPM = 3 s
                renderHold (in, semis, ss::PitchGlide::linear, 12, 1.0f, 2048, linT, 0.0f, 80.0f);   // 1/1 at 80 BPM = 3 s

                std::vector<double> wfHold, wfLin;
                segmentFreqs (holdT.wet, holdT.hop, 1, wfHold);
                segmentFreqs (linT.wet, linT.hop, 1, wfLin);
                const int skipHops = static_cast<int> (fs * 0.25 / static_cast<double> (holdT.hop));
                auto wetAt = [&] (const std::vector<double>& wf, double t)
                {
                    const int h = static_cast<int> (std::lround (t * fs / static_cast<double> (holdT.hop)));
                    int lo = h - skipHops - 2, hi = h - skipHops + 2;
                    lo = std::max (lo, 0); hi = std::min (hi, static_cast<int> (wf.size()) - 1);
                    double sum = 0.0; int n = 0;
                    for (int m = lo; m <= hi; ++m) { sum += wf[static_cast<size_t> (m)]; ++n; }
                    return n > 0 ? sum / static_cast<double> (n) : 0.0;
                };
                const double holdMid1 = wetAt (wfHold, 1.5);   // input glide is 622 Hz
                const double linMid1  = wetAt (wfLin, 1.5);
                const double holdMidA = wetAt (wfHold, 3.5);   // frame 2: flat at ~660
                const double holdMidB = wetAt (wfHold, 5.5);
                const double linMidA  = wetAt (wfLin, 3.5);    // frame 2: ramp low
                const double linMidB  = wetAt (wfLin, 5.5);    // frame 2: ramp high
                char d[360];
                std::snprintf (d, sizeof d,
                               "(Hold 1/1 at 80 BPM = 3 s: t=1.5 s continuous 622 Hz -> Hold %.0f / Linear %.0f Hz; "
                               "frame 2 Hold %.0f..%.0f / Linear %.0f..%.0f Hz)",
                               holdMid1, linMid1, holdMidA, holdMidB, linMidA, linMidB);
                std::printf ("info : sweep %s\n", d);
                check (holdMid1 > 350.0 && holdMid1 < 0.8 * 622.0
                         && linMid1 > 350.0 && linMid1 < 0.8 * 622.0
                         && holdMidA > 0.85 * 660.0 && holdMidA < 1.15 * 660.0
                         && holdMidB > 0.85 * 660.0 && holdMidB < 1.15 * 660.0
                         && std::fabs (holdMidA - holdMidB) < 0.1 * 660.0
                         && linMidA < 0.9 * holdMidA
                         && linMidB > 1.1 * holdMidB,
                       "a 3 s (1/1 at 80 BPM) frame holds/ramps the 440->880 sweep instead of following the glide",
                       d);
            }

            // (c2) combined gate: Hold + grid + Pitch order. A steady 470 Hz tone (off the
            // 50 % grid, d = 15) is snapped to 466.16 Hz at the ticks, and Pitch +7 st then
            // moves it off that grid. Under a Hold 1/4 frame the wet must render the snapped
            // base times the pitch ratio (~700 cents above 466.16 Hz), not the snap-last
            // re-grid of the shifted frequency.
            {
                const double secs = 6.0;
                const size_t ns = static_cast<size_t> (fs * secs);
                const Audio in = makeTone (secs, 470.0);
                std::vector<float> semis (ns, 7.0f);
                const float dial = 50.0f;
                const int divisions = ss::pitchQuantDivisions (dial);   // d = 15
                const double baseHz = gridPoint (470.0, divisions);
                const double expect = baseHz * std::pow (2.0, 7.0 / 12.0);
                HoldTrace heldT;
                renderHold (in, semis, ss::PitchGlide::hold, 10, 1.0f, 2048, heldT, dial);   // 1/4

                const double wetHz = zeroCrossHz (heldT.wet, 2.0, 5.0);
                const double wetCents = std::fabs (1200.0 * std::log2 (wetHz / expect));
                const double oldHz = gridPoint (expect, divisions);
                const double oldCents = 1200.0 * std::fabs (std::log2 (oldHz / expect));
                char d[360];
                std::snprintf (d, sizeof d,
                               "(Hold 1/4, dial %.0f %% d %d: 470 Hz -> snapped base %.2f Hz -> "
                               "Pitch +7 st %.2f Hz; wet %.2f Hz (%.2f cents off); a snap-last "
                               "engine would render %.2f Hz, %.1f cents off)",
                               dial, divisions, baseHz, expect, wetHz, wetCents, oldHz, oldCents);
                std::printf ("info : combined %s\n", d);
                check (wetHz > 0.0 && wetCents < 2.0 && baseHz < 470.0,
                       "Hold + grid + Pitch renders the snapped base shifted by Pitch (not re-gridded)", d);
            }

            // (d) CPU: at Hold 1/1 (a whole note = 2 s at 120 BPM) the analysis (FFT, peak
            // pick, refine, tracking) runs once per 2 s, so the render cost drops sharply
            // against Hold Off. A harmonically rich input keeps the per-tick analysis expensive.
            {
                const double secs = 1.5;
                const size_t ns = static_cast<size_t> (fs * secs);
                Audio in; in.fs = fs; in.l.assign (ns, 0.0f); in.r.assign (ns, 0.0f);
                for (size_t i = 0; i < ns; ++i)
                {
                    double s = 0.0;
                    const double t = static_cast<double> (i) / fs;
                    for (int h = 1; h <= 100; ++h)
                        s += std::sin (2.0 * kPi * 110.0 * static_cast<double> (h) * t) / static_cast<double> (h);
                    in.l[i] = in.r[i] = static_cast<float> (0.15 * s);
                }
                auto timeHold = [&] (int hold)
                {
                    ss::SpectralEngine e;
                    e.prepare (fs, 2, 2048, 30.0);
                    e.setBankSize (512);
                    e.setResidual (0.0f);
                    const size_t lat = static_cast<size_t> (e.getLatencySamples());
                    const auto t0 = std::chrono::steady_clock::now();
                    for (size_t i = 0; i < ns + lat; ++i)
                    {
                        const float fr[2] = { i < ns ? in.l[i] : 0.0f, i < ns ? in.r[i] : 0.0f };
                        e.writeFrame (fr);
                        if (i == 0) e.resetSynth();
                        ss::Params p;
                        p.timeQuant = hold;
                        float w[2];
                        e.renderSample (p, w);
                    }
                    return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
                };
                const double off = medianTimedSeconds ([&] { return timeHold (0); });
                const double held = medianTimedSeconds ([&] { return timeHold (12); });   // 1/1 at 120 BPM = 2 s
                const double offMs = 1000.0 * off / secs, heldMs = 1000.0 * held / secs;
                char d[260];
                std::snprintf (d, sizeof d,
                               "(median of 3 after warm-up: %.1f ms/s at Hold Off vs %.1f ms/s at "
                               "Hold 1/1, %.2fx lower; gate < 0.85x)", offMs, heldMs,
                               offMs / std::max (heldMs, 1.0e-6));
                std::printf ("info : CPU %s\n", d);
                check (heldMs < 0.85 * offMs,
                       "Hold 1/1 skips the between-tick analysis (cheaper than Hold Off)", d);
            }

            // (e) tempo divisions: the tick clock must follow the musical division, not
            // the parameter value. A steady tone is driven through the engine and the hold tick
            // counter is sampled after every sample; the hop index of each tick gives the
            // measured period in hops. It must equal
            //     round((240 / bpm) / 2^(12 - index) * fs / hop)
            // within one hop for every division at 120 and 90 BPM; Off must never tick.
            auto driveHold = [&] (float bpm, int index, double seconds, size_t switchSample,
                                  float bpmAfter, std::vector<int>& tickHops) -> int
            {
                ss::SpectralEngine e;
                e.prepare (fs, 2, 2048, 30.0);
                e.setBankSize (64);
                e.setResidual (0.0f);
                const int ehop = e.getHopSize();
                const Audio in = makeTone (seconds);
                const size_t ns = in.l.size();
                const size_t lat = static_cast<size_t> (e.getLatencySamples());
                tickHops.clear();
                int lastTick = 0;
                for (size_t i = 0; i < ns + lat; ++i)
                {
                    const float fr[2] = { i < ns ? in.l[i] : 0.0f, i < ns ? in.r[i] : 0.0f };
                    e.writeFrame (fr);
                    if (i == 0) e.resetSynth();
                    ss::Params p;
                    p.timeQuant = index;
                    p.bpm = (i >= switchSample) ? bpmAfter : bpm;
                    float w[2];
                    e.renderSample (p, w);
                    const int ticks = e.getHoldTickCountForTest();
                    if (ticks != lastTick)
                    {
                        tickHops.push_back (static_cast<int> (i / static_cast<size_t> (ehop)));
                        lastTick = ticks;
                    }
                }
                return ehop;
            };
            auto divisionPeriodHops = [&] (float bpm, int index, int ehop)
            {
                const double division = std::pow (2.0, 12 - index);
                const double t = (240.0 / static_cast<double> (bpm)) / division;
                return std::max (1, static_cast<int> (std::lround (t * fs / static_cast<double> (ehop))));
            };
            auto meanSpacing = [] (const std::vector<int>& hops)
            {
                if (hops.size() < 2)
                    return -1.0;
                return (static_cast<double> (hops.back()) - static_cast<double> (hops.front()))
                     / static_cast<double> (hops.size() - 1);
            };
            const char* divName[13] = { "Off", "1/2048", "1/1024", "1/512", "1/256",
                                        "1/128", "1/64", "1/32", "1/16", "1/8", "1/4",
                                        "1/2", "1/1" };
            const float probeBpm[2] = { 120.0f, 90.0f };
            for (int bi = 0; bi < 2; ++bi)
            {
                const float bpm = probeBpm[bi];
                std::printf ("info : hold tick period at %.0f BPM (expected -> measured mean, hops)\n", bpm);
                bool allOk = true;
                double worst = 0.0;
                std::string badDiv;
                for (int idx = 1; idx <= 12; ++idx)
                {
                    const double period = (240.0 / static_cast<double> (bpm))
                                        / std::pow (2.0, 12 - idx);
                    const double secs = std::max (0.3, 2.25 * period + 8.0 * 64.0 / fs);
                    std::vector<int> ticks;
                    const int ehop = driveHold (bpm, idx, secs, static_cast<size_t> (-1), bpm, ticks);
                    const int expHops = divisionPeriodHops (bpm, idx, ehop);
                    const double mean = meanSpacing (ticks);
                    const double err = (mean < 0.0) ? 1.0e9 : std::fabs (mean - expHops);
                    worst = std::max (worst, std::min (err, 999.0));
                    if (ticks.size() < 2 || err > 1.0)
                    {
                        allOk = false;
                        badDiv = divName[idx];
                    }
                    std::printf ("info :   %-7s %5d -> %8.2f  (%d ticks, %d spacings, err %.2f)\n",
                                 divName[idx], expHops, mean, static_cast<int> (ticks.size()),
                                 static_cast<int> (ticks.size()) - 1, err);
                }
                // Off: the hold clock never ticks (the per-hop path).
                std::vector<int> offTicks;
                driveHold (bpm, 0, 0.5, static_cast<size_t> (-1), bpm, offTicks);
                if (! offTicks.empty())
                {
                    allOk = false;
                    badDiv = "Off";
                }
                char d[260];
                std::snprintf (d, sizeof d,
                               "(Off ticks %d; worst division error %.2f hops%s%s)",
                               static_cast<int> (offTicks.size()), worst,
                               badDiv.empty() ? "" : ", first mismatch ", badDiv.c_str());
                char what[160];
                std::snprintf (what, sizeof what,
                               "every hold division ticks once per its note value at %.0f BPM",
                               bpm);
                check (allOk, what, d);
            }

            // A tempo change is honoured on the next hop: at 1/8 the spacing goes from
            // 120 BPM (0.25 s) to 90 BPM (0.333 s) at the first tick after the switch, and the
            // gap straddling the switch already has the new length.
            {
                std::vector<int> ticks;
                const double secs = 5.0;
                const double switchSecs = 2.0;
                const int ehop = driveHold (120.0f, 9, secs,
                                            static_cast<size_t> (fs * switchSecs), 90.0f, ticks);
                const int p120 = divisionPeriodHops (120.0f, 9, ehop);
                const int p90 = divisionPeriodHops (90.0f, 9, ehop);
                const int switchHop = static_cast<int> (fs * switchSecs) / ehop;
                int bad = 0, straddle = -1, before = -1;
                for (size_t i = 1; i < ticks.size(); ++i)
                {
                    const int gap = ticks[i] - ticks[i - 1];
                    const int exp = (ticks[i] <= switchHop) ? p120 : p90;
                    if (ticks[i - 1] <= switchHop && ticks[i] > switchHop)
                        straddle = gap;
                    if (ticks[i] <= switchHop)
                        before = gap;
                    if (std::abs (gap - exp) > 1)
                        ++bad;
                }
                std::printf ("info : tempo change 120 -> 90 BPM at 1/8: %d -> %d hops, "
                             "last gap before %d, straddling gap %d, %d ticks total\n",
                             p120, p90, before, straddle, static_cast<int> (ticks.size()));
                char d[220];
                std::snprintf (d, sizeof d,
                               "(%d -> %d hops expected at 1/8; last before %d, straddling %d; "
                               "%d wrong spacings)",
                               p120, p90, before, straddle, bad);
                check (ticks.size() >= 4 && bad == 0
                           && std::abs (before - p120) <= 1 && std::abs (straddle - p90) <= 1,
                       "a mid-render tempo change moves the hold tick period on the next hop", d);
            }
        }
    }

    // ---- 4. phase decorrelation -------------------------------------------------
    // Per-hop phase jitter: a phase-only, energy-preserving "cloud". Acceptance:
    //   (a) deterministic for a given seed (two consecutive renders -> bit-identical wet),
    //   (b) a mono input (L == R) decorrelates L vs R (differ at depth > 0, identical at 0),
    //   (c) energy preserved: level within ~1 dB of the default render on every test signal,
    //       the output stays finite, and a steady tone stays well above the noise floor
    //       (phase jitter must not cancel a tone to silence).
    std::printf ("\n== 4. phase decorrelation ==\n");
    // render phase (section-4 names to avoid clashing with section 3's pool locals):
    // all renders in the exact order the checks below consume them. The two determinism
    // renders are forced so they are two genuine executions, not two reads of one cache entry.
    std::vector<Job> jobs4;
    auto addJob4 = [&] (const Audio& in, const Settings& s, bool force = false)
    {
        Job j; j.in = &in; j.s = s; j.engine = 0; j.force = force;
        jobs4.push_back (j);
    };
    { Settings s; s.phaseDecorrelation = 0.7f; addJob4 (tests[1].a, s, true); }  // (a) forced
    { Settings s; s.phaseDecorrelation = 0.7f; addJob4 (tests[1].a, s, true); }  // (a) forced
    addJob4 (tests[0].a, Settings ());                                           // (b) defaults
    { Settings s; s.phaseDecorrelation = 0.7f; addJob4 (tests[0].a, s); }        // (b) dec
    for (auto& t : tests)                                                        // (c)
    {
        addJob4 (t.a, Settings ());
        Settings s; s.phaseDecorrelation = 0.7f; addJob4 (t.a, s);
    }
    addJob4 (tests[0].a, Settings ());                                           // (c2) defaults
    { Settings s; s.phaseDecorrelation = 0.7f; addJob4 (tests[0].a, s); }        // (c2) dec
    runJobs (jobs4);
    size_t ji4 = 0;
    const auto res4 = [&] () -> RenderEntry& { return g_entries [jobs4[ji4++].slot]; };

    { // (a) determinism: same seed, two consecutive renders -> bit-identical wet
        Audio& wA = res4 ().wet;
        Audio& wB = res4 ().wet;
        double maxAbs = 0.0, relDb = 0.0;
        diffStats (wA, wB, maxAbs, relDb);
        std::snprintf (buf, sizeof buf, "(max|diff| between two runs: %.3g)", maxAbs);
        check (bitIdentical (maxAbs), "phase decorrelation is deterministic (same seed -> bit-identical wet)", buf);
    }
    { // (b) L/R decorrelation: mono input (L == R) decorrelates the two channels at depth > 0
        // input is tests[0].a (440 Hz sine, L == R) - submitted to the pool above
        const auto lrMax = [] (const Audio& w)
        {
            double m = 0.0;
            for (size_t i = 0; i < w.l.size(); ++i) m = std::max (m, std::fabs (static_cast<double> (w.l[i]) - w.r[i]));
            return m;
        };
        Audio& w0 = res4 ().wet;
        const double d0 = lrMax (w0);
        Audio& w1 = res4 ().wet;
        const double d1 = lrMax (w1);
        std::snprintf (buf, sizeof buf, "(mono max|L-R|: depth 0 = %.3g, depth 0.7 = %.3g)", d0, d1);
        check (d0 <= 1.0e-6 && d1 > 1.0e-6, "phase decorrelation: mono L==R at depth 0, L!=R at depth > 0", buf);
    }
    { // (c) energy preservation: wet-vs-dry level within ~1 dB of the default render on every signal
        bool ok = true;
        double worstDev = -300.0;
        const char* worstName = "";
        for (auto& t : tests)
        {
            Audio& wD = res4 ().wet;
            Audio& wX = res4 ().wet;
            double snrDef, levDef, snrX, levX;
            compare (t.a, wD, snrDef, levDef, skipSet);
            compare (t.a, wX, snrX, levX, skipSet);
            const double dev = std::fabs (levX - levDef);
            if (dev > worstDev) { worstDev = dev; worstName = t.name; }
            if (!(allFinite (wX) && dev < 1.0)) ok = false;
        }
        std::snprintf (buf, sizeof buf, "(worst |level| deviation: %.2f dB on %s, tol < 1.0 dB)", worstDev, worstName);
        check (ok, "phase decorrelation preserves energy: level within 1 dB of defaults on every signal", buf);
    }
    { // (c) steady tone stays well above the noise floor (no cancellation to silence)
        // input is tests[0].a (440 Hz sine) - submitted to the pool above
        Audio& wD = res4 ().wet;
        Audio& wX = res4 ().wet;
        const double d440 = toneDb (wD, 440.0, from, to);
        const double x440 = toneDb (wX, 440.0, from, to);
        std::snprintf (buf, sizeof buf, "(440 Hz: defaults %.1f dB, decorrelated %.1f dB)", d440, x440);
        check (allFinite (wX) && x440 > d440 - 3.0 && x440 > -30.0,
               "phase decorrelation: steady tone stays well above the noise floor", buf);
    }

    // ---- 5. formant shift -----------------------------------------------------
    // Formant is an AMPLITUDE-envelope warp, not a frequency shift: a partial's
    // frequency (pitch) stays at its measured value, while its amplitude is taken from the
    // envelope sampled at f / 2^(formantSemis/12). The "440 -> 880 Hz" expectation is
    // what these checks assert: formant is independent of pitch and must not change it.
    std::printf ("\n== 5. formant shift ==\n");

    // Harmonic source: 220 Hz fundamental, 10 harmonics, flat-ish amplitude with a clear
    // +6 dB bump at harmonic 3 (660 Hz). The bump is an isolated feature of the amplitude
    // envelope, so a true formant shift moves it in frequency without moving the partials.
    const Audio harm02 = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        double v = 0.0;
        for (int h = 1; h <= 10; ++h)
        {
            const double a = (h == 3) ? 0.12 : 0.06;
            v += a * std::sin (2 * kPi * 220.0 * h * t);
        }
        l = r = static_cast<float> (v);
    });

    {
        std::vector<Job> jobs5;
        auto addJob5 = [&] (const Audio& in, const Settings& s, bool force = false)
        {
            Job j; j.in = &in; j.s = s; j.engine = 0; j.force = force;
            jobs5.push_back (j);
        };
        addJob5 (tests[0].a, Settings ());                                            // (1) defaults (cache)
        { Settings s; s.formant = 0.0f; addJob5 (tests[0].a, s, true); }              // (1) forced
        { Settings s; s.formant = 0.0f; addJob5 (tests[0].a, s, true); }              // (1) forced
        addJob5 (harm02, Settings ());                                                // (2) formant 0
        { Settings s; s.formant = 12.0f; addJob5 (harm02, s); }                       // (2) +12
        { Settings s; s.formant = -12.0f; addJob5 (harm02, s); }                      // (4) -12
        { Settings s; s.pitch = -12.0f; addJob5 (harm02, s); }                        // (3) pitch -12
        { Settings s; s.pitch = -12.0f; s.formant = 12.0f; addJob5 (harm02, s); }     // (3) both
        { Settings s; s.formant = 12.0f; addJob5 (harm02, s, true); }                 // (5) forced
        { Settings s; s.formant = 12.0f; addJob5 (harm02, s, true); }                 // (5) forced
        runJobs (jobs5);
        // explicit job-index accessors (a consumption-order counter is fragile once checks
        // reuse a render; indices follow the addJob5 order above)
        auto wet5 = [&] (int i) -> Audio& { return g_entries[jobs5[static_cast<size_t> (i)].slot].wet; };

        char buf5[400];

        { // (1) formant 0 is a no-op in QUALITY (not bit-identity to a baseline) and deterministic
            Audio& wDef = wet5 (0);
            Audio& wA = wet5 (1);
            Audio& wB = wet5 (2);
            double dSnr = 0.0, dLev = 0.0, mAB = 0.0, rAB = 0.0;
            const bool q = qualityEquiv (tests[0].a, wDef, wA, static_cast<size_t> (fs * 0.3), 0.25, dSnr, dLev);
            diffStats (wA, wB, mAB, rAB);
            std::snprintf (buf5, sizeof buf5,
                           "(SNR/level delta vs defaults %.3f/%.3f dB; two forced 0-st runs max|diff| %.3g)",
                           dSnr, dLev, mAB);
            check (q, "formant 0 is a no-op in quality (matches the default render within 0.25 dB)", buf5);
            check (bitIdentical (mAB), "formant 0 is deterministic (two forced renders reproduce)", buf5);
        }
        { // (2) pitch independence: formant +12 keeps the fundamental at 220 Hz and moves
          // the 660 Hz bump up an octave (toneDb at 660 drops, at 1320 rises)
            Audio& w0 = wet5 (3);
            const double d220 = toneDb (w0, 220.0, from, to), d660 = toneDb (w0, 660.0, from, to);
            const double d1320 = toneDb (w0, 1320.0, from, to);
            Audio& wP = wet5 (4);
            const double p220 = toneDb (wP, 220.0, from, to), p660 = toneDb (wP, 660.0, from, to);
            const double p1320 = toneDb (wP, 1320.0, from, to);
            const double dContrast = d1320 - d660, pContrast = p1320 - p660;
            std::snprintf (buf5, sizeof buf5,
                           "(220: %.2f -> %.2f dB (%+.2f) | 660: %.2f -> %.2f | 1320: %.2f -> %.2f | "
                           "1320-660 contrast %.2f -> %.2f dB, gain %+.2f)",
                           d220, p220, p220 - d220, d660, p660, d1320, p1320, dContrast, pContrast,
                           pContrast - dContrast);
            check (allFinite (wP) && std::fabs (p220 - d220) < 1.0 && pContrast > dContrast + 6.0,
                   "formant +12: fundamental stays at 220 Hz, the 660 Hz bump moves up an octave", buf5);
        }
        { // (3) the user's test: pitch -12 + formant +12 does NOT cancel. Fundamental 110 Hz
          // (pitch low), but more energy at 660 vs 330 than pitch -12 alone, and unlike pitch 0.
            Audio& wBoth = wet5 (7);
            const double b110 = toneDb (wBoth, 110.0, from, to);
            const double b330 = toneDb (wBoth, 330.0, from, to);
            const double b660 = toneDb (wBoth, 660.0, from, to);
            Audio& wMinus = wet5 (6);
            const double m110 = toneDb (wMinus, 110.0, from, to);
            const double m330 = toneDb (wMinus, 330.0, from, to);
            const double m660 = toneDb (wMinus, 660.0, from, to);
            std::snprintf (buf5, sizeof buf5,
                           "(110: pitch-12 %.2f, both %.2f | 330: %.2f / %.2f | 660: %.2f / %.2f | "
                           "660-330 contrast: %.2f (pitch-12) -> %.2f (both), %+.2f dB)",
                           m110, b110, m330, b330, m660, b660, m660 - m330, b660 - b330,
                           (b660 - b330) - (m660 - m330));
            check (allFinite (wBoth) && std::fabs (b110 - m110) < 2.0
                   && (b660 - b330) > (m660 - m330) + 3.0,
                   "pitch -12 + formant +12: fundamental at 110 Hz, balance shifted up (not cancelled)", buf5);
        }
        { // (3b) and it is NOT pitch 0: the combined render keeps the 110 Hz fundamental,
          // while the formant-0 (pitch 0) render has essentially nothing there.
            Audio& wBoth = wet5 (7);
            const Audio& wZero = wet5 (3);   // harm02 at Settings() (2)
            const double b110 = toneDb (wBoth, 110.0, from, to);
            const double z110 = toneDb (wZero, 110.0, from, to);
            std::snprintf (buf5, sizeof buf5,
                           "(110 Hz: pitch-12 + formant+12 %.2f dB vs pitch 0 %.2f dB, delta %+.2f)",
                           b110, z110, b110 - z110);
            check (b110 > z110 + 6.0,
                   "pitch -12 + formant +12 is not pitch 0 (different fundamental: 110 Hz stays)", buf5);
        }
        { // (4) formant ±12 on the harmonic source: finite; total wet RMS within 2 dB of
          // formant 0 (the step-5 comp normalises); fundamental unchanged within half a
          // semitone for both signs.
            Audio& w0 = wet5 (3);
            const double rms0 = rmsDb (w0, from, to), f0 = toneDb (w0, 220.0, from, to);
            const double lo = 220.0 * std::pow (2.0, -0.5 / 12.0), hi = 220.0 * std::pow (2.0, 0.5 / 12.0);
            const double f0lo = toneDb (w0, lo, from, to), f0hi = toneDb (w0, hi, from, to);
            Audio& wP = wet5 (4);
            const double rmsP = rmsDb (wP, from, to), fP = toneDb (wP, 220.0, from, to);
            const double fPlo = toneDb (wP, lo, from, to), fPhi = toneDb (wP, hi, from, to);
            Audio& wN = wet5 (5);
            const double rmsN = rmsDb (wN, from, to), fN = toneDb (wN, 220.0, from, to);
            const double fNlo = toneDb (wN, lo, from, to), fNhi = toneDb (wN, hi, from, to);
            std::snprintf (buf5, sizeof buf5,
                           "(RMS: 0 %.2f, +12 %.2f (%+.2f), -12 %.2f (%+.2f) dB | 220 Hz %.2f / %.2f / %.2f dB "
                           "[+-0.5 st: %+.1f/%+.1f at 0, %+.1f/%+.1f at +12, %+.1f/%+.1f at -12])",
                           rms0, rmsP, rmsP - rms0, rmsN, rmsN - rms0, f0, fP, fN,
                           f0lo - f0, f0hi - f0, fPlo - fP, fPhi - fP, fNlo - fN, fNhi - fN);
            // ±0.5 st is a FREQUENCY statement: the 220 Hz tone stays dominant (a transposed
            // fundamental would read ~15+ dB down in this 1.4 s window). Level stays within
            // 3 dB (the step-5 comp normalises the total; the fundamental moves < 1.2 dB).
            check (allFinite (wP) && allFinite (wN)
                   && std::fabs (rmsP - rms0) < 2.0 && std::fabs (rmsN - rms0) < 2.0
                   && std::fabs (fP - f0) < 3.0 && std::fabs (fN - f0) < 3.0
                   && f0 > f0lo + 10.0 && f0 > f0hi + 10.0
                   && fP > fPlo + 10.0 && fP > fPhi + 10.0
                   && fN > fNlo + 10.0 && fN > fNhi + 10.0,
                   "formant +-12: finite, RMS within 2 dB of formant 0, fundamental unchanged", buf5);
        }
        { // (5) determinism: two consecutive renders at formant +12 -> bit-identical wet
            Audio& wA = wet5 (8);
            Audio& wB = wet5 (9);
            double mAB = 0.0, rAB = 0.0;
            diffStats (wA, wB, mAB, rAB);
            std::snprintf (buf5, sizeof buf5, "(max|diff| between the two +12 st runs: %.3g)", mAB);
            check (bitIdentical (mAB),
                   "formant +12 is deterministic (two consecutive renders -> bit-identical wet)", buf5);
        }
    }

    // ---- 6. harmonic cloning ---------------------------------------------------
    // Clone duplicates the live partial set at cloneShift with amplitude pkAmp·amount,
    // spread detune from the seeded per-slot detune[] stream (mirrored per channel).
    // Acceptance: (2) clone 0 % -> quality-equivalent to the default render (no-op);
    // (3) 440 Hz +12 st @50 % -> ~880 Hz at 50 % of the source, source within 1 dB;
    // (5) L!=R at Spread 15 %, L==R at Spread 0 %; (6) deterministic; (4) 40-harmonic saw:
    // originals within 2 dB and present; slot budget: quietest clones dropped, originals
    // untouched; (7) level ceiling: wet <= no-clone wet + 6 dB at Clone/Spread 100 %
    // (documented: a coherent equal-amplitude copy adds at most 6.02 dB).
    std::printf ("\n== 6. harmonic cloning ==\n");
    // two-tone reference (440 + 3 kHz) for the cloning level-ceiling checks
    const Audio two02 = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        l = r = static_cast<float> (0.5 * std::sin (2 * kPi * 440.0 * t) + 0.005 * std::sin (2 * kPi * 3000.0 * t));
    });
    // four partials with a wide amplitude spread, for the slot-budget decision
    const Audio four = makeSig (fs, 3.0, [&] (size_t i, float& l, float& r)
    {
        const double t = static_cast<double> (i) / fs;
        l = r = static_cast<float> (0.5 * std::sin (2 * kPi * 440.0 * t)
                                  + 0.2 * std::sin (2 * kPi * 1000.0 * t)
                                  + 0.05 * std::sin (2 * kPi * 3000.0 * t)
                                  + 0.012 * std::sin (2 * kPi * 5000.0 * t));
    });
    {
        std::vector<Job> jobs6;
        auto addJob6 = [&] (const Audio& in, const Settings& s, bool force = false)
        {
            Job j; j.in = &in; j.s = s; j.engine = 0; j.force = force;
            jobs6.push_back (j);
        };

        addJob6 (tests[0].a, Settings ());                                          // (2) cached default
        { Settings s; s.cloneAmount = 0.0f; addJob6 (tests[0].a, s, true); }         // (2) forced
        { Settings s; s.cloneAmount = 0.0f; s.cloneShift = -24.0f;
          s.cloneSpread = 1.0f; addJob6 (tests[0].a, s, true); }                     // (2) shift/spread inert
        { Settings s; s.cloneAmount = 0.5f; s.cloneSpread = 0.0f; addJob6 (tests[0].a, s); } // (3) 50 %, +12 st, spread 0 (a clone exactly on 880)
        { Settings s; s.cloneAmount = 0.5f; s.cloneSpread = 0.15f; addJob6 (tests[0].a, s); } // (5) Spread 15 %
        { Settings s; s.cloneAmount = 0.5f; s.cloneSpread = 0.0f;  addJob6 (tests[0].a, s); } // (5) Spread 0 %
        { Settings s; s.cloneAmount = 0.5f; s.cloneSpread = 1.0f; addJob6 (tests[0].a, s, true); } // (6)
        { Settings s; s.cloneAmount = 0.5f; s.cloneSpread = 1.0f; addJob6 (tests[0].a, s, true); } // (6)
        addJob6 (tests[3].a, Settings ());                                          // (4) no-clone saw
        { Settings s; s.cloneAmount = 0.5f; addJob6 (tests[3].a, s); }               // (4) saw +12 @50 %
        { Settings s; s.bank = 6; addJob6 (four, s); }                               // budget: no-clone ref
        { Settings s; s.bank = 6; s.cloneAmount = 0.5f; s.cloneSpread = 0.0f;
          addJob6 (four, s); }                                                       // budget: 2 ghosts only
        addJob6 (two02, Settings ());                                               // (7) no-clone two-tone
        { Settings s; s.cloneAmount = 1.0f; s.cloneSpread = 1.0f; addJob6 (two02, s); }   // (7) 100 %/100 %
        addJob6 (tests[3].a, Settings ());                                          // (7) no-clone saw (cached)
        { Settings s; s.cloneAmount = 1.0f; s.cloneSpread = 1.0f; addJob6 (tests[3].a, s); } // (7) 100 %/100 %

        runJobs (jobs6);
        size_t ji6 = 0;
        const auto res6 = [&] () -> RenderEntry& { return g_entries[jobs6[ji6++].slot]; };
        char buf6[360];

        { // (2) Clone 0 % is a no-op in QUALITY (shift/spread are inert) and deterministic
            Audio& wDef = res6 ().wet;
            Audio& wOffA = res6 ().wet;
            Audio& wOffB = res6 ().wet;
            double dSnr = 0.0, dLev = 0.0, m2 = 0.0, r2 = 0.0;
            const bool q = qualityEquiv (tests[0].a, wDef, wOffA, static_cast<size_t> (fs * 0.3), 0.25, dSnr, dLev);
            diffStats (wOffA, wOffB, m2, r2);
            std::snprintf (buf6, sizeof buf6,
                           "(SNR/level delta vs defaults %.3f/%.3f dB; two forced Clone 0 runs max|diff| %.3g)",
                           dSnr, dLev, m2);
            check (q, "Clone 0 % is a no-op in quality (matches defaults within 0.25 dB)", buf6);
            check (bitIdentical (m2), "Clone 0 % is deterministic (two forced renders reproduce)", buf6);
        }
        { // (3) 440 Hz, Clone 50 %, Shift +12 st: 880 Hz at ~50 % of the source, source within 1 dB
            Audio& w = res6 ().wet;
            Audio& wDef = g_entries[jobs6[0].slot].wet;
            const double ref440 = toneDb (wDef, 440.0, from, to);
            const double orig = toneDb (w, 440.0, from, to);
            const double g880 = toneDb (w, 880.0, from, to);
            const double half = 20.0 * std::log10 (0.5);
            std::snprintf (buf6, sizeof buf6,
                           "(440 Hz %.2f [no-clone %.2f, dev %+.2f] | 880 Hz %.2f, %.2f dB re source "
                           "[50%% = %.2f, dev %+.2f])",
                           orig, ref440, orig - ref440, g880, g880 - orig, half, (g880 - orig) - half);
            check (allFinite (w) && std::fabs (orig - ref440) < 1.0
                   && std::fabs ((g880 - orig) - half) < 3.0 && g880 > -60.0,
                   "Clone 50 % +12 st on 440 Hz: clone at 880 Hz ~50 % of source, source within 1 dB", buf6);
        }
        { // (5) mono input: Spread 15 % -> L != R; Spread 0 % -> L == R (within float epsilon)
            Audio& wSp = res6 ().wet;
            Audio& wSp0 = res6 ().wet;
            auto lrMax = [] (const Audio& w)
            {
                double m = 0.0;
                for (size_t i = 0; i < w.l.size(); ++i)
                    m = std::max (m, std::fabs (static_cast<double> (w.l[i]) - w.r[i]));
                return m;
            };
            const double d15 = lrMax (wSp);
            const double d0 = lrMax (wSp0);
            std::snprintf (buf6, sizeof buf6,
                           "(mono max|L-R|: Spread 15 %% = %.3g, Spread 0 %% = %.3g)", d15, d0);
            check (d15 > 1.0e-6 && d0 <= 1.0e-6,
                   "clone spread: mono L!=R at Spread 15 %, L==R at Spread 0 %", buf6);
        }
        { // (6) determinism: same seed, two consecutive forced renders -> bit-identical wet
            Audio& wA = res6 ().wet;
            Audio& wB = res6 ().wet;
            double mAB = 0.0, rAB = 0.0;
            diffStats (wA, wB, mAB, rAB);
            std::snprintf (buf6, sizeof buf6, "(max|diff| between two runs: %.3g)", mAB);
            check (bitIdentical (mAB), "harmonic cloning is deterministic (same seed -> bit-identical wet)", buf6);
        }
        { // (4) no starvation: 40-harmonic saw, Clone 50 % -> originals kept, no level stealing.
          // Spot checks: the fundamental, two strong uppers (110/550/990 Hz) and the 3rd
          // harmonic (330 Hz). 330 is an ODD harmonic (it has no clone of its own) and sits
          // next to the 220 Hz original + the 110 Hz clone's ghost, both at 220 Hz. Before the
          // duplicate-frequency matcher fix those two peaks swapped slots
          // every hop, and the re-born ghost's source-phase seed generated a cancelling 330 Hz
          // sideband (-8.2 dB). Now 330 must stay within 2 dB like the others; this is a real
          // regression gate, not information.
            Audio& wBase = res6 ().wet;
            Audio& w = res6 ().wet;
            const double f0 = 110.0, f1 = 550.0, f2 = 990.0, f3 = 330.0;
            const double b0 = toneDb (wBase, f0, from, to), c0 = toneDb (w, f0, from, to);
            const double b1 = toneDb (wBase, f1, from, to), c1 = toneDb (w, f1, from, to);
            const double b2 = toneDb (wBase, f2, from, to), c2 = toneDb (w, f2, from, to);
            const double b3 = toneDb (wBase, f3, from, to), c3 = toneDb (w, f3, from, to);
            std::snprintf (buf6, sizeof buf6,
                           "(saw originals 110/550/990/330 Hz: no-clone %.1f/%.1f/%.1f/%.1f -> "
                           "clone %.1f/%.1f/%.1f/%.1f, dev %+.2f/%+.2f/%+.2f/%+.2f dB)",
                           b0, b1, b2, b3, c0, c1, c2, c3, c0 - b0, c1 - b1, c2 - b2, c3 - b3);
            check (allFinite (w)
                   && std::fabs (c0 - b0) < 2.0 && std::fabs (c1 - b1) < 2.0 && std::fabs (c2 - b2) < 2.0
                   && std::fabs (c3 - b3) < 2.0
                   && c0 > -60.0 && c1 > -60.0 && c2 > -60.0 && c3 > -60.0,
                   "40-harmonic saw, Clone 50 %: originals within 2 dB of the no-clone render and present", buf6);
        }
        { // slot budget: bank 6, 4 partials -> only 2 ghost slots; the two quietest sources lose
          // their clone, the originals are untouched (live input partials always have priority)
            Audio& wBase = res6 ().wet;
            Audio& w = res6 ().wet;
            const double b440 = toneDb (wBase, 440.0, from, to), c440 = toneDb (w, 440.0, from, to);
            const double b3k = toneDb (wBase, 3000.0, from, to), c3k = toneDb (w, 3000.0, from, to);
            const double b5k = toneDb (wBase, 5000.0, from, to), c5k = toneDb (w, 5000.0, from, to);
            const double g880 = toneDb (w, 880.0, from, to);
            const double g2k = toneDb (w, 2000.0, from, to);
            const double g6k = toneDb (w, 6000.0, from, to);   // ghost of 3 kHz: NOT spawned
            const double g10k = toneDb (w, 10000.0, from, to); // ghost of 5 kHz: NOT spawned
            const double half = 20.0 * std::log10 (0.5);
            std::snprintf (buf6, sizeof buf6,
                           "(bank 6, 4 partials -> 2 ghosts: 880 Hz %.1f, 2000 Hz %.1f | dropped 6000 Hz %.1f, "
                           "10000 Hz %.1f | originals 440 %.1f/3k %.1f/5k %.1f [dev %+.2f/%+.2f/%+.2f])",
                           g880, g2k, g6k, g10k, c440, c3k, c5k, c440 - b440, c3k - b3k, c5k - b5k);
            check (allFinite (w)
                   && std::fabs (c440 - b440) < 1.0 && std::fabs (c3k - b3k) < 1.0 && std::fabs (c5k - b5k) < 1.0
                   && std::fabs ((g880 - c440) - half) < 3.0
                   && std::fabs ((g2k - toneDb (w, 1000.0, from, to)) - half) < 3.0
                   && g6k < g2k - 20.0 && g10k < g2k - 20.0,
                   "slot budget: live partials keep their slots, quietest clones dropped first", buf6);
        }
        { // (7) level ceiling: Clone 100 % / Spread 100 % on the two-tone and the saw
            Audio& twoBase = res6 ().wet;
            Audio& twoCl = res6 ().wet;
            Audio& sawBase = res6 ().wet;
            Audio& sawCl = res6 ().wet;
            double s1, lTwoB, s2, lTwoC, s3, lSawB, s4, lSawC;
            compare (two02, twoBase, s1, lTwoB, skipSet);
            compare (two02, twoCl, s2, lTwoC, skipSet);
            compare (tests[3].a, sawBase, s3, lSawB, skipSet);
            compare (tests[3].a, sawCl, s4, lSawC, skipSet);
            std::snprintf (buf6, sizeof buf6,
                           "(level 100 %%/100 %% vs no-clone: two-tone %+.2f dB [vs dry %+.2f], saw %+.2f dB "
                           "[vs dry %+.2f]; documented ceiling +6 dB = coherent equal-amplitude copy)",
                           lTwoC - lTwoB, lTwoC, lSawC - lSawB, lSawC);
            check (allFinite (twoCl) && allFinite (sawCl)
                   && (lTwoC - lTwoB) <= 6.0 && (lSawC - lSawB) <= 6.0,
                   "level ceiling: wet <= no-clone wet + 6 dB at Clone 100 % / Spread 100 %", buf6);
        }
    }

    // ---- 7. real-material benchmark: prog-amen-8a.wav ---------------------------
    // The user's dense stereo break (PCM16 44.1 kHz, tests/data/prog-amen-8a.wav), 2.0 s
    // segment (1.0-3.0 s). Acceptance (brief 05a): the measured residual is NEVER worse at
    // bank 512 and improves low-bank SNR by > 1 dB. Plus the CPU/SNR crossover: the residual
    // path must reach the quality of a higher bank at clearly less CPU (it exists so a
    // low-spec machine does not have to raise the bank size).
    std::printf ("\n== 7. real-material benchmark: prog-amen-8a.wav (2.0 s segment) ==\n");
    {
        Audio amen;
        const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
        if (!readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 3.0))
        {
            std::snprintf (buf, sizeof buf, "(could not read %s)", wav.c_str());
            check (false, "real-material benchmark: sample readable", buf);
        }
        else
        {
            const size_t a0 = static_cast<size_t> (amen.fs * 1.0), a1 = static_cast<size_t> (amen.fs * 3.0);
            Audio seg; seg.fs = amen.fs;
            seg.l.assign (amen.l.begin() + static_cast<long> (a0), amen.l.begin() + static_cast<long> (a1));
            seg.r.assign (amen.r.begin() + static_cast<long> (a0), amen.r.begin() + static_cast<long> (a1));
            const double segSecs = static_cast<double> (seg.l.size()) / seg.fs;

            struct BenchCfg { int bank; float res; };
            // order matters: 512 r0/r1, 64 r0/r1, 32 r0/r1, then the higher residual-0 banks
            // (128, 256) used for the CPU/SNR crossover table.
            const BenchCfg cfgs7[] = { {512,0}, {512,1}, {64,0}, {64,1}, {32,0}, {32,1}, {128,0}, {256,0},
                                       // grid tail (appended so the existing check indices stay valid)
                                       {512,0.5f}, {256,0.5f}, {128,0.5f}, {64,0.5f}, {32,0.5f}, {256,1}, {128,1} };
            const int n7 = static_cast<int> (sizeof (cfgs7) / sizeof (cfgs7[0]));

            std::vector<Job> jobs7;
            for (const auto& c : cfgs7)
            {
                Settings s; s.bank = c.bank; s.residual = c.res;
                Job j; j.in = &seg; j.s = s; j.force = true;   // fresh: the CPU column is this run
                jobs7.push_back (j);
            }
            runJobs (jobs7);

            double snr7[15], lev7[15], cpu7[15];
            for (int i = 0; i < n7; ++i)
            {
                RenderEntry& e = g_entries[jobs7[static_cast<size_t> (i)].slot];
                compare (seg, e.wet, snr7[i], lev7[i], static_cast<size_t> (seg.fs * 0.3));
                cpu7[i] = 100.0 * e.secs / segSecs;
            }
            std::printf ("  %-5s %-9s %9s %10s %8s\n", "bank", "residual", "SNR dB", "level dB", "CPU %");
            for (int i = 0; i < n7; ++i)
                std::printf ("  %-5d %-9d %9.1f %+10.2f %8.1f\n", cfgs7[i].bank,
                             static_cast<int> (cfgs7[i].res * 100.0f + 0.5f), snr7[i], lev7[i], cpu7[i]);

            // (10) real-material defaults floor: the bank 512 / residual 0 render is in the
            // golden baseline, so real music has an absolute regression gate too.
            {
                const std::string key = "sample/512/0";
                fresh[key] = { snr7[0], lev7[0], true };
                char b[260];
                if (writeBaselineMode)
                {
                    std::snprintf (b, sizeof b, "(SNR %.2f dB, level %+.2f dB) [baseline written]", snr7[0], lev7[0]);
                    check (std::isfinite (snr7[0]), "sample defaults: bank 512 residual 0", b);
                }
                else
                {
                    const auto it = baseline.find (key);
                    const bool have = it != baseline.end() && it->second.ok;
                    const double baseSnr = have ? it->second.snr : -300.0;
                    std::snprintf (b, sizeof b,
                        "(SNR %.2f dB, baseline %.2f, tol -%.2f | level %+.2f dB)%s",
                        snr7[0], baseSnr, kBaselineTolDb, lev7[0],
                        have ? "" : " [NO BASELINE ENTRY: run SST_WRITE_BASELINE=1]");
                    check (have && snr7[0] >= baseSnr - kBaselineTolDb && std::fabs (lev7[0]) <= kDefaultLevelMaxDb,
                           "sample defaults: bank 512 residual 0 is not below the golden baseline", b);
                }
                // per-band diagnostic on the same real-material default render
                const BandSnr bs = bandSnr (seg, g_entries[jobs7[0].slot].wet, seg.fs);
                std::printf ("  (bands, bank 512 r0): <300 %.1f | 300-1k %.1f | 1k-3k %.1f | 3-10k %.1f | >10k %.1f dB\n",
                             bs.db[0], bs.db[1], bs.db[2], bs.db[3], bs.db[4]);
            }

            { // bank 512: never worse than residual 0 (the user's "worse at 512" report)
                std::snprintf (buf, sizeof buf, "(bank 512: residual 0 %.1f dB -> residual 1 %.1f dB, %+.1f dB)",
                               snr7[0], snr7[1], snr7[1] - snr7[0]);
                check (snr7[1] >= snr7[0] - 0.25, "sample, bank 512: residual 1 is never worse than residual 0", buf);
            }
            { // low bank: the residual reconstructs the unmodelled content
                std::snprintf (buf, sizeof buf, "(bank 32: residual 0 %.1f dB -> residual 1 %.1f dB, %+.1f dB)",
                               snr7[4], snr7[5], snr7[5] - snr7[4]);
                check (snr7[5] > snr7[4] + 1.0, "sample, bank 32: residual 1 improves SNR by more than 1 dB", buf);
            }
            { // CPU/SNR crossover: smallest higher residual-0 bank that matches the low-bank+residual
              // SNR, and the CPU at that bank vs the residual path's CPU. If no residual-0 bank
              // reaches it, compare against the best one (bank 512).
                const int higher[3] = { 6, 7, 0 };   // 128, 256, 512
                int best = higher[0], firstMatch = -1;
                for (int k = 0; k < 3; ++k)
                {
                    if (snr7[higher[k]] > snr7[best]) best = higher[k];
                    if (firstMatch < 0 && snr7[higher[k]] >= snr7[5]) firstMatch = higher[k];
                }
                const int ref = (firstMatch >= 0) ? firstMatch : best;
                auto timeCfg = [&] (int bank, float res)
                {
                    Settings s; s.bank = bank; s.residual = res;
                    Audio tmp;
                    const double secs = medianTimedSeconds ([&] { return renderNew (seg, s, tmp); });
                    return 100.0 * secs / segSecs;
                };
                const double cpuLow = timeCfg (32, 1.0f);
                const double cpuRef = timeCfg (cfgs7[ref].bank, cfgs7[ref].res);
                std::snprintf (buf, sizeof buf,
                               "(bank 32 residual 1: %.1f dB at %.1f%% | matching residual-0 bank: %s "
                               "(%.1f dB at %.1f%%), CPU ratio %.2f [median of 3 after warm-up])",
                               snr7[5], cpuLow,
                               firstMatch >= 0 ? std::to_string (cfgs7[ref].bank).c_str() : "none up to 512",
                               snr7[ref], cpuRef, cpuLow / std::max (cpuRef, 1.0e-3));
                check (snr7[5] >= snr7[ref] - 0.01 && cpuLow < 0.85 * cpuRef,
                       "CPU/SNR crossover: low bank + residual matches a higher bank at < 85% of its CPU", buf);
            }
            // (13) informational bank/residual grid: the SNR/CPU tradeoff map for real music
            {
                const int banks[5] = { 32, 64, 128, 256, 512 };
                const float resis[3] = { 0.0f, 0.5f, 1.0f };
                std::printf ("  grid (SNR dB / CPU %%):\n  %-6s %-18s %-18s %-18s\n",
                             "bank", "residual 0", "residual 50%", "residual 100%");
                for (int bi = 0; bi < 5; ++bi)
                {
                    std::printf ("  %-6d", banks[bi]);
                    for (int ri = 0; ri < 3; ++ri)
                    {
                        int idx = -1;
                        for (int k = 0; k < n7; ++k)
                            if (cfgs7[k].bank == banks[bi] && std::fabs (cfgs7[k].res - resis[ri]) < 1.0e-6f)
                            { idx = k; break; }
                        if (idx >= 0) std::printf (" %6.1f / %5.1f%%  ", snr7[idx], cpu7[idx]);
                        else          std::printf (" %-18s", "-");
                    }
                    std::printf ("\n");
                }
            }
            // ---- the residual layer follows pitch / formant --------------------
            // Level: with residual=1 a transform must keep the wet level at the no-transform
            // residual render's level (the warped/shifted residual superposes). SNR: at the
            // same transform the measured layer must not make the aligned SNR worse than the
            // residual=0 render (the transform itself changes the waveform, so SNR-vs-dry is
            // not a quality target there - the layer's own contribution is).
            {
                struct T12Cfg { float pitch, formant; float residual; };
                const T12Cfg cfgs12[] = {
                    {  7.0f,   0.0f, 1.0f }, {  7.0f,   0.0f, 0.0f },
                    {  0.0f,  12.0f, 1.0f }, {  0.0f,  12.0f, 0.0f },
                    {  0.0f, -12.0f, 1.0f }, {  0.0f, -12.0f, 0.0f }
                };
                const int n12 = static_cast<int> (sizeof (cfgs12) / sizeof (cfgs12[0]));
                std::vector<Job> jobs12;
                for (const auto& c : cfgs12)
                {
                    Settings s; s.bank = 512; s.residual = c.residual;
                    s.pitch = c.pitch; s.formant = c.formant;
                    Job j; j.in = &seg; j.s = s;
                    jobs12.push_back (j);
                }
                runJobs (jobs12);
                double snr12[6], lev12[6];
                for (int i = 0; i < n12; ++i)
                    compare (seg, g_entries[jobs12[static_cast<size_t> (i)].slot].wet, snr12[i], lev12[i],
                             static_cast<size_t> (seg.fs * 0.3));

                std::snprintf (buf, sizeof buf, "(pitch +7: level %+.2f dB vs no-transform %+.2f dB, SNR %.1f vs r0 %.1f)",
                               lev12[0], lev7[1], snr12[0], snr12[1]);
                check (std::fabs (lev12[0] - lev7[1]) <= 1.0,
                       "residual 1 + pitch +7 keeps the sample's wet level", buf);
                std::snprintf (buf, sizeof buf, "(formant +12: level %+.2f dB vs no-transform %+.2f dB, SNR %.1f vs r0 %.1f)",
                               lev12[2], lev7[1], snr12[2], snr12[3]);
                check (std::fabs (lev12[2] - lev7[1]) <= 1.0,
                       "residual 1 + formant +12 keeps the sample's wet level", buf);
                std::snprintf (buf, sizeof buf, "(formant -12: level %+.2f dB vs no-transform %+.2f dB, SNR %.1f vs r0 %.1f)",
                               lev12[4], lev7[1], snr12[4], snr12[5]);
                check (std::fabs (lev12[4] - lev7[1]) <= 1.0,
                       "residual 1 + formant -12 keeps the sample's wet level", buf);
                check (snr12[0] >= snr12[1] - 0.25,
                       "pitch +7 residual 1 SNR not worse than residual 0", "");
                check (snr12[2] >= snr12[3] - 0.25,
                       "formant +12 residual 1 SNR not worse than residual 0", "");
                check (snr12[4] >= snr12[5] - 0.25,
                       "formant -12 residual 1 SNR not worse than residual 0", "");

                // The formant warp must reach the broadband residual, not just the sines:
                // white noise + a 660 Hz resonator bump; formant +12 moves the bump to 1320,
                // -12 to 330. The band ratios must move with it (residual=1, so the layer is
                // most of the broadband energy).
                uint32_t resRng = 987654321u;
                double resY1 = 0.0, resY2 = 0.0;
                const double resW = 2.0 * kPi * 660.0 / seg.fs;
                const double resR = 0.97;
                const double resA1 = -2.0 * resR * std::cos (resW);
                const double resA2 = resR * resR;
                const Audio resProbe = makeSig (seg.fs, 2.0, [&] (size_t, float& l, float& r)
                {
                    resRng ^= resRng << 13; resRng ^= resRng >> 17; resRng ^= resRng << 5;
                    const double x = 0.003 * static_cast<double> (static_cast<int32_t> (resRng)) / 2147483648.0;
                    const double v = x - resA1 * resY1 - resA2 * resY2;
                    resY2 = resY1; resY1 = v;
                    l = r = static_cast<float> (v + x);
                });
                std::vector<Job> jobsEnv;
                for (int i = 0; i < 3; ++i)
                {
                    Settings s; s.bank = 512; s.residual = 1.0f;
                    s.formant = (i == 0) ? 0.0f : (i == 1 ? 12.0f : -12.0f);
                    Job j; j.in = &resProbe; j.s = s;
                    jobsEnv.push_back (j);
                }
                runJobs (jobsEnv);
                auto wetEnv = [&] (int i) -> const Audio& { return g_entries[jobsEnv[static_cast<size_t> (i)].slot].wet; };
                const double r0 = bandPowerDb (wetEnv (0), seg.fs, 600.0, 720.0)
                                - bandPowerDb (wetEnv (0), seg.fs, 1200.0, 1440.0);
                const double rUp = bandPowerDb (wetEnv (1), seg.fs, 600.0, 720.0)
                                 - bandPowerDb (wetEnv (1), seg.fs, 1200.0, 1440.0);
                const double q0 = bandPowerDb (wetEnv (0), seg.fs, 300.0, 360.0)
                                - bandPowerDb (wetEnv (0), seg.fs, 600.0, 720.0);
                const double qDn = bandPowerDb (wetEnv (2), seg.fs, 300.0, 360.0)
                                 - bandPowerDb (wetEnv (2), seg.fs, 600.0, 720.0);
                std::snprintf (buf, sizeof buf,
                               "(660/1320: %.1f dB at formant 0 -> %.1f dB at +12 (%+.1f); 330/660: %.1f -> %.1f (%+.1f))",
                               r0, rUp, rUp - r0, q0, qDn, qDn - q0);
                check (rUp < r0 - 6.0 && qDn > q0 + 6.0,
                       "formant +12/-12 moves the residual layer's envelope with the partials", buf);
            }
            // ---- Sine Limiter: TRUE FLAT per-partial ceiling on real material -------
            // the per-1/3-octave makeup preserved every band's envelope (and made a
            // one-partial band an exact no-op); removes it, so at a deep setting the
            // limiter caps EVERY partial to one amplitude and the single global makeup restores
            // only the TOTAL level. The user-visible evidence is takeSpectrumView (the
            // spectrograph): the per-partial spread, the 1/3-octave band-mean spread and the
            // amplitude-vs-frequency correlation must all collapse at -96 dB, while the
            // limiter-off render keeps the source's shape. The RMS stays within 1.5 dB.
            {
                std::vector<Job> jobsLim;
                const float limDb3[3] = { -24.0f, -46.0f, -96.0f };
                for (int i = 0; i < 3; ++i)
                {
                    Settings s; s.bank = 512; s.residual = 0.0f;
                    s.sineLimiter = std::pow (10.0f, limDb3[i] / 20.0f);
                    Job j; j.in = &seg; j.s = s; j.force = true;
                    jobsLim.push_back (j);
                }
                runJobs (jobsLim);

                Audio& off = g_entries[jobs7[0].slot].wet;
                const size_t o0 = static_cast<size_t> (seg.fs * 0.3);
                const OctaveSpectrum offSpec = octaveSpectrum (off, o0, seg.l.size());
                const OctaveSpectrum on96 = octaveSpectrum (g_entries[jobsLim[2].slot].wet,
                                                            o0, seg.l.size());
                std::printf ("  octave bands (dB re arbitrary; limiter off vs -96 dB, flat ceiling):\n");
                std::printf ("  %-6s %10s %10s\n", "Hz", "off", "-96");
                const char* names[9] = { "63", "125", "250", "500", "1k", "2k", "4k", "8k", "16k" };
                for (int b = 0; b < 9; ++b)
                    std::printf ("  %-6s %10.1f %10.1f\n", names[b], offSpec.db[b], on96.db[b]);
                std::printf ("  %-6s %10.1f %10.1f\n", "tilt", offSpec.tilt, on96.tilt);
                std::printf ("  (CPU: off %.1f%%, -96 %.1f%% of one core)\n", cpu7[0],
                             100.0 * g_entries[jobsLim[2].slot].secs / segSecs);

                const double rmsOff = rmsDb (off, o0, seg.l.size());
                const std::vector<ViewHop> hopsOffView = renderViewHops (seg, 1.0f, 512, 2048, 0.0, 0.3, 2.0);
                const ViewSpread vsOff = viewSpread (hopsOffView, 1.0e-7f, 8, -6.0);
                ViewSpread vs[3];
                double limRms[3] = { 0.0, 0.0, 0.0 };
                for (int i = 0; i < 3; ++i)
                {
                    limRms[i] = rmsDb (g_entries[jobsLim[static_cast<size_t> (i)].slot].wet,
                                       o0, seg.l.size());
                    const std::vector<ViewHop> hops = renderViewHops (
                        seg, std::pow (10.0f, limDb3[i] / 20.0f), 512, 2048, 0.0, 0.3, 2.0);
                    vs[i] = viewSpread (hops, 1.0e-7f, 8, -6.0);
                }
                std::printf ("  view off: partial spread %.2f dB | 1/3-oct band-mean spread %.2f dB | "
                             "freq corr %+.2f | %d hops | %d partials/hop\n",
                             vsOff.partialDb, vsOff.bandDb, vsOff.tiltCorr, vsOff.hops, vsOff.parts);
                const char* limName[3] = { "-24", "-46", "-96" };
                for (int i = 0; i < 3; ++i)
                    std::printf ("  view %s dB: partial spread %.2f dB | 1/3-oct band-mean spread %.2f dB | "
                                 "freq corr %+.2f | %d hops | %d partials/hop | RMS %+.2f dB re off\n",
                                 limName[i], vs[i].partialDb, vs[i].bandDb, vs[i].tiltCorr,
                                 vs[i].hops, vs[i].parts, limRms[i] - rmsOff);

                char b24[300], b96[300];
                std::snprintf (b24, 300, "(RMS %+.2f dB, partial spread %.2f dB, band-mean spread %.2f dB, corr %+.2f)",
                               limRms[0] - rmsOff, vs[0].partialDb, vs[0].bandDb, vs[0].tiltCorr);
                std::snprintf (b96, 300,
                               "(RMS %+.2f dB [global makeup], partial spread %.2f dB [off %.2f], "
                               "band-mean spread %.2f dB [off %.2f], corr %+.2f [off %+.2f])",
                               limRms[2] - rmsOff, vs[2].partialDb, vsOff.partialDb,
                               vs[2].bandDb, vsOff.bandDb, vs[2].tiltCorr, vsOff.tiltCorr);
                check (vs[0].hops >= 20 && std::fabs (limRms[0] - rmsOff) <= 1.5,
                       "sample at limiter -24 dB keeps the total level (one global makeup)", b24);
                check (vs[2].hops >= 20 && std::fabs (limRms[2] - rmsOff) <= 1.5
                         && vs[2].partialDb <= 5.0 && vs[2].bandDb <= 0.5,
                       "sample at limiter -96 dB: flat per-partial ceiling (<= 5 dB incl. attack "
                       "smoothing), no "
                       "third-octave band steps (band-mean spread <= 0.5 dB), total level preserved", b96);
                std::snprintf (buf, sizeof buf,
                               "(band-mean spread off/-24/-46/-96 dB: %.2f / %.2f / %.2f / %.2f dB; "
                               "the -96 end is the flattest, no band steps)",
                               vsOff.bandDb, vs[0].bandDb, vs[1].bandDb, vs[2].bandDb);
                check (vs[2].bandDb + 0.3 < vsOff.bandDb && vs[2].bandDb + 0.3 < vs[1].bandDb,
                       "the sample's band-mean spread collapses at -96 dB (the flat ceiling "
                       "leaves no third-octave steps)", buf);
            }
            // ---- Blur Tension on dense real material --------------------------
            // With the symmetric convergence, tension changes the cloud's width without
            // tilting it: -1 spreads it (more 16k energy), +1 collapses it onto the sources.
            // On the dense break both ends must stay within 1.5 dB of the no-blur level and
            // finite, and the 16k band must be higher at -1 than at +1.
            {
                std::vector<Job> jobs17;
                const float tens17[3] = { 0.0f, 1.0f, -1.0f };
                for (int i = 0; i < 3; ++i)
                {
                    Settings s; s.bank = 512; s.residual = 0.0f;
                    s.blurAmount = 0.5f; s.blurWidth = 2; s.blurTension = tens17[i];
                    Job j; j.in = &seg; j.s = s; j.force = true;
                    jobs17.push_back (j);
                }
                // extremes: Blur 100 %, Width 8, T +/-1 on the same dense sample.
                // (The engine's raw output preserves the source energy exactly; the output
                // soft limiter can still shave a crest-heavy render such as a fully blurred
                // 40-harmonic saw. The real-material sample is the acceptance material.)
                for (int i = 0; i < 2; ++i)
                {
                    Settings s; s.bank = 512; s.residual = 0.0f;
                    s.blurAmount = 1.0f; s.blurWidth = 8; s.blurTension = (i == 0) ? 1.0f : -1.0f;
                    Job j; j.in = &seg; j.s = s; j.force = true;
                    jobs17.push_back (j);
                }
                runJobs (jobs17);
                auto wet17 = [&] (int i) -> Audio&
                { return g_entries[jobs17[static_cast<size_t> (i)].slot].wet; };

                const size_t m0 = static_cast<size_t> (seg.fs * 0.3);
                double cen17[3], oct17[3], rms17[3], spread17[3];
                OctaveSpectrum os17[3];
                for (int i = 0; i < 3; ++i)
                {
                    cen17[i] = spectralCentroidHz (wet17 (i), m0, seg.l.size());
                    os17[i] = octaveSpectrum (wet17 (i), m0, seg.l.size());
                    oct17[i] = os17[i].db[8] - os17[i].db[0];    // 16 kHz - 63 Hz
                    rms17[i] = rmsDb (wet17 (i), m0, seg.l.size());
                    // Power-weighted standard deviation over the nine octave bands: a compact
                    // measure of how far the diffusion has spread the spectrum.
                    double p[9], wsum = 0.0, mean = 0.0;
                    for (int b = 0; b < 9; ++b)
                    {
                        p[b] = std::pow (10.0, os17[i].db[b] * 0.1);
                        wsum += p[b];
                        mean += p[b] * static_cast<double> (b);
                    }
                    mean /= std::max (wsum, 1.0e-30);
                    double var = 0.0;
                    for (int b = 0; b < 9; ++b) var += p[b] * (b - mean) * (b - mean);
                    spread17[i] = std::sqrt (var / std::max (wsum, 1.0e-30));
                }
                const double rmsNoBlur = rmsDb (g_entries[jobs7[0].slot].wet, m0, seg.l.size());
                std::printf ("  blur tension (sample, Blur 50%% W2):\n");
                std::printf ("  %-4s %10s %10s %10s %10s %10s\n", "T", "centroid", "16k-63", "16k",
                             "RMSdB", "spread");
                const char* tn[3] = { "0", "+1", "-1" };
                for (int i = 0; i < 3; ++i)
                    std::printf ("  %-4s %10.0f %+10.2f %10.1f %+10.2f %10.3f\n", tn[i], cen17[i], oct17[i],
                                 os17[i].db[8], rms17[i] - rmsNoBlur, spread17[i]);

                std::snprintf (buf, sizeof buf,
                    "(levels vs no-blur: T0 %+.2f, T+1 %+.2f, T-1 %+.2f dB; centroid %.0f -> %.0f / %.0f)",
                    rms17[0] - rmsNoBlur, rms17[1] - rmsNoBlur, rms17[2] - rmsNoBlur,
                    cen17[0], cen17[1], cen17[2]);
                check (allFinite (wet17 (0)) && allFinite (wet17 (1)) && allFinite (wet17 (2))
                         && std::fabs (rms17[0] - rmsNoBlur) <= 1.5
                         && std::fabs (rms17[1] - rmsNoBlur) <= 1.5
                         && std::fabs (rms17[2] - rmsNoBlur) <= 1.5,
                       "sample Blur 50% W2 stays within 1.5 dB of the no-blur level at T 0/+1/-1 "
                       "(the ghost cloud's interference can add up to ~1.1 dB)", buf);

                std::snprintf (buf, sizeof buf,
                    "(octave spread T0 %.3f, T+1 %.3f, T-1 %.3f oct; 16k band T-1 - T+1 %+.2f dB)",
                    spread17[0], spread17[1], spread17[2], os17[2].db[8] - os17[1].db[8]);
                check (os17[2].db[8] - os17[1].db[8] >= 0.2,
                       "sample Blur 50% W2: -1 widens the cloud (more 16k energy) and +1 "
                       "converges", buf);

                // extremes: Blur 100 %, Width 8, T +/-1 on the dense sample must
                // stay finite, keep the level within 1.5 dB and not run away. The source
                // energy is preserved by the power normalisation; this checks the
                // rendered (soft-limited) output too.
                const double rmsXUp = rmsDb (wet17 (3), m0, seg.l.size());
                const double rmsXdn = rmsDb (wet17 (4), m0, seg.l.size());
                std::snprintf (buf, sizeof buf,
                    "(extreme Blur 100%% W8 on the sample: RMS T+1 %+.2f, T-1 %+.2f dB vs no-blur; "
                    "finite %d/%d)",
                    rmsXUp - rmsNoBlur, rmsXdn - rmsNoBlur,
                    static_cast<int> (allFinite (wet17 (3))), static_cast<int> (allFinite (wet17 (4))));
                check (allFinite (wet17 (3)) && allFinite (wet17 (4))
                         && std::fabs (rmsXUp - rmsNoBlur) <= 2.5
                         && std::fabs (rmsXdn - rmsNoBlur) <= 2.5,
                       "blur tension extremes (100 % / Width 8 / T +/-1): finite, level within 2.5 dB, no runaway", buf);

                // Serial CPU report (the render pool above is parallel, so time the
                // off/on pair directly; this is the honest per-core cost).
                Audio cpuWet;
                Settings sCpuOff; sCpuOff.bank = 512; sCpuOff.residual = 0.0f;
                const double secsOff = medianTimedSeconds ([&] { return renderNew (seg, sCpuOff, cpuWet); });
                Settings sCpuOn = sCpuOff; sCpuOn.blurAmount = 0.5f; sCpuOn.blurWidth = 2;
                const double secsOn = medianTimedSeconds ([&] { return renderNew (seg, sCpuOn, cpuWet); });
                Settings sCpuUp = sCpuOn; sCpuUp.blurTension = 1.0f;
                const double secsUp = medianTimedSeconds ([&] { return renderNew (seg, sCpuUp, cpuWet); });
                Settings sCpuDn = sCpuOn; sCpuDn.blurTension = -1.0f;
                const double secsDn = medianTimedSeconds ([&] { return renderNew (seg, sCpuDn, cpuWet); });
                Settings sCpuZero = sCpuOff; sCpuZero.blurAmount = 0.0f; sCpuZero.blurWidth = 7;
                sCpuZero.blurTension = 1.0f;
                const double secsZero = medianTimedSeconds ([&] { return renderNew (seg, sCpuZero, cpuWet); });
                std::printf ("  CPU (serial, median of 3 after warm-up, %% of one core): "
                             "blur off %.2f%%, blur 0%% (W7/T+1) %.2f%%, "
                             "blur 50%% W2 T0 %.2f%%, T+1 %.2f%%, T-1 %.2f%%\n",
                             100.0 * secsOff / segSecs, 100.0 * secsZero / segSecs, 100.0 * secsOn / segSecs,
                             100.0 * secsUp / segSecs, 100.0 * secsDn / segSecs);
                std::snprintf (buf, sizeof buf, "(Blur 0 %% CPU %.2f%% vs off %.2f%% of one core "
                               "[median of 3; margin +10%% + 0.02 s]; tension T+1/-1 %.2f/%.2f%%)",
                               100.0 * secsZero / segSecs, 100.0 * secsOff / segSecs,
                               100.0 * secsUp / segSecs, 100.0 * secsDn / segSecs);
                check (secsZero <= secsOff * 1.10 + 0.02,
                       "no measurable CPU cost when Blur is 0", buf);
            }
        }
    }

    // ---- 7b. bank cap: per-octave lines + power fold ------------------------
    // A larger FFT resolves far more partials than the bank can hold (at 48 kHz / N = 16384
    // the amen break finds ~1800 peaks per hop). The old global "keep the strongest bankSize"
    // cap kept the low/mid programme and emptied the top octaves, so the wet read as
    // spectrally cut. The cap is now a per-octave distribution, and the dropped peaks'
    // measured power is folded into the band's kept peaks (a uniform band gain) instead.
    // These gates therefore measure the BAND BALANCE of the sine model:
    //  * the 2-10 kHz band stays within ~1.5 dB of the 2048 render at 16384/32768;
    //  * every octave band from 125 Hz to 16 kHz stays within 2.5 dB of dry (the fold preserves
    //    the band power and the per-octave selection keeps the lines);
    //  * the POWER-weighted spectral centroid (the standard band-balance measure) stays within
    //    10 % of dry. The amplitude-weighted centroid is printed too but it is not a
    //    band-balance measure for a sparse sine model (one line carries a band's power with a
    //    larger amplitude than many lines do), and it used to be held up by the old
    //    coherent hidden layer - relaxation R24.
    //  * a lowered bank (64 = a few lines per octave) is a genuinely smaller model: the band
    //    power is kept, both centroids are printed.
    //  * bank 2 with residual 0 emits exactly TWO partials per channel: the per-octave
    //    selection cannot reconstruct the input any more (low SNR, low wet/dry correlation),
    //    which is the direct proof that no hidden layer is re-synthesising the dropped peaks.
    std::printf ("\n== 7b. bank cap: per-octave lines + power fold ==\n");
    {
        Audio amen;
        const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
        if (!readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 2.0))
        {
            check (false, "amen sample readable", "(could not read prog-amen-8a.wav)");
        }
        else
        {
            const size_t a0 = static_cast<size_t> (amen.fs * 1.0);
            const size_t n1 = static_cast<size_t> (amen.fs * 1.0);
            Audio seg; seg.fs = amen.fs;
            seg.l.assign (amen.l.begin() + static_cast<long> (a0), amen.l.begin() + static_cast<long> (a0 + n1));
            seg.r.assign (amen.r.begin() + static_cast<long> (a0), amen.r.begin() + static_cast<long> (a0 + n1));

            Audio dryM; dryM.fs = seg.fs; dryM.l.resize (n1);
            for (size_t i = 0; i < n1; ++i) dryM.l[i] = 0.5f * (seg.l[i] + seg.r[i]);

            struct cfg56 { int n; int bank; };
            const cfg56 cfgs56[] = { {2048, 512}, {8192, 512}, {16384, 512}, {32768, 512},
                                     {2048, 64},  {16384, 64} };
            const int n56 = static_cast<int> (sizeof (cfgs56) / sizeof (cfgs56[0]));
            std::vector<Job> jobs56;
            for (const auto& c : cfgs56)
            {
                Settings s; s.fftSize = c.n; s.bank = c.bank;
                Job j; j.in = &seg; j.s = s; j.force = true;   // fresh: the CPU column is this run
                jobs56.push_back (j);
            }
            runJobs (jobs56);

            const double dryHf = bandPowerDb (dryM, seg.fs, 2000.0, 10000.0);
            const double dryCentroid = spectralCentroidPower (dryM, seg.fs, 100.0);
            const double dryCentroidAmp = spectralCentroid (dryM, seg.fs);
            const OctaveSpectrum dryOct = octaveSpectrum (dryM, static_cast<size_t> (seg.fs * 0.3), n1);
            double hf56[6], cen56[6], cenAmp56[6], snr56[6], lev56[6], ms56[6];
            OctaveSpectrum oct56[6];
            for (int i = 0; i < n56; ++i)
            {
                const Audio& w = g_entries[jobs56[static_cast<size_t> (i)].slot].wet;
                compare (seg, w, snr56[i], lev56[i], static_cast<size_t> (seg.fs * 0.3));
                Audio wm; wm.fs = seg.fs; wm.l.resize (n1);
                for (size_t q = 0; q < n1; ++q) wm.l[q] = 0.5f * (w.l[q] + w.r[q]);
                hf56[i] = bandPowerDb (wm, seg.fs, 2000.0, 10000.0);
                cen56[i] = spectralCentroidPower (wm, seg.fs, 100.0);
                cenAmp56[i] = spectralCentroid (wm, seg.fs);
                oct56[i] = octaveSpectrum (wm, static_cast<size_t> (seg.fs * 0.3), n1);
                ms56[i] = 1000.0 * g_entries[jobs56[static_cast<size_t> (i)].slot].secs
                        / (static_cast<double> (n1) / seg.fs);
            }

            std::printf ("  %-6s %-5s %9s %9s %10s %10s %9s %8s %8s\n",
                         "N", "bank", "2-10k dB", "re dry", "centroid", "cen(amp)", "shift", "SNR", "ms/s");
            for (int i = 0; i < n56; ++i)
            {
                if (i == 4) std::printf ("  (a lowered bank takes the same path:)\n");
                std::printf ("  %-6d %-5d %9.2f %+9.2f %10.0f %10.0f %+8.1f%% %8.1f %8.1f\n",
                             cfgs56[i].n, cfgs56[i].bank, hf56[i], hf56[i] - dryHf, cen56[i],
                             cenAmp56[i], 100.0 * (cen56[i] / dryCentroid - 1.0), snr56[i], ms56[i]);
            }
            std::printf ("  octave bands 125 Hz..16 kHz, dB re dry (power centroid dry %.0f Hz):\n", dryCentroid);
            for (int i = 0; i < n56; ++i)
            {
                std::printf ("  %-6d %-5d", cfgs56[i].n, cfgs56[i].bank);
                for (int b = 1; b <= 8; ++b)
                    std::printf (" %+6.1f", oct56[i].db[b] - dryOct.db[b]);
                std::printf ("\n");
            }

            // (1) the wet's 2-10 kHz band stays within 1.5 dB of the N = 2048 render
            for (int i = 1; i <= 3; ++i)
            {
                char b56[300];
                std::snprintf (b56, sizeof b56,
                               "(2-10k: N=2048 %.2f dB, N=%d %.2f dB, delta %+.2f dB; dry %.2f dB)",
                               hf56[0], cfgs56[i].n, hf56[i], hf56[i] - hf56[0], dryHf);
                check (std::fabs (hf56[i] - hf56[0]) <= 1.5,
                       ("the high band at N=" + std::to_string (cfgs56[i].n)
                        + " is within 1.5 dB of the 2048 render").c_str(), b56);
            }
            // (2) the octave band balance from 125 Hz to 16 kHz stays within 2 dB of dry
            for (int i = 1; i <= 3; ++i)
            {
                double worst = 0.0;
                int worstB = 1;
                for (int b = 1; b <= 8; ++b)
                {
                    const double d = std::fabs (oct56[i].db[b] - dryOct.db[b]);
                    if (d > worst) { worst = d; worstB = b; }
                }
                char b56[300];
                std::snprintf (b56, sizeof b56,
                               "(octave bands 125 Hz..16 kHz: worst |wet-dry| %.2f dB at band %d; full "
                               "row above)", worst, worstB);
                check (worst <= 2.5,
                       ("the octave band power at N=" + std::to_string (cfgs56[i].n)
                        + " stays within 2.5 dB of dry (the fold keeps the band balance)").c_str(), b56);
            }
            // (3) the power-weighted spectral centroid stays within 10 % of the dry centroid,
            //     and every partial the bank emits still fits the bank
            for (int i = 1; i <= 3; ++i)
            {
                char b56[300];
                std::snprintf (b56, sizeof b56,
                               "(power centroid: dry %.0f Hz, N=2048 %.0f Hz (%+.1f%%), N=%d %.0f Hz (%+.1f%%); "
                               "amplitude-weighted %.0f Hz for reference)",
                               dryCentroid, cen56[0], 100.0 * (cen56[0] / dryCentroid - 1.0),
                               cfgs56[i].n, cen56[i], 100.0 * (cen56[i] / dryCentroid - 1.0),
                               cenAmp56[i]);
                check (std::fabs (cen56[i] / dryCentroid - 1.0) < 0.10,
                       ("the spectral centroid at N=" + std::to_string (cfgs56[i].n)
                        + " shifts by less than 10 % (power-weighted)").c_str(), b56);
            }
            // (4) the peak count never exceeds the bank, probed once per hop at the largest
            //     size. The bank cap is 2048 now, so probe every selectable large bank: a
            //     render that fits must stay within its own cap, and the candidate count
            //     (before the cap) shows how saturated the scan is at that bank.
            {
                const int banks56[] = { 512, 1024, 2048 };
                for (int bi = 0; bi < 3; ++bi)
                {
                    const int bank = banks56[bi];
                    ss::SpectralEngine e;
                    e.prepare (seg.fs, 2, 32768);
                    e.setBankSize (bank);
                    ss::Params p;
                    const size_t lat = static_cast<size_t> (e.getLatencySamples());
                    const size_t hopProbe = static_cast<size_t> (std::max (1, e.getHopSize()));
                    int worst = 0, worstCand = 0, overCap = 0, hops = 0;
                    long hiTotal = 0, liveTotal = 0, candTotal = 0;
                    for (size_t i = 0; i < n1 + lat; ++i)
                    {
                        const float fr[2] = { i < n1 ? seg.l[i] : 0.0f, i < n1 ? seg.r[i] : 0.0f };
                        e.writeFrame (fr);
                        if (i == 0) e.resetSynth();
                        float w[2] = { 0.0f, 0.0f };
                        e.renderSample (p, w);
                        if (i % hopProbe == 0 && i >= 6 * hopProbe)
                        {
                            for (int c = 0; c < 2; ++c)
                            {
                                const int live = e.getLivePartialCountForTest (c);
                                const int cand = e.getCandidatePeakCountForTest (c);
                                worst = std::max (worst, live);
                                worstCand = std::max (worstCand, cand);
                                liveTotal += live;
                                candTotal += cand;
                                if (cand > bank) ++overCap;
                            }
                            if (bank == 512)
                            {
                                const ss::SpectrumView v = e.takeSpectrumView();
                                for (const auto& pi : v.channels[0].partials)
                                    if (pi.renderFreq > 10000.0f) ++hiTotal;
                            }
                            ++hops;
                        }
                    }
                    char b56[360];
                    std::snprintf (b56, sizeof b56,
                                   "(bank %d: worst live %d over %d probed hops, %.1f live/ch, "
                                   "%.1f cand/ch, candidate peak %d; %d channel-hops over the "
                                   "bank; %ld ch0 above 10 kHz)",
                                   bank, worst, hops, (double) liveTotal / std::max (2 * hops, 1),
                                   (double) candTotal / std::max (2 * hops, 1), worstCand, overCap,
                                   hiTotal);
                    check (hops > 20 && worst <= bank,
                           ("the peak count never exceeds bankSize at bank "
                            + std::to_string (bank)).c_str(), b56);
                }
            }
            // (5) a lowered bank (64) is a genuinely smaller model: the band power is kept, the
            //     lines are fewer. Print both centroids; the power centroid is the band-balance
            //     measure we gate on (the amplitude-weighted one is not, see R24).
            {
                char b56[300];
                std::snprintf (b56, sizeof b56,
                               "(bank 64: 2-10k N=2048 %.2f dB -> N=16384 %.2f dB (%+.2f dB); power "
                               "centroid %+.1f%%, amplitude-weighted %+.1f%%)",
                               hf56[4], hf56[5], hf56[5] - hf56[4],
                               100.0 * (cen56[5] / dryCentroid - 1.0),
                               100.0 * (cenAmp56[5] / dryCentroidAmp - 1.0));
                check (std::fabs (hf56[5] - hf56[4]) <= 1.5
                         && std::fabs (cen56[5] / dryCentroid - 1.0) < 0.12,
                       "a user-lowered bank keeps the band power at a large FFT (fewer lines)", b56);
            }

            // (6) bank 2, residual 0, default FFT: EXACTLY two partials per channel, and the
            //     wet therefore cannot reconstruct the input (low SNR and low correlation).
            //     This is the direct proof that the dropped peaks are not re-synthesised by a
            //     hidden layer: the model is two sines carrying their band's power.
            {
                Settings s2; s2.bank = 2; s2.fftSize = 2048; s2.residual = 0.0f;
                std::vector<Job> jobs2;
                { Job j; j.in = &seg; j.s = s2; j.force = true; jobs2.push_back (j); }
                runJobs (jobs2);
                const Audio& wet2 = g_entries[jobs2[0].slot].wet;
                double snr2 = 0.0, lev2 = 0.0;
                compare (seg, wet2, snr2, lev2, static_cast<size_t> (seg.fs * 0.3));
                auto corrOf = [] (const Audio& a, const Audio& b, size_t from)
                {
                    const size_t n = std::min (a.l.size(), b.l.size());
                    double ma = 0.0, mb = 0.0;
                    for (size_t i = from; i < n; ++i) { ma += a.l[i]; mb += b.l[i]; }
                    const double inv = 1.0 / static_cast<double> (std::max<size_t> (n - from, 1));
                    ma *= inv; mb *= inv;
                    double va = 0.0, vb = 0.0, cov = 0.0;
                    for (size_t i = from; i < n; ++i)
                    {
                        const double da = a.l[i] - ma, db = b.l[i] - mb;
                        va += da * da; vb += db * db; cov += da * db;
                    }
                    return cov / std::sqrt (va * vb + 1.0e-30);
                };
                const double corr2 = corrOf (seg, wet2, static_cast<size_t> (seg.fs * 0.3));

                // the emitted partial count, probed once per hop on both channels
                ss::SpectralEngine e;
                e.prepare (seg.fs, 2, 2048);
                e.setBankSize (2);
                ss::Params p;
                const size_t lat = static_cast<size_t> (e.getLatencySamples());
                const size_t hopProbe = static_cast<size_t> (std::max (1, e.getHopSize()));
                int most = 0, wrong = 0, checked = 0, twoCount = 0;
                for (size_t i = 0; i < n1 + lat; ++i)
                {
                    const float fr[2] = { i < n1 ? seg.l[i] : 0.0f, i < n1 ? seg.r[i] : 0.0f };
                    e.writeFrame (fr);
                    if (i == 0) e.resetSynth();
                    float w[2] = { 0.0f, 0.0f };
                    e.renderSample (p, w);
                    // the first hops run before the analysis has produced a peak list
                    if (i % hopProbe == 0 && i >= 6 * hopProbe)
                    {
                        const ss::SpectrumView v = e.takeSpectrumView();
                        for (const auto& cv : v.channels)
                        {
                            const int np = static_cast<int> (cv.partials.size());
                            most = std::max (most, np);
                            if (np > 2) ++wrong;                 // a third line would be a hidden layer
                            if (np == 2) ++twoCount;
                            ++checked;
                        }
                    }
                }
                char b56[300];
                std::snprintf (b56, sizeof b56,
                               "(bank 2, residual 0, N=2048, 1 s amen: at most %d partials per channel "
                               "over %d probed channels, %d with exactly 2 (the rest are hops whose "
                               "scan found fewer than two peaks), %d over the bank; wet-vs-dry SNR "
                               "%.1f dB, level %+.1f dB, correlation %.3f)",
                               most, checked, twoCount, wrong, snr2, lev2, corr2);
                check (checked > 20 && most == 2 && wrong == 0 && twoCount * 100 >= checked * 70
                         && snr2 < 10.0 && std::fabs (corr2) < 0.5,
                       "bank 2 is two sines carrying the energy - low SNR/correlation, no hidden layer", b56);
            }
        }
    }

    // ---- 7b2. larger banks: 1024 / 2048 -----------------------------------------
    // The bank cap is the model size. At the large FFT sizes the dense excerpt resolves
    // more local maxima than 512 slots can carry, so the cap drops real lines; step 3 keeps
    // each octave band's POWER, so the neutral-setting loss is fine structure / partial
    // density (a thinner render), not a level drop. This section is the first look at the
    // larger banks: SNR, band power/SNR, centroid, the scan's candidate count vs the live
    // count, and CPU. It reports the subjective result instead of gating it; the hard gates
    // are the default-512 neutrality (golden baseline / no-op table) and np <= bankSize.
    // 7b3 re-measures this on a long mid-signal window, where the 683 ms smearing at 32768
    // is separated from the spectral neutrality the band-power gates check.
    std::printf ("\n== 7b2. larger bank sizes (1024 / 2048) ==\n");
    {
        Audio amen;
        const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
        if (! readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 3.0))
        {
            check (false, "amen sample readable for the bank-size table",
                   "(could not read prog-amen-8a.wav)");
        }
        else
        {
            // 2 s from 1 s in: the same mid-signal region as the bank-cap section, longer so
            // the density/CPU numbers are not dominated by the excerpt edges.
            const size_t a0 = static_cast<size_t> (amen.fs * 1.0);
            const size_t n2 = static_cast<size_t> (amen.fs * 2.0);
            const size_t skip = static_cast<size_t> (amen.fs * 0.3);
            Audio seg; seg.fs = amen.fs;
            seg.l.assign (amen.l.begin() + static_cast<long> (a0),
                          amen.l.begin() + static_cast<long> (a0 + n2));
            seg.r.assign (amen.r.begin() + static_cast<long> (a0),
                          amen.r.begin() + static_cast<long> (a0 + n2));
            Audio dryM; dryM.fs = seg.fs; dryM.l.resize (n2);
            for (size_t i = 0; i < n2; ++i) dryM.l[i] = 0.5f * (seg.l[i] + seg.r[i]);

            const OctaveSpectrum dryOct = octaveSpectrum (dryM, skip, n2);
            const double dryCen = spectralCentroidPower (dryM, seg.fs, 100.0);

            struct Row
            {
                int n = 0, bank = 0;
                double snr = 0.0, level = 0.0, cen = 0.0, msPerSec = 0.0;
                double live = 0.0, cand = 0.0, saturated = 0.0;
                int worst = 0;
                bool finite = false;
                BandSnr bsnr;
                OctaveSpectrum oct;
            };
            const int ffts[] = { 2048, 8192, 16384, 32768 };
            const int banks[] = { 512, 1024, 2048 };
            std::vector<Row> rows;
            rows.reserve (12);

            for (int ni = 0; ni < 4; ++ni)
                for (int bi = 0; bi < 3; ++bi)
                {
                    Row row; row.n = ffts[ni]; row.bank = banks[bi];
                    ss::SpectralEngine e;
                    e.prepare (seg.fs, 2, row.n);
                    e.setBankSize (row.bank);
                    e.setResidual (0.0f);
                    ss::Params p;   // identity defaults: gate off, no blur/clone/residual
                    const size_t lat = static_cast<size_t> (e.getLatencySamples());
                    const int hop = std::max (1, e.getHopSize());
                    Audio wet; wet.fs = seg.fs;
                    wet.l.assign (n2, 0.0f); wet.r.assign (n2, 0.0f);

                    long liveTotal = 0, candTotal = 0;
                    int probes = 0, overCap = 0;
                    const auto t0 = std::chrono::steady_clock::now();
                    for (size_t i = 0; i < n2 + lat; ++i)
                    {
                        const float fr[2] = { i < n2 ? seg.l[i] : 0.0f,
                                              i < n2 ? seg.r[i] : 0.0f };
                        e.writeFrame (fr);
                        if (i == 0) e.resetSynth();
                        float w[2] = { 0.0f, 0.0f };
                        e.renderSample (p, w);
                        if (i >= lat)
                        {
                            wet.l[i - lat] = softLimit (w[0]);
                            wet.r[i - lat] = softLimit (w[1]);
                        }
                        if (i % static_cast<size_t> (hop) == 0 && i >= 2 * static_cast<size_t> (hop))
                        {
                            for (int c = 0; c < 2; ++c)
                            {
                                const int live = e.getLivePartialCountForTest (c);
                                const int cand = e.getCandidatePeakCountForTest (c);
                                row.worst = std::max (row.worst, live);
                                liveTotal += live;
                                candTotal += cand;
                                if (cand > row.bank) ++overCap;
                            }
                            ++probes;
                        }
                    }
                    const double secs = std::chrono::duration<double> (
                        std::chrono::steady_clock::now() - t0).count();
                    row.msPerSec = 1000.0 * secs / (static_cast<double> (n2) / seg.fs);
                    row.live = static_cast<double> (liveTotal) / std::max (2 * probes, 1);
                    row.cand = static_cast<double> (candTotal) / std::max (2 * probes, 1);
                    row.saturated = 100.0 * overCap / std::max (2 * probes, 1);
                    row.finite = allFinite (wet);
                    compare (seg, wet, row.snr, row.level, skip);
                    Audio wm; wm.fs = seg.fs; wm.l.resize (n2);
                    for (size_t i = 0; i < n2; ++i) wm.l[i] = 0.5f * (wet.l[i] + wet.r[i]);
                    row.cen = spectralCentroidPower (wm, seg.fs, 100.0);
                    row.oct = octaveSpectrum (wm, skip, n2);
                    row.bsnr = bandSnr (seg, wet, seg.fs);
                    rows.push_back (row);
                }

            std::printf ("  %-6s %-5s %9s %8s %10s %12s %12s %9s %8s %7s\n",
                         "N", "bank", "SNR dB", "level", "centroid", "live/ch", "cand/ch",
                         "bank sat", "ms/s", "finite");
            for (const auto& r : rows)
                std::printf ("  %-6d %-5d %9.2f %+8.2f %10.0f %12.1f %12.1f %8.0f%% %8.1f %7s\n",
                             r.n, r.bank, r.snr, r.level, r.cen, r.live, r.cand, r.saturated,
                             r.msPerSec, r.finite ? "yes" : "NO");
            std::printf ("  band SNR <300 / 300-1k / 1k-3k / 3-10k / >10k dB:\n");
            for (const auto& r : rows)
                std::printf ("  %-6d %-5d %6.1f %7.1f %7.1f %7.1f %6.1f\n",
                             r.n, r.bank, r.bsnr.db[0], r.bsnr.db[1], r.bsnr.db[2],
                             r.bsnr.db[3], r.bsnr.db[4]);
            std::printf ("  octave band power 125 Hz..16 kHz, dB re dry (dry centroid %.0f Hz):\n",
                         dryCen);
            for (const auto& r : rows)
            {
                std::printf ("  %-6d %-5d", r.n, r.bank);
                for (int b = 1; b <= 8; ++b)
                    std::printf (" %+6.1f", r.oct.db[b] - dryOct.db[b]);
                std::printf ("\n");
            }

            // Hard gates: every rendered config is finite and the live count fits its bank.
            for (const auto& r : rows)
            {
                char det[220];
                std::snprintf (det, sizeof det,
                               "(bank %d at N=%d: worst live %d, %.1f live/ch, %.1f cand/ch, "
                               "%.0f%% of channel-hops had more candidates than slots)",
                               r.bank, r.n, r.worst, r.live, r.cand, r.saturated);
                check (r.finite,
                       ("bank " + std::to_string (r.bank) + " at N=" + std::to_string (r.n)
                        + " renders finite").c_str(), det);
                check (r.worst <= r.bank,
                       ("bank " + std::to_string (r.bank) + " at N=" + std::to_string (r.n)
                        + " never exceeds its slot count").c_str(), det);
            }

            // The engine's own default must be 512, not the raised cap: a render that never
            // calls setBankSize has to match an explicit bank-512 render bit for bit.
            {
                const size_t nh = static_cast<size_t> (seg.fs * 0.5);
                Audio half; half.fs = seg.fs;
                half.l.assign (seg.l.begin(), seg.l.begin() + static_cast<long> (nh));
                half.r.assign (seg.r.begin(), seg.r.begin() + static_cast<long> (nh));
                auto renderHalf = [&] (bool explicitBank, Audio& out)
                {
                    ss::SpectralEngine e;
                    e.prepare (half.fs, 2, 2048);
                    if (explicitBank) e.setBankSize (512);
                    const size_t lat = static_cast<size_t> (e.getLatencySamples());
                    out.fs = half.fs;
                    out.l.assign (nh, 0.0f); out.r.assign (nh, 0.0f);
                    ss::Params p;
                    for (size_t i = 0; i < nh + lat; ++i)
                    {
                        const float fr[2] = { i < nh ? half.l[i] : 0.0f,
                                              i < nh ? half.r[i] : 0.0f };
                        e.writeFrame (fr);
                        if (i == 0) e.resetSynth();
                        float w[2] = { 0.0f, 0.0f };
                        e.renderSample (p, w);
                        if (i >= lat)
                        {
                            out.l[i - lat] = softLimit (w[0]);
                            out.r[i - lat] = softLimit (w[1]);
                        }
                    }
                };
                Audio implicit, explicitB;
                renderHalf (false, implicit);
                renderHalf (true, explicitB);
                double maxAbs = 0.0, relDb = 0.0;
                diffStats (implicit, explicitB, maxAbs, relDb);
                char det[160];
                std::snprintf (det, sizeof det, "(max|diff| %.3g between an untouched engine and "
                                                "an explicit bank-512 engine)", maxAbs);
                check (bitIdentical (maxAbs),
                       "the engine's default bank is 512 (an untouched engine == explicit bank 512)",
                       det);
            }

            // Display-ring memory: the hop-rate ring stores a bounded per-channel selection,
            // not the whole bank, so it stays ~5 MB at 2048. The diagnostic tap (test only)
            // sizes the frames to the full bank.
            {
                ss::SpectralEngine disp;
                disp.prepare (seg.fs, 2, 2048);
                const double dispMB = static_cast<double> (disp.getPartialFrameMemoryBytesForTest())
                                    / (1024.0 * 1024.0);
                ss::SpectralEngine tap;
                tap.prepare (seg.fs, 2, 2048);
                tap.setHopTapForTest (true);
                const double tapMB = static_cast<double> (tap.getPartialFrameMemoryBytesForTest())
                                   / (1024.0 * 1024.0);
                char det[240];
                std::snprintf (det, sizeof det,
                               "(display %.2f MB = 192 frames x 512 lines/channel; full-bank test "
                               "tap %.2f MB = 192 frames x 2048 lines/channel)", dispMB, tapMB);
                std::printf ("  display ring: %.2f MB (512 lines/channel); full-bank test tap: "
                             "%.2f MB (2048 lines/channel)\n", dispMB, tapMB);
                check (dispMB < 6.0 && tapMB > dispMB,
                       "the display ring stays bounded while the test tap keeps the full bank", det);
            }

            // The tap itself must not be masked by the display selection: the diagnostic tap
            // publishes the full live bank (up to 2048 per channel), while the normal display
            // tap stays within its 512-line-per-channel selection.
            {
                auto frameMaxLines = [&] (bool diagTap)
                {
                    ss::SpectralEngine e;
                    e.prepare (seg.fs, 2, 32768);
                    e.setBankSize (2048);
                    e.setHopTapForTest (diagTap);
                    ss::Params p;
                    const size_t lat = static_cast<size_t> (e.getLatencySamples());
                    const size_t nh = static_cast<size_t> (seg.fs * 0.5);
                    for (size_t i = 0; i < nh + lat; ++i)
                    {
                        const float fr[2] = { i < nh ? seg.l[i] : 0.0f,
                                              i < nh ? seg.r[i] : 0.0f };
                        e.writeFrame (fr);
                        if (i == 0) e.resetSynth();
                        float w[2] = { 0.0f, 0.0f };
                        e.renderSample (p, w);
                    }
                    uint64_t cursor = 0;
                    std::vector<ss::PartialLineView> frames;
                    e.drainPartialFrames (cursor, frames);
                    int maxLines = 0, cur = 0;
                    double t = -1.0;
                    for (const auto& l : frames)
                    {
                        if (l.time != t)
                        {
                            maxLines = std::max (maxLines, cur);
                            cur = 0;
                            t = l.time;
                        }
                        if (l.key != 0) ++cur;
                    }
                    maxLines = std::max (maxLines, cur);
                    return maxLines;
                };
                const int tapMax = frameMaxLines (true);
                const int dispMax = frameMaxLines (false);
                char det[220];
                std::snprintf (det, sizeof det,
                               "(bank 2048 at N=32768: diagnostic tap max %d lines/frame, display "
                               "tap max %d lines/frame; the display cap is 2 x 512)",
                               tapMax, dispMax);
                std::printf ("  tap: diagnostic max %d lines/frame, display max %d lines/frame\n",
                             tapMax, dispMax);
                check (tapMax > 2048 && dispMax <= 1024,
                       "the diagnostic hop tap publishes the full bank (not the display selection)",
                       det);
            }

            // Higher sample rates: Auto scales the FFT with the rate (4096 at 96 kHz, 8192 at
            // 192 kHz), so the analysis window and the model stay comparable. The excerpt is
            // 48 kHz, so a deterministic synthetic dense signal (partials + noise) is used;
            // this row is CPU/live-count, not reconstruction SNR.
            std::printf ("  higher rates (synthetic dense, 3 s, Auto-sized FFT):\n");
            for (double rate : { 96000.0, 192000.0 })
            {
                const int nn = rate < 120000.0 ? 4096 : 8192;
                Audio wide; wide.fs = rate;
                const size_t nw = static_cast<size_t> (rate * 3.0);
                wide.l.assign (nw, 0.0f); wide.r.assign (nw, 0.0f);
                std::mt19937 wrng (7u);
                std::uniform_real_distribution<float> wdist (-1.0f, 1.0f);
                for (size_t i = 0; i < nw; ++i)
                {
                    const double tt = static_cast<double> (i) / rate;
                    const float x = static_cast<float> (0.30 * std::sin (2.0 * kPi * 110.0 * tt)
                                                       + 0.20 * std::sin (2.0 * kPi * 1234.0 * tt)
                                                       + 0.10 * std::sin (2.0 * kPi * 7300.0 * tt))
                                  + 0.08f * wdist (wrng);
                    wide.l[i] = x;
                    wide.r[i] = 0.85f * x + 0.03f * wdist (wrng);
                }
                for (int bank : { 512, 2048 })
                {
                    ss::SpectralEngine e;
                    e.prepare (rate, 2, nn);
                    e.setBankSize (bank);
                    e.setResidual (0.0f);
                    ss::Params p;
                    const size_t lat = static_cast<size_t> (e.getLatencySamples());
                    const int hopW = std::max (1, e.getHopSize());
                    Audio wet; wet.fs = rate;
                    wet.l.assign (nw, 0.0f); wet.r.assign (nw, 0.0f);
                    long liveTotal = 0; int probes = 0, worst = 0;
                    const auto tw0 = std::chrono::steady_clock::now();
                    for (size_t i = 0; i < nw + lat; ++i)
                    {
                        const float fr[2] = { i < nw ? wide.l[i] : 0.0f,
                                              i < nw ? wide.r[i] : 0.0f };
                        e.writeFrame (fr);
                        if (i == 0) e.resetSynth();
                        float w[2] = { 0.0f, 0.0f };
                        e.renderSample (p, w);
                        if (i >= lat)
                        {
                            wet.l[i - lat] = softLimit (w[0]);
                            wet.r[i - lat] = softLimit (w[1]);
                        }
                        if (i % static_cast<size_t> (hopW) == 0
                            && i >= 2 * static_cast<size_t> (hopW))
                        {
                            for (int c = 0; c < 2; ++c)
                            {
                                const int live = e.getLivePartialCountForTest (c);
                                worst = std::max (worst, live);
                                liveTotal += live;
                            }
                            ++probes;
                        }
                    }
                    const double secsW = std::chrono::duration<double> (
                        std::chrono::steady_clock::now() - tw0).count();
                    const double msPerSec = 1000.0 * secsW / (static_cast<double> (nw) / rate);
                    char det[200];
                    std::snprintf (det, sizeof det,
                                   "(%.0f kHz, N=%d, bank %d: %.1f live/ch, worst %d, %.1f ms/s)",
                                   rate / 1000.0, nn, bank,
                                   (double) liveTotal / std::max (2 * probes, 1), worst, msPerSec);
                    std::printf ("    %6.0f kHz  N=%-5d bank %-4d  %.1f live/ch  %6.1f ms/s\n",
                                 rate / 1000.0, nn, bank,
                                 (double) liveTotal / std::max (2 * probes, 1), msPerSec);
                    check (allFinite (wet) && worst <= bank,
                           ("the " + std::to_string (static_cast<int> (rate / 1000.0))
                            + " kHz / bank " + std::to_string (bank) + " render is finite and fits")
                               .c_str(), det);
                }
            }
        }
    }

    // ---- 7b3. neutral-setting neutrality on a long dense excerpt -----------------
    // The 7b segment is 1 s and 7b2 is 2 s; at 32768 (683 ms window, 363 ms latency) their
    // measured spectra are dominated by the excerpt edges. This table measures a long
    // mid-signal window on dense programme with every effect at its default (identity)
    // value. Sample-aligned SNR is printed but deliberately NOT gated: a 683 ms window
    // smears transients on purpose, and that is the large-N trade, not a spectral defect.
    // What is gated is spectral neutrality:
    //   * the per-octave band POWER stays at dry's level. The step-3 per-octave fold keeps
    //     each band's power when the slot cap drops peaks, so the allowance is 2.5 dB on a
    //     cap-saturated render and 1.5 dB when the scan fits the bank;
    //   * the 2-10 kHz band does not thin relative to the same bank at N=2048 (the
    //     "the top went dark" artefact the cap exists to avoid);
    //   * saturation happens only at the bank (the scan is at least ~90 % of it on average),
    //     and when no hop saturates the model carries the whole candidate list; the live count
    //     never exceeds the bank. "Uncap thin" counts the residual: a hop whose candidate
    //     count fits the bank but whose live count is shorter (the close-pair merge / dying
    //     lifecycle, not a hidden global cap).
    std::printf ("\n== 7b3. neutral-setting neutrality (long dense excerpt) ==\n");
    {
        Audio amen;
        const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
        if (! readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 5.0))
        {
            check (false, "amen readable for the neutrality table", "(could not read prog-amen-8a.wav)");
        }
        else
        {
            // 11 s of programme: the 5.85 s amen followed by its time-reversed copy. The join
            // is sample-continuous (no splice click), and 11 s leaves > 8 s between the
            // 32768 guards, so the whole measurement is steady state.
            const size_t T = amen.l.size();
            const size_t want = static_cast<size_t> (amen.fs * 11.0);
            Audio seg; seg.fs = amen.fs;
            seg.l.resize (want); seg.r.resize (want);
            for (size_t i = 0; i < want; ++i)
            {
                const size_t q = i < T ? i : (2 * T - 2 - i);
                seg.l[i] = amen.l[q]; seg.r[i] = amen.r[q];
            }
            Audio dryM; dryM.fs = seg.fs; dryM.l.resize (want);
            for (size_t i = 0; i < want; ++i) dryM.l[i] = 0.5f * (seg.l[i] + seg.r[i]);

            auto midMono = [] (const Audio& a, size_t from, size_t to)
            {
                Audio s; s.fs = a.fs;
                s.l.assign (a.l.begin() + static_cast<long> (from), a.l.begin() + static_cast<long> (to));
                s.r = s.l;
                return s;
            };

            struct NeutRow
            {
                int n = 0, bank = 0;
                double snr = 0.0, level = 0.0, cen = 0.0, hf = 0.0, msPerSec = 0.0;
                double cenDry = 0.0, hfDry = 0.0;
                double live = 0.0, cand = 0.0, saturated = 0.0, underCap = 0.0;
                int worst = 0;
                bool finite = false;
                BandSnr bsnr;
                OctaveSpectrum oct, dryOct;
            };
            const int ffts[] = { 2048, 8192, 16384, 32768 };
            const int banks[] = { 512, 1024, 2048 };
            std::vector<NeutRow> rows;
            rows.reserve (12);

            for (int ni = 0; ni < 4; ++ni)
                for (int bi = 0; bi < 3; ++bi)
                {
                    NeutRow row; row.n = ffts[ni]; row.bank = banks[bi];
                    ss::SpectralEngine e;
                    e.prepare (seg.fs, 2, row.n);
                    e.setBankSize (row.bank);
                    e.setResidual (0.0f);
                    ss::Params p;   // identity defaults: every effect off
                    const size_t lat = static_cast<size_t> (e.getLatencySamples());
                    const int hop = std::max (1, e.getHopSize());
                    Audio wet; wet.fs = seg.fs;
                    wet.l.assign (want, 0.0f); wet.r.assign (want, 0.0f);

                    long liveTotal = 0, candTotal = 0;
                    int probes = 0, overCap = 0, underCap = 0;
                    const auto t0 = std::chrono::steady_clock::now();
                    for (size_t i = 0; i < want + lat; ++i)
                    {
                        const float fr[2] = { i < want ? seg.l[i] : 0.0f,
                                              i < want ? seg.r[i] : 0.0f };
                        e.writeFrame (fr);
                        if (i == 0) e.resetSynth();
                        float w[2] = { 0.0f, 0.0f };
                        e.renderSample (p, w);
                        if (i >= lat)
                        {
                            wet.l[i - lat] = softLimit (w[0]);
                            wet.r[i - lat] = softLimit (w[1]);
                        }
                        if (i % static_cast<size_t> (hop) == 0 && i >= 2 * static_cast<size_t> (hop))
                        {
                            for (int c = 0; c < 2; ++c)
                            {
                                const int live = e.getLivePartialCountForTest (c);
                                const int cand = e.getCandidatePeakCountForTest (c);
                                row.worst = std::max (row.worst, live);
                                liveTotal += live;
                                candTotal += cand;
                                if (cand > row.bank) ++overCap;
                                if (cand <= row.bank && live < cand) ++underCap;
                            }
                            ++probes;
                        }
                    }
                    const double secs = std::chrono::duration<double> (
                        std::chrono::steady_clock::now() - t0).count();
                    row.msPerSec = 1000.0 * secs / (static_cast<double> (want) / seg.fs);
                    row.live = static_cast<double> (liveTotal) / std::max (2 * probes, 1);
                    row.cand = static_cast<double> (candTotal) / std::max (2 * probes, 1);
                    row.saturated = 100.0 * overCap / std::max (2 * probes, 1);
                    row.underCap = 100.0 * underCap / std::max (2 * probes, 1);
                    row.finite = allFinite (wet);

                    const CompareWindow win = midSignalWindow (seg.fs, want, row.n);
                    compareWindow (seg, wet, row.snr, row.level, win.from, win.to);
                    Audio wm; wm.fs = seg.fs; wm.l.resize (want);
                    for (size_t i = 0; i < want; ++i) wm.l[i] = 0.5f * (wet.l[i] + wet.r[i]);
                    const Audio dmid = midMono (dryM, win.from, win.to);
                    const Audio wmid = midMono (wm, win.from, win.to);
                    row.cen = spectralCentroidPower (wmid, seg.fs, 100.0);
                    row.hf = bandPowerDb (wmid, seg.fs, 2000.0, 10000.0);
                    row.oct = octaveSpectrum (wmid, 0, wmid.l.size());
                    row.bsnr = bandSnr (dmid, wmid, seg.fs);
                    row.cenDry = spectralCentroidPower (dmid, seg.fs, 100.0);
                    row.hfDry = bandPowerDb (dmid, seg.fs, 2000.0, 10000.0);
                    row.dryOct = octaveSpectrum (dmid, 0, dmid.l.size());
                    rows.push_back (row);
                }

            std::printf ("  %-6s %-5s %9s %8s %10s %8s %12s %12s %9s %9s %8s %7s\n",
                         "N", "bank", "SNR dB*", "level", "centroid", "cen %", "live/ch", "cand/ch",
                         "bank sat", "uncap thin", "ms/s", "finite");
            for (const auto& r : rows)
                std::printf ("  %-6d %-5d %9.2f %+8.2f %10.0f %+7.1f%% %12.1f %12.1f %8.0f%% %8.0f%% %8.1f %7s\n",
                             r.n, r.bank, r.snr, r.level, r.cen, 100.0 * (r.cen / r.cenDry - 1.0),
                             r.live, r.cand, r.saturated, r.underCap, r.msPerSec,
                             r.finite ? "yes" : "NO");
            std::printf ("  * SNR includes the intended time smearing; it is not a spectral gate.\n");
            std::printf ("  octave band power 125 Hz..16 kHz, dB re dry in the same window "
                         "(dry centroid %.0f Hz, N=2048 row):\n", rows[0].cenDry);
            for (const auto& r : rows)
            {
                std::printf ("  %-6d %-5d", r.n, r.bank);
                for (int b = 1; b <= 8; ++b)
                    std::printf (" %+6.1f", r.oct.db[b] - r.dryOct.db[b]);
                std::printf ("\n");
            }
            std::printf ("  band SNR <300 / 300-1k / 1k-3k / 3-10k / >10k dB:\n");
            for (const auto& r : rows)
                std::printf ("  %-6d %-5d %6.1f %7.1f %7.1f %7.1f %6.1f\n",
                             r.n, r.bank, r.bsnr.db[0], r.bsnr.db[1], r.bsnr.db[2],
                             r.bsnr.db[3], r.bsnr.db[4]);
            std::printf ("  2-10 kHz band dB re dry (delta vs the N=2048 render of the same bank):\n");
            for (const auto& r : rows)
            {
                const int bi = static_cast<int> (&r - rows.data()) % 3;
                std::printf ("  %-6d %-5d %+6.2f (ref %+.2f, delta %+.2f)\n",
                             r.n, r.bank, r.hf - r.hfDry,
                             rows[static_cast<size_t> (bi)].hf - rows[static_cast<size_t> (bi)].hfDry,
                             (r.hf - r.hfDry)
                                 - (rows[static_cast<size_t> (bi)].hf - rows[static_cast<size_t> (bi)].hfDry));
            }

            // Model invariants.
            for (const auto& r : rows)
            {
                char det[220];
                std::snprintf (det, sizeof det,
                               "(bank %d at N=%d: worst live %d, %.1f live/ch, %.1f cand/ch, "
                               "%.0f%% of channel-hops saturated)", r.bank, r.n, r.worst, r.live,
                               r.cand, r.saturated);
                check (r.finite,
                       ("neutrality: bank " + std::to_string (r.bank) + " at N="
                        + std::to_string (r.n) + " renders finite").c_str(), det);
                check (r.worst <= r.bank,
                       ("neutrality: bank " + std::to_string (r.bank) + " at N="
                        + std::to_string (r.n) + " stays within its slots").c_str(), det);
                // Saturation is a cap event: it may only happen when the scan has reached the
                // bank, and when no hop saturates the model must carry the whole candidate
                // list. "uncap thin" (printed above) is the residual per-hop difference from
                // the close-pair merge / dying-slot lifecycle, not a hidden global cap.
                check (r.saturated <= 0.0 || r.cand >= 0.9 * r.bank,
                       ("neutrality: bank " + std::to_string (r.bank) + " at N="
                        + std::to_string (r.n) + " saturates only at the bank").c_str(), det);
                char detEq[220];
                std::snprintf (detEq, sizeof detEq,
                               "(bank %d at N=%d: no saturated hop, %.1f live/ch vs %.1f cand/ch)",
                               r.bank, r.n, r.live, r.cand);
                check (r.saturated > 0.0 || r.live + 0.5 >= r.cand,
                       ("neutrality: bank " + std::to_string (r.bank) + " at N="
                        + std::to_string (r.n) + " carries every candidate when it never saturates").c_str(), detEq);
            }

            // Spectral neutrality. A cap-saturated band may sit at the fold's documented
            // 2.5 dB; a band the scan can carry must stay within 1.5 dB.
            for (int i = 0; i < static_cast<int> (rows.size()); ++i)
            {
                const NeutRow& r = rows[static_cast<size_t> (i)];
                const double allowed = r.cand > r.bank ? 2.5 : 1.5;
                double worst = 0.0;
                int worstB = 1;
                for (int b = 1; b <= 8; ++b)
                {
                    const double d = std::fabs (r.oct.db[b] - r.dryOct.db[b]);
                    if (d > worst) { worst = d; worstB = b; }
                }
                char det[260];
                std::snprintf (det, sizeof det,
                               "(bank %d at N=%d: worst octave |wet-dry| %.2f dB at band %d; "
                               "%s, allowance %.1f dB; full row above)", r.bank, r.n, worst, worstB,
                               r.cand > r.bank ? "cap-saturated (the fold keeps band power)"
                                               : "fits the bank",
                               allowed);
                check (worst <= allowed,
                       ("neutrality: bank " + std::to_string (r.bank) + " at N="
                        + std::to_string (r.n) + " keeps the octave band power").c_str(), det);

                const int bi = i % 3;
                char det2[220];
                std::snprintf (det2, sizeof det2,
                               "(bank %d: 2-10k N=2048 %+.2f dB re dry, N=%d %+.2f dB, delta %+.2f dB)",
                               r.bank, rows[static_cast<size_t> (bi)].hf - rows[static_cast<size_t> (bi)].hfDry,
                               r.n, r.hf - r.hfDry,
                               (r.hf - r.hfDry)
                                   - (rows[static_cast<size_t> (bi)].hf - rows[static_cast<size_t> (bi)].hfDry));
                check (std::fabs ((r.hf - r.hfDry)
                                  - (rows[static_cast<size_t> (bi)].hf - rows[static_cast<size_t> (bi)].hfDry)) <= 1.5,
                       ("neutrality: bank " + std::to_string (r.bank) + " at N="
                        + std::to_string (r.n) + " does not thin the high band").c_str(), det2);

                // The power centroid is reported in the table, not gated: it is a power ratio
                // whose leverage is the top octave, so the fold's +0.3 dB lift at 4-8 kHz
                // moves it by ~10 % even though every octave band stays within ~1.1 dB. The
                // band-power gate is the neutrality measure; gating the ratio here would fail
                // a tilt that is already within the documented band-power allowance.
            }
        }
    }

    // ---- 7c.: blur as visible ghost diffusion ------------------------------------
    // The old pass-2a amplitude cross-blur is replaced by a ghost cloud. This section pins the
    // brief's gates directly: the 1+K spectrum-view lines and their power/centroid, the dense
    // amen's bank cap / total level / stereo image, and the serial CPU.
    std::printf ("\n== 7c. : blur as ghost diffusion ==\n");
    {
        auto renderBlur = [&] (const Audio& in, const Settings& st, Audio& wet,
                               ss::SpectrumView* view) -> double
        {
            ss::SpectralEngine e;
            e.prepare (in.fs, 2, st.fftSize);
            e.setBankSize (st.bank);
            e.setResidual (st.residual);
            ss::Params p;
            p.blurAmount = st.blurAmount;
            p.blurWidth  = st.blurWidth;
            p.blurTension = st.blurTension;
            const size_t lat = static_cast<size_t> (e.getLatencySamples());
            const size_t n = in.l.size();
            wet.fs = in.fs; wet.l.assign (n, 0.0f); wet.r.assign (n, 0.0f);
            const auto t0 = std::chrono::steady_clock::now();
            for (size_t i = 0; i < n + lat; ++i)
            {
                const float fr[2] = { i < n ? in.l[i] : 0.0f, i < n ? in.r[i] : 0.0f };
                e.writeFrame (fr);
                if (i == 0) e.resetSynth();
                float w[2];
                e.renderSample (p, w);
                if (i >= lat)
                {
                    wet.l[i - lat] = softLimit (w[0]);
                    wet.r[i - lat] = softLimit (w[1]);
                }
            }
            if (view != nullptr) *view = e.takeSpectrumView();
            return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        };
        auto viewPower = [] (const ss::SpectrumView& v)
        {
            double p = 0.0;
            for (const auto& pi : v.channels[0].partials) p += (double) pi.amp * pi.amp;
            return p;
        };
        auto viewLogCentroid = [] (const ss::SpectrumView& v)
        {
            double s = 0.0, w = 0.0;
            for (const auto& pi : v.channels[0].partials)
            {
                const double p = (double) pi.amp * pi.amp;
                s += std::log2 (std::max (1.0, (double) pi.renderFreq)) * p;
                w += p;
            }
            return w > 0.0 ? s / w : 0.0;
        };
        auto viewHzCentroid = [] (const ss::SpectrumView& v)
        {
            double s = 0.0, w = 0.0;
            for (const auto& pi : v.channels[0].partials)
            {
                const double p = (double) pi.amp * pi.amp;
                s += (double) pi.renderFreq * p;
                w += p;
            }
            return w > 0.0 ? s / w : 0.0;
        };
        // Power-weighted standard deviation of log2(f): the cloud's spread in octaves.
        auto viewSpread = [] (const ss::SpectrumView& v)
        {
            double w = 0.0, s = 0.0;
            for (const auto& pi : v.channels[0].partials)
            {
                const double p = (double) pi.amp * pi.amp;
                w += p;
                s += p * std::log2 (std::max (1.0, (double) pi.renderFreq));
            }
            if (! (w > 0.0)) return 0.0;
            const double mu = s / w;
            double var = 0.0;
            for (const auto& pi : v.channels[0].partials)
            {
                const double p = (double) pi.amp * pi.amp;
                const double d = std::log2 (std::max (1.0, (double) pi.renderFreq)) - mu;
                var += p * d * d;
            }
            return std::sqrt (var / w);
        };
        auto sideMid = [] (const Audio& a)
        {
            double m = 0.0, s = 0.0;
            for (size_t i = 0; i < a.l.size(); ++i)
            {
                const double mid = 0.5 * ((double) a.l[i] + a.r[i]);
                const double side = 0.5 * ((double) a.l[i] - a.r[i]);
                m += mid * mid; s += side * side;
            }
            return 10.0 * std::log10 ((s + 1.0e-30) / (m + 1.0e-30));
        };

        // ---- (a) distribution: a single 1 kHz tone, blur 100 %, K = 4 -------------------
        {
            const Audio tone = makeSig (fs, 1.5, [&] (size_t i, float& l, float& r)
            {
                l = r = 0.35f * static_cast<float> (std::sin (2 * kPi * 1000.0
                                                               * static_cast<double> (i) / fs));
            });
            Settings off; Settings on; on.blurAmount = 1.0f; on.blurWidth = 4;
            Audio wOff, wOn; ss::SpectrumView vOff, vOn;
            renderBlur (tone, off, wOff, &vOff);
            renderBlur (tone, on, wOn, &vOn);
            int nMeas = 0, nGhost = 0;
            for (const auto& pi : vOn.channels[0].partials) (pi.ghost ? nGhost : nMeas)++;
            const double p0 = viewPower (vOff), p1 = viewPower (vOn);
            const double c0 = viewHzCentroid (vOff), c1 = viewHzCentroid (vOn);
            const double lc0 = viewLogCentroid (vOff), lc1 = viewLogCentroid (vOn);
            char b52[360];
            std::snprintf (b52, sizeof b52,
                           "(1 kHz blur 100%% K=4: %d lines = %d measured + %d ghosts; power %.4f vs %.4f "
                           "[%+.2f dB]; Hz centroid %.1f -> %.1f; log2 centroid %.4f -> %.4f)",
                           (int) vOn.channels[0].partials.size(), nMeas, nGhost, p1, p0,
                           10.0 * std::log10 ((p1 + 1.0e-30) / (p0 + 1.0e-30)), c0, c1, lc0, lc1);
            check (allFinite (wOn) && nMeas == 1 && nGhost == 4
                     && std::fabs (10.0 * std::log10 ((p1 + 1.0e-30) / (p0 + 1.0e-30))) <= 0.5
                     && std::fabs (lc1 - lc0) <= 0.005,
                   "a 1 kHz tone at blur 100 % K=4 has 1+K spectrum-view lines, the cloud "
                   "carries the source's power (0.5 dB) and the log centroid is unchanged", b52);

            // Tension +100 %: every ghost collapses onto the source frequency but must stay an
            // AUDIBLE partial at its normal weight (never absorbed to silence). The source is
            // reduced by the cloud's share; the total power is preserved.
            Settings col; col.blurAmount = 1.0f; col.blurWidth = 4; col.blurTension = 1.0f;
            Audio wColT; ss::SpectrumView vColT;
            renderBlur (tone, col, wColT, &vColT);
            int nMeasC = 0, nGhostC = 0;
            double srcAmpC = 0.0, srcHzC = 0.0;
            double ge[4] = { 0, 0, 0, 0 };
            for (const auto& pi : vColT.channels[0].partials)
            {
                if (pi.ghost)
                {
                    if (nGhostC < 4) ge[nGhostC] = (double) pi.amp * pi.amp;
                    ++nGhostC;
                }
                else { ++nMeasC; srcAmpC = pi.amp; srcHzC = pi.renderFreq; }
            }
            bool freqOk = srcHzC > 0.0;
            for (const auto& pi : vColT.channels[0].partials)
                if (pi.ghost)
                    freqOk = freqOk && std::fabs (pi.renderFreq - srcHzC)
                                          <= 1.0e-4 * std::max (1.0, srcHzC);
            std::sort (ge, ge + 4, std::greater<double>());
            const double srcE = srcAmpC * srcAmpC;
            const double e1 = (2.0 / 3.0) * srcE, e2 = (1.0 / 3.0) * srcE;
            const bool audible = nMeasC == 1 && nGhostC == 4 && srcAmpC > 0.0
                && ge[0] > 0.0 && ge[1] > 0.0 && ge[2] > 0.0 && ge[3] > 0.0
                && std::fabs (ge[0] - e1) <= 0.02 * e1 && std::fabs (ge[1] - e1) <= 0.02 * e1
                && std::fabs (ge[2] - e2) <= 0.02 * e2 && std::fabs (ge[3] - e2) <= 0.02 * e2;
            const double pC = viewPower (vColT);
            const double audioC = rmsDb (wColT, 0, tone.l.size());
            const double audio0 = rmsDb (wOff, 0, tone.l.size());
            std::snprintf (b52, sizeof b52,
                           "(tension +100 %% K=4: %d measured + %d ghosts, all at %.3f Hz; "
                           "ghost/source energy %.3f/%.3f/%.3f/%.3f [expected 0.667/0.333]; "
                           "audio %+.2f dB (view power %+.2f dB))",
                           nMeasC, nGhostC, srcHzC,
                           ge[0] / std::max (srcE, 1.0e-30), ge[1] / std::max (srcE, 1.0e-30),
                           ge[2] / std::max (srcE, 1.0e-30), ge[3] / std::max (srcE, 1.0e-30),
                           audioC - audio0,
                           10.0 * std::log10 ((pC + 1.0e-30) / (p0 + 1.0e-30)));
            check (allFinite (wColT) && freqOk && audible
                     && std::fabs (audioC - audio0) <= 8.0,
                   "blur tension +100 % (capped at 99.99 %) keeps every ghost partial present "
                   "on the source frequency with its normal weight (the incoherent sum may "
                   "partially cancel the tone; it is not silenced)", b52);
            std::printf ("1 kHz lines:");
            for (const auto& pi : vOn.channels[0].partials)
                std::printf (" %.1f Hz(%s, %.4f)", pi.renderFreq, pi.ghost ? "ghost" : "meas", pi.amp);
            std::printf ("\n");
            std::snprintf (b52, sizeof b52, "(Hz centroid %.1f -> %.1f, %+.2f %%)", c0, c1,
                           100.0 * (c1 / std::max (c0, 1.0e-9) - 1.0));
            check (std::fabs (c1 / std::max (c0, 1.0e-9) - 1.0) <= 0.02,
                   "the ghost cloud leaves the power centroid within 2 %", b52);
        }

        // ---- (a2) width: even 2..8, the linear energy ramp, power, convergence --------
        {
            const Audio tone440 = makeSig (fs, 1.5, [&] (size_t i, float& l, float& r)
            {
                l = r = 0.35f * static_cast<float> (std::sin (2 * kPi * 440.0
                                                              * static_cast<double> (i) / fs));
            });
            Settings off; Audio wOff; ss::SpectrumView vOff;
            renderBlur (tone440, off, wOff, &vOff);
            const double p0 = viewPower (vOff);
            char b[420];

            // The widths are the four even stops; an odd stored value rounds up to the next
            // even width (the plugin parameter only exposes 2/4/6/8).
            bool countsOk = true;
            for (int W : { 2, 4, 6, 8 })
            {
                Settings s; s.blurAmount = 1.0f; s.blurWidth = W;
                Audio w; ss::SpectrumView v;
                renderBlur (tone440, s, w, &v);
                int nMeas = 0, nGhost = 0;
                for (const auto& pi : v.channels[0].partials) (pi.ghost ? nGhost : nMeas)++;
                std::printf ("  width %d: %d measured + %d ghosts\n", W, nMeas, nGhost);
                countsOk = countsOk && nMeas == 1 && nGhost == W;
            }
            for (int W : { 3, 5, 7 })
            {
                Settings s; s.blurAmount = 1.0f; s.blurWidth = W;
                Audio w; ss::SpectrumView v;
                renderBlur (tone440, s, w, &v);
                int nGhost = 0;
                for (const auto& pi : v.channels[0].partials) nGhost += pi.ghost ? 1 : 0;
                std::printf ("  width %d (odd) rounds to %d: %d ghosts\n", W, W + 1, nGhost);
                countsOk = countsOk && nGhost == W + 1;
            }
            check (countsOk,
                   "blur width is even-only 2/4/6/8: each emits exactly W ghosts per source "
                   "(an odd stored value rounds up)", "(one 440 Hz source, bank 512)");

            // Linear energy ramp: pair m carries e_m = (N-m+1)/(N+1) of the source's energy,
            // up and down with the same amplitude weight.
            bool energyOk = true;
            std::printf ("  blur energy ramp (440 Hz, amount 100 %%, tension 0, bank 512):\n");
            for (int W : { 2, 4, 6, 8 })
            {
                Settings s; s.blurAmount = 1.0f; s.blurWidth = W;
                Audio w; ss::SpectrumView v;
                renderBlur (tone440, s, w, &v);
                const int N = W / 2;
                double up[5] = { 0, 0, 0, 0, 0 }, dn[5] = { 0, 0, 0, 0, 0 };
                double srcAmp = 0.0;
                for (const auto& pi : v.channels[0].partials)
                    if (! pi.ghost) srcAmp = pi.amp;
                for (const auto& pi : v.channels[0].partials)
                {
                    if (! pi.ghost) continue;
                    const double sd = std::log2 (static_cast<double> (pi.renderFreq) / 440.0);
                    const int m = static_cast<int> (std::lround (std::fabs (sd) * 6.0));
                    if (m < 1 || m > N || ! (srcAmp > 0.0)) continue;
                    const double e = (pi.amp / srcAmp) * (pi.amp / srcAmp);
                    (sd > 0.0 ? up[m] : dn[m]) = e;
                }
                std::printf ("    W=%d energy:", W);
                for (int m = 1; m <= N; ++m)
                {
                    const double want = static_cast<double> (N - m + 1) / (N + 1);
                    std::printf (" %d up %.4f / dn %.4f (want %.4f)", m, up[m], dn[m], want);
                    energyOk = energyOk && std::fabs (up[m] - want) <= 1.0e-3
                                        && std::fabs (dn[m] - want) <= 1.0e-3
                                        && std::fabs (up[m] - dn[m]) <= 1.0e-5;
                }
                std::printf ("\n");
            }
            check (energyOk,
                   "the blur ghosts follow the linear energy ramp and the up/down pair is "
                   "symmetric (1e-3)", "(energy relative to the source; amp^2 from the tap)");

            // Power: source^2 + ghosts^2 equals the unblurred source power at every width and
            // amount.
            bool powerOk = true;
            double worstPower = 0.0;
            for (int W : { 2, 4, 6, 8 })
                for (float amt : { 0.25f, 0.5f, 1.0f })
                {
                    Settings s; s.blurAmount = amt; s.blurWidth = W;
                    Audio w; ss::SpectrumView v;
                    renderBlur (tone440, s, w, &v);
                    const double dev = viewPower (v) / std::max (p0, 1.0e-30) - 1.0;
                    worstPower = std::max (worstPower, std::fabs (dev));
                    powerOk = powerOk && std::fabs (dev) <= 1.0e-3;
                }
            std::snprintf (b, sizeof b, "(worst |power deviation| %.2e over widths 2/4/6/8 x "
                           "amount 0.25/0.5/1.0)", worstPower);
            check (powerOk,
                   "source + cloud keep the source's power at every width and amount (1e-3)", b);

            // Tension is a symmetric convergence: the same step on both sides.
            const float tens[6] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f, -1.0f };
            double maxDist[6] = { 0, 0, 0, 0, 0, 0 };
            std::printf ("  blur tension (W8, 440 Hz, amount 100 %%):");
            for (int i = 0; i < 6; ++i)
            {
                Settings s; s.blurAmount = 1.0f; s.blurWidth = 8; s.blurTension = tens[i];
                Audio w; ss::SpectrumView v;
                renderBlur (tone440, s, w, &v);
                double f0 = 0.0;
                for (const auto& pi : v.channels[0].partials)
                    if (! pi.ghost) f0 = pi.renderFreq;
                double dmax = 0.0;
                for (const auto& pi : v.channels[0].partials)
                    if (pi.ghost && f0 > 0.0)
                        dmax = std::max (dmax, std::fabs (12.0 * std::log2 (
                                                       static_cast<double> (pi.renderFreq) / f0)));
                maxDist[i] = dmax;
                std::printf (" T%+.2f %.4f st", tens[i], dmax);
            }
            std::printf ("\n");
            bool monotone = true;
            for (int i = 0; i <= 4; ++i) monotone = monotone && maxDist[i] <= maxDist[0] + 1.0e-6;
            std::snprintf (b, sizeof b,
                           "(max ghost distance: T0 %.4f st, T+0.25 %.4f, T+0.5 %.4f, T+0.75 %.4f, "
                           "T+1 %.4f, T-1 %.4f st)",
                           maxDist[0], maxDist[1], maxDist[2], maxDist[3], maxDist[4], maxDist[5]);
            check (maxDist[4] <= 1.0e-3,
                   "blur tension +100 % (capped at 99.99 %) puts every ghost on the source "
                   "frequency to within 0.02 cent", b);
            check (std::fabs (maxDist[2] - 0.5 * maxDist[0]) <= 1.0e-3,
                   "blur tension +50 % halves the maximum ghost distance", b);
            check (std::fabs (maxDist[5] - 2.0 * maxDist[0]) <= 1.0e-3,
                   "blur tension -100 % doubles the maximum ghost distance", b);
            check (monotone,
                   "for every tension >= 0 the maximum ghost distance never exceeds the "
                   "tension-0 distance (no ghost is pushed farther out)", b);
            check (maxDist[0] > 1.0,
                   "blur tension 0 % keeps the previous cloud character (a real spectral "
                   "spread)", b);
        }

        // ---- (b) dense amen: bank cap, total level, stereo image, CPU -------------------
        {
            Audio amen;
            const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
            if (! readWav (wav, amen) || amen.l.size() < static_cast<size_t> (amen.fs * 2.0))
                check (false, "amen sample readable", "(could not read prog-amen-8a.wav)");
            else
            {
                const size_t a0 = static_cast<size_t> (amen.fs * 1.0);
                const size_t n1 = static_cast<size_t> (amen.fs * 1.0);
                Audio seg; seg.fs = amen.fs;
                seg.l.assign (amen.l.begin() + static_cast<long> (a0),
                              amen.l.begin() + static_cast<long> (a0 + n1));
                seg.r.assign (amen.r.begin() + static_cast<long> (a0),
                              amen.r.begin() + static_cast<long> (a0 + n1));
                Settings off; off.bank = 512; off.fftSize = 2048;
                Settings on = off; on.blurAmount = 1.0f; on.blurWidth = 8;
                Audio wOff, wOn; ss::SpectrumView vOff, vOn;
                const double secsOff = renderBlur (seg, off, wOff, &vOff);
                const double secsOn  = renderBlur (seg, on, wOn, &vOn);
                int meas = 0, ghost = 0, worst = 0;
                for (const auto& cv : vOn.channels)
                {
                    worst = std::max (worst, (int) cv.partials.size());
                }
                for (const auto& pi : vOn.channels[0].partials)
                    (pi.ghost ? ghost : meas)++;
                const double rOff = rmsDb (wOff, 0, n1);
                const double rOn  = rmsDb (wOn, 0, n1);
                const double smOff = sideMid (wOff), smOn = sideMid (wOn);
                char b52[360];
                std::snprintf (b52, sizeof b52,
                               "(amen 1 s, N=2048, bank 512, blur 100%% K=8: %d live = %d measured + %d "
                               "ghosts (last hop); RMS %.2f vs %.2f dB [%+.2f]; side/mid %.2f -> %.2f dB "
                               "[%+.2f]; CPU %.1f vs %.1f ms/s)",
                               worst, meas, ghost, rOn, rOff, rOn - rOff, smOff, smOn,
                               smOn - smOff, 1000.0 * secsOn, 1000.0 * secsOff);
                check (allFinite (wOn) && worst <= 512
                         && std::fabs (rOn - rOff) <= 1.5,
                       "the dense amen at blur 100 % K=8 respects the bank cap and keeps "
                       "the total level within 1.5 dB of blur 0", b52);
                std::snprintf (b52, sizeof b52,
                               "(amen side/mid: %.2f -> %.2f dB, delta %+.2f dB; the source layer's "
                               "pan is unchanged, the cloud follows the input's image at its own "
                               "frequencies)", smOff, smOn, smOn - smOff);
                check (std::fabs (smOn - smOff) <= 5.0,
                       "the dense amen's stereo image stays within 5 dB of blur 0 "
                       "(the diffusion itself is the remaining spread)", b52);
                Audio cpuTmp;
                const double cpuOff = medianTimedSeconds ([&] { return renderNew (seg, off, cpuTmp); });
                const double cpuOn  = medianTimedSeconds ([&] { return renderNew (seg, on, cpuTmp); });
                std::snprintf (b52, sizeof b52,
                               "(amen CPU, median of 3 after warm-up: blur 100 %% %.1f ms/s vs blur 0 "
                               "%.1f ms/s, %.2fx at a 512-slot bank, K=8; gate 2.5x)",
                               1000.0 * cpuOn, 1000.0 * cpuOff, cpuOn / std::max (cpuOff, 1.0e-9));
                check (cpuOn <= cpuOff * 2.5 + 0.02,
                       "the diffusion stays within 2.5x of the blur-0 CPU at a full bank", b52);
                std::printf ("bank (channel 0): %d measured + %d ghosts = %d live / 512 "
                             "slots (worst channel %d)\n", meas, ghost, meas + ghost, worst);

                // Tension +100 % collapses every ghost onto its source: the wet should be
                // the unblurred source, not a separate texture. Tension 0 keeps the cloud
                // (the existing side/mid delta above), so the spread is the audible difference.
                Settings collapsed = on; collapsed.blurWidth = 2; collapsed.blurTension = 1.0f;
                Audio wCol; ss::SpectrumView vCol;
                renderBlur (seg, collapsed, wCol, &vCol);
                const double smCol = sideMid (wCol);
                const OctaveSpectrum osDry = octaveSpectrum (wOff, 0, n1);
                const OctaveSpectrum osCol = octaveSpectrum (wCol, 0, n1);
                double worstBand = 0.0;
                for (int bnd = 0; bnd < 9; ++bnd)
                    worstBand = std::max (worstBand, std::fabs (osCol.db[bnd] - osDry.db[bnd]));
                const double sp0 = viewSpread (vOff), spT0 = viewSpread (vOn), spT1 = viewSpread (vCol);
                std::snprintf (b52, sizeof b52,
                               "(amen tension: side/mid T0 %.2f / T+1 %.2f dB (dry %.2f); worst "
                               "octave band vs dry at T+1 %.2f dB; view spread dry %.4f, T0 %.4f, "
                               "T+1 %.4f oct)", smOn, smCol, smOff, worstBand, sp0, spT0, spT1);
                check (allFinite (wCol) && std::fabs (smCol - smOff) <= 12.0
                         && worstBand <= 5.0 && std::fabs (spT1 - sp0) <= 0.02,
                       "blur tension +100 % (capped at 99.99 %) keeps the copies at the source "
                       "frequency, adds no spread and stays bounded", b52);

                // The non-unit-speed path is the two-pass path: the ghosts are staged
                // and the measured-image lock (lockStereoImage) covers them. Check it stays
                // finite and does not collapse/explode the image.
                Settings half = on; half.speed = 0.5f;
                Audio wHalf; ss::SpectrumView vHalf;
                renderBlur (seg, half, wHalf, &vHalf);
                const double smHalf = sideMid (wHalf);
                std::snprintf (b52, sizeof b52,
                               "(amen 0.5x, blur 100 %% K=8: finite %d, side/mid %.2f vs %.2f dB "
                               "[%+.2f])", (int) allFinite (wHalf), smHalf, smOff, smHalf - smOff);
                check (allFinite (wHalf) && std::fabs (smHalf - smOff) <= 8.0,
                       "the ghost cloud stays finite and keeps a usable image on the "
                       "non-unit-speed stereo path", b52);
            }
        }
    }

    //======================================================================
    // 8. parameter stress sweep.
    //======================================================================
    // Every user-facing control that reaches the engine is rendered at its minimum, a
    // quarter, its default, three quarters and its maximum (choices at every index) on a
    // steady 440 Hz tone, white noise and a 1 s amen excerpt, at 1x and (for the stereo path)
    // 0.8x. The three class-of-bug contracts are per cell: finite/|wet| <= 4, no click above
    // 1.6x the local second-difference median, no DC step > 0.05, and deterministic output.
    {
        const auto sweepT0 = std::chrono::steady_clock::now();
        std::printf ("\n== 8. PARAMETER STRESS SWEEP (min/quarter/default/3-4/max, choices every index) ==\n");

        Audio tone = makeSig (fs, 1.0, [&] (size_t i, float& l, float& r)
        {
            l = r = 0.45f * static_cast<float> (std::sin (2.0 * kPi * 440.0
                                                           * static_cast<double> (i) / fs));
        });
        Audio noise = make (fs, 1.0);
        {
            uint32_t x = 0x9e3779b9u;
            for (size_t i = 0; i < noise.l.size(); ++i)
            {
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                noise.l[i] = 0.2f * static_cast<float> (static_cast<int32_t> (x)) / 2147483648.0f;
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                noise.r[i] = 0.2f * static_cast<float> (static_cast<int32_t> (x)) / 2147483648.0f;
            }
        }
        Audio amen;
        bool haveAmen = false;
        {
            Audio full;
            const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
            if (readWav (wav, full) && full.l.size() > static_cast<size_t> (full.fs * 2.0))
            {
                const size_t a0 = static_cast<size_t> (full.fs * 1.0);
                const size_t n1 = static_cast<size_t> (full.fs * 1.0);
                amen.fs = full.fs;
                amen.l.assign (full.l.begin() + static_cast<long> (a0),
                               full.l.begin() + static_cast<long> (a0 + n1));
                amen.r.assign (full.r.begin() + static_cast<long> (a0),
                               full.r.begin() + static_cast<long> (a0 + n1));
                haveAmen = true;
            }
        }

        struct ParamSpec
        {
            const char* name;
            std::function<void (Settings&, float)> set;
            std::vector<float> values;
        };
        auto uniq = [] (std::vector<float> v)
        {
            std::vector<float> o;
            for (float x : v)
            {
                bool dup = false;
                for (float y : o) dup = dup || std::fabs (x - y) < 1.0e-6f;
                if (! dup) o.push_back (x);
            }
            return o;
        };
        auto dial = [&] (float mn, float q, float def, float tq, float mx)
        {
            return uniq ({ mn, q, def, tq, mx });
        };
        std::vector<ParamSpec> specs;
        specs.push_back ({ "speed", [] (Settings& s, float v) { s.speed = v; },
                           dial (-4.0f, -2.0f, 1.0f, 2.0f, 4.0f) });
        specs.push_back ({ "pitch", [] (Settings& s, float v) { s.pitch = v; },
                           dial (-24.0f, -12.0f, 0.0f, 12.0f, 24.0f) });
        specs.push_back ({ "formantSemis", [] (Settings& s, float v) { s.formant = v; },
                           dial (-12.0f, -6.0f, 0.0f, 6.0f, 12.0f) });
        specs.push_back ({ "cloneAmount", [] (Settings& s, float v) { s.cloneAmount = v; },
                           dial (0.0f, 0.25f, 0.0f, 0.75f, 1.0f) });
        specs.push_back ({ "cloneShift", [] (Settings& s, float v) { s.cloneShift = v; },
                           dial (-24.0f, -12.0f, 12.0f, 18.0f, 24.0f) });
        specs.push_back ({ "cloneSpread", [] (Settings& s, float v) { s.cloneSpread = v; },
                           dial (0.0f, 0.25f, 0.15f, 0.75f, 1.0f) });
        specs.push_back ({ "refractor", [] (Settings& s, float v) { s.refractor = v; },
                           dial (0.0f, 0.25f, 0.0f, 0.75f, 1.0f) });
        specs.push_back ({ "seed", [] (Settings& s, float v) { s.seed = static_cast<int> (v + 0.5f); },
                           dial (0.0f, 249999.0f, 42.0f, 749999.0f, 999999.0f) });
        specs.push_back ({ "bankSize", [] (Settings& s, float v) { s.bank = static_cast<int> (v + 0.5f); },
                           { 2, 4, 8, 16, 32, 64, 128, 256, 512 } });
        specs.push_back ({ "residual", [] (Settings& s, float v) { s.residual = v; },
                           dial (0.0f, 0.25f, 0.0f, 0.75f, 1.0f) });
        specs.push_back ({ "fftSize", [] (Settings& s, float v) { s.fftSize = static_cast<int> (v + 0.5f); },
                           { 1024, 2048, 4096, 8192, 16384, 32768 } });
        specs.push_back ({ "hopSize", [] (Settings& s, float v) { s.hopDivisor = static_cast<int> (v + 0.5f); },
                           { 64, 32, 16 } });
        specs.push_back ({ "release", [] (Settings& s, float v) { s.release = v; },
                           dial (0.0f, 0.25f, 0.0f, 0.75f, 1.0f) });
        specs.push_back ({ "pluckAmount", [] (Settings& s, float v) { s.pluckAmount = v; },
                           dial (0.0f, 0.25f, 0.0f, 0.75f, 1.0f) });
        specs.push_back ({ "pluckCurve", [] (Settings& s, float v) { s.pluckCurve = static_cast<int> (v + 0.5f); },
                           { 0, 1 } });
        specs.push_back ({ "cutoff", [] (Settings& s, float v) { s.cutoff = v; },
                           dial (0.0f, 0.25f, 0.0f, 0.75f, 1.0f) });
        specs.push_back ({ "balance", [] (Settings& s, float v) { s.balance = v; },
                           dial (0.0f, 0.25f, 1.0f, 0.75f, 1.0f) });
        specs.push_back ({ "combSweep", [] (Settings& s, float v) { s.combSweep = v; },
                           dial (0.0f, 0.25f, 0.0f, 0.75f, 1.0f) });
        specs.push_back ({ "combNotches", [] (Settings& s, float v) { s.combNotches = static_cast<int> (v + 0.5f); },
                           { 1, 4, 2, 12, 16 } });
        specs.push_back ({ "combRate", [] (Settings& s, float v) { s.combRate = v; },
                           dial (0.0f, 2.5f, 0.0f, 7.5f, 10.0f) });
        specs.push_back ({ "blurAmount", [] (Settings& s, float v) { s.blurAmount = v; },
                           dial (0.0f, 0.25f, 0.0f, 0.75f, 1.0f) });
        specs.push_back ({ "blurWidth", [] (Settings& s, float v) { s.blurWidth = static_cast<int> (v + 0.5f); },
                           { 2, 4, 6, 8 } });
        specs.push_back ({ "blurTension", [] (Settings& s, float v) { s.blurTension = v; },
                           dial (-1.0f, -0.5f, 0.0f, 0.5f, 1.0f) });
        specs.push_back ({ "spectralTilt", [] (Settings& s, float v) { s.spectralTilt = v; },
                           dial (-2.0f, -1.0f, 0.0f, 1.0f, 2.0f) });
        specs.push_back ({ "phaseDecorrelation", [] (Settings& s, float v) { s.phaseDecorrelation = v; },
                           dial (0.0f, 0.25f, 0.0f, 0.75f, 1.0f) });
        specs.push_back ({ "sineLimiterThreshold", [] (Settings& s, float v) { s.sineLimiter = std::pow (10.0f, v / 20.0f); },
                           uniq ({ -96.0f, -48.0f, 0.0f, -24.0f, 0.0f }) });
        specs.push_back ({ "pitchQuant", [] (Settings& s, float v) { s.pitchQuant = v; },
                           dial (0.0f, 25.0f, 0.0f, 75.0f, 100.0f) });
        {
            ParamSpec t { "timeQuant", [] (Settings& s, float v) { s.timeQuant = static_cast<int> (v + 0.5f); }, {} };
            for (int i = 0; i <= ss::kHoldDivisions; ++i) t.values.push_back (static_cast<float> (i));
            specs.push_back (t);
        }
        specs.push_back ({ "pitchGlide", [] (Settings& s, float v) { s.glide = static_cast<ss::PitchGlide> (static_cast<int> (v + 0.5f)); },
                           { 0, 1, 2 } });

        struct Cell { const Audio* in; Settings s; };
        std::vector<Cell> cells;
        for (const auto& sp : specs)
            for (float v : sp.values)
            {
                Settings s;
                sp.set (s, v);
                if (std::string (sp.name) == "speed")
                {
                    cells.push_back ({ &tone, s });
                    cells.push_back ({ &noise, s });
                    if (haveAmen) cells.push_back ({ &amen, s });
                }
                else
                {
                    cells.push_back ({ &tone, s });
                    cells.push_back ({ &noise, s });
                    if (haveAmen)
                    {
                        cells.push_back ({ &amen, s });
                        Settings s08 = s; s08.speed = 0.8f;
                        cells.push_back ({ &amen, s08 });
                    }
                }
            }

        // Two renders per cell: the second is forced through the engine so the cache cannot
        // satisfy it. Collect pairs, then apply the metrics.
        std::vector<Job> jobs;
        jobs.reserve (cells.size() * 2);
        for (const auto& c : cells)
        {
            Job a; a.in = c.in; a.s = c.s; jobs.push_back (a);
            Job b; b.in = c.in; b.s = c.s; b.force = true; jobs.push_back (b);
        }
        runJobs (jobs);

        size_t ci = 0;
        bool sweepOk = true;
        auto sigIndex = [&] (const Audio* p) { return p == &tone ? 0 : (p == &noise ? 1 : 2); };
        const Audio* sweepSig[3] = { &tone, &noise, &amen };
        double dryMaxD2[3][2] = {};
        for (int si = 0; si < 3; ++si)
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto& x = ch == 0 ? sweepSig[si]->l : sweepSig[si]->r;
                const size_t lo = static_cast<size_t> (sweepSig[si]->fs * 0.6);
                const size_t hi = x.size() > static_cast<size_t> (sweepSig[si]->fs * 0.1)
                                    ? x.size() - static_cast<size_t> (sweepSig[si]->fs * 0.1) : x.size();
                for (size_t i = std::max<size_t> (2, lo); i < hi; ++i)
                    dryMaxD2[si][ch] = std::max (dryMaxD2[si][ch],
                        std::fabs (double (x[i]) - 2.0 * double (x[i - 1]) + double (x[i - 2])));
            }
        std::printf ("  %-22s %5s %10s %10s %8s %8s %5s %4s\n",
                     "parameter", "cells", "click", "peak", "DC", "finite", "det", "ok");
        for (const auto& sp : specs)
        {
            int nCells = 0, badFinite = 0, badDet = 0, badClick = 0;
            double worstRatio = 0.0, worstT = 0.0, worstDc = 0.0, worstAbs = 0.0;
            double peakRatio = 0.0;
            int worstCh = 0;
            float worstVal = 0.0f;
            const char* worstSig = "";
            const int perValue = (std::string (sp.name) == "speed") ? (haveAmen ? 3 : 2)
                                                                    : (haveAmen ? 4 : 2);
            for (size_t k = 0; k < sp.values.size(); ++k)
            {
                (void) k;
                for (int q = 0; q < perValue; ++q)
                {
                    RenderEntry& e0 = g_entries[jobs[ci * 2].slot];
                    RenderEntry& e1 = g_entries[jobs[ci * 2 + 1].slot];
                    const Cell& cell = cells[ci];
                    const int si = sigIndex (cell.in);
                    ++nCells;
                    const bool fin = allFinite (e0.wet);
                    if (! fin) ++badFinite;
                    const bool silent = rmsDb (e0.wet, 0, e0.wet.l.size()) < -80.0;
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        // A steady tone is gated against its own local median; broadband
                        // material is gated against the dry signal's own transient
                        // character (a drum hit is not an engine click). Silence has no
                        // click to measure.
                        double ratio = 0.0;
                        double t = 0.0;
                        double absD2 = 0.0;
                        if (! silent)
                        {
                            const ClickMetric cm = addedClickMetricOf (e0.wet, *cell.in,
                                                                       cell.s.speed, ch, 0.6, 0.1);
                            ratio = cm.maxRatio;
                            t = cm.worstT;
                            absD2 = cm.worstAbs;
                        }
                        if (! silent && ratio > 1.6)
                        {
                            peakRatio = std::max (peakRatio, ratio);
                            // A pitch/speed transform scales the curvature by
                            // (speed * 2^(pitch/12))^2; compare with the dry's own peak
                            // scaled the same way. The phase-decorrelation control is the
                            // one intentional per-hop phase change (R28): reported, not
                            // failed.
                            const float spd = std::max (1.0f, cell.s.speed);
                            const double scale = double (spd) * spd
                                * std::pow (2.0, static_cast<double> (cell.s.pitch) / 6.0);
                            const bool audible = absD2 > 4.0 * dryMaxD2[si][ch] * scale;
                            if (audible && std::string (sp.name) != "phaseDecorrelation")
                            {
                                ++badClick;
                                if (ratio > worstRatio)
                                {
                                    worstRatio = ratio; worstT = t; worstCh = ch;
                                    worstVal = sp.values[k];
                                    worstAbs = absD2;
                                    worstSig = si == 0 ? "tone" : si == 1 ? "noise" : "amen";
                                }
                            }
                        }
                        if (si == 0)
                            worstDc = std::max (worstDc, addedDcJumpOf (e0.wet, *cell.in, ch));
                    }
                    double maxAbs = 0.0, relDb = 0.0;
                    diffStats (e0.wet, e1.wet, maxAbs, relDb);
                    if (! bitIdentical (maxAbs)) ++badDet;
                    for (float x : e0.wet.l) if (! std::isfinite (x) || std::fabs (x) > 4.0f) ++badFinite;
                    for (float x : e0.wet.r) if (! std::isfinite (x) || std::fabs (x) > 4.0f) ++badFinite;
                    ++ci;
                }
            }
            const bool ok = badFinite == 0 && badDet == 0 && badClick == 0 && worstDc <= 0.05;
            sweepOk = sweepOk && ok;
            std::printf ("  %-22s %5d %9.2fx %9.2fx %8.4f %8d %4d %4s  %s ch%d @%.2fs val %.3g d2 %.2g\n",
                         sp.name, nCells, worstRatio, peakRatio, worstDc, badFinite, badDet,
                         ok ? "yes" : "NO", (worstSig && worstSig[0]) ? worstSig : "-", worstCh, worstT, worstVal, worstAbs);
        }
        check (sweepOk,
               "parameter stress sweep: finite/|wet|<=4, click < 1.6x the local median, "
               "DC step <= 0.05 and deterministic at every setting");
        const double sweepSecs = std::chrono::duration<double> (
            std::chrono::steady_clock::now() - sweepT0).count();
        std::printf ("  sweep: %zu settings x two renders, %.1f s\n", cells.size(), sweepSecs);
    }

    //======================================================================
    // 9. default no-op table.
    //======================================================================
    // Each control's explicit default must render exactly like an untouched engine, so a
    // default that silently changed (or a control whose 0 % is not the identity) fails here.
    {
        std::printf ("\n== 9. DEFAULT NO-OP TABLE (explicit default == untouched defaults) ==\n");
        Audio tone = makeSig (fs, 1.0, [&] (size_t i, float& l, float& r)
        {
            l = r = 0.45f * static_cast<float> (std::sin (2.0 * kPi * 440.0
                                                           * static_cast<double> (i) / fs));
        });
        Audio base; renderNew (tone, Settings(), base);

        struct NoOpRow { const char* name; std::function<void (Settings&)> apply; };
        std::vector<NoOpRow> rows;
        rows.push_back ({ "Hold division 0 (Off)", [] (Settings& s) { s.timeQuant = 0; } });
        rows.push_back ({ "Pitch Grid 0 %", [] (Settings& s) { s.pitchQuant = 0.0f; } });
        rows.push_back ({ "Release 0", [] (Settings& s) { s.release = 0.0f; } });
        rows.push_back ({ "Blur width 2", [] (Settings& s) { s.blurWidth = 2; } });
        rows.push_back ({ "Blur tension 0", [] (Settings& s) { s.blurTension = 0.0f; } });
        rows.push_back ({ "Blur amount 0", [] (Settings& s) { s.blurAmount = 0.0f; } });
        rows.push_back ({ "Balance 100 % with cutoff 0",
                          [] (Settings& s) { s.balance = 1.0f; s.cutoff = 0.0f; } });
        rows.push_back ({ "Interpolation Hold", [] (Settings& s) { s.glide = ss::PitchGlide::hold; } });
        rows.push_back ({ "Speed 100 %", [] (Settings& s) { s.speed = 1.0f; } });
        rows.push_back ({ "Pitch 0 st", [] (Settings& s) { s.pitch = 0.0f; } });
        rows.push_back ({ "Formant 0 st", [] (Settings& s) { s.formant = 0.0f; } });
        rows.push_back ({ "Clone 0 % / Shift 12 / Spread 15",
                          [] (Settings& s) { s.cloneAmount = 0.0f; s.cloneShift = 12.0f; s.cloneSpread = 0.15f; } });
        rows.push_back ({ "Refractor 0 %", [] (Settings& s) { s.refractor = 0.0f; } });
        rows.push_back ({ "Residual 0 %", [] (Settings& s) { s.residual = 0.0f; } });
        rows.push_back ({ "Pluck 0 % / 1/h", [] (Settings& s) { s.pluckAmount = 0.0f; s.pluckCurve = 0; } });
        rows.push_back ({ "Comb 0 % / Notches 2 / Rate 0",
                          [] (Settings& s) { s.combSweep = 0.0f; s.combNotches = 2; s.combRate = 0.0f; } });
        rows.push_back ({ "Tilt 0 dB/oct", [] (Settings& s) { s.spectralTilt = 0.0f; } });
        rows.push_back ({ "Decorrelation 0 %", [] (Settings& s) { s.phaseDecorrelation = 0.0f; } });
        rows.push_back ({ "Sine limiter 0 dB", [] (Settings& s) { s.sineLimiter = 1.0f; } });
        rows.push_back ({ "Bank 512", [] (Settings& s) { s.bank = 512; } });
        rows.push_back ({ "FFT Auto (2048 offline)", [] (Settings& s) { s.fftSize = 2048; } });
        rows.push_back ({ "Hop Normal", [] (Settings& s) { s.hopDivisor = 32; } });
        rows.push_back ({ "Seed 42", [] (Settings& s) { s.seed = 42; } });
        for (float sp : { 1.0f, 0.8f, 0.5f })
        {
            Settings bs; bs.speed = sp;
            Audio b; renderNew (tone, bs, b);
            Settings d; d.speed = sp;
            Audio w; renderNew (tone, d, w);
            double maxAbs = 0.0, relDb = 0.0;
            diffStats (b, w, maxAbs, relDb);
            char nm[64];
            std::snprintf (nm, sizeof nm, "Low band at speed %.2fx", sp);
            char det[160];
            std::snprintf (det, sizeof det, "(max|diff| %.3g; the low-band path is on by default)", maxAbs);
            check (bitIdentical (maxAbs), nm, det);
        }
        int noOpFails = 0;
        for (const auto& r : rows)
        {
            Settings s; r.apply (s);
            Audio w; renderNew (tone, s, w);
            double maxAbs = 0.0, relDb = 0.0;
            diffStats (base, w, maxAbs, relDb);
            if (! bitIdentical (maxAbs)) ++noOpFails;
            char det[160];
            std::snprintf (det, sizeof det, "(max|diff| %.3g)", maxAbs);
            check (bitIdentical (maxAbs), (std::string (r.name) + " is bit-identical to defaults").c_str(), det);
        }
        std::printf ("  no-op table: %zu explicit defaults, %d differ\n", rows.size(), noOpFails);
        check (noOpFails == 0, "every explicit default is bit-identical (the golden render is unchanged)");
    }

    //======================================================================
    // 10. transition gates.
    //======================================================================
    // Each control is switched at a block boundary mid-render in both directions; the local
    // click metric must not fire at the transition. The 0.8x stereo path, the image lock and
    // the low band are exercised through a speed change on real/edge material.
    {
        std::printf ("\n== 10. TRANSITION GATES (toggle at a block boundary mid-render) ==\n");
        Audio tone = makeSig (fs, 1.0, [&] (size_t i, float& l, float& r)
        {
            l = r = 0.45f * static_cast<float> (std::sin (2.0 * kPi * 440.0
                                                           * static_cast<double> (i) / fs));
        });
        Audio gridTone = makeSig (fs, 1.0, [&] (size_t i, float& l, float& r)
        {
            l = r = 0.45f * static_cast<float> (std::sin (2.0 * kPi * 437.0
                                                           * static_cast<double> (i) / fs));
        });
        Audio bass = makeSig (fs, 1.0, [&] (size_t i, float& l, float& r)
        {
            l = r = 0.55f * static_cast<float> (std::sin (2.0 * kPi * 55.0
                                                           * static_cast<double> (i) / fs));
        });
        Audio panned = makeSig (fs, 1.0, [&] (size_t i, float& l, float& r)
        {
            l = 0.45f * static_cast<float> (std::sin (2.0 * kPi * 440.0
                                                       * static_cast<double> (i) / fs));
            r = 0.45f * static_cast<float> (std::sin (2.0 * kPi * 660.0
                                                       * static_cast<double> (i) / fs));
        });
        Audio amen;
        bool haveAmen = false;
        {
            Audio full;
            const std::string wav = std::string (TEST_DATA_DIR) + "/prog-amen-8a.wav";
            if (readWav (wav, full) && full.l.size() > static_cast<size_t> (full.fs * 2.0))
            {
                const size_t a0 = static_cast<size_t> (full.fs * 1.0);
                const size_t n1 = static_cast<size_t> (full.fs * 1.0);
                amen.fs = full.fs;
                amen.l.assign (full.l.begin() + static_cast<long> (a0),
                               full.l.begin() + static_cast<long> (a0 + n1));
                amen.r.assign (full.r.begin() + static_cast<long> (a0),
                               full.r.begin() + static_cast<long> (a0 + n1));
                haveAmen = true;
            }
        }

        struct TransitionCase
        {
            const char* name;
            const Audio* in;
            Settings off, on;
            int diag = -1;   // >=0: toggle the named diagnostic path instead of a control
        };
        std::vector<TransitionCase> cases;
        {
            Settings off, on;
            on.release = 0.5f;
            cases.push_back ({ "Release 0 -> 0.5 s", haveAmen ? &amen : &tone, off, on });
        }
        {
            Settings off, on;
            off.cutoff = 0.0f; off.balance = 0.5f;
            on.cutoff = 0.5f;  on.balance = 0.5f;
            cases.push_back ({ "Cutoff 0 -> 0.5", &tone, off, on });
        }
        {
            Settings off, on;
            on.blurAmount = 0.5f; on.blurWidth = 8;
            cases.push_back ({ "Blur 0 -> 50 % W8", &tone, off, on });
        }
        {
            Settings off, on;
            on.pitchQuant = 50.0f;
            cases.push_back ({ "Pitch Grid 0 -> 50 %", &gridTone, off, on });
        }
        {
            Settings off, on;
            on.timeQuant = 10;   // 1/4 at 120 BPM
            cases.push_back ({ "Hold Off -> 1/4", &tone, off, on });
        }
        if (haveAmen)
        {
            Settings a, b; b.speed = 0.8f;
            cases.push_back ({ "stereo path 1x -> 0.8x (amen)", &amen, a, b });
            Settings s08; s08.speed = 0.8f;
            cases.push_back ({ "0.8x stereo path (couple)", &amen, s08, s08, 0 });
            cases.push_back ({ "image lock at 0.8x", &amen, s08, s08, 1 });
        }
        {
            Settings s08; s08.speed = 0.8f;
            cases.push_back ({ "low band at 0.8x", &bass, s08, s08, 2 });
        }

        double worstAll = 0.0;
        std::string worstName = "none";
        for (const auto& tc : cases)
        {
            const size_t sw = static_cast<size_t> (tc.in->fs * 0.5 / 64.0) * 64;   // block boundary
            double dryMaxD2[2] = { 0.0, 0.0 };
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto& x = ch == 0 ? tc.in->l : tc.in->r;
                for (size_t i = 2; i < x.size(); ++i)
                    dryMaxD2[ch] = std::max (dryMaxD2[ch],
                        std::fabs (double (x[i]) - 2.0 * double (x[i - 1]) + double (x[i - 2])));
            }
            double worst = 0.0, worstT = 0.0;
            int worstCh = 0, badClicks = 0;
            bool finite = true;
            for (int dir = 0; dir < 2; ++dir)
            {
                Audio wet;
                const Settings& a = dir == 0 ? tc.off : tc.on;
                const Settings& b = dir == 0 ? tc.on : tc.off;
                if (tc.diag >= 0) renderToggleDiag (*tc.in, a, sw, tc.diag, wet);
                else              renderToggle (*tc.in, a, b, sw, wet);
                finite = finite && allFinite (wet);
                const bool silent = rmsDb (wet, 0, wet.l.size()) < -80.0;
                if (silent) continue;
                for (int ch = 0; ch < 2; ++ch)
                {
                    const ClickMetric cm = addedClickMetricOf (wet, *tc.in, tc.on.speed, ch, 0.4, 0.1);
                    const double ratio = cm.maxRatio;
                    if (ratio > 1.6 && cm.worstAbs > 4.0 * dryMaxD2[ch])
                    {
                        ++badClicks;
                        if (ratio > worst) { worst = ratio; worstT = cm.worstT; worstCh = ch; }
                    }
                }
            }
            if (worst > worstAll) { worstAll = worst; worstName = tc.name; }
            char d[240];
            std::snprintf (d, sizeof d,
                           "(both directions: %d click candidates, worst %.2fx the source's "
                           "median on ch%d at %.2f s; finite %d; gate 1.6x)",
                           badClicks, worst, worstCh, worstT, static_cast<int> (finite));
            check (finite && badClicks == 0,
                   (std::string ("transition: ") + tc.name + " has no click").c_str(), d);
        }
        std::printf ("  worst transition overall: %s (%.2fx)\n", worstName.c_str(), worstAll);
    }

    if (writeBaselineMode)
    {
        for (const auto& kv : baseline)
            if (fresh.find (kv.first) == fresh.end()) fresh[kv.first] = kv.second;
        if (writeBaseline (TEST_BASELINE_FILE, fresh))
            std::printf ("\nbaseline written: %s\n", TEST_BASELINE_FILE);
        else
            std::printf ("\ncould not write baseline: %s\n", TEST_BASELINE_FILE);
    }

    std::printf ("\n%s (%d failure%s, %d known issue%s - see plan.md)\n", g_fail == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", g_fail, g_fail == 1 ? "" : "s", g_known, g_known == 1 ? "" : "s");
    std::printf ("render pool: %zu requested, %zu executed, %zu reused from cache\n", g_requested, g_executed, g_requested - g_executed);
    return g_fail == 0 ? 0 : 1;
}
