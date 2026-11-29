#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "SpectralEngine.h"

class SpectralStretchAudioProcessor;

// UiSpectrograph — the narrow right-strip colour spectrogram (task 22).
//
// Scrolling spectrogram: log-frequency vertical axis, time horizontal,
// colour = partial amplitude (dark -> magenta/heat). A rolling image trail
// is fed from the engine's read-only SpectrumView at the 20 Hz UI timer; paint
// always refreshes the newest column so the headless GUI tests see the current
// partials without running timers.
//
// The small TILT control is DISPLAY-ONLY (dB/oct, default 0, range +/-12): it
// changes the frequency-dependent display gain and the palette mapping, never
// the audio `spectralTilt` parameter.
class UiSpectrograph : public juce::Component,
                       private juce::Timer
{
public:
    explicit UiSpectrograph (SpectralStretchAudioProcessor& p);
    ~UiSpectrograph() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // Display-only tilt in dB/oct (never writes an audio parameter).
    float getDisplayTilt() const noexcept { return displayTilt; }
    juce::Rectangle<int> getPlotBounds() const noexcept { return plotBounds; }

private:
    void timerCallback() override;

    juce::Rectangle<int> calculatePlotBounds() const;
    void ensureTrail();
    void fillTrail (const ss::SpectrumView& view);
    void scrollAndPush (const ss::SpectrumView& view);
    void drawColumn (juce::Graphics&, int x, int width, int height,
                     const ss::SpectrumView& view);
    void updateTiltLabel();
    void nudgeTilt (float delta);

    SpectralStretchAudioProcessor& proc;

    juce::TextButton tiltDown, tiltUp;
    juce::Label tiltLabel;

    juce::Image trail;
    int trailW = 0, trailH = 0;
    bool trailValid = false;
    bool trailDirty = false;
    ss::SpectrumView lastView;

    float displayTilt = 0.0f;
    juce::Rectangle<int> plotBounds;
    std::vector<float> rowEnergy;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiSpectrograph)
};
