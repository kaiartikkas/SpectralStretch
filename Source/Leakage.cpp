// Leakage.cpp
// ----------------------------------------------------------------------------
// SpectralStretch engine: step-4 pass 1b, the JOINT (leakage-corrected) re-estimation of the
// measured partials (task 13), plus the exact long-window Hann kernel it needs.
//
// Step 4's three-bin log-parabolic estimator treats every peak as an ISOLATED windowed
// sinusoid, but a close neighbour's Hann lobe reaches into those three bins. This step
// subtracts the other peaks' exact complex lobes (and every peak's own negative-frequency
// image) from each peak's three measurement bins, then re-estimates it with the same
// estimator + calibration. Split out of Shaping.cpp so each module stays small and the
// algorithm keeps its own documented home (see architecture.md §2/§3).
// ----------------------------------------------------------------------------

#include "SpectralEngine.h"

#include <cmath>

namespace ss
{

// (task 13) Exact discrete periodic-Hann transform W(d), normalised by W(0) = n/2, tabulated
// for |d| in [0, 4) at 1/32-bin resolution, using the same analytic form as the residual's
// kernel (prepareNoise). The step-4 pass-1b leakage correction subtracts each partial's
// complex lobe from a neighbour's measurement bins, so it needs the complex kernel (phase
// included) at the LONG window length N, not the residual frame's nsN.
void SpectralEngine::buildLongKernel()
{
    kernNRe.assign (4 * 32 + 2, 0.0f);
    kernNIm.assign (4 * 32 + 2, 0.0f);
    const double dn = static_cast<double> (N);
    auto S = [dn] (double xx, double& sr, double& si)
    {
        const double mag = (std::fabs (xx) < 1.0e-9) ? dn
                         : std::sin (M_PI * xx) / std::sin (M_PI * xx / dn);
        const double ph = M_PI * xx * (dn - 1.0) / dn;
        sr = mag * std::cos (ph);
        si = mag * std::sin (ph);
    };
    for (size_t i = 0; i < kernNRe.size(); ++i)
    {
        const double d = static_cast<double> (i) / 32.0;
        double r0, i0, rp1, ip1, rm1, im1;
        S (d, r0, i0); S (d + 1.0, rp1, ip1); S (d - 1.0, rm1, im1);
        const double inv = 2.0 / dn;   // 1/W(0) = 2/N
        kernNRe[i] = static_cast<float> ((0.5 * r0 - 0.25 * rp1 - 0.25 * rm1) * inv);
        kernNIm[i] = static_cast<float> ((0.5 * i0 - 0.25 * ip1 - 0.25 * im1) * inv);
    }
}

// Step 4 pass 1b (task 13): joint (leakage-corrected) re-estimation of the measured peaks.
//
// Step 4's three-bin log-parabolic estimator treats every peak as an ISOLATED windowed
// sinusoid. A neighbouring partial's Hann lobe, however, reaches into the peak's three bins
// (only ~-31 dB down at 2.5 bins, ~-40 dB at 3 bins), so a close second partial biases the
// measured amplitude/phase/offset by an amount that BEATS at the frequency difference: the
// model then emits a spurious sideband the true signal does not have. Measured on two steady
// tones 68 Hz apart (N = 2048): wet-vs-dry SNR 43.9 dB, while the same tones far apart
// reconstruct at 101.6 dB - the leakage, not the tracker, is the error there.
//
// This step makes the model consistent: every peak's three measurement bins are corrected by
// subtracting the other (already measured) peaks' exact complex lobes there, and the peak is
// re-estimated with the same estimator + calibration table. It is one Jacobi step (all
// corrections use the pass-1 parameters, so the result is order-independent and L/R symmetric);
// a second step was measured to add ~2 dB on the close-tone chord but doubles this step's cost,
// so the CPU budget keeps one (see architecture.md §7/§9).
//
// The exact relation for the long window is the residual model's (see subtractSinusoid): the
// complex value at bin k of a partial (A, phi) at nu = f·N/fs bins is
//     (A/2)·e^{i phi}·e^{-i pi nu}·W^(nu-k)              (positive-frequency lobe)
//   + conj of that at (nu+k)                             (negative-frequency image)
// with W^ = W/(N/2) from buildLongKernel(). The image reaches the positive bins only for
// nu < 4 (bass near the analyser's low cut), where it is the dominant bias: it inflates the
// partial's bin 0 by up to 2x and made 30 Hz reconstruct at 23.8 dB. The model contains both
// terms; only the positive lobe is kept from the peak's OWN contribution, because the
// re-estimation models the positive lobe alone.
void SpectralEngine::leakageCorrect (int np)
{
    if (np < 1) return;

    const float nOverFs = static_cast<float> (N) / static_cast<float> (fs);
    const float ampScale = 4.0f / static_cast<float> (N);
    const float* R = re.data();
    const float* I = im.data();
    float* modRe = pkModRe.data();
    float* modIm = pkModIm.data();

    // Bin range any live peak's kernel can touch (the model array is only cleared there).
    int binLo = M, binHi = 0;
    for (int j = 0; j < np; ++j)
    {
        const int k0 = static_cast<int> (std::floor (pkFreq[static_cast<size_t> (j)] * nOverFs));
        binLo = std::min (binLo, std::max (k0 - 3, 0));
        binHi = std::max (binHi, std::min (k0 + 3, M));
    }

    // ---- 1. the model spectrum, plus each peak's own lobe at its 3 measurement bins ------
    // One O(np) sweep: a peak writes only its 7 kernel bins (+ its image bins for a low
    // partial) and every peak then reads its 3 bins back out, minus its OWN lobe, so only the
    // other peaks' leakage is removed. Interpolating the 1/32-bin kernel table keeps the
    // correction exact where the estimate is sensitive (the outer two of the three bins).
    for (int k = binLo; k <= binHi; ++k) { modRe[k] = 0.0f; modIm[k] = 0.0f; }
    for (int j = 0; j < np; ++j)
    {
        const size_t sj = static_cast<size_t> (j);
        const float x = pkFreq[sj] * nOverFs;
        float s, c;
        fastSinCos (kPi * x, s, c);                // e^{i pi nu}
        const float a = 0.25f * static_cast<float> (N) * pkAmpRaw[sj];
        const float cr = pkCr[sj], ci = pkCi[sj];
        const float pr = a * (cr * c + ci * s);    // pre = (A/2)·e^{i phi}·e^{-i pi nu}
        const float pim = a * (ci * c - cr * s);

        const int k = pkBin[sj];   // kLo >= 1 (pickPeaks), so k >= 1 and own[0..2] maps to k-1..k+1
        const int kl = k > 0 ? k - 1 : 0, kh = k < M ? k + 1 : M;
        const int k0 = static_cast<int> (std::floor (x));
        float* ownRe = &pkOwnRe[3 * sj];
        float* ownIm = &pkOwnIm[3 * sj];
        ownRe[0] = ownIm[0] = ownRe[1] = ownIm[1] = ownRe[2] = ownIm[2] = 0.0f;
        for (int m = std::max (k0 - 3, 0); m <= k0 + 3 && m <= M; ++m)
        {
            const float d = x - static_cast<float> (m);
            const float ad = std::fabs (d);
            if (ad >= 3.99f) continue;
            const float pos = ad * 32.0f;
            const int i = static_cast<int> (pos);
            const float fr = pos - static_cast<float> (i);
            const float wr = kernNRe[static_cast<size_t> (i)] * (1.0f - fr) + kernNRe[static_cast<size_t> (i + 1)] * fr;
            float wi = kernNIm[static_cast<size_t> (i)] * (1.0f - fr) + kernNIm[static_cast<size_t> (i + 1)] * fr;
            if (d < 0.0f) wi = -wi;                // W(-d) = conj(W(d))
            const float rr = pr * wr - pim * wi;
            const float ii = pr * wi + pim * wr;
            modRe[m] += rr; modIm[m] += ii;
            if (m >= kl && m <= kh) { ownRe[m - k + 1] = rr; ownIm[m - k + 1] = ii; }
        }
        if (x < 4.0f)   // the image lobe lives at bin -nu (folded onto the low bins)
            for (int m = 0, me = std::min (static_cast<int> (4.0f - x), M); m <= me; ++m)
            {
                const float d = x + static_cast<float> (m);
                if (d >= 3.99f) continue;
                const float pos = d * 32.0f;
                const int i = static_cast<int> (pos);
                const float fr = pos - static_cast<float> (i);
                const float wr = kernNRe[static_cast<size_t> (i)] * (1.0f - fr) + kernNRe[static_cast<size_t> (i + 1)] * fr;
                const float wi = kernNIm[static_cast<size_t> (i)] * (1.0f - fr) + kernNIm[static_cast<size_t> (i + 1)] * fr;
                modRe[m] += pr * wr - pim * wi;    // conj(pre·W^(nu+m)) is part of the model
                modIm[m] -= pr * wi + pim * wr;
            }
    }

    // ---- 2. re-estimate every peak on the leakage-corrected bins -------------------------
    for (int j = 0; j < np; ++j)
    {
        const size_t sj = static_cast<size_t> (j);
        const float fj = pkFreq[sj];
        const int k = pkBin[sj];
        const int mb[3] = { k > 0 ? k - 1 : 0, k, k < M ? k + 1 : M };
        const float* ownRe = &pkOwnRe[3 * sj];
        const float* ownIm = &pkOwnIm[3 * sj];
        float pr[3], pi[3], subMag = 0.0f;
        for (int b = 0; b < 3; ++b)
        {
            const float cr = modRe[mb[b]] - ownRe[b];
            const float ci = modIm[mb[b]] - ownIm[b];
            pr[b] = R[mb[b]] - cr;
            pi[b] = I[mb[b]] - ci;
            if (b == 1) subMag = std::sqrt (cr * cr + ci * ci);
        }
        const float measMag = std::sqrt (R[k] * R[k] + I[k] * I[k]);

        // The correction is a no-op far below the model's own accuracy: a well-separated peak
        // whose neighbours' lobes do not even reach its peak bin keeps its isolated estimate.
        const float p0 = pr[0] * pr[0] + pi[0] * pi[0];
        const float p1 = pr[1] * pr[1] + pi[1] * pi[1];
        const float p2 = pr[2] * pr[2] + pi[2] * pi[2];
        if (!(p1 > 0.0f) || !(subMag > 1.0e-3f * measMag))
        {
            pk2Freq[sj] = fj;
            pk2Amp[sj] = pkAmpRaw[sj];
            pk2Cr[sj] = pkCr[sj];
            pk2Ci[sj] = pkCi[sj];
            continue;
        }
        const float l0 = fastLog (p0 + 1.0e-30f);
        const float l1 = fastLog (p1 + 1.0e-30f);
        const float l2 = fastLog (p2 + 1.0e-30f);
        const float den = l0 - 2.0f * l1 + l2;
        // A FLAT profile after the correction has no measurable lobe curvature, so it is not a
        // resolvable isolated sinusoid (an exactly flat windowed-impulse spectrum is the
        // clearest case): the isolated-peak estimate is kept.
        if (den >= -1.0e-6f)
        {
            pk2Freq[sj] = fj;
            pk2Amp[sj] = pkAmpRaw[sj];
            pk2Cr[sj] = pkCr[sj];
            pk2Ci[sj] = pkCi[sj];
            continue;
        }
        const float pb = std::clamp (0.5f * (l0 - l2) / den, -0.5f, 0.5f);
        const float pos = (pb + 0.5f) * static_cast<float> (kCalibPoints - 1);
        const int i0 = std::min (static_cast<int> (pos), kCalibPoints - 2);
        const float t = pos - static_cast<float> (i0);
        const float delta = calibDelta[static_cast<size_t> (i0)] * (1.0f - t) + calibDelta[static_cast<size_t> (i0 + 1)] * t;
        const float gain = calibGain[static_cast<size_t> (i0)] * (1.0f - t) + calibGain[static_cast<size_t> (i0 + 1)] * t;

        pk2Freq[sj] = (static_cast<float> (k) + delta) * binHz;
        pk2Amp[sj] = std::sqrt (p1) * gain * ampScale;
        const float inv = 1.0f / std::sqrt (p1);
        float cr = pr[1] * inv, ci = pi[1] * inv;
        if (k & 1) { cr = -cr; ci = -ci; }
        pk2Cr[sj] = cr;
        pk2Ci[sj] = ci;
    }

    for (int j = 0; j < np; ++j)
    {
        const size_t sj = static_cast<size_t> (j);
        pkFreq[sj] = pk2Freq[sj];
        pkAmpRaw[sj] = pk2Amp[sj];
        pkCr[sj] = pk2Cr[sj];
        pkCi[sj] = pk2Ci[sj];
    }
}

} // namespace ss
