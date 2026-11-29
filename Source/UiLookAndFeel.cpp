#include "UiLookAndFeel.h"

UiLookAndFeel::UiLookAndFeel()
{
    setColourScheme (juce::LookAndFeel_V4::getDarkColourScheme());

    setColour (juce::Slider::backgroundColourId, UiTheme::panel);
    setColour (juce::Slider::rotarySliderOutlineColourId, UiTheme::line);
    setColour (juce::Slider::rotarySliderFillColourId, UiTheme::accent);
    setColour (juce::Slider::thumbColourId, UiTheme::text);
    setColour (juce::Slider::textBoxTextColourId, UiTheme::text);
    setColour (juce::Slider::textBoxBackgroundColourId, UiTheme::panel);
    setColour (juce::Slider::textBoxOutlineColourId, UiTheme::line);

    setColour (juce::Label::textColourId, UiTheme::text);
    setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);

    setColour (juce::ComboBox::backgroundColourId, UiTheme::panel);
    setColour (juce::ComboBox::textColourId, UiTheme::text);
    setColour (juce::ComboBox::outlineColourId, UiTheme::line);
    setColour (juce::ComboBox::arrowColourId, UiTheme::muted);
    setColour (juce::ComboBox::focusedOutlineColourId, UiTheme::accent);
    setColour (juce::ComboBox::buttonColourId, UiTheme::panel);

    setColour (juce::PopupMenu::backgroundColourId, UiTheme::panel);
    setColour (juce::PopupMenu::textColourId, UiTheme::text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, UiTheme::accent);
    setColour (juce::PopupMenu::highlightedTextColourId, UiTheme::bg);

    setColour (juce::ToggleButton::textColourId, UiTheme::text);
    setColour (juce::ToggleButton::tickColourId, UiTheme::accent);
    setColour (juce::ToggleButton::tickDisabledColourId, UiTheme::muted);
}

void UiLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                      float sliderPos, float rotaryStartAngle,
                                      float rotaryEndAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
    const float diameter = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const auto disc = juce::Rectangle<float> (0.0f, 0.0f, diameter, diameter)
                          .withCentre (bounds.getCentre());

    const float radius = diameter * 0.5f;
    const float rim    = juce::jmax (1.0f, diameter * 0.035f);
    const float inner  = radius - rim;
    const float angle  = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

    // (task 19) Each slider carries its own accent: magenta for the normal
    // tiers, white for the small/niche dials. The hero (Speed) also carries
    // a highlighted outer ring set by the editor as a component property.
    const auto accent = slider.findColour (juce::Slider::rotarySliderFillColourId);
    const bool heroRing = (bool) slider.getProperties().getWithDefault ("heroRing", false);

    // Flat dark disc with a sharp 1px-equivalent rim.
    g.setColour (UiTheme::panel);
    g.fillEllipse (disc);
    g.setColour (UiTheme::line);
    g.drawEllipse (disc.reduced (rim * 0.5f), rim);

    if (heroRing)
    {
        g.setColour (accent.withAlpha (0.85f));
        g.drawEllipse (disc.reduced (rim * 1.6f), juce::jmax (1.5f, rim * 1.1f));
    }

    // Accent value arc from the start angle to the current value.
    if (inner > 2.0f)
    {
        juce::Path arc;
        arc.addCentredArc (disc.getCentreX(), disc.getCentreY(), inner, inner,
                           0.0f, rotaryStartAngle, angle, true);
        g.setColour (accent);
        g.strokePath (arc, juce::PathStrokeType (juce::jmax (2.0f, diameter * 0.07f),
                                                 juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));
    }

    // Pointer from the centre to the rim.
    const float pointerLength = inner * 0.72f;
    const juce::Point<float> tip (disc.getCentreX() + pointerLength * std::sin (angle),
                                  disc.getCentreY() - pointerLength * std::cos (angle));
    g.setColour (accent);
    g.drawLine (juce::Line<float> (disc.getCentre(), tip), juce::jmax (1.5f, diameter * 0.03f));
}

void UiLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool,
                                  int, int, int, int, juce::ComboBox&)
{
    const auto r = juce::Rectangle<int> (0, 0, width, height);
    g.setColour (UiTheme::panel);
    g.fillRect (r);
    g.setColour (UiTheme::line);
    g.drawRect (r, 1);

    // Small downward triangle on the right.
    const float cx = (float) width - 12.0f;
    const float cy = (float) height * 0.5f;
    juce::Path arrow;
    arrow.addTriangle (cx - 4.0f, cy - 2.0f, cx + 4.0f, cy - 2.0f, cx, cy + 3.0f);
    g.setColour (UiTheme::muted);
    g.fillPath (arrow);
}

void UiLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (4, 1, box.getWidth() - 20, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

void UiLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& button,
                                       bool highlighted, bool down)
{
    auto r = button.getLocalBounds().toFloat();
    const float boxSize = juce::jmin (r.getHeight() - 4.0f, 22.0f);
    auto box = juce::Rectangle<float> (0.0f, 0.0f, boxSize, boxSize)
                   .withCentre ({ r.getCentreX(), r.getCentreY() });

    g.setColour (button.getToggleState() ? UiTheme::accent : UiTheme::panel);
    g.fillRect (box);
    g.setColour (highlighted || down ? UiTheme::accent : UiTheme::line);
    g.drawRect (box, 1.0f);

    if (button.getButtonText().isNotEmpty())
    {
        g.setColour (UiTheme::text);
        g.setFont (juce::Font (juce::FontOptions (11.0f)));
        g.drawText (button.getButtonText(),
                    r.withTrimmedLeft (boxSize + 6.0f).reduced (2.0f, 0.0f),
                    juce::Justification::centredLeft, true);
    }
}

juce::Font UiLookAndFeel::getLabelFont (juce::Label&)
{
    return juce::Font (juce::FontOptions (11.0f));
}

juce::Font UiLookAndFeel::getComboBoxFont (juce::ComboBox&)
{
    return juce::Font (juce::FontOptions (11.0f));
}
