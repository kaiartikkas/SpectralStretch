#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "UiTheme.h"
#include "UiControls.h"

class SpectralStretchAudioProcessor;

// The editor skeleton — tasks/14-editor-skeleton-layout.md.
//
// Implements the spec §2 layout anatomy (tasks/12-ui-overview.md): ONE
// vertical column of eight full-width sections, top -> bottom:
//
//   [0] HEADER            plugin name + `enabled` switch + status readout
//   [1] SPECTRUM slot     full-width placeholder, reserved for task 17
//   [2] PLAYHEAD slot     full-width placeholder, reserved for task 18
//   [3] TIME & PITCH      UiSectionPanel shell (controls: task 15)
//   [4] PARTIALS          UiSectionPanel shell (controls: task 15)
//   [5] RESIDUAL          UiSectionPanel shell (controls: task 16)
//   [6] ENVELOPE & SHAPE  UiSectionPanel shell (controls: task 16)
//   [7] OUTPUT            UiSectionPanel shell (controls: task 16)
//
// Every drawn primitive goes through UiTheme (drawSharpBox / drawText /
// the six tokens) — the §1 "sharp, no blobs" rule, audited by grep.
// Sizing: preferred 560x760, minimum 420x560, resizable on both axes
// (setResizable + setResizeLimits, host window owns the drag).
namespace UiEditor
{
    //==========================================================================
    /** Full-width placeholder slot for the SPECTRUM (task 17) and PLAYHEAD
        (task 18) displays — spec §2: 1px `line` border, `panel` fill, a
        muted caption, a reserved min-height. Tasks 17/18 slot their
        component in via install(); the editor already owns this component
        in the column, so no re-layout is needed when they arrive. */
    class PlaceholderSlot : public juce::Component
    {
    public:
        PlaceholderSlot (const juce::String& slotCaption, int minHeightPx);

        int getMinHeight() const                 { return minHeight; }
        const juce::String& getCaption() const   { return caption; }
        juce::Component* getInstalled() const    { return installed; }

        /** Task 17/18 slot-in API: adds `c` filling the whole slot and
            hides the placeholder caption (`c` is owned by the slot and
            is kept filling it on every resize). */
        void install (juce::Component& c);

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        juce::String caption;
        int minHeight = 120;
        juce::Component* installed = nullptr;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PlaceholderSlot)
    };

    //==========================================================================
    /** HEADER status readout — spec §2: "FFT 2048 · hop 64 · 512 partials
        · 22.7 ms". Pulled from the processor's read-only status getters
        (task 14, PluginProcessor.h); repaints when the fftSize or bankSize
        parameter changes (the fftSize swap re-prepares the engine on the
        message thread, which the readout then reflects). */
    class StatusReadout : public juce::Component,
                          private juce::AudioProcessorValueTreeState::Listener
    {
    public:
        StatusReadout (SpectralStretchAudioProcessor& p, juce::AudioProcessorValueTreeState& a);
        ~StatusReadout() override;

        juce::String buildText() const;

        void paint (juce::Graphics&) override;

    private:
        void parameterChanged (const juce::String&, float) override;

        SpectralStretchAudioProcessor& proc;
        juce::AudioProcessorValueTreeState* apvts = nullptr;
        juce::StringArray watchedIds;   // this APVTS build has per-ID listeners only

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StatusReadout)
    };

    //==========================================================================
    /** The HEADER row — spec §2: a muted "ENABLED" caption, the
        `UiSwitch` bound to `enabled` (the one control wired in task 14),
        and the status readout right-aligned. Placed as the single row of
        the HEADER UiSectionPanel (whose title is the plugin name). */
    class HeaderRow : public juce::Component
    {
    public:
        explicit HeaderRow (SpectralStretchAudioProcessor& p);

        UiControls::UiSwitch& getSwitch()        { return enabledSwitch; }
        StatusReadout& getStatus()               { return status; }

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        UiControls::UiSwitch enabledSwitch;   // bound to "enabled"
        StatusReadout status;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HeaderRow)
    };
}

/** The custom editor — replaces `juce::GenericAudioProcessorEditor`
    (task 14): the spec §2 vertical section stack, sized 560x760
    preferred / 420x560 minimum, resizable on both axes, DPI-safe
    (pure integer layout; JUCE 8 scales the component tree). */
class SpectralStretchEditor : public juce::AudioProcessorEditor
{
public:
    // §2 sizes (the R1 audit anchor).
    static constexpr int preferredWidth  = 560;
    static constexpr int preferredHeight = 760;
    static constexpr int minimumWidth    = 420;
    static constexpr int minimumHeight   = 560;

    /** §2 preferred size, 560x760 at 1.0 scale. */
    static juce::Rectangle<int> getPreferredBoundsSize()
    {
        return { 0, 0, preferredWidth, preferredHeight };
    }

    /** §2 minimum size, 420x560 (enforced via setResizeLimits). */
    static juce::Rectangle<int> getMinimumBoundsSize()
    {
        return { 0, 0, minimumWidth, minimumHeight };
    }

    explicit SpectralStretchEditor (SpectralStretchAudioProcessor&);
    ~SpectralStretchEditor() override = default;

    void paint (juce::Graphics&) override;
    void resized() override;

    // The §2 stack, top -> bottom (the R6 audit anchor: one vertical
    // column, in this exact order — see the constructor's add chain).
    //   0 HEADER · 1 SPECTRUM slot · 2 PLAYHEAD slot · 3 TIME & PITCH
    //   4 PARTIALS · 5 RESIDUAL · 6 ENVELOPE & SHAPE · 7 OUTPUT
    static constexpr int numSections = 8;
    juce::Component& getSection (int index);

    // The slots tasks 17/18 fill (full-width, reserved min-heights).
    UiEditor::PlaceholderSlot& getSpectrumSlot()  { return spectrumSlot; }
    UiEditor::PlaceholderSlot& getPlayheadSlot()  { return playheadSlot; }

    // Proportional layout weights = the per-section min-heights in §2
    // order (sum 644 = preferred height minus outer margin and gaps).
    static const int sectionWeights[numSections];

private:
    SpectralStretchAudioProcessor& proc;

    // One component per §2 row. Members are listed top -> bottom in the
    // same order the constructor adds them to the editor (that add chain
    // is the conformance audit for the section order).
    UiControls::UiSectionPanel     headerPanel;
    UiEditor::HeaderRow            headerRow;      // the HEADER panel's single row
    UiEditor::PlaceholderSlot      spectrumSlot;   // task 17
    UiEditor::PlaceholderSlot      playheadSlot;   // task 18
    UiControls::UiSectionPanel     timePitchPanel;
    UiControls::UiSectionPanel     partialsPanel;
    UiControls::UiSectionPanel     residualPanel;
    UiControls::UiSectionPanel     envelopePanel;
    UiControls::UiSectionPanel     outputPanel;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralStretchEditor)
};
