#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "SpectralEngine.h"

class SpectralStretchAudioProcessor;

// UiWaveform — whole-buffer input history (task 18).
//
// Draws the ENTIRE input history snapshot returned by the processor
// (no zoom controls, no viewport, no horizontal scroll state): the x
// axis always maps the whole copied buffer to the component width.
// Input is the default; the wet overlay/follow is task 20.
//
// Threading: a 20 Hz Timer on the message thread calls the processor's
// lock-serialised getEngineSpectrumView(); paint() reads only the stored
// copy. The engine/audio path is never touched.
class UiWaveform : public juce::Component,
                   private juce::Timer
{
public:
    explicit UiWaveform (SpectralStretchAudioProcessor& p);

    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;

    SpectralStretchAudioProcessor& proc;
    ss::SpectrumView view;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiWaveform)
};
