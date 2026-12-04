#pragma once

// Meridian "Signal white", dark theme, for AllPitch (~/meridian-ui-kit), from
// Rebound's copy. Grayscale everywhere; the only hue is the blue that marks
// the pitch level in the crystal.
//
// Inter is the only typeface. Numbers are Inter too, drawn with every digit in
// an equal-width cell (drawNumber) so they do not jitter as they change.
//
// Buttons pick their style from properties: "style" = "primary" (always
// filled); "fontSize" sets the text size. A toggled-on button is filled.

#include <juce_gui_basics/juce_gui_basics.h>

namespace ui
{

namespace col
{
    const juce::Colour canvas     { 0xff0f0f0e };
    const juce::Colour surface    { 0xff171716 };
    const juce::Colour surfaceSub { 0xff1f1f1d };
    const juce::Colour rule       { 0xff2e2e2b };
    const juce::Colour ruleStrong { 0xff43423e };
    const juce::Colour ink900     { 0xfff2f1ee };
    const juce::Colour ink700     { 0xffc6c4be };
    const juce::Colour ink500     { 0xff8f8e88 };     // the quietest text
    const juce::Colour ink300     { 0xff767670 };     // never text
    const juce::Colour accent     { 0xff85b7eb };     // the pitch level and the harmony lines
}

struct Fonts
{
    enum Weight { Regular, Medium, SemiBold };
    static juce::Font sans (float height, Weight w = Regular);
};

juce::String minus (juce::String s);                     // ASCII '-' -> U+2212 for display

// Text with equal-width digits.
float numberWidth (const juce::String&, const juce::Font&);
void drawNumber (juce::Graphics&, const juce::String&, juce::Rectangle<float>, juce::Justification, const juce::Font&);

void drawCard (juce::Graphics&, juce::Rectangle<float>, juce::Colour fill = col::surface, juce::Colour edge = col::rule);

inline constexpr float kDisabledAlpha = 0.4f;

class Look : public juce::LookAndFeel_V4
{
public:
    Look();

    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool hover, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool hover, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int) override;
    void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawCornerResizer (juce::Graphics&, int w, int h, bool over, bool dragging) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String&, juce::Point<int> pos, juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String&, int w, int h) override;
};

} // namespace ui
