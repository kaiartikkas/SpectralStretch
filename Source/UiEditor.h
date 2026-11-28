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
//   [1] SPECTRUM slot     full-width, holds the task 17 UiSpectrum display
//   [2] PLAYHEAD slot     full-width, holds the task 18 UiPlayhead strip
//   [3] TIME & PITCH      task 15: two UiEditor::ControlRow rows (knobs + segmented)
//   [4] PARTIALS          task 15: three UiEditor::ControlRow rows
//   [5] RESIDUAL          task 16: one UiEditor::ControlRow row (switch + meter)
//   [6] ENVELOPE & SHAPE  task 16: three UiEditor::ControlRow rows (meter/switch + knobs)
//   [7] OUTPUT            task 16: one UiEditor::ControlRow row (knobs)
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

    //==========================================================================
    /** One §2 control row for a filled section panel (task 15): an ordered
        run of inline labels and bound controls, left -> right, s2 apart.
        Labels are drawn by the row (§1.2 control labels: 11px, `text`);
        the controls are children laid out in the space the labels leave,
        sharing it by flex weight (each >= 16px). A control with a
        preferred height below the 32px row height is centred (the 18px
        UiSwitch). Ownership: the editor owns the row (member); the
        UiSectionPanel only displays it (addRow is non-owning); the row
        owns its controls (they are heap-allocated and handed in). */
    class ControlRow : public juce::Component
    {
    public:
        // Note: the deleted copy ctor (JUCE_DECLARE_NON_COPYABLE) suppresses
        // the implicit default ctor — it must be declared explicitly.
        ControlRow() = default;

        /** Adds an inline label (drawn by the row, before/after controls). */
        void addLabel (const juce::String& labelText);

        /** Adds a bound control (the row takes ownership of `c`). `flex` is
            its share of the width the labels leave; `preferredHeight` <
            row height centres it vertically. */
        void addControl (juce::Component& c, int flex = 1, int preferredHeight = 0);

        int getNumControls() const { return (int) controls.size(); }

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        struct Item
        {
            bool isLabel = false;
            juce::String text;
            juce::Component* control = nullptr;
            int flex = 1;
            int preferredHeight = 0;
        };

        juce::Array<Item> items;
        juce::OwnedArray<juce::Component> controls;   // owns the controls
        juce::Array<juce::Rectangle<int>> labelRects; // written in resized(), read in paint()

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ControlRow)
    };
}

/** The custom editor — replaces `juce::GenericAudioProcessorEditor`
    (task 14): the spec §2 vertical section stack, sized 560×760
    preferred / 420×560 minimum (spec §2, unchanged by task 19's fit
    pass — see the size note below), resizable on both axes, DPI-safe
    (logical px only; JUCE 8 scales the component tree). The stack is
    the content of a juce::Viewport (spec §2's own mechanism): below
    the content minimum the window scrolls, so controls are never
    clipped or overlapped and the top→bottom order is always preserved. */
class SpectralStretchEditor : public juce::AudioProcessorEditor
{
public:
    //==========================================================================
    /** The vertical §2 column — the Viewport's content (task 19). Holds the
        eight sections in stack order (its child order IS the §2 order).
        ALWAYS at least the column's content minimum tall (sum of the
        per-section minima + the seven s3 gaps = getContentMinHeight()),
        so every section stays at or above its §2 min-height: rows, knobs,
        meters and displays are never clipped and no two sections overlap,
        at any window size. When the column is taller than that minimum
        (the window has room), the extra height is distributed
        proportionally to SpectralStretchEditor::sectionWeights, so the
        stack keeps its order and proportions. This is spec §2's own
        mechanism: "give every section a min-height, and let a
        juce::Viewport/… keep the vertical stack intact". */
    class Column : public juce::Component
    {
    public:
        explicit Column (SpectralStretchEditor& ed)
            : editor (ed) {}

        void resized() override;

    private:
        SpectralStretchEditor& editor;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Column)
    };

    // §2 sizes (the R1 audit anchor) — preferred 560×760, min 420×560,
    // unchanged from task 14. Task 19's reconciliation (the "908 vs 644"
    // deferred by tasks 15/16): the eight sections' true content minima
    // sum to 908 (sectionWeights) and the seven s3 gaps add 84, so the
    // column's content minimum is 992px — more than the 760px preferred
    // height can show (760 − 2·s4 margins = 728px of viewport). Spec §2's
    // sanctioned resolution applies: the Column is the Viewport's
    // content, always ≥ 992px; where the window is shorter it SCROLLS
    // (spec §2: "let a juce::Viewport … keep the vertical stack intact"),
    // so no section is ever clipped, overlapped or below its minimum —
    // and the preferred size stays the spec's 560×760 (acceptance #3).
    // At 760px the last ~264px of the stack (the tail of RESIDUAL →
    // OUTPUT) sits below the fold; stretch the window to ≥ 1024px and
    // the whole stack is visible with no scrollbar.
    static constexpr int preferredWidth  = 560;
    static constexpr int preferredHeight = 760;
    static constexpr int minimumWidth    = 420;
    static constexpr int minimumHeight   = 560;

    /** The column's content minimum: the eight §2 min-heights
        (sectionWeights, sum 908) + the seven s3 inter-section gaps (84).
        Below it the Viewport scrolls; the sections never compress. */
    static int getContentMinHeight();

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

    // Per-section min-heights in §2 order, sum 908 (task 15/16 raised
    // the filled panels to their true minima). Two jobs (task 19):
    // the hard floor — no section is ever laid out below its weight
    // (Column::resized clamps to it) — and the proportional weight:
    // height beyond the 992px content minimum is distributed in
    // proportion to these weights.
    static const int sectionWeights[numSections];

private:
    SpectralStretchAudioProcessor& proc;

    // Task 19 — spec §2's fit mechanism: the §2 stack (the Column) is
    // the content of the Viewport; below the content minimum the window
    // scrolls. The sharp, in-palette LookAndFeel (UiTheme) gives the
    // Viewport's scrollbar its §1-compliant flat thumb — scoped to this
    // component tree, no global Desktop change.
    // (Viewport is declared last: members are destroyed in reverse order,
    // so the Viewport's destructor — which detaches its content from its
    // holder — always runs while the Column is still alive.)
    UiTheme::SharpLookAndFeel sharpLaf;
    Column column {*this};
    juce::Viewport viewport;

    // Task 19 — the 17-ID saved-state "state OK" check runs once on first
    // paint (message thread, read-only; see paint()).
    bool stateChecked = false;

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

    // Task 15 — the §2 rows that fill TIME & PITCH (rows 1-2) and PARTIALS
    // (rows 1-3). Owned here (the panels only display them); each row owns
    // its bound controls. Declared after the panels so they are destroyed
    // first (their children with them) — no panel outlives a row.
    UiEditor::ControlRow           timePitchRow1;   // Speed [knob]  Pitch [knob]
    UiEditor::ControlRow           timePitchRow2;   // Interpolation [segmented]  FFT [segmented]
    UiEditor::ControlRow           partialsRow1;    // Bank Size [segmented]
    UiEditor::ControlRow           partialsRow2;    // Refractor [knob]  Phase Dec [meter+switch]
    UiEditor::ControlRow           partialsRow3;    // Seed [stepper]

    // Task 16 — the §2 rows that fill RESIDUAL (row 1), ENVELOPE & SHAPE
    // (rows 1-3) and OUTPUT (row 1). Same ownership chain as task 15:
    // owned here, displayed by the panels, each row owning its controls.
    UiEditor::ControlRow           residualRow1;    // Residual [switch] [meter]
    UiEditor::ControlRow           envelopeRow1;    // Release [meter+switch]  Floor Gate [knob]
    UiEditor::ControlRow           envelopeRow2;    // Loudness Gate [knob]  Tilt [knob]
    UiEditor::ControlRow           envelopeRow3;    // Sine Limiter [knob]
    UiEditor::ControlRow           outputRow1;      // Mix [knob]  Gain [knob]

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralStretchEditor)
};
