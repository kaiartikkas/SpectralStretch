#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "UiLookAndFeel.h"
#include "UiSpectrograph.h"
#include "UiWaveform.h"

class SpectralStretchAudioProcessor;

// SpectralStretchEditor — fresh horizontal editor (task 18).
//
// Layout: a left control region (~85 %) and a narrow RIGHT spectrograph
// strip (~15 % of the width, >= 90 % of the height). The left region is
// a header (name + engine status), the whole-buffer waveform, then a
// 7-column control grid. Every APVTS parameter has exactly one bound
// control; each control's component ID is its parameter ID. The
// spectrograph/waveform carry the stable IDs "spectrograph"/"waveform".
//
// Sizes: default 1280x720, minimum 960x540, resizable. Headless-safe:
// nothing here creates a ComponentPeer.
class SpectralStretchEditor : public juce::AudioProcessorEditor,
                             private juce::Timer
{
public:
    explicit SpectralStretchEditor (SpectralStretchAudioProcessor&);
    ~SpectralStretchEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct GroupSpec
    {
        juce::String title;
        juce::StringArray ids;
    };

    struct Cell
    {
        juce::Component* control = nullptr;   // slider / combo / toggle (owned by the editor)
        juce::Label* name = nullptr;          // owned by nameLabels
        juce::Label* value = nullptr;         // owned by valueLabels (sliders only)
    };

    struct Item
    {
        bool header = false;
        juce::Label* headerLabel = nullptr;
        Cell cell;
    };

    void buildLayout();
    Cell buildControl (const juce::String& paramID);
    void layoutCell (Cell&, juce::Rectangle<int>);
    void updateReadouts();
    void timerCallback() override;

    static juce::String shortName (const juce::String& paramID);

    SpectralStretchAudioProcessor& processor;
    UiLookAndFeel lookAndFeel;

    juce::Label titleLabel;
    juce::Label statusLabel;

    UiWaveform waveform;
    UiSpectrograph spectrograph;

    std::vector<std::vector<Item>> columns;          // 7 columns, visual order
    juce::OwnedArray<juce::Label> nameLabels;
    juce::OwnedArray<juce::Label> valueLabels;
    juce::OwnedArray<juce::Label> headerLabels;
    juce::OwnedArray<juce::Slider> sliders;
    juce::OwnedArray<juce::ComboBox> combos;
    juce::OwnedArray<juce::ToggleButton> toggles;
    std::vector<std::pair<juce::String, juce::Label*>> valueBindings;

    // Declared after the controls so they are destroyed first.
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> sliderAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> comboAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonAttachments;

    juce::Rectangle<int> controlsArea;
    int columnWidth = 0;
    int cellHeight = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralStretchEditor)
};
