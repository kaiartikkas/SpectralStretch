#pragma once

#include <juce_core/juce_core.h>

// UiHelpText — the musician-facing help text shown by the editor's help mode
//. One short, plain-language explanation per APVTS parameter, keyed
// by the parameter ID. ASCII only (the GUI contract gates visible text), and
// deliberately shorter and friendlier than the technical tooltips in
// SpectralStretchAudioProcessor::getParameterTooltip(). Display metadata only:
// no ID, range, default or engine behaviour changes.
namespace UiHelpText
{
    struct Entry
    {
        const char* id;
        const char* text;
    };

    inline constexpr Entry entries[] =
    {
        { "enabled",                 "Master switch for the engine. Off passes the dry input through, so you hear what came in." },
        { "speed",                   "How fast the playhead moves through the captured sound. 100 % is normal, lower is slower and longer, 0 freezes, negative plays backwards." },
        { "pitch",                   "Transposes the sound in semitones without changing its speed." },
        { "formantSemis",            "Shifts the body and resonance of the sound without moving its pitch." },
        { "refractor",               "A seeded random detune that makes the tone shimmer and drift instead of sitting still." },
        { "release",                 "Adds a decay tail: after a partial disappears it is held and faded out; 0 = off, 1 s at the top, exponential." },
        { "pluckAmount",             "Shapes Release by harmonic rank, so with Fade the high partials die first and with Linger they ring longer - including after a partial disappears." },
        { "pluckCurve",              "Sets how the exponential decay time changes with a partial's rank when Pluck is up: Fade shortens each higher partial's decay time in proportion to its rank (the highs die first), Linger lengthens it with rank (the highs ring longer). The decay is exponential either way." },
        { "residual",                "Brings the measured noise, breath and grit back in, so stretched material still sounds like the input." },
        { "phaseDecorrelation",      "Randomises partial phase (seeded), softening attacks and making the stereo image wider." },
        { "cloneAmount",             "Adds copies of the live partials at a fixed interval, a harmoniser that follows the input." },
        { "cloneShift",              "How far the cloned copies are transposed; +12 st is an octave up." },
        { "cloneSpread",             "Seeded detune across the copies so they do not stack in phase." },
        { "combSweep",               "Depth of a spectral comb; partials that land on its notches are hollowed out." },
        { "combNotches",             "How many comb notch cycles per octave; higher is a finer pattern." },
        { "combRate",                "How fast the comb pattern moves. 0 is static." },
        { "blurAmount",              "Smears each partial into its neighbouring harmonics, turning a tone into a soft haze." },
        { "blurWidth",               "How many neighbouring harmonics take part in the blur: 2, 4, 6 or 8, with the outer pairs quieter." },
        { "blurTension",             "Tension pulls the cloud towards the source: 0 % is symmetric, +100 % collapses every ghost onto the source, -100 % is the widest." },
        { "cutoff",                  "A spectral gate that pulls down quiet partials below the threshold; Off lets everything through." },
        { "balance",                 "Which side of the gate is reduced: up gates the quiet partials, down gates the loud ones; 100 % (the default) passes the strong side at unity and cuts the weak side (hard cutoff)." },
        { "spectralTilt",            "A broad tone control: positive brightens the top, negative darkens it, around 1 kHz." },
        { "sineLimiterThreshold",    "Caps every partial to the same level and restores the total, for a dense, flat, saturated tone. 0 dB is off." },
        { "bankSize",                "How many sine partials the engine tracks. More is more detailed; fewer is cheaper and softer." },
        { "fftSize",                 "The analysis window. Bigger hears finer detail but reacts slower and adds latency; Auto follows the sample rate." },
        { "hopSize",                 "How often the analysis runs inside the window. Fine (N/64) is smoother with the shortest latency but more CPU, Normal (N/32) is the default, Coarse (N/16) is lighter with a longer latency." },
        { "interpolationMode",       "How the partials move in pitch between analysis hops. Hold: a flat step per frame (and a flat step per hop when the frame hold is off). Linear: a linear ramp between frames (a linear ramp inside each hop when the frame hold is off). Cubic: a smoothstep between frames (a C1 cubic through the last three measurements when the frame hold is off)." },
        { "pitchQuant",              "Pixelates the pitch: 0 = off, higher = coarser grid, 100 % = octaves. Every measured partial snaps onto a grid anchored at A4 = 440 Hz before Pitch, Refractor, Clone and Blur; the divisions per octave fall exponentially as the dial rises." },
        { "timeQuant",               "Holds the whole analysis as a musical division of the host tempo: once per division the partials, levels and phases refresh, and in between the pitch follows Interpolation (Hold = one flat value per frame, Linear = a ramp, Cubic = a smooth ramp). 1/1 is a whole note, 1/8 an eighth; short divisions stutter, long ones hold a frame. Off runs the analysis every hop. Works with Pitch Grid." },
        { "seed",                    "Fixes the randomness used by Spread and Phase Decorr, so the same settings give the same result every time." },
        { "freeRunning",             "Ignores the host transport and keeps running through the input history; off follows play, pause and locate. In FREE RUN a click on the waveform seeks." },
        { "resetPlayhead",           "Jumps the playhead to the latest input so the partials re-anchor there. The RESET button in the waveform does the same; automating a 0.5 crossing triggers it." },
        { "mix",                     "Dry/wet. 0 % is the input, 100 % is the full resynthesis." },
        { "gain",                    "Output trim in dB." },
    };

    inline juce::String forParameter (const juce::String& parameterID)
    {
        for (const auto& entry : entries)
            if (parameterID == entry.id)
                return entry.text;
        return {};
    }
}
