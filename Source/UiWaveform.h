#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include <vector>
#include "UiHistory.h"

class SpectralStretchAudioProcessor;

// (task 24, item 3) One fixed Follow window, centred on the playhead: 10 ms.
constexpr double kWaveformFollowSeconds = 0.010;

// UiWaveform — whole-buffer input history + playhead + A/B wet overlay +
// 10 ms Follow (task 22, reworked by task 24).
//
// Modes:
//   * whole buffer (default): the used input history (up to the engine's 30 s
//     horizon) maps to the full plot width. While the history is shorter than
//     the horizon this shows as much as exists and displays a faint ASCII
//     `WARMING UP` caption in the header (never over the trace).
//   * Follow (`followPlayhead`): one fixed 10 ms window centred on the engine
//     analysis playhead; the playhead stays centred and the waveform scrolls.
//     The window is clamped at the buffer edges while the history is short.
//
// Drawing (task 24, extended by task 27): an ANTIALIASED ENVELOPE, not 1-px
// sticks. The envelope is sampled at every column boundary (sub-column
// interpolation between the decimated buckets / high-resolution samples), then
// filled as a Path built from trapezoiids between consecutive boundaries, so
// the top and bottom edges are continuous curves, and STROKED with a solid 2-px
// outline in the same colour (task 27, bug 2: a 2-px minimum band plus the
// outline make dense/Follow traces read as a solid band, not a hairline).
// Four distinct colours, all opaque (no translucent double stroke — the
// outline never introduces a fifth colour):
//   dry A          UiTheme::accent (magenta)
//   wet B          0xff38b8ff (blue)
//   overlap A+B    overlapColour() (a fixed 50/50 mix, drawn where both bodies
//                  cover the same rows — a genuine third colour)
//   playhead       white normally, BLACK when it crosses a bright/hot fill
//                  (a real brightness decision over the composited column).
// The waveform is MONO (the processor pushes the mono mix of L/R).
//
// Data comes from SpectralStretchAudioProcessor::getWaveformSnapshot() (the
// lock-free UI history ring) plus a small read-only copy of the engine's real
// 30 s history around the playhead (task 27, bug 1: the Follow window's input A
// no longer comes from the newest-only hi-res ring, so it survives a
// mid-history playhead). The 20 Hz timer only repaints; paint() refreshes the
// snapshot, so the headless GUI tests see the current state after driving
// processBlock().
class UiWaveform : public juce::Component,
                   private juce::Timer
{
public:
    explicit UiWaveform (SpectralStretchAudioProcessor& p);
    ~UiWaveform() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // ---- clean read-only state for the GUI tests --------------------------
    bool getFollowState() const noexcept        { return followPlayhead; }
    bool getWetOverlayState() const noexcept    { return showWet; }
    bool isWarmingUp() const noexcept           { return warming; }
    int getPlayheadX() const noexcept           { return playheadX; }
    int getFollowWindowSamples() const noexcept { return followSamples; }
    int64_t getUsedSamples() const noexcept     { return usedSamples; }
    int64_t getCapacitySamples() const noexcept { return capacitySamples; }
    juce::Rectangle<int> getPlotBounds() const noexcept { return plotBounds; }
    juce::Rectangle<int> getWarmingLabelBounds() const noexcept { return warmingLabelBounds; }
    float getWarmingLabelAlpha() const noexcept { return warmingAlpha; }

    // (task 24, item 4) Playhead position inside the 30 s buffer + readout.
    double getPlayheadSeconds() const noexcept  { return playheadSeconds; }
    double getCapacitySeconds() const noexcept  { return capacitySeconds; }
    juce::String getTimeReadoutText() const     { return timeText; }
    juce::String getModeText() const            { return modeText; }

    // (task 24, item 5) Playhead contrast: the composited fill brightness of
    // the playhead column (coverage-weighted luminance, 0..1) and the decision.
    float getPlayheadBrightness() const noexcept { return playheadBrightness; }
    bool getPlayheadIsDark() const noexcept      { return playheadDark; }
    juce::Colour getPlayheadColour() const noexcept;

    // Plot-column queries (x is 0..plotWidth-1) for the A/B overlay gates.
    bool columnHasA (int x) const noexcept;
    bool columnHasB (int x) const noexcept;
    // 0 = nothing, 1 = dry only, 2 = wet only, 3 = both overlapping.
    uint8_t columnKind (int x) const noexcept;
    juce::Colour columnAColour (int x) const noexcept;
    juce::Colour columnBColour (int x) const noexcept;
    juce::Colour columnBlendColour (int x) const noexcept;
    // The column's dry / wet envelope (amplitude -1..1), false when absent.
    bool getColumnEnvelope (int x, bool wet, float& lo, float& hi) const noexcept;
    // The drawn envelope edges in COMPONENT pixels (valid where columnKind != 0).
    float getColumnTopY (int x) const noexcept;
    float getColumnBottomY (int x) const noexcept;

    static juce::Colour inputColour();      // dry A
    static juce::Colour wetColour();        // wet B
    static juce::Colour overlapColour();    // A+B, the fixed third colour

private:
    void timerCallback() override;

    void refresh();
    juce::Rectangle<int> calculatePlotBounds() const;
    void computeColumns();
    void drawEnvelopes (juce::Graphics&) const;
    void drawTextRows (juce::Graphics&);
    void updateLegend();

    // An envelope in amplitude units (-1..1); `has` false when empty.
    struct Envelope { bool has = false; float lo = 0.0f, hi = 0.0f; };

    // Sub-column interpolated envelope at an absolute input position.
    Envelope envelopeAt (double pos, bool wet) const;
    // Amplitude envelope to component pixel y (top <= bottom, >= 1 px tall).
    void bandToPixels (const Envelope& e, float& top, float& bottom) const;
    void storeColumn (int px, const Envelope& a, const Envelope& b);

    SpectralStretchAudioProcessor& proc;

    juce::TextButton followButton;
    juce::TextButton wetButton;
    juce::Label legendA, legendB, legendMix;

    ss::WaveSnapshot snap;
    bool followPlayhead = false;
    bool showWet = false;
    bool warming = false;

    int followSamples = 480;
    int playheadX = 0;
    int64_t usedSamples = 0;
    int64_t capacitySamples = 0;

    double playheadSeconds = 0.0;
    double capacitySeconds = 0.0;
    juce::String timeText, modeText;

    float playheadBrightness = 0.0f;
    bool playheadDark = false;

    juce::Rectangle<int> plotBounds;
    juce::Rectangle<int> warmingLabelBounds;
    float warmingAlpha = 0.35f;

    // Per plot column, from the last compute.
    std::vector<uint8_t> kind;
    std::vector<uint8_t> columnA, columnB;
    std::vector<float> aLo, aHi, bLo, bHi;    // amplitude, per column
    std::vector<float> topY, botY;           // component y, per column
    // Envelope edges at the column BOUNDARIES (w + 1), in component y.
    std::vector<float> aTopB, aBotB, bTopB, bBotB;
    std::vector<uint8_t> aHasB, bHasB;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiWaveform)
};
