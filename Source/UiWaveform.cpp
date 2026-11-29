#include "UiWaveform.h"
#include "PluginProcessor.h"
#include "UiLookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kTraceAlpha = 0.80f;
    constexpr double kFollowSeconds = 0.001;   // one fixed 1 ms window

    float clampSample (float v) { return juce::jlimit (-1.0f, 1.0f, v); }
}

juce::Colour UiWaveform::inputColour() { return UiTheme::accent; }
juce::Colour UiWaveform::wetColour()   { return juce::Colour (0xff38b8ff); }

UiWaveform::UiWaveform (SpectralStretchAudioProcessor& p)
    : proc (p)
{
    setComponentID ("waveform");
    setOpaque (true);

    followButton.setComponentID ("followPlayhead");
    followButton.setButtonText ("FOLLOW");
    followButton.setTooltip ("Toggle the fixed 1 ms Follow window centred on the playhead.");
    followButton.onClick = [this]
    {
        followPlayhead = ! followPlayhead;
        repaint();
    };
    addAndMakeVisible (followButton);

    wetButton.setComponentID ("showWet");
    wetButton.setButtonText ("A/B WET");
    wetButton.setTooltip ("Overlay the wet output (B) on the input history (A).");
    wetButton.onClick = [this]
    {
        showWet = ! showWet;
        repaint();
    };
    addAndMakeVisible (wetButton);

    startTimerHz (20);
}

UiWaveform::~UiWaveform()
{
    stopTimer();
}

juce::Rectangle<int> UiWaveform::calculatePlotBounds() const
{
    auto r = getLocalBounds().reduced (6, 3);
    r.removeFromTop (18);      // header: legend + Follow / A-B buttons
    r.removeFromBottom (14);   // footer: time readout / mode
    return r;
}

void UiWaveform::resized()
{
    auto header = getLocalBounds().reduced (6, 3).removeFromTop (18);
    wetButton.setBounds (header.removeFromRight (70));
    header.removeFromRight (4);
    followButton.setBounds (header.removeFromRight (70));
    plotBounds = calculatePlotBounds();
    repaint();
}

void UiWaveform::timerCallback()
{
    repaint();
}

//==============================================================================
void UiWaveform::refresh()
{
    snap = proc.getWaveformSnapshot();

    if (snap.sampleRate > 0.0)
        followSamples = juce::jmax (2, juce::roundToInt (snap.sampleRate * kFollowSeconds));
    else
        followSamples = 48;

    const int64_t written = juce::jmax<int64_t> (0, snap.writeCount);
    capacitySamples = snap.lagMax > 0.0
                    ? (int64_t) std::ceil (snap.lagMax)
                    : 0;
    usedSamples = capacitySamples > 0 ? juce::jmin (written, capacitySamples) : written;

    // The engine horizon is the 30 s capacity: short history => warming.
    warming = capacitySamples > 0 && usedSamples < capacitySamples;

    computeColumns();
}

//==============================================================================
UiWaveform::Envelope UiWaveform::queryDecimated (int64_t p0, int64_t p1, bool wet) const
{
    Envelope e;
    if (p0 < 0)
        p0 = 0;
    if (p1 <= p0)
        return e;

    const int64_t B = juce::jmax<int64_t> (1, snap.bucketSize);
    const int64_t b0 = p0 / B;
    const int64_t b1 = (p1 - 1) / B;
    const auto& mins = wet ? snap.wetMin : snap.inMin;
    const auto& maxs = wet ? snap.wetMax : snap.inMax;
    const auto& starts = wet ? snap.wetStart : snap.inStart;
    if (mins.empty())
        return e;

    for (int64_t b = b0; b <= b1; ++b)
    {
        const int idx = (int) (b % (int64_t) ss::UiWaveHistory::kBuckets);
        if ((size_t) idx >= starts.size() || starts[(size_t) idx] != b)
            continue;
        if (! e.has)
        {
            e.lo = mins[(size_t) idx];
            e.hi = maxs[(size_t) idx];
            e.has = true;
        }
        else
        {
            e.lo = juce::jmin (e.lo, mins[(size_t) idx]);
            e.hi = juce::jmax (e.hi, maxs[(size_t) idx]);
        }
    }
    return e;
}

UiWaveform::Envelope UiWaveform::queryHiRes (int64_t p0, int64_t p1, bool wet) const
{
    Envelope e;
    if (p0 < 0)
        p0 = 0;
    if (p1 <= p0)
        return e;

    const auto& data = wet ? snap.hiWet : snap.hiIn;
    const auto& tags = wet ? snap.hiWetTag : snap.hiInTag;
    if (data.empty() || tags.empty())
        return e;

    for (int64_t i = p0; i < p1; ++i)
    {
        const int idx = (int) (i & (int64_t) (ss::UiWaveHistory::kHiRes - 1));
        if ((size_t) idx >= tags.size() || tags[(size_t) idx] != i)
            continue;
        const float v = data[(size_t) idx];
        if (! e.has) { e.lo = e.hi = v; e.has = true; }
        else { e.lo = juce::jmin (e.lo, v); e.hi = juce::jmax (e.hi, v); }
    }
    return e;
}

void UiWaveform::storeColumn (int px, const Envelope& a, const Envelope& b)
{
    if (px < 0 || (size_t) px >= columnA.size())
        return;
    columnA[(size_t) px] = a.has ? 1 : 0;
    columnB[(size_t) px] = b.has ? 1 : 0;
    aLo[(size_t) px] = clampSample (a.lo);
    aHi[(size_t) px] = clampSample (a.hi);
    bLo[(size_t) px] = clampSample (b.lo);
    bHi[(size_t) px] = clampSample (b.hi);
}

void UiWaveform::computeColumns()
{
    const int w = plotBounds.getWidth();
    columnA.assign ((size_t) juce::jmax (0, w), 0);
    columnB.assign ((size_t) juce::jmax (0, w), 0);
    aLo.assign ((size_t) juce::jmax (0, w), 0.0f);
    aHi.assign ((size_t) juce::jmax (0, w), 0.0f);
    bLo.assign ((size_t) juce::jmax (0, w), 0.0f);
    bHi.assign ((size_t) juce::jmax (0, w), 0.0f);
    playheadX = plotBounds.getX();
    if (w <= 0 || plotBounds.getHeight() <= 0)
        return;

    const int64_t written = juce::jmax<int64_t> (0, snap.writeCount);

    double start = 0.0;
    double span = 1.0;
    if (followPlayhead)
    {
        int64_t len = juce::jmax<int64_t> (1, followSamples);
        if (written < len)
            len = juce::jmax<int64_t> (1, written);
        const double maxStart = (double) juce::jmax<int64_t> (0, written - len);
        start = juce::jlimit (0.0, maxStart, snap.readPos - 0.5 * (double) len);
        span = (double) len;
    }
    else if (usedSamples > 0)
    {
        start = (double) (written - usedSamples);
        span = (double) usedSamples;
    }

    for (int px = 0; px < w; ++px)
    {
        double p0 = start + span * (double) px / (double) w;
        double p1 = start + span * (double) (px + 1) / (double) w;
        if (p1 <= p0)
            p1 = p0 + 1.0;

        const int64_t i0 = (int64_t) std::floor (p0);
        const int64_t i1 = juce::jmax<int64_t> (i0 + 1, (int64_t) std::ceil (p1));

        const Envelope a = followPlayhead ? queryHiRes (i0, i1, false)
                                         : queryDecimated (i0, i1, false);
        const Envelope b = followPlayhead ? queryHiRes (i0, i1, true)
                                         : queryDecimated (i0, i1, true);
        storeColumn (px, a, b);
    }

    const double f = span > 0.0 ? juce::jlimit (0.0, 1.0, (snap.readPos - start) / span) : 0.0;
    playheadX = plotBounds.getX() + juce::roundToInt (f * (double) juce::jmax (1, w - 1));
}

//==============================================================================
void UiWaveform::paint (juce::Graphics& g)
{
    plotBounds = calculatePlotBounds();
    refresh();

    const auto r = getLocalBounds();
    g.setColour (UiTheme::panel);
    g.fillRect (r);
    g.setColour (UiTheme::line);
    g.drawRect (r, 1);

    const auto plot = plotBounds;
    if (plot.getWidth() <= 1 || plot.getHeight() <= 1)
        return;

    // Zero line + light horizontal grid.
    g.setColour (UiTheme::line);
    g.drawHorizontalLine ((int) plot.getCentreY(), (float) plot.getX(), (float) plot.getRight());
    for (int i = 1; i < 4; ++i)
    {
        const float y = (float) plot.getY() + (float) plot.getHeight() * (float) i / 4.0f;
        g.setColour (UiTheme::line.withAlpha (0.35f));
        g.drawHorizontalLine ((int) y, (float) plot.getX(), (float) plot.getRight());
    }

    drawEnvelopes (g);

    // Playhead line (always drawn; the getter exposes the same pixel).
    g.setColour (UiTheme::accent);
    g.drawVerticalLine (juce::jlimit (plot.getX(), plot.getRight() - 1, playheadX),
                        (float) plot.getY(), (float) plot.getBottom());

    drawTextRows (g);
}

void UiWaveform::drawEnvelopes (juce::Graphics& g) const
{
    const auto plot = plotBounds;
    const int w = plot.getWidth();
    const float halfH = (float) plot.getHeight() * 0.5f;
    const float midY = (float) plot.getCentreY();

    for (int px = 0; px < w; ++px)
    {
        const int x = plot.getX() + px;
        const auto drawOne = [&] (bool wet)
        {
            const float lo = wet ? bLo[(size_t) px] : aLo[(size_t) px];
            const float hi = wet ? bHi[(size_t) px] : aHi[(size_t) px];
            float yTop = midY - hi * halfH;
            float yBot = midY - lo * halfH;
            if (yBot <= yTop)
                yBot = yTop + 1.0f;
            g.drawVerticalLine (x, yTop, yBot);
        };

        if (columnA[(size_t) px] != 0)
        {
            g.setColour (inputColour().withAlpha (kTraceAlpha));
            drawOne (false);
        }
        if (showWet && columnB[(size_t) px] != 0)
        {
            g.setColour (wetColour().withAlpha (kTraceAlpha));
            drawOne (true);
        }
    }
}

void UiWaveform::drawTextRows (juce::Graphics& g)
{
    auto header = getLocalBounds().reduced (6, 3).removeFromTop (18);
    g.setFont (juce::Font (juce::FontOptions (9.5f)));

    int lx = header.getX();
    g.setColour (inputColour());
    g.drawText ("A INPUT", lx, header.getY(), 46, header.getHeight(),
                juce::Justification::centredLeft, false);
    lx += 48;
    if (showWet)
    {
        g.setColour (wetColour());
        g.drawText ("B WET", lx, header.getY(), 44, header.getHeight(),
                    juce::Justification::centredLeft, false);
        lx += 46;
    }

    if (warming)
    {
        const int wx = lx + 8;
        const int ww = juce::jmax (0, followButton.getX() - 4 - wx);
        warmingLabelBounds = juce::Rectangle<int> (wx, header.getY(), ww, header.getHeight());
        if (ww > 20)
        {
            g.setColour (UiTheme::muted.withAlpha (warmingAlpha));
            g.drawText ("WARMING UP", warmingLabelBounds,
                        juce::Justification::centredLeft, false);
        }
    }
    else
    {
        warmingLabelBounds = {};
    }

    auto footer = getLocalBounds().reduced (6, 3).removeFromBottom (14);
    const double fs = snap.sampleRate > 0.0 ? snap.sampleRate : 48000.0;
    const double nowSec = juce::jmax (0.0, snap.readPos / fs);
    const double usedSec = (double) usedSamples / fs;
    juce::String time;
    time << "t " << juce::String (nowSec, 2) << " s / " << juce::String (usedSec, 2) << " s";

    g.setColour (UiTheme::muted);
    g.drawText (followPlayhead ? "FOLLOW 1 ms" : "FULL BUFFER",
                footer, juce::Justification::centredLeft, false);
    g.drawText (time, footer, juce::Justification::centredRight, false);
}

//==============================================================================
bool UiWaveform::columnHasA (int x) const noexcept
{
    return x >= 0 && (size_t) x < columnA.size() && columnA[(size_t) x] != 0;
}

bool UiWaveform::columnHasB (int x) const noexcept
{
    return x >= 0 && (size_t) x < columnB.size() && columnB[(size_t) x] != 0;
}

juce::Colour UiWaveform::columnAColour (int x) const noexcept
{
    if (! columnHasA (x))
        return juce::Colours::transparentBlack;
    return UiTheme::panel.overlaidWith (inputColour().withAlpha (kTraceAlpha));
}

juce::Colour UiWaveform::columnBColour (int x) const noexcept
{
    if (! columnHasB (x))
        return juce::Colours::transparentBlack;
    return UiTheme::panel.overlaidWith (wetColour().withAlpha (kTraceAlpha));
}

juce::Colour UiWaveform::columnBlendColour (int x) const noexcept
{
    if (! columnHasA (x) || ! columnHasB (x))
        return juce::Colours::transparentBlack;
    return UiTheme::panel.overlaidWith (inputColour().withAlpha (kTraceAlpha))
                       .overlaidWith (wetColour().withAlpha (kTraceAlpha));
}
