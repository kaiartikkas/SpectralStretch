#pragma once

// SpectralEngine.h
// ----------------------------------------------------------------------------
// Sinusoidal-model resynthesis engine for SpectralStretch.
// Plain C++17, no JUCE dependency (so it can be unit-tested on its own).
//
// Pipeline (per channel):
//   input -> circular history buffer
//   every hop: centred Hann FFT frame -> peak picking -> partial tracking
//              -> per-partial amplitude ramp + phase-locked rotor
//   per sample: bank of complex rotors (SIMD) [+ optional noise layer]
//   short (~5 ms) analysis at the same centre keeps the sines' energy locked to the
//   source's true short-time envelope (no pre-echo, crisp attacks)
// ----------------------------------------------------------------------------

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <vector>

#if defined(__AVX2__)
 #include <immintrin.h>
#endif

namespace ss
{

constexpr float kPi    = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

// ============================================================================
// Small math helpers
// ============================================================================

// Cephes-style single precision sin/cos (abs error ~1e-7 for |x| < ~100).
inline void fastSinCos (float x, float& s, float& c) noexcept
{
    float sinSign = 1.0f;
    float cosSign = 1.0f;

    if (x < 0.0f) { x = -x; sinSign = -1.0f; }

    int j = static_cast<int> (1.27323954473516f * x);   // x / (pi/4)
    float y = static_cast<float> (j);

    if (j & 1) { ++j; y += 1.0f; }
    j &= 7;

    if (j > 3) { j -= 4; sinSign = -sinSign; cosSign = -cosSign; }
    if (j > 1) cosSign = -cosSign;

    x = ((x - y * 0.78515625f) - y * 2.4187564849853515625e-4f) - y * 3.77489497744594108e-8f;
    const float z = x * x;

    const float ys = (((-1.9515295891e-4f * z + 8.3321608736e-3f) * z - 1.6666654611e-1f) * z * x) + x;
    const float yc = ((2.443315711809948e-5f * z - 1.388731625493765e-3f) * z + 4.166664568298827e-2f) * z * z
                     - 0.5f * z + 1.0f;

    if (j == 1 || j == 2) { s = yc * sinSign; c = ys * cosSign; }
    else                  { s = ys * sinSign; c = yc * cosSign; }
}

// atan2 approximation, max abs error ~1e-5 rad.
inline float fastAtan2 (float y, float x) noexcept
{
    const float ax = std::fabs (x), ay = std::fabs (y);
    const float mx = std::max (ax, ay), mn = std::min (ax, ay);
    if (mx <= 1.0e-30f) return 0.0f;

    const float a = mn / mx;
    const float s = a * a;
    float r = ((((-0.0117212f * s + 0.05265332f) * s - 0.11643287f) * s + 0.19354346f) * s - 0.33262347f) * s + 0.99997726f;
    r *= a;

    if (ay > ax) r = 1.57079632679f - r;
    if (x < 0.0f) r = kPi - r;
    if (y < 0.0f) r = -r;
    return r;
}

// Natural log, abs error ~1e-7 (x must be positive and finite).
inline float fastLog (float x) noexcept
{
    uint32_t bits;
    std::memcpy (&bits, &x, sizeof (bits));
    int e = static_cast<int> (bits >> 23) - 127;
    bits = (bits & 0x007FFFFFu) | 0x3F800000u;
    float m;
    std::memcpy (&m, &bits, sizeof (m));          // m in [1, 2)
    if (m > 1.41421356f) { m *= 0.5f; ++e; }      // m in [0.707, 1.414)
    const float t = (m - 1.0f) / (m + 1.0f);
    const float t2 = t * t;
    const float ln = 2.0f * t * (1.0f + t2 * (1.0f / 3.0f + t2 * (0.2f + t2 * (1.0f / 7.0f))));
    return ln + static_cast<float> (e) * 0.69314718f;
}

// Soft saturation of a partial amplitude: linear up to `threshold`, then levels off
// towards 2 * threshold (continuous value and slope at the knee).
// threshold <= 0 or >= 1 (i.e. 0 dB = full scale) means "off" and returns x unchanged.
inline float softLimit (float x, float threshold) noexcept
{
    if (threshold <= 0.0f || threshold >= 1.0f || x <= threshold) return x;
    return threshold + (x - threshold) / (1.0f + (x - threshold) / threshold);
}

// exp for small arguments (|y| <= ~0.7), rel error < 1e-5.
inline float fastExpSmall (float y) noexcept
{
    return 1.0f + y * (1.0f + y * (0.5f + y * (1.0f / 6.0f + y * (1.0f / 24.0f + y * (1.0f / 120.0f)))));
}

inline int roundUp8 (int n) noexcept { return (n + 7) & ~7; }

inline int nextPow2 (int64_t v)
{
    int64_t p = 1;
    while (p < v) p <<= 1;
    return static_cast<int> (p);
}

// ============================================================================
// Real FFT (radix-2 complex FFT of size N/2 + split post-process)
// forward: X[k] = sum x[n] exp(-j 2 pi k n / N), k = 0..N/2
// inverse: x[n] = (1/N) sum over the Hermitian-extended spectrum (so inverse(forward(x)) == x)
// ============================================================================
class RealFFT
{
public:
    void init (int order)
    {
        N = 1 << order;
        M = N / 2;

        rev.assign (static_cast<size_t> (M), 0);
        const int bits = order - 1;
        for (int i = 0; i < M; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev[static_cast<size_t> (i)] = r;
        }

        twr.clear();
        twi.clear();
        for (int size = 2; size <= M; size <<= 1)
        {
            const int half = size / 2;
            for (int j = 0; j < half; ++j)
            {
                const double ang = -2.0 * 3.14159265358979323846 * j / size;
                twr.push_back (static_cast<float> (std::cos (ang)));
                twi.push_back (static_cast<float> (std::sin (ang)));
            }
        }

        postC.resize (static_cast<size_t> (M + 1));
        postS.resize (static_cast<size_t> (M + 1));
        for (int k = 0; k <= M; ++k)
        {
            const double ang = 2.0 * 3.14159265358979323846 * k / N;
            postC[static_cast<size_t> (k)] = static_cast<float> (std::cos (ang));
            postS[static_cast<size_t> (k)] = static_cast<float> (std::sin (ang));
        }

        zr.assign (static_cast<size_t> (M), 0.0f);
        zi.assign (static_cast<size_t> (M), 0.0f);
    }

    int size() const noexcept { return N; }

    // in: N real samples. re/im: N/2 + 1 entries each.
    void forward (const float* in, float* re, float* im)
    {
        float* Zr = zr.data();
        float* Zi = zi.data();

        for (int n = 0; n < M; ++n)
        {
            const int r = rev[static_cast<size_t> (n)];
            Zr[r] = in[2 * n];
            Zi[r] = in[2 * n + 1];
        }

        butterflies();

        for (int k = 0; k <= M; ++k)
        {
            const int kk = (k == M) ? 0 : k;
            const int mk = (k == 0 || k == M) ? 0 : M - k;

            const float zrk = Zr[kk], zik = Zi[kk];
            const float zrm = Zr[mk], zim = Zi[mk];

            const float Er = 0.5f * (zrk + zrm);
            const float Ei = 0.5f * (zik - zim);
            const float Or = 0.5f * (zik + zim);
            const float Oi = -0.5f * (zrk - zrm);

            const float wr = postC[static_cast<size_t> (k)];
            const float wi = -postS[static_cast<size_t> (k)];

            re[k] = Er + (wr * Or - wi * Oi);
            im[k] = Ei + (wr * Oi + wi * Or);
        }
    }

    // re/im: N/2 + 1 entries (Hermitian half spectrum). out: N real samples.
    void inverse (const float* re, const float* im, float* out)
    {
        float* Zr = zr.data();
        float* Zi = zi.data();
        const float invM = 1.0f / static_cast<float> (M);

        for (int k = 0; k < M; ++k)
        {
            const float xr = re[k], xi = im[k];
            const float yr = re[M - k], yi = -im[M - k];      // conj(X[M-k])

            const float Er = 0.5f * (xr + yr);
            const float Ei = 0.5f * (xi + yi);
            const float dr = 0.5f * (xr - yr);
            const float di = 0.5f * (xi - yi);

            const float wr = postC[static_cast<size_t> (k)];
            const float wi = postS[static_cast<size_t> (k)];   // conj(W^k) = cos + j sin
            const float Or = dr * wr - di * wi;
            const float Oi = dr * wi + di * wr;

            // Z = E + jO ; inverse DFT via forward DFT of conj(Z)
            const float zre = Er - Oi;
            const float zim = Ei + Or;
            const int r = rev[static_cast<size_t> (k)];
            Zr[r] = zre;
            Zi[r] = -zim;
        }

        butterflies();

        for (int n = 0; n < M; ++n)
        {
            out[2 * n]     = Zr[n] * invM;
            out[2 * n + 1] = -Zi[n] * invM;
        }
    }

private:
    void butterflies()
    {
        float* Zr = zr.data();
        float* Zi = zi.data();
        size_t off = 0;
        for (int size = 2; size <= M; size <<= 1)
        {
            const int half = size >> 1;
            const float* wr = twr.data() + off;
            const float* wi = twi.data() + off;

            for (int i = 0; i < M; i += size)
            {
                float* ar = Zr + i;
                float* ai = Zi + i;
                float* br = ar + half;
                float* bi = ai + half;

                for (int j = 0; j < half; ++j)
                {
                    const float tr = br[j] * wr[j] - bi[j] * wi[j];
                    const float ti = br[j] * wi[j] + bi[j] * wr[j];
                    br[j] = ar[j] - tr;
                    bi[j] = ai[j] - ti;
                    ar[j] += tr;
                    ai[j] += ti;
                }
            }
            off += static_cast<size_t> (half);
        }
    }

    int N = 0, M = 0;
    std::vector<int> rev;
    std::vector<float> twr, twi, postC, postS, zr, zi;
};

// ============================================================================
// Sine partial bank: structure-of-arrays complex rotors.
// z <- z * r ; amp += step ; out += amp * Re(z)
// ============================================================================
struct PartialBank
{
    std::vector<float> zr, zi, rr, ri, amp, step;

    void init (int n)
    {
        zr.assign (static_cast<size_t> (n), 1.0f);
        zi.assign (static_cast<size_t> (n), 0.0f);
        rr.assign (static_cast<size_t> (n), 1.0f);
        ri.assign (static_cast<size_t> (n), 0.0f);
        amp.assign (static_cast<size_t> (n), 0.0f);
        step.assign (static_cast<size_t> (n), 0.0f);
    }

    void clear()
    {
        std::fill (zr.begin(), zr.end(), 1.0f);
        std::fill (zi.begin(), zi.end(), 0.0f);
        std::fill (rr.begin(), rr.end(), 1.0f);
        std::fill (ri.begin(), ri.end(), 0.0f);
        std::fill (amp.begin(), amp.end(), 0.0f);
        std::fill (step.begin(), step.end(), 0.0f);
    }

    // n must be a multiple of 8 and <= size.
    float render (int n, [[maybe_unused]] float phaseDecorrelation = 0.0f) noexcept   // phaseDecorrelation: reserved (Phase 3)
    {
        float* Zr = zr.data();
        float* Zi = zi.data();
        const float* Rr = rr.data();
        const float* Ri = ri.data();
        float* A = amp.data();
        const float* S = step.data();

#if defined(__AVX2__)
 #if defined(__FMA__) || defined(_MSC_VER)
  #define SS_FMADD(a, b, c) _mm256_fmadd_ps (a, b, c)
  #define SS_FMSUB(a, b, c) _mm256_fmsub_ps (a, b, c)
 #else
  #define SS_FMADD(a, b, c) _mm256_add_ps (_mm256_mul_ps (a, b), c)
  #define SS_FMSUB(a, b, c) _mm256_sub_ps (_mm256_mul_ps (a, b), c)
 #endif
        __m256 acc0 = _mm256_setzero_ps();
        __m256 acc1 = _mm256_setzero_ps();
        int i = 0;
        for (; i + 16 <= n; i += 16)
        {
            {
                const __m256 zr0 = _mm256_loadu_ps (Zr + i), zi0 = _mm256_loadu_ps (Zi + i);
                const __m256 rr0 = _mm256_loadu_ps (Rr + i), ri0 = _mm256_loadu_ps (Ri + i);
                const __m256 nr = SS_FMSUB (zr0, rr0, _mm256_mul_ps (zi0, ri0));
                const __m256 ni = SS_FMADD (zr0, ri0, _mm256_mul_ps (zi0, rr0));
                _mm256_storeu_ps (Zr + i, nr);
                _mm256_storeu_ps (Zi + i, ni);
                const __m256 a = _mm256_add_ps (_mm256_loadu_ps (A + i), _mm256_loadu_ps (S + i));
                _mm256_storeu_ps (A + i, a);
                acc0 = SS_FMADD (a, nr, acc0);
            }
            {
                const int k = i + 8;
                const __m256 zr0 = _mm256_loadu_ps (Zr + k), zi0 = _mm256_loadu_ps (Zi + k);
                const __m256 rr0 = _mm256_loadu_ps (Rr + k), ri0 = _mm256_loadu_ps (Ri + k);
                const __m256 nr = SS_FMSUB (zr0, rr0, _mm256_mul_ps (zi0, ri0));
                const __m256 ni = SS_FMADD (zr0, ri0, _mm256_mul_ps (zi0, rr0));
                _mm256_storeu_ps (Zr + k, nr);
                _mm256_storeu_ps (Zi + k, ni);
                const __m256 a = _mm256_add_ps (_mm256_loadu_ps (A + k), _mm256_loadu_ps (S + k));
                _mm256_storeu_ps (A + k, a);
                acc1 = SS_FMADD (a, nr, acc1);
            }
        }
        for (; i < n; i += 8)
        {
            const __m256 zr0 = _mm256_loadu_ps (Zr + i), zi0 = _mm256_loadu_ps (Zi + i);
            const __m256 rr0 = _mm256_loadu_ps (Rr + i), ri0 = _mm256_loadu_ps (Ri + i);
            const __m256 nr = SS_FMSUB (zr0, rr0, _mm256_mul_ps (zi0, ri0));
            const __m256 ni = SS_FMADD (zr0, ri0, _mm256_mul_ps (zi0, rr0));
            _mm256_storeu_ps (Zr + i, nr);
            _mm256_storeu_ps (Zi + i, ni);
            const __m256 a = _mm256_add_ps (_mm256_loadu_ps (A + i), _mm256_loadu_ps (S + i));
            _mm256_storeu_ps (A + i, a);
            acc0 = SS_FMADD (a, nr, acc0);
        }

        __m256 acc = _mm256_add_ps (acc0, acc1);
        __m128 lo = _mm256_castps256_ps128 (acc);
        __m128 hi = _mm256_extractf128_ps (acc, 1);
        lo = _mm_add_ps (lo, hi);
        lo = _mm_add_ps (lo, _mm_movehl_ps (lo, lo));
        lo = _mm_add_ss (lo, _mm_shuffle_ps (lo, lo, 1));
        return _mm_cvtss_f32 (lo);
#else
        float acc[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
        for (int i = 0; i < n; i += 8)
        {
            for (int j = 0; j < 8; ++j)
            {
                const float a = Zr[i + j], b = Zi[i + j];
                const float c = Rr[i + j], d = Ri[i + j];
                const float nr = a * c - b * d;
                const float ni = a * d + b * c;
                Zr[i + j] = nr;
                Zi[i + j] = ni;
                const float am = A[i + j] + S[i + j];
                A[i + j] = am;
                acc[j] += am * nr;
            }
        }
        return ((acc[0] + acc[1]) + (acc[2] + acc[3])) + ((acc[4] + acc[5]) + (acc[6] + acc[7]));
#endif
    }
};

// ============================================================================
// Noise layer: random-phase spectra shaped to a target level, inverse-FFT'd and
// overlap-added (4x overlap, Hann). No filters => no skirts leaking into quiet bands.
// ============================================================================
struct NoiseLayer
{
    std::vector<float> ring;
    int64_t mask = 0;
    uint32_t rng = 0x1234567u;
    bool live = false;
    int fadeHops = 0;

    void init (int ringSize)
    {
        ring.assign (static_cast<size_t> (ringSize), 0.0f);
        mask = ringSize - 1;
        live = false;
        fadeHops = 0;
    }

    void clear()
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        live = false;
        fadeHops = 0;
    }

    float pop (int64_t t) noexcept
    {
        float& r = ring[static_cast<size_t> (t & mask)];
        const float v = r;
        r = 0.0f;
        return v;
    }

    float nextAngle() noexcept   // uniform in [-pi, pi)
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float> (static_cast<int32_t> (rng)) * (3.14159265f / 2147483648.0f);
    }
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

    // ------------------------------------------------------------------ setup
    void prepare (double sampleRate, int numChannels, int fftSize, double maxZoneSeconds = 30.0)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        nCh = std::max (1, std::min (kMaxChannels, numChannels));
        // fftSize is snapped to a power of two in [256, 8192]
        int order = 8;
        while (order < 13 && (1 << order) < fftSize) ++order;
        N = 1 << order;
        M = N / 2;

        hop = std::max (16, N / kHopDivisor);
        latency = M + hop;
        fft.init (order);

        binHz = static_cast<float> (fs / N);
        lagMax = std::ceil (maxZoneSeconds * fs);

        bufSize = nextPow2 (static_cast<int64_t> (lagMax) + 2 * N + 8192);
        mask = static_cast<int64_t> (bufSize) - 1;

        // long window (periodic Hann => exactly symmetric around index N/2)
        window.resize (static_cast<size_t> (N));
        for (int i = 0; i < N; ++i)
            window[static_cast<size_t> (i)] = 0.5f * (1.0f - std::cos (kTwoPi * static_cast<float> (i) / static_cast<float> (N)));

        frame.assign (static_cast<size_t> (N), 0.0f);
        tmp.assign (static_cast<size_t> (N + 8), 0.0f);
        re.assign (static_cast<size_t> (M + 2), 0.0f);
        im.assign (static_cast<size_t> (M + 2), 0.0f);
        m2.assign (static_cast<size_t> (M + 2), 0.0f);
        tonal.assign (static_cast<size_t> (M + 2), 0);

        kLo = std::max (1, static_cast<int> (std::ceil (20.0f / binHz)));
        kHi = std::min (M - 2, static_cast<int> (std::floor (0.49 * fs / static_cast<double> (binHz))));

        const float gateAmp = 3.0e-5f; // ~ -90 dBFS sinusoid
        const float gateMag = gateAmp * static_cast<float> (N) * 0.25f;
        gateM2 = gateMag * gateMag;

        // gentle selection weighting (only decides WHICH peaks are kept, not their level)
        selTilt.assign (static_cast<size_t> (M + 2), 1.0f);
        for (int k = 0; k <= M; ++k)
        {
            const float f = std::max (1.0f, static_cast<float> (k) * binHz);
            selTilt[static_cast<size_t> (k)] = std::clamp (std::pow (f / 1000.0f, 0.30f), 0.5f, 3.0f);
        }

        const size_t maxPk = static_cast<size_t> (M);
        candBin.assign (maxPk, 0);
        candMag.assign (maxPk, 0.0f);
        pkBin.assign (maxPk, 0);
        pkMag.assign (maxPk, 0.0f);
        pkScore.assign (maxPk, 0.0f);
        scoreTmp.assign (maxPk, 0.0f);
        pkFreq.assign (maxPk, 0.0f);
        pkAmp.assign (maxPk, 0.0f);
        pkCr.assign (maxPk, 0.0f);
        pkCi.assign (maxPk, 0.0f);
        pkSlot.assign (maxPk, -1);
        pkBorn.assign (maxPk, 0);
        pkBand.assign (maxPk, -1);

        prepareShortAnalysis();
        prepareNoise();

        detune.assign (kMaxPartials, 0.0f);
        setSeed (seed, true);

        for (int c = 0; c < nCh; ++c)
        {
            auto& ch = chan[static_cast<size_t> (c)];
            ch = std::make_unique<Channel>();
            ch->buf.assign (static_cast<size_t> (bufSize), 0.0f);
            ch->bank.init (kMaxPartials);
            ch->trkFreq.assign (kMaxPartials, 0.0f);
            ch->prevEffC.assign (kMaxPartials, 0.0f);
            ch->alive.assign (kMaxPartials, 0);
            ch->matched.assign (kMaxPartials, 0);
            ch->order.assign (kMaxPartials, 0);
            ch->newOrder.assign (kMaxPartials, 0);
            ch->bandRms.assign (bandLoBin.size() + 8, 0.0f);
            ch->envSlow.assign (static_cast<size_t> (nEnv + 1), 0.0f);
            ch->noise.init (ringSize);
            ch->noise.rng = 0x9E3779B9u * static_cast<uint32_t> (c + 1) + 12345u;
        }

        writeCount = 0;
        outCount = 0;
        resetSynth();
    }

    // Clears all synthesis state (not the input history) and re-syncs the playhead.
    // Call it right AFTER writeFrame() of the current sample.
    void resetSynth()
    {
        for (int c = 0; c < nCh; ++c)
        {
            auto& ch = *chan[static_cast<size_t> (c)];
            ch.bank.clear();
            std::fill (ch.alive.begin(), ch.alive.end(), static_cast<uint8_t> (0));
            std::fill (ch.matched.begin(), ch.matched.end(), static_cast<uint8_t> (0));
            std::fill (ch.prevEffC.begin(), ch.prevEffC.end(), 0.0f);
            std::fill (ch.trkFreq.begin(), ch.trkFreq.end(), 0.0f);
            std::fill (ch.bandRms.begin(), ch.bandRms.end(), 0.0f);
            std::fill (ch.envSlow.begin(), ch.envSlow.end(), 0.0f);
            ch.orderCount = 0;
            ch.noise.clear();
            ch.comp = 1.0f;
            ch.compInit = false;
            ch.loopCount = roundUp8 (bankSize);
        }
        readPos = static_cast<double> (writeCount - 1 - latency);
        effSpeed = 1.0;
        hopCounter = hop;   // analyse immediately
    }

    int getLatencySamples() const noexcept { return latency; }
    int getFFTSize() const noexcept { return N; }
    int getHopSize() const noexcept { return hop; }

    void setSeed (int newSeed, bool force = false)
    {
        if (!force && newSeed == seed) return;
        seed = newSeed;
        std::mt19937 rng (static_cast<std::mt19937::result_type> (newSeed));
        std::uniform_real_distribution<float> dist (-1.0f, 1.0f);
        for (int i = 0; i < kMaxPartials; ++i)
            detune[static_cast<size_t> (i)] = dist (rng);
    }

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

    // speed: playhead ratio (1.0 = 100%), pitchSemis, refractor 0..1
    // Artistic controls - every one is an exact identity at its default:
    //   release (unused so far, 0), floorGate dB (<= -90 = built-in gate only),
    //   loudnessGate dB (>= 0 = off), spectralTilt (0 = flat),
    //   phaseDecorrelation (unused so far, 0), sineLimiterThreshold linear amplitude (>= 1 or <= 0 = off),
    //   interpolationCubic (true = v4 behaviour).
    void renderSample (float speed, float pitchSemis, float refractor, float release, float floorGate, float loudnessGate, float spectralTilt, float phaseDecorrelation, float sineLimiterThreshold, bool interpolationCubic, float* wetOut)
    {
        if (hopCounter >= hop)
        {
            const int64_t latest = writeCount - 1;

            // sines: analysis centred on the playhead position at the END of this hop
            double center = readPos + static_cast<double> (hop - 1) * effSpeed;
            center = std::min (center, static_cast<double> (latest - M - 1));

            // noise: its overlap-add frame starts at the end of this hop, so it is analysed 2 hops later
            double nCenter = readPos + static_cast<double> (3 * hop - 1) * effSpeed;
            nCenter = std::min (nCenter, static_cast<double> (latest - sM - 2));

            for (int c = 0; c < nCh; ++c)
                analyseAndPrepare (*chan[static_cast<size_t> (c)], center, nCenter, pitchSemis, refractor, release, floorGate, loudnessGate, spectralTilt, sineLimiterThreshold, interpolationCubic);

            hopCounter = 0;
        }
        ++hopCounter;

        for (int c = 0; c < nCh; ++c)
        {
            auto& ch = *chan[static_cast<size_t> (c)];
            float s = ch.bank.render (ch.loopCount, phaseDecorrelation);
            if (ch.noise.live)
                s += ch.noise.pop (outCount);
            wetOut[c] = s;
        }
        ++outCount;

        advancePlayhead (static_cast<double> (speed));
    }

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
        float comp = 1.0f;
        bool compInit = false;
        std::vector<float> bandRms;     // smoothed noise-floor shape (fine bands)
        std::vector<float> envSlow;     // slow average of the short-window band energy
    };

    // -------------------------------------------------------------- playhead
    void advancePlayhead (double speed) noexcept
    {
        const int64_t latest = writeCount - 1;
        const double before = readPos;

        readPos += speed;

        // keep the playhead inside [latest - lagMax, latest - latency] (relative to the NEXT write)
        // (the far limit is the oldest recorded sample, or lagMax once more than that is recorded)
        const double lagNext = static_cast<double> (latest + 1) - readPos;
        const double lagCap = std::max (static_cast<double> (latency), std::min (lagMax, static_cast<double> (latest + 1)));
        if (lagNext < static_cast<double> (latency))
            readPos = static_cast<double> (latest + 1 - latency);
        else if (lagNext > lagCap)
            readPos = static_cast<double> (latest + 1) - lagCap;

        effSpeed = readPos - before;
    }

    // ------------------------------------------------------------ frame load
    void copyRange (const Channel& ch, int64_t start, int count, float* dst) const noexcept
    {
        const int64_t latest = writeCount - 1;
        int done = 0;
        int64_t a = start;
        while (done < count)
        {
            if (a < 0)
            {
                const int n = static_cast<int> (std::min<int64_t> (count - done, -a));
                std::memset (dst + done, 0, static_cast<size_t> (n) * sizeof (float));
                a += n; done += n;
                continue;
            }
            if (a > latest)
            {
                std::memset (dst + done, 0, static_cast<size_t> (count - done) * sizeof (float));
                break;
            }
            const int ix = static_cast<int> (a & mask);
            int n = std::min (count - done, bufSize - ix);
            n = static_cast<int> (std::min<int64_t> (n, latest - a + 1));
            std::memcpy (dst + done, ch.buf.data() + ix, static_cast<size_t> (n) * sizeof (float));
            a += n; done += n;
        }
    }

    // Loads n samples centred on `center` (fractional positions use cubic or linear interpolation),
    // multiplied by `win` (a window of length n that is symmetric around index n/2).
    void loadFrameN (const Channel& ch, double center, int n, const float* win, float* dst, bool interpolationCubic)
    {
        const double base = std::floor (center);
        const float frac = static_cast<float> (center - base);
        const int64_t i0 = static_cast<int64_t> (base) - n / 2;

        copyRange (ch, i0 - 1, n + 3, tmp.data());

        const float* t = tmp.data();

        if (frac < 1.0e-6f)
        {
            for (int i = 0; i < n; ++i)
                dst[i] = t[i + 1] * win[i];
        }
        else if (!interpolationCubic)
        {
            for (int i = 0; i < n; ++i)
                dst[i] = (t[i] * (1.0f - frac) + t[i + 1] * frac) * win[i];
        }
        else
        {
            const float t2 = frac * frac, t3 = t2 * frac;
            const float c0 = -0.5f * t3 + t2 - 0.5f * frac;
            const float c1 = 1.5f * t3 - 2.5f * t2 + 1.0f;
            const float c2 = -1.5f * t3 + 2.0f * t2 + 0.5f * frac;
            const float c3 = 0.5f * t3 - 0.5f * t2;
            for (int i = 0; i < n; ++i)
                dst[i] = (c0 * t[i] + c1 * t[i + 1] + c2 * t[i + 2] + c3 * t[i + 3]) * win[i];
        }
    }

    // Hann window transform magnitude, normalised to 1 at the centre: sinc(d) / (1 - d^2).
    // Tabulated for |d| < 4 bins.
    float hannKernelLut (float d) const noexcept
    {
        const float ad = std::fabs (d);
        if (ad >= 3.99f) return 0.0f;
        const float pos = ad * 32.0f;
        const int i = static_cast<int> (pos);
        const float fr = pos - static_cast<float> (i);
        return kernLut[static_cast<size_t> (i)] * (1.0f - fr) + kernLut[static_cast<size_t> (i + 1)] * fr;
    }

    // Adds the power of a sinusoid (amplitude a, at long-FFT bin `bin`) to the coarse bands,
    // spread the way the short window would measure it.
    void addBandPower (int bin, float a, float* out) const noexcept
    {
        const float p = 0.5f * a * a;
        const size_t stride = static_cast<size_t> (M + 1);
        for (int b = 0; b < nEnv; ++b)
            out[b] += p * envKern[static_cast<size_t> (b) * stride + static_cast<size_t> (bin)];
    }

    // Short-window signal power per coarse band (same units as a sinusoid's A^2/2).
    void shortBandPower (const Channel& ch, double center, float* out, bool interpolationCubic = true)
    {
        loadFrameN (ch, center, sN, swin.data(), sframe.data(), interpolationCubic);
        sfft.forward (sframe.data(), sre.data(), sim.data());
        const float scale = 16.0f / (3.0f * static_cast<float> (sN) * static_cast<float> (sN));
        for (int b = 0; b < nEnv; ++b)
        {
            float acc = 0.0f;
            for (int k = envLoBin[static_cast<size_t> (b)]; k < envHiBin[static_cast<size_t> (b)]; ++k)
                acc += sre[static_cast<size_t> (k)] * sre[static_cast<size_t> (k)] + sim[static_cast<size_t> (k)] * sim[static_cast<size_t> (k)];
            out[b] = acc * scale;
        }
    }

    // --------------------------------------------------- analysis + tracking
    void analyseAndPrepare (Channel& ch, double center, double nCenter, float pitchSemis, float refractor, [[maybe_unused]] float release, float floorGate, float loudnessGate, float spectralTilt, float sineLimiterThreshold, bool interpolationCubic)
    {
        loadFrameN (ch, center, N, window.data(), frame.data(), interpolationCubic);
        fft.forward (frame.data(), re.data(), im.data());

        const float* R = re.data();
        const float* I = im.data();
        float* P = m2.data();
        for (int k = 0; k <= M; ++k)
            P[k] = R[k] * R[k] + I[k] * I[k];

        // ---- 1. local maxima above the gate
        int nc = 0;
        // user floor gate in dB of sinusoid amplitude; it can only raise the built-in (~ -90 dBFS) gate
        float gateM2Eff = gateM2;
        if (floorGate > -90.0f)
        {
            const float gm = std::pow (10.0f, floorGate / 20.0f) * static_cast<float> (N) * 0.25f;
            gateM2Eff = std::max (gateM2, gm * gm);
        }
        for (int k = kLo; k <= kHi; ++k)
        {
            const float v = P[k];
            if (v > P[k - 1] && v >= P[k + 1] && v > gateM2Eff)
            {
                candBin[static_cast<size_t> (nc)] = k;
                candMag[static_cast<size_t> (nc)] = std::sqrt (v);
                ++nc;
            }
        }

        // ---- 2. reject window sidelobes of much stronger neighbours
        int np = 0;
        for (int j = 0; j < nc; ++j)
        {
            const int bj = candBin[static_cast<size_t> (j)];
            const float mj = candMag[static_cast<size_t> (j)];
            bool reject = false;

            for (int q = j - 1; q >= 0 && !reject; --q)
            {
                const int d = bj - candBin[static_cast<size_t> (q)];
                if (d > 8) break;
                const float mq = candMag[static_cast<size_t> (q)];
                if ((d <= 4 && mq > 20.0f * mj) || mq > 100.0f * mj) reject = true;
            }
            for (int q = j + 1; q < nc && !reject; ++q)
            {
                const int d = candBin[static_cast<size_t> (q)] - bj;
                if (d > 8) break;
                const float mq = candMag[static_cast<size_t> (q)];
                if ((d <= 4 && mq > 20.0f * mj) || mq > 100.0f * mj) reject = true;
            }

            if (!reject)
            {
                pkBin[static_cast<size_t> (np)] = bj;
                pkMag[static_cast<size_t> (np)] = mj;
                pkScore[static_cast<size_t> (np)] = mj * selTilt[static_cast<size_t> (bj)];
                ++np;
            }
        }

        // ---- 3. keep the strongest `bankSize` (stays sorted by frequency)
        if (np > bankSize)
        {
            std::copy (pkScore.begin(), pkScore.begin() + np, scoreTmp.begin());
            std::nth_element (scoreTmp.begin(), scoreTmp.begin() + (bankSize - 1), scoreTmp.begin() + np,
                              std::greater<float>());
            const float thr = scoreTmp[static_cast<size_t> (bankSize - 1)];

            int w = 0;
            for (int j = 0; j < np && w < bankSize; ++j)
            {
                if (pkScore[static_cast<size_t> (j)] >= thr)
                {
                    pkBin[static_cast<size_t> (w)] = pkBin[static_cast<size_t> (j)];
                    pkMag[static_cast<size_t> (w)] = pkMag[static_cast<size_t> (j)];
                    pkScore[static_cast<size_t> (w)] = pkScore[static_cast<size_t> (j)];
                    ++w;
                }
            }
            np = w;
        }

        // ---- 4. refine frequency / amplitude / phase of each kept peak
        const float ampScale = 4.0f / static_cast<float> (N);   // Hann coherent gain
        float ePart = 0.0f;
        for (int j = 0; j < np; ++j)
        {
            const int k = pkBin[static_cast<size_t> (j)];
            const float l0 = fastLog (P[k - 1] + 1.0e-30f);
            const float l1 = fastLog (P[k] + 1.0e-30f);
            const float l2 = fastLog (P[k + 1] + 1.0e-30f);
            const float den = l0 - 2.0f * l1 + l2;
            float p = (den < -1.0e-6f) ? 0.5f * (l0 - l2) / den : 0.0f;
            p = std::clamp (p, -0.5f, 0.5f);

            const float mag = pkMag[static_cast<size_t> (j)];
            const float magPk = mag * fastExpSmall (std::clamp (-0.125f * (l0 - l2) * p, -0.7f, 0.7f));
            float A = magPk * ampScale;

            const float freq = (static_cast<float> (k) + p) * binHz;

            // Sine Limiter (saturation stage, before loudness compensation)
            A = softLimit (A, sineLimiterThreshold);

            // Spectral tilt: Gain(f) = (f / 1 kHz)^tilt
            if (spectralTilt != 0.0f)
                A *= std::pow (freq * 0.001f, spectralTilt);

            pkFreq[static_cast<size_t> (j)] = freq;
            pkAmp[static_cast<size_t> (j)] = A;

            // phase of the sinusoid at the CENTRE of the (symmetric) window: arg X[k] + pi*k
            const float inv = 1.0f / (mag + 1.0e-30f);
            float cr = R[k] * inv, ci = I[k] * inv;
            if (k & 1) { cr = -cr; ci = -ci; }
            pkCr[static_cast<size_t> (j)] = cr;
            pkCi[static_cast<size_t> (j)] = ci;

            ePart += 0.5f * A * A;
        }

        // ---- 5. loudness compensation (energy matching), smoothed over hops
        // Loudness gate ("peak killer"): partials louder than the threshold are silenced.
        // 0 dB or above = off. Compensation below then accounts for the killed peaks.
        if (loudnessGate < 0.0f)
        {
            const float loudnessThreshold = std::pow (10.0f, loudnessGate / 20.0f);
            ePart = 0.0f;
            for (int j = 0; j < np; ++j)
            {
                float& a = pkAmp[static_cast<size_t> (j)];
                if (a > loudnessThreshold) a = 0.0f;
                ePart += 0.5f * a * a;
            }
        }

        float eFrame = 0.0f;
        for (int k = kLo; k <= kHi; ++k) eFrame += P[k];
        eFrame *= 16.0f / (3.0f * static_cast<float> (N) * static_cast<float> (N));

        float compTarget = 1.0f;
        if (ePart > 1.0e-14f)
        {
            // Residual r: the sines make up (1 - r) of the energy the partials do not cover,
            // the noise layer supplies the rest.
            const float wanted = ePart + (1.0f - residual) * (eFrame - ePart);
            const float lo = 0.25f * 0.25f * ePart;
            compTarget = std::clamp (std::sqrt (std::max (wanted, lo) / ePart), 0.25f, 8.0f);
        }

        if (!ch.compInit) { ch.comp = compTarget; ch.compInit = true; }
        else              ch.comp += 0.3f * (compTarget - ch.comp);
        const float comp = ch.comp;

        // ---- 6. short-window band energy: pulls partial levels towards the true short-time
        //         energy. Attenuates pre-/post-echo; boosts only on a detected attack.
        shortBandPower (ch, center, envPsrc.data(), interpolationCubic);

        // What the short window would measure from the sines themselves (coherent sum, so the
        // beating between close partials is included - the sines already reproduce it).
        std::fill (swr.begin(), swr.end(), 0.0f);
        std::fill (swi.begin(), swi.end(), 0.0f);
        for (int j = 0; j < np; ++j)
        {
            int b = -1;
            const float f = pkFreq[static_cast<size_t> (j)];
            for (int e = 0; e < nEnv; ++e)
                if (f >= envEdgeHz[static_cast<size_t> (e)] && f < envEdgeHz[static_cast<size_t> (e + 1)]) { b = e; break; }
            pkBand[static_cast<size_t> (j)] = b;

            const float x = f / sBinHz;
            const int k0 = static_cast<int> (std::floor (x));
            const float a = 0.25f * static_cast<float> (sN) * pkAmp[static_cast<size_t> (j)] * comp;   // (A/2) * sum(w)
            const float cr = pkCr[static_cast<size_t> (j)], ci = pkCi[static_cast<size_t> (j)];
            for (int k = k0 - 3; k <= k0 + 4; ++k)
            {
                if (k < 1 || k > sM - 1) continue;
                float w = a * hannKernelLut (static_cast<float> (k) - x);
                if (k & 1) w = -w;
                swr[static_cast<size_t> (k)] += w * cr;
                swi[static_cast<size_t> (k)] += w * ci;
            }
        }
        {
            const float sScale = 16.0f / (3.0f * static_cast<float> (sN) * static_cast<float> (sN));
            for (int b = 0; b < nEnv; ++b)
            {
                float acc = 0.0f;
                for (int k = envLoBin[static_cast<size_t> (b)]; k < envHiBin[static_cast<size_t> (b)]; ++k)
                    acc += swr[static_cast<size_t> (k)] * swr[static_cast<size_t> (k)] + swi[static_cast<size_t> (k)] * swi[static_cast<size_t> (k)];
                envPwet[static_cast<size_t> (b)] = acc * sScale;
            }
        }

        for (int b = 0; b < nEnv; ++b)
        {
            envGain[static_cast<size_t> (b)] = 1.0f;

            const float ps = envPsrc[static_cast<size_t> (b)];
            float& slow = ch.envSlow[static_cast<size_t> (b)];
            const float riseDb = 10.0f * std::log10 ((ps + 1.0e-12f) / (slow + 1.0e-12f));
            slow += 0.25f * (ps - slow);

            const float pw = envPwet[static_cast<size_t> (b)];
            if (pw < 1.0e-14f) continue;

            float dB = 10.0f * std::log10 (std::max (ps, 1.0e-14f) / pw);
            const float e = std::fabs (dB) - kEnvDeadDb;
            dB = (e <= 0.0f) ? 0.0f : std::copysign (e, dB);

            const float boostAllowed = kEnvMaxBoostDb * std::clamp ((riseDb - kEnvRiseDb) * (1.0f / 3.0f), 0.0f, 1.0f);
            dB = std::clamp (dB, kEnvMinDb, boostAllowed);
            envGain[static_cast<size_t> (b)] = std::pow (10.0f, dB * 0.05f);
        }

        // ---- 7. partial tracking
        auto& bank = ch.bank;
        float* amp = bank.amp.data();
        float* step = bank.step.data();
        uint8_t* alive = ch.alive.data();
        uint8_t* matched = ch.matched.data();

        // slots beyond the (possibly reduced) bank size die
        int oc = 0;
        for (int i = 0; i < ch.orderCount; ++i)
        {
            const int s = ch.order[static_cast<size_t> (i)];
            if (s >= bankSize) alive[s] = 0;
            else ch.order[static_cast<size_t> (oc++)] = s;
        }
        ch.orderCount = oc;
        for (int i = 0; i < oc; ++i) matched[ch.order[static_cast<size_t> (i)]] = 0;

        int tp = 0;
        for (int j = 0; j < np; ++j)
        {
            const float f = pkFreq[static_cast<size_t> (j)];
            const float tol = std::max (1.5f * binHz, 0.01f * f);

            while (tp < oc && ch.trkFreq[static_cast<size_t> (ch.order[static_cast<size_t> (tp)])] < f - tol) ++tp;

            int best = -1;
            float bestD = tol + 1.0f;
            for (int c = tp; c < oc && c < tp + 2; ++c)
            {
                const int s = ch.order[static_cast<size_t> (c)];
                if (matched[s]) continue;
                const float d = std::fabs (ch.trkFreq[static_cast<size_t> (s)] - f);
                if (d <= tol && d < bestD) { bestD = d; best = c; }
            }

            if (best >= 0)
            {
                const int s = ch.order[static_cast<size_t> (best)];
                matched[s] = 1;
                pkSlot[static_cast<size_t> (j)] = s;
                pkBorn[static_cast<size_t> (j)] = 0;
                tp = best + 1;
            }
            else
            {
                pkSlot[static_cast<size_t> (j)] = -1;
            }
        }

        for (int i = 0; i < oc; ++i)
        {
            const int s = ch.order[static_cast<size_t> (i)];
            if (!matched[s]) alive[s] = 0;
        }

        // births take free (silent) slots
        int fsl = 0;
        for (int j = 0; j < np; ++j)
        {
            if (pkSlot[static_cast<size_t> (j)] >= 0) continue;

            while (fsl < bankSize && (alive[fsl] || std::fabs (amp[fsl]) >= 1.0e-4f)) ++fsl;
            if (fsl >= bankSize) { pkSlot[static_cast<size_t> (j)] = -2; continue; }

            alive[fsl] = 1;
            amp[fsl] = 0.0f;
            step[fsl] = 0.0f;
            pkSlot[static_cast<size_t> (j)] = fsl;
            pkBorn[static_cast<size_t> (j)] = 1;
            ++fsl;
        }

        // new frequency-sorted order = peaks in ascending frequency
        int no = 0;
        for (int j = 0; j < np; ++j)
            if (pkSlot[static_cast<size_t> (j)] >= 0)
                ch.newOrder[static_cast<size_t> (no++)] = pkSlot[static_cast<size_t> (j)];
        std::swap (ch.order, ch.newOrder);
        ch.orderCount = no;

        // silent / dying slots: finish the fade or clean up
        const int scanTo = std::max (ch.loopCount, roundUp8 (bankSize));
        const float invHop = 1.0f / static_cast<float> (hop);
        int newLoop = roundUp8 (bankSize);
        for (int i = 0; i < scanTo; ++i)
        {
            if (alive[i]) continue;
            if (std::fabs (amp[i]) < 1.0e-4f) { amp[i] = 0.0f; step[i] = 0.0f; }
            else
            {
                step[i] = -amp[i] * invHop;
                newLoop = std::max (newLoop, roundUp8 (i + 1));
            }
        }
        ch.loopCount = std::min (newLoop, kMaxPartials);

        // ---- 8. rotors / amplitude ramps for every kept peak
        const float lockS = std::clamp (1.0f - static_cast<float> (std::fabs (effSpeed - 1.0)) / 0.01f, 0.0f, 1.0f);
        const float lockP = std::clamp (1.0f - std::fabs (pitchSemis) / 0.02f, 0.0f, 1.0f);
        const float lockR = std::clamp (1.0f - refractor * 1800.0f, 0.0f, 1.0f);
        const float lockW = lockS * lockP * lockR;
        const bool needRatio = (pitchSemis != 0.0f) || (refractor != 0.0f);
        const float invFs = static_cast<float> (1.0 / fs);
        const float maxC = 0.49f;   // cycles/sample

        for (int b = 0; b < nEnv; ++b) envPsin[static_cast<size_t> (b)] = 0.0f;

        for (int j = 0; j < np; ++j)
        {
            const int s = pkSlot[static_cast<size_t> (j)];
            if (s < 0) continue;

            const float f = pkFreq[static_cast<size_t> (j)];
            float fEff = f;
            if (needRatio)
                fEff *= std::exp2 ((pitchSemis + detune[static_cast<size_t> (s)] * refractor * 36.0f) * (1.0f / 12.0f));

            const float fEffC = std::clamp (fEff * invFs, 5.0f * invFs, maxC);
            const bool born = pkBorn[static_cast<size_t> (j)] != 0;
            const float fAvgC = born ? fEffC : 0.5f * (ch.prevEffC[static_cast<size_t> (s)] + fEffC);
            ch.prevEffC[static_cast<size_t> (s)] = fEffC;
            ch.trkFreq[static_cast<size_t> (s)] = f;

            float sw, cw;
            fastSinCos (kTwoPi * fAvgC, sw, cw);

            const double cyc = static_cast<double> (fAvgC) * hop;
            const float frac = static_cast<float> (cyc - std::floor (cyc));
            float sp, cp;
            fastSinCos (kTwoPi * frac, sp, cp);

            const float cr = pkCr[static_cast<size_t> (j)];
            const float ci = pkCi[static_cast<size_t> (j)];

            float rr, ri;
            if (born)
            {
                // start so that the state at the END of the hop equals the measured phase
                bank.zr[static_cast<size_t> (s)] = cr * cp + ci * sp;
                bank.zi[static_cast<size_t> (s)] = ci * cp - cr * sp;
                rr = cw; ri = sw;
            }
            else
            {
                float zr = bank.zr[static_cast<size_t> (s)];
                float zi = bank.zi[static_cast<size_t> (s)];
                const float nrm = 1.0f / std::sqrt (zr * zr + zi * zi + 1.0e-30f);
                zr *= nrm; zi *= nrm;
                bank.zr[static_cast<size_t> (s)] = zr;
                bank.zi[static_cast<size_t> (s)] = zi;

                // predicted state at end of hop
                const float pr = zr * cp - zi * sp;
                const float pi = zr * sp + zi * cp;
                // error rotation: measured * conj(predicted)
                const float dr = cr * pr + ci * pi;
                const float di = ci * pr - cr * pi;
                const float e = fastAtan2 (di, dr);

                const float delta = lockW * e * invHop;
                const float cd = 1.0f - 0.5f * delta * delta;
                const float sd = delta * (1.0f - delta * delta * (1.0f / 6.0f));
                rr = cw * cd - sw * sd;
                ri = cw * sd + sw * cd;
            }
            bank.rr[static_cast<size_t> (s)] = rr;
            bank.ri[static_cast<size_t> (s)] = ri;

            const int eb = pkBand[static_cast<size_t> (j)];
            const float target = pkAmp[static_cast<size_t> (j)] * comp * (eb >= 0 ? envGain[static_cast<size_t> (eb)] : 1.0f);
            addBandPower (pkBin[static_cast<size_t> (j)], target, envPsin.data());
            step[s] = (target - amp[s]) * invHop;
        }

        // ---- 9. noise layer
        updateNoise (ch, np, nCenter);
    }

    // --------------------------------------------------------- noise layer
    // Shape of the noise floor between the partials (fine bands), from the long window.
    // Uses a low percentile of the non-tonal bins (robust against window sidelobes).
    void estimateNoiseShape (Channel& ch, int np)
    {
        std::fill (tonal.begin(), tonal.end(), static_cast<uint8_t> (0));
        for (int j = 0; j < np; ++j)
        {
            if (pkSlot[static_cast<size_t> (j)] < 0) continue;
            const int k = pkBin[static_cast<size_t> (j)];
            for (int d = -4; d <= 4; ++d)   // main lobe + first sidelobes of the Hann window
                tonal[static_cast<size_t> (std::clamp (k + d, 0, M))] = 1;
        }

        const float invSumW2 = 1.0f / (0.375f * static_cast<float> (N));   // 1 / sum(w^2) for Hann
        const float floorRms = 1.0e-5f;                                   // ~ -100 dBFS gate

        const int nb = static_cast<int> (bandLoBin.size());
        for (int b = 0; b < nb; ++b)
        {
            const int lo = bandLoBin[static_cast<size_t> (b)];
            const int hi = bandHiBin[static_cast<size_t> (b)];
            int cnt = 0;
            for (int k = lo; k < hi; ++k)
                if (!tonal[static_cast<size_t> (k)])
                    scoreTmp[static_cast<size_t> (cnt++)] = m2[static_cast<size_t> (k)];

            float rms = 0.0f;
            if (cnt > 0)
            {
                float meanP;
                if (cnt >= 4)
                {
                    // 25th percentile of an exponential (noise power) distribution = 0.2877 * mean
                    const int q = cnt / 4;
                    std::nth_element (scoreTmp.begin(), scoreTmp.begin() + q, scoreTmp.begin() + cnt);
                    meanP = scoreTmp[static_cast<size_t> (q)] * 3.4761f;
                }
                else
                {
                    const float mn = *std::min_element (scoreTmp.begin(), scoreTmp.begin() + cnt);
                    meanP = mn * static_cast<float> (cnt);
                }
                rms = std::sqrt (meanP * invSumW2);
            }
            rms = std::max (0.0f, rms - floorRms);

            float& smoothed = ch.bandRms[static_cast<size_t> (b)];
            if (!ch.noise.live) smoothed = rms;
            else                smoothed += 0.35f * (rms - smoothed);
        }
    }

    void updateNoise (Channel& ch, int np, double nCenter)
    {
        auto& nz = ch.noise;
        const int ringHops = nsN / hop + 2;

        if (residual <= 0.0f)
        {
            // let the frames already queued play out, then switch off
            if (nz.live && ++nz.fadeHops >= ringHops)
                nz.clear();
            return;
        }

        nz.live = true;
        nz.fadeHops = 0;

        estimateNoiseShape (ch, np);

        // Energy budget per coarse band: the short-time source energy that the sines do not carry.
        shortBandPower (ch, nCenter, envPsrcN.data());
        const float nyq = static_cast<float> (0.5 * fs);
        const int nFine = static_cast<int> (bandLoBin.size());

        for (int e = 0; e < nEnv; ++e)
        {
            envBudget[static_cast<size_t> (e)] = std::max (0.0f, envPsrcN[static_cast<size_t> (e)] - envPsin[static_cast<size_t> (e)]);
            envFineP[static_cast<size_t> (e)] = 0.0f;
        }
        for (int b = 0; b < nFine; ++b)
        {
            const int e = envOfFine[static_cast<size_t> (b)];
            if (e >= 0)
            {
                const float r = ch.bandRms[static_cast<size_t> (b)];
                envFineP[static_cast<size_t> (e)] += r * r * fineBw[static_cast<size_t> (b)] / nyq;
            }
        }

        for (int b = 0; b < nFine; ++b)
        {
            float rms = ch.bandRms[static_cast<size_t> (b)];
            const int e = envOfFine[static_cast<size_t> (b)];
            if (e >= 0)
            {
                const float budget = envBudget[static_cast<size_t> (e)];
                const float fineP = envFineP[static_cast<size_t> (e)];
                if (fineP > 1.0e-14f)
                    rms *= std::min (std::sqrt (budget / fineP), 30.0f);
                else
                {
                    const float bwEnv = envEdgeHz[static_cast<size_t> (e + 1)] - envEdgeHz[static_cast<size_t> (e)];
                    rms = std::sqrt (budget / std::max (bwEnv / nyq, 1.0e-6f));
                }
            }
            noiseRms[static_cast<size_t> (b)] = rms;
        }

        // random-phase spectrum -> inverse FFT -> Hann window -> overlap-add into the ring
        const float level = std::sqrt (residual) * std::sqrt (static_cast<float> (nsN) / 1.5f);
        nsRe[0] = nsIm[0] = 0.0f;
        nsRe[static_cast<size_t> (nsN / 2)] = nsIm[static_cast<size_t> (nsN / 2)] = 0.0f;
        for (int k = 1; k < nsN / 2; ++k)
        {
            const int b = nsBinBand[static_cast<size_t> (k)];
            const float a = (b >= 0) ? noiseRms[static_cast<size_t> (b)] * level : 0.0f;
            float s, c;
            fastSinCos (nz.nextAngle(), s, c);
            nsRe[static_cast<size_t> (k)] = a * c;
            nsIm[static_cast<size_t> (k)] = a * s;
        }
        nsFFT.inverse (nsRe.data(), nsIm.data(), nsOut.data());

        const int64_t start = outCount + hop - 1;
        for (int i = 0; i < nsN; ++i)
            nz.ring[static_cast<size_t> ((start + i) & nz.mask)] += nsOut[static_cast<size_t> (i)] * nsWin[static_cast<size_t> (i)];
    }

    // ------------------------------------------------------- one-time setup
    void prepareShortAnalysis()
    {
        int so = 7;
        while (so < 11 && (1 << so) < static_cast<int> (std::lround (fs * kShortSeconds))) ++so;
        sN = 1 << so;
        sM = sN / 2;
        sfft.init (so);
        sBinHz = static_cast<float> (fs / sN);
        swin.resize (static_cast<size_t> (sN));
        for (int i = 0; i < sN; ++i)
            swin[static_cast<size_t> (i)] = 0.5f * (1.0f - std::cos (kTwoPi * static_cast<float> (i) / static_cast<float> (sN)));
        sframe.assign (static_cast<size_t> (sN), 0.0f);
        sre.assign (static_cast<size_t> (sM + 2), 0.0f);
        sim.assign (static_cast<size_t> (sM + 2), 0.0f);

        // coarse bands (~half octave, at least two short-FFT bins wide), starting at 250 Hz
        envEdgeHz.clear(); envLoBin.clear(); envHiBin.clear();
        const double top = 0.49 * fs;
        double f = 250.0;
        envEdgeHz.push_back (static_cast<float> (f));
        while (f < top)
        {
            f = std::max (f * 1.41, f + 2.0 * static_cast<double> (sBinHz));
            envEdgeHz.push_back (static_cast<float> (std::min (f, top)));
        }
        for (size_t b = 0; b + 1 < envEdgeHz.size(); ++b)
        {
            const int lo = std::clamp (static_cast<int> (std::ceil (static_cast<double> (envEdgeHz[b]) / static_cast<double> (sBinHz))), 1, sM - 1);
            const int hi = std::clamp (static_cast<int> (std::ceil (static_cast<double> (envEdgeHz[b + 1]) / static_cast<double> (sBinHz))), lo + 1, sM);
            envLoBin.push_back (lo);
            envHiBin.push_back (hi);
        }
        nEnv = static_cast<int> (envLoBin.size());
        const size_t ne = static_cast<size_t> (nEnv + 1);
        envPsrc.assign (ne, 0.0f);
        envPsrcN.assign (ne, 0.0f);
        envPwet.assign (ne, 0.0f);
        envPsin.assign (ne, 0.0f);
        envGain.assign (ne, 1.0f);
        envBudget.assign (ne, 0.0f);
        envFineP.assign (ne, 0.0f);

        // How a sinusoid's power spreads over the coarse bands when measured with the short
        // Hann window (its main lobe is a few bins wide). Indexed by LONG-FFT bin.
        auto hannKernel = [] (double d)   // power fraction landing in the bin at offset d from the sinusoid
        {
            const double pi = 3.14159265358979323846;
            const double ad = std::fabs (d);
            double w;
            if (ad < 1.0e-9) w = 1.0;
            else if (std::fabs (1.0 - ad * ad) < 1.0e-6) w = 0.5;
            else w = std::sin (pi * ad) / (pi * ad * (1.0 - ad * ad));
            return w * w / 1.5;   // the kernel sums to 1 over integer offsets
        };
        std::vector<int> binToEnv (static_cast<size_t> (sM + 2), -1);
        for (int b = 0; b < nEnv; ++b)
            for (int k = envLoBin[static_cast<size_t> (b)]; k < envHiBin[static_cast<size_t> (b)]; ++k)
                binToEnv[static_cast<size_t> (k)] = b;

        kernLut.assign (4 * 32 + 2, 0.0f);
        for (size_t i = 0; i < kernLut.size(); ++i)
        {
            const double d = static_cast<double> (i) / 32.0;
            double w;
            if (d < 1.0e-9) w = 1.0;
            else if (std::fabs (1.0 - d * d) < 1.0e-6) w = 0.5;
            else w = std::sin (3.14159265358979323846 * d) / (3.14159265358979323846 * d * (1.0 - d * d));
            kernLut[i] = static_cast<float> (w);
        }
        swr.assign (static_cast<size_t> (sM + 2), 0.0f);
        swi.assign (static_cast<size_t> (sM + 2), 0.0f);

        envKern.assign (static_cast<size_t> (nEnv) * static_cast<size_t> (M + 1), 0.0f);
        for (int i = 0; i <= M; ++i)
        {
            const double x = static_cast<double> (i) * static_cast<double> (binHz) / static_cast<double> (sBinHz);
            const int j0 = static_cast<int> (std::floor (x));
            for (int j = j0 - 5; j <= j0 + 6; ++j)
            {
                if (j < 1 || j > sM - 1) continue;
                const int b = binToEnv[static_cast<size_t> (j)];
                if (b >= 0)
                    envKern[static_cast<size_t> (b) * static_cast<size_t> (M + 1) + static_cast<size_t> (i)] += static_cast<float> (hannKernel (static_cast<double> (j) - x));
            }
        }
    }

    void prepareNoise()
    {
        // fine noise-shape bands (log spaced, >= 2 long-FFT bins wide), from 40 Hz
        bandLoBin.clear(); bandHiBin.clear(); bandLoHz.clear(); bandHiHz.clear();
        const double fTop = std::min (0.49 * fs, 0.5 * fs - 1.0);
        double f = 40.0;
        std::vector<double> edges { f };
        while (f < fTop && edges.size() < 96)
        {
            f = std::max (f * 1.105, f + 2.0 * static_cast<double> (binHz));
            edges.push_back (std::min (f, fTop));
            if (f >= fTop) break;
        }
        for (size_t b = 0; b + 1 < edges.size(); ++b)
        {
            const double lo = edges[b], hi = edges[b + 1];
            const int loBin = std::clamp (static_cast<int> (std::floor (lo / static_cast<double> (binHz))), 1, M - 1);
            const int hiBin = std::clamp (static_cast<int> (std::ceil (hi / static_cast<double> (binHz))), loBin + 1, M);
            bandLoHz.push_back (static_cast<float> (lo));
            bandHiHz.push_back (static_cast<float> (hi));
            bandLoBin.push_back (loBin);
            bandHiBin.push_back (hiBin);
        }

        const size_t nFine = bandLoBin.size();
        noiseRms.assign (nFine + 8, 0.0f);
        envOfFine.assign (nFine, -1);
        fineBw.assign (nFine, 0.0f);
        for (size_t b = 0; b < nFine; ++b)
        {
            const float fc = std::sqrt (bandLoHz[b] * bandHiHz[b]);
            fineBw[b] = bandHiHz[b] - bandLoHz[b];
            for (int e = 0; e < nEnv; ++e)
                if (fc >= envEdgeHz[static_cast<size_t> (e)] && fc < envEdgeHz[static_cast<size_t> (e + 1)]) { envOfFine[b] = e; break; }
        }

        // overlap-add synthesis: frame = 4 hops, Hann window, 75% overlap
        nsN = std::max (128, nextPow2 (4 * hop));
        int nso = 0;
        while ((1 << nso) < nsN) ++nso;
        nsFFT.init (nso);
        nsWin.resize (static_cast<size_t> (nsN));
        for (int i = 0; i < nsN; ++i)   // Hann window / sqrt(sum of squared overlapping windows = 1.5)
            nsWin[static_cast<size_t> (i)] = 0.5f * (1.0f - std::cos (kTwoPi * static_cast<float> (i) / static_cast<float> (nsN)));
        nsRe.assign (static_cast<size_t> (nsN / 2 + 1), 0.0f);
        nsIm.assign (static_cast<size_t> (nsN / 2 + 1), 0.0f);
        nsOut.assign (static_cast<size_t> (nsN), 0.0f);

        nsBinBand.assign (static_cast<size_t> (nsN / 2 + 1), -1);
        const float nsBinHz = static_cast<float> (fs / nsN);
        for (int k = 1; k < nsN / 2; ++k)
        {
            const float fk = static_cast<float> (k) * nsBinHz;
            for (size_t b = 0; b < nFine; ++b)
                if (fk >= bandLoHz[b] && fk < bandHiHz[b]) { nsBinBand[static_cast<size_t> (k)] = static_cast<int> (b); break; }
        }

        ringSize = nextPow2 (8 * static_cast<int64_t> (hop) + static_cast<int64_t> (nsN));
    }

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
    double lagMax = 0.0;
    int hopCounter = 0;

    int seed = 42;
    int bankSize = kMaxPartials;
    float residual = 0.0f;

    RealFFT fft;
    std::vector<float> window, frame, tmp, re, im, m2, selTilt;
    std::vector<uint8_t> tonal;

    std::vector<int> candBin, pkBin, pkSlot, pkBand;
    std::vector<float> candMag, pkMag, pkScore, scoreTmp, pkFreq, pkAmp, pkCr, pkCi;
    std::vector<uint8_t> pkBorn;
    std::vector<float> detune;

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
