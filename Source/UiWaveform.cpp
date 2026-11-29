#include "UiWaveform.h"
#include "PluginProcessor.h"
#include "UiLookAndFeel.h"

UiWaveform::UiWaveform (SpectralStretchAudioProcessor& p)
    : proc (p)
{
    setComponentID ("waveform");
    setOpaque (true);
    startTimerHz (20);
}

void UiWaveform::timerCallback()
{
    view = proc.getEngineSpectrumView();
    repaint();
}

void UiWaveform::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();

    // Sharp panel + 1px border.
    g.setColour (UiTheme::panel);
    g.fillRect (r);
    g.setColour (UiTheme::line);
    g.drawRect (getLocalBounds(), 1);

    // Caption (ASCII).
    g.setColour (UiTheme::muted);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("INPUT", getLocalBounds().reduced (6, 3),
                juce::Justification::topLeft, false);

    const auto plot = getLocalBounds().toFloat().reduced (6.0f, 18.0f);
    if (plot.getWidth() < 4.0f || plot.getHeight() < 4.0f)
        return;

    // Zero line.
    g.setColour (UiTheme::line);
    g.drawHorizontalLine ((int) plot.getCentreY(), plot.getX(), plot.getRight());

    const auto& h = view.historyL;
    if (h.empty())
        return;

    // The WHOLE buffer maps to the whole plot width. For each pixel column
    // draw the min..max envelope of the samples that fall into it.
    const int w = (int) plot.getWidth();
    const int n = (int) h.size();
    const float halfH = plot.getHeight() * 0.5f;
    const float midY = plot.getCentreY();

    g.setColour (UiTheme::accent);
    for (int px = 0; px < w; ++px)
    {
        const int i0 = (int) ((int64_t) px * n / w);
        const int i1 = juce::jmax (i0 + 1, (int) ((int64_t) (px + 1) * n / w));
        float lo = h[(size_t) juce::jlimit (0, n - 1, i0)];
        float hi = lo;
        for (int i = i0 + 1; i < i1; ++i)
        {
            const float v = h[(size_t) juce::jlimit (0, n - 1, i)];
            lo = juce::jmin (lo, v);
            hi = juce::jmax (hi, v);
        }
        lo = juce::jlimit (-1.0f, 1.0f, lo);
        hi = juce::jlimit (-1.0f, 1.0f, hi);
        const float x = plot.getX() + (float) px;
        g.drawVerticalLine ((int) x, midY - hi * halfH, midY - lo * halfH);
    }
}
