#pragma once

#include <juce_core/juce_core.h>

// UiControlSpec — display metadata for the editor's controls (task 20).
//
// Header-only and deliberately independent of the engine: the four-hero
// hierarchy, the short display names, the meaningful arc floor (`arcFrom`)
// and Seed's `noArc` are UI presentation only. Parameter IDs, ranges,
// defaults and behaviour live in PluginProcessor.cpp and are unchanged.
namespace UiControlSpec
{
    enum class Tier { hero, large, medium, small };

    inline juce::String shortName (const juce::String& id)
    {
        if (id == "speed")               return "Speed";
        if (id == "pitch")               return "Pitch";
        if (id == "formantSemis")        return "Formant";
        if (id == "refractor")           return "Refractor";
        if (id == "release")             return "Release";
        if (id == "pluckAmount")         return "Pluck";
        if (id == "pluckCurve")          return "Pluck Curve";
        if (id == "residual")            return "Residual";
        if (id == "phaseDecorrelation")  return "Phase Decorrelation";
        if (id == "cloneAmount")         return "Clone";
        if (id == "cloneShift")          return "Clone Shift";
        if (id == "cloneSpread")         return "Clone Spread";
        if (id == "combSweep")           return "Comb Sweep";
        if (id == "combNotches")         return "Comb Notches";
        if (id == "combRate")            return "Comb Rate";
        if (id == "blurAmount")          return "Blur";
        if (id == "blurWidth")           return "Blur Width";
        if (id == "blurTension")         return "Blur Tension";
        if (id == "cutoff")              return "Cutoff";
        if (id == "balance")             return "Weak/Strong";
        if (id == "spectralTilt")        return "Spectral Tilt";
        if (id == "sineLimiterThreshold") return "Sine Limiter";
        if (id == "bankSize")            return "Bank Size";
        if (id == "fftSize")             return "FFT Size";
        if (id == "interpolationMode")   return "Interpolation";
        if (id == "seed")                return "Seed";
        if (id == "enabled")             return "Enabled";
        if (id == "mix")                 return "Mix";
        if (id == "gain")                return "Gain";
        return id;
    }

    // The 800x450 grid columns are ~65 px wide; the one long name gets a
    // shorter display form there (the tooltip is unchanged).
    inline juce::String compactName (const juce::String& id)
    {
        if (id == "phaseDecorrelation")
            return "Phase Decorr";
        return shortName (id);
    }

    inline Tier tierFor (const juce::String& id)
    {
        // Four heroes, then the large effects, the medium main controls and
        // the white small/niche tier.
        if (id == "speed" || id == "refractor" || id == "cutoff" || id == "blurAmount")
            return Tier::hero;

        if (id == "pitch" || id == "formantSemis" || id == "residual" || id == "release")
            return Tier::large;

        if (id == "phaseDecorrelation" || id == "spectralTilt" || id == "balance"
            || id == "sineLimiterThreshold" || id == "mix" || id == "gain"
            || id == "cloneAmount")
            return Tier::medium;

        return Tier::small;
    }

    inline const char* tierName (Tier tier)
    {
        return tier == Tier::hero ? "hero"
             : tier == Tier::large ? "large"
             : tier == Tier::medium ? "medium" : "small";
    }

    // The arc is drawn from this normalised position to the current value;
    // at the floor it is empty (never a full ring).
    inline float arcFrom (const juce::String& id)
    {
        if (id == "speed" || id == "pitch" || id == "formantSemis" || id == "cloneShift"
            || id == "gain" || id == "balance" || id == "spectralTilt" || id == "blurTension")
            return 0.5f;

        if (id == "sineLimiterThreshold")
            return 1.0f;   // 0 dB at the right; the arc fills leftwards

        return 0.0f;       // unipolar controls start at 0 / min
    }

    inline bool hasArc (const juce::String& id)
    {
        return id != "seed";   // Seed is a discrete choice, not a level
    }
}
