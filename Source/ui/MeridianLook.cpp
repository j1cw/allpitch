#include "MeridianLook.h"
#include "BinaryData.h"

#include <cmath>

namespace ui
{

using namespace juce;

namespace
{
Typeface::Ptr load (const void* data, size_t size) { return Typeface::createSystemTypefaceFor (data, size); }

String styleOf (const Component& c) { return c.getProperties().getWithDefault ("style", {}).toString(); }

bool isDigit (juce_wchar c) { return c >= '0' && c <= '9'; }

float charWidth (juce_wchar c, const Font& f, float cell)
{
    return isDigit (c) ? cell : GlyphArrangement::getStringWidth (f, String::charToString (c));
}

TextLayout tooltipLayout (const String& text)
{
    AttributedString s;
    s.setJustification (Justification::centredLeft);
    s.append (text, Fonts::sans (12.0f), col::ink900);
    TextLayout layout;
    layout.createLayout (s, 280.0f);
    return layout;
}
}

Font Fonts::sans (float height, Weight w)
{
    static Typeface::Ptr reg  = load (BinaryData::InterRegular_ttf, BinaryData::InterRegular_ttfSize);
    static Typeface::Ptr med  = load (BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize);
    static Typeface::Ptr semi = load (BinaryData::InterSemiBold_ttf, BinaryData::InterSemiBold_ttfSize);
    return Font (FontOptions (w == SemiBold ? semi : (w == Medium ? med : reg)).withHeight (height));
}

String minus (String s)
{
    return s.replace ("-", String::charToString ((juce_wchar) 0x2212));
}

float numberWidth (const String& text, const Font& f)
{
    const float cell = GlyphArrangement::getStringWidth (f, "0");
    float w = 0.0f;
    for (auto c : text) w += charWidth (c, f, cell);
    return w;
}

void drawNumber (Graphics& g, const String& text, Rectangle<float> area, Justification j, const Font& f)
{
    const float cell = GlyphArrangement::getStringWidth (f, "0");
    const float total = numberWidth (text, f);
    float x = area.getX();
    if (j.testFlags (Justification::right))                   x = area.getRight() - total;
    else if (j.testFlags (Justification::horizontallyCentred)) x = area.getCentreX() - 0.5f * total;
    g.setFont (f);
    for (auto c : text)
    {
        const float w = charWidth (c, f, cell);
        g.drawText (String::charToString (c), Rectangle<float> (x - 4.0f, area.getY(), w + 8.0f, area.getHeight()), Justification::centred, false);
        x += w;
    }
}

void drawCard (Graphics& g, Rectangle<float> r, Colour fill, Colour edge)
{
    g.setColour (fill);
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (edge);
    g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);
}

Look::Look()
{
    setColour (Label::textColourId, col::ink900);
    setColour (TooltipWindow::backgroundColourId, col::surface);
    setColour (TooltipWindow::textColourId, col::ink900);
    setColour (TooltipWindow::outlineColourId, col::ruleStrong);
}

// A 4 px track with a 12 px thumb.
void Look::drawLinearSlider (Graphics& g, int x, int y, int w, int h, float, float, float, Slider::SliderStyle, Slider& s)
{
    const auto r = Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    const float cy = r.getCentreY(), x0 = r.getX() + 6.0f, x1 = r.getRight() - 6.0f;
    const float px = x0 + (float) s.valueToProportionOfLength (s.getValue()) * (x1 - x0);
    g.setColour (col::ruleStrong);
    g.fillRoundedRectangle (Rectangle<float> (x0 - 6.0f, cy - 2.0f, x1 - x0 + 12.0f, 4.0f), 2.0f);
    g.setColour (col::ink900);
    if (px > x0 + 0.5f)
        g.fillRoundedRectangle (Rectangle<float> (x0 - 6.0f, cy - 2.0f, px - x0 + 6.0f, 4.0f), 2.0f);
    g.fillEllipse (Rectangle<float> (12.0f, 12.0f).withCentre ({ px, cy }));
    if (s.hasKeyboardFocus (false))
    {
        g.setColour (col::ink300);
        g.drawEllipse (Rectangle<float> (18.0f, 18.0f).withCentre ({ px, cy }), 1.0f);
    }
}

void Look::drawButtonBackground (Graphics& g, Button& b, const Colour&, bool hover, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const String style = styleOf (b);
    const bool on = b.getToggleState();
    const float radius = style == "bare" ? 0.0f : 8.0f;
    if (style == "primary" || on)
    {
        g.setColour (down ? col::ink700 : col::ink900);
        if (radius > 0.0f) g.fillRoundedRectangle (r, radius);
        else               g.fillRect (b.getLocalBounds());
        return;
    }
    if (style == "bare")
    {
        if (hover)
        {
            g.setColour (col::surfaceSub);
            g.fillRect (b.getLocalBounds());
        }
        return;
    }
    if (hover)
    {
        g.setColour (col::surfaceSub);
        g.fillRoundedRectangle (r, radius);
    }
    g.setColour (hover ? col::ink300 : col::ruleStrong);
    g.drawRoundedRectangle (r, radius, 1.0f);
}

void Look::drawButtonText (Graphics& g, TextButton& b, bool, bool)
{
    const bool filled = styleOf (b) == "primary" || b.getToggleState();
    g.setColour (filled ? col::canvas : col::ink700);
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.drawText (b.getButtonText(), b.getLocalBounds(), Justification::centred, false);
}

Font Look::getTextButtonFont (TextButton& b, int)
{
    const float size = (float) (double) b.getProperties().getWithDefault ("fontSize", 13.0);
    const bool filled = styleOf (b) == "primary" || b.getToggleState();
    return Fonts::sans (size, filled ? Fonts::SemiBold : Fonts::Medium);
}

void Look::fillTextEditorBackground (Graphics& g, int w, int h, TextEditor& ed)
{
    g.setColour (ed.findColour (TextEditor::backgroundColourId));
    g.fillRoundedRectangle (Rectangle<float> ((float) w, (float) h).reduced (0.5f), 8.0f);
}

void Look::drawTextEditorOutline (Graphics& g, int w, int h, TextEditor& ed)
{
    const bool focused = ed.hasKeyboardFocus (true) && ! ed.isReadOnly();
    g.setColour (ed.findColour (focused ? TextEditor::focusedOutlineColourId : TextEditor::outlineColourId));
    g.drawRoundedRectangle (Rectangle<float> ((float) w, (float) h).reduced (0.5f), 8.0f, 1.0f);
}

// Two short hairlines in the corner instead of JUCE's stripes.
void Look::drawCornerResizer (Graphics& g, int w, int h, bool over, bool dragging)
{
    g.setColour (over || dragging ? col::ink500 : col::ruleStrong);
    for (float inset : { 5.0f, 9.0f })
        g.drawLine ((float) w - inset, (float) h - 2.0f, (float) w - 2.0f, (float) h - inset, 1.0f);
}

// Tooltips in Inter on a card.
Rectangle<int> Look::getTooltipBounds (const String& text, Point<int> pos, Rectangle<int> parentArea)
{
    const auto layout = tooltipLayout (text);
    const int w = (int) std::ceil (layout.getWidth()) + 20, h = (int) std::ceil (layout.getHeight()) + 14;
    return Rectangle<int> (pos.x > parentArea.getCentreX() ? pos.x - (w + 12) : pos.x + 24,
                           pos.y > parentArea.getCentreY() ? pos.y - (h + 6) : pos.y + 6, w, h)
        .constrainedWithin (parentArea);
}

void Look::drawTooltip (Graphics& g, const String& text, int w, int h)
{
    const auto r = Rectangle<float> ((float) w, (float) h);
    g.setColour (col::surface);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (col::ruleStrong);
    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
    tooltipLayout (text).draw (g, r.reduced (10.0f, 7.0f));
}

} // namespace ui
