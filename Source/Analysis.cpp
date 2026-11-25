// Analysis.cpp
// ----------------------------------------------------------------------------
// SpectralStretch engine: short-window / noise-layer analysis.
// (Split out of the former single-header engine; behaviour unchanged.)
//
//   prepareShortAnalysis()  one-time setup of the short FFT + coarse bands + kernels
//   prepareNoise()          one-time setup of the fine noise bands + overlap-add frame
//   hannKernelLut()         Hann kernel magnitude table (interpolated)
//   addBandPower()          spread a sinusoid's power over the coarse bands
//   shortBandPower()        short-window signal power per coarse band
//   estimateNoiseShape()    noise-floor shape between the partials (fine bands)
//   updateNoise()           per-hop noise-layer synthesis (step 9 of the pipeline)
// ----------------------------------------------------------------------------

#include "SpectralEngine.h"

#include <cmath>

namespace ss
{

// Hann window transform magnitude, normalised to 1 at the centre: sinc(d) / (1 - d^2).
// Tabulated for |d| < 4 bins.
float SpectralEngine::hannKernelLut (float d) const noexcept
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
void SpectralEngine::addBandPower (int bin, float a, float* out) const noexcept
{
    const float p = 0.5f * a * a;
    const size_t stride = static_cast<size_t> (M + 1);
    for (int b = 0; b < nEnv; ++b)
        out[b] += p * envKern[static_cast<size_t> (b) * stride + static_cast<size_t> (bin)];
}

// Short-window signal power per coarse band (same units as a sinusoid's A^2/2).
void SpectralEngine::shortBandPower (const Channel& ch, double center, float* out, bool interpolationCubic)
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

// --------------------------------------------------------- noise layer
// Shape of the noise floor between the partials (fine bands), from the long window.
// Uses a low percentile of the non-tonal bins (robust against window sidelobes).
void SpectralEngine::estimateNoiseShape (Channel& ch, int np)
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

void SpectralEngine::updateNoise (Channel& ch, int np, double nCenter)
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
void SpectralEngine::prepareShortAnalysis()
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

void SpectralEngine::prepareNoise()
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

} // namespace ss
