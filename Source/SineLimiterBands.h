#pragma once

// SineLimiterBands.h
// ----------------------------------------------------------------------------
// (task 15) The Sine Limiter's multiband makeup partition.
//
// The limiter used to undo its energy reduction with ONE global makeup gain
// sqrt(ePart/ePost). That restores the total partial energy but not the spectral
// envelope: a band whose partials sit far above the knee is pushed toward the
// floor, then the global gain boosts the quiet bands on top, so strong limiting
// tilted a broadband source upward (measured on prog-amen-8a: -6.0 -> +2.3 dB/dec
// at -40 dB). The fix is the same makeup law applied PER BAND: each band's total
// partial energy is restored, so the envelope is preserved and the limiter only
// redistributes peaks WITHIN a band.
//
// Partition: 1/3-octave bands anchored on the IEC octave-band edge of the nominal
// 63 Hz band, 62.5/sqrt(2) = 44.194 Hz. Every third band edge is therefore an
// octave-band edge (44.194, 88.388, 176.78, 353.55, ...), which means restoring the
// third-octave energies also restores every octave band (63 Hz ... 16 kHz) exactly.
// Band 0 is everything below the anchor (DC..44.2 Hz); thereafter band b >= 1 is
//     [anchor * 2^((b-1)/3), anchor * 2^(b/3)).
// The index is a closed-form log, O(1) per peak, no table, deterministic; the band
// count is derived once per prepare() from fs. At 44.1/48 kHz that is 28 bands.
//
// A band holding a single partial is an exact no-op: the band makeup cancels the
// knee on that one peak (makeup = A_pre / A_post), so the Sine Limiter is a
// per-band peak equaliser / spectral-balance tool, not a loudness limiter.
// ----------------------------------------------------------------------------

#include "SpectralMath.h"

#include <cmath>

namespace ss
{
namespace limiter
{
    static constexpr float kAnchorHz = 44.19417f;   // 62.5 / sqrt(2): IEC edge of the 63 Hz octave
    static constexpr float kPerOctaveOverLn2 = 4.328085122666891f;   // 3 / ln(2)
    static constexpr double kRatio = 1.2599210498948732;            // 2^(1/3)
    static constexpr int   kMaxBands = 64;           // plenty at 192 kHz (~37 bands)

    // Band index of a peak at `hz` for an nBands partition (0 = below the anchor).
    inline int bandOf (float hz, int nBands) noexcept
    {
        if (! (hz >= kAnchorHz)) return 0;
        const int b = 1 + static_cast<int> (fastLog (hz / kAnchorHz) * kPerOctaveOverLn2);
        return b < nBands ? b : nBands - 1;
    }

    // Number of bands needed to cover DC..Nyquist at this sample rate.
    inline int bandCount (double sampleRate) noexcept
    {
        const double top = 0.5 * (sampleRate > 0.0 ? sampleRate : 48000.0);
        int n = 1;
        double edge = kAnchorHz;
        while (edge < top && n < kMaxBands) { edge *= kRatio; ++n; }
        return n;
    }
} // namespace limiter
} // namespace ss
