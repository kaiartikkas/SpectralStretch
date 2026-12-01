#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "SpectralEngine.h"
#include "UiHistory.h"

class SpectralStretchAudioProcessor : public juce::AudioProcessor,
                                     private juce::Timer
{
public:
    static const char* version;

    SpectralStretchAudioProcessor();
    ~SpectralStretchAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    using juce::AudioProcessor::processBlock;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    // The fresh SpectralStretch UI (task 18) is a real editor: the host
    // creates it and the plugin reports hasEditor() == true. The editor
    // is built from Source/Ui*.{h,cpp}; the engine is untouched.
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }

    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;

    // ---- Read-only status for the editor (task 14, spec §2 HEADER readout) ----
    // Thin const forwards of the engine's existing getters (message thread
    // only; they take engineLock, which the audio thread holds during a
    // render block — the lock is const-correct, enter() is const). They
    // change no audio path and are not part of the frozen parameter layout.
    int getAppliedFFTSize() const;         // engine.getFFTSize()
    int getEngineHop() const;              // engine.getHopSize()
    int getEngineLatencySamples() const;   // engine.getLatencySamples()
    int getBankSize() const;               // configured partial count (2..512, the `bankSize` choice)
    // (task 46) The hop divisor choice index (0 = Fine N/64, 1 = Normal N/32, 2 = Coarse N/16)
    // the engine is currently prepared with. Message-thread readout/seam, like appliedFftIndex.
    int getAppliedHopIndex() const noexcept { return appliedHopIndex; }

    // (task 32, reworked task 45) Read-only view of the `interpolationMode` choice, now the
    // per-partial Pitch Glide: 0 = Step, 1 = Hold (default), 2 = Glide, 3 = Smooth. The
    // spectrograph always draws cubic and no longer reads this; nothing writes the parameter.
    int getInterpolationModeIndex() const;

    // (task 19) One-line ASCII tooltip for a parameter ID (display metadata
    // only; the editor applies it to the bound control and its name label).
    static juce::String getParameterTooltip (const juce::String& parameterID);

    // ---- Read-only live-spectrum + playhead snapshot for the editor ----
    // (task 17, spec §3; extended in task 18, spec §4). The single
    // lock-serialised read both displays use: takes engineLock (the audio
    // thread holds it during a render block) and returns a copy of the
    // engine's live analysis state — the spectrum (task 17) plus the
    // playhead fields and the last 2.0 s of the input history (task 18).
    // Both engine getters (takeSpectrumView / extendWithPlayhead) are
    // const pure reads — no writes, no behaviour change, no audio-path
    // involvement.
    ss::SpectrumView getEngineSpectrumView() const;

    // (task 22) UI-only waveform history: the decimated input/wet envelopes
    // over the whole 30 s horizon plus the recent high-resolution rings used
    // by the live Follow window. Filled from processBlock without changing
    // the audio output; read by UiWaveform on the message thread. The playhead
    // / writeCount fields are taken from the engine (cheap metadata read, no
    // history copy). Never blocks the audio thread.
    ss::WaveSnapshot getWaveformSnapshot() const;

    // (task 40) Lightweight 60 Hz playhead metadata (no history/spectrum copy), so the
    // waveform can move its follow window and full-buffer scroll every display tick while
    // the full snapshot stays on the 20 Hz data tick.
    ss::PlaybackInfo getPlaybackInfo() const;

    // (task 43) Live 60 Hz Follow window: under ONE engine lock, read the playhead
    // metadata and copy the mono input history centred on that same readPos. The copy
    // covers the returned live span plus 25 %, so the drawn window never leaves it.
    // `monoOut` is reused by the caller (no per-tick allocation of the output vector).
    // Const pure read: copyHistoryAt() is a const read, no DSP state is touched.
    // (task 50) `wetOut`, when supplied, is the same-range live WET copy (lock-free
    // wet-ring read; positions ahead of the playhead are quiet_NaN). Reused by the
    // caller, never allocated per tick.
    ss::FollowWindowInfo getFollowWindow (std::vector<float>& monoOut,
                                          std::vector<float>* wetOut = nullptr) const;

    // (task 40) FREE RUN is the only mode where a manual locate is meaningful (when the
    // host transport is following, the host owns the playhead). The waveform checks this
    // before a click and shows a warning instead of seeking.
    bool isFreeRunning() const noexcept;
    // Audible locate to an absolute input sample (clamped to the retained history).
    // Returns false when FREE RUN is off. Fades the wet in from silence after the jump.
    bool requestSeekToSample (int64_t sample);

    // (task 39) Drain the engine's hop-rate partial tap into `out` (appends; the caller
    // reuses/clears the vector). Returns true when the engine epoch changed. `isSeek`, when
    // supplied, is set to true for a seek epoch (keep the stored history) and false for a
    // prepare / FFT change (clear it). Takes engineLock; the audio thread holds it during a
    // render block, so this is the same safe read as getEngineSpectrumView() but copies only
    // the new partial frames.
    bool collectPartialFrames (std::vector<ss::PartialLineView>& out, bool* isSeek = nullptr);

    // (task 35) Cheap UI data revision: bumped once per processBlock (and on
    // prepare), so the displays can decide whether their cached snapshot is
    // stale WITHOUT copying it. 60 Hz paints compare this atomic; the actual
    // history/spectrum copies happen only on the 20 Hz data tick.
    uint64_t getUiDataRevision() const noexcept
    {
        return uiDataRevision.load (std::memory_order_acquire);
    }

    // (task 24) Test-only seam: adds a deliberate sample offset to the wet
    // ring tag, so gui_tests can prove the A/B alignment gate fails when B is
    // mis-tagged (default 0; UI display data only, never the audio path).
    void setWetTagOffsetForTest (int64_t samples) noexcept
    {
        wetTagOffset.store (samples, std::memory_order_relaxed);
    }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    // Cached raw parameter pointers (no string lookups on the audio thread)
    std::atomic<float>* enabledParam   = nullptr;
    std::atomic<float>* speedParam     = nullptr;
    std::atomic<float>* pitchParam     = nullptr;
    std::atomic<float>* formantParam   = nullptr;
    std::atomic<float>* cloneAmountParam = nullptr;
    std::atomic<float>* cloneShiftParam  = nullptr;
    std::atomic<float>* cloneSpreadParam = nullptr;
    std::atomic<float>* refractorParam = nullptr;
    std::atomic<float>* seedParam      = nullptr;
    std::atomic<float>* bankSizeParam  = nullptr;
    std::atomic<float>* mixParam       = nullptr;
    std::atomic<float>* gainParam      = nullptr;
    std::atomic<float>* residualParam  = nullptr;
    std::atomic<float>* fftSizeParam     = nullptr;
    std::atomic<float>* hopSizeParam     = nullptr;   // (task 46) N/64, N/32, N/16
    std::atomic<float>* interpolationModeParam = nullptr;
    std::atomic<float>* pitchQuantParam  = nullptr;   // (task 59) pitch grid dial 0..100 %
    std::atomic<float>* timeQuantParam   = nullptr;   // (task 51) hold time in seconds
    std::atomic<float>* releaseParam     = nullptr;
    std::atomic<float>* pluckAmountParam = nullptr;   // (task 08) pluck depth
    std::atomic<float>* pluckCurveParam  = nullptr;   // (task 08) 0 = Plucked, 1 = Bloom
    std::atomic<float>* cutoffParam      = nullptr;   // (task 05b) spectral gate
    std::atomic<float>* balanceParam     = nullptr;   // (task 05b) weak/strong crossfade
    std::atomic<float>* combSweepParam   = nullptr;   // (task 05) spectral comb
    std::atomic<float>* combNotchesParam = nullptr;   // (task 05) comb frequency spacing (Int)
    std::atomic<float>* combRateParam    = nullptr;   // (task 05) comb sweep rate
    std::atomic<float>* blurAmountParam  = nullptr;   // (task 07) harmonic blur depth
    std::atomic<float>* blurWidthParam   = nullptr;   // (task 07) blur width (Int)
    std::atomic<float>* blurTensionParam = nullptr;   // (task 07) top/bottom tension
    std::atomic<float>* spectralTiltParam = nullptr;
    std::atomic<float>* phaseDecorrelationParam = nullptr;
    std::atomic<float>* sineLimiterThresholdParam = nullptr;
    std::atomic<float>* freeRunningParam = nullptr;   // (task 30) ignore host transport

    ss::SpectralEngine engine;
    int preparedChannels = 2;
    double preparedSampleRate = 48000.0;   // (task 43) live Follow span sizing
    bool synthRunning = false;

    // (task 22) UI-side wet/input history (see UiHistory.h). The wet sample is
    // tagged in processBlock with SpectralEngine::getReadPos() read BEFORE
    // renderSample(); there is deliberately NO processor-side playhead mirror
    // (task 24 deleted it: it drifted across the resetSynth() in
    // commitFftChange() and after the far-clamp reset).
    ss::UiWaveHistory uiHistory;
    std::atomic<int64_t> wetTagOffset { 0 };   // (task 24) test seam, default 0
    std::atomic<uint64_t> uiDataRevision { 0 }; // (task 35) one relaxed bump per block

    // (task 39) Reader side of the engine's hop-rate partial tap. Guarded by
    // engineLock; only the message thread touches these fields.
    uint64_t partialFrameCursor = 0;
    uint64_t partialEpochSeen = 0;

    // (task 30) Host transport follow (freeRunning == false). State is only
    // touched on the audio thread (processBlock). A missing playhead / missing
    // position — or a transport that has never reported playing — means
    // "free-run", exactly today's behaviour.
    bool transportWasPlaying = false;   // isPlaying seen on the previous transport block
    bool transportHasPlayed = false;    // the host has reported playing since prepare/off
    bool transportHasPosition = false;  // lastHostSamples is valid
    int64_t transportLastSamples = 0;   // last host time in samples
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> wetGateSmoothed;

    // FFT-size changes are applied on the message thread (Timer), never on the audio thread.
    void timerCallback() override;
    juce::CriticalSection engineLock;   // excludes the audio thread while the engine is re-prepared
    int appliedFftIndex = -1;           // fftSize choice index the engine is currently prepared with
    int appliedHopIndex = -1;           // (task 46) hopSize choice index the engine is currently prepared with
    bool prepared = false;

    static const juce::StringArray bankSizeChoices;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> speedSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> pitchSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> formantSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> cloneAmountSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> cloneShiftSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> cloneSpreadSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> refractorSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> mixSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> enableSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> gainSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> releaseSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> timeQuantSmoothed;   // (task 51)
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> pluckAmountSmoothed;   // (task 08)
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> cutoffSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> balanceSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> combSweepSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> combRateSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> blurAmountSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> blurTensionSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> spectralTiltSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> phaseDecorrelationSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> sineLimiterThresholdSmoothed;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralStretchAudioProcessor)
};
