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
    ensureTrail();
    if (trailValid)
        scrollAndPush (lastView);
    else
        fillTrail (lastView);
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
                                 const DisplayColumn& column, const DisplayColumn* previous)
{
    if (width <= 0 || height <= 0)
        return;

    rowEnergy.assign ((size_t) height, 0.0f);
    auto& scratch = rowEnergy;

    const double fMax = topHz (lastView);
    const double logSpan = std::log (fMax / kFMin);
    const double biasOct = (double) displayBias / 12.0;

    // The drawn-mapping record is per live column (task 24's display gates).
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

    size_t prevIndex = 0;
    for (const auto& line : column.lines)
    {
        if (logSpan <= 0.0)
            break;
        const double f = juce::jlimit (kFMin, fMax, (double) line.hz);
        const double tF = (std::log (f) + biasOct * std::log (2.0) - std::log (kFMin)) / logSpan;
        const float rowF = (float) juce::jlimit (0.0, 1.0, tF) * (float) (height - 1);

        // Fixed full-scale reference (-90 dB floor, 0 dB white); the display
        // tilt is a gain in dB/oct around 1 kHz, applied to the TRUE frequency.
        const double db = 20.0 * std::log10 ((double) juce::jmax (1.0e-7f, line.amp))
                        + (double) displayTilt * std::log2 (f / 1000.0);
        const float t = juce::jlimit (0.0f, 1.0f,
                                      (float) ((db - kFloorDb) / (0.0 - kFloorDb)));

        // Frequency-dependent band: solid core, anti-aliased edge (item 4).
        const float half = bandHalfWidthRows (f, height);
        const float core = juce::jmax (0.5f, half - 0.5f);
        const int r0 = (int) std::floor (rowF - half - 0.5f);
        const int r1 = (int) std::ceil (rowF + half + 0.5f);
        for (int r = r0; r <= r1; ++r)
        {
            if (r < 0 || r >= height)
                continue;
            const float dist = std::abs (rowF - (float) r);
            if (dist > half + 0.5f)
                continue;
            const float wgt = dist <= core ? 1.0f : (half + 0.5f - dist);
            const int yy = height - 1 - r;
            scratch[(size_t) yy] = juce::jmax (scratch[(size_t) yy], t * wgt);
        }

        // (task 28, item 5) Connect this tick's row to the nearest row of the
        // previous column with a vertical segment: a slow vibrato is a
        // continuous trace, never separated dots.
        if (previous != nullptr && ! previous->lines.empty())
        {
            while (prevIndex + 1 < previous->lines.size())
            {
                const double d0 = std::abs (std::log2 ((double) previous->lines[prevIndex].hz / (double) line.hz));
                const double d1 = std::abs (std::log2 ((double) previous->lines[prevIndex + 1].hz / (double) line.hz));
                if (d1 < d0) ++prevIndex; else break;
            }
            const DisplayLine& pl = previous->lines[juce::jmin (prevIndex, previous->lines.size() - 1)];
            const double ratio = std::abs (std::log2 (juce::jmax (1.0f, pl.hz) / juce::jmax (1.0f, line.hz)));
            if (ratio <= 0.5)
            {
                const double ptF = (std::log (juce::jlimit (kFMin, fMax, (double) pl.hz))
                                    + biasOct * std::log (2.0) - std::log (kFMin)) / logSpan;
                const float pRowF = (float) juce::jlimit (0.0, 1.0, ptF) * (float) (height - 1);
                const int lo = (int) std::ceil (juce::jmin (rowF, pRowF));
                const int hi = (int) std::floor (juce::jmax (rowF, pRowF));
                for (int r = lo; r <= hi; ++r)
                    if (r >= 0 && r < height)
                        scratch[(size_t) (height - 1 - r)] = juce::jmax (scratch[(size_t) (height - 1 - r)], t * 0.85f);
            }
        }
    }

    g.setColour (trailBase());
    g.fillRect (x, 0, width, height);
    for (int y = 0; y < height; ++y)
    {
        const float t = scratch[(size_t) y];
        if (t <= 0.02f)
            continue;
        g.setColour (heatColour (t));
        g.fillRect (x, y, width, 1);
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
    for (int x = 0; x < trailW; ++x)
        drawColumn (g, x, 1, trailH, column, x > 0 ? &history[(size_t) x - 1] : nullptr);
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

        const DisplayColumn* prev = history.size() > 1 ? &history[history.size() - 2] : nullptr;
        juce::Graphics g (trail);
        drawColumn (g, trailW - 1, 1, trailH, column, prev);
    }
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
    for (int x = 0; x < trailW && x < (int) history.size(); ++x)
    {
        const DisplayColumn* prev = x > 0 ? &history[(size_t) x - 1] : nullptr;
        drawColumn (g, x, 1, trailH, history[(size_t) x], prev);
    }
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
    if (! trailValid)
        fillTrail (lastView);
    else if (trailDirty)
        rerenderHistory();
    else
    {
        // Keep the newest column live (also makes a tick visible without a
        // running timer) and keep its stored data current for a later re-render.
        const DisplayColumn column = makeColumn (lastView);
        if (! history.empty())
        {
            history.back() = column;
            const DisplayColumn* prev = history.size() > 1 ? &history[history.size() - 2] : nullptr;
            juce::Graphics tg (trail);
            drawColumn (tg, trailW - 1, 1, trailH, column, prev);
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
