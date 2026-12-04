#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "ui/MeridianLook.h"

#include <functional>

// ── SnappingSlider ────────────────────────────────────────────────────────────
// Subclasses juce::Slider and overrides snapValue() to implement magnetic snap.
// JUCE calls snapValue() on every mouse-drag event. Returning the snapped value
// makes the knob stick; returning the raw value lets it pass through normally.
// The user escapes the snap zone by dragging far enough past it.
class SnappingSlider : public juce::Slider
{
public:
    void addSnapPoint (double value, double radius)
    {
        snapPoints.add ({ value, radius });
    }

    double snapValue (double v, const DragMode) override
    {
        for (auto& sp : snapPoints)
            if (std::abs (v - sp.value) < sp.radius)
                return sp.value;
        return v;
    }

private:
    struct SnapPoint { double value, radius; };
    juce::Array<SnapPoint> snapPoints;
};

// A small "i" in a circle. Its tooltip explains the control next to it.
class InfoIcon : public juce::Component, public juce::SettableTooltipClient
{
public:
    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat().reduced (1.0f);
        const bool over = isMouseOver();
        g.setColour (over ? ui::col::ink300 : ui::col::ruleStrong);
        g.drawEllipse (b, 1.0f);
        g.setColour (over ? ui::col::ink900 : ui::col::ink500);
        g.setFont (ui::Fonts::sans (10.0f, ui::Fonts::Medium));
        g.drawText ("i", getLocalBounds(), juce::Justification::centred, false);
    }
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit  (const juce::MouseEvent&) override { repaint(); }
};

// A round knob with its name and value under it (the same drawing as Rebound's).
// fromCentre draws the value arc from the middle of the range, for Pitch.
class Knob : public SnappingSlider
{
public:
    Knob (const juce::String& name, std::function<juce::String (double)> valueText, bool fromCentre = false);
    void paint (juce::Graphics&) override;

    static constexpr int kHeight = 124;

private:
    juce::String name;
    std::function<juce::String (double)> valueText;
    bool fromCentre;
};

class PitchShifterPluginAudioProcessorEditor
    : public juce::AudioProcessorEditor,
      private juce::AudioProcessorValueTreeState::Listener,
      private juce::Timer
{
public:
    PitchShifterPluginAudioProcessorEditor (PitchShifterPluginAudioProcessor&);
    ~PitchShifterPluginAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void timerCallback() override;
    void updateChordButtons (int selectedIndex);

    // ── Crystal (left card) ──────────────────────────────────────────────────────
    // Builds a tall diamond (top/right/bottom/left points) inside the given bounds.
    juce::Path makeDiamondPath (juce::Rectangle<float> bounds) const;
    // The diamond's bounding rectangle within the left card.
    juce::Rectangle<float> getDiamondBounds() const;
    // Liquid that fills the diamond from the bottom up to `pitchNorm` (0..1).
    void drawLiquid (juce::Graphics& g, juce::Path diamondPath,
                     juce::Rectangle<float> diamondBounds, float pitchNorm);

    // Liquid state (driven by the timer).
    float currentPitch     = 0.0f;   // live pitch value (semitones)
    float currentPitchNorm = 0.5f;   // 0..1 mapped pitch level
    float liquidPhase      = 0.0f;   // animation clock (advances with ripple speed)

    // ── Reactive liquid state (read from live parameters each timer tick) ─────────
    // These layer extra reactions on top of the pitch-driven height. They are only
    // ever written in timerCallback() and only ever read in paint()/drawLiquid().
    float liquidMixAmount  = 1.0f;   // 0..1 from mix       → liquid opacity
    float liquidGainBright = 0.5f;   // 0..1 from gain      → liquid vibrancy + waterline
    float liquidTurbulence = 0.0f;   // 0..1 from humanise  → surface turbulence
    float liquidRippleSpeed = 1.0f;  // multiplier from wobble → ripple/bubble speed
    float liquidGlowAmount = 1.0f;   // 0..1 from formant   → blue tint of the liquid
    float liquidWidth      = 0.0f;   // 0..1 from width     → diamond width
    float liquidBubbleScale = 1.0f;  // size multiplier from tighten → bubble radius
    int   liquidChordMode  = 0;      // 0=Off,1=3rd,2=5th,3=Oct,4=Pwr

    // ── Bubble streams ────────────────────────────────────────────────────────────
    // Each bubble rises from the bottom of the liquid (fy=1) toward the surface
    // (fy=0). Advanced in the timer at a rate scaled by liquidRippleSpeed, so they
    // stream up quickly at high Wobble and drift lazily at low Wobble. When a bubble
    // crosses the surface it resets to the bottom at a new x. fx/fy are fractions.
    static constexpr int kNumBubbles = 4;
    float bubbleX[kNumBubbles] = { 0.40f, 0.58f, 0.48f, 0.52f };  // 0..1 across width
    float bubbleY[kNumBubbles] = { 0.45f, 0.65f, 0.82f, 0.95f };  // 1 = bottom, 0 = surface
    float bubbleR[kNumBubbles] = { 2.0f, 2.5f, 2.0f, 1.5f };      // radius in px

    // Glitch effect (triggered when pitch crosses a semitone boundary).
    int   lastPitchSemitone = 0;     // last integer semitone seen by the timer
    float glitchAmount      = 0.0f;  // 0 = none, 1 = full; decays each tick

    PitchShifterPluginAudioProcessor& audioProcessor;
    ui::Look lnf;
    juce::TooltipWindow tooltipWindow;

    // CORE (magnetic snap at key values)
    Knob pitchSlider, mixSlider, gainSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>
        pitchAttachment, mixAttachment, gainAttachment;

    // VOICE (humanise and wobble get snap at 0%)
    Knob formantSlider, widthSlider, humaniseSlider, wobbleSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>
        formantAttachment, humaniseAttachment, wobbleAttachment, widthAttachment;

    // TONE
    juce::Slider tightenSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>
        tightenAttachment;
    juce::TextButton chordButtons[5];
    juce::TextButton gainCompButton;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>
        gainCompAttachment;

    // BYPASS button (header bar, right side)
    juce::TextButton bypassButton;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>
        bypassAttachment;

    InfoIcon infoIcons[9];

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PitchShifterPluginAudioProcessorEditor)
};
