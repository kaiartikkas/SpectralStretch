#include "UiSpectrograph.h"
#include "PluginProcessor.h"
#include "UiLookAndFeel.h"
#include "UiSpectroTrace.h"

#include <cmath>

// (task 36) Control/host half of UiSpectrograph: constructor and child controls,
// resized layout, the 20 Hz data tick, the display-only nudge buttons/labels,
// the 60 Hz paint and the read-only test getters. The trail data lives in
// UiSpectroTrail.cpp and the per-column trace drawing in UiSpectroTrailDraw.cpp;
// the class, its component IDs and the task-38 renderer are unchanged.

using namespace ui_spectro;

namespace
{
    constexpr float kTiltStep = 3.0f;     // dB/oct per button click
    constexpr float kTiltLimit = 12.0f;
    constexpr float kBiasStep = 3.0f;     // semitones per button click
    constexpr float kBiasLimit = 24.0f;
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
