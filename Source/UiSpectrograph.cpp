#include "UiSpectrograph.h"
#include "PluginProcessor.h"
#include "UiLookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kTiltStep = 3.0f;     // dB/oct per button click
    constexpr float kTiltLimit = 12.0f;
    constexpr float kBiasStep = 3.0f;     // semitones per button click
    constexpr float kBiasLimit = 24.0f;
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
    constexpr float kGlowPeak = 0.28f;       // summed peak alpha of the glow
    constexpr double kMaxConnectOct = 4.0;   // kept as a safety bound (see drawColumn)

    // (task 38/35) Display-only scroll modes: exactly 0.25x / 2x / 10x.
    const double kSpeedFactors[3] = { 0.25, 2.0, 10.0 };
    constexpr double kDataTickHz = 20.0;     // engine/UI DATA sampling rate
    constexpr int kSyntheticChannel = 4096;  // test lines never collide with L/R

    juce::Colour trailBase() { return juce::Colour (0xff0a0710); }

    // (task 38) Packing of the read-only partial identity into one key.
    inline uint64_t identityKey (int channel, int slot, uint32_t birth)
    {
        return (static_cast<uint64_t> (static_cast<uint32_t> (channel)) << 48)
             | (static_cast<uint64_t> (static_cast<uint32_t> (slot)) << 32)
             | static_cast<uint64_t> (birth);
    }

    // Level map (task 28 item 6): t = (dB + 90) / 90.
    //   floor (-90 dB) -> black, mid (-45 dB) -> magenta, 0 dB -> white.
    juce::Colour heatColour (float t)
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

    double topHz (const ss::SpectrumView& view)
    {
        const double fs = view.sampleRate > 0.0 ? view.sampleRate : 48000.0;
        return juce::jmax (2.0 * kFMin, juce::jmin (kFMaxDefault, fs * 0.5));
    }
}

UiSpectrograph::UiSpectrograph (SpectralStretchAudioProcessor& p)
    : proc (p)
{
    setComponentID ("spectrograph");
    setOpaque (true);

    tiltDown.setComponentID ("displayTiltDown");
    tiltDown.setButtonText ("-");
    tiltDown.setTooltip ("Display tilt down (3 dB/oct); display only, no audio change.");
    tiltDown.onClick = [this] { nudgeTilt (-kTiltStep); };
    addAndMakeVisible (tiltDown);

    tiltUp.setComponentID ("displayTiltUp");
    tiltUp.setButtonText ("+");
    tiltUp.setTooltip ("Display tilt up (3 dB/oct); display only, no audio change.");
    tiltUp.onClick = [this] { nudgeTilt (kTiltStep); };
    addAndMakeVisible (tiltUp);

    tiltLabel.setComponentID ("displayTilt");
    tiltLabel.setJustificationType (juce::Justification::centredRight);
    tiltLabel.setFont (juce::Font (juce::FontOptions (9.0f)));
    tiltLabel.setColour (juce::Label::textColourId, UiTheme::muted);
    tiltLabel.setTooltip ("Spectrogram display tilt in dB per octave (display only).");
    tiltLabel.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (tiltLabel);
    updateTiltLabel();

    biasDown.setComponentID ("displayBiasDown");
    biasDown.setButtonText ("-");
    biasDown.setTooltip ("Display frequency bias down (3 st); display only, no audio change.");
    biasDown.onClick = [this] { nudgeBias (-kBiasStep); };
    addAndMakeVisible (biasDown);

    biasUp.setComponentID ("displayBiasUp");
    biasUp.setButtonText ("+");
    biasUp.setTooltip ("Display frequency bias up (3 st); display only, no audio change.");
    biasUp.onClick = [this] { nudgeBias (kBiasStep); };
    addAndMakeVisible (biasUp);

    biasLabel.setComponentID ("displayBias");
    biasLabel.setJustificationType (juce::Justification::centredRight);
    biasLabel.setFont (juce::Font (juce::FontOptions (9.0f)));
    biasLabel.setColour (juce::Label::textColourId, UiTheme::muted);
    biasLabel.setTooltip ("Display frequency axis bias in semitones (display only).");
    biasLabel.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (biasLabel);
    updateBiasLabel();

    speedDown.setComponentID ("displaySpeedDown");
    speedDown.setButtonText ("-");
    speedDown.setTooltip ("Slower scroll (0.25x / 2x / 10x); display only, no audio change.");
    speedDown.onClick = [this] { nudgeSpeed (-1); };
    addAndMakeVisible (speedDown);

    speedUp.setComponentID ("displaySpeedUp");
    speedUp.setButtonText ("+");
    speedUp.setTooltip ("Faster scroll (0.25x / 2x / 10x); display only, no audio change.");
    speedUp.onClick = [this] { nudgeSpeed (1); };
    addAndMakeVisible (speedUp);

    speedLabel.setComponentID ("displaySpeed");
    speedLabel.setJustificationType (juce::Justification::centredRight);
    speedLabel.setFont (juce::Font (juce::FontOptions (9.0f)));
    speedLabel.setColour (juce::Label::textColourId, UiTheme::muted);
    speedLabel.setTooltip ("Spectrogram scroll speed: 0.25x / 2x / 10x (display only).");
    speedLabel.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (speedLabel);
    updateSpeedLabel();

    // (task 35) No per-component timer: the editor's 60 Hz display tick calls
    // onDisplayDataTick() at 20 Hz and repaints this view at 60 Hz.
}

UiSpectrograph::~UiSpectrograph() = default;

juce::Rectangle<int> UiSpectrograph::calculatePlotBounds() const
{
    auto r = getLocalBounds().reduced (2, 2);
    r.removeFromTop (3 * 15 + 2);   // TILT / BIAS / SPEED rows
    return r;
}

void UiSpectrograph::resized()
{
    auto rows = getLocalBounds().reduced (3, 2);
    auto layoutRow = [&] (juce::TextButton& minus, juce::Label& label, juce::TextButton& plus)
    {
        auto row = rows.removeFromTop (15);
        plus.setBounds (row.removeFromRight (16));
        minus.setBounds (row.removeFromRight (16));
        row.removeFromRight (2);
        label.setBounds (row);
    };
    layoutRow (tiltDown, tiltLabel, tiltUp);
    layoutRow (biasDown, biasLabel, biasUp);
    layoutRow (speedDown, speedLabel, speedUp);

    plotBounds = calculatePlotBounds();
    ensureTrail();
    repaint();
}

void UiSpectrograph::onDisplayDataTick()
{
    // (task 35) Called by the editor's 60 Hz timer at 20 Hz: one engine view
    // read + scroll/push. The 60 Hz paints in between draw the cached trail.
    advanceTrail();
}

void UiSpectrograph::advanceTrail()
{
    lastView = proc.getEngineSpectrumView();
    syntheticHead = false;
    syncTraceInterpolation();
    ensureTrail();
    if (trailValid)
        scrollAndPush (lastView);
    else
        fillTrail (lastView);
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

void UiSpectrograph::updateTiltLabel()
{
    juce::String s;
    if (displayTilt > 0.0f) s << "+";
    s << juce::String (displayTilt, 1) << " dB/oct";
    tiltLabel.setText (s, juce::dontSendNotification);
}

void UiSpectrograph::updateBiasLabel()
{
    juce::String s;
    if (displayBias > 0.0f) s << "+";
    s << juce::String ((int) displayBias) << " st";
    biasLabel.setText (s, juce::dontSendNotification);
}

void UiSpectrograph::updateSpeedLabel()
{
    const double factor = kSpeedFactors[juce::jlimit (0, kSpeedModeCount - 1, speedMode)];
    juce::String s = (factor < 1.0) ? juce::String (factor, 2) : juce::String (factor, 0);
    speedLabel.setText (s + "x", juce::dontSendNotification);
}

double UiSpectrograph::getScrollSpeed() const noexcept
{
    return kSpeedFactors[juce::jlimit (0, kSpeedModeCount - 1, speedMode)];
}

void UiSpectrograph::nudgeTilt (float delta)
{
    displayTilt = juce::jlimit (-kTiltLimit, kTiltLimit, displayTilt + delta);
    updateTiltLabel();
    // Re-render the STORED history with the new display gain. This never
    // touches spectralTilt or any audio parameter, and it never refills the
    // trail from the current frame.
    trailDirty = true;
    repaint();
}

void UiSpectrograph::nudgeBias (float delta)
{
    displayBias = juce::jlimit (-kBiasLimit, kBiasLimit, displayBias + delta);
    updateBiasLabel();
    trailDirty = true;   // the stored columns move as a block; no refill
    repaint();
}

void UiSpectrograph::nudgeSpeed (int delta)
{
    const int next = juce::jlimit (0, kSpeedModeCount - 1, speedMode + delta);
    if (next == speedMode)
        return;
    speedMode = next;
    columnCarry = 0.0;   // the new mode starts from a whole column
    updateSpeedLabel();
    trailDirty = true;   // re-render the stored history (it is unchanged)
    repaint();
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

void UiSpectrograph::syncTraceInterpolation()
{
    // (task 32) Read the engine's interpolation choice (display only). A
    // change re-renders the stored history, exactly like tilt/bias/speed.
    const int mode = proc.getInterpolationModeIndex();
    if (mode == traceInterp)
        return;
    traceInterp = mode;
    trailDirty = true;
    repaint();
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

void UiSpectrograph::paint (juce::Graphics& g)
{
    plotBounds = calculatePlotBounds();
    ensureTrail();

    const auto r = getLocalBounds();
    g.setColour (UiTheme::panel);
    g.fillRect (r);
    g.setColour (UiTheme::line);
    g.drawRect (r, 1);

    if (getPeer() == nullptr || ! trailValid)
    {
        // Headless/direct paint (no ComponentPeer) — the GUI tests — keeps the
        // exact old live-head refresh so tests that advance the engine without
        // a column push (0.25x stress) or switch a display mode still see the
        // current state. The running on-screen editor never takes this path
        // (the 20 Hz data tick owns the engine read and the column push).
        lastView = proc.getEngineSpectrumView();
        syncTraceInterpolation();
        if (! trailValid)
            fillTrail (lastView);
        else if (trailDirty)
            rerenderHistory();
        else
        {
            // Keep the newest column live (also makes a tick visible without a
            // running timer) and keep its stored data current for a later re-render.
            const DisplayColumn column = makeColumn (lastView);
            if (! history.empty() && ! syntheticHead)
            {
                history.back() = column;
                // Redraw the head and the two columns before it: their outgoing
                // connectors follow the refreshed head data (task 32, next/next2).
                const int tail = juce::jmin (3, (int) history.size());
                juce::Graphics tg (trail);
                drawHistoryRange (tg, (int) history.size() - tail, tail, trailH);
            }
        }
    }
    else
    {
        // On screen: the 20 Hz data tick already read the engine and pushed the
        // newest column; a 60 Hz paint only draws the cached trail (or re-renders
        // the stored history after a display-parameter change).
        syncTraceInterpolation();
        if (trailDirty)
            rerenderHistory();
    }

    const auto plot = plotBounds;
    if (plot.getWidth() <= 1 || plot.getHeight() <= 1)
        return;

    // (task 28, item 1) 1:1 vertically, nearest horizontally: crisp history.
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImage (trail, plot.getX(), plot.getY(), plot.getWidth(), plot.getHeight(),
                 0, 0, trailW, trailH);

    // Log-frequency grid: 100 Hz / 1 kHz / 10 kHz. These are frequency labels:
    // the GAIN tilt never moves them; the display frequency BIAS moves them
    // together with the content (they show where that frequency is displayed).
    const double fMax = topHz (lastView);
    const double logSpan = std::log (fMax / kFMin);
    const double biasOct = (double) displayBias / 12.0;
    const double labels[3] = { 100.0, 1000.0, 10000.0 };
    g.setFont (juce::Font (juce::FontOptions (8.0f)));
    for (int i = 0; i < 3; ++i)
    {
        const double tF = (std::log (labels[i]) + biasOct * std::log (2.0) - std::log (kFMin)) / logSpan;
        const int y = plot.getBottom() - 1 - juce::roundToInt (tF * (double) (plot.getHeight() - 1));
        markerRows[i] = (tF >= 0.0 && tF <= 1.0) ? y - plot.getY() : -1;
        if (markerRows[i] < 0 || y < plot.getY() || y >= plot.getBottom())
            continue;
        g.setColour (UiTheme::line.withAlpha (0.45f));
        g.drawHorizontalLine (y, (float) plot.getX(), (float) plot.getRight());
        g.setColour (UiTheme::muted.withAlpha (0.65f));
        juce::String label = labels[i] >= 1000.0 ? juce::String (labels[i] / 1000.0, 0) + "k"
                                                 : juce::String ((int) labels[i]);
        g.drawText (label, plot.getX() + 2, y - 4, 24, 8,
                    juce::Justification::centredLeft, false);
    }
}

int UiSpectrograph::getMarkerRow (int index) const
{
    return index >= 0 && index < 3 ? markerRows[index] : -1;
}

int UiSpectrograph::getLastDrawnRow (int channel, int partial) const
{
    if (channel < 0 || (size_t) channel >= lastRow.size())
        return -1;
    const auto& rows = lastRow[(size_t) channel];
    if (partial < 0 || (size_t) partial >= rows.size())
        return -1;
    return rows[(size_t) partial];
}

float UiSpectrograph::getLastDrawnHz (int channel, int partial) const
{
    if (channel < 0 || (size_t) channel >= lastHz.size())
        return 0.0f;
    const auto& hz = lastHz[(size_t) channel];
    if (partial < 0 || (size_t) partial >= hz.size())
        return 0.0f;
    return hz[(size_t) partial];
}

int UiSpectrograph::getLastPartialCount (int channel) const
{
    if (channel < 0 || (size_t) channel >= lastRow.size())
        return 0;
    return (int) lastRow[(size_t) channel].size();
}
