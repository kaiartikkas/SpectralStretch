#include "UiSpectrograph.h"
#include "UiSpectroTrace.h"

#include <algorithm>
#include <cmath>

// (task 36) Trail DATA half of UiSpectrograph: the per-column display history,
// the resize-safe trail image, the scroll accumulator, the test-column seams and
// the display mapping. The control/host half lives in UiSpectrograph.cpp and the
// per-column trace drawing in UiSpectroTrailDraw.cpp; all three are one class,
// so component IDs, the public test seams and the task-38 renderer are unchanged.

using namespace ui_spectro;

namespace
{
    constexpr int kSyntheticChannel = 4096;  // test lines never collide with L/R
}

juce::Colour ui_spectro::trailBase() { return juce::Colour (0xff0a0710); }

// Level map (task 28 item 6): t = (dB + 90) / 90.
//   floor (-90 dB) -> black, mid (-45 dB) -> magenta, 0 dB -> white.
juce::Colour ui_spectro::heatColour (float t)
{
    t = juce::jlimit (0.0f, 1.0f, t);
    struct Stop { float t; juce::uint32 argb; };
    static const Stop stops[] = {
        { 0.00f, 0xff0a0710 }, { 0.18f, 0xff2a0a3a }, { 0.38f, 0xff8a10a0 },
        { 0.50f, 0xffd000c8 }, { 0.68f, 0xffff3bdf }, { 0.85f, 0xffff9cee },
        { 1.00f, 0xffffffff },
    };
    constexpr int n = (int) (sizeof (stops) / sizeof (stops[0]));
    for (int i = 0; i < n - 1; ++i)
    {
        if (t <= stops[i + 1].t)
        {
            const float u = (t - stops[i].t) / (stops[i + 1].t - stops[i].t);
            return juce::Colour (stops[i].argb)
                .interpolatedWith (juce::Colour (stops[i + 1].argb), u);
        }
    }
    return juce::Colour (stops[n - 1].argb);
}

double ui_spectro::topHz (const ss::SpectrumView& view)
{
    const double fs = view.sampleRate > 0.0 ? view.sampleRate : 48000.0;
    return juce::jmax (2.0 * kFMin, juce::jmin (kFMaxDefault, fs * 0.5));
}

void UiSpectrograph::pushTestColumn (const std::vector<std::pair<float, float>>& lines)
{
    // (task 32/38) Display-only test seam (no engine read, no audio parameter).
    // Each pair keeps its input index as its identity, so successive ticks are
    // the same partials even when frequencies move.
    syncTraceInterpolation();
    ensureTrail();
    if (trailW <= 0 || trailH <= 0)
        return;

    DisplayColumn column;
    int index = 0;
    for (const auto& line : lines)
    {
        if (line.first > 0.0f && line.second > 0.0f)
        {
            DisplayLine dl;
            dl.hz = line.first;
            dl.amp = line.second;
            dl.channel = kSyntheticChannel;
            dl.slot = index;
            column.lines.push_back (dl);
        }
        ++index;
    }
    std::sort (column.lines.begin(), column.lines.end(),
               [] (const DisplayLine& a, const DisplayLine& b) { return a.hz < b.hz; });
    buildColumnIndex (column);

    if (! trailValid)
    {
        history.assign ((size_t) trailW, DisplayColumn {});
        juce::Graphics g (trail);
        g.fillAll (trailBase());
        trailValid = true;
    }
    else if (trailDirty)
    {
        rerenderHistory();
    }

    // (task 38/35) Fractional columns/second accumulator: one synthetic tick
    // is one 20 Hz data tick, so 0.25x pushes one column every four ticks.
    const int steps = pendingColumns (1.0 / kDataTickHz);
    pushColumn (column, steps);
    syntheticHead = true;
}

void UiSpectrograph::pushIdentifiedColumn (const std::vector<TestTraceLine>& lines)
{
    syncTraceInterpolation();
    ensureTrail();
    if (trailW <= 0 || trailH <= 0)
        return;

    DisplayColumn column;
    for (const auto& line : lines)
    {
        if (line.hz <= 0.0f || line.amp <= 0.0f)
            continue;
        DisplayLine dl;
        dl.hz = line.hz;
        dl.amp = line.amp;
        dl.channel = kSyntheticChannel;
        dl.slot = line.id;
        column.lines.push_back (dl);
    }
    std::sort (column.lines.begin(), column.lines.end(),
               [] (const DisplayLine& a, const DisplayLine& b) { return a.hz < b.hz; });
    buildColumnIndex (column);

    if (! trailValid)
    {
        history.assign ((size_t) trailW, DisplayColumn {});
        juce::Graphics g (trail);
        g.fillAll (trailBase());
        trailValid = true;
    }
    else if (trailDirty)
    {
        rerenderHistory();
    }

    const int steps = pendingColumns (1.0 / kDataTickHz);
    pushColumn (column, steps);
    syntheticHead = true;
}

void UiSpectrograph::clearTrail()
{
    ensureTrail();
    if (trailW <= 0 || trailH <= 0)
        return;
    history.assign ((size_t) trailW, DisplayColumn {});
    juce::Graphics g (trail);
    g.fillAll (trailBase());
    trailValid = true;
    trailDirty = false;
    syntheticHead = false;
    columnCarry = 0.0;
}

int UiSpectrograph::pendingColumns (double seconds)
{
    // (task 38/35) columns/second = kDataTickHz * speed. The display timer may
    // run at 60 Hz, but only the 20 Hz data tick calls this with its elapsed
    // seconds (1/20), so the visible time span is unchanged: 20*speed cols/s.
    columnCarry += kDataTickHz * getScrollSpeed() * juce::jmax (0.0, seconds);
    if (columnCarry < 0.0)
        columnCarry = 0.0;
    int steps = (int) std::floor (columnCarry + 1.0e-9);
    if (steps > 0)
        columnCarry -= (double) steps;
    if (columnCarry < 0.0)
        columnCarry = 0.0;
    return steps;
}

void UiSpectrograph::pushColumn (const DisplayColumn& column, int steps)
{
    steps = juce::jlimit (0, juce::jmax (0, trailW), steps);
    if (steps <= 0 || trailW <= 1 || trailH <= 0)
        return;
    for (int k = 0; k < steps; ++k)
    {
        trail.moveImageSection (0, 0, 1, 0, trailW - 1, trailH);
        history.push_back (column);
        while ((int) history.size() > trailW)
            history.pop_front();
        ++pushedColumns;
    }
    // The new columns + the previous columns whose successor just changed.
    const int tail = juce::jmin (steps + 3, trailW);
    juce::Graphics g (trail);
    drawHistoryRange (g, trailW - tail, tail, trailH);
}

void UiSpectrograph::ensureTrail()
{
    // (task 28, item 1) The trail is one column per display pixel. A WIDTH
    // change copies the history right-aligned 1:1 at nearest quality (exact
    // columns, no horizontal halo). A HEIGHT change re-renders the stored
    // columns at the new height: the data is frequency/level, so the redraw is
    // exact (no bilinear row blur) and the whole history is kept.
    const int w = juce::jlimit (1, kTrailMax, juce::jmax (1, plotBounds.getWidth()));
    const int h = juce::jmax (1, plotBounds.getHeight());
    if (trail.isValid() && trailW == w && trailH == h)
        return;

    const int oldW = trailW, oldH = trailH;
    const bool hadValid = trail.isValid() && oldW > 0 && oldH > 0;
    const bool heightChanged = hadValid && h != oldH;

    juce::Image next (juce::Image::ARGB, w, h, true);
    {
        juce::Graphics g (next);
        g.fillAll (trailBase());
        if (hadValid && ! heightChanged)
        {
            const int dx = w - oldW;
            const int srcX = juce::jmax (0, -dx);
            const int dstX = juce::jmax (0, dx);
            const int cw = juce::jmin (oldW - srcX, w - dstX);
            if (cw > 0)
            {
                g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                g.drawImage (trail, dstX, 0, cw, h, srcX, 0, cw, oldH);
            }
        }
    }

    // Keep the per-column display data aligned with the image: widening pads
    // the OLD end with empty columns, narrowing drops the oldest columns.
    const int delta = w - (int) history.size();
    if (delta > 0)
        history.insert (history.begin(), (size_t) delta, DisplayColumn {});
    else if (delta < 0)
        history.erase (history.begin(), history.begin() + (size_t) juce::jmin (-delta, (int) history.size()));

    trail = std::move (next);
    trailW = w;
    trailH = h;

    if (hadValid && heightChanged)
        rerenderHistory();   // crisp, data-backed redraw at the new row scale
    // A pending display re-render (trailDirty) stays pending.
}

void UiSpectrograph::buildColumnIndex (DisplayColumn& column) const
{
    // (task 38) One identity -> line lookup per column, sorted for binary
    // search. Rebuilt whenever a column is made or the history is re-stored.
    column.byId.clear();
    column.byId.reserve (column.lines.size());
    for (int i = 0; i < (int) column.lines.size(); ++i)
    {
        const auto& l = column.lines[(size_t) i];
        column.byId.push_back ({ identityKey (l.channel, l.slot, l.birth), i });
    }
    std::sort (column.byId.begin(), column.byId.end(),
               [] (const IdEntry& a, const IdEntry& b) { return a.key < b.key; });
}

UiSpectrograph::DisplayColumn UiSpectrograph::makeColumn (const ss::SpectrumView& view) const
{
    DisplayColumn column;
    // MONO image: every channel's partials, per-row maximum at render time.
    // renderFreq (task 23) falls back to the measured freq. The identity
    // (task 38) keeps a channel's partial distinct from the other channel's
    // partial in the same bank slot.
    for (int c = 0; c < (int) view.channels.size(); ++c)
        for (const auto& part : view.channels[(size_t) c].partials)
        {
            const float hz = part.renderFreq > 0.0f ? part.renderFreq : part.freq;
            if (part.amp <= 1.0e-6f || hz <= 0.0f)
                continue;
            DisplayLine dl;
            dl.hz = hz;
            dl.amp = part.amp;
            dl.channel = c;
            dl.slot = part.slot;
            dl.birth = part.birth;
            column.lines.push_back (dl);
        }
    std::sort (column.lines.begin(), column.lines.end(),
               [] (const DisplayLine& a, const DisplayLine& b) { return a.hz < b.hz; });
    buildColumnIndex (column);
    return column;
}

float UiSpectrograph::bandHalfWidthRows (double hz, int height) const
{
    // (task 28, item 4) An absolute display bandwidth is wider in log space at
    // low frequencies: half-width in octaves = 0.5*log2(1 + bw/f), converted
    // to rows with the axis' rows-per-octave. Clamped so a high line stays
    // visible and a low band stays readable.
    const double fMax = topHz (lastView);
    const double logSpan = std::log (fMax / kFMin);
    if (logSpan <= 0.0 || hz <= 0.0)
        return kHalfWidthMin;
    const double rowsPerOct = (double) (height - 1) / (logSpan / std::log (2.0));
    const double halfOct = 0.5 * std::log2 (1.0 + kBandwidthHz / juce::jmax (1.0, hz));
    return juce::jlimit (kHalfWidthMin, kHalfWidthMax,
                         (float) (rowsPerOct * halfOct));
}

float UiSpectrograph::rowForHzFloat (double hz) const
{
    const int h = juce::jmax (1, trailH > 0 ? trailH : plotBounds.getHeight());
    const double fMax = topHz (lastView);
    const double logSpan = std::log (fMax / kFMin);
    if (logSpan <= 0.0 || hz <= 0.0)
        return -1.0f;
    const double f = juce::jlimit (kFMin, fMax, hz) * std::exp2 (displayBias / 12.0);
    const double tF = std::log (juce::jlimit (kFMin, fMax, f) / kFMin) / logSpan;
    return juce::jlimit (0.0f, (float) (h - 1), (1.0f - (float) juce::jlimit (0.0, 1.0, tF))
                                                * (float) (h - 1));
}

int UiSpectrograph::rowForHz (double hz) const
{
    const float y = rowForHzFloat (hz);
    if (y < 0.0f)
        return -1;
    const int h = juce::jmax (1, trailH > 0 ? trailH : plotBounds.getHeight());
    return juce::jlimit (0, h - 1, juce::roundToInt (y));
}

void UiSpectrograph::fillTrail (const ss::SpectrumView& view)
{
    // Only used before the first tick: every column starts from the current
    // frame (there is no stored history yet).
    const DisplayColumn column = makeColumn (view);
    history.clear();
    history.insert (history.begin(), (size_t) juce::jmax (1, trailW), column);

    juce::Graphics g (trail);
    g.fillAll (trailBase());
    drawHistoryRange (g, 0, (int) history.size(), trailH);
    trailDirty = false;
    trailValid = true;
}

void UiSpectrograph::scrollAndPush (const ss::SpectrumView& view)
{
    if (trailW <= 1 || trailH <= 0)
        return;

    const DisplayColumn column = makeColumn (view);
    const int steps = pendingColumns (1.0 / kDataTickHz);
    pushColumn (column, steps);
}

void UiSpectrograph::rerenderHistory()
{
    // (task 28, item 3c) Display-parameter changes recolour the EXISTING
    // history from its stored per-column data; columns are never refilled
    // from the newest frame, so the old time span survives.
    if (! trail.isValid() || trailH <= 0)
        return;
    juce::Graphics g (trail);
    g.fillAll (trailBase());
    drawHistoryRange (g, 0, (int) history.size(), trailH);
    trailDirty = false;
}
