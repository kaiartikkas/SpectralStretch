#pragma once

// Internal display primitives shared by the UiSpectrograph translation units
// (task 36 split: host/control, trail data, trail drawing). This header is not
// part of the public UI API and never touches an audio parameter.
//
// All values here are display-only: the log-frequency axis, the absolute
// display bandwidth, the colour-map floor and the task-38 trace geometry.

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "SpectralEngine.h"

namespace ui_spectro
{
    constexpr float kFloorDb = -90.0f;    // bottom of the colour map
    constexpr double kFMin = 5.0;         // frequency axis floor (task 33: was 20 Hz)
    constexpr double kFMaxDefault = 20000.0;
    constexpr double kBandwidthHz = 40.0; // absolute display bandwidth (item 4)
    constexpr float kHalfWidthMin = 1.2f; // rows; keeps a high line visible
    constexpr float kHalfWidthMax = 8.0f; // rows; cap at 8 rows half-width
    constexpr float kAxisStep = 0.25f;    // (task 39) log -> linear blend step
    // (task 42) Longest content history a drawn column may replay. The tap keeps ~1 s;
    // anything further back is a stall we resync past instead of redrawing.
    constexpr double kMaxContentLag = 0.5;

    // (task 39) The one frequency-axis mapping shared by the content and the markers:
    // u = 0 is the log axis, u = 1 is the linear axis, in between a log/linear blend.
    // b = 0 is exactly the pre-task-39 log mapping.
    inline double axisNorm (double hz, double fMin, double fMax, float blend)
    {
        if (! (fMax > fMin))
            return 0.0;
        const double f = juce::jlimit (fMin, fMax, hz);
        const double logN = std::log (f / fMin) / std::log (fMax / fMin);
        const double linN = (f - fMin) / (fMax - fMin);
        return (1.0 - (double) juce::jlimit (0.0f, 1.0f, blend)) * logN
             + (double) juce::jlimit (0.0f, 1.0f, blend) * linN;
    }

    // (task 38/39) Trace rendering: every partial is a float-coordinate,
    // antialiased juce::Path: a ~2 px full-level core plus a soft glow that
    // follows the absolute bandwidth. Connectors are real paths between the
    // same partial identity in adjacent columns; a birth/death simply has no
    // neighbour line, so nothing is ever drawn across the discontinuity.
    constexpr float kCoreWidthPx = 2.0f;     // core stroke width (2-3 px)
    constexpr double kMaxConnectOct = 4.0;   // kept as a safety bound (see drawColumn)

    // (task 38/35) Display-only scroll modes: exactly 0.25x / 2x / 10x.
    constexpr double kSpeedFactors[3] = { 0.25, 2.0, 10.0 };

    juce::Colour trailBase();
    juce::Colour heatColour (float t);
    double topHz (const ss::SpectrumView& view);

    // (task 39) The engine tap uses ss::partialKey; this alias keeps the task-38 call
    // sites readable and is the exact same packing.
    inline uint64_t identityKey (int channel, int slot, uint32_t birth)
    {
        return ss::partialKey (channel, slot, birth);
    }
}
