#pragma once

// Internal display primitives shared by the UiSpectrograph translation units
// (task 36 split: host/control, trail data, trail drawing). This header is not
// part of the public UI API and never touches an audio parameter.
//
// All values here are display-only: the log-frequency axis, the absolute
// display bandwidth, the colour-map floor and the task-38 trace geometry.

#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include "SpectralEngine.h"

namespace ui_spectro
{
    constexpr float kFloorDb = -90.0f;    // bottom of the colour map
    constexpr double kFMin = 5.0;         // log-frequency axis (task 33: was 20 Hz)
    constexpr double kFMaxDefault = 20000.0;
    constexpr double kBandwidthHz = 40.0; // absolute display bandwidth (item 4)
    constexpr float kHalfWidthMin = 1.2f; // rows; keeps a high line visible
    constexpr float kHalfWidthMax = 8.0f; // rows; cap at 8 rows half-width

    // (task 38) Trace rendering: every partial is a float-coordinate,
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

    // (task 38) Packing of the read-only partial identity into one key.
    inline uint64_t identityKey (int channel, int slot, uint32_t birth)
    {
        return (static_cast<uint64_t> (static_cast<uint32_t> (channel)) << 48)
             | (static_cast<uint64_t> (static_cast<uint32_t> (slot)) << 32)
             | static_cast<uint64_t> (birth);
    }
}
