#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// UiSpectrograph — the narrow RIGHT strip placeholder (task 18).
//
// The real colour spectrograph + display tilt arrives in task 19; this
// component fixes the geometry and the stable component ID now. It draws
// a flat panel, a 1px border and an ASCII caption, so it is also a valid
// non-blank child in the headless snapshot harness.
class UiSpectrograph : public juce::Component
{
public:
    UiSpectrograph();

    void paint (juce::Graphics&) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiSpectrograph)
};
