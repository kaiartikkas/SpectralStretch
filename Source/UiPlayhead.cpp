#include "UiPlayhead.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    // §4: the displayed-window choices (default 2.0 s; the spec allows 0.5-8 s).
    const double windowChoices[] = { 0.5, 1.0, 2.0, 4.0, 8.0 };
    const int windowCount = 5;
}

UiPlayhead::UiPlayhead (SpectralStretchAudioProcessor& p)
    : proc (p)
{
    // §4 refresh: 30 fps on the message thread — the task-17 pattern
    // (each display runs its own timer; the snapshot getter is one
    // lock-serialised read). timerCallback() takes the snapshot (the
    // processor briefly takes engineLock) and repaints; paint() then
    // reads only the stored copy — never the engine.
    startTimerHz (30);
}

void UiPlayhead::timerCallback()
{
    // Message thread: the single lock-serialised snapshot read (spec §3/§4).
    view = proc.getEngineSpectrumView();
    repaint();
}

void UiPlayhead::mouseDown (const juce::MouseEvent& e)
{
    // §4 "allow 0.5-8 s": click the top-left tab to cycle the displayed
    // window W (default 2.0 s).
    if (windowTabRect().contains (juce::Point<int> (e.x, e.y)))
    {
        int i = 0;
        while (i < windowCount && std::fabs (windowChoices[i] - windowSeconds) > 1.0e-9)
            ++i;
        windowSeconds = windowChoices[(i + 1) % windowCount];
        repaint();
    }
}

float UiPlayhead::sampleToX (double i, const juce::Rectangle<float>& strip) const
{
    // §4 x-mapping (the one shared by every marker):
    //   x = right - (writeCount - i) / (W*fs) * width
    // clamped to the displayed window.
    const double Wfs = windowSeconds * view.sampleRate;
    if (Wfs <= 0.0 || strip.getWidth() <= 0.0)
        return (float) strip.getX();
    const double t = ((double) view.writeCount - i) / Wfs;
    return (float) juce::jlimit ((double) strip.getX(), (double) strip.getRight(),
                                 (double) strip.getRight() - t * (double) strip.getWidth());
}

void UiPlayhead::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();

    // §4: bg background, 1px line border, radius 0, tokens only.
    g.fillAll (UiTheme::bg);
    g.setColour (UiTheme::line);
    g.drawRect (bounds, 1);

    // Top-left: the displayed-window tab ("2.0s" default; cycles 0.5-8 s).
    {
        const auto tab = windowTabRect();
        UiTheme::drawSharpBox (g, tab, UiTheme::panel, UiTheme::line);
        UiTheme::drawText (g, juce::String (windowSeconds, 1) + "s",
                           tab.toFloat().reduced (2.0f),
                           UiTheme::captionFont(), UiTheme::accent);
    }

    if (view.sampleRate <= 0.0 || view.historyL.empty())
    {
        // Standby (the engine is not prepared / not yet receiving audio).
        UiTheme::drawText (g, "standby",
                           bounds.reduced (UiTheme::s3).withTrimmedTop (UiTheme::titleRowHeight).toFloat(),
                           UiTheme::captionFont(), UiTheme::muted);
        return;
    }

    // ================================================================ readout
    // §4 readout (right, tabular, muted/accent): speed, playhead offset
    // (samples + ms), window, latency, buffer.
    const int M = view.fftSize / 2;
    const double playheadLag = (double) view.writeCount - view.readPos;

    juce::StringArray labels, values;
    labels.add ("speed");
    values.add (juce::String (view.effSpeed, 2) + "x");
    labels.add ("playhead");
    values.add (juce::String (std::llround (playheadLag)) + " samples ("
                 + juce::String (playheadLag * 1000.0 / view.sampleRate, 1) + " ms)");
    labels.add ("window");
    values.add (juce::String (M) + " samples");
    labels.add ("latency");
    values.add (juce::String (view.latency * 1000.0 / view.sampleRate, 1) + " ms");
    labels.add ("buffer");
    values.add (juce::String (std::llround (view.lagMax)) + " samples");

    const auto rfont = UiTheme::readoutFont();
    int labelW = 0, valueW = 0;
    for (int r = 0; r < (int) labels.size(); ++r)
    {
        labelW = std::max (labelW, juce::GlyphArrangement::getStringWidthInt (rfont, labels[r]));
        valueW = std::max (valueW, juce::GlyphArrangement::getStringWidthInt (rfont, values[r]));
    }

    const int rowH = 14;
    const int readoutW = UiTheme::s1 + labelW + UiTheme::s2 + valueW + UiTheme::s1;
    const int rx = bounds.getRight() - 1 - readoutW;
    const int ry0 = (bounds.getHeight() - (int) labels.size() * rowH) / 2;
    for (int r = 0; r < (int) labels.size(); ++r)
    {
        const int ry = ry0 + r * rowH;
        g.setFont (rfont);
        g.setColour (UiTheme::muted);
        g.drawText (labels[r], rx + UiTheme::s1, ry, labelW, rowH,
                    juce::Justification::centredLeft, false);
        g.setColour (UiTheme::accent);
        g.drawText (values[r], rx + UiTheme::s1 + labelW + UiTheme::s2, ry, valueW, rowH,
                    juce::Justification::centredRight, false);
    }

    // 1px line divider between the strip and the readout.
    g.setColour (UiTheme::line);
    g.fillRect (rx - UiTheme::s2, 1, 1, bounds.getHeight() - 2);

    // The strip: full width left of the readout, below the window tab.
    const auto strip = bounds.reduced (1)
                            .withTrimmedTop (UiTheme::titleRowHeight)
                            .withTrimmedBottom (UiTheme::s2)
                            .withWidth (std::max (1, rx - 2 * UiTheme::s2 - 1))
                            .toFloat();

    const float xRead = sampleToX (view.readPos, strip);

    // =========================================================== lookback gap
    // §4: the region between the playhead and the write head — the delay /
    // buffer at non-1.0 speeds — shaded panel (drawn first, as the
    // highlight under the waveform).
    if (xRead < (float) strip.getRight() - 0.5f)
    {
        g.setColour (UiTheme::panel);
        g.fillRect (juce::Rectangle<int> ((int) xRead, (int) strip.getY(),
                                          std::max (1, (int) (strip.getRight() - xRead)),
                                          (int) strip.getHeight()));
    }

    // =========================================================== buffer contents
    // §4 (R7b): waveform of the last H samples of chan[0].buf (L) over the
    // displayed window — a 1px text polyline (per-pixel min/max), on bg.
    if (! view.historyL.empty())
    {
        const auto& hist = view.historyL;
        const int H = (int) hist.size();
        const double base = (double) view.writeCount - H + 1;   // index of hist[0]
        const double s = (double) strip.getWidth();
        const double Wfs = windowSeconds * view.sampleRate;
        const float mid = 0.5f * ((float) strip.getY() + (float) strip.getBottom());
        const float half = 0.5f * (float) strip.getHeight();
        const float x0 = (float) strip.getX();
        const float x1 = (float) strip.getRight();

        g.setColour (UiTheme::text);
        for (int px = (int) x0; px < (int) x1; ++px)
        {
            // Sample indices [iLo, iHi) this pixel column covers (§4 mapping).
            const double iLo = (double) view.writeCount - (x1 - px) * Wfs / s;
            const double iHi = (double) view.writeCount - (x1 - px - 1.0) * Wfs / s;
            int jLo = (int) std::ceil (iLo) - (int) base;
            int jHi = (int) std::floor (iHi - 1.0e-9) - (int) base;
            jLo = std::max (jLo, 0);
            jHi = std::min (jHi, H - 1);
            if (jLo > jHi)
                continue;   // outside the copied history (older than H samples)

            float lo = 0.0f, hi = 0.0f;
            bool any = false;
            for (int j = jLo; j <= jHi; ++j)
            {
                const float smp = std::clamp (hist[static_cast<size_t> (j)], -1.0f, 1.0f);
                if (! any) { lo = hi = smp; any = true; }
                else      { lo = std::min (lo, smp); hi = std::max (hi, smp); }
            }
            if (! any)
                continue;

            double yTop = mid - hi * half;
            double yBot = mid - lo * half;
            yTop = std::max (yTop, (double) strip.getY());
            yBot = std::min (yBot, (double) strip.getBottom());
            if (yBot - yTop < 1.0)
            {
                const double c = 0.5 * (yTop + yBot);
                yTop = c - 0.5;
                yBot = c + 0.5;
                yTop = std::max (yTop, (double) strip.getY());
            }
            g.fillRect (px, (int) std::floor (yTop), 1,
                        std::max (1, (int) std::ceil (yBot - yTop)));
        }
    }

    // ========================================================= analysis window
    // §4: a 1px line bracket spanning M samples centred on
    // readPos + (hop−1)·effSpeed — the frame the engine actually FFTs
    // this hop (the same center renderSample uses, EngineCore.cpp).
    const double windowCenter = view.readPos + (double) (view.hop - 1) * view.effSpeed;
    const int xA = (int) std::lround (sampleToX (windowCenter - 0.5 * M, strip));
    const int xB = (int) std::lround (sampleToX (windowCenter + 0.5 * M, strip));
    g.setColour (UiTheme::line);
    const int xMin = std::min (xA, xB);
    const int xMax = std::max (xA, xB);
    const int barY = (int) strip.getBottom() - 2;
    g.fillRect (xMin, barY, std::max (1, xMax - xMin), 1);    // bracket bar
    g.fillRect (xMin, barY - 4, 1, 5);                        // left end tick
    g.fillRect (std::max (xMin, xMax - 1), barY - 4, 1, 5);   // right end tick

    // ================================================================ latency
    // §4: a 1px muted tick at writeCount − latency (where the dry is
    // aligned — the engine's own delayedDry anchor).
    const int xLat = (int) std::lround (sampleToX ((double) view.writeCount - view.latency, strip));
    g.setColour (UiTheme::muted);
    g.fillRect (xLat, (int) strip.getBottom() - 8, 1, 8);

    // =============================================================== write head
    // §4 (R7a): a 1px accent vertical line at the right edge = writeCount
    // (the latest sample written).
    g.setColour (UiTheme::accent);
    g.fillRect ((int) strip.getRight() - 1, (int) strip.getY(), 1, (int) strip.getHeight());

    // ================================================================ playhead
    // §4 (R7a): a 1px accent vertical line + a 2px accent cap at readPos —
    // where the buffer playhead is located.
    const int xP = (int) std::lround (xRead);
    g.setColour (UiTheme::accent);
    g.fillRect (xP, (int) strip.getY(), 1, (int) strip.getHeight());   // 1px line
    g.fillRect (std::max ((int) strip.getX(), xP - 3), (int) strip.getY(), 7, 2);   // 2px cap
}
