// Partials.cpp
// ----------------------------------------------------------------------------
// SpectralStretch engine: per-hop analysis orchestration, peak picking,
// partial tracking, and the phase-locked rotor / amplitude-ramp updates.
// (Split out of the former single-header engine; behaviour unchanged.)
//
// The per-hop pipeline (steps 1..9) is one method per step:
//   1-3 pickPeaks()            Partials.cpp
//   4   refinePeaks()          Shaping.cpp (sine limiter, spectral tilt live here)
//   5   applyLoudnessGate()    Shaping.cpp (loudness gate, energy compensation)
//   6   envelopeLock()         Shaping.cpp (short-window energy lock)
//   6b  appendClonePeaks()     Partials.cpp (task 03: clone ghost peaks, slot-budgeted)
//   7   trackPartials()        Partials.cpp
//   8   updateRotors()         Partials.cpp (phase lock, amplitude steps; release hook)
//   9   updateNoise()          Analysis.cpp
// ----------------------------------------------------------------------------

#include "SpectralEngine.h"

#include <cmath>

namespace ss
{

// (task 04) Per-rank FM emphasis: linear in the 0-based ascending-frequency rank at
// High-Emphasis 1, flat 1.0 at 0. The division (not a reciprocal multiply) makes the
// highest rank exactly 1.0f, so at fmDepth 1 / High-Emphasis 1 its peak deviation is
// exactly kPhaseJitterRad (0.8 rad). nPartials <= 0 is defensively flat.
float SpectralEngine::fmEmphasis (int rank, int nPartials, float highEmp) noexcept
{
    if (nPartials <= 0) return 1.0f;
    const float linear = static_cast<float> (rank + 1) / static_cast<float> (nPartials);
    return 1.0f + std::clamp (highEmp, 0.0f, 1.0f) * (linear - 1.0f);
}

// --------------------------------------------------- analysis + tracking
void SpectralEngine::analyseAndPrepare (Channel& ch, double center, double nCenter, const Params& p)
{
    loadFrameN (ch, center, N, window.data(), frame.data(), p.interpolation);
    fft.forward (frame.data(), re.data(), im.data());

    const float* R = re.data();
    const float* I = im.data();
    float* P = m2.data();
    for (int k = 0; k <= M; ++k)
        P[k] = R[k] * R[k] + I[k] * I[k];

    int np = pickPeaks (p);
    float ePart = 0.0f;
    refinePeaks (P, R, I, np, p, ePart);
    applyLoudnessGate (ch, P, np, ePart, p);
    envelopeLock (ch, center, np, p);
    // (task 03) step 6b: insert the clone ("ghost") peaks. Deliberately AFTER step 6 so the
    // envelope lock (and the originals' amplitude targets, which come from it) see only the
    // measured partials: cloning adds energy on top and never steals level from them.
    // cloneAmount == 0 returns np unchanged (no ghost spawn: the exact no-op path).
    np = appendClonePeaks (np, p);
    trackPartials (ch, np, p);
    updateRotors (ch, np, p);
    updateNoise (ch, np, nCenter);
}

// Steps 1-3: local maxima above the gate, sidelobe rejection, keep the strongest `bankSize`.
int SpectralEngine::pickPeaks (const Params& p)
{
    const float* P = m2.data();

    // ---- 1. local maxima above the gate
    int nc = 0;
    // user floor gate in dB of sinusoid amplitude; it can only raise the built-in (~ -90 dBFS) gate
    float gateM2Eff = gateM2;
    if (p.floorGate > -90.0f)
    {
        const float gm = std::pow (10.0f, p.floorGate / 20.0f) * static_cast<float> (N) * 0.25f;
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

    return np;
}

// Step 6b (task 03): clone ("ghost") peaks. For each live partial j with cloneAmount > 0,
// append one ghost at f_j * 2^(cloneShift/12), amplitude pkAmp[j] * cloneAmount, inheriting
// the source's measured phase and coarse envelope band. The ghosts are merged into the peak
// list in ascending frequency, so steps 7/8 treat them exactly like measured partials for
// births, amplitude ramps, release, slots and (via pkGhost) phase-lock handling — no parallel
// amplitude pipeline. cloneAmount == 0 returns immediately: no ghost is ever spawned.
//
// Slot budget (documented in architecture.md §3/§4): live input partials always have
// priority. Ghosts may use only the slots the originals leave free, so
//     ghosts <= bankSize - np
// (and never past the peak scratch capacity). When that budget is smaller than the number of
// candidates, the QUIETEST sources lose their ghost first (nth_element on pkAmp); no original
// is ever dropped or starved. Candidates whose shifted frequency falls outside the synthesised
// band [20 Hz, 0.49 fs] are skipped (the rotor would otherwise clamp/alias at Nyquist).
int SpectralEngine::appendClonePeaks (int np, const Params& p)
{
    if (!(p.cloneAmount > 0.0f))
        return np;   // cloneAmount is a host-supplied "0 = off" value: exact no-op path

    const int room = std::min (bankSize, static_cast<int> (mergePeaks.size())) - np;
    if (room <= 0) return np;   // originals already fill the budget: no ghost slots left

    const float amount = std::clamp (p.cloneAmount, 0.0f, 1.0f);
    const float ratio  = std::exp2 (p.cloneShift * (1.0f / 12.0f));   // one exp2 per hop
    const float fMin = static_cast<float> (kLo) * binHz;
    const float fMax = static_cast<float> (kHi) * binHz;

    // ---- candidate sources (valid shifted frequency, audible)
    int ncand = 0;
    for (int j = 0; j < np; ++j)
    {
        const float f = pkFreq[static_cast<size_t> (j)] * ratio;
        if (f >= fMin && f <= fMax && pkAmp[static_cast<size_t> (j)] > 0.0f)
            cloneSrc[static_cast<size_t> (ncand++)] = j;
    }
    if (ncand == 0) return np;

    // ---- slot budget: keep the loudest `ng` candidates, drop the quietest ghosts
    int ng = std::min (room, ncand);
    if (ng < ncand)
    {
        for (int i = 0; i < ncand; ++i)
            scoreTmp[static_cast<size_t> (i)] = pkAmp[static_cast<size_t> (cloneSrc[static_cast<size_t> (i)])];
        std::nth_element (scoreTmp.begin(), scoreTmp.begin() + (ng - 1), scoreTmp.begin() + ncand,
                          std::greater<float>());
        const float thr = scoreTmp[static_cast<size_t> (ng - 1)];
        int keep = 0;
        for (int i = 0; i < ncand; ++i)
        {
            const int j = cloneSrc[static_cast<size_t> (i)];
            if (pkAmp[static_cast<size_t> (j)] >= thr && keep < ng)
                cloneSrc[static_cast<size_t> (keep++)] = j;
        }
        ncand = keep;
    }

    // ---- merge originals and ghosts (both ascending in frequency) into one peak list
    int a = 0, b = 0, w = 0;
    auto emitOriginal = [&] (int j) {
        const size_t si = static_cast<size_t> (j), di = static_cast<size_t> (w++);
        mergePeaks[di] = MergePeak { pkFreq[si], pkAmp[si], pkCr[si], pkCi[si],
                                     pkBin[si], pkBand[si], 0 };
    };
    auto emitGhost = [&] (int j) {
        const size_t si = static_cast<size_t> (j), di = static_cast<size_t> (w++);
        const float f = pkFreq[si] * ratio;
        const int bin = std::clamp (static_cast<int> (std::lround (f / binHz)), 0, M);
        // Ghost inherits the SOURCE's band: the clone follows its original's short-time
        // envelope (its own shifted band has no measured source energy of its own).
        mergePeaks[di] = MergePeak { f, pkAmp[si] * amount, pkCr[si], pkCi[si],
                                     bin, pkBand[si], 1 };
    };
    while (a < np && b < ncand)
    {
        const float gf = pkFreq[static_cast<size_t> (cloneSrc[static_cast<size_t> (b)])] * ratio;
        if (pkFreq[static_cast<size_t> (a)] <= gf) emitOriginal (a++);
        else                                      emitGhost (b++);
    }
    while (a < np)   emitOriginal (a++);
    while (b < ncand) emitGhost (b++);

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
    }
    return w;
}

// Step 7: partial tracking (match peaks to tracked slots, births, order, dying slots).
void SpectralEngine::trackPartials (Channel& ch, int np, const Params& p)
{
    auto& bank = ch.bank;
    float* amp = bank.amp.data();
    float* step = bank.step.data();
    uint8_t* alive = ch.alive.data();
    uint8_t* matched = ch.matched.data();

    // (task 03) pkGhost is only rewritten by appendClonePeaks when cloning is on; at
    // cloneAmount 0 every peak is a measured partial (the guard also keeps the default path
    // independent of any stale flags from an earlier cloning hop).
    const bool cloneOn = p.cloneAmount > 0.0f;
    auto isGhost = [&] (int j) { return cloneOn && pkGhost[static_cast<size_t> (j)] != 0; };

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

    // (task 03) A clone that lands exactly on an existing harmonic puts two peaks at
    // (nearly) the same frequency; their order can flip between hops. Keep the original
    // matcher untouched at cloneAmount 0 (bit-identical no-op path) and use the
    // duplicate-tolerant walk only while cloning is on.
    const bool cloneMatch = p.cloneAmount > 0.0f;

    int tp = 0;
    for (int j = 0; j < np; ++j)
    {
        const float f = pkFreq[static_cast<size_t> (j)];
        const float tol = std::max (1.5f * binHz, 0.01f * f);

        while (tp < oc)
        {
            const int s = ch.order[static_cast<size_t> (tp)];
            if ((!cloneMatch || !matched[s]) && ch.trkFreq[static_cast<size_t> (s)] >= f - tol)
                break;
            ++tp;
        }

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
            // (task 03) with cloning on, do NOT skip past `best`: the other near-duplicate
            // peak must be able to reuse the still-unmatched slot at `best`; skipping it
            // made that peak re-birth every hop (slot churn -> source-phase sidebands that
            // could cancel an un-cloned odd harmonic, e.g. -8 dB at the saw's 330 Hz).
            if (!cloneMatch) tp = best + 1;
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

    // births take free (silent) slots. (task 03) Measured partials birth FIRST, then the
    // clone ghosts, so live input partials always have priority for the remaining free slots;
    // at cloneAmount 0 this is exactly the old single pass (every peak is an original).
    int fsl = 0;
    auto birthPass = [&] (bool ghost)
    {
        for (int j = 0; j < np; ++j)
        {
            if (pkSlot[static_cast<size_t> (j)] >= 0) continue;
            if (isGhost (j) != ghost) continue;

            while (fsl < bankSize && (alive[fsl] || std::fabs (amp[fsl]) >= 1.0e-4f)) ++fsl;
            if (fsl >= bankSize) { pkSlot[static_cast<size_t> (j)] = -2; continue; }

            alive[fsl] = 1;
            amp[fsl] = 0.0f;
            step[fsl] = 0.0f;
            pkSlot[static_cast<size_t> (j)] = fsl;
            pkBorn[static_cast<size_t> (j)] = 1;
            ++fsl;
        }
    };
    birthPass (false);
    birthPass (true);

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
}

// Step 8: rotors / amplitude ramps for every kept peak.
void SpectralEngine::updateRotors (Channel& ch, int np, const Params& p)
{
    auto& bank = ch.bank;
    float* amp = bank.amp.data();
    float* step = bank.step.data();

    const float lockS = std::clamp (1.0f - static_cast<float> (std::fabs (effSpeed - 1.0)) / 0.01f, 0.0f, 1.0f);
    // (task 02b) lockP fades with the PITCH offset only. Formant is an amplitude-envelope
    // warp (step 4, Shaping.cpp) and leaves every partial frequency at its measured value,
    // so it must not release the hard phase lock (that would fight the reconstruction).
    const float lockP = std::clamp (1.0f - std::fabs (p.pitchSemis) / 0.02f, 0.0f, 1.0f);
    const float lockR = std::clamp (1.0f - p.refractor * 1800.0f, 0.0f, 1.0f);
    const float lockW = lockS * lockP * lockR;
    // The != 0.0f tests are intentional: pitchSemis/refractor are host-supplied APVTS
    // values where exactly 0.0 means "feature off / no-op" — not float-math results.
    const bool cloneOn = p.cloneAmount > 0.0f;   // (task 03)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wfloat-equal"
    const bool needRatio = (p.pitchSemis != 0.0f) || (p.refractor != 0.0f)
                           || (cloneOn && p.cloneSpread != 0.0f);
#pragma GCC diagnostic pop
    const float invFs = static_cast<float> (1.0 / fs);
    const float invHop = 1.0f / static_cast<float> (hop);
    const float maxC = 0.49f;   // cycles/sample

    // (task 04) Coherent FM: sin(φ) from the shared per-hop accumulator is computed ONCE per
    // hop here (the same value for every partial and both channels); the per-partial offset
    // δ_j = kPhaseJitterRad·fmDepth·empha(j)·sin(φ) is a phase-only unit-rotor rotation below.
    // fmDepth 0 skips the whole block (no sin, no rotation -> exact no-op default path).
    const bool fmOn = p.fmDepth > 0.0f;
    float fmScale = 0.0f;
    if (fmOn)
    {
        float fmSin, fmCos;
        fastSinCos (static_cast<float> (fmPhase), fmSin, fmCos);
        fmScale = kPhaseJitterRad * std::clamp (p.fmDepth, 0.0f, 1.0f) * fmSin;
    }
    const float fmHighEmp = std::clamp (p.fmHighEmp, 0.0f, 1.0f);

    for (int b = 0; b < nEnv; ++b) envPsin[static_cast<size_t> (b)] = 0.0f;

    for (int j = 0; j < np; ++j)
    {
        const int s = pkSlot[static_cast<size_t> (j)];
        if (s < 0) continue;

        // (task 03) A ghost peak has no measured phase of its own (it is a synthesised
        // copy), so its rotor free-runs at the shifted frequency: the phase lock is disabled
        // below. Without this the lock would pull the clone back onto its source's phase/freq.
        const bool ghost = cloneOn && pkGhost[static_cast<size_t> (j)] != 0;

        const float f = pkFreq[static_cast<size_t> (j)];
        float fEff = f;
        if (needRatio)
        {
            // (task 02b) only pitch / refractor / clone-spread detune change the rotor
            // frequency. Formant is an amplitude-envelope warp (step 4) and is NOT here:
            // pitch and formant are independent (pitch -12 + formant +12 does not cancel).
            // (task 03) ghost clones add their seeded spread detune here (mirrored per
            // channel by ch.cloneSign); originals keep the exact same operand.
            float semis = p.pitchSemis + detune[static_cast<size_t> (s)] * p.refractor * 36.0f;
            if (ghost && p.cloneSpread > 0.0f)
                semis += detune[static_cast<size_t> (s)] * p.cloneSpread * kCloneMaxDetuneSt * ch.cloneSign;
            fEff *= std::exp2 (semis * (1.0f / 12.0f));
        }

        const float fEffC = std::clamp (fEff * invFs, 5.0f * invFs, maxC);
        const bool born = pkBorn[static_cast<size_t> (j)] != 0;
        const float fAvgC = born ? fEffC : 0.5f * (ch.prevEffC[static_cast<size_t> (s)] + fEffC);
        ch.prevEffC[static_cast<size_t> (s)] = fEffC;
        ch.trkFreq[static_cast<size_t> (s)] = f;

        // (task 04 fix) Undo the previous hop's temporary FM rotation BEFORE the phase-lock
        // prediction sees the rotor state. This keeps the coherent offset out of the lock's
        // error (no depth amplification at lockW = 1) and out of the free-running paths
        // (lockW = 0 at speed != 1, pitch != 0 and for ghosts), where carrying it would
        // integrate into a runaway vibrato. A born slot is re-seeded from the measured phase
        // below, so it has no pending offset.
        if (!born && ch.fmPrevActive)
        {
            const float pc = ch.fmPrevCos[static_cast<size_t> (s)];
            const float ps = ch.fmPrevSin[static_cast<size_t> (s)];
            const float zr0 = bank.zr[static_cast<size_t> (s)];
            const float zi0 = bank.zi[static_cast<size_t> (s)];
            bank.zr[static_cast<size_t> (s)] = zr0 * pc + zi0 * ps;   // rotate by -delta
            bank.zi[static_cast<size_t> (s)] = zi0 * pc - zr0 * ps;
        }
        ch.fmPrevCos[static_cast<size_t> (s)] = 1.0f;
        ch.fmPrevSin[static_cast<size_t> (s)] = 0.0f;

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

            // (task 03) ghosts free-run: no phase correction (their "measured phase" is the
            // source's, which advances at the wrong rate and would pull the clone off-pitch).
            const float delta = ghost ? 0.0f : lockW * e * invHop;
            const float cd = 1.0f - 0.5f * delta * delta;
            const float sd = delta * (1.0f - delta * delta * (1.0f / 6.0f));
            rr = cw * cd - sw * sd;
            ri = cw * sd + sw * cd;
        }
        bank.rr[static_cast<size_t> (s)] = rr;
        bank.ri[static_cast<size_t> (s)] = ri;

        const int eb = pkBand[static_cast<size_t> (j)];
        const float target = pkAmp[static_cast<size_t> (j)] * ch.comp * (eb >= 0 ? envGain[static_cast<size_t> (eb)] : 1.0f);
        addBandPower (pkBin[static_cast<size_t> (j)], target, envPsin.data());

        // Amplitude ramp. Attacks always reach the target within the hop (a linear ramp, as in v4).
        // Decays (target < current) follow an exponential release when release > 0, so a hard-gated
        // tone leaves a smooth, longer tail. release = 0 is the exact linear ramp (v4 behaviour).
        const float ampStart = amp[s];
        float ampEnd = target;
        if (target < ampStart && p.release > 0.0f)
        {
            const float tau = p.release * kReleaseMaxSecs * static_cast<float> (fs);   // samples
            const float decay = std::exp (-static_cast<float> (hop) / tau);
            ampEnd = target + (ampStart - target) * decay;
        }
        step[s] = (ampEnd - ampStart) * invHop;

        // Phase decorrelation (task 04): per-hop phase jitter, drawn from THIS channel's own
        // seeded stream (so L and R diverge) and scaled by the depth. It is applied by rotating
        // the unit rotor state, which is phase-only: the state keeps unit magnitude, so the
        // partial amplitudes, the per-sample steps and the total energy are all unchanged.
        // The half-width is capped (kPhaseJitterRad) so coherent structures keep their level
        // inside the ~1 dB energy budget. Guarded so depth == 0 leaves it bit-identical.
        if (p.phaseDecorrelation > 0.0f)
        {
            const float depth = std::clamp (p.phaseDecorrelation, 0.0f, 1.0f);
            uint32_t& g = ch.phaseRng;
            g ^= g << 13;
            g ^= g >> 17;
            g ^= g << 5;
            const float phi = static_cast<float> (static_cast<int32_t> (g)) * (kPhaseJitterRad / 2147483648.0f) * depth;
            float sn, cs;
            fastSinCos (phi, sn, cs);
            const float zr0 = bank.zr[static_cast<size_t> (s)], zi0 = bank.zi[static_cast<size_t> (s)];
            bank.zr[static_cast<size_t> (s)] = zr0 * cs - zi0 * sn;
            bank.zi[static_cast<size_t> (s)] = zi0 * cs + zr0 * sn;
        }

        // (task 04) Partial FM, composed AFTER the random decorrelation rotation: the coherent
        // depth uses the shared φ (identical for both channels and every partial), scaled by
        // this partial's rank emphasis. Phase-only: rotate the unit rotor state, never the
        // amplitude/step. Ghosts (task 03) are ordinary peaks in this loop, so clones wobble too.
        // The rotation is TEMPORARY: stored here and undone before the lock on the next hop
        // (see the undo block above), so it neither accumulates nor feeds the phase-lock error.
        if (fmOn)
        {
            const float delta = fmScale * fmEmphasis (j, np, fmHighEmp);
            float sn, cs;
            fastSinCos (delta, sn, cs);
            const float zr0 = bank.zr[static_cast<size_t> (s)], zi0 = bank.zi[static_cast<size_t> (s)];
            bank.zr[static_cast<size_t> (s)] = zr0 * cs - zi0 * sn;
            bank.zi[static_cast<size_t> (s)] = zi0 * cs + zr0 * sn;
            ch.fmPrevCos[static_cast<size_t> (s)] = cs;
            ch.fmPrevSin[static_cast<size_t> (s)] = sn;
        }
    }
    ch.fmPrevActive = fmOn;
}

} // namespace ss
