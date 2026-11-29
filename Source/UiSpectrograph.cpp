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
    constexpr double kFMin = 20.0;        // log-frequency axis
    constexpr double kFMaxDefault = 20000.0;
    constexpr double kBandwidthHz = 40.0; // absolute display bandwidth (item 4)
    constexpr float kHalfWidthMin = 1.2f; // rows; keeps a high line visible
    constexpr float kHalfWidthMax = 8.0f; // rows; cap at 8 rows half-width

    // (task 32) Trace rendering: a thin, fully opaque core (1-2 px), a soft
    // low-alpha glow that follows the absolute bandwidth, and an antialiased
    // connector between matched partials. The connector is drawn as a real
    // line between the two time points instead of a gated vertical segment.
    constexpr float kCoreHalfRows = 0.85f;   // core half-thickness in rows
    constexpr float kGlowGain = 0.30f;       // peak alpha of the glow
    constexpr float kLineGain = 0.92f;       // connector alpha
    constexpr float kMinAlpha = 0.035f;      // below this a pixel is base
    constexpr double kMaxConnectOct = 4.0;   // no 0.5-octave trace breaks

    juce::Colour trailBase() { return juce::Colour (0xff0a0710); }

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

    // (task 32) Catmull-Rom through p1 -> p2 (p0 before, p3 after), u in 0..1.
    float catmullRom (float p0, float p1, float p2, float p3, float u)
    {
        const float u2 = u * u, u3 = u2 * u;
        return 0.5f * (2.0f * p1 + (-p0 + p2) * u
                       + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * u2
                       + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * u3);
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
    speedDown.setTooltip ("Display scroll speed down; display only, no audio change.");
    speedDown.onClick = [this] { nudgeSpeed (-1); };
    addAndMakeVisible (speedDown);

    speedUp.setComponentID ("displaySpeedUp");
    speedUp.setButtonText ("+");
    speedUp.setTooltip ("Display scroll speed up; display only, no audio change.");
    speedUp.onClick = [this] { nudgeSpeed (1); };
    addAndMakeVisible (speedUp);

    speedLabel.setComponentID ("displaySpeed");
    speedLabel.setJustificationType (juce::Justification::centredRight);
    speedLabel.setFont (juce::Font (juce::FontOptions (9.0f)));
    speedLabel.setColour (juce::Label::textColourId, UiTheme::muted);
    speedLabel.setTooltip ("Spectrogram scroll speed (display only).");
    speedLabel.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (speedLabel);
    updateSpeedLabel();

    startTimerHz (20);
}

UiSpectrograph::~UiSpectrograph()
{
    stopTimer();
}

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

void UiSpectrograph::timerCallback()
{
    advanceTrail();
    repaint();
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
    // (task 32) Display-only test seam (no engine read, no audio parameter).
    syncTraceInterpolation();
    ensureTrail();
    if (trailW <= 0 || trailH <= 0)
        return;

    DisplayColumn column;
    for (const auto& line : lines)
        if (line.first > 0.0f && line.second > 0.0f)
            column.lines.push_back ({ line.first, line.second });
    std::sort (column.lines.begin(), column.lines.end(),
               [] (const DisplayLine& a, const DisplayLine& b) { return a.hz < b.hz; });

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

    const int steps = juce::jlimit (1, 4, scrollSpeed);
    for (int k = 0; k < steps; ++k)
    {
        trail.moveImageSection (0, 0, 1, 0, trailW - 1, trailH);
        history.push_back (column);
        while ((int) history.size() > trailW)
            history.pop_front();
    }
    const int tail = juce::jmin (steps + 3, trailW);
    juce::Graphics g (trail);
    drawHistoryRange (g, trailW - tail, tail, trailH);
    syntheticHead = true;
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
    speedLabel.setText (juce::String (scrollSpeed) + "x", juce::dontSendNotification);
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
    scrollSpeed = juce::jlimit (1, 4, scrollSpeed + delta);
    updateSpeedLabel();
    trailDirty = true;   // re-render the stored history (it is unchanged)
    repaint();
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

UiSpectrograph::DisplayColumn UiSpectrograph::makeColumn (const ss::SpectrumView& view) const
{
    DisplayColumn column;
    // MONO image: every channel's partials, per-row maximum at render time.
    // renderFreq (task 23) falls back to the measured freq.
    for (const auto& channel : view.channels)
        for (const auto& part : channel.partials)
        {
            const float hz = part.renderFreq > 0.0f ? part.renderFreq : part.freq;
            if (part.amp <= 1.0e-6f || hz <= 0.0f)
                continue;
            column.lines.push_back ({ hz, part.amp });
        }
    std::sort (column.lines.begin(), column.lines.end(),
               [] (const DisplayLine& a, const DisplayLine& b) { return a.hz < b.hz; });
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

int UiSpectrograph::rowForHz (double hz) const
{
    const int h = juce::jmax (1, trailH > 0 ? trailH : plotBounds.getHeight());
    const double fMax = topHz (lastView);
    const double logSpan = std::log (fMax / kFMin);
    if (logSpan <= 0.0 || hz <= 0.0)
        return -1;
    const double f = juce::jlimit (kFMin, fMax, hz) * std::exp2 (displayBias / 12.0);
    const double tF = std::log (juce::jlimit (kFMin, fMax, f) / kFMin) / logSpan;
    return juce::jlimit (0, h - 1, h - 1 - juce::roundToInt (tF * (double) (h - 1)));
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

    // Clear the column first: it is drawn deterministically from its own and
    // its neighbours' stored data, so re-drawing it later is exact.
    g.setColour (trailBase());
    g.fillRect (x, 0, width, height);

    const double fMax = topHz (lastView);
    const double logSpan = std::log (fMax / kFMin);
    if (logSpan <= 0.0)
        return;

    const double biasOct = (double) displayBias / 12.0;
    const float lastRowPx = (float) (height - 1);

    // Log-frequency mapping in fractional pixel rows (0 = top of the plot).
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

    // (task 32) The drawn-mapping record is per live column (the display gates).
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

    colAlpha.assign ((size_t) height, 0.0f);   // per-row coverage
    colLevel.assign ((size_t) height, 0.0f);   // per-row level (colour)

    auto put = [&] (int r, float a, float t)
    {
        if (r < 0 || r >= height || a <= 0.0f)
            return;
        if (a > colAlpha[(size_t) r])
        {
            colAlpha[(size_t) r] = a;
            colLevel[(size_t) r] = t;
        }
    };
    auto fillSpan = [&] (float y0, float y1, float a, float t)
    {
        const float lo = juce::jmin (y0, y1), hi = juce::jmax (y0, y1);
        for (int r = (int) std::lround (lo); r <= (int) std::lround (hi); ++r)
            put (r, a, t);
    };

    // Nearest partial in a sorted column by log-frequency (task 32: no 0.5
    // octave gate; the caller bounds the match to kMaxConnectOct).
    auto nearest = [&] (const std::vector<DisplayLine>& lines, double hz, double& octOut) -> int
    {
        octOut = 1.0e9;
        if (lines.empty())
            return -1;
        auto it = std::lower_bound (lines.begin(), lines.end(), hz,
                                    [] (const DisplayLine& l, double v) { return (double) l.hz < v; });
        int best = -1;
        double bestD = 1.0e9;
        auto consider = [&] (const DisplayLine& l)
        {
            const double d = std::abs (std::log2 (juce::jmax (1.0e-3f, l.hz)
                                                  / juce::jmax (1.0e-3, hz)));
            if (d < bestD)
            {
                bestD = d;
                best = (int) (&l - lines.data());
            }
        };
        if (it != lines.end()) consider (*it);
        if (it != lines.begin()) consider (*(it - 1));
        octOut = bestD;
        return best;
    };

    // A partial is a thin full-level core plus a soft glow that keeps the
    // absolute-bandwidth low-end thickness without a solid fat block.
    for (const auto& line : column.lines)
    {
        const float y = rowOf ((double) line.hz);
        const float t = levelOf ((double) line.hz, line.amp);
        const float half = bandHalfWidthRows ((double) line.hz, height);
        const int r0 = (int) std::floor (y - half - 0.5f);
        const int r1 = (int) std::ceil (y + half + 0.5f);
        for (int r = r0; r <= r1; ++r)
        {
            const float dist = std::abs (y - (float) r);
            float a;
            if (dist <= kCoreHalfRows)
            {
                a = 1.0f;
            }
            else
            {
                const float span = juce::jmax (0.25f, half - kCoreHalfRows);
                const float d = juce::jlimit (0.0f, 1.0f, (dist - kCoreHalfRows) / span);
                a = kGlowGain * (1.0f - d) * (1.0f - d);
                if (a < kMinAlpha)
                    continue;
            }
            put (r, a, t);
        }
    }

    // (task 32) Connect the matched partial to the previous and next columns
    // with a real line, honouring the engine's interpolation mode. Off has no
    // diagonal connector (hold/step, matching the engine's no-interpolation
    // mode).
    if (previous != nullptr && traceInterp != 2 && ! previous->lines.empty())
    {
        auto matchedRow = [&] (const DisplayColumn* col, double hz, float fallback)
        {
            if (col == nullptr)
                return fallback;
            double oct = 0.0;
            const int idx = nearest (col->lines, hz, oct);
            if (idx < 0 || oct > kMaxConnectOct)
                return fallback;
            return rowOf ((double) col->lines[(size_t) idx].hz);
        };
        for (const auto& line : column.lines)
        {
            double octPrev = 0.0;
            const int pi = nearest (previous->lines, (double) line.hz, octPrev);
            if (pi < 0 || octPrev > kMaxConnectOct)
                continue;
            const DisplayLine& pl = previous->lines[(size_t) pi];
            const float yPrev = rowOf ((double) pl.hz);
            const float yCur = rowOf ((double) line.hz);

            // The head has no successor yet: extrapolate linearly. The 4-point
            // control set is shared with the neighbouring column's evaluation,
            // so Cubic's half-segments meet exactly at the midpoints.
            const double prevHz = (double) pl.hz;
            const double curHz = (double) line.hz;
            const float yPrev2 = matchedRow (previous2, prevHz, 2.0f * yPrev - yCur);
            const float yNext = matchedRow (next, curHz, 2.0f * yCur - yPrev);
            const float yNext2 = matchedRow (next2, (double) juce::jmax (1.0, curHz),
                                             2.0f * yNext - yCur);

            float yIn, yOut;
            if (traceInterp == 1)
            {
                yIn = catmullRom (yPrev2, yPrev, yCur, yNext, 0.5f);
                yOut = catmullRom (yPrev, yCur, yNext, yNext2, 0.5f);
            }
            else
            {
                yIn = 0.5f * (yPrev + yCur);
                yOut = 0.5f * (yCur + yNext);
            }
            const float t = juce::jmax (levelOf ((double) line.hz, line.amp),
                                        levelOf ((double) pl.hz, pl.amp));
            // A long match (a re-acquired partial) is a faint seam; a real
            // sweep step stays bright, so the trace never breaks visually.
            const float w = 1.0f - 0.6f * (float) juce::jlimit (0.0, 1.0,
                                                                octPrev / kMaxConnectOct);
            fillSpan (yIn, yOut, kLineGain * w, t);
        }
    }

    for (int r = 0; r < height; ++r)
    {
        const float a = colAlpha[(size_t) r];
        if (a <= 0.0f)
            continue;
        g.setColour (trailBase().interpolatedWith (heatColour (colLevel[(size_t) r]), a));
        g.fillRect (x, r, width, 1);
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
    const int steps = juce::jlimit (1, 4, scrollSpeed);
    for (int k = 0; k < steps; ++k)
    {
        trail.moveImageSection (0, 0, 1, 0, trailW - 1, trailH);
        history.push_back (column);
        while ((int) history.size() > trailW)
            history.pop_front();
    }

    // Redraw the tail (task 32): the new tick's columns, plus the previous
    // tick's columns whose successor / second successor just changed (Cubic
    // uses next2, Linear only next).
    const int tail = juce::jmin (steps + 3, trailW);
    juce::Graphics g (trail);
    drawHistoryRange (g, trailW - tail, tail, trailH);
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
