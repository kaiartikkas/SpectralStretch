#include "UiSpectrograph.h"
#include "UiSpectroTrace.h"

#include <algorithm>
#include <cmath>

// (task 36) Trace DRAWING half of UiSpectrograph: one stored column -> the
// task-38 antialiased float-coordinate core/glow paths plus the identity-based
// connector half-segments, and the run-of-columns redraw used by the live tail
// and by a full re-render. Moved verbatim out of UiSpectrograph.cpp; the trail
// data lives in UiSpectroTrail.cpp and the host/control half in UiSpectrograph.cpp.

using namespace ui_spectro;

void UiSpectrograph::drawColumn (juce::Graphics& g, int x, int width, int height,
                                 const DisplayColumn& column,
                                 const DisplayColumn* previous,
                                 const DisplayColumn* next,
                                 const DisplayColumn* previous2,
                                 const DisplayColumn* next2)
{
    if (width <= 0 || height <= 0)
        return;

    // Each column is drawn deterministically from its own and its neighbours'
    // stored data, clipped to its own pixels, so re-drawing it later is exact.
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (x, 0, width, height);
    g.setColour (trailBase());
    g.fillRect (x, 0, width, height);

    const double fMax = topHz (lastView);
    const double logSpan = std::log (fMax / kFMin);
    if (logSpan <= 0.0)
        return;

    const double biasOct = (double) displayBias / 12.0;
    const float lastRowPx = (float) (height - 1);

    // Log-frequency mapping in FRACTIONAL pixel rows (0 = top of the plot).
    // This is the same mapping rowForHzFloat() exposes; the path coordinates
    // below are never rounded, so the trace has no integer-row staircase.
    auto rowOf = [&] (double hz)
    {
        const double f = juce::jlimit (kFMin, fMax, hz);
        const double tF = (std::log (f) + biasOct * std::log (2.0) - std::log (kFMin)) / logSpan;
        return (1.0f - (float) juce::jlimit (0.0, 1.0, tF)) * lastRowPx;
    };
    // Fixed full-scale reference; the display tilt is a gain in dB/oct around
    // 1 kHz, applied to the TRUE frequency.
    auto levelOf = [&] (double hz, float amp)
    {
        const double f = juce::jlimit (kFMin, fMax, hz);
        const double db = 20.0 * std::log10 ((double) juce::jmax (1.0e-7f, amp))
                        + (double) displayTilt * std::log2 (f / 1000.0);
        return juce::jlimit (0.0f, 1.0f, (float) ((db - kFloorDb) / (0.0 - kFloorDb)));
    };

    // The drawn-mapping record is per live column (the display gates).
    lastRow.assign (lastView.channels.size(), {});
    lastHz.assign (lastView.channels.size(), {});
    for (size_t c = 0; c < lastView.channels.size(); ++c)
    {
        const auto& parts = lastView.channels[c].partials;
        lastRow[c].assign (parts.size(), -1);
        lastHz[c].assign (parts.size(), 0.0f);
        for (size_t i = 0; i < parts.size(); ++i)
        {
            const float hz = parts[i].renderFreq > 0.0f ? parts[i].renderFreq : parts[i].freq;
            lastHz[c][i] = hz;
            if (parts[i].amp > 1.0e-7f && hz > 0.0f)
                lastRow[c][i] = rowForHz ((double) hz);
        }
    }

    // (task 38) Same-identity lookup in a neighbour column. A missing line is
    // a birth/death boundary: no connector is drawn across it.
    auto findLine = [&] (const DisplayColumn* col, uint64_t key) -> const DisplayLine*
    {
        if (col == nullptr)
            return nullptr;
        auto it = std::lower_bound (col->byId.begin(), col->byId.end(), key,
                                    [] (const IdEntry& e, uint64_t k) { return e.key < k; });
        if (it == col->byId.end() || it->key != key)
            return nullptr;
        return &col->lines[(size_t) it->index];
    };
    auto matchedY = [&] (const DisplayColumn* col, uint64_t key, float fallback)
    {
        const DisplayLine* l = findLine (col, key);
        return l != nullptr ? rowOf ((double) l->hz) : fallback;
    };
    auto octaveGap = [] (float a, float b)
    {
        return std::abs (std::log2 (juce::jmax (1.0e-3f, a) / juce::jmax (1.0e-3f, b)));
    };

    const float cx = (float) x + 0.5f;   // pixel-column centre (float coordinate)

    auto strokeCore = [&] (const juce::Path& p, float t, float alpha)
    {
        g.setColour (heatColour (t).withAlpha (alpha));
        g.strokePath (p, juce::PathStrokeType (kCoreWidthPx,
                                               juce::PathStrokeType::mitered,
                                               juce::PathStrokeType::butt));
    };
    constexpr float kConnectorAlpha = 0.45f;   // dimmer than the point core, so
                                               // the current partial stays brightest
    auto drawGlow = [&] (float y, float half, float t)
    {
        if (half <= 0.0f)
            return;
        // Three nested vertical spans approximate the old quadratic falloff
        // while keeping every coordinate fractional and antialiased.
        struct Layer { float len; float alpha; };
        const Layer layers[] = { { 1.00f, 0.08f }, { 0.55f, 0.10f }, { 0.28f, 0.10f } };
        for (const auto& layer : layers)
        {
            const float h = juce::jmax (0.35f, half * layer.len);
            juce::Path p;
            p.startNewSubPath (cx, y - h);
            p.lineTo (cx, y + h);
            g.setColour (heatColour (t).withAlpha (layer.alpha));
            g.strokePath (p, juce::PathStrokeType (kCoreWidthPx,
                                                   juce::PathStrokeType::mitered,
                                                   juce::PathStrokeType::butt));
        }
    };
    auto makeCubic = [&] (float x0, float y0, float x1, float y1,
                          float x2, float y2, float x3, float y3)
    {
        juce::Path p;
        p.startNewSubPath (x1, y1);
        p.cubicTo (x1 + (x2 - x0) / 6.0f, y1 + (y2 - y0) / 6.0f,
                   x2 - (x3 - x1) / 6.0f, y2 - (y3 - y1) / 6.0f,
                   x2, y2);
        return p;
    };

    for (const auto& line : column.lines)
    {
        const float y = rowOf ((double) line.hz);
        const float t = levelOf ((double) line.hz, line.amp);
        const float half = bandHalfWidthRows ((double) line.hz, height);
        const uint64_t key = identityKey (line.channel, line.slot, line.birth);

        drawGlow (y, half, t);

        // A short fractional vertical core makes the point itself antialiased
        // even when no neighbour exists (the first/last column of a trace).
        juce::Path dot;
        dot.startNewSubPath (cx, y - 0.5f);
        dot.lineTo (cx, y + 0.5f);
        strokeCore (dot, t, 1.0f);

        // (task 38) Connect only to the SAME partial identity: a birth starts
        // a line, a death ends it, and a reused slot never bridges the gap.
        if (traceInterp == 2)
            continue;

        if (const DisplayLine* pl = findLine (previous, key))
        {
            if (octaveGap (line.hz, pl->hz) <= kMaxConnectOct)
            {
                const float yPrev = rowOf ((double) pl->hz);
                const float yPrev2 = matchedY (previous2, key, 2.0f * yPrev - y);
                const float yNext = matchedY (next, key, 2.0f * y - yPrev);
                juce::Path path;
                if (traceInterp == 1)
                    path = makeCubic (x - 1.5f, yPrev2, x - 0.5f, yPrev,
                                      x + 0.5f, y, x + 1.5f, yNext);
                else
                {
                    path.startNewSubPath (x - 0.5f, yPrev);
                    path.lineTo (x + 0.5f, y);
                }
                strokeCore (path, juce::jmax (t, levelOf ((double) pl->hz, pl->amp)),
                            kConnectorAlpha);
            }
        }

        if (const DisplayLine* nl = findLine (next, key))
        {
            if (octaveGap (line.hz, nl->hz) <= kMaxConnectOct)
            {
                const float yPrev = matchedY (previous, key, 2.0f * y - rowOf ((double) nl->hz));
                const float yNext = rowOf ((double) nl->hz);
                const float yNext2 = matchedY (next2, key, 2.0f * yNext - y);
                juce::Path path;
                if (traceInterp == 1)
                    path = makeCubic (x - 0.5f, yPrev, x + 0.5f, y,
                                      x + 1.5f, yNext, x + 2.5f, yNext2);
                else
                {
                    path.startNewSubPath (x + 0.5f, y);
                    path.lineTo (x + 1.5f, yNext);
                }
                strokeCore (path, juce::jmax (t, levelOf ((double) nl->hz, nl->amp)),
                            kConnectorAlpha);
            }
        }
    }
}

void UiSpectrograph::drawHistoryRange (juce::Graphics& g, int fromX, int count, int height)
{
    // Every stored column is drawn with its actual neighbours, so the live
    // tail and any later full re-render produce identical pixels.
    const int n = (int) history.size();
    for (int i = 0; i < count; ++i)
    {
        const int x = fromX + i;
        if (x < 0 || x >= n)
            continue;
        const DisplayColumn* prev  = x > 0     ? &history[(size_t) x - 1] : nullptr;
        const DisplayColumn* next  = x + 1 < n ? &history[(size_t) x + 1] : nullptr;
        const DisplayColumn* prev2 = x > 1     ? &history[(size_t) x - 2] : nullptr;
        const DisplayColumn* next2 = x + 2 < n ? &history[(size_t) x + 2] : nullptr;
        drawColumn (g, x, 1, height, history[(size_t) x], prev, next, prev2, next2);
    }
}
