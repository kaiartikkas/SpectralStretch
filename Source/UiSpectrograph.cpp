#include "UiSpectrograph.h"
#include "PluginProcessor.h"
#include "UiLookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kTiltStep = 3.0f;     // dB/oct per button click
    constexpr float kTiltLimit = 12.0f;
    constexpr float kFloorDb = -90.0f;   // bottom of the colour map
    constexpr double kFMin = 20.0;       // log-frequency axis

    juce::Colour heatColour (float t)
    {
        t = juce::jlimit (0.0f, 1.0f, t);
        // dark -> deep violet -> magenta -> hot pink/white (magenta/heat family)
        struct Stop { float t; juce::uint32 argb; };
        static const Stop stops[] = {
            { 0.00f, 0xff0a0710 }, { 0.30f, 0xff2c0d48 }, { 0.55f, 0xff7a1590 },
            { 0.75f, 0xffc322b8 }, { 0.90f, 0xffe23bd0 }, { 1.00f, 0xffffd6f4 },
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

    startTimerHz (20);
}

UiSpectrograph::~UiSpectrograph()
{
    stopTimer();
}

juce::Rectangle<int> UiSpectrograph::calculatePlotBounds() const
{
    auto r = getLocalBounds().reduced (2, 2);
    r.removeFromTop (20);   // TILT -/+ row
    return r;
}

void UiSpectrograph::resized()
{
    auto row = getLocalBounds().reduced (3, 2).removeFromTop (18);
    tiltUp.setBounds (row.removeFromRight (18));
    tiltDown.setBounds (row.removeFromRight (18));
    row.removeFromRight (2);
    tiltLabel.setBounds (row);

    plotBounds = calculatePlotBounds();
    ensureTrail();
    repaint();
}

void UiSpectrograph::timerCallback()
{
    lastView = proc.getEngineSpectrumView();
    ensureTrail();
    if (trailValid)
        scrollAndPush (lastView);
    repaint();
}

void UiSpectrograph::updateTiltLabel()
{
    juce::String s;
    if (displayTilt > 0.0f) s << "+";
    s << juce::String (displayTilt, 1) << " dB/oct";
    tiltLabel.setText (s, juce::dontSendNotification);
}

void UiSpectrograph::nudgeTilt (float delta)
{
    displayTilt = juce::jlimit (-kTiltLimit, kTiltLimit, displayTilt + delta);
    updateTiltLabel();
    // Re-render the visible history with the new display mapping. This never
    // touches spectralTilt or any audio parameter.
    trailDirty = true;
    repaint();
}

void UiSpectrograph::ensureTrail()
{
    const int w = juce::jlimit (96, 512, juce::jmax (1, plotBounds.getWidth() / 2));
    const int h = juce::jmax (1, plotBounds.getHeight());
    if (trail.isValid() && trailW == w && trailH == h)
        return;
    trailW = w;
    trailH = h;
    trail = juce::Image (juce::Image::ARGB, trailW, trailH, true);
    trailValid = false;
    trailDirty = true;
}

void UiSpectrograph::drawColumn (juce::Graphics& g, int x, int width, int height,
                                 const ss::SpectrumView& view)
{
    if (width <= 0 || height <= 0)
        return;

    rowEnergy.assign ((size_t) height, 0.0f);
    auto& scratch = rowEnergy;

    const double fs = view.sampleRate > 0.0 ? view.sampleRate : 48000.0;
    const double fMax = juce::jmax (2.0 * kFMin, juce::jmin (20000.0, fs * 0.5));
    const double logSpan = std::log (fMax / kFMin);

    const ss::ChannelView* ch = view.channels.empty() ? nullptr : &view.channels.front();
    if (ch != nullptr && logSpan > 0.0)
    {
        for (const auto& part : ch->partials)
        {
            if (part.amp <= 1.0e-7f || part.freq <= 0.0f)
                continue;

            const double f = juce::jlimit (kFMin, fMax, (double) part.freq);
            const double tF = std::log (f / kFMin) / logSpan;   // 0 bottom .. 1 top
            const int y = juce::jlimit (0, height - 1,
                                        height - 1 - juce::roundToInt (tF * (double) (height - 1)));

            const double db = 20.0 * std::log10 ((double) juce::jmax (1.0e-7f, part.amp))
                            + (double) displayTilt * std::log2 (f / 1000.0);
            const float t = juce::jlimit (0.0f, 1.0f,
                                          (float) ((db - kFloorDb) / (0.0 - kFloorDb)));
            // Soft 5-row band so a single partial reads as a spectrogram line
            // (display smoothing only; the colour is still partial amplitude).
            const float spread[] = { 0.25f, 0.55f, 1.0f, 0.55f, 0.25f };
            for (int d = -2; d <= 2; ++d)
            {
                const int yy = juce::jlimit (0, height - 1, y + d);
                scratch[(size_t) yy] = juce::jmax (scratch[(size_t) yy], t * spread[d + 2]);
            }
        }
    }

    // Dark base for this column, then the heat rows.
    g.setColour (juce::Colour (0xff0a0710));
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
    juce::Graphics g (trail);
    for (int x = 0; x < trailW; ++x)
        drawColumn (g, x, 1, trailH, view);
    trailValid = true;
    trailDirty = false;
}

void UiSpectrograph::scrollAndPush (const ss::SpectrumView& view)
{
    if (trailW <= 1 || trailH <= 0)
        return;
    trail.moveImageSection (0, 0, 1, 0, trailW - 1, trailH);
    juce::Graphics g (trail);
    drawColumn (g, trailW - 1, 1, trailH, view);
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
    if (! trailValid || trailDirty)
        fillTrail (lastView);
    else
    {
        // Keep the newest column live (also makes a tilt change visible on the
        // very next paint, even without a running timer).
        juce::Graphics tg (trail);
        drawColumn (tg, trailW - 1, 1, trailH, lastView);
    }

    const auto plot = plotBounds;
    if (plot.getWidth() <= 1 || plot.getHeight() <= 1)
        return;

    g.drawImage (trail, plot.getX(), plot.getY(), plot.getWidth(), plot.getHeight(),
                 0, 0, trailW, trailH);

    // Log-frequency grid: 100 Hz / 1 kHz / 10 kHz (labels ASCII).
    const double fs = lastView.sampleRate > 0.0 ? lastView.sampleRate : 48000.0;
    const double fMax = juce::jmax (2.0 * kFMin, juce::jmin (20000.0, fs * 0.5));
    const double logSpan = std::log (fMax / kFMin);
    g.setFont (juce::Font (juce::FontOptions (8.0f)));
    for (const double f : { 100.0, 1000.0, 10000.0 })
    {
        if (f >= fMax)
            continue;
        const double tF = std::log (f / kFMin) / logSpan;
        const int y = plot.getBottom() - 1 - juce::roundToInt (tF * (double) (plot.getHeight() - 1));
        g.setColour (UiTheme::line.withAlpha (0.45f));
        g.drawHorizontalLine (y, (float) plot.getX(), (float) plot.getRight());
        g.setColour (UiTheme::muted.withAlpha (0.65f));
        juce::String label = f >= 1000.0 ? juce::String (f / 1000.0, 0) + "k"
                                         : juce::String ((int) f);
        g.drawText (label, plot.getX() + 2, y - 4, 24, 8,
                    juce::Justification::centredLeft, false);
    }
}
