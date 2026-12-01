#include "UiWaveform.h"
#include "PluginProcessor.h"
#include "UiLookAndFeel.h"

#include <algorithm>
#include <cmath>


//==============================================================================
juce::Colour UiWaveform::inputColour() { return UiTheme::accent; }
juce::Colour UiWaveform::wetColour()   { return juce::Colour (0xff38b8ff); }

juce::Colour UiWaveform::overlapColour()
{
    // (task 40) The user-chosen single blend mode: Difference. The overlap is the
    // per-channel absolute difference of the two source colours (a derived colour,
    // not an arbitrary 50/50 mix), so the A and B layers genuinely blend.
    const auto a = inputColour();
    const auto b = wetColour();
    const auto diff = [] (juce::uint8 x, juce::uint8 y)
    {
        return (juce::uint8) (x > y ? x - y : y - x);
    };
    return juce::Colour::fromRGB (diff (a.getRed(), b.getRed()),
                                  diff (a.getGreen(), b.getGreen()),
                                  diff (a.getBlue(), b.getBlue()));
}

juce::Colour UiWaveform::getPlayheadColour() const noexcept
{
    // (task 35) Always white: the old coverage-weighted black-on-bright
    // contrast decision was removed (the trace has no white fill).
    return juce::Colours::white;
}

UiWaveform::UiWaveform (SpectralStretchAudioProcessor& p)
    : proc (p)
{
    setComponentID ("waveform");
    setOpaque (true);

    followButton.setComponentID ("followPlayhead");
    followButton.setButtonText ("FOLLOW");
    followButton.setTooltip ("Toggle the live Follow window centred on the playhead.");
    followButton.onClick = [this]
    {
        followPlayhead = ! followPlayhead;
        refresh();          // (task 35) immediate re-map; no wait for the data tick
        repaint();
    };
    addAndMakeVisible (followButton);

    wetButton.setComponentID ("showWet");
    wetButton.setButtonText ("A/B WET");
    wetButton.setTooltip ("Overlay the wet output (B) on the input history (A).");
    wetButton.onClick = [this]
    {
        showWet = ! showWet;
        updateLegend();
        repaint();
    };
    addAndMakeVisible (wetButton);

    // (task 24) The legend is real components so the contract can read the
    // A / B / overlap entries and their colours (the drawn overlap swatch is
    // the Difference blend, not either pure colour).
    const juce::String ids[] = { "legendA", "legendB", "legendAB" };
    const juce::String texts[] = { "A INPUT", "B WET", "A+B" };
    juce::Label* labels[] = { &legendA, &legendB, &legendMix };
    for (int i = 0; i < 3; ++i)
    {
        labels[i]->setComponentID (ids[i]);
        labels[i]->setText (texts[i], juce::dontSendNotification);
        labels[i]->setFont (juce::Font (juce::FontOptions (9.5f)));
        labels[i]->setJustificationType (juce::Justification::centredLeft);
        labels[i]->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*labels[i]);
    }
    legendA.setColour (juce::Label::textColourId, inputColour());
    legendB.setColour (juce::Label::textColourId, wetColour());
    legendMix.setColour (juce::Label::textColourId, overlapColour());
    updateLegend();

    // (task 35) No per-component timer: the editor's 60 Hz display tick calls
    // sampleData() at 20 Hz and repaints this view at 60 Hz.
}

UiWaveform::~UiWaveform() = default;

void UiWaveform::updateLegend()
{
    legendB.setVisible (showWet);
    legendMix.setVisible (showWet);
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
    header.removeFromRight (4);
    legendA.setBounds (header.removeFromLeft (48));
    legendB.setBounds (header.removeFromLeft (44));
    legendMix.setBounds (header.removeFromLeft (34));
    plotBounds = calculatePlotBounds();
    repaint();
}

void UiWaveform::sampleData()
{
    // (task 35) The 20 Hz DATA tick (called by the editor's 60 Hz timer): one
    // snapshot copy + envelope rebuild.
    refresh();
}

void UiWaveform::onDisplayTick()
{
    // (task 43) 60 Hz live Follow window: one processor lock reads readPos AND copies
    // the mono history centred on that same readPos, so A is present every frame and
    // the trace matches the playhead. The span follows the live playhead motion.
    if (snap.sampleRate <= 0.0 || plotBounds.getWidth() <= 0)
        return;
    const ss::FollowWindowInfo fw = proc.getFollowWindow (liveFollowMono, &liveFollowWet);
    playReadPos = fw.readPos;
    playWriteCount = fw.writeCount;
    playEffSpeed = fw.effSpeed;
    followSamples = fw.samples;
    liveFollowStart = fw.start;
    updateModeText();
    computeColumns();
}

// (task 40) Non-follow cursor / audible locate. `hoverAt` is display only; `clickAt`
// seeks only in FREE RUN and otherwise shows a transient footer warning.
void UiWaveform::mouseMove (const juce::MouseEvent& e)
{
    hoverAt (e.x);
}

void UiWaveform::mouseExit (const juce::MouseEvent&)
{
    if (hoverX >= 0)
    {
        hoverX = -1;
        repaint();
    }
}

void UiWaveform::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isLeftButtonDown())
        clickAt (e.x);
}

void UiWaveform::hoverAt (int componentX)
{
    const int next = (! followPlayhead
                      && componentX >= plotBounds.getX()
                      && componentX < plotBounds.getRight()) ? componentX : -1;
    if (next != hoverX)
    {
        hoverX = next;
        repaint();
    }
}

int64_t UiWaveform::getSampleAtX (int componentX) const
{
    const int w = juce::jmax (1, mapWidth > 0 ? mapWidth : plotBounds.getWidth());
    const int x = juce::jlimit (0, w - 1, componentX - plotBounds.getX());
    const double pos = mapStart + mapSpan * (double) x / (double) juce::jmax (1, w - 1);
    return (int64_t) std::llround (pos);
}

void UiWaveform::clickAt (int componentX)
{
    if (followPlayhead || componentX < plotBounds.getX() || componentX >= plotBounds.getRight())
        return;

    if (! proc.isFreeRunning())
    {
        setSeekWarning ("Seeking is only available in FREE RUN");
        return;
    }

    if (proc.requestSeekToSample (getSampleAtX (componentX)))
    {
        seekWarning.clear();
        hoverX = componentX;
        repaint();
    }
    else
    {
        setSeekWarning ("Seeking is only available in FREE RUN");
    }
}

void UiWaveform::setSeekWarning (const juce::String& text)
{
    seekWarning = text;
    seekWarningUntilMs = juce::Time::getMillisecondCounterHiRes() + 2500.0;
    repaint();
}

bool UiWaveform::isSeekWarningVisible() const noexcept
{
    return seekWarning.isNotEmpty()
        && juce::Time::getMillisecondCounterHiRes() < seekWarningUntilMs;
}

//==============================================================================
void UiWaveform::refresh()
{
    snap = proc.getWaveformSnapshot();
    ++dataSamples;
    ++envelopeComputes;   // (task 35/40) one rebuild per 20 Hz data change

    // (task 43) The live copy is refreshed here too so a headless paint (no 60 Hz
    // tick) still renders a current frame centred on the playhead it draws.
    const ss::FollowWindowInfo fw = proc.getFollowWindow (liveFollowMono, &liveFollowWet);
    playReadPos = fw.readPos;
    playWriteCount = fw.writeCount;
    playEffSpeed = fw.effSpeed;
    followSamples = fw.samples;
    liveFollowStart = fw.start;

    const int64_t written = juce::jmax<int64_t> (0, snap.writeCount);
    capacitySamples = snap.lagMax > 0.0
                    ? (int64_t) std::ceil (snap.lagMax)
                    : 0;
    usedSamples = capacitySamples > 0 ? juce::jmin (written, capacitySamples) : written;

    // The engine horizon is the 30 s capacity: short history => warming.
    warming = capacitySamples > 0 && usedSamples < capacitySamples;

    // (task 24, item 4) Playhead position INSIDE the buffer relative to the
    // capacity, clamped to [0, capacity] — not a growing absolute time.
    const double fs = snap.sampleRate > 0.0 ? snap.sampleRate : 48000.0;
    capacitySeconds = (double) capacitySamples / fs;
    if (capacitySamples > 0)
    {
        const int64_t bufferStart = juce::jmax<int64_t> (0, written - capacitySamples);
        const double posIn = (snap.readPos - (double) bufferStart) / fs;
        playheadSeconds = juce::jlimit (0.0, capacitySeconds, posIn);
    }
    else
    {
        playheadSeconds = 0.0;
    }

    timeText = "t " + juce::String (playheadSeconds, 2) + " s / "
             + juce::String (capacitySeconds, 2) + " s";
    updateModeText();

    computeColumns();

    // (task 35) Remember what this cache represents: the cheap revision and the
    // geometry the column arrays were built for.
    lastDataRevision = proc.getUiDataRevision();
    lastComputeWidth = plotBounds.getWidth();
    lastComputeHeight = plotBounds.getHeight();
}

void UiWaveform::updateModeText()
{
    if (! followPlayhead)
    {
        modeText = "FULL BUFFER";
        return;
    }
    const double fs = snap.sampleRate > 0.0 ? snap.sampleRate : 48000.0;
    const int ms = juce::jmax (1, juce::roundToInt (1000.0 * (double) followSamples / fs));
    modeText = "FOLLOW " + juce::String (ms) + " ms";
}

void UiWaveform::refreshIfNeededForPaint()
{
    // (task 35) paint() is cheap: on screen (a peer exists) it never copies or
    // rebuilds; the 20 Hz data tick owns that, except for a geometry change,
    // which must resize the column arrays. A headless paint (the GUI tests) has
    // no peer, so it refreshes only when the processor's cheap revision
    // changed — an unchanged snapshot/repaint performs no work at all, which
    // the envelope-compute counter gates.
    const int w = plotBounds.getWidth();
    const int h = plotBounds.getHeight();
    const bool geometryChanged = w != lastComputeWidth || h != lastComputeHeight;
    const bool neverComputed = lastComputeWidth < 0 || lastComputeHeight < 0;
    const bool headless = getPeer() == nullptr;
    if (headless)
    {
        if (proc.getUiDataRevision() != lastDataRevision)
            refresh();
        else if (geometryChanged || neverComputed)
        {
            // (task 41) A resize only remaps the existing snapshot; do not copy the
            // whole history again. The 20 Hz data tick still owns the snapshot copy.
            if (! snap.inMin.empty())
            {
                computeColumns();
                lastComputeWidth = w;
                lastComputeHeight = h;
            }
            else
                refresh();
        }
    }
    else if (geometryChanged || neverComputed)
    {
        if (snap.sampleRate > 0.0)
        {
            computeColumns();
            lastComputeWidth = w;
            lastComputeHeight = h;
        }
        else
            refresh();
    }
}

//==============================================================================
void UiWaveform::paint (juce::Graphics& g)
{
    plotBounds = calculatePlotBounds();
    refreshIfNeededForPaint();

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

    // (task 40) Hover ghost: a dim vertical line under the white playhead, non-follow only.
    if (! followPlayhead && hoverX >= plot.getX() && hoverX < plot.getRight())
    {
        g.setColour (UiTheme::muted.withAlpha (0.55f));
        g.drawVerticalLine (hoverX, (float) plot.getY(), (float) plot.getBottom());
    }

    // (task 35) Playhead: always white, on both a quiet trace and a bright fill.
    g.setColour (getPlayheadColour());
    g.drawVerticalLine (juce::jlimit (plot.getX(), plot.getRight() - 1, playheadX),
                        (float) plot.getY(), (float) plot.getBottom());

    drawTextRows (g);
}

void UiWaveform::drawTextRows (juce::Graphics& g)
{
    auto header = getLocalBounds().reduced (6, 3).removeFromTop (18);
    g.setFont (juce::Font (juce::FontOptions (9.5f)));

    const int lx = legendMix.isVisible() ? legendMix.getRight()
                 : legendB.isVisible()  ? legendB.getRight()
                                        : legendA.getRight();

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
    if (isSeekWarningVisible())
    {
        g.setColour (UiTheme::accent);
        g.drawText (seekWarning, footer, juce::Justification::centredLeft, true);
    }
    else
    {
        g.setColour (UiTheme::muted);
        g.drawText (modeText, footer, juce::Justification::centredLeft, false);
    }
    g.setColour (UiTheme::muted);
    g.drawText (timeText, footer, juce::Justification::centredRight, false);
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

uint8_t UiWaveform::columnKind (int x) const noexcept
{
    return x >= 0 && (size_t) x < kind.size() ? kind[(size_t) x] : (uint8_t) 0;
}

juce::Colour UiWaveform::columnAColour (int x) const noexcept
{
    if (! columnHasA (x))
        return juce::Colours::transparentBlack;
    return inputColour();
}

juce::Colour UiWaveform::columnBColour (int x) const noexcept
{
    if (! columnHasB (x))
        return juce::Colours::transparentBlack;
    return wetColour();
}

juce::Colour UiWaveform::columnBlendColour (int x) const noexcept
{
    if (columnKind (x) != 3)
        return juce::Colours::transparentBlack;
    return overlapColour();
}

bool UiWaveform::getColumnEnvelope (int x, bool wet, float& lo, float& hi) const noexcept
{
    if (x < 0 || (size_t) x >= aLo.size())
        return false;
    const bool has = wet ? columnHasB (x) : columnHasA (x);
    if (! has)
        return false;
    lo = wet ? bLo[(size_t) x] : aLo[(size_t) x];
    hi = wet ? bHi[(size_t) x] : aHi[(size_t) x];
    return true;
}

float UiWaveform::getColumnTopY (int x) const noexcept
{
    if (x < 0 || (size_t) x >= topY.size() || columnKind (x) == 0)
        return -1.0f;
    return topY[(size_t) x];
}

float UiWaveform::getColumnBottomY (int x) const noexcept
{
    if (x < 0 || (size_t) x >= botY.size() || columnKind (x) == 0)
        return -1.0f;
    return botY[(size_t) x];
}
