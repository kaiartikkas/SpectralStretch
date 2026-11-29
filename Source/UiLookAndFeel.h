#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// UiLookAndFeel — the fresh SpectralStretch UI theme (task 18, task 19, task 20).
//
// Dark, flat, CIRCULAR rotary knobs, sharp (radius 0) combo boxes and
// toggles. All visible text is ASCII; the labels themselves live in
// UiEditor. Task 19: the normal accent is MAGENTA; the small/niche dials
// use a WHITE accent instead. Task 20: the four heroes are a WHITE disc
// with a BLACK marker and a magenta arc (no ring); the arc starts at the
// meaningful floor (`arcFrom`) and Seed draws no arc (`noArc`). There is
// no green in the theme.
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

// How a rotary is drawn, derived from the display properties the editor sets on
// the slider. Exposed so gui_tests can gate the style without pixel comparison.
namespace UiKnob
{
    juce::Colour arcColour (const juce::Slider&);      // arc + (non-hero) marker
    juce::Colour discColour (const juce::Slider&);     // white for heroes, dark otherwise
    juce::Colour markerColour (const juce::Slider&);   // black on heroes, accent otherwise
    float arcFrom (const juce::Slider&);               // meaningful floor, 0..1
    bool drawsArc (const juce::Slider&);               // false for Seed (`noArc`)
    bool hasVisibleArc (juce::Slider&);                // a non-empty arc at the current value
}

class UiLookAndFeel : public juce::LookAndFeel_V4
{
public:
    UiLookAndFeel();

    // Circular knob: flat disc, 1px rim, arc from the meaningful floor and a pointer.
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
