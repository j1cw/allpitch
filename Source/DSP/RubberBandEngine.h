#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "IPitchShiftEngine.h"
#include <rubberband/RubberBandStretcher.h>
#include <memory>

// ---------------------------------------------------------------
// RubberBandEngine
//
// Phase-vocoder based pitch shifting using the Rubber Band Library
// (v4, R3 engine). Replaces SoundTouchEngine for significantly
// better quality at large pitch shifts (±3–12 semitones).
//
// Key improvements over SoundTouch WSOLA:
//   - Phase vocoder: no grain-boundary distortion at large shifts
//   - OptionFormantPreserved: no "chipmunk" or "muffled" effect
//   - OptionChannelsTogether: L and R are phase-coherent (no widening)
//   - OptionEngineFiner (R3): highest quality Rubber Band engine
//
// Architecture is identical to SoundTouchEngine:
//   - Dry signal delayed by latency_ samples in a ring buffer
//   - Wet signal comes from the Rubber Band stretcher
//   - Bypass at ±0.05 semitones for a clean passthrough at centre
// ---------------------------------------------------------------

class RubberBandEngine : public IPitchShiftEngine
{
public:
    static constexpr int kRingSize = 65536; // must be power of 2; covers all RB latency values
    static constexpr int kRingMask = kRingSize - 1;
    static constexpr int kMaxBlock = 4096;

    RubberBandEngine();
    ~RubberBandEngine() override = default;

    void prepare (double sampleRate, int maxBlockSize, int numChannels) override;
    void reset()  override;
    void process (juce::AudioBuffer<float>& buffer) override;

    void setPitchSemitones (float s) override { targetSemitones = s; }
    void setDryWet         (float w) override { setWetDryGains (w, 1.0f - w); }
    void setWetDryGains    (float wet, float dry) {
        blendStartWet = wet;  blendStartDry = dry;
        blendEndWet   = wet;  blendEndDry   = dry;
        dryWet = wet; dryGain_ = dry;
    }
    // Call this instead for a per-sample ramp — eliminates clicks when mix is moved.
    void setWetDryGainsRamp (float startWet, float startDry, float endWet, float endDry) {
        blendStartWet = startWet; blendStartDry = startDry;
        blendEndWet   = endWet;   blendEndDry   = endDry;
        dryWet = endWet; dryGain_ = endDry;
    }
    void setQuality        (float)   override {}
    void setFormantAmount  (float a)           { formantAmount = a; }
    void setStereoWidth    (float w)           { stereoWidth = w; }
    void setChordMode      (int   m)           { chordMode = m; }
    void setTightenAmount  (float t)           { tighten = t; }
    void setWobbleAmount   (float w)           { wobbleAmt = w; }     // 0..1, fast vibrato
    void setHumaniseAmount (float h)           { humaniseAmt = h; }   // 0..1, slow organic drift

    // measuredLatency_ is the TRUE end-to-end wet delay (measured with an impulse in prepare,
    // because Rubber Band's getStartDelay() under-reports it); kVibBaseDelay is the constant
    // base delay of the vibrato line (matched on the dry path). Both are reported so the host
    // delay-compensates the real figure and the pitched audio sits in time.
    // NOTE: the value reported to the HOST is deliberately decoupled from the internal dry
    // delay. Internal dry/wet alignment uses measuredLatency_ + kVibBaseDelay (the TRUE delay);
    // the host is told hostReportedLatencySamples_, which we can set independently to test how
    // much delay-compensation Logic actually applies. See prepare() for how it's set.
    int  getLatencySamples() const override { return hostReportedLatencySamples_; }

private:
    void primeStretcher();
    int  measureTrueLatency (int maxBlockSize, double pitchScale); // off-audio-thread impulse probe; may allocate

    std::unique_ptr<RubberBand::RubberBandStretcher> stretcher_;

    // Harmony voice stretchers (chord mode). Created in prepare(), always ready.
    std::unique_ptr<RubberBand::RubberBandStretcher> harm1_;
    std::unique_ptr<RubberBand::RubberBandStretcher> harm2_;

    // Per-channel scratch buffers — pre-allocated, no runtime allocation.
    float scratchInL      [kMaxBlock] = {};
    float scratchInR      [kMaxBlock] = {};
    float scratchOutL     [kMaxBlock] = {};
    float scratchOutR     [kMaxBlock] = {};
    float harmScratchOut1L[kMaxBlock] = {};
    float harmScratchOut1R[kMaxBlock] = {};
    float harmScratchOut2L[kMaxBlock] = {};
    float harmScratchOut2R[kMaxBlock] = {};

    // Output-FIFO headroom pre-filled into the stretcher by primeStretcher(). The engine's
    // per-block output is bursty when pitching DOWN (it withholds output to fill a larger
    // analysis window), so retrieving a fixed block starves it and the gaps click. The cushion
    // keeps enough buffered that available never dips below the block size. Sized to one host
    // block plus a safety margin: measurement showed Rubber Band's worst-case withhold on a
    // hard downward sweep is ~910 samples, so block + 512 leaves comfortable headroom while
    // being far smaller than the old fixed 4096 (which added ~70 ms of pure, needless latency).
    static constexpr int kCushionMargin = 512;   // safety on top of one host block
    int   outputCushion_ = 0;                     // = maxBlockSize + kCushionMargin (set in prepare)
    int   primeFill_     = 0;                      // latency_ + outputCushion_ (FIFO prime depth)

    // TRUE end-to-end wet latency in samples, MEASURED with an impulse in prepare(). Rubber
    // Band's getStartDelay() under-reports the real realtime delay, so we measure it instead
    // and report THIS to the host and delay the dry path by it — keeping wet, dry and the host
    // timeline aligned. Purely a reported/alignment value; the pitch sound is unaffected.
    int   measuredLatency_ = 0;

    // Value reported to the HOST via getLatencySamples(). CRITICAL for Logic PDC: Logic reads an
    // AU's latency the instant the plugin is instantiated — BEFORE prepare() runs — and latches
    // it, without reliably re-reading later. So this must already hold a valid, non-zero figure at
    // construction, not 0. We seed it with kExpectedLatencySamples and, because the output cushion
    // is now fixed to the max supported block (see prepare), the real measured latency is buffer-
    // independent and lands right at this value at 44.1k/48k — so what Logic reads at load matches
    // what the engine actually delivers, at any buffer size. prepare() raises it if a measurement
    // ever exceeds it (e.g. very high sample rates) so the host can never UNDER-compensate.
    //
    // Derivation (Finer/R3 engine, fixed cushion = kMaxBlock + kCushionMargin): impulse-measured
    // true delay = 11008 samples at both 44.1k and 48k, and it is the MAX across the pitch range
    // (largest at unity). Reporting exactly this means: sample-exact at no/small shift, and only
    // ever a few ms EARLY (never late) at extreme shifts, where Rubber Band's realtime delay is
    // slightly shorter. Buffer-independent thanks to the fixed cushion.
    static constexpr int kExpectedLatencySamples = 11008;
    int   hostReportedLatencySamples_ = kExpectedLatencySamples;

    // Dry signal delay ring buffers (one per channel).
    float dryRingL[kRingSize] = {};
    float dryRingR[kRingSize] = {};
    int   dryWritePos = 0;
    int   dryReadPos  = 0;

    // Two cascaded 2nd-order high-passes at 90 Hz (= 4th-order, 24 dB/oct).
    // Applied to the wet signal only — removes sub-bass smearing from large downward shifts.
    juce::dsp::IIR::Filter<float> hpf1L, hpf1R;
    juce::dsp::IIR::Filter<float> hpf2L, hpf2R;

    // Width delay: pre-allocated ring buffer for the right-channel Haas delay.
    // 2048 samples covers up to ~46ms at 44.1kHz; we use at most ~15ms.
    static constexpr int kWidthDelaySize = 2048;
    static constexpr int kWidthDelayMask = kWidthDelaySize - 1;
    float widthDelayBuf[kWidthDelaySize] = {};
    int   widthDelayWritePos = 0;

    // Per-sample wet/dry ramp — set by setWetDryGainsRamp() in processBlock.
    float  blendStartWet    = 1.0f;
    float  blendStartDry    = 0.0f;
    float  blendEndWet      = 1.0f;
    float  blendEndDry      = 0.0f;

    float  targetSemitones  = 0.0f;
    float  dryWet           = 1.0f;   // wet gain coefficient (tracks blendEndWet)
    float  dryGain_         = 0.0f;   // dry gain coefficient (tracks blendEndDry)
    float  formantAmount    = 1.0f;  // 1.0 = natural (full preservation), 0.0 = chipmunk/boomy
    float  stereoWidth      = 0.0f;  // 0 = no spread, 1 = maximum spread (~15ms Haas delay)
    int    chordMode        = 0;     // 0=Off, 1=3rd, 2=5th, 3=Oct, 4=Power
    int    lastChordMode    = 0;     // detects transition from Off → On to trigger re-prime
    double sampleRate_      = 44100.0;
    int    numChannels_     = 2;
    int    latency_         = 0;
    double lastPitchScale   = -1.0;  // -1 forces setPitchScale on first block
    float  lastFormantScale = -1.0f; // -1 forces setFormantScale on first block
    double lastHarm1Scale   = -1.0;
    double lastHarm2Scale   = -1.0;
    float  tighten          = 0.0f;   // 0=off, 1=max (~400 Hz HPF cutoff)
    float  lastTightenValue = 0.0f;   // tracks changes to avoid redundant coefficient updates

    // ── Vibrato (Wobble + Humanise) ──────────────────────────────────────────────────
    // Wobble and Humanise are rendered as a modulated fractional delay on the WET signal,
    // NOT by changing the pitch engine's scale. Varying setPitchScale every block made the
    // HighQuality resampler re-tune and click on every update; a delay-line vibrato produces
    // the same pitch movement with no engine re-tuning at all. With both faders at zero the
    // read sits exactly on the integer kVibBaseDelay → bit-exact passthrough, so static pitch
    // quality is completely unaffected. The constant base delay is reported as latency and
    // matched on the dry path so dry/wet stay phase-aligned.
    static constexpr int kVibSize      = 8192;            // power of 2
    static constexpr int kVibMask      = kVibSize - 1;
    static constexpr int kVibBaseDelay = 512;             // ~11.6ms @44.1k base read offset
    float vibBufL[kVibSize] = {};
    float vibBufR[kVibSize] = {};
    int   vibWritePos = 0;
    float wobPhase    = 0.0f;                              // fast LFO phase (radians)
    float humPhase1   = 0.0f, humPhase2 = 0.0f, humPhase3 = 0.0f;  // slow organic phases
    float wobbleAmt   = 0.0f;                              // 0..1 (Wobble Rate fader)
    float humaniseAmt = 0.0f;                              // 0..1 (Humanise fader)
};
