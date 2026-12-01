// Blur.cpp
// ----------------------------------------------------------------------------
// SpectralStretch engine: (task 52) blur as visible ghost diffusion.
//
// The old task-07/17 pass-2a amplitude cross-blur is replaced by a real cloud of tracked
// ghost partials: frequencies/weights from a Gaussian kernel, power-preserving amplitudes,
// deterministic decorrelated phases, master-channel stereo coherence. Split out of
// Partials.cpp so the per-hop pipeline stays readable; the step order is unchanged (step 6a,
// after the envelope lock and before the task-03 clones).
// ----------------------------------------------------------------------------

#include "SpectralEngine.h"

#include <algorithm>
#include <cmath>

namespace ss
{

// Step 6a (task 52): blur-diffusion ghost cloud.
//
// Replaces the old task-07/17 pass-2a amplitude cross-blur (Shaping.cpp) with real synthesis:
// each measured partial spawns a deterministic cloud of up to K = blurWidth ghosts, so the
// spectrograph shows the smear as neighbouring lines and the sound is a diffusion, not a
// re-weighting of the existing peaks. It runs AFTER the envelope lock (like the task-03
// clones) for two reasons: the lock/gate/comp keep seeing the measured lines, and the cloud
// is then made of tracked bank slots (births, fades, release, takeSpectrumView).
//
// Frequency law: pairs at f_j * 2^(+/-m*kBlurStepOct), m = 1..K/2; a K odd leaves one extra
// upper ghost at m = K/2+1. The kernel weight is Gaussian in m (sigma = K/2), tilt-multiplied
// by exp(+/-kBlurTilt*T*m/sigma) for the two sides (blurTension). The source and its emitted
// ghosts are normalised so that
//     source^2 + sum(ghost^2) == source^2 at blurAmount 1,
// and blurAmount a scales the cloud's ENERGY share by a^2 (the old energy crossfade):
//     wsum = sum(weight^2), ghost = A*a*weight/sqrt(1+wsum),
//     source *= sqrt(1 - a^2*wsum/(1+wsum)).
// So every source's total power is preserved for every amount; 0 is the exact no-op path (no
// ghost is spawned, nothing is touched), 100 % is full diffusion.
//
// Phase / stereo: each ghost starts at its source's phase plus a deterministic golden-ratio
// offset indexed by the master source and the slot (never the channel), so the cloud adds
// power instead of a coherent copy of the source (no combing). The L/R relative phase is then
// imposed separately: `lockBlurGhostImage` sets R = L * q, with q = X_R(f_g) / X_L(f_g), the
// input's own image at the ghost's frequency. Frequencies likewise come from the MASTER
// channel's measured source list: channel 1 adopts them, so the cloud cannot drift apart.
//
// Slot budget: measured peaks always win. `room = cap - np` (clones run after this and take
// what is left), the cloud is allocated in PAIRS to the loudest sources first, and the per
// source count is scaled down (K/2 pairs -> fewer) when the bank is full; a measured partial
// is never evicted. The source's share is recomputed for the emitted count, so a truncated
// cloud is still exactly power-preserving. Ghosts are marked pkGhost == 2 so they free-run
// (no phase lock) and are excluded from the measured/residual model.
int SpectralEngine::appendBlurGhosts (int np, const Params& p, bool master)
{
    // Host-supplied "feature off" value: exact no-op, no scratch is touched (the old path is
    // bit-identical; width/tension are inert).
    if (! (p.blurAmount > 0.0f))
        return np;

    const float amount = std::clamp (p.blurAmount, 0.0f, 1.0f);
    const int   K = std::clamp (p.blurWidth, 1, kBlurMaxGhosts);
    const float tension = std::clamp (p.blurTension, -1.0f, 1.0f);
    const float fMin = static_cast<float> (kLo) * binHz;
    const float fMax = static_cast<float> (kHi) * binHz;
    const int cap = std::min (bankSize, static_cast<int> (mergePeaks.size()));
    const int room = std::max (0, cap - np);
    // (task 52) The master always publishes a plan, even an empty one: the other channel must
    // never adopt a stale plan from an earlier hop when this hop cannot spawn ghosts.
    if (master) { nBlurSrc = 0; nBlurGhost = 0; }
    if (room <= 0) return np;   // measured partials already fill the bank: no ghost slot

    const int   nPairsMax = K / 2;
    const float sigma = std::max (0.5f * static_cast<float> (K), 1.0f);

    // The per-slot kernel depends only on K and the tension, so evaluate it once per hop.
    // Slot order is +1,-1,+2,-2,... (a prefix is always symmetric); an odd K appends +m.
    float ratioUp[kBlurMaxGhosts], ratioDn[kBlurMaxGhosts], wUp[kBlurMaxGhosts], wDn[kBlurMaxGhosts];
    // (task 52) Tension is directional in BOTH dimensions, like the task-17 kernel: it tilts
    // the weights towards the chosen side AND widens that side's frequency step (while
    // squeezing the other), so a rich spectrum's energy genuinely lands further up/down
    // instead of only re-weighting a symmetric cloud. T = 0 keeps the symmetric cloud exactly.
    const float stepUp = kBlurStepOct * (1.0f + 0.9f * tension);
    const float stepDn = kBlurStepOct * (1.0f - 0.9f * tension);
    for (int m = 1; m <= nPairsMax; ++m)
    {
        const float u = static_cast<float> (m) / sigma;
        const float g = std::exp (-0.5f * u * u);
        const float t = kBlurTilt * tension * u;
        ratioUp[m - 1] = std::exp2 (static_cast<float> (m) * stepUp);
        ratioDn[m - 1] = std::exp2 (-static_cast<float> (m) * stepDn);
        wUp[m - 1] = g * std::exp (t);
        wDn[m - 1] = g * std::exp (-t);
    }
    float ratioSingle = 1.0f, wSingle = 0.0f;
    if (K & 1)
    {
        const int m = nPairsMax + 1;
        const float u = static_cast<float> (m) / sigma;
        wSingle = std::exp (-0.5f * u * u) * std::exp (kBlurTilt * tension * u);
        ratioSingle = std::exp2 (static_cast<float> (m) * stepUp);
    }

    // (task 52) Complex main-FFT value at an arbitrary frequency, by linear interpolation of
    // the two neighbouring bins. The window's common phase cancels in the R/L ratio, so this
    // gives the input's true stereo image at the ghost's own frequency.
    auto specAt = [&] (float f, float& sr, float& si)
    {
        float pos = f / binHz;
        pos = std::clamp (pos, 0.0f, static_cast<float> (M - 1));
        const int i = static_cast<int> (pos);
        const int i1 = std::min (i + 1, M);
        const float t = pos - static_cast<float> (i);
        sr = re[static_cast<size_t> (i)] * (1.0f - t) + re[static_cast<size_t> (i1)] * t;
        si = im[static_cast<size_t> (i)] * (1.0f - t) + im[static_cast<size_t> (i1)] * t;
    };

    // ---- 1. plan (master) --------------------------------------------------------------
    // blurCount[j] is the number of ghost slots source j gets. nMax[j] is how many of its
    // slots fit in the synthesised band; only a prefix (whole pairs, plus the odd single at
    // the end) is ever used, so a source near Nyquist simply gets a smaller cloud.
    int nMax[kMaxPartials];
    if (master)
    {
        nBlurSrc = 0;
        nBlurGhost = 0;
        int totalMax = 0;
        for (int j = 0; j < np; ++j)
        {
            blurCount[static_cast<size_t> (j)] = 0;
            nMax[j] = 0;
            const float f = pkFreq[static_cast<size_t> (j)];
            if (! (f > 0.0f) || ! (pkAmp[static_cast<size_t> (j)] > 0.0f)) continue;
            int pairs = 0;
            for (int m = 1; m <= nPairsMax; ++m)
            {
                if (f * ratioDn[m - 1] >= fMin && f * ratioUp[m - 1] <= fMax) pairs = m;
                else break;
            }
            int slots = 2 * pairs;
            if ((K & 1) && pairs == nPairsMax && f * ratioSingle <= fMax) ++slots;
            nMax[j] = slots;
            totalMax += slots;
        }

        if (totalMax <= room)
        {
            for (int j = 0; j < np; ++j) blurCount[static_cast<size_t> (j)] = nMax[j];
        }
        else
        {
            // Build the loudness order once for the constrained cases (descending amplitude,
            // source index as the tie-break so the plan is deterministic).
            for (int j = 0; j < np; ++j) blurOrder[static_cast<size_t> (j)] = j;
            std::sort (blurOrder.begin(), blurOrder.begin() + np,
                       [&] (int a, int b)
                       {
                           const float aa = pkAmp[static_cast<size_t> (a)];
                           const float ba = pkAmp[static_cast<size_t> (b)];
                           if (aa > ba) return true;
                           if (aa < ba) return false;
                           return a < b;
                       });

            const int pairsPer = nPairsMax > 0 ? std::min (nPairsMax, room / (2 * np)) : 0;
            int used = 0;
            if (pairsPer >= 1)
            {
                // Every source gets `pairsPer` pairs; the remaining slots go to the loudest
                // sources that still have valid pairs (the K of the full cloud may differ by
                // source near the band edges).
                for (int j = 0; j < np; ++j)
                {
                    const int c = 2 * std::min (pairsPer, nMax[j] / 2);
                    blurCount[static_cast<size_t> (j)] = c;
                    used += c;
                }
                for (int oi = 0; oi < np && used + 2 <= room; ++oi)
                {
                    const int j = blurOrder[static_cast<size_t> (oi)];
                    const int sparePairs = (nMax[j] - blurCount[static_cast<size_t> (j)]) / 2;
                    if (sparePairs <= 0) continue;
                    const int give = std::min (sparePairs, (room - used) / 2);
                    blurCount[static_cast<size_t> (j)] += 2 * give;
                    used += 2 * give;
                }
            }
            else if (nPairsMax >= 1)
            {
                // Less than one pair per source: give whole pairs to the loudest sources, so a
                // truncated cloud is still symmetric and does not tilt the spectrum.
                int pairsLeft = room / 2;
                for (int oi = 0; oi < np && pairsLeft > 0; ++oi)
                {
                    const int j = blurOrder[static_cast<size_t> (oi)];
                    if (nMax[j] < 2) continue;
                    blurCount[static_cast<size_t> (j)] = 2;
                    --pairsLeft;
                }
            }
            else
            {
                // K == 1: a single upper ghost for the loudest `room` sources.
                int left = room;
                for (int oi = 0; oi < np && left > 0; ++oi)
                {
                    const int j = blurOrder[static_cast<size_t> (oi)];
                    if (nMax[j] < 1) continue;
                    blurCount[static_cast<size_t> (j)] = 1;
                    --left;
                }
            }
        }

        // ---- 2. publish the source list + the plan --------------------------------------
        // EVERY measured source is published, including the ones that got no ghost (count 0):
        // the other channel must be able to tell "the master has this partial but gave it no
        // cloud" from "the master does not have this partial", otherwise a dense spectrum
        // matches a neighbour and adopts the wrong image/phase.
        for (int j = 0; j < np; ++j)
        {
            if (nBlurSrc >= static_cast<int> (blurSrc.size())) break;
            const int c = blurCount[static_cast<size_t> (j)];
            BlurSrc& e = blurSrc[static_cast<size_t> (nBlurSrc)];
            e.freq = pkFreq[static_cast<size_t> (j)];
            e.first = nBlurGhost;
            e.count = c;
            for (int s = 0; s < c; ++s)
            {
                if (nBlurGhost >= static_cast<int> (blurGhost.size())) { e.count = s; break; }
                float ratio, wgt;
                if ((K & 1) && s == 2 * nPairsMax)
                {
                    ratio = ratioSingle;
                    wgt = wSingle;
                }
                else
                {
                    const int m = s / 2 + 1;
                    const bool up = (s & 1) == 0;
                    ratio = up ? ratioUp[m - 1] : ratioDn[m - 1];
                    wgt   = up ? wUp[m - 1] : wDn[m - 1];
                }
                const float gf = pkFreq[static_cast<size_t> (j)] * ratio;
                // Deterministic, channel-independent decorrelation offset (golden ratio).
                float ph = 0.61803398875f * static_cast<float> (nBlurSrc * kBlurMaxGhosts + s + 1);
                ph -= std::floor (ph);
                float sr = 0.0f, si = 0.0f;
                specAt (gf, sr, si);
                blurGhost[static_cast<size_t> (nBlurGhost)] =
                    BlurGhost { gf, wgt, kTwoPi * ph, sr, si };
                ++nBlurGhost;
            }
            ++nBlurSrc;
        }
    }
    else
    {
        // (non-master) `nMax` is not used: the count comes from the master's plan.
        (void) nMax;
    }

    // ---- 3. emit the cloud (both channels) ---------------------------------------------
    // For the master, the plan is blurSrc. For channel 1, match each measured peak to a
    // master source by frequency and adopt its frequency/weight/phase list, so a matched
    // ghost is at exactly the same frequency in both channels.
    int ng = 0;
    auto emitSource = [&] (int j, int first, int count, bool image)
    {
        if (count <= 0) return;
        const float A = pkAmp[static_cast<size_t> (j)];
        if (! (A > 0.0f)) return;
        int c = std::min (count, room - ng);
        if (c <= 0) return;
        float wsum = 0.0f;
        for (int s = 0; s < c; ++s)
        {
            const float w = blurGhost[static_cast<size_t> (first + s)].weight;
            wsum += w * w;
        }
        const float norm = std::sqrt (1.0f + wsum);
        const float ghostScale = amount / norm;
        const float srcGain = std::sqrt (std::max (0.0f,
                                        1.0f - amount * amount * wsum / (1.0f + wsum)));
        for (int s = 0; s < c; ++s)
        {
            const BlurGhost& g = blurGhost[static_cast<size_t> (first + s)];
            // (task 52) Decorrelated absolute phase (deterministic, shared L/R) so the cloud
            // adds power, not a coherent copy (the coherent input-phase rule measured +2.5 dB
            // on the dense amen). The stereo image is imposed separately by the ghost image
            // lock, using the input's own image at f_g.
            float sn, cs;
            fastSinCos (g.phi, sn, cs);
            const float cr = pkCr[static_cast<size_t> (j)];
            const float ci = pkCi[static_cast<size_t> (j)];
            MergePeak& m = blurCloud[static_cast<size_t> (ng++)];
            m.freq = g.freq;
            m.amp = A * ghostScale * g.weight;
            m.cr = cr * cs - ci * sn;
            m.ci = ci * cs + cr * sn;
            m.gqr = 1.0f; m.gqi = 0.0f; m.gqOk = 0;
            if (image)
            {
                // q = X_R(f_g) / X_L(f_g), normalised: the input's stereo image at the ghost's
                // own frequency (a delay/polarity image rotates with frequency, so the source
                // bin's q would be wrong here).
                float sr = 0.0f, si = 0.0f;
                specAt (g.freq, sr, si);
                float qr = sr * g.sre + si * g.sim;
                float qi = si * g.sre - sr * g.sim;
                const float qn = std::sqrt (qr * qr + qi * qi);
                if (qn > 1.0e-20f)
                {
                    const float inv = 1.0f / qn;
                    m.gqr = qr * inv;
                    m.gqi = qi * inv;
                    m.gqOk = 1;
                }
            }
            m.ampMeas = 0.0f;
            m.gate = pkGateTarget[static_cast<size_t> (j)];
            m.bin = std::clamp (static_cast<int> (std::lround (g.freq / binHz)), 0, M);
            m.band = pkBand[static_cast<size_t> (j)];
            m.ghost = 2;
            m.low = pkLow[static_cast<size_t> (j)];
        }
        pkAmp[static_cast<size_t> (j)] = A * srcGain;
    };

    if (master)
    {
        for (int j = 0; j < np && j < nBlurSrc; ++j)
            if (blurCount[static_cast<size_t> (j)] > 0)
                emitSource (j, blurSrc[static_cast<size_t> (j)].first,
                            blurSrc[static_cast<size_t> (j)].count, false);
    }
    else
    {
        int m = 0;
        for (int j = 0; j < np && m < nBlurSrc; ++j)
        {
            const float f = pkFreq[static_cast<size_t> (j)];
            bool matched = false;
            while (m < nBlurSrc)
            {
                const float mf = blurSrc[static_cast<size_t> (m)].freq;
                const float tol = std::max (binHz, 0.01f * std::max (f, mf));
                if (mf < f - tol) { ++m; continue; }
                if (mf > f + tol) break;
                const BlurSrc& ms = blurSrc[static_cast<size_t> (m)];
                if (ms.count > 0) emitSource (j, ms.first, ms.count, true);
                ++m;
                matched = true;
                break;
            }
            if (m >= nBlurSrc) break;
            if (matched) continue;
        }
    }

    if (ng <= 0) return np;

    // ---- 4. merge originals + cloud in ascending frequency -----------------------------
    std::stable_sort (blurCloud.begin(), blurCloud.begin() + ng,
                      [] (const MergePeak& a, const MergePeak& b) { return a.freq < b.freq; });
    int a = 0, b = 0, w = 0;
    while (a < np && b < ng)
    {
        if (pkFreq[static_cast<size_t> (a)] <= blurCloud[static_cast<size_t> (b)].freq)
        {
            const size_t si = static_cast<size_t> (a++), di = static_cast<size_t> (w++);
            mergePeaks[di] = MergePeak { pkFreq[si], pkAmp[si], pkCr[si], pkCi[si],
                                         pkAmpMeas[si], pkGateTarget[si], pkBin[si], pkBand[si], 0,
                                         pkLow[si] };
        }
        else
        {
            mergePeaks[static_cast<size_t> (w++)] = blurCloud[static_cast<size_t> (b++)];
        }
    }
    while (a < np)
    {
        const size_t si = static_cast<size_t> (a++), di = static_cast<size_t> (w++);
        mergePeaks[di] = MergePeak { pkFreq[si], pkAmp[si], pkCr[si], pkCi[si],
                                     pkAmpMeas[si], pkGateTarget[si], pkBin[si], pkBand[si], 0,
                                     pkLow[si] };
    }
    while (b < ng)
        mergePeaks[static_cast<size_t> (w++)] = blurCloud[static_cast<size_t> (b++)];

    for (int i = 0; i < w; ++i)
    {
        const MergePeak& m = mergePeaks[static_cast<size_t> (i)];
        const size_t si = static_cast<size_t> (i);
        pkFreq[si] = m.freq;
        pkAmp[si]  = m.amp;
        pkCr[si]   = m.cr;
        pkCi[si]   = m.ci;
        pkBin[si]  = m.bin;
        pkBand[si] = m.band;
        pkGhost[si] = m.ghost;
        pkLow[si] = m.low;
        pkAmpMeas[si] = m.ampMeas;
        pkGateTarget[si] = m.gate;
        pkGhostQr[si] = m.gqr;
        pkGhostQi[si] = m.gqi;
        pkGhostQOk[si] = m.gqOk;
    }
    return w;
}



// (task 52) Ghost-only stereo image lock at unit speed.
//
// The blur ghosts carry decorrelated absolute phases (power-safe), so their relative L/R
// phase must be imposed explicitly. Each ghost's q is the INPUT's own image at its frequency
// (computed by the spawner); this pass sets z_R = z_L * q for matched ghost pairs, exactly
// like lockStereoImage does at non-unit speed. It touches only blur ghosts (qOk), so the
// measured partials and the default render are untouched, and the amplitudes (hence the
// source's own pan) are never changed.
void SpectralEngine::lockBlurGhostImage (Channel& ref, Channel& dst)
{
    int i = 0, j = 0;
    while (i < ref.orderCount && j < dst.orderCount)
    {
        const int sa = ref.order[static_cast<size_t> (i)];
        const int sb = dst.order[static_cast<size_t> (j)];
        const float fa = ref.renderFreq[static_cast<size_t> (sa)];
        const float fb = dst.renderFreq[static_cast<size_t> (sb)];
        const float tol = std::max (binHz, 0.01f * std::max (fa, fb));
        if (std::fabs (fa - fb) <= tol)
        {
            if (dst.ghostQOk[static_cast<size_t> (sb)] != 0)
            {
                const float qr = dst.ghostQr[static_cast<size_t> (sb)];
                const float qi = dst.ghostQi[static_cast<size_t> (sb)];
                const float zr = ref.bank.zr[static_cast<size_t> (sa)];
                const float zi = ref.bank.zi[static_cast<size_t> (sa)];
                dst.bank.zr[static_cast<size_t> (sb)] = zr * qr - zi * qi;
                dst.bank.zi[static_cast<size_t> (sb)] = zr * qi + zi * qr;
            }
            ++i; ++j;
        }
        else if (fa < fb) ++i;
        else              ++j;
    }
}


} // namespace ss
