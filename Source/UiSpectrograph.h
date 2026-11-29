#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "SpectralEngine.h"

class SpectralStretchAudioProcessor;

// UiSpectrograph — the narrow right-strip colour spectrogram (task 22,
// reworked by task 24).
//
// Scrolling spectrogram: log-frequency vertical axis, time horizontal,
// colour = partial amplitude (dark -> magenta/heat). One trail column per
// 20 Hz tick (1 px per tick): a wider strip therefore shows MORE history.
//
// task 24 changes:
//   * the trail is sized to the display width (capped at kTrailMax = 2208 px,
//     the 57.5 % strip width of a 3840-wide window) and survives resizes:
//     reallocated with the existing history copied RIGHT-ALIGNED (cropped when
//     narrower, older columns appear when wider) and rows resampled.
//   * partials are drawn with sub-row (fractional-row) weighting so a line is
//     continuous, and the trail is upsampled to the plot with high-quality
//     (bilinear) filtering; the trail height is never below the plot height.
//   * the image is the MONO combination of the channels: per-row maximum of
//     the L and R partial energy (not channels.front()).
//   * partials use PartialInfo::renderFreq (task 23), falling back to `freq`,
//     so the Pitch control moves the displayed partial faithfully.
//
// Test seams (read-only display state; no audio involvement):
//   `advanceTrail()` is the tick the timer runs — the headless tests call it to
//   build a time history; `getTrailImage()`/`getTrailWidth()` expose the trail,
//   `rowForHz()` and `getLastDrawnRow()` the drawn mapping.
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

    // (task 24) One trail tick: pull the current engine view and push a column.
    // The 20 Hz timer calls exactly this; the headless tests call it directly.
    void advanceTrail();

    // (task 24) Trail state for the hard gates.
    static constexpr int kTrailMax = 2208;   // 57.5 % of a 3840-wide window
    int getTrailWidth() const noexcept  { return trailW; }
    int getTrailHeight() const noexcept { return trailH; }
    double getTrailSeconds() const noexcept { return (double) trailW / 20.0; }
    juce::Image& getTrailImage() noexcept { return trail; }

    // Log-frequency row mapping actually used to draw (trail coordinates,
    // 0 = top). Falls back to the 48 kHz axis before the first view.
    int rowForHz (double hz) const;
    int getLastDrawnRow (int channel, int partial) const;
    float getLastDrawnHz (int channel, int partial) const;
    int getLastPartialCount (int channel) const;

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

    // (task 24) What the last drawn column used (for the display gates).
    std::vector<std::vector<int>> lastRow;
    std::vector<std::vector<float>> lastHz;

    float displayTilt = 0.0f;
    juce::Rectangle<int> plotBounds;
    std::vector<float> rowEnergy;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiSpectrograph)
};
