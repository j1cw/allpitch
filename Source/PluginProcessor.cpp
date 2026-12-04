#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

// ---------------------------------------------------------------
// createParameterLayout()
//
// This defines all the knobs and sliders the plugin will have.
// Right now we have three parameters:
//   - outputGain : how loud the output is (0.0 to 2.0, default 1.0)
//   - mix        : dry/wet blend (0.0 = all dry, 1.0 = all wet)
//   - pitch      : semitones to shift (placeholder — does nothing yet)
// ---------------------------------------------------------------
juce::AudioProcessorValueTreeState::ParameterLayout
    PitchShifterPluginAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // Output Gain knob
    // Range: 0.0 (silent) to 2.0 (double volume), default 1.0 (unity)
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        "outputGain",        // parameter ID (used in code)
        "Output Gain",       // parameter name (shown in Logic Pro)
        juce::NormalisableRange<float> (0.0f, 2.0f, 0.01f),
        1.0f                 // default value
    ));

    // Mix knob
    // Range: 0.0 (fully dry) to 1.0 (fully wet), default 1.0
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        "mix",
        "Mix",
        juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f),
        1.0f
    ));

    // Pitch Shift amount (in semitones)
    // Range: -12 to +12 semitones, default 0 (no shift)
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        "pitchSemitones",
        "Pitch (semitones)",
        juce::NormalisableRange<float> (-12.0f, 12.0f, 0.1f),
        0.0f
    ));

    // Formant Control
    // 1.0 = natural voice (formants preserved), 0.0 = classic chipmunk/boomy (no preservation)
    // Default 1.0 so the plugin sounds identical to before when first loaded.
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        "formant",
        "Formant",
        juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f),
        1.0f
    ));

    // Humanise — adds a slow random pitch wobble to the shifted signal.
    // 0.0 = no wobble (robotic copy), 1.0 = ±20 cents of organic drift.
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        "humanise",
        "Humanise",
        juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f),
        0.0f
    ));

    // Stereo Width — short Haas delay on the wet right channel.
    // 0.0 = no spread, 1.0 = maximum spread (~15ms). Dry signal is never touched.
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        "stereoWidth",
        "Stereo Width",
        juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f),
        0.0f
    ));

    // Chord Mode — generates harmony voices at musical intervals above the main shifted pitch.
    // Off / Major (+4st, +7st) / Minor (+3st, +7st) / Fifth (+7st)
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        "chordMode",
        "Chord Mode",
        juce::StringArray { "Off", "3rd", "5th", "Oct", "Power" },
        0  // default: Off
    ));

    // Gain Compensation — switches dry/wet blend from linear to equal-power crossfade.
    // Keeps perceived loudness constant as the Mix knob is swept.
    layout.add (std::make_unique<juce::AudioParameterBool> (
        "gainComp",
        "Gain Comp",
        false  // default: off (existing linear behaviour)
    ));

    // Tighten — high-pass filter on the wet signal only.
    // 0 = completely off. 1 = ~400 Hz cutoff. Dry signal is never touched.
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        "tighten",
        "Tighten",
        juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f),
        0.0f
    ));

    // Wobble rate — controls how fast the pitch wobble oscillates.
    // 0.0 = slow drift, 1.0 = fast vibrato
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        "wobbleRate",
        "Wobble Rate",
        juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f),
        0.0f
    ));

    // Bypass — passes audio through completely unprocessed when true.
    layout.add (std::make_unique<juce::AudioParameterBool> (
        "bypass",
        "Bypass",
        false
    ));

    return layout;
}

// ---------------------------------------------------------------
// Factory presets
// ---------------------------------------------------------------
namespace {
    void setP (juce::AudioProcessorValueTreeState& apvts,
               const juce::String& id, float raw)
    {
        if (auto* p = apvts.getParameter (id))
            p->setValueNotifyingHost (
                apvts.getParameterRange (id).convertTo0to1 (raw));
    }

    struct PitchPreset
    {
        const char* name;
        float pitch, outGain, mix, formant, humanise, stereoWidth, tighten, wobbleRate;
        int   chordMode;
        bool  gainComp;
    };

    static const PitchPreset kPitchPresets[10] =
    {
        { "Subtle Correction",    +0.25f,1.00f,0.65f,1.00f,0.08f,0.00f,0.00f,0.00f, 0,false },
        { "Natural Vocal Double", +0.15f,1.00f,0.50f,1.00f,0.45f,0.55f,0.10f,0.00f, 0,true  },
        { "Octave Below (Boomy)",-12.00f,1.00f,0.70f,0.00f,0.00f,0.00f,0.00f,0.00f, 0,false },
        { "Natural Octave Down", -12.00f,1.00f,0.60f,1.00f,0.12f,0.25f,0.15f,0.00f, 0,true  },
        { "Crystal Shimmer",     +12.00f,0.85f,0.35f,0.50f,0.00f,0.95f,0.72f,0.00f, 0,true  },
        { "Major Third Harmony",  +0.00f,1.00f,0.50f,1.00f,0.28f,0.40f,0.05f,0.00f, 1,true  },
        { "Detuned Thickener",    -0.22f,1.00f,0.55f,1.00f,0.32f,0.75f,0.00f,0.00f, 0,true  },
        { "Vibrato Lead",         +0.00f,1.00f,0.80f,1.00f,0.00f,0.20f,0.00f,0.58f, 0,false },
        { "Power Chord Pad",      -7.00f,0.90f,0.50f,0.30f,0.00f,0.60f,0.22f,0.00f, 4,true  },
        { "Chipmunk / Tape Up",   +7.00f,0.85f,1.00f,0.00f,0.00f,0.00f,0.00f,0.00f, 0,false },
    };
} // namespace

// ---------------------------------------------------------------
// Constructor
// Runs once when Logic Pro first loads the plugin.
// ---------------------------------------------------------------
PitchShifterPluginAudioProcessor::PitchShifterPluginAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "Parameters", createParameterLayout())
{
    // Cache raw-parameter pointers once. These are stable for the life of the
    // apvts, so the audio thread can read them without any string lookup/allocation.
    pBypass     = apvts.getRawParameterValue ("bypass");
    pChordMode  = apvts.getRawParameterValue ("chordMode");
    pGainComp   = apvts.getRawParameterValue ("gainComp");
    pOutputGain = apvts.getRawParameterValue ("outputGain");
    pMix        = apvts.getRawParameterValue ("mix");
    pPitch      = apvts.getRawParameterValue ("pitchSemitones");
    pFormant    = apvts.getRawParameterValue ("formant");
    pHumanise   = apvts.getRawParameterValue ("humanise");
    pWidth      = apvts.getRawParameterValue ("stereoWidth");
    pTighten    = apvts.getRawParameterValue ("tighten");
    pWobbleRate = apvts.getRawParameterValue ("wobbleRate");

    // Report latency NOW, at construction — Logic Pro reads an AU's latency the instant it is
    // instantiated (before prepareToPlay runs) and latches it without reliably re-reading. The
    // engine seeds getLatencySamples() with its stable expected value, so Logic gets the real
    // figure at load and its delay-compensation is correct from the first playback. prepareToPlay
    // sets it again (identical at 44.1k/48k, only larger at exotic rates) once audio starts.
    setLatencySamples (vocalEngine.getLatencySamples());

    // AllPitch is free and open source: no sign-in, it works as soon as it is installed.
}


// ---------------------------------------------------------------
// Destructor
// Runs when the plugin is closed/removed.
// ---------------------------------------------------------------
PitchShifterPluginAudioProcessor::~PitchShifterPluginAudioProcessor()
{
}

// ---------------------------------------------------------------
// getName()
// Returns the plugin name shown in Logic Pro.
// ---------------------------------------------------------------
const juce::String PitchShifterPluginAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

// ---- MIDI: We don't use MIDI, so these all return false/empty ----
bool PitchShifterPluginAudioProcessor::acceptsMidi()  const { return false; }
bool PitchShifterPluginAudioProcessor::producesMidi() const { return false; }
bool PitchShifterPluginAudioProcessor::isMidiEffect() const { return false; }
double PitchShifterPluginAudioProcessor::getTailLengthSeconds() const { return 0.0; }

// ---- Programs / Presets (not used yet) ----
int  PitchShifterPluginAudioProcessor::getNumPrograms()    { return 10; }
int  PitchShifterPluginAudioProcessor::getCurrentProgram() { return currentProgram; }
void PitchShifterPluginAudioProcessor::changeProgramName (int, const juce::String&) {}

const juce::String PitchShifterPluginAudioProcessor::getProgramName (int index)
{
    if (index >= 0 && index < 10) return kPitchPresets[index].name;
    return {};
}

void PitchShifterPluginAudioProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= 10) return;
    currentProgram = index;
    const auto& p = kPitchPresets[index];

    setP (apvts, "pitchSemitones", p.pitch);
    setP (apvts, "outputGain",     p.outGain);
    setP (apvts, "mix",            p.mix);
    setP (apvts, "formant",        p.formant);
    setP (apvts, "humanise",       p.humanise);
    setP (apvts, "stereoWidth",    p.stereoWidth);
    setP (apvts, "tighten",        p.tighten);
    setP (apvts, "wobbleRate",     p.wobbleRate);
    setP (apvts, "chordMode",      (float) p.chordMode);
    setP (apvts, "gainComp",       p.gainComp ? 1.0f : 0.0f);
}

// ---------------------------------------------------------------
// prepareToPlay()
// Called by Logic Pro before audio starts.
// Use this to set up buffers and prepare DSP.
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    vocalEngine.prepare (sampleRate, samplesPerBlock, getTotalNumInputChannels());
    setLatencySamples (vocalEngine.getLatencySamples());
    // Force Logic Pro to re-read the latency and update PDC every time prepareToPlay
    // runs, not just when the value changes. Without this, Logic Pro can miss the
    // latency on first load (it queries before prepareToPlay fires) and never compensate.
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withLatencyChanged (true));

    // Pitch: 500ms ramp. Rubber Band re-tunes its resampler on every pitch change, so a
    // longer ramp breaks a knob move into many tiny steps instead of a few big ones,
    // which reduces the re-tuning pop while sweeping the knob (in BOTH directions, incl.
    // low→high). Lengthened from 300ms to further soften fast sweeps. (Only affects how
    // fast the knob responds; static quality is unchanged.)
    smoothedPitch.reset (sampleRate, 0.50);
    smoothedPitch.setCurrentAndTargetValue (
        apvts.getRawParameterValue ("pitchSemitones")->load());

    // Final pitch smoother: ~60ms glide on the complete pitch (base + wobble + humanise)
    // so the engine never sees a per-block step. Bumped from 40ms to 60ms to further round
    // off the per-block re-tune steps that were still ticking on fast sweeps and modulation.
    smoothedEnginePitch.reset (sampleRate, 0.06);
    smoothedEnginePitch.setCurrentAndTargetValue (
        apvts.getRawParameterValue ("pitchSemitones")->load());

    // All other audio knobs: 30ms ramp — eliminates clicks without sluggishness.
    const double kSmooth = 0.030;

    smoothedGain.reset (sampleRate, kSmooth);
    smoothedGain.setCurrentAndTargetValue (apvts.getRawParameterValue ("outputGain")->load());

    smoothedMix.reset (sampleRate, kSmooth);
    smoothedMix.setCurrentAndTargetValue (apvts.getRawParameterValue ("mix")->load());

    smoothedFormant.reset (sampleRate, kSmooth);
    smoothedFormant.setCurrentAndTargetValue (apvts.getRawParameterValue ("formant")->load());

    smoothedHumanise.reset (sampleRate, kSmooth);
    smoothedHumanise.setCurrentAndTargetValue (apvts.getRawParameterValue ("humanise")->load());

    smoothedWidth.reset (sampleRate, kSmooth);
    smoothedWidth.setCurrentAndTargetValue (apvts.getRawParameterValue ("stereoWidth")->load());

    smoothedTighten.reset (sampleRate, kSmooth);
    smoothedTighten.setCurrentAndTargetValue (apvts.getRawParameterValue ("tighten")->load());

    // Wobble/Humanise depth faders: smooth so the delay-line vibrato's depth fades in/out
    // without clicks. The vibrato itself is generated inside RubberBandEngine; nothing here
    // touches the pitch scale. (smoothedHumanise is reset above.)
    smoothedWobbleRate.reset (sampleRate, kSmooth);
    smoothedWobbleRate.setCurrentAndTargetValue (apvts.getRawParameterValue ("wobbleRate")->load());

    // Startup fade-in: ramp the first ~10ms of output from silence up to full.
    // Guarantees no click on the very first blocks even though the engine is primed.
    startupRampLength    = static_cast<int> (0.010 * sampleRate);
    startupRampRemaining = startupRampLength;

    // Latency-matched bypass delay: room for the latency plus the largest block.
    const int ringNeeded = getLatencySamples() + juce::jmax (samplesPerBlock, 8192) + 1;
    const int ringSize   = juce::nextPowerOfTwo (ringNeeded);
    for (auto& r : bypassRing)
        r.assign ((size_t) ringSize, 0.0f);
    bypassMask  = ringSize - 1;
    bypassWrite = 0;
    bypassMix.reset (sampleRate, 0.020);
    bypassMix.setCurrentAndTargetValue (pBypass->load() > 0.5f ? 1.0f : 0.0f);

    // Last line: everything above is ready, so audio may now run.
    prepareToPlayCalled.store (true);
}

// ---------------------------------------------------------------
// releaseResources()
// Called when audio stops. Free any resources here.
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessor::releaseResources()
{
    prepareToPlayCalled.store (false);
    vocalEngine.reset();
}

// ---------------------------------------------------------------
// processBlock()
//
// THIS IS THE HEART OF THE PLUGIN.
// It runs continuously while audio is playing.
// Right now it:
//   1. Reads the outputGain and mix parameters
//   2. Applies gain to the output
//   3. Blends dry and wet signal (mix)
//   4. Does NOT shift pitch yet
//
// IMPORTANT RULES FOR THIS FUNCTION:
//   - Do NOT allocate memory here (no new, no malloc, no resize)
//   - Do NOT do heavy file I/O here
//   - Keep it fast and simple
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    // Flush denormals to zero for the whole block. Decaying tails, filter
    // states and the resampler can drift into denormal range, where some CPUs
    // fall off a performance cliff — exactly the kind of stall that can starve
    // a real-time pitch engine. Cheap insurance even though no feedback loop.
    juce::ScopedNoDenormals noDenormals;

    // Audio must never run before prepareToPlay() has finished setting up the
    // engine and smoothers, nor after releaseResources(). Output silence rather
    // than leaking unprocessed input, then bail out cleanly.
    if (! prepareToPlayCalled.load())
    {
        buffer.clear();
        return;
    }


    const int numSamples = buffer.getNumSamples();

    // ── Bypass ──────────────────────────────────────────────────────────────────
    // Bypassed output is the untouched input, delayed by the reported latency so it
    // stays in time with everything the host delay-compensates (it used to pass the
    // input straight through, which put a bypassed vocal ~230 ms early). The engine
    // keeps running underneath so switching back is seamless, and bypassMix
    // crossfades the two over 20 ms so toggling never clicks.
    const int bypassChans = juce::jmin (2, buffer.getNumChannels());
    const int blockStart  = bypassWrite;
    for (int ch = 0; ch < bypassChans; ++ch)
    {
        const float* in = buffer.getReadPointer (ch);
        auto& ring = bypassRing[ch];
        for (int i = 0; i < numSamples; ++i)
            ring[(size_t) ((blockStart + i) & bypassMask)] = in[i];
    }
    bypassWrite = (blockStart + numSamples) & bypassMask;
    bypassMix.setTargetValue ((hostBypassed || pBypass->load() > 0.5f) ? 1.0f : 0.0f);

    // Discrete params (no smoothing needed — they are mode switches, not audio levels).
    int  chordMode = static_cast<int> (pChordMode->load());
    bool gainComp  = pGainComp->load() > 0.5f;

    // Audio params — advance each smoother toward the knob's current position.
    // skip(N) moves the smoother N steps forward and returns the value at the end
    // of that ramp, which is used for the whole block. This removes zipper noise.

    // Gain: capture start value BEFORE advancing so we can do a per-sample ramp later.
    float gainStart = smoothedGain.getCurrentValue();
    smoothedGain.setTargetValue (pOutputGain->load());
    float gainEnd   = smoothedGain.skip (numSamples);

    // Capture start BEFORE advancing, so we can do a per-sample ramp in the engine.
    float mixStart = smoothedMix.getCurrentValue();
    smoothedMix.setTargetValue (pMix->load());
    float mixEnd = smoothedMix.skip (numSamples);

    smoothedPitch.setTargetValue (pPitch->load());
    float currentPitch = smoothedPitch.skip (numSamples);

    smoothedFormant.setTargetValue (pFormant->load());
    float formant = smoothedFormant.skip (numSamples);

    smoothedHumanise.setTargetValue (pHumanise->load());
    float humanise = smoothedHumanise.skip (numSamples);

    smoothedWidth.setTargetValue (pWidth->load());
    float stereoWidth = smoothedWidth.skip (numSamples);

    smoothedTighten.setTargetValue (pTighten->load());
    float tighten = smoothedTighten.skip (numSamples);

    // ── Wobble + Humanise modulation amounts ───────────────────────────────────────
    // These no longer modulate the pitch ENGINE. Varying the engine's pitch scale every
    // block made the HighQuality resampler re-tune and click on every update. Instead the
    // amounts drive a modulated delay-line vibrato inside RubberBandEngine (click-free, and
    // it leaves the static pitch quality untouched). Here we only smooth the two fader values
    // so the vibrato depth fades in/out cleanly, then hand them to the engine below.
    smoothedWobbleRate.setTargetValue (pWobbleRate->load());
    const float wobbleAmt = smoothedWobbleRate.skip (numSamples);
    // 'humanise' (from smoothedHumanise) was already advanced above and is passed as-is.

    // Compute wet/dry gain coefficients at the START and END of this block.
    // The engine will linearly interpolate per-sample, which removes clicks.
    // Linear blend: wet = mix,           dry = 1 - mix  (default)
    // Equal-power:  wet = sin(mix×90°),  dry = cos(mix×90°)  (gain comp on)
    float wetStart, dryStart, wetEnd, dryEnd;
    if (gainComp)
    {
        const float hp = juce::MathConstants<float>::halfPi;
        wetStart = std::sin (mixStart * hp);  dryStart = std::cos (mixStart * hp);
        wetEnd   = std::sin (mixEnd   * hp);  dryEnd   = std::cos (mixEnd   * hp);
    }
    else
    {
        wetStart = mixStart;  dryStart = 1.0f - mixStart;
        wetEnd   = mixEnd;    dryEnd   = 1.0f - mixEnd;
    }

    // Final glide on the base pitch so fast knob sweeps can't step the engine's pitch scale.
    // (Wobble/Humanise are no longer summed in here — they're a delay-line vibrato inside
    // the engine, so the only thing that moves the engine's pitch now is the knob itself.)
    smoothedEnginePitch.setTargetValue (currentPitch);
    const float enginePitch = smoothedEnginePitch.skip (numSamples);

    vocalEngine.setPitchSemitones (enginePitch);
    vocalEngine.setWetDryGainsRamp (wetStart, dryStart, wetEnd, dryEnd);
    vocalEngine.setFormantAmount (formant);
    vocalEngine.setStereoWidth (stereoWidth);
    vocalEngine.setChordMode (chordMode);
    vocalEngine.setTightenAmount (tighten);
    vocalEngine.setWobbleAmount (wobbleAmt);
    vocalEngine.setHumaniseAmount (humanise);

    // --- Run PSOLA pitch shifting (handles dry/wet internally) ---
    vocalEngine.process (buffer);

    // Apply output gain as a per-sample ramp (gainStart → gainEnd) so that
    // even large gain changes produce zero clicks at the block boundary.
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        buffer.applyGainRamp (ch, 0, numSamples, gainStart, gainEnd);

    // ── Bypass crossfade (see above) ─────────────────────────────────────────────
    if (bypassMix.isSmoothing() || bypassMix.getCurrentValue() > 0.0f)
    {
        const int latency = getLatencySamples();
        for (int i = 0; i < numSamples; ++i)
        {
            const float m   = bypassMix.getNextValue();
            const int   idx = (blockStart + i - latency) & bypassMask;
            for (int ch = 0; ch < bypassChans; ++ch)
            {
                const float dry = bypassRing[ch][(size_t) idx];
                buffer.setSample (ch, i, buffer.getSample (ch, i) * (1.0f - m) + dry * m);
            }
        }
    }

    // ── Startup fade-in ──────────────────────────────────────────────────────────
    // Linear 0→1 gain across the first ~10ms after prepareToPlay(), spanning however
    // many blocks that takes. Applied per-sample with a continuous position so the
    // ramp is seamless across block boundaries. Removed once the ramp completes.
    if (startupRampRemaining > 0)
    {
        const int done = startupRampLength - startupRampRemaining; // samples faded so far
        const float invLen = (startupRampLength > 0) ? 1.0f / (float) startupRampLength : 0.0f;
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            float* d = buffer.getWritePointer (ch);
            for (int i = 0; i < numSamples; ++i)
            {
                const int pos = done + i;
                const float g = (pos >= startupRampLength) ? 1.0f : (float) pos * invLen;
                d[i] *= g;
            }
        }
        startupRampRemaining = juce::jmax (0, startupRampRemaining - numSamples);
    }

    // NaN / infinity guard — MUST be the final operation. Zero any corrupt
    // sample so a single bad value can never reach Logic Pro and cause a
    // loud click, a stuck meter, or a downstream crash.
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        for (int i = 0; i < numSamples; ++i)
            if (! std::isfinite (buffer.getSample (ch, i)))
                buffer.setSample (ch, i, 0.0f);
}

// ---------------------------------------------------------------
// processBlockBypassed() / reset() / getBypassParameter()
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    hostBypassed = true;
    processBlock (buffer, midiMessages);
    hostBypassed = false;
}

void PitchShifterPluginAudioProcessor::reset()
{
    // The host may call this from another thread; the callback lock keeps it
    // from running in the middle of processBlock.
    const juce::ScopedLock sl (getCallbackLock());
    if (! prepareToPlayCalled.load())
        return;
    vocalEngine.reset();
    for (auto& r : bypassRing)
        std::fill (r.begin(), r.end(), 0.0f);
    bypassMix.setCurrentAndTargetValue (pBypass->load() > 0.5f ? 1.0f : 0.0f);
    startupRampRemaining = startupRampLength;   // fade back in, no click
}

juce::AudioProcessorParameter* PitchShifterPluginAudioProcessor::getBypassParameter() const
{
    return apvts.getParameter ("bypass");
}

// ---------------------------------------------------------------
// hasEditor() / createEditor()
// Tells Logic Pro this plugin has a visible UI window.
// ---------------------------------------------------------------
bool PitchShifterPluginAudioProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessorEditor* PitchShifterPluginAudioProcessor::createEditor()
{
    return new PitchShifterPluginAudioProcessorEditor (*this);
}

// ---------------------------------------------------------------
// getStateInformation() / setStateInformation()
// These save and load your plugin settings inside Logic Pro projects.
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
    {
        // Remember which factory preset was selected so the program menu
        // shows it again on reload (the param values are already in the tree).
        xml->setAttribute ("currentProgram", currentProgram);
    }

    copyXmlToBinary (*xml, destData);
}

void PitchShifterPluginAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState (getXmlFromBinary (data, sizeInBytes));

    if (xmlState.get() != nullptr)
    {
        if (xmlState->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xmlState));

        // Restore the selected-program INDEX only (for the menu display).
        // Do NOT call setCurrentProgram(): that would re-apply the preset
        // defaults and overwrite the parameter values we just restored.
        currentProgram = xmlState->getIntAttribute ("currentProgram", currentProgram);
    }
}

// ---------------------------------------------------------------
// This is the entry point JUCE uses to create the plugin.
// Do not modify this.
// ---------------------------------------------------------------
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PitchShifterPluginAudioProcessor();
}
