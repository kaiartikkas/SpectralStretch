#include "UiHelp.h"

//======================================================================
UiHelpOverlay::UiHelpOverlay()
{
    setComponentID ("helpOverlay");
    setOpaque (false);
    setInterceptsMouseClicks (false, false);
    setVisible (false);
}

void UiHelpOverlay::setHighlights (std::vector<juce::Rectangle<int>> ringsInEditorSpace)
{
    rings = std::move (ringsInEditorSpace);
    repaint();
}

void UiHelpOverlay::setActive (bool shouldBeActive)
{
    active = shouldBeActive;
    setVisible (active);
    repaint();
}

void UiHelpOverlay::paint (juce::Graphics& g)
{
    if (! active)
        return;

    // A clear but unobtrusive ring: 2 px of the normal magenta accent around
    // each control cell, already clipped to its group card by the editor.
    g.setColour (UiTheme::accent.withAlpha (0.9f));
    for (const auto& ring : rings)
        if (! ring.isEmpty())
            g.drawRoundedRectangle (ring.toFloat().reduced (0.75f), 3.0f, 1.5f);
}

//======================================================================
UiHelpPanel::UiHelpPanel()
{
    setComponentID ("helpDialog");
    setOpaque (false);
    setInterceptsMouseClicks (false, false);
    setVisible (false);

    titleLabel.setComponentID ("helpDialogTitle");
    titleLabel.setFont (juce::Font (juce::FontOptions (11.0f)).boldened());
    titleLabel.setColour (juce::Label::textColourId, UiTheme::accent);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    titleLabel.setInterceptsMouseClicks (false, false);
    addChildComponent (titleLabel);
    titleLabel.setVisible (false);

    textLabel.setComponentID ("helpDialogText");
    textLabel.setFont (juce::Font (juce::FontOptions (11.0f)));
    textLabel.setColour (juce::Label::textColourId, UiTheme::text);
    textLabel.setJustificationType (juce::Justification::topLeft);
    textLabel.setMinimumHorizontalScale (1.0f);
    textLabel.setInterceptsMouseClicks (false, false);
    addChildComponent (textLabel);
    textLabel.setVisible (false);
}

void UiHelpPanel::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour (UiTheme::panel.withAlpha (0.98f));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (UiTheme::accent);
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
}

void UiHelpPanel::resized()
{
    auto area = getLocalBounds().reduced (8, 5);
    titleLabel.setBounds (area.removeFromTop (14));
    area.removeFromTop (2);
    textLabel.setBounds (area);
}

void UiHelpPanel::showFor (const juce::String& newParameterID,
                           const juce::String& title,
                           const juce::String& newHelpText,
                           juce::Rectangle<int> boundsInEditor)
{
    parameterID = newParameterID;
    helpText = newHelpText;
    titleLabel.setText (title, juce::dontSendNotification);
    textLabel.setText (helpText, juce::dontSendNotification);
    setBounds (boundsInEditor);
    titleLabel.setVisible (true);
    textLabel.setVisible (true);
    setVisible (true);
    toFront (false);
    repaint();
}

void UiHelpPanel::hidePanel()
{
    parameterID.clear();
    helpText.clear();
    setVisible (false);
    titleLabel.setVisible (false);
    textLabel.setVisible (false);
}
