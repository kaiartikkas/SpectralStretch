// Shaping.cpp
// ----------------------------------------------------------------------------
// SpectralStretch engine: the v5 artistic shaping stages.
// (Split out of the former single-header engine; behaviour unchanged.)
//
//   refinePeaks()         step 4: refine freq/amp/phase, sine limiter, spectral tilt
//   applyLoudnessGate()   step 5: loudness gate ("peak killer"), energy compensation
//   envelopeLock()        step 6: short-window band-energy lock (attack boost / echo cut)
//
// Every stage is an exact identity at its default parameter value, so the
// v4 identity test (run_tests) keeps passing while any of them is disabled.
// ----------------------------------------------------------------------------

#include "SpectralEngine.h"

#include <cmath>

namespace ss
{

// Step 4: refine frequency / amplitude / phase of each kept peak,
// then apply the Sine Limiter and Spectral Tilt (v5 shaping stages).
// The unshaped amplitude (before the limiter + tilt) is stored as pkAmpRaw for the
// envelope lock's energy error, so the lock does not fight the artistic shaping.
void SpectralEngine::refinePeaks (const float* P, const float* R, const float* I, int np, const Params& p, float& ePart)
{
    const float ampScale = 4.0f / static_cast<float> (N);   // Hann coherent gain
    ePart = 0.0f;
    for (int j = 0; j < np; ++j)
    {
        const int k = pkBin[static_cast<size_t> (j)];
        const float l0 = fastLog (P[k - 1] + 1.0e-30f);
        const float l1 = fastLog (P[k] + 1.0e-30f);
        const float l2 = fastLog (P[k + 1] + 1.0e-30f);
        const float den = l0 - 2.0f * l1 + l2;
        float pb = (den < -1.0e-6f) ? 0.5f * (l0 - l2) / den : 0.0f;
        pb = std::clamp (pb, -0.5f, 0.5f);

        const float mag = pkMag[static_cast<size_t> (j)];
        const float magPk = mag * fastExpSmall (std::clamp (-0.125f * (l0 - l2) * pb, -0.7f, 0.7f));
        float A = magPk * ampScale;

        const float freq = (static_cast<float> (k) + pb) * binHz;

        // Unshaped amplitude (before the Sine Limiter + Spectral Tilt). At the default
        // settings (limiter off, tilt 0) this is bit-identical to the shaped value below.
        pkAmpRaw[static_cast<size_t> (j)] = A;

        // Sine Limiter (saturation stage, before loudness compensation)
        A = softLimit (A, p.sineLimiterThreshold);

        // Spectral tilt: Gain(f) = (f / 1 kHz)^tilt
        if (p.spectralTilt != 0.0f)
            A *= std::pow (freq * 0.001f, p.spectralTilt);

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
}

// Step 5: loudness gate ("peak killer") + energy-matching compensation, smoothed over hops.
void SpectralEngine::applyLoudnessGate (Channel& ch, const float* P, int np, float& ePart, const Params& p)
{
    // Loudness gate ("peak killer"): partials louder than the threshold are silenced.
    // 0 dB or above = off. Compensation below then accounts for the killed peaks.
    if (p.loudnessGate < 0.0f)
    {
        const float loudnessThreshold = std::pow (10.0f, p.loudnessGate / 20.0f);
        ePart = 0.0f;
        for (int j = 0; j < np; ++j)
        {
            float& a = pkAmp[static_cast<size_t> (j)];
            if (a > loudnessThreshold)
            {
                a = 0.0f;
                pkAmpRaw[static_cast<size_t> (j)] = 0.0f;   // gated out: contribute nothing to the lock's wet energy either
            }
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
}

// Step 6: short-window band energy: pulls partial levels towards the true short-time
// energy. Attenuates pre-/post-echo; boosts only on a detected attack.
//
// The lock's "wet" energy is computed from the UNSHAPED partial amplitudes (pkAmpRaw:
// before the Sine Limiter + Spectral Tilt, but after the loudness gate) scaled by the actual
// output compensation ch.comp; the resulting per-band gain is then applied to the SHAPED
// partials (in updateRotors). The lock therefore compares the reconstructed signal minus the
// intentional artistic gain against the source: limiter/tilt pass through untouched, while
// the loudness gate's energy compensation is still normalised per band. At the default
// settings unshaped == shaped, so the computed gain is unchanged from before and the default
// reconstruction is bit-identical.
void SpectralEngine::envelopeLock (Channel& ch, double center, int np, const Params& p)
{
    shortBandPower (ch, center, envPsrc.data(), p.interpolationCubic);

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
        const float a = 0.25f * static_cast<float> (sN) * pkAmpRaw[static_cast<size_t> (j)] * ch.comp;   // (A/2) * sum(w), unshaped amps + output comp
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
}

} // namespace ss
