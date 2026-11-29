#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <deque>
#include "SpectralEngine.h"

class SpectralStretchAudioProcessor;

// UiSpectrograph — the narrow right-strip colour spectrogram (task 22,
// reworked by tasks 24 and 28).
//
// Scrolling spectrogram: log-frequency vertical axis, time horizontal,
// colour = partial level in dB against a fixed full-scale reference
// (black at the -90 dB floor, magenta at mid level, white at 0 dB).
//
// task 28 changes:
//   * the trail keeps its PER-COLUMN display data (frequency + level of every
//     partial at that tick), so a display-parameter change re-renders the
//     existing history instead of refilling it from the newest frame;
//   * resizes are crisp: a width change copies columns 1:1 at nearest quality
//     and a height change re-renders the stored columns at the new row scale
//     (no bilinear blur);
//   * scroll speed (1x-4x, default 2x = two columns per 20 Hz tick) shortens
//     the visible history span; it is display-only;
//   * a display-only frequency bias (+/-24 st) moves the content AND the
//     log-frequency markers; the gain tilt moves neither (only brightness);
//   * band thickness follows an absolute bandwidth, so low partials are
//     fatter than high ones on the log axis;
//   * successive ticks are connected with a vertical segment, so a vibrato is
//     a continuous trace, not separated dots.
//
// Test seams (read-only display state; no audio involvement):
//   `advanceTrail()` is the tick the timer runs — the headless tests call it to
//   build a time history; `getTrailImage()`/`getTrailWidth()` expose the trail,
//   `rowForHz()` and `getLastDrawnRow()` the drawn mapping; `getMarkerRow()`
//   the log-frequency marker positions; `getDisplayTilt/Bias/ScrollSpeed()`
//   the display-only controls.
//
// The controls are DISPLAY-ONLY and never write an audio parameter.
class UiSpectrograph : public juce::Component,
                       private juce::Timer
{
public:
    explicit UiSpectrograph (SpectralStretchAudioProcessor& p);
    ~UiSpectrograph() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // Display-only controls (never write an audio parameter).
    float getDisplayTilt() const noexcept { return displayTilt; }      // dB/oct
    float getDisplayBias() const noexcept { return displayBias; }      // semitones
    int   getScrollSpeed() const noexcept { return scrollSpeed; }      // 1..4
    juce::Rectangle<int> getPlotBounds() const noexcept { return plotBounds; }

    // (task 24) One trail tick: pull the current engine view and push a column.
    // The 20 Hz timer calls exactly this; the headless tests call it directly.
    void advanceTrail();

    // (task 24/28) Trail state for the hard gates.
    static constexpr int kTrailMax = 2208;   // 57.5 % of a 3840-wide window
    int getTrailWidth() const noexcept  { return trailW; }
    int getTrailHeight() const noexcept { return trailH; }
    // Visible history span in seconds: trailW columns at 20 ticks/s, each tick
    // pushing `scrollSpeed` columns (default 2x => trailW/40 s).
    double getTrailSeconds() const noexcept
    {
        return (double) trailW / (20.0 * (double) juce::jmax (1, scrollSpeed));
    }
    juce::Image& getTrailImage() noexcept { return trail; }

    // Log-frequency row mapping actually used to draw (trail coordinates,
    // 0 = top). Applies the display frequency bias (the markers use it too).
    int rowForHz (double hz) const;

    // Marker rows for 100 Hz / 1 kHz / 10 kHz in PLOT coordinates (0 = top of
    // the plot); -1 when the marker is outside the displayed axis. These move
    // with the frequency bias and stay put under the gain tilt.
    int getMarkerRow (int index) const;   // 0 = 100 Hz, 1 = 1 kHz, 2 = 10 kHz

    int getLastDrawnRow (int channel, int partial) const;
    float getLastDrawnHz (int channel, int partial) const;
    int getLastPartialCount (int channel) const;

private:
    // One partial as displayed at one tick: PRE-tilt linear amplitude and the
    // true (measured/rendered) frequency. The display gain and the frequency
    // axis are applied when the column is rendered from this data.
    struct DisplayLine
    {
        float hz = 0.0f;
        float amp = 0.0f;
    };
    struct DisplayColumn
    {
        std::vector<DisplayLine> lines;   // sorted ascending by hz
    };

    void timerCallback() override;

    juce::Rectangle<int> calculatePlotBounds() const;
    void ensureTrail();
    DisplayColumn makeColumn (const ss::SpectrumView& view) const;
    void drawColumn (juce::Graphics&, int x, int width, int height,
                     const DisplayColumn& column, const DisplayColumn* previous);
    void fillTrail (const ss::SpectrumView& view);
    void scrollAndPush (const ss::SpectrumView& view);
    void rerenderHistory();
    float bandHalfWidthRows (double hz, int height) const;
    void updateTiltLabel();
    void updateBiasLabel();
    void updateSpeedLabel();
    void nudgeTilt (float delta);
    void nudgeBias (float delta);
    void nudgeSpeed (int delta);

    SpectralStretchAudioProcessor& proc;

    juce::TextButton tiltDown, tiltUp;
    juce::Label tiltLabel;
    juce::TextButton biasDown, biasUp;
    juce::Label biasLabel;
    juce::TextButton speedDown, speedUp;
    juce::Label speedLabel;

    juce::Image trail;
    int trailW = 0, trailH = 0;
    bool trailValid = false;
    bool trailDirty = false;          // re-render the stored history on next paint
    ss::SpectrumView lastView;

    // One entry per displayed column, oldest first; size == trailW.
    std::deque<DisplayColumn> history;

    // (task 24) What the last drawn column used (for the display gates).
    std::vector<std::vector<int>> lastRow;
    std::vector<std::vector<float>> lastHz;

    float displayTilt = 0.0f;         // dB/oct, display gain
    float displayBias = 0.0f;         // semitones, display frequency offset
    int   scrollSpeed = 2;            // columns pushed per 20 Hz tick (1..4)
    juce::Rectangle<int> plotBounds;
    int markerRows[3] = { -1, -1, -1 };
    std::vector<float> rowEnergy;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiSpectrograph)
};
