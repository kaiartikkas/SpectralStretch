#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "UiLookAndFeel.h"

#include <vector>

// UiHelpOverlay — the help-mode highlight layer (task 34).
//
// A mouse-transparent child of the editor that sits above the dial zone and
// paints a 2 px accent ring around every bound parameter cell while help mode
// is on. It only draws inside the group cards (the editor clips each ring to
// its card), so the cards never look clipped. Hidden when the mode is off.
class UiHelpOverlay : public juce::Component
{
public:
    UiHelpOverlay();

    void paint (juce::Graphics&) override;

    void setHighlights (std::vector<juce::Rectangle<int>> ringsInEditorSpace);
    void setActive (bool shouldBeActive);
    bool isActive() const noexcept { return active; }

private:
    std::vector<juce::Rectangle<int>> rings;
    bool active = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiHelpOverlay)
};

// UiHelpPanel — the small nearby help dialog (task 34).
//
// A non-interactive card with the parameter's group-relative name and the
// musician-friendly text from UiHelpText. The editor positions it beside the
// hovered control (never over it) and makes it visible only while the pointer
// is on a control in help mode. Stable IDs: "helpDialog", "helpDialogTitle",
// "helpDialogText".
class UiHelpPanel : public juce::Component
{
public:
    UiHelpPanel();

    void paint (juce::Graphics&) override;
    void resized() override;

    void showFor (const juce::String& parameterID,
                  const juce::String& title,
                  const juce::String& helpText,
                  juce::Rectangle<int> boundsInEditor);
    void hidePanel();

    const juce::String& getParameterID() const noexcept { return parameterID; }
    const juce::String& getHelpText() const noexcept { return helpText; }
    juce::String getDisplayedText() const { return textLabel.getText(); }

private:
    juce::Label titleLabel;
    juce::Label textLabel;
    juce::String parameterID;
    juce::String helpText;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiHelpPanel)
};
