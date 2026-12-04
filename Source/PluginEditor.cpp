#include "PluginEditor.h"
#include <cmath>
#include <cstring>

// The look is Meridian "Signal white" dark, the same as Rebound and Mend: colours,
// Inter and the button and slider drawing come from ui/MeridianLook.
using namespace ui;

// ---------------------------------------------------------------
// Layout  (window = 760 x 540)
// ---------------------------------------------------------------
static constexpr int kWinW    = 760;
static constexpr int kWinH    = 540;
static constexpr int kPad     = 24;
static constexpr int kHeaderY = 20;                     // title and Bypass, 32 tall
static constexpr int kTop     = 72;                     // top of the card and the controls
static constexpr int kBottom  = 494;                    // bottom of the card and the controls

// The crystal card (left).
static constexpr int kCardX = kPad;
static constexpr int kCardW = 210;

// The controls (right of the card).
static constexpr int kContentX = kCardX + kCardW + 24;          // 258
static constexpr int kContentW = kWinW - kPad - kContentX;      // 478

static constexpr int kSecH    = 22;                     // section label height
static constexpr int kSec1Y   = kTop;                   // Core
static constexpr int kKnob1Y  = kSec1Y + 24;
static constexpr int kSec2Y   = kKnob1Y + Knob::kHeight + 8;    // Voice and movement
static constexpr int kKnob2Y  = kSec2Y + 24;
static constexpr int kSec3Y   = kKnob2Y + Knob::kHeight + 12;   // Tone and mode
static constexpr int kPillY   = kSec3Y + 26;            // chord buttons, 32 tall
static constexpr int kRowY    = kBottom - 32;           // Tighten and Gain comp, 32 tall

// The Tighten row, left to right: name, info, slider, value, info, Gain comp.
static constexpr int kGcW        = 104;
static constexpr int kGcX        = kContentX + kContentW - kGcW;
static constexpr int kTightenX   = kContentX + 84;
static constexpr int kTightenW   = 208;
static constexpr int kTightenValX = kTightenX + kTightenW + 4;
static constexpr int kTightenValW = 44;

// Left edge and width of column i of n across the controls.
static int colX (int i, int n) { return kContentX + i * kContentW / n; }
static int colW (int n)        { return kContentW / n; }

static juce::String percentText (double v) { return juce::String ((int) std::lround (v * 100.0)) + "%"; }

// ---------------------------------------------------------------
// Knob: Rebound's knob. A 3 px arc, a dial with a pointer, then the name and
// the value under it.
// ---------------------------------------------------------------
Knob::Knob (const juce::String& n, std::function<juce::String (double)> text, bool centre)
    : name (n), valueText (std::move (text)), fromCentre (centre)
{
    setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    setTitle (n);
}

void Knob::paint (juce::Graphics& g)
{
    using namespace juce;
    const auto area = getLocalBounds().toFloat();
    const auto dial = Rectangle<float> (64.0f, 64.0f).withCentre ({ area.getCentreX(), 40.0f });
    const float start = MathConstants<float>::pi * 1.25f, end = MathConstants<float>::pi * 2.75f;
    const float angle = start + (float) valueToProportionOfLength (getValue()) * (end - start);
    const float from = fromCentre ? 0.5f * (start + end) : start;
    const auto c = dial.getCentre();
    const float radius = 28.0f;

    Path track, value;
    track.addCentredArc (c.x, c.y, radius, radius, 0.0f, start, end, true);
    value.addCentredArc (c.x, c.y, radius, radius, 0.0f, jmin (from, angle), jmax (from, angle), true);
    g.setColour (col::ruleStrong);
    g.strokePath (track, PathStrokeType (3.0f, PathStrokeType::curved, PathStrokeType::rounded));
    g.setColour (col::ink900);
    if (std::abs (angle - from) > 0.01f)
        g.strokePath (value, PathStrokeType (3.0f, PathStrokeType::curved, PathStrokeType::rounded));

    g.setColour (col::surfaceSub);
    g.fillEllipse (dial.reduced (11.0f));
    g.setColour (col::ink900);
    const Point<float> dir (std::sin (angle), -std::cos (angle));
    g.drawLine (Line<float> (c + dir * 8.0f, c + dir * 19.0f), 2.0f);

    if (hasKeyboardFocus (false))
    {
        g.setColour (col::ink300);
        g.drawEllipse (dial.expanded (3.0f), 1.0f);
    }

    g.setColour (col::ink700);
    g.setFont (Fonts::sans (13.0f, Fonts::Medium));
    g.drawText (name, Rectangle<float> (area.getX(), 80.0f, area.getWidth(), 18.0f), Justification::centred, false);
    g.setColour (col::ink500);
    drawNumber (g, valueText (getValue()), Rectangle<float> (area.getX(), 99.0f, area.getWidth(), 16.0f), Justification::centred, Fonts::sans (12.0f));
}

// ---------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------
PitchShifterPluginAudioProcessorEditor::PitchShifterPluginAudioProcessorEditor
    (PitchShifterPluginAudioProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p),
      tooltipWindow (this, 600),
      pitchSlider ("Pitch", [] (double v) { return minus ((v >= 0.0 ? "+" : "") + juce::String (v, 1) + " st"); }, true),
      mixSlider ("Mix", percentText),
      gainSlider ("Gain", [] (double v) { return juce::String (v, 2) + "x"; }),
      formantSlider ("Formant", percentText),
      widthSlider ("Width", percentText),
      humaniseSlider ("Humanise", percentText),
      wobbleSlider ("Wobble", [] (double v) { return juce::String (v < 0.01 ? "Off" : (v < 0.33 ? "Slow" : (v < 0.66 ? "Medium" : "Fast"))); })
{
    setLookAndFeel (&lnf);

    for (auto* k : { &pitchSlider, &mixSlider, &gainSlider, &formantSlider, &widthSlider, &humaniseSlider, &wobbleSlider })
        addAndMakeVisible (*k);

    // Tighten: horizontal slider. Its value is drawn by paint().
    tightenSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    tightenSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    tightenSlider.setTitle ("Tighten");
    tightenSlider.onValueChange = [this] { repaint (kTightenValX, kRowY, kTightenValW, 32); };
    addAndMakeVisible (tightenSlider);

    // ── Snap points (Problem 4 — magnetic soft locking) ─────────────────────────
    // Pitch: every whole semitone ±0.15 st, stronger snap at 0 / ±12 (±0.35 st)
    for (int i = -12; i <= 12; ++i)
        pitchSlider.addSnapPoint (i, (i == 0 || i == 12 || i == -12) ? 0.35 : 0.15);
    // Mix: snap at 0% and 100%
    mixSlider.addSnapPoint (0.0, 0.03);
    mixSlider.addSnapPoint (1.0, 0.03);
    // Gain: snap at unity gain (1.00x)
    gainSlider.addSnapPoint (1.0, 0.05);
    // Humanise and Wobble: snap at fully off (0%)
    humaniseSlider.addSnapPoint (0.0, 0.03);
    wobbleSlider.addSnapPoint (0.0, 0.03);

    // Attachments
    pitchAttachment    = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>
        (audioProcessor.apvts, "pitchSemitones",    pitchSlider);
    mixAttachment      = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>
        (audioProcessor.apvts, "mix",               mixSlider);
    gainAttachment     = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>
        (audioProcessor.apvts, "outputGain",        gainSlider);
    formantAttachment  = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>
        (audioProcessor.apvts, "formant",           formantSlider);
    humaniseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>
        (audioProcessor.apvts, "humanise",          humaniseSlider);
    widthAttachment    = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>
        (audioProcessor.apvts, "stereoWidth",       widthSlider);
    tightenAttachment  = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>
        (audioProcessor.apvts, "tighten",           tightenSlider);
    wobbleAttachment   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>
        (audioProcessor.apvts, "wobbleRate",        wobbleSlider);

    // Chord buttons
    static const char* kChordLabels[] = { "Off", "3rd", "5th", "Octave", "Power" };
    for (int i = 0; i < 5; ++i)
    {
        chordButtons[i].setButtonText (kChordLabels[i]);
        chordButtons[i].setClickingTogglesState (false);
        chordButtons[i].onClick = [this, i]
        {
            if (auto* param = audioProcessor.apvts.getParameter ("chordMode"))
            {
                param->beginChangeGesture();
                param->setValueNotifyingHost ((float) i / 4.0f);
                param->endChangeGesture();
            }
            updateChordButtons (i);
        };
        addAndMakeVisible (chordButtons[i]);
    }
    updateChordButtons ((int) std::round (
        audioProcessor.apvts.getRawParameterValue ("chordMode")->load()));

    // Gain Comp toggle
    gainCompButton.setButtonText ("Gain comp");
    gainCompButton.setClickingTogglesState (true);
    addAndMakeVisible (gainCompButton);
    gainCompAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>
        (audioProcessor.apvts, "gainComp", gainCompButton);

    // ── Bypass button ────────────────────────────────────────────────────────────
    bypassButton.setButtonText ("Bypass");
    bypassButton.setClickingTogglesState (true);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>
        (audioProcessor.apvts, "bypass", bypassButton);

    // Parameter listeners
    audioProcessor.apvts.addParameterListener ("chordMode", this);
    audioProcessor.apvts.addParameterListener ("gainComp",  this);
    audioProcessor.apvts.addParameterListener ("bypass",    this);

    // Info icons
    static const char* kTips[] =
    {
        "Pitch: shifts the signal in semitones.",
        "Mix: dry/wet blend. 100% = fully processed.",
        "Gain: output level. 1.00x = unity gain.",
        "Formant: preserves vocal character when pitch shifting.",
        "Humanise: adds slow random pitch drift for a more organic sound.",
        "Width: spreads the stereo image with a short Haas delay.",
        "Tighten: high-pass filter on the wet signal. Removes low-end mud.",
        "Chord Mode: adds harmony voices at musical intervals.",
        "Gain Comp: equal-power crossfade keeps perceived loudness constant."
    };
    for (int i = 0; i < 9; ++i)
    {
        infoIcons[i].setTooltip (kTips[i]);
        addAndMakeVisible (infoIcons[i]);
    }

    // Seed liquid state from the live pitch so the diamond is correct on first open.
    currentPitch      = audioProcessor.apvts.getRawParameterValue ("pitchSemitones")->load();
    currentPitchNorm  = juce::jlimit (0.0f, 1.0f, (currentPitch + 12.0f) / 24.0f);
    lastPitchSemitone = (int) std::lround (currentPitch);

    setSize (kWinW, kWinH);

    // Drive the liquid level, glitch decay and ripple animation at 30Hz.
    startTimerHz (30);
}

PitchShifterPluginAudioProcessorEditor::~PitchShifterPluginAudioProcessorEditor()
{
    stopTimer();
    audioProcessor.apvts.removeParameterListener ("chordMode", this);
    audioProcessor.apvts.removeParameterListener ("gainComp",  this);
    audioProcessor.apvts.removeParameterListener ("bypass",    this);
    setLookAndFeel (nullptr);
}

// ---------------------------------------------------------------
// parameterChanged
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessorEditor::parameterChanged
    (const juce::String& parameterID, float newValue)
{
    if (parameterID == "chordMode")
    {
        int idx = (int) std::round (newValue);
        juce::MessageManager::callAsync ([this, idx] { updateChordButtons (idx); });
    }
    else if (parameterID == "gainComp" || parameterID == "bypass")
    {
        juce::MessageManager::callAsync ([this] { repaint(); });
    }
}

// ---------------------------------------------------------------
// timerCallback — drives the liquid level, glitch and ripple at 30Hz
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessorEditor::timerCallback()
{
    float pitch = audioProcessor.apvts.getRawParameterValue ("pitchSemitones")->load();
    currentPitch     = pitch;
    currentPitchNorm = juce::jlimit (0.0f, 1.0f, (pitch + 12.0f) / 24.0f);

    // ── Read the other live parameters and map them to reactive liquid state ──────
    // Mix (0..1) drives opacity directly.
    liquidMixAmount = juce::jlimit (0.0f, 1.0f,
        audioProcessor.apvts.getRawParameterValue ("mix")->load());

    // Gain (0..2, unity = 1.0) → 0..1 brightness, so unity maps to 0.5.
    {
        constexpr float gainMin = 0.0f, gainMax = 2.0f;
        float gain = audioProcessor.apvts.getRawParameterValue ("outputGain")->load();
        liquidGainBright = juce::jlimit (0.0f, 1.0f, (gain - gainMin) / (gainMax - gainMin));
    }

    // Humanise (0..1) → surface turbulence.
    liquidTurbulence = juce::jlimit (0.0f, 1.0f,
        audioProcessor.apvts.getRawParameterValue ("humanise")->load());

    // Wobble (continuous 0..1) → ripple speed multiplier, mapped to ~0.3..2.5.
    {
        float wobble = juce::jlimit (0.0f, 1.0f,
            audioProcessor.apvts.getRawParameterValue ("wobbleRate")->load());
        liquidRippleSpeed = 0.3f + wobble * 2.2f;
    }

    // Formant (0..1) → how blue the liquid is.
    liquidGlowAmount = juce::jlimit (0.0f, 1.0f,
        audioProcessor.apvts.getRawParameterValue ("formant")->load());

    // Stereo Width (0..1) → diamond width (0 = base width, 1 = subtly wider).
    liquidWidth = juce::jlimit (0.0f, 1.0f,
        audioProcessor.apvts.getRawParameterValue ("stereoWidth")->load());

    // Tighten (0..1) → bubble size multiplier (smaller .. larger).
    {
        float tighten = juce::jlimit (0.0f, 1.0f,
            audioProcessor.apvts.getRawParameterValue ("tighten")->load());
        liquidBubbleScale = 0.6f + tighten * 1.4f;   // 0.6x .. 2.0x
    }

    // Chord mode index (0..4).
    liquidChordMode = (int) std::lround (
        audioProcessor.apvts.getRawParameterValue ("chordMode")->load());

    // Glitch trigger when the integer semitone changes.
    int semi = (int) std::lround (pitch);
    if (semi != lastPitchSemitone)
    {
        glitchAmount      = 1.0f;
        lastPitchSemitone = semi;
    }
    glitchAmount *= 0.8f;   // decay toward 0

    // Continuous ripple motion. Advances faster when wobble is higher, so the surface
    // waves travel quicker. Bounded to avoid float precision drift over long sessions.
    liquidPhase += 0.05f * liquidRippleSpeed;
    if (liquidPhase > juce::MathConstants<float>::twoPi * 100.0f)
        liquidPhase -= juce::MathConstants<float>::twoPi * 100.0f;

    // Bubbles rise toward the surface, faster when Wobble (ripple speed) is higher.
    // A small per-bubble offset keeps them from moving in lockstep. When one passes
    // the surface it resets to the bottom at a fresh x.
    for (int i = 0; i < kNumBubbles; ++i)
    {
        bubbleY[i] -= (0.003f + 0.0015f * (float) i) * liquidRippleSpeed;
        if (bubbleY[i] <= 0.0f)
        {
            bubbleY[i] = 1.0f;
            bubbleX[i] = 0.30f + juce::Random::getSystemRandom().nextFloat() * 0.40f;
        }
    }

    // Repaint only the crystal card (readout + diamond), for efficiency.
    repaint (kCardX, kTop, kCardW, kBottom - kTop);
}

void PitchShifterPluginAudioProcessorEditor::updateChordButtons (int sel)
{
    for (int i = 0; i < 5;  ++i)
        chordButtons[i].setToggleState (i == sel, juce::dontSendNotification);
    repaint();
}

// ---------------------------------------------------------------
// Diamond geometry
// ---------------------------------------------------------------
juce::Path PitchShifterPluginAudioProcessorEditor::makeDiamondPath
    (juce::Rectangle<float> b) const
{
    juce::Path p;
    p.startNewSubPath (b.getCentreX(), b.getY());        // top point
    p.lineTo          (b.getRight(),   b.getCentreY());  // right point
    p.lineTo          (b.getCentreX(), b.getBottom());   // bottom point
    p.lineTo          (b.getX(),       b.getCentreY());  // left point
    p.closeSubPath();
    return p;
}

juce::Rectangle<float> PitchShifterPluginAudioProcessorEditor::getDiamondBounds() const
{
    // Width reacts to the Stereo Width control: base 90px at 0%, up to ~1.4x at 100%.
    // Kept tasteful so the diamond widens noticeably but never sprawls across the card.
    const float w = 90.0f * (1.0f + liquidWidth * 0.40f);
    constexpr float h = 290.0f;
    float cx     = kCardX + kCardW * 0.5f;            // horizontal centre of the card
    float top    = (float) kTop + 96.0f;              // below the pitch readout
    float availH = (float) kBottom - 16.0f - top;     // remaining vertical space
    float y      = top + (availH - h) * 0.5f;         // vertically centred in that space
    return { cx - w * 0.5f, y, w, h };
}

// ---------------------------------------------------------------
// drawLiquid — the liquid inside the diamond, level = pitchNorm (0..1)
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessorEditor::drawLiquid
    (juce::Graphics& g, juce::Path diamondPath,
     juce::Rectangle<float> b, float pitchNorm)
{
    pitchNorm = juce::jlimit (0.0f, 1.0f, pitchNorm);

    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (diamondPath);            // everything below is clipped to the diamond

    const float surfaceY = b.getBottom() - pitchNorm * b.getHeight();

    // ── Mix → liquid opacity ──────────────────────────────────────────────────────
    // At mix 0 the liquid is a faint ghost (0.15 alpha), at mix 1 it is full and rich
    // (0.95 alpha). Multiplies the alpha of the body, ripple and bubbles. The surface
    // highlight uses this too but is floored below so the waterline (pitch level) is
    // always readable even when fully dry.
    const float liquidOpacity = 0.15f + liquidMixAmount * 0.80f;

    // ── Humanise → surface turbulence ─────────────────────────────────────────────
    // The surface is a sum of sine components sampled across the width. At low
    // turbulence only the first smooth wave shows; as turbulence rises the higher-
    // frequency components fade in, making the surface choppy and agitated.
    //   ampMul   : scales overall amplitude (1.0 = main surface, <1 = subtler ripple)
    //   phaseMul : scales how fast this line travels (feeds off liquidPhase / wobble)
    auto buildSurface = [&] (float baseY, float ampMul, float phaseMul) -> juce::Path
    {
        juce::Path wave;
        const float left   = b.getX();
        const float right  = b.getRight();
        const float step   = 4.0f;   // fine sampling → smooth organic curve, not triangular
        const float baseAmp = (2.0f + liquidTurbulence * 9.0f) * ampMul;  // calm 2px → choppy 11px
        const float ph      = liquidPhase * phaseMul;
        bool started = false;
        for (float x = left; x <= right + step * 0.5f; x += step)
        {
            float xx = juce::jmin (x, right);                  // land exactly on the right edge
            // Several sine octaves at irregular frequencies/phases. The first two are
            // always present (gentle organic motion even at Humanise 0); the rest fade
            // in with turbulence to add choppy, irregular detail.
            float yOffset =
                  std::sin (xx * 0.043f + ph)         * baseAmp
                + std::sin (xx * 0.071f + ph * 1.3f)  * baseAmp * 0.25f
                + std::sin (xx * 0.097f + ph * 1.7f)  * baseAmp * 0.45f * liquidTurbulence
                + std::sin (xx * 0.151f + ph * 2.3f)  * baseAmp * 0.30f * liquidTurbulence
                + std::sin (xx * 0.271f + ph * 3.1f)  * baseAmp * 0.18f * liquidTurbulence;
            float y = baseY + yOffset;
            if (! started) { wave.startNewSubPath (xx, y); started = true; }
            else             wave.lineTo (xx, y);
        }
        return wave;
    };

    // b) LIQUID BODY — wavy top edge, filled down to the bottom with a vertical gradient.
    {
        juce::Path body = buildSurface (surfaceY, 1.0f, 1.0f);
        body.lineTo (b.getRight(), b.getBottom());
        body.lineTo (b.getX(),     b.getBottom());
        body.closeSubPath();

        // Flat gray. Gain drives how light it is: dark at low gain, light at high gain.
        // Formant mixes in the blue.
        const juce::Colour bodyCol = col::ruleStrong.interpolatedWith (col::ink500, 0.35f + 0.65f * liquidGainBright)
                                         .interpolatedWith (col::accent, 0.35f * liquidGlowAmount);
        g.setColour (bodyCol.withAlpha (0.95f * liquidOpacity));
        g.fillPath (body);
    }

    // c) SURFACE HIGHLIGHT — bright waterline stroked along the wavy top edge.
    //    It is the one blue line. Gain drives its strength and thickness.
    //    Floored at 0.6 alpha so the pitch level stays visible even at mix 0.
    {
        juce::Path surface = buildSurface (surfaceY, 1.0f, 1.0f);
        juce::Colour hiCol = col::accent;
        // Brightness 0.5 (low gain) .. 1.0 (high gain), then modulated by mix opacity.
        float hiBright     = 0.5f + liquidGainBright * 0.5f;
        float surfaceAlpha = juce::jmax (0.6f, hiBright * liquidOpacity);
        // Waterline also thickens with gain, so louder reads as a bolder surface.
        float hiThick      = 1.2f + liquidGainBright * 0.8f;   // 1.2px .. 2.0px
        g.setColour (hiCol.withAlpha (surfaceAlpha));
        g.strokePath (surface, juce::PathStrokeType (hiThick));
    }

    // d) SECONDARY RIPPLE — fainter inner line ~14px below the surface. Travels a bit
    //    faster (phaseMul 1.3) and stays subtle (ampMul 0.6) but still picks up
    //    turbulence so it gets slightly choppier as Humanise rises.
    {
        juce::Path ripple = buildSurface (surfaceY + 14.0f, 0.6f, 1.3f);
        g.setColour (col::ink900.withAlpha (0.18f * liquidOpacity));
        g.strokePath (ripple, juce::PathStrokeType (0.75f));
    }

    // e) BUBBLES — small highlights that rise through the liquid body. Positions are
    //    timer-driven (faster with Wobble). Each fades in from the bottom, is brightest
    //    mid-column, and dissolves as it reaches the surface.
    {
        auto drawBubble = [&] (float fx, float fy, float r, float a)
        {
            float bx = b.getX() + fx * b.getWidth();
            float by = surfaceY + fy * (b.getBottom() - surfaceY);
            g.setColour (col::ink900.withAlpha (a * liquidOpacity));
            g.fillEllipse (bx - r, by - r, r * 2.0f, r * 2.0f);
        };
        // Brighter overall, and a little brighter as Tighten grows (alongside the size
        // change) so Tighten reads clearly. liquidBubbleScale spans 0.6..2.0.
        float tNorm        = juce::jlimit (0.0f, 1.0f, (liquidBubbleScale - 0.6f) / 1.4f);
        float bubbleAlpha  = 0.42f + tNorm * 0.28f;   // 0.42 .. 0.70
        for (int i = 0; i < kNumBubbles; ++i)
        {
            // sin(pi) is a hair below zero in float; keep the alpha non-negative
            float depthFade = juce::jmax (0.0f, std::sin (bubbleY[i] * juce::MathConstants<float>::pi));
            drawBubble (bubbleX[i], bubbleY[i], bubbleR[i] * liquidBubbleScale, bubbleAlpha * depthFade);
        }
    }

    // ── Chord Mode → harmony voices ───────────────────────────────────────────────
    // Faint extra waterlines stacked above the main surface, each suggesting an added
    // harmony voice. They stay subtle (low-alpha blue) so the main liquid dominates.
    //   3rd → one line slightly above   5th → one line higher
    //   Oct → one line noticeably higher
    //   Pwr → two stacked lines (root + fifth + octave feel)
    if (liquidChordMode != 0)
    {
        const int extraVoices = (liquidChordMode == 4) ? 2 : 1;

        // First voice's rise above the main surface, as a fraction of the diamond height.
        const float baseRise = b.getHeight() * (liquidChordMode == 1 ? 0.10f   // 3rd
                                              : liquidChordMode == 2 ? 0.16f   // 5th
                                              : liquidChordMode == 3 ? 0.26f   // Oct
                                              :                        0.15f); // Pwr (stacks)

        for (int v = 0; v < extraVoices; ++v)
        {
            float voiceY = surfaceY - baseRise * (float) (v + 1);
            voiceY = juce::jmax (voiceY, b.getY() + 6.0f);   // never above the diamond top

            // Faint waterline — subtle amplitude, picks up turbulence and travels with phase.
            juce::Path voiceLine = buildSurface (voiceY, 0.5f, 1.0f + 0.2f * (float) v);
            float vAlpha = juce::jmax (0.0f, (0.28f - 0.05f * (float) v) * liquidOpacity);
            g.setColour (col::accent.withAlpha (vAlpha));
            g.strokePath (voiceLine, juce::PathStrokeType (1.0f));

            // A couple of small bubbles bobbing just beneath the voice line.
            float bob = std::sin (liquidPhase * 1.5f + (float) v) * 2.0f;
            auto voiceBubble = [&] (float fx, float yy, float r, float a)
            {
                float bx = b.getX() + fx * b.getWidth();
                g.setColour (col::accent.withAlpha (a * liquidOpacity));
                g.fillEllipse (bx - r, yy - r, r * 2.0f, r * 2.0f);
            };
            voiceBubble (0.45f, voiceY + 6.0f  + bob, 1.5f * liquidBubbleScale, 0.30f);
            voiceBubble (0.56f, voiceY + 10.0f - bob, 1.2f * liquidBubbleScale, 0.24f);
        }
    }

    // f) GLITCH — brief digital displacement when the pitch steps a semitone.
    //    The displaced slice is a faint, fading echo (alpha follows glitchAmount and
    //    Mix opacity) rather than a full-brightness copy — otherwise it overlaps the
    //    real body near the surface and washes the top of the liquid bright white
    //    while the Pitch knob is dragged.
    if (glitchAmount > 0.01f)
    {
        float dx = glitchAmount * 8.0f;

        // Displaced slice: re-draw the liquid body shifted horizontally, clipped to
        // a thin horizontal band near the surface. Kept dim so the overlap reads as a
        // subtle digital tear, not a bright patch.
        {
            juce::Graphics::ScopedSaveState s2 (g);
            g.reduceClipRegion (juce::Rectangle<int> (
                (int) b.getX(), (int) surfaceY, (int) b.getWidth(), 18));
            g.addTransform (juce::AffineTransform::translation (dx, 0.0f));

            juce::Path body = buildSurface (surfaceY, 1.0f, 1.0f);
            body.lineTo (b.getRight(), b.getBottom());
            body.lineTo (b.getX(),     b.getBottom());
            body.closeSubPath();

            float ga = 0.35f * glitchAmount * liquidOpacity;   // fades with the effect + Mix
            g.setColour (col::ink500.withAlpha (ga));
            g.fillPath (body);
        }

        // Two thin scanlines across the diamond in the blue.
        g.setColour (col::accent.withAlpha (glitchAmount * 0.22f));
        g.fillRect (b.getX(), surfaceY + 6.0f,  b.getWidth(), 1.0f);
        g.fillRect (b.getX(), surfaceY + 22.0f, b.getWidth(), 1.0f);
    }
}

// ---------------------------------------------------------------
// paint()
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessorEditor::paint (juce::Graphics& g)
{
    using juce::Justification;
    using juce::Rectangle;

    g.fillAll (col::canvas);

    // ── Header ──────────────────────────────────────────────────
    g.setColour (col::ink900);
    g.setFont (Fonts::sans (22.0f, Fonts::SemiBold));
    g.drawText ("AllPitch", Rectangle<int> (kPad, kHeaderY, 200, 32), Justification::centredLeft, false);

    // ── Crystal card (left) ─────────────────────────────────────
    const auto card = Rectangle<float> ((float) kCardX, (float) kTop, (float) kCardW, (float) (kBottom - kTop));
    drawCard (g, card);

    // Pitch readout, above the crystal.
    {
        const int semi = (int) std::lround (currentPitch);
        const juce::String text = minus ((semi > 0 ? "+" : "") + juce::String (semi));
        g.setColour (col::ink900);
        drawNumber (g, text, Rectangle<float> (card.getX(), card.getY() + 20.0f, card.getWidth(), 48.0f),
                    Justification::centred, Fonts::sans (40.0f, Fonts::SemiBold));
        g.setColour (col::ink500);
        g.setFont (Fonts::sans (12.0f));
        g.drawText ("semitones", Rectangle<float> (card.getX(), card.getY() + 68.0f, card.getWidth(), 16.0f),
                    Justification::centred, false);
    }

    {
        const auto db = getDiamondBounds();
        const juce::Path diamond = makeDiamondPath (db);

        g.setColour (col::canvas);
        g.fillPath (diamond);

        // The liquid inside the diamond (clipped to it). Its level follows the pitch
        // (timer-driven, so host automation and preset recall update it too).
        drawLiquid (g, diamond, db, currentPitchNorm);

        g.setColour (col::ruleStrong);
        g.strokePath (diamond, juce::PathStrokeType (1.0f));

        // Tick marks at the widest points, just outside the edge: the level of 0 semitones.
        const float midY = db.getCentreY();
        g.fillRect (db.getX() - 12.0f, midY, 8.0f, 1.0f);
        g.fillRect (db.getRight() + 4.0f, midY, 8.0f, 1.0f);
    }

    // ── Controls (right) ────────────────────────────────────────
    // A section name with a thin rule to its right, ending at ruleRight.
    auto drawSectionTitle = [&] (const juce::String& text, int y, int ruleRight)
    {
        const auto f = Fonts::sans (12.0f);
        g.setColour (col::ink500);
        g.setFont (f);
        g.drawText (text, Rectangle<int> (kContentX, y, kContentW, kSecH), Justification::centredLeft, false);
        const int ruleX = kContentX + (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, text)) + 12;
        g.setColour (col::rule);
        g.fillRect (ruleX, y + kSecH / 2, ruleRight - ruleX, 1);
    };

    const int right = kContentX + kContentW;
    drawSectionTitle ("Core", kSec1Y, right);
    drawSectionTitle ("Voice and movement", kSec2Y, right);
    drawSectionTitle ("Tone and mode", kSec3Y, right - 22);     // the chord info icon sits at the end

    // Tighten: name on the left, value after the slider.
    g.setColour (col::ink700);
    g.setFont (Fonts::sans (13.0f, Fonts::Medium));
    g.drawText ("Tighten", Rectangle<int> (kContentX, kRowY, 60, 32), Justification::centredLeft, false);
    g.setColour (col::ink900);
    drawNumber (g, percentText (tightenSlider.getValue()),
                Rectangle<float> ((float) kTightenValX, (float) kRowY, (float) kTightenValW, 32.0f),
                Justification::centredRight, Fonts::sans (13.0f, Fonts::Medium));
}

// ---------------------------------------------------------------
// resized()
// ---------------------------------------------------------------
void PitchShifterPluginAudioProcessorEditor::resized()
{
    bypassButton.setBounds (getWidth() - kPad - 84, kHeaderY, 84, 32);

    // ── Core (3 knobs) ──────────────────────────────────────────
    pitchSlider.setBounds (colX (0, 3), kKnob1Y, colW (3), Knob::kHeight);
    mixSlider.setBounds   (colX (1, 3), kKnob1Y, colW (3), Knob::kHeight);
    gainSlider.setBounds  (colX (2, 3), kKnob1Y, colW (3), Knob::kHeight);

    // ── Voice and movement (4 knobs) ────────────────────────────
    formantSlider.setBounds  (colX (0, 4), kKnob2Y, colW (4), Knob::kHeight);
    widthSlider.setBounds    (colX (1, 4), kKnob2Y, colW (4), Knob::kHeight);
    humaniseSlider.setBounds (colX (2, 4), kKnob2Y, colW (4), Knob::kHeight);
    wobbleSlider.setBounds   (colX (3, 4), kKnob2Y, colW (4), Knob::kHeight);

    // ── Tone and mode ───────────────────────────────────────────
    // Chord buttons span the content width.
    {
        const int n = 5, gap = 6;
        auto left = [&] (int i) { return kContentX + i * (kContentW + gap) / n; };
        for (int i = 0; i < n; ++i)
            chordButtons[i].setBounds (left (i), kPillY, left (i + 1) - gap - left (i), 32);
    }

    tightenSlider.setBounds (kTightenX, kRowY, kTightenW, 32);
    gainCompButton.setBounds (kGcX, kRowY, kGcW, 32);

    // ── Info icons ──────────────────────────────────────────────
    // Each knob's icon sits at the top right of its dial.
    auto iconNextToKnob = [] (Knob& k, InfoIcon& icon)
    {
        icon.setBounds (k.getBounds().getCentreX() + 34, k.getY() + 4, 14, 14);
    };
    iconNextToKnob (pitchSlider,    infoIcons[0]);
    iconNextToKnob (mixSlider,      infoIcons[1]);
    iconNextToKnob (gainSlider,     infoIcons[2]);
    iconNextToKnob (formantSlider,  infoIcons[3]);
    iconNextToKnob (humaniseSlider, infoIcons[4]);
    iconNextToKnob (widthSlider,    infoIcons[5]);

    infoIcons[6].setBounds (kContentX + 58, kRowY + 9, 14, 14);                     // Tighten: after its name
    infoIcons[7].setBounds (kContentX + kContentW - 14, kSec3Y + 4, 14, 14);        // Chord mode: end of the section rule
    infoIcons[8].setBounds (kGcX - 22, kRowY + 9, 14, 14);                          // Gain comp: left of the button
}
