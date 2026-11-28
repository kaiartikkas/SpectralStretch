// Analysis.cpp
// ----------------------------------------------------------------------------
// SpectralStretch engine: short-window / noise-layer analysis.
// (Split out of the former single-header engine; behaviour unchanged.)
//
//   prepareShortAnalysis()  one-time setup of the short FFT + coarse bands + kernels
//   prepareNoise()          one-time setup of the fine bands + residual overlap-add frame
//   hannKernelLut()         Hann kernel magnitude table (interpolated)
//   shortBandPower()        short-window signal power per coarse band
//   estimateNoiseShape()    noise-floor shape between the partials (fine bands, view)
//   subtractSinusoid()      (task 05a) subtract one partial's complex Hann-lobe spectrum
//   updateNoise()           per-hop measured-residual synthesis (step 9 of the pipeline)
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

// Short-window signal power per coarse band (same units as a sinusoid's A^2/2).
void SpectralEngine::shortBandPower (const Channel& ch, double center, float* out, Interp interp)
{
    loadFrameN (ch, center, sN, swin.data(), sframe.data(), interp);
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

// ------------------------------------------------------ measured residual
// (task 05a) Subtract one measured sinusoid's complex Hann-lobe spectrum from (re, im), a
// spectrum of length n. The partial is A·cos(2π f (t − centre)/fs + φ) windowed by the
// periodic Hann of length n. Its DFT at bin k is
//     X[k] = (A/2)·e^{iφ}·e^{−iπν}·W(ν−k)  +  (A/2)·e^{−iφ}·e^{+iπν}·W(−ν−k),   ν = f·n/fs,
// where W is the exact discrete Hann transform (kernRe/kernIm, built for n in prepareNoise).
// The second term is the negative-frequency image, which only lands in the positive bins for
// partials below ~4 bins (a 60 Hz bass at n = 256). Using the exact complex kernel (not the
// real |sinc| approximation) matters: the continuous-kernel phase error is ~π·d/n at the
// lobe edges, which leaves a −35…−45 dB copy of the partial in the residual.
void SpectralEngine::subtractSinusoid (int n, float freq, float amp, float cr, float ci,
                                       float advSamples, float* specRe, float* specIm) const noexcept
{
    if (!(amp > 0.0f)) return;

    const float x = freq * static_cast<float> (n) / static_cast<float> (fs);   // bins
    const float a = 0.25f * static_cast<float> (n) * amp;   // (A/2) · W(0), W(0) = n/2

    // P = a · e^{iφ'} · e^{−iπν}, with φ' the phase at the residual frame's centre.
    float s1, c1, s2, c2;
    fastSinCos (kTwoPi * freq * advSamples / static_cast<float> (fs), s1, c1);   // e^{i·advance}
    fastSinCos (kPi * x, s2, c2);                                               // e^{iπν}
    const float c = cr * c1 - ci * s1;      // e^{iφ'} = e^{iφ} · e^{i·advance}
    const float s = cr * s1 + ci * c1;
    const float pre = a * (c * c2 + s * s2);   // a · e^{iφ'} · e^{−iπν}
    const float pim = a * (s * c2 - c * s2);

    const int kMax = n / 2 - 1;
    const int k0 = static_cast<int> (std::floor (x));

    auto kern = [this] (float d, float& wr, float& wi)   // W(d)/(n/2), d = |offset| in bins
    {
        if (d >= 3.99f) { wr = wi = 0.0f; return; }
        const float pos = d * 32.0f;
        const int i = static_cast<int> (pos);
        const float fr = pos - static_cast<float> (i);
        wr = kernRe[static_cast<size_t> (i)] * (1.0f - fr) + kernRe[static_cast<size_t> (i + 1)] * fr;
        wi = kernIm[static_cast<size_t> (i)] * (1.0f - fr) + kernIm[static_cast<size_t> (i + 1)] * fr;
    };

    for (int k = k0 - 3; k <= k0 + 4; ++k)   // main lobe + first sidelobes
    {
        if (k < 1 || k > kMax) continue;
        const float d = x - static_cast<float> (k);
        float wr, wi;
        kern (std::fabs (d), wr, wi);
        if (d < 0.0f) wi = -wi;              // W(−d) = conj(W(d))
        specRe[k] -= pre * wr - pim * wi;
        specIm[k] -= pre * wi + pim * wr;
    }

    // negative-frequency image (conj(P · W(ν+k)))
    if (x < 4.0f)
    {
        const int k0i = static_cast<int> (std::floor (-x));
        for (int k = k0i - 3; k <= k0i + 4; ++k)
        {
            if (k < 1 || k > kMax) continue;
            float wr, wi;
            kern (x + static_cast<float> (k), wr, wi);
            const float qre = pre * wr - pim * wi;
            const float qim = pre * wi + pim * wr;
            specRe[k] -= qre;
            specIm[k] += qim;
        }
    }
}

// Step 9: the residual layer (task 05a: measured/correlated residual).
//
// The legacy layer synthesised a *random-phase* spectrum from a per-band noise-floor
// estimate. Random phase can only add an UNcorrelated copy of the true residual, which
// doubles the error energy and measurably LOWERED wet-vs-dry SNR at every bank size
// (tests/data/prog-amen-8a.wav, bank 512: 9.3 -> 5.9 dB at residual 100%). The layer now
// carries the MEASURED residual:
//
//     residual frame = input short frame (length nsN, centred on nCenter)
//                    − the complex spectrum of the partials the sine bank emits
//
// Both are on the same periodic-Hann grid, so the subtraction is exact sample by sample.
// The inverse FFT is therefore the true unmodelled content of that frame *with the input's
// phase*, and the Hann overlap-add (>= 4x, hop = N/32, sum(w^2) = 3/8·nsN/hop) reconstructs
// it: partials + layer reproduce the input, so the residual cancels the model error instead
// of doubling it.
//
// The model amplitudes are the measured, PRE-gate values (pkAmpMeas), not the shaped ones:
// the residual is "what the analysis model does not capture", so the artistic controls
// (floor/loudness gate, tilt, sine limiter, formant, envelope lock, comp) stay as deltas on
// top of a fully reconstructed signal instead of being undone by the layer. Floor-gated
// peaks are subtracted explicitly (pickPeaks records them) so the floor gate still gates;
// the loudness gate is covered by pkAmpMeas being copied before it. Clone ghosts are NOT
// subtracted (they are not in the input; the layer must not cancel them).
//
// `residual` blends the layer (0 = exact no-op, the early return below; 1 = full measured
// residual). The frame length is the existing synthesis grid nsN = max(128, nextPow2(4·hop)):
// >= 4x Hann overlap at every FFT size, and ~the short analysis window at the Auto sizes
// (both ~5.3 ms), so the residual is measured at nearly the lock's time resolution. When an
// explicit FFT size makes nsN differ from sN the residual uses the nsN window (documented
// approximation: same short scale, a factor <= 2 coarser/finer).
void SpectralEngine::updateNoise (Channel& ch, int np, double center, double nCenter, const Params& p)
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

    // The smoothed noise-floor shape still feeds the spectrum view's residual meter; it no
    // longer drives the synthesis.
    estimateNoiseShape (ch, np);

    // ---- measured residual spectrum, on the same Hann grid as the overlap-add
    loadFrameN (ch, nCenter, nsN, nsWin.data(), nsFrame.data(), p.interpolation);
    nsFFT.forward (nsFrame.data(), nsRe.data(), nsIm.data());

    // ---- subtract the partials the bank emits (measured freq / amplitude / phase)
    const float advSamples = static_cast<float> (nCenter - center);
    const bool cloneOn = p.cloneAmount > 0.0f;
    for (int j = 0; j < np; ++j)
    {
        if (pkSlot[static_cast<size_t> (j)] < 0) continue;                // not emitted by the bank
        if (cloneOn && pkGhost[static_cast<size_t> (j)] != 0) continue;   // ghost: not in the input
        // The residual is "what the analysis model does not capture": the measured amplitude
        // (pkAmpMeas: pre-gate and unshaped). The step-5 comp, the envelope lock and the
        // artistic controls are NOT in the model, so they stay deltas on top of the
        // reconstruction (and the comp can never re-boost the residual - task 05a).
        const float a = pkAmpMeas[static_cast<size_t> (j)];
        subtractSinusoid (nsN, pkFreq[static_cast<size_t> (j)], a,
                          pkCr[static_cast<size_t> (j)], pkCi[static_cast<size_t> (j)], advSamples,
                          nsRe.data(), nsIm.data());
    }
    // ---- floor-gated peaks: removed from the bank, so they must not return via the layer
    for (int i = 0; i < floorPeakCount; ++i)
        subtractSinusoid (nsN, floorPeakFreq[static_cast<size_t> (i)], floorPeakAmp[static_cast<size_t> (i)],
                          floorPeakCr[static_cast<size_t> (i)], floorPeakCi[static_cast<size_t> (i)], advSamples,
                          nsRe.data(), nsIm.data());

    // DC / Nyquist are not reconstructed: the long-window amplitude/phase measurement is
    // too biased near DC for the model to cancel them, and the legacy layer zeroed them too.
    nsRe[0] = nsIm[0] = 0.0f;
    nsRe[static_cast<size_t> (nsN / 2)] = nsIm[static_cast<size_t> (nsN / 2)] = 0.0f;

    // blend: `residual` scales the layer's ENERGY (amplitude = sqrt(residual)), matching the
    // step-5 split (the sines keep 1 - residual of the unmodelled energy, the layer adds
    // residual of it), then inverse FFT.
    const float scale = std::sqrt (residual);
    for (int k = 1; k < nsN / 2; ++k)
    {
        nsRe[static_cast<size_t> (k)] *= scale;
        nsIm[static_cast<size_t> (k)] *= scale;
    }
    nsFFT.inverse (nsRe.data(), nsIm.data(), nsOut.data());

    // Hann overlap-add, normalised by the sum of squared overlapping windows (3/8 · nsN/hop)
    const float olaGain = 1.0f / (0.375f * static_cast<float> (nsN) / static_cast<float> (hop));
    const int64_t start = outCount;
    for (int i = 0; i < nsN; ++i)
        nz.ring[static_cast<size_t> ((start + i) & nz.mask)]
            += nsOut[static_cast<size_t> (i)] * nsWin[static_cast<size_t> (i)] * olaGain;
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
    envPwet.assign (ne, 0.0f);
    envGain.assign (ne, 1.0f);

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

    // Residual analysis/synthesis frame: 4 hops, Hann window, >= 4x overlap. The measured
    // residual (updateNoise) is analysed and overlap-added on this grid.
    nsN = std::max (128, nextPow2 (4 * hop));
    int nso = 0;
    while ((1 << nso) < nsN) ++nso;
    nsFFT.init (nso);
    nsWin.resize (static_cast<size_t> (nsN));
    for (int i = 0; i < nsN; ++i)   // Hann window / sqrt(sum of squared overlapping windows = 1.5)
        nsWin[static_cast<size_t> (i)] = 0.5f * (1.0f - std::cos (kTwoPi * static_cast<float> (i) / static_cast<float> (nsN)));
    nsFrame.assign (static_cast<size_t> (nsN), 0.0f);
    nsRe.assign (static_cast<size_t> (nsN / 2 + 1), 0.0f);
    nsIm.assign (static_cast<size_t> (nsN / 2 + 1), 0.0f);
    nsOut.assign (static_cast<size_t> (nsN), 0.0f);

    // Exact discrete periodic-Hann transform W(d) = sum_i w[i] e^{i2πdi/nsN}, normalised by
    // W(0) = nsN/2, tabulated for |d| in [0,4). The residual model subtracts each partial's
    // complex lobe with it (subtractSinusoid); the magnitude-only hannKernelLut is too coarse
    // in phase near the lobe edges (-35..-45 dB leftovers, worst for low partials).
    kernRe.assign (4 * 32 + 2, 0.0f);
    kernIm.assign (4 * 32 + 2, 0.0f);
    {
        const double dn = static_cast<double> (nsN);
        auto S = [dn] (double xx, double& sr, double& si)
        {
            const double mag = (std::fabs (xx) < 1.0e-9) ? dn
                             : std::sin (M_PI * xx) / std::sin (M_PI * xx / dn);
            const double ph = M_PI * xx * (dn - 1.0) / dn;
            sr = mag * std::cos (ph);
            si = mag * std::sin (ph);
        };
        for (size_t i = 0; i < kernRe.size(); ++i)
        {
            const double d = static_cast<double> (i) / 32.0;
            double r0, i0, rp1, ip1, rm1, im1;
            S (d, r0, i0); S (d + 1.0, rp1, ip1); S (d - 1.0, rm1, im1);
            const double inv = 2.0 / dn;   // 1/W(0) = 2/nsN
            kernRe[i] = static_cast<float> ((0.5 * r0 - 0.25 * rp1 - 0.25 * rm1) * inv);
            kernIm[i] = static_cast<float> ((0.5 * i0 - 0.25 * ip1 - 0.25 * im1) * inv);
        }
    }

    ringSize = nextPow2 (8 * static_cast<int64_t> (hop) + static_cast<int64_t> (nsN));
}

} // namespace ss
