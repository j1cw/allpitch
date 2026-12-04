#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// ---------------------------------------------------------------
// IPitchShiftEngine
//
// Abstract interface that any pitch-shifting engine must implement.
// VocalShiftEngine is the concrete implementation used by the plugin.
// ---------------------------------------------------------------

class IPitchShiftEngine
{
public:
    virtual ~IPitchShiftEngine() = default;

    virtual void prepare (double sampleRate, int maxBlockSize, int numChannels) = 0;
    virtual void reset() = 0;
    virtual void process (juce::AudioBuffer<float>& buffer) = 0;

    virtual void setPitchSemitones (float semitones) = 0;
    virtual void setDryWet (float wetAmount) = 0;
    virtual void setQuality (float quality) {} // optional, default no-op

    virtual int getLatencySamples() const = 0;
};
