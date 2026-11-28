#include "UiSpectrum.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    // §3 level scale: 0 dB = full plot height, −60 dB = floor. Shared by the
    // partial bars (height ∝ 20·log10(amp)) and the residual band
    // (height ∝ bandRms × residual).
    float levelToHeight (float amp, float plotHeight)
    {
        if (amp <= 1.0e-6f)
            return 0.0f;
        const float db = 20.0f * std::log10 (amp);
        return (float) (plotHeight * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f));
    }

    // Compact frequency label: "40", "640", "1.3k", "20k".
    juce::String formatHz (double hz)
    {
        if (hz >= 1000.0)
        {
            juce::String s (hz / 1000.0, 1);
            if (s.endsWith (".0"))
                s = s.substring (0, s.length() - 2);
            return s + "k";
        }
        return juce::String (std::lround (hz));
    }
}

UiSpectrum::UiSpectrum (SpectralStretchAudioProcessor& p)
    : proc (p)
{
    // §3 refresh: 30 fps on the message thread. timerCallback() takes the
    // snapshot (the processor briefly takes engineLock) and repaints;
    // paint() then reads only the stored copy — never the engine.
    startTimerHz (30);
}

void UiSpectrum::timerCallback()
{
    // Message thread: the single lock-serialised snapshot read (spec §3).
    view = proc.getEngineSpectrumView();
    repaint();
}

void UiSpectrum::mouseDown (const juce::MouseEvent& e)
{
    // The spec §3 bonus axis toggle (the Harmor "Oct / Hz" switch, §6):
    // click the top-left tab to switch LOG (default) / HZ.
    if (axisTabRect().contains (juce::Point<int> (e.x, e.y)))
    {
        linearAxis = ! linearAxis;
        repaint();
    }
}

float UiSpectrum::freqToX (float hz, const juce::Rectangle<float>& plot) const
{
    const double nyq = 0.5 * view.sampleRate;
    if (nyq <= 20.0)
        return (float) plot.getX();

    const double f = juce::jlimit (20.0, nyq, (double) hz);
    const double t = linearAxis
                        ? (f - 20.0) / (nyq - 20.0)
                        : std::log2 (f / 20.0) / std::log2 (nyq / 20.0);
    return (float) (plot.getX() + t * plot.getWidth());
}

void UiSpectrum::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();

    // §3: bg background, flat — sharp 1px line border (radius 0).
    g.fillAll (UiTheme::bg);
    g.setColour (UiTheme::line);
    g.drawRect (bounds, 1);

    // Top strip = the axis tab + the top-right readout; bottom row = labels.
    auto plot = bounds.reduced (1)
                   .withTrimmedTop (UiTheme::titleRowHeight)
                   .withTrimmedBottom (UiTheme::s3 + UiTheme::s1)
                   .toFloat();
    const float plotH = (float) plot.getHeight();

    // Top-left: the axis tab (LOG = the required default, HZ = the bonus).
    {
        const auto tab = axisTabRect();
        UiTheme::drawSharpBox (g, tab, UiTheme::panel, UiTheme::line);
        UiTheme::drawText (g, linearAxis ? "HZ" : "LOG", tab.toFloat().reduced (2.0f),
                           UiTheme::captionFont(),
                           linearAxis ? UiTheme::accent : UiTheme::text);
    }

    if (view.channels.empty())
    {
        // Standby (the engine is not prepared / not yet receiving audio).
        UiTheme::drawText (g, "standby", plot, UiTheme::captionFont(), UiTheme::muted);
        return;
    }

    const double nyq = 0.5 * view.sampleRate;

    // ---------------------------------------------------------------- grid
    // §3: vertical 1px line ticks at each octave + 1 kHz minor ticks,
    // 20 Hz -> Nyquist, and a 1px baseline. Log-Hz axis (the default).
    const auto caption = UiTheme::captionFont();
    float lastLabelRight = 0.0f;
    g.setColour (UiTheme::line);

    auto gridTick = [&] (double f, bool full, bool label)
    {
        const int x = (int) std::lround (freqToX ((float) f, plot));
        if (full)
            g.fillRect (x, (int) plot.getY(), 1, (int) plot.getHeight());
        else
            g.fillRect (x, (int) plot.getBottom() - 6, 1, 6);   // minor tick

        if (label)
        {
            const auto text = formatHz (f);
            const int w = juce::GlyphArrangement::getStringWidthInt (caption, text);
            int lx = x - w / 2;
            if (lx > lastLabelRight)   // skip colliding labels
            {
                g.setColour (UiTheme::muted);
                g.drawText (text, lx, (int) plot.getBottom() + 2, w, 12,
                            juce::Justification::centredLeft, false);
                g.setColour (UiTheme::line);
                lastLabelRight = lx + w;
            }
        }
    };

    if (! linearAxis)
    {
        for (double f = 20.0; f <= nyq * 1.0001; f *= 2.0)
            gridTick (f, true, true);                        // octave marks + labels
        for (double k = 1000.0; k <= nyq; k += 1000.0)
            gridTick (k, false, false);                      // 1 kHz minor ticks
    }
    else
    {
        // Bonus linear axis: adaptive 1k-multiple ticks (step 1k / 2k / 4k…).
        double step = 1000.0;
        while (nyq / step > 14.0) step *= 2.0;
        for (double f = step; f <= nyq * 1.0001; f += step)
            gridTick (f, true, true);
    }

    // Baseline: 1px line across the plot bottom.
    g.fillRect ((int) plot.getX(), (int) plot.getBottom() - 1,
               (int) plot.getWidth(), 1);

    // ------------------------------------------------- residual/noise band
    // §3: a flat translucent fill under the partials — accent at low alpha
    // only when residual > 0, else panel; height ∝ bandRms × residual.
    for (const auto& ch : view.channels)
    {
        g.setColour (ch.residual > 0.0f
                        ? UiTheme::accent.withAlpha (0.25f)
                        : UiTheme::panel);

        const auto& hz = ch.noiseBandHz;
        const size_t nb = hz.size();
        for (size_t b = 0; b < nb; ++b)
        {
            const float h = levelToHeight (ch.noiseBandRms[b] * ch.residual, plotH);
            if (h <= 0.5f)
                continue;

            // Band span from its centre Hz to the neighbours' midpoints
            // (edge bands run to the axis ends).
            const float xLo = (b > 0)      ? 0.5f * (freqToX (hz[b - 1], plot) + freqToX (hz[b], plot))
                                           : (float) plot.getX();
            const float xHi = (b + 1 < nb) ? 0.5f * (freqToX (hz[b + 1], plot) + freqToX (hz[b], plot))
                                           : (float) plot.getRight();
            g.fillRect (juce::Rectangle<float> (xLo, plot.getBottom() - h,
                                                std::max (1.0f, xHi - xLo), h));
        }
    }

    // ------------------------------------------------------ peak partials
    // §3: one accent vertical bar per live partial, x = log(f), height ∝
    // 20·log10(amp), 1px accent cap. No area between partials, no smoothing.
    g.setColour (UiTheme::accent);
    for (const auto& ch : view.channels)
    {
        for (const auto& pi : ch.partials)
        {
            if (pi.amp <= 0.0f)
                continue;
            const float h = levelToHeight (pi.amp, plotH);
            const int barH = (int) std::floor (h);
            if (barH < 2)
                continue;

            const int bx = (int) std::lround (freqToX (pi.freq, plot) - 1.0f);
            const int by = (int) plot.getBottom() - barH;
            g.fillRect (bx, by, 2, barH - 1);      // bar above the baseline
            g.fillRect (bx - 1, by - 1, 4, 1);     // the 1px accent cap
        }
    }

    // --------------------------------------------------- top-right readout
    // §3: partial count, residual %, applied FFT — tabular (monospace).
    int totalPartials = 0;
    for (const auto& ch : view.channels)
        totalPartials += (int) ch.partials.size();

    const int residualPct = (int) std::lround (view.channels.front().residual * 100.0);
    const auto readout = juce::String::formatted ("%d part · %d%% · FFT %d",
                                                  totalPartials, residualPct, view.fftSize);
    const auto readoutFont = UiTheme::readoutFont();
    const int rw = juce::GlyphArrangement::getStringWidthInt (readoutFont, readout);
    UiTheme::drawText (g, readout,
                       juce::Rectangle<float> ((float) bounds.getRight() - 8 - rw,
                                               (float) bounds.getY() + 4,
                                               (float) rw, 14.0f),
                       readoutFont, UiTheme::text);
}
