#include "RubberBandEngine.h"
#include <algorithm>
#include <cmath>
#include <vector>

using RubberBand::RubberBandStretcher;

// ---------------------------------------------------------------
// engineOptions()
// The one and only place the Rubber Band options are defined, so the throwaway stretcher used
// by measureTrueLatency() is guaranteed byte-for-byte identical to the audio ones.
// QUALITY-CRITICAL: these define the pitch sound.
//   OptionProcessRealTime  — real-time (no offline study pass)
//   OptionEngineFiner      — the R3 "Finer" engine: crisper transients and cleaner low end
//                            (fixes the muffled attacks + low-pitched warble the R2 "Faster"
//                            engine produced). Costs latency vs R2, but latency is fully
//                            reported to the host and compensated, so it's inaudible on playback.
//   OptionPitchHighQuality — best resampler, keeps harmonics in phase
//   OptionFormantPreserved — no chipmunk / muffled effect
//   OptionChannelsTogether — L+R share analysis, no widening
// ---------------------------------------------------------------
static RubberBandStretcher::Options engineOptions()
{
    return RubberBandStretcher::OptionProcessRealTime  |
           RubberBandStretcher::OptionEngineFiner      |
           RubberBandStretcher::OptionPitchHighQuality |
           RubberBandStretcher::OptionFormantPreserved |
           RubberBandStretcher::OptionChannelsTogether;
}

// ---------------------------------------------------------------
// setHighPassCoefficientsInPlace()
// Writes an RBJ 2nd-order high-pass biquad directly into a filter's
// EXISTING coefficient storage. This is allocation-free and therefore
// safe to call on the audio thread.
//
// juce::dsp::IIR::Coefficients<float>::makeHighPass() allocates a brand
// new reference-counted Coefficients object on every call — a heap
// allocation on the real-time thread, which is exactly what we must avoid.
// The filters are seeded once in prepare() (off the audio thread) so the
// 5-element coefficient array is already allocated by the time this runs.
//
// Q is fixed at 1/sqrt(2) to match the response of JUCE's makeHighPass().
// ---------------------------------------------------------------
static void setHighPassCoefficientsInPlace (juce::dsp::IIR::Filter<float>& filter,
                                            double sampleRate, float freq)
{
    const float w0    = juce::MathConstants<float>::twoPi * freq / (float) sampleRate;
    const float cosw0 = std::cos (w0);
    const float sinw0 = std::sin (w0);
    const float Q     = 1.0f / juce::MathConstants<float>::sqrt2;
    const float alpha = sinw0 / (2.0f * Q);

    const float b0 =  (1.0f + cosw0) * 0.5f;
    const float b1 = -(1.0f + cosw0);
    const float b2 =  (1.0f + cosw0) * 0.5f;
    const float a0 =   1.0f + alpha;
    const float a1 =  -2.0f * cosw0;
    const float a2 =   1.0f - alpha;

    // JUCE stores normalised coefficients: b0/a0, b1/a0, b2/a0, a1/a0, a2/a0.
    const float invA0 = 1.0f / a0;
    float* c = filter.coefficients->getRawCoefficients(); // points at pre-allocated float[5]
    c[0] = b0 * invA0;
    c[1] = b1 * invA0;
    c[2] = b2 * invA0;
    c[3] = a1 * invA0;
    c[4] = a2 * invA0;
}

RubberBandEngine::RubberBandEngine() = default;

// ---------------------------------------------------------------
// prepare()
// Creates the Rubber Band stretcher with the highest quality
// settings for real-time pitch-only shifting.
// ---------------------------------------------------------------
void RubberBandEngine::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    numChannels_ = std::min (numChannels, 2);
    sampleRate_  = sampleRate;

    const RubberBandStretcher::Options opts = engineOptions();
    // NOTE: OptionWindowShort was trialled for crisper transients but made sustained
    // material sound watery/phasey (worse frequency resolution), so it was reverted.
    // The standard window keeps the smoother, higher-quality sound.
    // OptionEngineFiner (R3) removed — R2 engine cuts start-delay from ~4096 to ~1024 samples
    // (~93ms → ~23ms at 44.1kHz) while keeping formant preservation and quality resampling.

    auto makeStretcher = [&]() {
        auto s = std::make_unique<RubberBandStretcher> (
            static_cast<size_t> (sampleRate),
            static_cast<size_t> (numChannels_),
            opts
        );
        s->setMaxProcessSize (static_cast<size_t> (maxBlockSize));
        s->setTimeRatio (1.0);
        s->setPitchScale (1.0);
        return s;
    };

    stretcher_ = makeStretcher();
    harm1_     = makeStretcher();
    harm2_     = makeStretcher();

    // Rubber Band's OWN reported start-delay. IMPORTANT: in realtime mode this UNDER-reports
    // the true end-to-end delay (proven by impulse measurement — the host was told ~5632 while
    // the real delay was ~7168, so the pitched audio landed ~35 ms late even with the host
    // compensating). We therefore use this value ONLY to size the prime buffer, and report the
    // MEASURED latency (below) to the host instead.
    latency_ = static_cast<int> (stretcher_->getStartDelay());

    // FIFO prime depth = one host block + margin on top of the engine start-delay. This is the
    // anti-underrun cushion: enough that retrieve() never starves on a hard downward sweep
    // (worst-case output withhold measured at ~910 samples), but far smaller than the old fixed
    // 4096 — which was ~10x oversized and added ~70 ms of pure, removable latency.
    // Output cushion fixed to the MAX supported block (not the host's current block), so the
    // primed FIFO depth — and therefore the whole latency — is INDEPENDENT of the host buffer
    // size. This is what lets us report one stable latency at construction that stays correct
    // whether Logic runs a 128-sample playback buffer or a 4096-sample offline-bounce buffer.
    // kMaxBlock is already the largest block the scratch buffers accept, so this never starves.
    // (Trades a little latency at tiny buffers for rock-steady host delay-compensation — the
    // whole point, since a buffer-dependent latency is exactly what made Logic mis-compensate.)
    outputCushion_ = kMaxBlock + kCushionMargin;
    primeFill_     = latency_ + outputCushion_;

    // Measure the TRUE wet latency (Rubber Band's realtime delay + the primed FIFO depth) by
    // firing an impulse through an identical scratch stretcher. Done here, off the audio
    // thread, so the allocations inside are safe. This is the honest number we report to the
    // host and delay the dry path by, so wet, dry and the host timeline all line up. It changes
    // nothing about the pitch algorithm or its sound — it is purely a measurement.
    //
    // CRITICAL: Rubber Band's realtime output delay GROWS as the pitch shift moves away from
    // unity (the output resampler's group delay scales with the ratio). Measuring only at unity
    // therefore under-reports the delay whenever the user pitches up or down, so the host
    // under-compensates and the wet lands LATE — exactly the symptom being chased. We measure at
    // several points spanning the full -12..+12 semitone range (pitch scale 0.5..2.0) and report
    // the LARGEST. A single fixed MAX means the host always compensates by at least the true
    // delay at every setting: the pitched audio can never land late, only (imperceptibly) a few
    // ms early at gentler shifts. This is purely a reported/alignment figure — the engine, its
    // options and its sound are untouched, and the value is fixed for the session (never churned
    // from processBlock), so host delay-compensation stays rock-steady.
    measuredLatency_ = 0;
    const double probeScales[] = { 0.5, 0.7071, 1.0, 1.4142, 2.0 }; // -12, -6, 0, +6, +12 semis
    int probeResults[5] = {};
    for (int i = 0; i < 5; ++i)
    {
        probeResults[i] = measureTrueLatency (maxBlockSize, probeScales[i]);
        measuredLatency_ = std::max (measuredLatency_, probeResults[i]);
    }

    // ── HOST-REPORTED LATENCY ────────────────────────────────────────────────────
    // Report the TRUE measured delay so the host fully compensates (PDC). This is exactly
    // the delay the plugin imposes on BOTH the wet and the (delay-aligned) dry path:
    //   measuredLatency_ — impulse-measured wet delay (Rubber Band's realtime delay + the
    //                      primed FIFO cushion), taken as the MAX across the pitch range so
    //                      a single fixed report covers every pitch setting; and
    //   kVibBaseDelay    — the vibrato delay-line's base read offset the wet/dry both sit behind.
    // It is expressed in SAMPLES at the current sample rate and buffer size (both already fold
    // into measuredLatency_, measured here in prepare() for the actual prepared state), so it
    // tracks 44.1k / 48k / any rate and any block size automatically — no hardcoded ms figure.
    // Set once here, never churned from processBlock, so host compensation stays rock-steady.
    //
    // Previously this was a hardcoded 0.093 s A/B-test constant, which matched the true delay
    // only at 44.1k/512 and under-reported at every larger buffer / higher rate (e.g. true
    // 160 ms vs reported 93 ms at 48k/4096) — the cause of the pitched audio landing late.
    // Report the STABLE expected figure (already told to the host at construction), unless a
    // measurement at this rate exceeds it — then report the larger measured value so the host is
    // never told less than the true delay. At 44.1k/48k the measurement lands at/under the
    // expected value, so what Logic latched at load stays exactly correct.
    hostReportedLatencySamples_ = std::max (kExpectedLatencySamples, measuredLatency_ + kVibBaseDelay);

    // Two cascaded 2nd-order high-passes at 90 Hz → 4th-order, 24 dB/oct slope.
    // Steeper roll-off removes low-end smearing at large downward shifts more aggressively.
    auto hpfCoeffs = juce::dsp::IIR::Coefficients<float>::makeHighPass (sampleRate, 90.0f);
    *hpf1L.coefficients = *hpfCoeffs;
    *hpf1R.coefficients = *hpfCoeffs;
    *hpf2L.coefficients = *hpfCoeffs;
    *hpf2R.coefficients = *hpfCoeffs;

    reset();
}

// ---------------------------------------------------------------
// primeStretcher()
// Pre-fills the stretcher's output FIFO with silence so that
// process() always finds samples ready to pull on the first call.
// This matches the dry ring buffer's pre-filled silence and keeps
// dry and wet in sync from the very first audio block.
// ---------------------------------------------------------------
void RubberBandEngine::primeStretcher()
{
    float silence[256] = {};
    const float* channels[2] = { silence, silence };

    // Feed silence until the FIFO holds primeFill_ (= latency_ + cushion) samples, then
    // drain any overshoot. The cushion is the headroom that absorbs the bursty output of
    // downward pitch shifts so retrieve() never finds an empty FIFO (the cause of the pops).
    // The 256-sample chunk size means we can land up to 255 samples past the target; those
    // excess samples would create uncompensated delay, so we drain them.
    auto primeOne = [&] (RubberBand::RubberBandStretcher* s)
    {
        while (s->available() < primeFill_)
            s->process (channels, 256, false);

        const int excess = s->available() - primeFill_;
        if (excess > 0)
        {
            float discard[256];
            float* discardCh[2] = { discard, discard };
            int remaining = excess;
            while (remaining > 0)
            {
                const int chunk = std::min (remaining, 256);
                s->retrieve (discardCh, static_cast<size_t> (chunk));
                remaining -= chunk;
            }
        }
    };

    primeOne (stretcher_.get());
    if (harm1_) primeOne (harm1_.get());
    if (harm2_) primeOne (harm2_.get());
}

// ---------------------------------------------------------------
// measureTrueLatency()
// Rubber Band's getStartDelay() UNDER-reports the real end-to-end delay in realtime mode, so
// we measure it directly: build a throwaway stretcher with the exact same options, prime it
// exactly like the live one, push a single-sample impulse, and find where that impulse emerges
// in the retrieved (wet) stream. That index IS the true wet latency in samples.
//
// Runs once in prepare(), NOT on the audio thread, so the std::vector allocations here are
// safe. Measured at unity pitch (a clean, click-free reference). Changes nothing about the
// pitch algorithm, its options, or its sound — it only reads out a delay the engine already has.
// ---------------------------------------------------------------
int RubberBandEngine::measureTrueLatency (int maxBlockSize, double pitchScale)
{
    const int N = std::max (1, maxBlockSize);

    RubberBandStretcher s (static_cast<size_t> (sampleRate_),
                           static_cast<size_t> (numChannels_),
                           engineOptions());
    s.setMaxProcessSize (static_cast<size_t> (N));
    s.setTimeRatio (1.0);
    s.setPitchScale (1.0);   // prime at unity, exactly like the live engine does

    // Prime to primeFill_, exactly like primeStretcher() does for the live engine.
    float silence[256] = {};
    const float* sc[2] = { silence, silence };
    while (static_cast<int> (s.available()) < primeFill_)
        s.process (sc, 256, false);
    int excess = static_cast<int> (s.available()) - primeFill_;
    if (excess > 0)
    {
        float discard[256];
        float* dc[2] = { discard, discard };
        while (excess > 0)
        {
            const int c = std::min (excess, 256);
            s.retrieve (dc, static_cast<size_t> (c));
            excess -= c;
        }
    }

    // Match the live engine exactly: it is primed at unity, then the first process() block
    // switches to the playing pitch. Set the probe pitch AFTER priming so the measured delay
    // reflects real playback at this shift (this is where Rubber Band's delay grows off unity).
    s.setPitchScale (pitchScale);

    // Fire an impulse as the first real sample; locate its peak in the output stream.
    std::vector<float> inL (static_cast<size_t> (N), 0.f), inR (static_cast<size_t> (N), 0.f);
    std::vector<float> outL (static_cast<size_t> (N)), outR (static_cast<size_t> (N));
    const int limit = primeFill_ + 30000;   // generous ceiling; the impulse always emerges first
    int   streamIdx = 0, peakIdx = 0;
    float peak      = 0.f;
    bool  sent      = false;
    while (streamIdx < limit)
    {
        std::fill (inL.begin(), inL.end(), 0.f);
        std::fill (inR.begin(), inR.end(), 0.f);
        if (! sent) { inL[0] = 1.f; inR[0] = 1.f; sent = true; }
        const float* ic[2] = { inL.data(), inR.data() };
        s.process (ic, static_cast<size_t> (N), false);

        const int avail  = static_cast<int> (s.available());
        const int toRead = std::min (N, avail);
        if (toRead <= 0) break;              // primed FIFO guarantees this won't happen; guard anyway

        float* oc[2] = { outL.data(), outR.data() };
        s.retrieve (oc, static_cast<size_t> (toRead));
        for (int i = 0; i < toRead; ++i)
        {
            const float v = std::fabs (outL[i]);
            if (v > peak) { peak = v; peakIdx = streamIdx + i; }
        }
        streamIdx += toRead;
    }
    return peakIdx;
}

// ---------------------------------------------------------------
// reset()
// Clears all state and re-primes the stretcher.
// Called when Logic Pro stops playback.
// ---------------------------------------------------------------
void RubberBandEngine::reset()
{
    if (!stretcher_) return;

    stretcher_->reset();
    if (harm1_) harm1_->reset();
    if (harm2_) harm2_->reset();

    std::fill (dryRingL,        dryRingL        + kRingSize, 0.f);
    std::fill (dryRingR,        dryRingR        + kRingSize, 0.f);
    std::fill (scratchInL,      scratchInL      + kMaxBlock,  0.f);
    std::fill (scratchInR,      scratchInR      + kMaxBlock,  0.f);
    std::fill (scratchOutL,     scratchOutL     + kMaxBlock,  0.f);
    std::fill (scratchOutR,     scratchOutR     + kMaxBlock,  0.f);
    std::fill (harmScratchOut1L, harmScratchOut1L + kMaxBlock, 0.f);
    std::fill (harmScratchOut1R, harmScratchOut1R + kMaxBlock, 0.f);
    std::fill (harmScratchOut2L, harmScratchOut2L + kMaxBlock, 0.f);
    std::fill (harmScratchOut2R, harmScratchOut2R + kMaxBlock, 0.f);

    // Read pointer starts measuredLatency_ frames behind the write pointer, so the dry signal
    // is delayed by the SAME true amount as the wet path (Rubber Band's realtime delay + the
    // primed FIFO depth). This keeps dry and wet phase-aligned when blended with the Mix knob,
    // and equals the latency reported to the host. (Was primeFill_, which ignored Rubber Band's
    // under-reported internal delay and left the dry ~35 ms ahead of the wet.)
    dryWritePos      = measuredLatency_ & kRingMask;
    dryReadPos       = 0;
    lastPitchScale   = -1.0;
    lastFormantScale = -1.0f;
    lastHarm1Scale   = -1.0;
    lastHarm2Scale   = -1.0;
    lastChordMode    = 0;
    lastTightenValue = 0.0f;

    std::fill (widthDelayBuf, widthDelayBuf + kWidthDelaySize, 0.0f);
    widthDelayWritePos = 0;

    std::fill (vibBufL, vibBufL + kVibSize, 0.0f);
    std::fill (vibBufR, vibBufR + kVibSize, 0.0f);
    vibWritePos = 0;
    wobPhase = humPhase1 = humPhase2 = humPhase3 = 0.0f;

    hpf1L.reset();  hpf1R.reset();
    hpf2L.reset();  hpf2R.reset();

    primeStretcher();
}

// ---------------------------------------------------------------
// process()
// Runs on every audio block. No memory allocation.
// ---------------------------------------------------------------
void RubberBandEngine::process (juce::AudioBuffer<float>& buffer)
{
    if (!stretcher_) return;

    const int N     = std::min (buffer.getNumSamples(), kMaxBlock);
    const int numCh = std::min (buffer.getNumChannels(), numChannels_);

    const double pitchRatio = std::pow (2.0, static_cast<double> (targetSemitones) / 12.0);
    if (std::abs (pitchRatio - lastPitchScale) > 1e-6)
    {
        stretcher_->setPitchScale (pitchRatio);
        lastPitchScale = pitchRatio;
    }

    // Formant scale: 1.0 = natural (formants stay put), pitchRatio = classic chipmunk/boomy.
    // Interpolate in log space: formantScale = pitchRatio^(1 - formantAmount)
    // At formantAmount=1 → scale=1 (natural). At formantAmount=0 → scale=pitchRatio (no preservation).
    const float formantScale = std::pow (static_cast<float> (pitchRatio), 1.0f - formantAmount);
    if (std::abs (formantScale - lastFormantScale) > 1e-6f)
    {
        stretcher_->setFormantScale (static_cast<double> (formantScale));
        lastFormantScale = formantScale;
    }

    // Never bypass — always generate a wet signal so every effect works at any pitch setting,
    // including zero. Rubber Band at 1:1 pitch ratio is transparent.
    const bool bypassed = false;

    const float* srcL = buffer.getReadPointer (0);
    const float* srcR = (numCh >= 2) ? buffer.getReadPointer (1) : srcL;

    // Step 1: Save dry signal into per-channel ring buffers.
    for (int i = 0; i < N; ++i)
    {
        dryRingL[(dryWritePos + i) & kRingMask] = srcL[i];
        dryRingR[(dryWritePos + i) & kRingMask] = srcR[i];
    }

    // Step 2: Push audio into Rubber Band.
    std::copy (srcL, srcL + N, scratchInL);
    std::copy (srcR, srcR + N, scratchInR);
    const float* inChannels[2] = { scratchInL, scratchInR };
    stretcher_->process (inChannels, static_cast<size_t> (N), false);

    // Step 3: Pull pitch-shifted output (zeros if not yet ready).
    const int available = stretcher_->available();
    const int toRead    = (available > 0) ? std::min (N, available) : 0;
    std::fill (scratchOutL, scratchOutL + N, 0.f);
    std::fill (scratchOutR, scratchOutR + N, 0.f);
    if (toRead > 0)
    {
        float* outChannels[2] = { scratchOutL, scratchOutR };
        stretcher_->retrieve (outChannels, static_cast<size_t> (toRead));

        // Output underrun guard. On a fast DOWNWARD pitch sweep the engine briefly withholds
        // output to refill its larger analysis window, so available can dip below the block
        // size for a block or two. Previously the tail of scratchOut stayed zero — an abrupt
        // drop to silence mid-stream, which is the negative-semitone click. Holding the last
        // valid sample across the short gap is far less audible than that drop. This never
        // runs in normal operation (available >= N → toRead == N) and changes no engine
        // settings or quality — it only fills a momentary output starvation.
        if (toRead < N)
        {
            const float holdL = scratchOutL[toRead - 1];
            const float holdR = scratchOutR[toRead - 1];
            for (int i = toRead; i < N; ++i)
            {
                scratchOutL[i] = holdL;
                scratchOutR[i] = holdR;
            }
        }
    }

    // Step 3b: HPF removed — will be replaced by user-controlled Tighten knob (Feature 6).

    // Step 3c: Chord mode — harmony voices.
    //
    // The two harmony stretchers run ONLY while chord mode is active. Running them
    // continuously (the previous approach) tripled the plugin's steady-state CPU cost
    // even with chords off, which on a busy session can starve the audio thread and
    // produce dropouts/buzzing. When chord mode is switched on we give the harmony
    // FIFOs a clean start with reset() (cheap) and let them fade in over the ~latency
    // period — no heavy silence-priming loop, so there's no dropout on enable either.
    const bool chordOn     = (chordMode != 0);
    const bool justEnabled = chordOn && (lastChordMode == 0);
    lastChordMode = chordMode;

    if (!bypassed && chordOn && harm1_ && harm2_)
    {
        if (justEnabled)
        {
            harm1_->reset();
            harm2_->reset();
        }

        // Harmony semitone offsets above the main shifted pitch.
        float harm1Offset = 0.0f, harm2Offset = 0.0f;
        bool  mixHarm1 = false, mixHarm2 = false;
        switch (chordMode)
        {
            case 1: harm1Offset = 4.0f;  mixHarm1 = true;                       break; // 3rd   (+4st)
            case 2: harm1Offset = 7.0f;  mixHarm1 = true;                       break; // 5th   (+7st)
            case 3: harm1Offset = 12.0f; mixHarm1 = true;                       break; // Oct   (+12st)
            case 4: harm1Offset = 7.0f;  harm2Offset = 12.0f;
                    mixHarm1 = true;     mixHarm2 = true;                       break; // Power (5th + Oct)
            default: break; // chordMode == 0 — run silently to stay in sync
        }

        // Harmony voice 1
        {
            const double semitones1 = static_cast<double> (targetSemitones) + harm1Offset;
            const double scale1     = std::pow (2.0, semitones1 / 12.0);
            if (std::abs (scale1 - lastHarm1Scale) > 1e-6)
            {
                harm1_->setPitchScale (scale1);
                harm1_->setFormantScale (std::pow (static_cast<float> (scale1), 1.0f - formantAmount));
                lastHarm1Scale = scale1;
            }
            harm1_->process (inChannels, static_cast<size_t> (N), false);
            const int avail1 = harm1_->available();
            std::fill (harmScratchOut1L, harmScratchOut1L + N, 0.f);
            std::fill (harmScratchOut1R, harmScratchOut1R + N, 0.f);
            if (avail1 > 0)
            {
                float* out1Ch[2] = { harmScratchOut1L, harmScratchOut1R };
                harm1_->retrieve (out1Ch, static_cast<size_t> (std::min (N, avail1)));
            }
        }

        // Harmony voice 2
        {
            const double semitones2 = static_cast<double> (targetSemitones) + harm2Offset;
            const double scale2     = std::pow (2.0, semitones2 / 12.0);
            if (std::abs (scale2 - lastHarm2Scale) > 1e-6)
            {
                harm2_->setPitchScale (scale2);
                harm2_->setFormantScale (std::pow (static_cast<float> (scale2), 1.0f - formantAmount));
                lastHarm2Scale = scale2;
            }
            harm2_->process (inChannels, static_cast<size_t> (N), false);
            const int avail2 = harm2_->available();
            std::fill (harmScratchOut2L, harmScratchOut2L + N, 0.f);
            std::fill (harmScratchOut2R, harmScratchOut2R + N, 0.f);
            if (avail2 > 0)
            {
                float* out2Ch[2] = { harmScratchOut2L, harmScratchOut2R };
                harm2_->retrieve (out2Ch, static_cast<size_t> (std::min (N, avail2)));
            }
        }

        // Mix the active harmony voices into the main wet output.
        // Each harmony at 0.5 amplitude: main voice stays dominant, harmonies blend beneath.
        const float harmBlend = 0.5f;
        if (mixHarm1)
            for (int i = 0; i < N; ++i)
            {
                scratchOutL[i] += harmBlend * harmScratchOut1L[i];
                if (numCh >= 2) scratchOutR[i] += harmBlend * harmScratchOut1R[i];
            }
        if (mixHarm2)
            for (int i = 0; i < N; ++i)
            {
                scratchOutL[i] += harmBlend * harmScratchOut2L[i];
                if (numCh >= 2) scratchOutR[i] += harmBlend * harmScratchOut2R[i];
            }
    }

    // Step 3d: Tighten — user-controlled high-pass filter on wet signal only.
    // Knob 0 = completely off (no colouration). Knob 1 = ~400 Hz cutoff.
    // Frequency maps logarithmically: cutoff = 40 × 10^tighten Hz.
    if (tighten > 0.01f)
    {
        // Recompute IIR coefficients only when the knob has moved meaningfully.
        if (std::abs (tighten - lastTightenValue) > 0.005f)
        {
            const float cutoff = 40.0f * std::pow (10.0f, tighten); // 40–400 Hz
            // Allocation-free in-place coefficient update — NEVER allocate here.
            setHighPassCoefficientsInPlace (hpf1L, sampleRate_, cutoff);
            setHighPassCoefficientsInPlace (hpf1R, sampleRate_, cutoff);
            setHighPassCoefficientsInPlace (hpf2L, sampleRate_, cutoff);
            setHighPassCoefficientsInPlace (hpf2R, sampleRate_, cutoff);
            lastTightenValue = tighten;
        }
        for (int i = 0; i < N; ++i)
            scratchOutL[i] = hpf2L.processSample (hpf1L.processSample (scratchOutL[i]));
        if (numCh >= 2)
            for (int i = 0; i < N; ++i)
                scratchOutR[i] = hpf2R.processSample (hpf1R.processSample (scratchOutR[i]));
    }
    else if (lastTightenValue > 0.01f)
    {
        // Knob returned to zero: reset filter state so it leaves no residual colouration.
        hpf1L.reset(); hpf1R.reset();
        hpf2L.reset(); hpf2R.reset();
        lastTightenValue = 0.0f;
    }

    // Step 3f: Stereo width — short Haas delay on the right wet channel only.
    // The left channel is untouched. The right channel is replaced with a delayed
    // version, creating inter-aural time difference that the ears interpret as width.
    // The dry signal is never touched.
    if (!bypassed && stereoWidth > 0.0f && numCh >= 2)
    {
        const int maxDelaySamples = static_cast<int> (0.015 * sampleRate_); // 15ms max
        const int delaySamples    = static_cast<int> (stereoWidth * maxDelaySamples);

        if (delaySamples > 0)
        {
            for (int i = 0; i < N; ++i)
            {
                const int wpos = (widthDelayWritePos + i) & kWidthDelayMask;
                const int rpos = (widthDelayWritePos + i - delaySamples + kWidthDelaySize) & kWidthDelayMask;
                const float in   = scratchOutR[i];
                scratchOutR[i]   = widthDelayBuf[rpos];
                widthDelayBuf[wpos] = in;
            }
            widthDelayWritePos = (widthDelayWritePos + N) & kWidthDelayMask;
        }
    }

    // Step 3g: Vibrato — Wobble (fast) + Humanise (slow, organic) as a modulated fractional
    // delay on the wet signal. Producing pitch movement by varying a delay read (classic
    // analog vibrato) keeps the HighQuality pitch engine on a FIXED scale, so it never
    // re-tunes mid-stream — that re-tuning was the source of the modulation clicks. With both
    // faders at zero the read sits exactly on the integer kVibBaseDelay, so the wet passes
    // through bit-exact (static pitch quality untouched); the constant base delay is reported
    // as latency and matched on the dry path in Step 4 below.
    {
        constexpr float kSemiToRatio = 0.05776227f; // ln(2)/12: ratio deviation per semitone
        const float sr = (float) sampleRate_;

        // A sinusoidal delay of swing B (samples) at angular increment 'inc' (rad/sample)
        // produces a peak pitch ratio deviation of B*inc. So to hit a target pitch amplitude
        // we set B = (pitchSemitones * kSemiToRatio) / inc. inc is always > 0 here.
        const float wobHz   = 2.0f + wobbleAmt * 3.0f;                       // 2–5 Hz
        const float wobInc  = juce::MathConstants<float>::twoPi * wobHz / sr;
        const float wobSwing = (wobbleAmt * 0.5f * kSemiToRatio) / wobInc;   // ±0.5 st max

        // Humanise: three slow incommensurate sines → organic, never-repeating, zero-mean drift.
        const float hInc0 = juce::MathConstants<float>::twoPi * 0.9f / sr;
        const float hInc1 = juce::MathConstants<float>::twoPi * 1.6f / sr;
        const float hInc2 = juce::MathConstants<float>::twoPi * 2.4f / sr;
        const float hPitch  = humaniseAmt * (0.5f / 3.0f);                   // per-osc semitone amp
        const float hSwing0 = (hPitch * kSemiToRatio) / hInc0;
        const float hSwing1 = (hPitch * kSemiToRatio) / hInc1;
        const float hSwing2 = (hPitch * kSemiToRatio) / hInc2;

        const float twoPi = juce::MathConstants<float>::twoPi;
        const bool  stereo = (numCh >= 2);

        for (int i = 0; i < N; ++i)
        {
            vibBufL[vibWritePos] = scratchOutL[i];
            if (stereo) vibBufR[vibWritePos] = scratchOutR[i];

            const float mod = wobSwing * std::sin (wobPhase)
                            + hSwing0  * std::sin (humPhase1)
                            + hSwing1  * std::sin (humPhase2)
                            + hSwing2  * std::sin (humPhase3);

            // Read behind the write head by the (always positive) base delay ± modulation.
            const float readPos = (float) vibWritePos - ((float) kVibBaseDelay + mod);
            const int   ri      = (int) std::floor (readPos);
            const float frac    = readPos - (float) ri;
            const int   i0      = ri       & kVibMask;
            const int   i1      = (ri + 1) & kVibMask;

            scratchOutL[i] = vibBufL[i0] + frac * (vibBufL[i1] - vibBufL[i0]);
            if (stereo)
                scratchOutR[i] = vibBufR[i0] + frac * (vibBufR[i1] - vibBufR[i0]);

            wobPhase  += wobInc; if (wobPhase  >= twoPi) wobPhase  -= twoPi;
            humPhase1 += hInc0;  if (humPhase1 >= twoPi) humPhase1 -= twoPi;
            humPhase2 += hInc1;  if (humPhase2 >= twoPi) humPhase2 -= twoPi;
            humPhase3 += hInc2;  if (humPhase3 >= twoPi) humPhase3 -= twoPi;

            vibWritePos = (vibWritePos + 1) & kVibMask;
        }
    }

    // Step 4: Blend dry/wet with a per-sample ramp from blendStart* to blendEnd*.
    // This eliminates clicks when the Mix knob is moved — each sample gets its own
    // interpolated gain rather than the whole block sharing one constant value.
    float* dstL = buffer.getWritePointer (0);
    float* dstR = (numCh >= 2) ? buffer.getWritePointer (1) : nullptr;

    // Gentle overshoot saturation on the WET signal only. Transparent below 0 dBFS, so
    // normal and unity-level material is completely unaffected — and the output gain knob
    // works cleanly across its range instead of slamming into a limiter at unity. Only TRUE
    // overshoot above 0 dBFS (which the phase vocoder produces when pitching up) is rounded,
    // with a WIDE soft knee that asymptotes near +3 dB. The previous curve used a 0.02-wide
    // knee at 0.98 — a near-brickwall that audibly distorted those overshoot peaks and pinned
    // the wet at ~0 dBFS (which is why 200% gain sounded no louder than 100%).
    auto softClip = [] (float x) -> float
    {
        constexpr float th   = 1.0f;   // start saturating only above 0 dBFS
        constexpr float knee = 0.4f;   // wide, gentle knee (asymptote ≈ th + knee = 1.4)
        if (x >  th) return  th + knee * std::tanh ((x - th) / knee);
        if (x < -th) return -th - knee * std::tanh ((-x - th) / knee);
        return x;
    };

    const float invN = (N > 1) ? 1.0f / (float)(N - 1) : 0.0f;
    for (int i = 0; i < N; ++i)
    {
        const float t    = (float)i * invN;  // 0.0 at first sample, 1.0 at last
        const float wetG = blendStartWet + t * (blendEndWet - blendStartWet);
        const float dryG = blendStartDry + t * (blendEndDry - blendStartDry);

        // Dry is read kVibBaseDelay samples further back so it stays phase-aligned with the
        // wet, which the vibrato delay line above pushed back by that same base delay.
        const float dryL = dryRingL[(dryReadPos + i - kVibBaseDelay) & kRingMask];
        dstL[i] = bypassed ? dryL : (wetG * softClip (scratchOutL[i]) + dryG * dryL);

        if (numCh >= 2)
        {
            const float dryR = dryRingR[(dryReadPos + i - kVibBaseDelay) & kRingMask];
            dstR[i] = bypassed ? dryR : (wetG * softClip (scratchOutR[i]) + dryG * dryR);
        }
    }

    dryWritePos = (dryWritePos + N) & kRingMask;
    dryReadPos  = (dryReadPos  + N) & kRingMask;
}
