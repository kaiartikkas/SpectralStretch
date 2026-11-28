#include "UiEditor.h"
#include "PluginProcessor.h"
#include "UiSpectrum.h"
#include "UiPlayhead.h"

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
        // addAndMakeVisible, NOT addChildComponent: in this JUCE 8.0.4 a
        // new Component is invisible until made visible (Component::Component()
        // leaves visibleFlag == 0 — see the task 01 diagnosis in
        // architecture.md §5). addChildComponent would add it to the paint
        // tree but never draw it.
        c.setBounds (getLocalBounds());
        addAndMakeVisible (&c);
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
        // addAndMakeVisible — JUCE 8: children are invisible until made
        // visible (task 01; see architecture.md §5).
        addAndMakeVisible (&enabledSwitch);
        addAndMakeVisible (&status);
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

    //==========================================================================
    // ControlRow — one §2 row: inline labels + bound controls, left -> right
    //==========================================================================
    void ControlRow::addLabel (const juce::String& labelText)
    {
        Item it;
        it.isLabel = true;
        it.text = labelText;
        items.add (it);
    }

    void ControlRow::addControl (juce::Component& c, int flex, int preferredHeight)
    {
        Item it;
        it.control = &c;
        it.flex = std::max (1, flex);
        it.preferredHeight = preferredHeight;
        items.add (it);
        controls.add (&c);      // the row owns the control (heap-allocated by the caller)
        // addAndMakeVisible — the control must both be in the paint tree and
        // be visible; in JUCE 8 a plain addChildComponent stays invisible
        // (task 01; architecture.md §5).
        addAndMakeVisible (&c);
    }

    void ControlRow::resized()
    {
        labelRects.clear();
        const auto bounds = getLocalBounds();
        if (items.isEmpty())
            return;

        const int gap = UiTheme::s2;
        const int n = (int) items.size();

        int labelSpan = 0;
        int totalFlex = 0;
        for (const auto& it : items)
        {
            if (it.isLabel)
                labelSpan += juce::GlyphArrangement::getStringWidthInt (UiTheme::labelFont(), it.text) + gap;
            else
                totalFlex += it.flex;
        }

        // Labels take their text width; the controls share the rest by flex.
        const int controlSpan = std::max (0, bounds.getWidth() - (n > 1 ? (n - 1) * gap : 0) - labelSpan);

        int x = bounds.getX();
        for (const auto& it : items)
        {
            if (it.isLabel)
            {
                const int w = juce::GlyphArrangement::getStringWidthInt (UiTheme::labelFont(), it.text);
                labelRects.add ({ x, 0, w, bounds.getHeight() });
                x += w + gap;
            }
            else
            {
                const int w = std::max (16, (int) std::round ((double) controlSpan * it.flex / (double) std::max (1, totalFlex)));
                const int h = (it.preferredHeight > 0 && it.preferredHeight < bounds.getHeight())
                              ? it.preferredHeight
                              : bounds.getHeight();
                it.control->setBounds (x, (bounds.getHeight() - h) / 2, w, h);
                x += w + gap;
            }
        }
    }

    void ControlRow::paint (juce::Graphics& g)
    {
        // The labels are the row's own drawing (the controls paint themselves).
        // §1.2: control labels, 11px, colour `text`.
        g.setColour (UiTheme::text);
        g.setFont (UiTheme::labelFont());
        int li = 0;
        for (const auto& it : items)
        {
            if (! it.isLabel)
                continue;
            if (li >= labelRects.size())
                continue;    // resized() has not run yet — nothing to draw
            const auto& r = labelRects[li];
            ++li;
            g.drawText (it.text, r.toFloat(), juce::Justification::centredLeft, false);
        }
    }
}

//==============================================================================
// SpectralStretchEditor — the §2 vertical stack
//==============================================================================
// §2 min-heights per section, in stack order (top -> bottom). Panel min =
// title 20 + padding 2x12 + rows x 32 + (rows-1) x 8. Task 15 raised
// [3]/[4] from task 14's 2-row guesses to the filled sections' true
// minima (2 rows -> 116, 3 rows -> 156); task 16 did the same for
// [5]/[6]/[7] (1 row -> 76, 3 rows -> 156).
// Sum = 908. Task 19's fit pass (the deferred "908 vs 644" reconciliation):
// these weights are now the HARD per-section floor (Column::resized never
// lays a section below its weight) and the proportional weight for the
// extra height beyond the content minimum (908 + 7·s3 = 992px). At the
// 760px preferred height the column no longer renders compressed — the
// Viewport scrolls the ~264px below the fold (spec §2's own mechanism),
// so every section stays at its minimum at any window size.
const int SpectralStretchEditor::sectionWeights[SpectralStretchEditor::numSections] =
{
    76,    // [0] HEADER            (title 20 + row 32 + padding 24)
    132,   // [1] SPECTRUM slot     (task 17; reserved >= 120)
    120,   // [2] PLAYHEAD slot     (task 18; reserved >= 120)
    116,   // [3] TIME & PITCH      (task 15: two rows)
    156,   // [4] PARTIALS          (task 15: three rows)
    76,    // [5] RESIDUAL          (task 16: one row)
    156,   // [6] ENVELOPE & SHAPE  (task 16: three rows)
    76     // [7] OUTPUT            (task 16: one row)
};

int SpectralStretchEditor::getContentMinHeight()
{
    int total = 0;
    for (int i = 0; i < numSections; ++i)
        total += sectionWeights[i];
    return total + (numSections - 1) * UiTheme::s3;
}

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
    // Task 19 — spec §2's fit mechanism: the §2 stack (the Column) is the
    // content of the Viewport; below the column's content minimum (992px)
    // the window scrolls, so no section is ever below its min-height.
    // Vertical scrollbar only (horizontal is meaningless for a full-width
    // column). The SharpLookAndFeel (UiTheme) gives that scrollbar its
    // flat, radius-0, in-palette thumb — scoped to this tree.
    setLookAndFeel (&sharpLaf);
    viewport.setScrollBarsShown (true, false);
    viewport.setViewedComponent (&column, false);
    // Task 01 (root cause A): addAndMakeVisible, not addChildComponent — in
    // this JUCE 8.0.4 a child is invisible until made visible (the Component
    // ctor leaves visibleFlag == 0; JUCE's own Viewport ctor does exactly
    // this: addAndMakeVisible(contentHolder), juce_Viewport.cpp:159). The
    // old addChildComponent left the viewport — and with it the whole
    // content tree — invisible, so the live host painted only the editor's
    // background + the base-class grip (the reported blank-UI screenshot).
    addAndMakeVisible (&viewport);

    // The single vertical column, top -> bottom, in the exact spec §2
    // order. This add chain (into the Column, the Viewport's content) IS
    // the R6 conformance audit (one column, no 2-D grid, no horizontal
    // flat list); Column::resized() lays them out in this order.
    // Task 01 (root cause A): addAndMakeVisible — JUCE 8 children are
    // invisible until made visible (see the viewport note above).
    column.addAndMakeVisible (&headerPanel);  // 0 HEADER (plugin name + enabled + status)
    headerPanel.addRow (headerRow);           //    the HEADER's one 32px row
    column.addAndMakeVisible (&spectrumSlot); // 1 SPECTRUM  (task 17 slot)
    column.addAndMakeVisible (&playheadSlot); // 2 PLAYHEAD  (task 18 slot)

    // Task 17 — the SPECTRUM hero display (spec §3): the live partials +
    // residual spectrograph fills the reserved slot (full width, ≥120px).
    // install() keeps it filling the slot on every resize and hides the
    // placeholder caption; the slot (and thus the editor) owns it.
    auto* spectrumDisplay = new UiSpectrum (p);
    spectrumSlot.install (*spectrumDisplay);

    // Task 18 — the PLAYHEAD / buffer strip (spec §4): the analysis
    // playhead + write head + analysis-window bracket + latency tick over
    // the waveform of the input history (what the buffer contains), with
    // the lookback gap shaded and the tabular readout on the right. It
    // fills the reserved slot (full width; the slot's reserved height is
    // 120px and its layout share keeps it ≥64px tall at the preferred
    // size). install() keeps it filling the slot on every resize and hides
    // the placeholder caption; the slot (and thus the editor) owns it.
    auto* playheadDisplay = new UiPlayhead (p);
    playheadSlot.install (*playheadDisplay);
    column.addAndMakeVisible (&timePitchPanel);   // 3 TIME & PITCH   (task 15 fills)
    column.addAndMakeVisible (&partialsPanel);    // 4 PARTIALS       (task 15 fills)
    column.addAndMakeVisible (&residualPanel);    // 5 RESIDUAL       (task 16 fills)
    column.addAndMakeVisible (&envelopePanel);    // 6 ENVELOPE & SHAPE (task 16 fills)
    column.addAndMakeVisible (&outputPanel);      // 7 OUTPUT         (task 16 fills)

    //======================================================================
    // Task 15 — fill the TIME & PITCH + PARTIALS shells per spec §2
    // (tasks/15-controls-time-pitch-partials.md). Every control is bound to
    // its exact APVTS parameter id (frozen in createParameterLayout(),
    // which is untouched); the UiBound base reads/writes through the APVTS,
    // so automation + saved-state already work. No constructor below sets a
    // value — the controls start at the frozen defaults (100 / 0 / Auto /
    // Cubic / 512 / 0 / 0 / 42) and report them in their readouts.
    //======================================================================

    // TIME & PITCH, row 1 — spec §2: "Speed [knob]   Pitch [knob]".
    // `speed` — square rotary, default 100% (= 1.0x): the knob's muted
    // readout marks the default, double-click returns to it (the 1.0x
    // detent is carried by the default state; the frozen knob detents sit
    // at its corners/centre). `pitch` — square rotary, bipolar with the
    // 0-st centre detent (setBipolar -> the centre notch).
    auto* speedKnob = new UiControls::UiSquareKnob (p.apvts, "speed");
    auto* pitchKnob = new UiControls::UiSquareKnob (p.apvts, "pitch");
    pitchKnob->setBipolar (true);
    timePitchRow1.addLabel ("Speed");
    timePitchRow1.addControl (*speedKnob, 1);
    timePitchRow1.addLabel ("Pitch");
    timePitchRow1.addControl (*pitchKnob, 1);
    timePitchPanel.addRow (timePitchRow1);

    // TIME & PITCH, row 2 — spec §2: "Interpolation [Lin|Cub|Off]  FFT [...]".
    // `interpolationMode` — segmented Linear/Cubic/Off (stepped), default
    // Cubic; `fftSize` — segmented 1024/2048/4096/8192/Auto, default Auto.
    // Both are AudioParameterChoice: UiSegmented pulls the cell labels from
    // the APVTS choices and swaps to its themed ComboBox if a cell is too
    // narrow for its label (the spec §1.4 fallback). Flex 3:2 keeps both
    // sets of cells fitting at the 560px preferred width.
    auto* interpolationSeg = new UiControls::UiSegmented (p.apvts, "interpolationMode");
    auto* fftSeg = new UiControls::UiSegmented (p.apvts, "fftSize");
    timePitchRow2.addLabel ("Interpolation");
    timePitchRow2.addControl (*interpolationSeg, 3);
    timePitchRow2.addLabel ("FFT");
    timePitchRow2.addControl (*fftSeg, 2);
    timePitchPanel.addRow (timePitchRow2);

    // PARTIALS, row 1 — spec §2: "Bank Size [2|4|8|16|32|64|128|256|512]".
    // `bankSize` — segmented 2…512, default 512 (9 cells; themed ComboBox
    // fallback below ~420px window width, the spec §1.4 allowance).
    auto* bankSeg = new UiControls::UiSegmented (p.apvts, "bankSize");
    partialsRow1.addLabel ("Bank Size");
    partialsRow1.addControl (*bankSeg, 3);
    partialsPanel.addRow (partialsRow1);

    // PARTIALS, row 2 — spec §2: "Refractor [knob]   Phase Dec [meter]".
    // `refractor` — square rotary 0…100%, 0 = off (default).
    // `phaseDecorrelation` — the on/off+level pair: UiSwitch is the on/off
    // half (on = value > 0), UiMeter the level half (vertical drag; 0 =
    // off); both are bound to the same id, so either one drives the other.
    auto* refractorKnob = new UiControls::UiSquareKnob (p.apvts, "refractor");
    auto* phaseMeter = new UiControls::UiMeter (p.apvts, "phaseDecorrelation");
    auto* phaseSwitch = new UiControls::UiSwitch (p.apvts, "phaseDecorrelation");
    partialsRow2.addLabel ("Refractor");
    partialsRow2.addControl (*refractorKnob, 1);
    partialsRow2.addLabel ("Phase Dec");
    partialsRow2.addControl (*phaseMeter, 2);
    partialsRow2.addControl (*phaseSwitch, 1, 18);   // 18px tall, centred (the header switch height)
    partialsPanel.addRow (partialsRow2);

    // PARTIALS, row 3 — spec §2: "Seed [-][ 42 ][+]" (0…999999, default 42).
    // `seed` — stepper, step 1 in the parameter's own units, long-press
    // repeats, click the value to type it (Enter commits, Escape reverts).
    auto* seedStepper = new UiControls::UiStepper (p.apvts, "seed");
    partialsRow3.addLabel ("Seed");
    partialsRow3.addControl (*seedStepper, 2);
    partialsPanel.addRow (partialsRow3);

    //======================================================================
    // Task 16 — fill the RESIDUAL + ENVELOPE & SHAPE + OUTPUT shells per
    // spec §2 (tasks/16-controls-residual-envelope-output.md). Same wiring
    // rules as task 15: exact APVTS ids from the frozen
    // createParameterLayout() (untouched), UiBound get/set through the
    // APVTS (so automation + saved-state work), no value set at
    // construction — the frozen defaults apply (0 / 0 / −120 / 0 / 0 / 0 /
    // 100 / 0) and are what the readouts report.
    //======================================================================

    // RESIDUAL, row 1 — spec §2: "Residual [switch] ───[meter]".
    // `residual` — the on/off+level pair: UiSwitch is the on/off half
    // (on = value > 0; toggling off sets 0), UiMeter the level half
    // (0…100, vertical drag; 0 = off); both bound to the same id, so
    // either one drives the other.
    auto* residualSwitch = new UiControls::UiSwitch (p.apvts, "residual");
    auto* residualMeter  = new UiControls::UiMeter (p.apvts, "residual");
    residualRow1.addLabel ("Residual");
    residualRow1.addControl (*residualSwitch, 1, 18);   // 18px tall, centred (the header switch height)
    residualRow1.addControl (*residualMeter, 2);
    residualPanel.addRow (residualRow1);

    // ENVELOPE & SHAPE, row 1 — spec §2: "Release [meter]  Floor Gate [knob]".
    // `release` — the on/off+level pair: UiSwitch (on = value > 0) +
    // UiMeter (0…1 level, 0 = off); both bound to the same id.
    // `floorGate` — square rotary −120…0 dB with the far-end detent at
    // −120 as "off" (the default): the knob's corner notch sits there and
    // the muted default readout (−120 dB) marks the off state,
    // double-click returns to it.
    auto* releaseSwitch = new UiControls::UiSwitch (p.apvts, "release");
    auto* releaseMeter  = new UiControls::UiMeter (p.apvts, "release");
    auto* floorGateKnob = new UiControls::UiSquareKnob (p.apvts, "floorGate");
    envelopeRow1.addLabel ("Release");
    envelopeRow1.addControl (*releaseMeter, 2);
    envelopeRow1.addControl (*releaseSwitch, 1, 18);    // 18px tall, centred
    envelopeRow1.addLabel ("Floor Gate");
    envelopeRow1.addControl (*floorGateKnob, 1);
    envelopePanel.addRow (envelopeRow1);

    // ENVELOPE & SHAPE, row 2 — spec §2: "Loudness Gate [knob]  Tilt [knob]".
    // `loudnessGate` — square rotary −120…0 dB with the far-end detent at
    // 0 as "off" (the default): corner notch + muted default readout mark
    // it, double-click returns to it.
    // `spectralTilt` — square rotary, bipolar −2…+2; setBipolar gives the
    // 0-flat centre detent (centre notch).
    auto* loudnessGateKnob = new UiControls::UiSquareKnob (p.apvts, "loudnessGate");
    auto* tiltKnob         = new UiControls::UiSquareKnob (p.apvts, "spectralTilt");
    tiltKnob->setBipolar (true);
    envelopeRow2.addLabel ("Loudness Gate");
    envelopeRow2.addControl (*loudnessGateKnob, 1);
    envelopeRow2.addLabel ("Tilt");
    envelopeRow2.addControl (*tiltKnob, 1);
    envelopePanel.addRow (envelopeRow2);

    // ENVELOPE & SHAPE, row 3 — spec §2: "Sine Limiter [knob]".
    // `sineLimiterThreshold` — square rotary −24…0 dB with the far-end
    // detent at 0 as "off" (the default): corner notch + muted default
    // readout mark it, double-click returns to it.
    auto* sineLimiterKnob = new UiControls::UiSquareKnob (p.apvts, "sineLimiterThreshold");
    envelopeRow3.addLabel ("Sine Limiter");
    envelopeRow3.addControl (*sineLimiterKnob, 1);
    envelopePanel.addRow (envelopeRow3);

    // OUTPUT, row 1 — spec §2: "Mix [knob]  Gain [knob]".
    // `mix` — square rotary 0…100%, default 100%: the knob's muted
    // default readout (100%) carries the 100% marker, double-click
    // returns to it (the same resolution task 15 used for `speed`; the
    // frozen knob detents sit at its corners/centre).
    // `gain` — square rotary, bipolar −24…+24 dB; setBipolar gives the
    // 0-dB centre detent (centre notch).
    auto* mixKnob  = new UiControls::UiSquareKnob (p.apvts, "mix");
    auto* gainKnob = new UiControls::UiSquareKnob (p.apvts, "gain");
    gainKnob->setBipolar (true);
    outputRow1.addLabel ("Mix");
    outputRow1.addControl (*mixKnob, 1);
    outputRow1.addLabel ("Gain");
    outputRow1.addControl (*gainKnob, 1);
    outputPanel.addRow (outputRow1);

    // §2 sizing: preferred 560x760 (see getPreferredBoundsSize), minimum
    // 420x560, resizable on both axes. The host window (VST3 / standalone)
    // owns the drag; setResizeLimits enforces the floor. (setResizeLimits
    // treats max == min as "fixed", so the maximum is given generously.)
    // Task 20 — this must stay LAST in the constructor: setResizeLimits
    // clamps the pre-host 0x0 size up to the 420x560 floor, and that
    // setSize() fires resized() -> Column::resized(). With this call where
    // it used to sit (before the add chain), the column had no children yet,
    // so getSection(i) dereferenced a null Component and the plugin crashed
    // in every live host on editor creation (Bitwig: "Plugin host died").
    // After the add chain the layout pass resolves all eight sections.
    //
    // Task 01 (root cause B): resizableByHost stays TRUE (the host window
    // and the standalone holder keep driving our resized()), but the grip
    // is NOT attached: setResizable(true, true) adds a
    // ResizableCornerComponent whose mouseDrag calls
    // constrainBoundsAndResizeForComponent on every mouse-move — in a
    // hosted VST3 editor that is a synchronous COM round-trip to Bitwig per
    // pixel (the "slow, traces the cursor" lag) and the newly exposed X
    // window area stays black until the repaint arrives (the artefacts).
    // Host/WM resize is batched by the host and was already smooth.
    setResizable (true, false);
    setResizeLimits (minimumWidth, minimumHeight, 8192, 8192);
}

juce::Component& SpectralStretchEditor::getSection (int index)
{
    // The column's child order == the constructor's add chain == the spec
    // §2 order (the column is the Viewport's content, so the sections are
    // its children, not the editor's — task 19).
    jassert (index >= 0 && index < numSections);
    jassert (column.getNumChildComponents() == numSections);
    return *column.getChildComponent (index);
}

void SpectralStretchEditor::paint (juce::Graphics& g)
{
    // §1.1: the editor background, flat (no shadow, no gradient, no radius).
    g.fillAll (UiTheme::bg);

    // Task 19 — the 17-ID saved-state "state OK" check, once, on first
    // paint (message thread, per the brief): every frozen id from
    // createParameterLayout() must resolve to a live APVTS parameter.
    // Read-only — nothing here sets a value.
    if (! stateChecked)
    {
        stateChecked = true;
        static const char* const frozenIds[] = {
            "enabled", "speed", "pitch", "refractor", "seed", "bankSize",
            "mix", "gain", "residual", "fftSize", "interpolationMode",
            "release", "floorGate", "loudnessGate", "spectralTilt",
            "phaseDecorrelation", "sineLimiterThreshold"
        };
        int missing = 0;
        for (auto id : frozenIds)
            missing += proc.apvts.getParameter (id) == nullptr;
        juce::Logger::writeToLog (juce::String::formatted (
            "SpectralStretch UI: saved-state OK — 17/17 frozen parameter ids present (missing: %d)",
            17 - missing));
        jassert (missing == 0);
    }
}

void SpectralStretchEditor::resized()
{
    // Task 19 — spec §2's fit mechanism. The viewport (this editor's only
    // child) owns the margin-inset area; the column is its content.
    // JUCE 8's Viewport positions but never resizes its content, so the
    // column's size is set here, from the viewport's:
    //   height = max (viewport height, the 992px content minimum)
    //            -> below the minimum the Viewport scrolls, never compresses
    //   width  = viewport width minus the 8px vertical bar's track, but
    //            only when the bar is actually shown (it auto-hides, so
    //            the track is reserved only when the content overflows)
    // Column::resized() then lays the eight sections out inside it.
    // DPI scaling is JUCE's: everything here is logical px, no pixel math.
    const auto b = getLocalBounds().reduced (UiTheme::s4);
    const int contentMin = SpectralStretchEditor::getContentMinHeight();
    const bool overflowing = b.getHeight() < contentMin;

    viewport.setBounds (b);
    column.setBounds (0, 0,
                      b.getWidth() - (overflowing ? viewport.getScrollBarThickness() : 0),
                      std::max (b.getHeight(), contentMin));
}

void SpectralStretchEditor::Column::resized()
{
    // Task 20 — hard guard: a layout pass must never run against an empty
    // column (getSection(i) would dereference a null Component). This is
    // what made the constructor-time setResizeLimits crash live in every
    // host; the constructor now orders itself correctly, but the guard
    // keeps any future early-resize call from being a crash.
    if (getNumChildComponents() == 0)
        return;

    // The §2 stack, top -> bottom, in the add chain's order (child order).
    // Hard floor: no section is ever laid out below its sectionWeights
    // minimum. Proportion: height beyond the content minimum (992px) is
    // distributed in proportion to the same weights, so the stack keeps
    // its relative proportions when the window grows past it.
    const auto b = getLocalBounds();
    const int gap = UiTheme::s3;
    const int n = SpectralStretchEditor::numSections;
    const int contentMin = SpectralStretchEditor::getContentMinHeight();

    int totalWeight = 0;
    for (int i = 0; i < n; ++i)
        totalWeight += SpectralStretchEditor::sectionWeights[i];

    // Defensive: lay out at the content minimum even if we were ever sized
    // below it — the Viewport scrolls the overflow instead of clipping.
    const int total = std::max (b.getHeight(), contentMin);
    const int span = std::max (0, total - (n - 1) * gap);

    int y = b.getY();
    int used = 0;
    for (int i = 0; i < n; ++i)
    {
        const int min = SpectralStretchEditor::sectionWeights[i];
        int h = std::max (min,
                          (int) std::round ((double) span * (double) min
                                            / (double) totalWeight));
        if (i == n - 1)
            // Absorb the rounding remainder so the stack fills the column
            // exactly — otherwise the last section (and its 1px border)
            // could overshoot by a couple of px and get clipped.
            h = std::max (min, span - used);
        editor.getSection (i).setBounds (b.getX(), y, b.getWidth(), h);
        y += h + gap;
        used += h;
    }
}
