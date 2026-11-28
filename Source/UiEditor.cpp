#include "UiEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace UiEditor
{
    //==========================================================================
    // PlaceholderSlot — the SPECTRUM / PLAYHEAD slots (tasks 17/18)
    //==========================================================================
    PlaceholderSlot::PlaceholderSlot (const juce::String& c, int minH)
        : caption (c),
          minHeight (minH)
    {
        setWantsKeyboardFocus (false);
    }

    void PlaceholderSlot::install (juce::Component& c)
    {
        // Task 17/18 entry point: the display component takes over the slot.
        c.setBounds (getLocalBounds());
        addChildComponent (&c);
        installed = &c;
        repaint();
    }

    void PlaceholderSlot::paint (juce::Graphics& g)
    {
        // §2: 1px line border, panel fill, radius 0, tokens only.
        UiTheme::drawSharpBox (g, getLocalBounds(), UiTheme::panel, UiTheme::line);

        if (installed != nullptr)
            return;   // the task 17/18 display covers the caption

        // Muted slot caption, top-left — the conformance marker that this
        // slot is reserved (grep audit: "SPECTRUM (task 17)" / "PLAYHEAD (task 18)").
        const auto font = UiTheme::captionFont();
        const int textW = juce::GlyphArrangement::getStringWidthInt (font, caption);
        auto rect = getLocalBounds()
                        .withTrimmedTop (UiTheme::s1)
                        .withTrimmedLeft (UiTheme::s2)
                        .withWidth (std::max (1, textW + 2))
                        .withHeight (UiTheme::s3 + 6);
        UiTheme::drawText (g, caption, rect.toFloat(), font, UiTheme::muted);
    }

    void PlaceholderSlot::resized()
    {
        if (installed != nullptr)
            installed->setBounds (getLocalBounds());
    }

    //==========================================================================
    // StatusReadout — the HEADER status line (spec §2)
    //==========================================================================
    StatusReadout::StatusReadout (SpectralStretchAudioProcessor& p,
                                  juce::AudioProcessorValueTreeState& a)
        : proc (p),
          apvts (&a)
    {
        // This JUCE 8.0.4 APVTS only has per-ID parameter listeners, so watch
        // the two parameters that change the readout: the fftSize swap
        // (new FFT/hop/latency) and the bank size (partial count).
        watchedIds.add ("fftSize");
        watchedIds.add ("bankSize");
        for (const auto& id : watchedIds)
            apvts->addParameterListener (id, this);
    }

    StatusReadout::~StatusReadout()
    {
        if (apvts != nullptr)
            for (const auto& id : watchedIds)
                apvts->removeParameterListener (id, this);
    }

    juce::String StatusReadout::buildText() const
    {
        // Read-only status, message thread: the processor getters take the
        // engine lock briefly and forward to the engine's own getters.
        const double sr = proc.getSampleRate();
        const int latencySamples = proc.getEngineLatencySamples();
        const juce::String latencyText = sr > 0.0
            ? juce::String (latencySamples * 1000.0 / sr, 1) + " ms"
            : juce::String (latencySamples) + " samples";

        return juce::String::formatted ("FFT %d · hop %d · %d partials · %s",
                                        proc.getAppliedFFTSize(),
                                        proc.getEngineHop(),
                                        proc.getBankSize(),
                                        latencyText.toRawUTF8());
    }

    void StatusReadout::paint (juce::Graphics& g)
    {
        const auto font = UiTheme::readoutFont();
        const auto text = buildText();
        const int textW = juce::GlyphArrangement::getStringWidthInt (font, text);
        auto bounds = getLocalBounds();
        auto rect = bounds.withWidth (std::max (1, std::min (bounds.getWidth(), textW + 2)))
                          .withRight (bounds.getRight());
        UiTheme::drawText (g, text, rect.toFloat(), font, UiTheme::text);
    }

    void StatusReadout::parameterChanged (const juce::String&, float)
    {
        repaint();   // e.g. the fftSize swap re-prepares the engine -> new FFT/hop/latency
    }

    //==========================================================================
    // HeaderRow — ENABLED caption + UiSwitch("enabled") + status readout
    //==========================================================================
    HeaderRow::HeaderRow (SpectralStretchAudioProcessor& p)
        : enabledSwitch (p.apvts, "enabled"),
          status (p, p.apvts)
    {
        addChildComponent (&enabledSwitch);
        addChildComponent (&status);
    }

    void HeaderRow::paint (juce::Graphics& g)
    {
        // Muted "ENABLED" caption left of the switch (spec §2 header row).
        g.setColour (UiTheme::muted);
        g.setFont (UiTheme::captionFont());
        g.drawText ("ENABLED", 0, 0, 56, getHeight(), juce::Justification::centredLeft, false);
    }

    void HeaderRow::resized()
    {
        const auto bounds = getLocalBounds();
        const int switchX = 64;
        const int switchW = 40, switchH = 18;
        enabledSwitch.setBounds (switchX, (bounds.getHeight() - switchH) / 2, switchW, switchH);

        const int statusX = switchX + switchW + UiTheme::s2;
        status.setBounds (statusX, 0,
                          std::max (0, bounds.getWidth() - statusX),
                          bounds.getHeight());
    }
}

//==============================================================================
// SpectralStretchEditor — the §2 vertical stack
//==============================================================================
// §2 min-heights per section, in stack order (top -> bottom). The column
// distributes the available height proportionally to these weights, so the
// stack keeps its order and relative proportions at any window size.
// Sum = 644 = preferred height (760) - 2x outer margin (s4) - 7x gaps (s3).
// SPECTRUM/PLAYHEAD reserve their >=120px slot heights; the other panels
// each keep a min-height too (title row + at least one 32px row + padding).
const int SpectralStretchEditor::sectionWeights[SpectralStretchEditor::numSections] =
{
    76,    // [0] HEADER            (title 20 + row 32 + padding 24)
    132,   // [1] SPECTRUM slot     (task 17; reserved >= 120)
    120,   // [2] PLAYHEAD slot     (task 18; reserved >= 120)
    80,    // [3] TIME & PITCH      (task 15: two rows)
    80,    // [4] PARTIALS          (task 15: two rows)
    44,    // [5] RESIDUAL          (task 16: one row)
    68,    // [6] ENVELOPE & SHAPE  (task 16: two rows)
    44     // [7] OUTPUT            (task 16: one row)
};

SpectralStretchEditor::SpectralStretchEditor (SpectralStretchAudioProcessor& p)
    : AudioProcessorEditor (p),
      proc (p),
      headerPanel (p.getName().toUpperCase()),
      headerRow (p),
      spectrumSlot ("SPECTRUM (task 17)", 120),
      playheadSlot ("PLAYHEAD (task 18)", 120),
      timePitchPanel ("TIME & PITCH"),
      partialsPanel ("PARTIALS"),
      residualPanel ("RESIDUAL"),
      envelopePanel ("ENVELOPE & SHAPE"),
      outputPanel ("OUTPUT")
{
    // §2 sizing: preferred 560x760 (see getPreferredBoundsSize), minimum
    // 420x560, resizable on both axes. The host window (VST3 / standalone)
    // owns the drag; setResizeLimits enforces the floor. (setResizeLimits
    // treats max == min as "fixed", so the maximum is given generously.)
    setResizable (true, true);
    setResizeLimits (minimumWidth, minimumHeight, 8192, 8192);

    // The single vertical column, top -> bottom, in the exact spec §2 order.
    // This add chain IS the R6 conformance audit (one column, no 2-D grid,
    // no horizontal flat list); resized() lays them out in this order.
    addChildComponent (&headerPanel);      // 0 HEADER (plugin name + enabled + status)
    headerPanel.addRow (headerRow);        //    the HEADER's one 32px row
    addChildComponent (&spectrumSlot);     // 1 SPECTRUM  (task 17 slot)
    addChildComponent (&playheadSlot);     // 2 PLAYHEAD  (task 18 slot)
    addChildComponent (&timePitchPanel);   // 3 TIME & PITCH   (task 15 fills)
    addChildComponent (&partialsPanel);    // 4 PARTIALS       (task 15 fills)
    addChildComponent (&residualPanel);    // 5 RESIDUAL       (task 16 fills)
    addChildComponent (&envelopePanel);    // 6 ENVELOPE & SHAPE (task 16 fills)
    addChildComponent (&outputPanel);      // 7 OUTPUT         (task 16 fills)
}

juce::Component& SpectralStretchEditor::getSection (int index)
{
    // Child order == the constructor's add chain == the spec §2 order.
    jassert (index >= 0 && index < numSections);
    return *getChildComponent (index);
}

void SpectralStretchEditor::paint (juce::Graphics& g)
{
    // §1.1: the editor background, flat (no shadow, no gradient, no radius).
    g.fillAll (UiTheme::bg);
}

void SpectralStretchEditor::resized()
{
    // One vertical column, top -> bottom (§2 order, never re-wrapped).
    // Each section gets its proportional share of the available height, so
    // the stack keeps its order and proportions when the window resizes —
    // DPI scaling included (JUCE 8 scales the component tree; no pixel math).
    const auto bounds = getLocalBounds().reduced (UiTheme::s4);
    const int gap = UiTheme::s3;
    const int avail = std::max (numSections * 8, bounds.getHeight() - (numSections - 1) * gap);

    int totalWeight = 0;
    for (int i = 0; i < numSections; ++i)
        totalWeight += sectionWeights[i];

    int y = bounds.getY();
    for (int i = 0; i < numSections; ++i)
    {
        const int h = std::max (1,
                                (int) std::round ((double) avail * (double) sectionWeights[i]
                                                  / (double) totalWeight));
        getSection (i).setBounds (bounds.getX(), y, bounds.getWidth(), h);
        y += h + gap;
    }
}
