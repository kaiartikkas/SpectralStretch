#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "UiControlSpec.h"
#include "UiLookAndFeel.h"
#include "UiSpectrograph.h"
#include "UiWaveform.h"

class SpectralStretchAudioProcessor;

// SpectralStretchEditor — fresh horizontal editor (task 18, task 19, task 20).
//
// Layout (task 20): a left control region and a narrow RIGHT spectrograph
// strip (15 % of the width, ~97 % of the height). The left region is a
// header (name + Enabled + live engine status), a tall whole-buffer
// waveform (22 % of the editor height), then a prominent HERO BLOCK (the
// four heroes Speed / Refractor / Cutoff / Blur in one row, with the four
// Engine / Pluck combos stacked on its right) and a compact 10-column grid
// of the remaining controls. Every APVTS parameter has exactly one bound
// control; each control's component ID is its parameter ID. The
// spectrograph/waveform carry the stable IDs "spectrograph"/"waveform".
//
// Tiers: hero / large / medium / small. At the 1120x640 default the dials
// are 128 / 92 / 72 / 56 px; at the 800x450 minimum 96 / 68 / 56 / 44 px,
// so the hierarchy stays obvious in a small window. All dials are
// circular. Normal accents are magenta; the small tier is white; heroes
// are a white disc with a black marker and a magenta arc starting at the
// meaningful floor (task 20). Headless-safe: nothing here creates a
// ComponentPeer.
class SpectralStretchEditor : public juce::AudioProcessorEditor,
                             private juce::Timer
{
public:
    explicit SpectralStretchEditor (SpectralStretchAudioProcessor&);
    ~SpectralStretchEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    using Tier = UiControlSpec::Tier;

    struct Cell
    {
        juce::String id;                      // parameter ID (label relabelling)
        juce::Component* control = nullptr;   // slider / combo / toggle (owned by the editor)
        juce::Label* name = nullptr;          // owned by nameLabels
        juce::Label* value = nullptr;         // owned by valueLabels (sliders only)
        Tier tier = Tier::medium;
    };

    void buildLayout();
    Cell buildControl (const juce::String& paramID);
    void layoutCell (Cell&, juce::Rectangle<int>);
    int cellHeightFor (const Cell&) const;
    int rowHeightFor (const std::vector<Cell>&) const;
    void updateReadouts();
    void timerCallback() override;

    int knobSizeFor (Tier) const;   // tier diameter at the current knobScale

    SpectralStretchAudioProcessor& processor;
    UiLookAndFeel lookAndFeel;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::ToggleButton* enabledToggle = nullptr;   // owned by toggles

    UiWaveform waveform;
    UiSpectrograph spectrograph;

    std::vector<Cell> heroRow;      // speed, refractor, cutoff, blurAmount
    std::vector<Cell> gridRow1;     // large + medium
    std::vector<Cell> gridRow2;     // clone + comb + pluck + blur smalls, seed
    std::vector<Cell> comboColumn;  // bank / fft / interpolation / pluck curve

    juce::OwnedArray<juce::Label> nameLabels;
    juce::OwnedArray<juce::Label> valueLabels;
    juce::OwnedArray<juce::Slider> sliders;
    juce::OwnedArray<juce::ComboBox> combos;
    juce::OwnedArray<juce::ToggleButton> toggles;
    std::vector<std::pair<juce::String, juce::Label*>> valueBindings;

    // Declared after the controls so they are destroyed first.
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> sliderAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> comboAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonAttachments;

    juce::Rectangle<int> controlsArea;
    juce::Rectangle<int> heroBlockBounds;   // painted panel behind the hero row
    int columnWidth = 0;
    float knobScale = 1.0f;   // 0 = the 800x450 tier sizes, 1 = the 1120x640 sizes

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralStretchEditor)
};
