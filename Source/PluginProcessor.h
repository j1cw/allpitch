#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "DSP/RubberBandEngine.h"
#include <atomic>

// ---------------------------------------------------------------
// PluginProcessor
//
// This is the "brain" of the plugin — it handles all audio processing.
// Every sound you hear passes through here.
//
// Phase 2: Uses VocalShiftEngine, a full PSOLA-based pitch shifter
// with pitch tracking, pitch mark detection, and grain synthesis.
// ---------------------------------------------------------------

class PitchShifterPluginAudioProcessor  : public juce::AudioProcessor
{
public:

    // ---- Constructor and Destructor ----
    // These run when the plugin is created and destroyed.
    PitchShifterPluginAudioProcessor();
    ~PitchShifterPluginAudioProcessor() override;

    // ---- Audio Setup ----
    // Called by Logic Pro before audio starts playing.
    // Use this to prepare any buffers or resources you need.
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;

    // Called when audio stops. Clean up resources here.
    void releaseResources() override;

    // ---- The Main Audio Loop ----
    // This runs thousands of times per second.
    // buffer = the audio coming in (and going out)
    // midiMessages = any MIDI data (we ignore this for now)
    //
    // RULE: Never allocate memory here. Never do heavy computation here.
    void processBlock (juce::AudioBuffer<float>& buffer,
                       juce::MidiBuffer& midiMessages) override;

    // Host bypass (Logic's plug-in power button). Runs the same path as the
    // Bypass parameter, so bypassed audio keeps the reported latency.
    void processBlockBypassed (juce::AudioBuffer<float>& buffer,
                               juce::MidiBuffer& midiMessages) override;

    // Clears everything the engine holds (called by the host on transport
    // jumps / stop), so no old audio plays when playback restarts.
    void reset() override;

    // Lets the host's bypass button drive the plug-in's own Bypass parameter.
    juce::AudioProcessorParameter* getBypassParameter() const override;

    // ---- Plugin Editor (UI Window) ----
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    // ---- Plugin Name ----
    const juce::String getName() const override;

    // ---- MIDI (we don't use MIDI, so these return false/empty) ----
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    // ---- Programs (presets — not used yet) ----
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    // ---- State Save/Load ----
    // Logic Pro calls these to save your plugin's settings into the project file.
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- Parameters ----
    // This is how knobs and sliders connect to your code.
    // We will add parameters (pitch, mix, gain) in the next phase.
    juce::AudioProcessorValueTreeState apvts;

private:

    // ---- Helper: Creates the parameter layout ----
    // Defines what knobs/sliders this plugin has.
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    RubberBandEngine vocalEngine;

    // Per-parameter smoothers — 30–50ms ramps eliminate zipper noise when knobs are moved.
    juce::SmoothedValue<float> smoothedPitch;    // pitch knob ramp
    // Final smoother on the COMPLETE pitch (base + wobble + humanise) sent to the engine.
    // Wobble/Humanise are added raw and can step the pitch a long way each block; the engine
    // re-tunes on every step and that clicks. This rounds those steps into a continuous glide.
    juce::SmoothedValue<float> smoothedEnginePitch;
    juce::SmoothedValue<float> smoothedGain;     // 30ms
    juce::SmoothedValue<float> smoothedMix;      // 30ms
    juce::SmoothedValue<float> smoothedFormant;  // 30ms
    juce::SmoothedValue<float> smoothedHumanise; // 30ms
    juce::SmoothedValue<float> smoothedWidth;    // 30ms
    juce::SmoothedValue<float> smoothedTighten;  // 30ms

    // Wobble & Humanise are now rendered as a delay-line vibrato inside RubberBandEngine
    // (setWobbleAmount / setHumaniseAmount), NOT by modulating the pitch engine's scale.
    // The processor only smooths the two fader amounts so the vibrato depth fades in/out
    // cleanly, then hands them to the engine. (smoothedHumanise is declared above.)
    juce::SmoothedValue<float> smoothedWobbleRate;  // 30ms fade-in/out so switching off is click-free

    int currentProgram = 0;

    // Cached raw-parameter pointers — looked up once in the constructor so the
    // audio thread never constructs a juce::String just to read a parameter.
    // getRawParameterValue() returns a stable pointer for the life of the apvts.
    std::atomic<float>* pBypass     = nullptr;
    std::atomic<float>* pChordMode  = nullptr;
    std::atomic<float>* pGainComp   = nullptr;
    std::atomic<float>* pOutputGain = nullptr;
    std::atomic<float>* pMix        = nullptr;
    std::atomic<float>* pPitch      = nullptr;
    std::atomic<float>* pFormant    = nullptr;
    std::atomic<float>* pHumanise   = nullptr;
    std::atomic<float>* pWidth      = nullptr;
    std::atomic<float>* pTighten    = nullptr;
    std::atomic<float>* pWobbleRate = nullptr;

    // Set true at the very end of prepareToPlay(), false in releaseResources().
    // processBlock() returns immediately while this is false so audio can never
    // run against half-initialised DSP state.
    std::atomic<bool> prepareToPlayCalled { false };

    // Startup fade-in — a short linear 0→1 gain ramp on the first few blocks after
    // prepareToPlay(). Belt-and-braces guarantee against a startup click even if the
    // primed engine settles over the first blocks. Length is set in prepareToPlay()
    // to ~10ms at the current sample rate; remaining counts down in processBlock().
    int startupRampLength    = 0;
    int startupRampRemaining = 0;

    // Latency-matched bypass. The engine delays everything by the reported
    // latency (~230 ms), and the host compensates for it, so bypassed audio
    // must be delayed by the same amount or it plays early. Input is written
    // here every block; the bypassed output reads it back `latency` samples
    // later. bypassMix crossfades processed <-> bypassed over 20 ms.
    std::vector<float> bypassRing[2];
    int  bypassMask    = 0;
    int  bypassWrite   = 0;
    bool hostBypassed  = false;
    juce::SmoothedValue<float> bypassMix;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PitchShifterPluginAudioProcessor)
};
