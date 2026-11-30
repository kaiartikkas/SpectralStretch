#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "UiControlSpec.h"
#include "UiGroupCard.h"
#include "UiHelp.h"
#include "UiLookAndFeel.h"
#include "UiSpectrograph.h"
#include "UiWaveform.h"

class SpectralStretchAudioProcessor;

// SpectralStretchEditor — fresh horizontal editor (task 18, 19, 20, 21).
//
// Layout (task 21 final): the 800x450 editor is the approved baseline. It
// gives a FIXED 658x305 px dial zone (the nine group cards) anchored at the
// bottom-left. At every larger window the dial zone keeps exactly that pixel
// size and internal geometry; the extra width/height is absorbed by the two
// displays: the whole-buffer waveform directly above the dial zone and the
// narrow-right spectrograph, which keeps its full-height strip and starts
// exactly one 6 px gutter right of the zone. At 800x450 the waveform is 22 %
// of the editor height and the spectrograph 15 % of its width. The left
// region is a header (name + live engine status), the waveform, then NINE
// visible group cards:
//
//   MOTION   Speed (hero), Pitch
//   TONAL    Formant, Refractor (hero), Release, Pluck, Pluck Curve
//   TEXTURE  Residual, Phase Decorrelation
//   CLONE    Clone, Clone Shift, Clone Spread
//   COMB     Comb Sweep, Comb Notches, Comb Rate
//   BLUR     Blur (hero), Blur Width, Blur Tension
//   SPECTRAL Cutoff (hero), Weak/Strong, Spectral Tilt, Sine Limiter
//   ENGINE   Bank Size, FFT Size, Interpolation, Seed
//   OUTPUT   Enabled, Mix, Gain, Free Run
//
// The cards are stacked in columns (left -> right):
//   [MOTION, ENGINE, COMB] [TONAL, CLONE] [BLUR, OUTPUT] [SPECTRAL, TEXTURE]
// so each control sits inside exactly one labelled card. Every APVTS
// parameter has exactly one bound control; each control's component ID is its
// parameter ID. The spectrograph and waveform carry the stable IDs
// "spectrograph"/"waveform"; the fixed zone has ID "dial_zone".
//
// Tiers (task 31): hero / large / small only, with a FIXED pixel zone (task 21
// refinement): 96 / 62 / 48 px at every window size (small = hero / 2
// exactly; the former medium controls were promoted to large). Normal accents
// are magenta; the small tier is white; heroes are a white disc with a black
// marker and a magenta arc starting at the meaningful floor (task 20).
// Headless-safe: nothing here creates a ComponentPeer.
class SpectralStretchEditor : public juce::AudioProcessorEditor,
                             private juce::Timer
{
public:
    explicit SpectralStretchEditor (SpectralStretchAudioProcessor&);
    ~SpectralStretchEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // MouseListener overrides (task 34): the editor listens to its whole tree,
    // so these fire while the pointer is over any card, label, control or
    // display. They only do work in help mode.
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;

    // Help mode (task 34): a UI toggle only, never an APVTS parameter.
    bool isHelpMode() const noexcept { return helpMode; }
    void setHelpMode (bool shouldBeOn);

    // (task 35) Display tick architecture, exposed for the objective gates:
    // ONE editor timer at 60 Hz drives both displays. The expensive engine data
    // sampling (waveform snapshot / spectrum view) runs every third tick (20 Hz);
    // the other two ticks only repaint the cached views.
    static constexpr int kDisplayTickHz = 60;
    static constexpr int kDataTickHz = 20;
    int getDisplayTickHz() const noexcept          { return kDisplayTickHz; }
    int getDisplayTimerIntervalMs() const noexcept { return getTimerInterval(); }
    long long getDisplayTickCount() const noexcept { return displayTickCount; }
    long long getDataTickCount() const noexcept    { return dataTickCount; }

    // Test/driver hooks: the same paths the mouse handlers use.
    void showHelpFor (const juce::String& parameterID);
    void hideHelpDialog();
    bool isHelpHighlightActive() const { return helpOverlay.isActive(); }
    bool isControlHelpHighlighted (const juce::String& parameterID) const;

    // (task 47) The string actually painted in a slider parameter's value label.
    // paint() refreshes the readouts, so this is correct even in a headless paint
    // with no display-timer tick (the snapshot/README path).
    juce::String getValueReadout (const juce::String& parameterID) const;

    // (task 47 follow-up) Status + value readouts, including the engine-locking
    // FFT/HOP/LATENCY line. The snapshot harness calls this after prepareToPlay and
    // before rendering; paint() stays parameter-only, so it never takes engineLock.
    void refreshReadouts();

private:
    using Tier = UiControlSpec::Tier;

    struct Cell
    {
        juce::String id;                      // parameter ID (label relabelling)
        juce::Component* control = nullptr;   // slider / combo / toggle (owned by the editor)
        juce::Label* name = nullptr;          // owned by nameLabels
        juce::Label* value = nullptr;         // owned by valueLabels (sliders only)
        Tier tier = Tier::small;
    };

    // One control column inside a group card (cells stacked vertically).
    using CellColumn = std::vector<Cell>;

    struct Group
    {
        UiGroupCard* card = nullptr;          // owned by groupCards
        std::vector<CellColumn> columns;      // left -> right
    };

    void buildLayout();
    void layoutDialZone();   // (task 41) fixed 658x305 layout, computed once
    bool dialLayoutValid = false;
    Cell buildControl (const juce::String& paramID, juce::Component& parent);
    void layoutCell (Cell&, juce::Rectangle<int>);
    void layoutGroup (Group&, juce::Rectangle<int> cardBounds);

    int nameHeight() const;
    int valueHeight() const;
    int headerHeight() const;
    int comboTallHeight() const;
    int cellHeightFor (const Cell&) const;
    int cellWidthFor (const Cell&) const;
    int columnWidth (const CellColumn&) const;
    int columnMinWidth (const CellColumn&) const;
    int columnContentHeight (const CellColumn&) const;
    int groupContentWidth (const Group&) const;
    int groupContentHeight (const Group&) const;
    int groupCardHeight (const Group&) const;

    // (task 47) Split so paint() can refresh the parameter value labels without
    // taking the engine lock; the header status line stays on the 20 Hz data phase.
    void updateValueReadouts();
    void updateStatusReadout();
    void updateReadouts();
    void timerCallback() override;

    // Help-mode helpers (task 34).
    juce::Rectangle<int> cellBoundsInEditor (const Cell&) const;
    const Cell* findCellAt (juce::Point<int> positionInEditor) const;
    juce::Rectangle<int> helpDialogBounds (juce::Rectangle<int> hoveredCell) const;
    void refreshHelpHighlights();
    void setHelpTooltipsSuppressed (bool suppressed);

    int knobSizeFor (Tier) const;   // tier diameter at the current knobScale

    SpectralStretchAudioProcessor& processor;
    UiLookAndFeel lookAndFeel;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::ToggleButton helpButton;   // header "HELP" toggle (ID "helpMode")

    juce::Component dialZone;        // fixed 800x450 dial region (ID "dial_zone")
    UiWaveform waveform;
    UiSpectrograph spectrograph;

    UiHelpOverlay helpOverlay;       // highlight rings (ID "helpOverlay")
    UiHelpPanel helpDialog;          // nearby dialog (ID "helpDialog")
    bool helpMode = false;

    std::vector<Group> groups;      // in column order: motion, texture, comb, tonal, ...
    juce::OwnedArray<UiGroupCard> groupCards;

    juce::OwnedArray<juce::Label> nameLabels;
    juce::OwnedArray<juce::Label> valueLabels;
    juce::OwnedArray<juce::Slider> sliders;
    juce::OwnedArray<juce::ComboBox> combos;
    juce::OwnedArray<juce::ToggleButton> toggles;

    // (task 47) Cache the last painted text so a 60 Hz/repaint-time refresh does
    // not rebuild or reset ~40 label strings.
    struct ValueBinding
    {
        juce::String id;
        juce::Label* label = nullptr;
        juce::String lastText;
    };
    std::vector<ValueBinding> valueBindings;
    juce::String lastStatusText;

    // Declared after the controls so they are destroyed first.
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> sliderAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> comboAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonAttachments;

    juce::Rectangle<int> controlsArea;
    float knobScale = 1.0f;   // 0 = the 800x450 tier sizes, 1 = the 1120x640 sizes
    bool compactNames = false;

    // (task 35) 60 Hz display tick, data sampling every third tick (20 Hz).
    long long displayTickCount = 0;
    long long dataTickCount = 0;
    int dataPhase = 2;        // first tick samples immediately

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralStretchEditor)
};
