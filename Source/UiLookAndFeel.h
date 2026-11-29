#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// UiLookAndFeel — the fresh SpectralStretch UI theme (task 18, task 19).
//
// Dark, flat, CIRCULAR rotary knobs, sharp (radius 0) combo boxes and
// toggles. All visible text is ASCII; the labels themselves live in
// UiEditor. Task 19: the normal accent is MAGENTA; the small/niche dials
// use a WHITE accent instead. There is no green in the theme.
namespace UiTheme
{
    const juce::Colour bg          (0xff1b1b1e);   // editor background
    const juce::Colour panel       (0xff242428);   // control fill
    const juce::Colour line        (0xff3c3c44);   // borders / tracks
    const juce::Colour text        (0xffe7e7ea);   // labels / values
    const juce::Colour muted       (0xff8b8b94);   // captions / units
    const juce::Colour accent      (0xffe23bd0);   // magenta: normal knobs / arcs / playhead
    const juce::Colour accentWhite (0xffffffff);   // white: small/niche dials only
}

class UiLookAndFeel : public juce::LookAndFeel_V4
{
public:
    UiLookAndFeel();

    // Large circular knob: flat disc, 1px rim, accent value arc and pointer.
    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPosProportional, float rotaryStartAngle,
                           float rotaryEndAngle, juce::Slider&) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH,
                       juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    void drawToggleButton (juce::Graphics&, juce::ToggleButton&,
                           bool shouldDrawButtonAsHighlighted,
                           bool shouldDrawButtonAsDown) override;

    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiLookAndFeel)
};
