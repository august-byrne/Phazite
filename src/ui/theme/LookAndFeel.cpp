// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LookAndFeel.h"
#include "ButtonRole.h"
#include "Icons.h"
#include "Materials.h"
#include "Popups.h"

#include <algorithm>
#include <cmath>

namespace phazite::ui
{
namespace
{
    // Inter and Newsreader ship as separate files next to the app (fonts/Inter, fonts/Newsreader), under the SIL Open Font
    // License.
    juce::Typeface::Ptr loadFont (const juce::File& folder, const char* fileName)
    {
        const auto file = folder.getChildFile (fileName);
        juce::MemoryBlock data;

        if (! file.loadFileAsData (data) || data.isEmpty())
            return {};

        return juce::Typeface::createSystemTypefaceFor (data.getData(), data.getSize());
    }

    // A chevron, as VS Code's codicons draw them: pointing down (a list to pick from) or right (a submenu), this big around
    // its centre.
    void drawChevron (juce::Graphics& g, juce::Point<float> centre, float size, bool down)
    {
        const auto half = size / 2.0f, quarter = size / 4.0f;
        juce::Path chevron;

        if (down)
        {
            chevron.startNewSubPath (centre.x - half, centre.y - quarter);
            chevron.lineTo (centre.x, centre.y + quarter);
            chevron.lineTo (centre.x + half, centre.y - quarter);
        }
        else
        {
            chevron.startNewSubPath (centre.x - quarter, centre.y - half);
            chevron.lineTo (centre.x + quarter, centre.y);
            chevron.lineTo (centre.x - quarter, centre.y + half);
        }

        g.strokePath (chevron, juce::PathStrokeType (1.25f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    constexpr float listArrowSize = 8.0f; // a list's chevron, pointing down at its right (paintListField())

    // A tick, as VS Code's menus and tick boxes show one, inside the area.
    void drawTick (juce::Graphics& g, juce::Rectangle<float> area)
    {
        juce::Path tick;
        tick.startNewSubPath (area.getX(), area.getCentreY());
        tick.lineTo (area.getX() + area.getWidth() * 0.38f, area.getBottom() - area.getHeight() * 0.15f);
        tick.lineTo (area.getRight(), area.getY() + area.getHeight() * 0.15f);
        g.strokePath (tick, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::TextLayout layOutTooltip (const juce::String& text, juce::Colour colour)
    {
        juce::AttributedString string;
        string.setJustification (juce::Justification::centredLeft);
        string.append (text, juce::FontOptions (TextSize::body), colour);

        juce::TextLayout layout;
        layout.createLayoutWithBalancedLineLengths (string, (float) Popup::tooltipMaximumWidth);
        return layout;
    }

    // A view tab, a view area's or a juce::TabbedButtonBar's: in body text, Medium, its veil inset from its ends.
    constexpr TabLook barTab { .pillHeight = TabTint::pillHeight,
                               .pillInset = TabTint::pillInset,
                               .textSize = TextSize::body,
                               .medium = true };
} // namespace

// The host's file is Phazite's own, however it was started. JUCE workaround W91 (docs/juce-workarounds.md).
LookAndFeel::LookAndFeel()
    : LookAndFeel (juce::File::getSpecialLocation (juce::File::hostApplicationPath).getSiblingFile ("fonts").getChildFile ("Inter"))
{
}

LookAndFeel::LookAndFeel (const juce::File& interFolder)
    : regular (loadFont (interFolder, "Inter-Regular.ttf")),
      medium (loadFont (interFolder, "Inter-Medium.ttf")),
      semiBold (loadFont (interFolder, "Inter-SemiBold.ttf")),
      serif (loadFont (interFolder.getSiblingFile ("Newsreader"), "Newsreader16pt-Medium.ttf"))
{
    setTheme (ThemeName::dark);

    for (int type = 0; type < juce::MouseCursor::NumStandardCursorTypes; ++type)
        standardPointers.emplace_back ((juce::MouseCursor::StandardCursorType) type);
}

LookAndFeel::LookAndFeel (const LookAndFeel& base, Lift howFar)
    : lift (howFar),
      transparencyReduced (base.transparencyReduced),
      motionReduced (base.motionReduced),
      regular (base.regular),
      medium (base.medium),
      semiBold (base.semiBold),
      serif (base.serif),
      standardPointers (base.standardPointers)
{
    setTheme (base.theme);
}

LookAndFeel& LookAndFeel::getLifted (Lift howFar)
{
    jassert (! lift.has_value()); // a component's own look is asked, never one lifted already
    auto& lifted = howFar == Lift::selected ? liftedSelected : liftedShown;

    if (lifted == nullptr)
        lifted.reset (new LookAndFeel (*this, howFar));

    return *lifted;
}

void LookAndFeel::setMotionReduced (bool reduced) noexcept
{
    motionReduced = reduced;

    for (auto* lifted : { liftedShown.get(), liftedSelected.get() })
        if (lifted != nullptr)
            lifted->setMotionReduced (reduced);
}

void LookAndFeel::setTheme (ThemeName newTheme)
{
    theme = newTheme;
    palette = lift.has_value() ? getLiftedPalette (theme, *lift) : phazite::ui::getPalette (theme);

    for (auto* lifted : { liftedShown.get(), liftedSelected.get() })
        if (lifted != nullptr)
            lifted->setTheme (newTheme);

    const auto& p = palette;

    setColourScheme ({ p.background, p.surface, p.surfaceRaised, p.border, p.text, p.accent, p.textOnAccent, p.accent, p.text });

    // As VS Code's: the frame behind the panels, buttons clear but for the main one (drawButtonBackground()), fields and lists to
    // pick from on the panels' surface in the control border, lists without a background of their own.
    setColour (juce::ResizableWindow::backgroundColourId, getFrameColour (getLook (theme), p));
    setColour (juce::DocumentWindow::textColourId, p.text);
    setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    setColour (juce::TextButton::buttonOnColourId, p.accent);
    setColour (juce::TextButton::textColourOffId, p.text);
    setColour (juce::TextButton::textColourOnId, p.textOnAccent);
    setColour (juce::Label::textColourId, p.text);
    setColour (juce::TextEditor::backgroundColourId, p.surface);
    setColour (juce::TextEditor::textColourId, p.text);
    setColour (juce::TextEditor::highlightColourId, p.focus.withAlpha (0.4f));
    setColour (juce::TextEditor::highlightedTextColourId, p.textBright); // on a wash, not on the accent's own ground
    setColour (juce::TextEditor::outlineColourId, p.controlBorder);
    setColour (juce::TextEditor::focusedOutlineColourId, p.focus);
    setColour (juce::CaretComponent::caretColourId, p.text);
    setColour (juce::Slider::rotarySliderFillColourId, p.accent); // a knob's arc, unless its device's editor gives its colour
    setColour (juce::Slider::textBoxTextColourId, p.text);        // number fields' text (ui::NumberField)
    setColour (juce::Slider::textBoxBackgroundColourId, p.surface);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, p.focus.withAlpha (0.4f));
    setColour (juce::ListBox::backgroundColourId, p.surface);
    setColour (juce::PopupMenu::backgroundColourId, p.surfaceRaised.withAlpha (getPopupAlpha()));
    setColour (juce::PopupMenu::textColourId, p.text);
    setColour (juce::PopupMenu::headerTextColourId, p.text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, p.focus.withAlpha (Popup::selectionWash));
    setColour (juce::PopupMenu::highlightedTextColourId, p.text);
    setColour (juce::TabbedButtonBar::tabTextColourId, p.textMuted);
    setColour (juce::TabbedButtonBar::frontTextColourId, p.textBright);
    setColour (juce::TabbedComponent::backgroundColourId, p.surface);
    setColour (juce::TabbedComponent::outlineColourId, p.border);
    setColour (juce::TooltipWindow::backgroundColourId, p.surfaceRaised);
    setColour (juce::TooltipWindow::textColourId, p.text);
    setColour (juce::TooltipWindow::outlineColourId, p.border);
    setColour (juce::AlertWindow::backgroundColourId, p.surfaceRaised);
    setColour (juce::AlertWindow::textColourId, p.text);
    setColour (juce::AlertWindow::outlineColourId, p.border);
    setColour (juce::ScrollBar::thumbColourId, p.scrollThumb);
    setColour (juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
    setColour (juce::ToggleButton::textColourId, p.text);
    setColour (juce::ToggleButton::tickColourId, p.text);
    setColour (juce::ToggleButton::tickDisabledColourId, p.textMuted); // also the box's outline
    setColour (juce::ComboBox::backgroundColourId, p.surface);
    setColour (juce::ComboBox::textColourId, p.text);
    setColour (juce::ComboBox::outlineColourId, p.controlBorder);
    setColour (juce::ComboBox::arrowColourId, p.text);
    setColour (juce::ComboBox::focusedOutlineColourId, p.focus);
    setColour (juce::BubbleComponent::backgroundColourId, p.surfaceRaised); // a slider's value while dragging
    setColour (juce::BubbleComponent::outlineColourId, p.border);
    setColour (juce::TreeView::backgroundColourId, p.surface);
    setColour (juce::TreeView::linesColourId, p.border);
    setColour (juce::TreeView::selectedItemBackgroundColourId, p.selected);
    setColour (juce::ProgressBar::backgroundColourId, p.surfaceRaised);
    setColour (juce::ProgressBar::foregroundColourId, p.accent);
}

juce::Font LookAndFeel::getNumberFont (float height)
{
    return juce::Font (juce::FontOptions().withHeight (height).withFeatureEnabled ("tnum"));
}

juce::Font LookAndFeel::getDisplayFont()
{
    // not user text: Inter's style and an OpenType feature, by name
    return juce::Font (juce::FontOptions().withHeight (TextSize::title).withStyle ("Medium").withFeatureEnabled ("tnum"));
}

juce::Font LookAndFeel::getVoiceTitleFont() const
{
    if (serif != nullptr)
        return juce::Font (juce::FontOptions (serif).withHeight (Serif::titleSize));

    return juce::Font (juce::FontOptions (TextSize::heading, juce::Font::bold));
}

juce::Typeface::Ptr LookAndFeel::getTypefaceForFont (const juce::Font& font)
{
    // Fonts that ask for a specific family keep it; everything else (the default sans-serif) is Inter.
    if (regular != nullptr && font.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
    {
        if (font.isBold())
            return semiBold != nullptr ? semiBold : regular;

        if (font.getTypefaceStyle().containsIgnoreCase ("Medium"))
            return medium != nullptr ? medium : regular;

        return regular;
    }

    return juce::LookAndFeel_V4::getTypefaceForFont (font);
}

bool isDisplayPart (const juce::Component& component)
{
    return dynamic_cast<const DisplayPart*> (&component) != nullptr;
}

//==============================================================================
void LookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos, float startAngle,
                                    float endAngle, juce::Slider& slider)
{
    // In its lanes, which its rings share (ui::Knob::paint()): no body, its track and value arcs, its pointer on the inner disc.
    const auto& p = palette;
    const auto lanes = getKnobLanes (juce::Rectangle<int> (x, y, width, height).toFloat(), hasOwnModulationLane (slider));
    const auto centre = lanes.centre;
    const auto lineWidth = lanes.line;
    const auto arcRadius = lanes.arc;
    const auto angle = startAngle + sliderPos * (endAngle - startAngle);

    // Its body (ui/theme/Materials.h), under everything else: Classic has none. Its place in its window, where a look's picture
    // of it lands on whole pixels. JUCE workaround W75 (docs/juce-workarounds.md).
    drawKnobBody (g, getLook (theme), p,
                  { .state = { .enabled = slider.isEnabled(),
                               .over = slider.isMouseOverOrDragging(),
                               .down = slider.isMouseButtonDown(),
                               .focused = isDrawnFocused (slider) },
                    .centre = centre,
                    .disc = lanes.disc,
                    .arc = arcRadius,
                    .line = lineWidth,
                    .bounds = slider.getLocalBounds().toFloat(),
                    .origin = getWindowOrigin (slider) });

    const auto strokeArc = [&] (float from, float to, juce::Colour colour)
    {
        juce::Path arc;
        arc.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, from, to, true);
        g.setColour (colour);
        g.strokePath (arc, juce::PathStrokeType (lineWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };

    strokeArc (startAngle, endAngle, p.controlBorder);

    // The value's arc starts at the bottom of the range, or in the middle of ranges such as pan.
    if (slider.isEnabled())
    {
        const bool bipolar = slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0;
        const auto origin = bipolar ? startAngle + (float) slider.valueToProportionOfLength (0.0) * (endAngle - startAngle) : startAngle;

        // In the colour of the device whose editor holds it (ui/devices/DeviceTint.h), else the accent.
        strokeArc (juce::jmin (origin, angle), juce::jmax (origin, angle),
                   slider.findColour (juce::Slider::rotarySliderFillColourId, true));
    }

    g.setColour (
        getKnobPointerInk (getLook (theme), p, slider.isEnabled(), slider.findColour (juce::Slider::rotarySliderFillColourId, true)));
    g.drawLine (juce::Line<float> (centre.getPointOnCircumference (lanes.pointerFrom, angle),
                                   centre.getPointOnCircumference (lanes.pointerTo, angle)),
                lanes.pointerWidth);

    // The keyboard's focus lights the groove between the inner disc and the arcs: outside them is the modulation's lane.
    if (isDrawnFocused (slider))
    {
        const auto focusRadius = lanes.getFocusRadius();
        g.setColour (p.focus);
        g.drawEllipse (juce::Rectangle<float> (2.0f * focusRadius, 2.0f * focusRadius).withCentre (centre), lanes.getFocusWidth());
    }
}

KnobLanes getKnobLanes (juce::Rectangle<float> bounds, bool canShowOwnModulation)
{
    // From the outside in: the ring's dot reaches the bounds; a clear gap; the arcs; the groove; the inner disc, the device's
    // own modulation on its rim where the knob can show it, and the pointer inside that. A compact knob has room for one ring
    // that reads: the device's own modulation shares the ring's lane, its groove is the focus line and its pointer runs from
    // the centre.
    KnobLanes lanes;
    lanes.centre = bounds.getCentre();
    const auto size = std::min (bounds.getWidth(), bounds.getHeight());
    lanes.compact = size < KnobLane::compactBelow;
    const auto radius = std::max (0.0f, size / 2.0f - KnobLane::inset);
    lanes.line = std::max (KnobLane::lineLeast, radius * KnobLane::lineShare);
    lanes.ring = radius + KnobLane::inset - ModulationRing::dotSize / 2.0f;
    const auto ringInside = lanes.ring - std::max (ModulationRing::dotSize, ModulationRing::dropWidth) / 2.0f;
    const auto gap = std::max (KnobLane::gapLeast, radius * KnobLane::gapShare);
    lanes.ringFrom = ringInside - gap / 2.0f;
    lanes.arc = ringInside - gap - lanes.line / 2.0f;
    lanes.pointerWidth = std::max (KnobLane::pointerThinnest, lanes.line * KnobLane::pointerShare);

    if (lanes.compact)
    {
        lanes.disc = std::max (0.0f, lanes.arc - lanes.line / 2.0f - KnobLane::compactGroove);
        lanes.own = lanes.ring;
        lanes.pointerFrom = 0.0f;
        lanes.pointerTo = std::max (0.0f, lanes.disc - KnobLane::pointerRimShort);
        return lanes;
    }

    lanes.disc = std::max (0.0f, lanes.arc - lanes.line * KnobLane::groove);
    lanes.pointerFrom = lanes.disc * KnobLane::pointerFrom;

    // A knob that can't show the device's own modulation has nothing inside its disc but the pointer, which reaches nearer the
    // rim. Were it given some all the same, it would share the ring's lane, as a compact knob's does.
    if (! canShowOwnModulation)
    {
        lanes.own = lanes.ring;
        lanes.pointerTo = std::max (lanes.pointerFrom, lanes.disc - KnobLane::pointerRimShort);
        return lanes;
    }

    lanes.ownLane = true;
    lanes.own = std::max (0.0f, lanes.disc - ModulationRing::dotSize / 2.0f);
    // Never into the device's own modulation's arc or its dot, shown or not, so that a knob looks the same when a route is
    // added and the dot, where it sits at the knob's value, never covers the pointer's tip.
    lanes.pointerTo = std::min (std::max (lanes.disc * KnobLane::pointerLeast, lanes.disc - KnobLane::pointerShort),
                                lanes.own - std::max (ModulationRing::width, ModulationRing::dotSize) / 2.0f - KnobLane::pointerClear);
    return lanes;
}

float KnobLanes::getFocusWidth() const noexcept
{
    // Half the groove, so that a quarter of it stays clear on either side: the focus touches neither the disc nor the arcs. A
    // compact knob's groove is the focus line's width alone, which it fills.
    return std::max (1.0f, (arc - line / 2.0f - disc) / 2.0f);
}

void LookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos, float minSliderPos,
                                    float maxSliderPos, juce::Slider::SliderStyle style, juce::Slider& slider)
{
    // A number field (ui::NumberField): a box as VS Code's inputs, outlined in the focus colour while it has the keyboard
    // focus. Its text box, over it, shows the value.
    if (slider.isBar())
    {
        const auto box = juce::Rectangle<int> (x, y, width, height).toFloat();
        const bool focused = isDrawnFocused (slider, true);

        // A field (ui/theme/Materials.h). A readout of the transport's display, whose box its parent draws: only its focus
        // outline, inside that box.
        const FieldSpec field { .kind = isDisplayPart (slider) ? FieldKind::display : FieldKind::number,
                                .state = { .enabled = slider.isEnabled(), .over = slider.isMouseOver (true), .focused = focused },
                                .shape = MaterialShape::rounded (box, getCornerInCard (slider, cornerRadius)),
                                .bounds = box };

        if (field.kind == FieldKind::display)
        {
            auto display = field;
            display.edge = focused ? palette.focus : juce::Colours::transparentBlack;
            drawField (g, getLook (theme), palette, display);
            return;
        }

        auto number = field;
        number.fill = slider.findColour (juce::Slider::textBoxBackgroundColourId);
        number.edge = focused                                              ? palette.focus
                      : slider.isColourSpecified (numberFieldEdgeColourId) ? slider.findColour (numberFieldEdgeColourId)
                                                                           : palette.controlBorder;
        drawField (g, getLook (theme), palette, number);
        return;
    }

    if (style != juce::Slider::LinearVertical && style != juce::Slider::LinearHorizontal)
    {
        juce::LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, minSliderPos, maxSliderPos, style, slider);
        return;
    }

    const auto& p = palette;
    const bool vertical = style == juce::Slider::LinearVertical;
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
    constexpr float trackThickness = 4.0f, thumbLength = 10.0f, thumbWidth = 22.0f;

    const auto track = vertical ? bounds.withSizeKeepingCentre (trackThickness, bounds.getHeight())
                                : bounds.withSizeKeepingCentre (bounds.getWidth(), trackThickness);

    // Its groove (ui/theme/Materials.h), filled from the bottom (or left) to the value. Over a meter, the meter's bar is it.
    const auto overMeter = vertical && isOverMeter (slider);

    if (! overMeter)
    {
        const auto middle = std::round (track.getCentreX());
        const auto fromMiddle = ! vertical && isFilledFromMiddle (slider);

        if (fromMiddle)
        {
            g.setColour (p.textMuted);
            g.fillRect (juce::Rectangle<float> (middle, bounds.getCentreY() - 5.0f, 1.0f, 10.0f));
        }

        drawGroove (g, getLook (theme), p,
                    { .groove = track,
                      .value = vertical     ? track.withTop (sliderPos)
                               : fromMiddle ? track.withLeft (std::min (middle, sliderPos)).withRight (std::max (middle, sliderPos))
                                            : track.withRight (sliderPos),
                      .colour = slider.isEnabled() ? p.accent : p.textMuted });
    }

    // The thumb, outlined in the focus colour when it has the keyboard focus.
    const auto slim = ! vertical && isSlim (slider);
    const auto across = overMeter || slim ? MeterFaderTint::thumb : thumbWidth;
    const auto thumb =
        vertical
            ? juce::Rectangle<float> (juce::jmin (bounds.getWidth(), across), thumbLength).withCentre ({ bounds.getCentreX(), sliderPos })
            : juce::Rectangle<float> (slim ? thumbLength * 0.8f : thumbLength, juce::jmin (bounds.getHeight(), across))
                  .withCentre ({ sliderPos, bounds.getCentreY() });
    const bool focused = isDrawnFocused (slider);

    // A key of the thumb's face (ui/theme/Materials.h).
    drawKey (g, getLook (theme), p,
             { .face = KeyFace::thumb,
               .state = { .enabled = slider.isEnabled(), .focused = focused },
               .shape = MaterialShape::rounded (thumb, 2.0f),
               .bounds = bounds,
               .fill = p.surfaceRaised,
               .edge = focused ? p.focus : p.textMuted,
               .origin = getWindowOrigin (slider) });

    // Over a meter, a line across it where the value is, which is read along the marks to the numbers.
    if (overMeter)
    {
        g.setColour (slider.isEnabled() ? p.text : p.textMuted);
        g.fillRect (thumb.withSizeKeepingCentre (thumb.getWidth() - 6.0f, 1.5f));
    }
}

namespace
{
    const juce::Identifier& getOverMeterProperty()
    {
        static const juce::Identifier property ("phaziteOverMeter");
        return property;
    }

    const juce::Identifier& getSlimProperty()
    {
        static const juce::Identifier property ("phaziteSlim");
        return property;
    }

    const juce::Identifier& getFromMiddleProperty()
    {
        static const juce::Identifier property ("phaziteFilledFromMiddle");
        return property;
    }

    const juce::Identifier& getValueAtLeftProperty()
    {
        static const juce::Identifier property ("phaziteValueAtLeft");
        return property;
    }

    const juce::Identifier& getFloatingProperty()
    {
        static const juce::Identifier property ("phaziteFloating");
        return property;
    }
} // namespace

void setSlim (juce::Slider& slider)
{
    slider.getProperties().set (getSlimProperty(), true);
}

bool isSlim (const juce::Slider& slider)
{
    return (bool) slider.getProperties()[getSlimProperty()];
}

void setFilledFromMiddle (juce::Slider& slider)
{
    setSlim (slider);
    slider.getProperties().set (getFromMiddleProperty(), true);
}

bool isFilledFromMiddle (const juce::Slider& slider)
{
    return (bool) slider.getProperties()[getFromMiddleProperty()];
}

void setValueAtLeft (juce::Slider& slider)
{
    slider.getProperties().set (getValueAtLeftProperty(), true);
    slider.sendLookAndFeelChange(); // its text box is made again (createSliderTextBox())
}

bool isValueAtLeft (const juce::Slider& slider)
{
    return (bool) slider.getProperties()[getValueAtLeftProperty()];
}

void setFloating (juce::TextEditor& field)
{
    field.getProperties().set (getFloatingProperty(), true);
}

bool isFloating (const juce::TextEditor& field)
{
    return (bool) field.getProperties()[getFloatingProperty()];
}

void setOverMeter (juce::Slider& slider)
{
    slider.getProperties().set (getOverMeterProperty(), true);
}

bool isOverMeter (const juce::Slider& slider)
{
    return (bool) slider.getProperties()[getOverMeterProperty()];
}

int LookAndFeel::getSliderThumbRadius (juce::Slider& slider)
{
    if (slider.getSliderStyle() == juce::Slider::LinearVertical || slider.getSliderStyle() == juce::Slider::LinearHorizontal)
        return 6; // half the thumb, so it stays inside the fader at both ends

    return juce::LookAndFeel_V4::getSliderThumbRadius (slider);
}

juce::Label* LookAndFeel::createSliderTextBox (juce::Slider& slider)
{
    auto* label = juce::LookAndFeel_V4::createSliderTextBox (slider);

    if (slider.isBar())
        label->setFont (isDisplayPart (slider) ? getDisplayFont() : getNumberFont (TextSize::body));

    if (slider.isBar() && isValueAtLeft (slider))
    {
        label->setJustificationType (juce::Justification::centredLeft);
        label->setBorderSize ({ 1, getFieldTextInset(), 1, Space::xs });
        label->setMinimumHorizontalScale (1.0f); // cut short with dots rather than squeezed
    }

    // A readout of the transport's display in the display's digits' ink, where its look has one (ui/theme/Materials.h).
    if (slider.isBar() && isDisplayPart (slider))
        if (const auto digits = getDisplayInks (getLook (theme), palette).digits)
            label->setColour (juce::Label::textColourId, *digits);

    return label;
}

juce::Slider::SliderLayout LookAndFeel::getSliderLayout (juce::Slider& slider)
{
    auto layout = juce::LookAndFeel_V4::getSliderLayout (slider);

    // JUCE keeps a pixel around a bar for a border of its own, which Phazite doesn't draw: the top bar's tempo field was two
    // pixels shorter than the buttons beside it (the owner, 2026-11-07).
    if (slider.isBar())
        layout.sliderBounds = slider.getLocalBounds();

    return layout;
}

//==============================================================================
void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& backgroundColour, bool isHighlighted,
                                        bool isDown)
{
    const auto& p = palette;
    const auto bounds = button.getLocalBounds().toFloat();
    const bool focused = isDrawnFocused (button);
    const auto enabledAlpha = button.isEnabled() ? 1.0f : 0.5f;

    // A tab, a page's: its line in its own colour where it has one (a band's).
    if (const auto role = getButtonRole (button); role == ButtonRole::tab)
    {
        TabLook look { .pillHeight = bounds.getHeight(), .textSize = TextSize::small, .ellipsis = true };

        if (const auto own = button.findColour (juce::TextButton::buttonOnColourId).withAlpha (1.0f); own != p.accent)
            look.line = own.getARGB();

        paintTab (g, button, bounds, button.getToggleState(), button.isEnabled() && isHighlighted, button.isEnabled() && isDown, look);
        return;
    }
    else if (role == ButtonRole::choiceOption) // one option of a choice, in the frame its group paints
    {
        paintChoiceOption (g, button, bounds, getChoiceChip (p), button.getToggleState(), button.isEnabled() && isHighlighted,
                           button.isEnabled() && isDown, focused, enabledAlpha);
        return;
    }

    // A key (ui/theme/Materials.h): a button of the transport's display (the time signature) its text alone on the display's
    // box; a switch that is on lit; a button that isn't the main one, nor on, clear in a border, as VS Code's secondary ones;
    // else filled in its colour. Washed under the pointer, outlined in the focus colour while it has the keyboard.
    drawKey (g, getLook (theme), p,
             { .intent = getButtonIntent (button),
               .face = isDisplayPart (button) ? KeyFace::displayPart : KeyFace::button,
               .legend = dynamic_cast<const IconButton*> (&button) != nullptr ? KeyLegend::icon : KeyLegend::words,
               .state = { .enabled = button.isEnabled(),
                          .over = isHighlighted,
                          .down = isDown,
                          .on = button.getToggleState(),
                          .focused = focused,
                          .alpha = enabledAlpha },
               .shape = MaterialShape::joined (bounds, cornerRadius, button.isConnectedOnLeft(), button.isConnectedOnRight()),
               .bounds = bounds,
               .fill = backgroundColour,
               .joinLine = button.findColour (juce::TextButton::textColourOnId).withAlpha (0.4f),
               .lit = isDrawnAsSwitch (button),
               .litIn = isOnInOwnColour (button) ? LitIn::ownColour : LitIn::switchColours,
               .origin = getWindowOrigin (button) });
}

juce::Font LookAndFeel::getTextButtonFont (juce::TextButton& button, int buttonHeight)
{
    return isDisplayPart (button) ? getDisplayFont() : getButtonFont (buttonHeight);
}

juce::Font LookAndFeel::getButtonFont (int buttonHeight)
{
    // The body size where the button's height holds it on one line inside the margins drawButtonText() leaves above and below,
    // else the small size (getTextSizeFor()).
    const auto margins = 2 * juce::jmin (4, juce::roundToInt ((float) buttonHeight * 0.3f));
    return juce::FontOptions (getTextSizeFor ((float) (buttonHeight - margins)));
}

float LookAndFeel::getTextSizeFor (float room, float largest)
{
    auto size = TextSize::small;

    for (const auto step : { TextSize::body, TextSize::title, TextSize::heading })
        if (step <= largest && step <= room)
            size = step;

    return size;
}

void LookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    const auto role = getButtonRole (button);

    if (role == ButtonRole::tab) // paintTab() drew its name
        return;

    // Lit, in a lit key's ink (ui/theme/Materials.h): the chosen option on its chip, a switch that is on, a button that is on; a
    // button of the transport's display in the display's digits' ink, where its look has one.
    const auto font = getTextButtonFont (button, button.getHeight());
    const auto look = getLook (theme);
    const auto intent = getButtonIntent (button);
    const auto on = button.getToggleState();
    const auto ink =
        role == ButtonRole::choiceOption
            ? (on ? getLitInk (look, palette, { .kind = LitKind::chosen, .intent = intent, .ink = getChoiceChip (palette).ink })
                  : button.findColour (juce::TextButton::textColourOffId))
        : isDrawnAsSwitch (button) ? getLitInk (look, palette, { .kind = LitKind::switchedOn, .intent = intent })
        : on                       ? getLitInk (look, palette,
                                                { .kind = LitKind::filled,
                                                  .intent = intent,
                                                  .ink = button.findColour (juce::TextButton::textColourOnId),
                                                  .onColour = button.findColour (juce::TextButton::buttonOnColourId) })
        : isDisplayPart (button)   ? getDisplayInks (look, palette).digits.value_or (button.findColour (juce::TextButton::textColourOffId))
                                   : button.findColour (juce::TextButton::textColourOffId);
    g.setFont (font);
    g.setColour (ink.withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.5f));

    // The margins JUCE's own gives (LookAndFeel_V2::drawButtonText()), narrower where the button joins another.
    const auto yIndent = juce::jmin (4, button.proportionOfHeight (0.3f));
    const auto cornerSize = juce::jmin (button.getHeight(), button.getWidth()) / 2;
    const auto fontHeight = juce::roundToInt (font.getHeight() * 0.6f);
    const auto leftIndent = juce::jmin (fontHeight, 2 + cornerSize / (button.isConnectedOnLeft() ? 4 : 2));
    const auto rightIndent = juce::jmin (fontHeight, 2 + cornerSize / (button.isConnectedOnRight() ? 4 : 2));
    const auto area = button.getLocalBounds().withTrimmedLeft (leftIndent).withTrimmedRight (rightIndent).reduced (0, yIndent);
    const auto lines = juce::jmax (1, (int) ((float) area.getHeight() / font.getHeight()));

    if (! area.isEmpty())
        g.drawFittedText (button.getButtonText(), area, juce::Justification::centred, lines);
}

void LookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& button, bool isHighlighted, bool isDown)
{
    const auto boxSize = juce::jmin (ButtonTint::tickBoxSize, (float) button.getHeight() - 2.0f);
    const auto box = juce::Rectangle<float> (boxSize, boxSize).withCentre ({ boxSize / 2.0f + 1.0f, (float) button.getHeight() / 2.0f });
    drawTickBox (g, button, box.getX(), box.getY(), box.getWidth(), box.getHeight(), button.getToggleState(), button.isEnabled(),
                 isHighlighted, isDown);

    g.setColour (
        button.findColour (juce::ToggleButton::textColourId).withMultipliedAlpha (button.isEnabled() ? 1.0f : ButtonTint::disabledAlpha));
    g.setFont (juce::FontOptions (TextSize::body));
    g.drawFittedText (button.getButtonText(), button.getLocalBounds().withTrimmedLeft (juce::roundToInt (box.getRight()) + Space::s),
                      juce::Justification::centredLeft, 10);
}

void LookAndFeel::drawTickBox (juce::Graphics& g, juce::Component& component, float x, float y, float width, float height, bool ticked,
                               bool isEnabled, bool isHighlighted, bool)
{
    // As VS Code's settings' tick boxes: a rounded box in the checkbox colour, edged in checkboxBorder (the text colour under the
    // pointer, the focus colour while it has the keyboard focus), its tick in the tick colour. One border for every tick box and
    // radio, as wide as a switch's light out (ButtonTint::markEdge). Disabled, the whole of it half as opaque, as one layer (its
    // fill, its edge and its mark together) as large as the box, whatever component it is drawn for (a panel draws its rows'
    // boxes itself: CleanUpPanel), with no colour of its own.
    const auto& p = palette;
    const auto box = juce::Rectangle<float> (x, y, width, height);
    const auto focused = isDrawnFocused (component);
    const auto edge = focused ? p.focus : isHighlighted && isEnabled ? p.text : p.checkboxBorder;

    if (! isEnabled)
    {
        g.saveState();
        g.reduceClipRegion (box.getSmallestIntegerContainer());
        g.beginTransparencyLayer (ButtonTint::disabledAlpha);
    }

    const juce::ScopeGuard endLayer { [&g, isEnabled]
                                      {
                                          if (! isEnabled)
                                          {
                                              g.endTransparencyLayer();
                                              g.restoreState();
                                          }
                                      } };

    // One of a list of which one is chosen (a radio group's) is round, with a dot in the accent while chosen, its edge the same
    // chosen or not: a tick box says "any number of these".
    const auto* button = dynamic_cast<const juce::Button*> (&component);
    const MaterialState state { .enabled = isEnabled, .over = isHighlighted, .on = ticked, .focused = focused };
    const auto intent = button != nullptr ? getButtonIntent (*button) : std::nullopt;

    if (button != nullptr && button->getRadioGroupId() != 0)
    {
        drawKey (g, getLook (theme), p,
                 { .intent = intent,
                   .face = KeyFace::radio,
                   .state = state,
                   .shape = MaterialShape::round (box),
                   .bounds = component.getLocalBounds().toFloat(),
                   .fill = p.checkbox,
                   .edge = edge,
                   .mark = p.accent });
        return;
    }

    drawKey (g, getLook (theme), p,
             { .intent = intent,
               .face = KeyFace::tickBox,
               .state = state,
               .shape = MaterialShape::rounded (box, ButtonTint::tickBoxCorner),
               .bounds = component.getLocalBounds().toFloat(),
               .fill = p.checkbox,
               .edge = edge });

    if (ticked)
    {
        g.setColour (component.findColour (juce::ToggleButton::tickColourId));
        drawTick (g, box.reduced (box.getWidth() * 0.25f));
    }
}

//==============================================================================
void LookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar& bar, int x, int y, int width, int height, bool isVertical,
                                 int thumbStart, int thumbSize, bool isMouseOver, bool isMouseDown)
{
    if (thumbSize <= 0)
        return;

    // No track behind the thumb, as VS Code's, but where a bar is given one (the playlist's, see-through over its lanes).
    if (const auto track = bar.findColour (juce::ScrollBar::trackColourId); ! track.isTransparent())
    {
        g.setColour (track);
        g.fillRoundedRectangle (juce::Rectangle<int> (x, y, width, height).toFloat(), cornerRadius);
    }

    const auto thumb =
        isVertical ? juce::Rectangle<int> (x, thumbStart, width, thumbSize) : juce::Rectangle<int> (thumbStart, y, thumbSize, height);
    const auto colour = bar.findColour (juce::ScrollBar::thumbColourId);
    g.setColour (isMouseDown   ? colour.withMultipliedAlpha (ScrollTint::dragAlpha)
                 : isMouseOver ? colour.withMultipliedAlpha (ScrollTint::hoverAlpha)
                               : colour);
    g.fillRoundedRectangle (thumb.toFloat(), cornerRadius);
}

//==============================================================================
void LookAndFeel::fillTextEditorBackground (juce::Graphics& g, int width, int height, juce::TextEditor& editor)
{
    // A field (ui/theme/Materials.h): its body under the text, its edge over it (drawTextEditorOutline()).
    const auto area = juce::Rectangle<int> (width, height).toFloat();
    drawFieldBody (g, getLook (theme), palette,
                   { .kind = FieldKind::text,
                     .state = { .enabled = editor.isEnabled() },
                     .shape = MaterialShape::rounded (area, cornerRadius),
                     .bounds = area,
                     .fill = editor.findColour (juce::TextEditor::backgroundColourId),
                     .ground = isFloating (editor) ? palette.surface : juce::Colour() });
}

void LookAndFeel::drawTextEditorOutline (juce::Graphics& g, int width, int height, juce::TextEditor& editor)
{
    const bool focused = isDrawnFocused (editor, true) && ! editor.isReadOnly();
    const auto area = juce::Rectangle<int> (width, height).toFloat();
    drawFieldEdge (g, getLook (theme), palette,
                   { .kind = FieldKind::text,
                     .state = { .enabled = editor.isEnabled(), .focused = focused, .alpha = editor.isEnabled() ? 1.0f : 0.5f },
                     .shape = MaterialShape::rounded (area, cornerRadius),
                     .bounds = area,
                     .edge = editor.findColour (focused ? juce::TextEditor::focusedOutlineColourId : juce::TextEditor::outlineColourId) });
}

namespace
{
    // A list that shows its options' pictures (PicturedList), and those pictures; nullptr for a list of names alone.
    PicturedList* findPicturedList (juce::Component* list)
    {
        auto* pictured = dynamic_cast<PicturedList*> (list);
        return pictured != nullptr && pictured->getOptionPictures() != nullptr ? pictured : nullptr;
    }

    const OptionPicture* findListPictures (const juce::Component* list)
    {
        const auto* pictured = dynamic_cast<const PicturedList*> (list);
        return pictured != nullptr && pictured->getOptionPictures() != nullptr ? &pictured->getOptionPictures() : nullptr;
    }

    // JUCE's label's border, the same for every label: where a list's label starts its name inside its own bounds, and its
    // left and right together, worked out once.
    const juce::BorderSize<int>& getLabelBorder()
    {
        static const auto border = juce::Label().getBorderSize();
        return border;
    }

    int getLabelInset()
    {
        return getLabelBorder().getLeft();
    }

    // What a closed list with pictures shows of the option chosen: its picture before its name where it is wide enough for
    // that name whole beside its picture; else its picture alone where that fits (the name still its value to screen
    // readers, and in its tooltip); else, narrower still, its name, cut short, as a list of names shows it.
    enum class ShownPicture
    {
        none,
        beforeName,
        alone
    };

    ShownPicture workOutShownPicture (juce::ComboBox& box)
    {
        const auto font = box.getLookAndFeel().getComboBoxFont (box);

        if (box.getWidth() >= getListWidthFor ({ box.getText() }, font, true))
            return ShownPicture::beforeName;

        // Else the picture alone, where a name would start, with the chevron's room after it; the name in the tooltip and to
        // screen readers.
        const auto aloneWidth = Space::xs / 2 + getLabelInset() + juce::roundToInt (getOptionPictureBox().getWidth()) + Space::xl;
        return box.getWidth() >= aloneWidth ? ShownPicture::alone : ShownPicture::none;
    }

    // As the list keeps it (PicturedList::Kept), worked out again where its name (the option chosen's, which its label holds
    // as soon as it is chosen) or its size changed since.
    ShownPicture getShownPicture (juce::ComboBox& box)
    {
        auto* pictured = findPicturedList (&box);

        if (pictured == nullptr)
            return ShownPicture::none;

        auto& kept = pictured->kept;
        const juce::Point<int> size { box.getWidth(), box.getHeight() };

        if (kept.size != size || kept.name != box.getText())
        {
            kept.shown = (int) workOutShownPicture (box);
            kept.name = box.getText();
            kept.size = size;
        }

        return (ShownPicture) kept.shown;
    }
} // namespace

bool showsPictureAlone (juce::ComboBox& box)
{
    return getShownPicture (box) == ShownPicture::alone;
}

int getListWidthFor (const std::vector<juce::String>& names, const juce::Font& font, bool withPictures)
{
    auto longest = 0;

    for (const auto& name : names)
        longest = std::max (longest, juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (font, name))));

    return longest + Space::xl + getLabelBorder().getLeftAndRight() + 1 + (withPictures ? getListPictureRoom() : 0);
}

int getMenuPictureGap()
{
    return Space::xs;
}

juce::Rectangle<float> getOptionPictureBox()
{
    return { (float) Space::xl, TextSize::small };
}

void strokeOptionPicture (juce::Graphics& g, const juce::Path& picture, juce::Colour colour)
{
    g.setColour (colour);
    g.strokePath (picture, juce::PathStrokeType (iconLineWeight, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

int getFieldTextInset()
{
    return Space::xs / 2 + getLabelInset(); // a list's name, in its label (positionComboBoxText())
}

int getListPictureRoom()
{
    return (int) getOptionPictureBox().getWidth() + Space::xs;
}

void LookAndFeel::drawComboBox (juce::Graphics& g, int, int, bool, int, int, int, int, juce::ComboBox& box)
{
    paintListField (g, box, box.isMouseOver (true), isDrawnFocused (box, true));

    // A list with pictures, where it shows them (getShownPicture()): the option chosen's at its left, where its name would
    // start, in its name's colour; made again only for another option or another height.
    auto* pictured = findPicturedList (&box);
    const auto option = box.getSelectedItemIndex();

    if (pictured == nullptr || option < 0 || getShownPicture (box) == ShownPicture::none)
        return;

    auto& kept = pictured->kept;
    const juce::Point<int> size { box.getWidth(), box.getHeight() };

    if (kept.option != option || kept.pictureSize != size)
    {
        const auto shape = getOptionPictureBox();
        const auto area =
            shape.withPosition ((float) (Space::xs / 2 + getLabelInset()), ((float) box.getHeight() - shape.getHeight()) / 2.0f);
        kept.picture = pictured->getOptionPictures() (option, area);
        kept.option = option;
        kept.pictureSize = size;
    }

    strokeOptionPicture (g, kept.picture,
                         box.findColour (juce::ComboBox::textColourId).withMultipliedAlpha (box.isEnabled() ? 1.0f : 0.5f));
}

void paintListField (juce::Graphics& g, const juce::Component& list, bool isMouseOver, bool focused, int arrowInset)
{
    const auto bounds = list.getLocalBounds().toFloat();
    const auto alpha = list.isEnabled() ? 1.0f : 0.5f;

    // A field of the list kind (ui/theme/Materials.h), and its chevron.
    drawField (g, getLook (list), getPalette (list),
               { .kind = FieldKind::list,
                 .state = { .enabled = list.isEnabled(), .over = isMouseOver, .focused = focused, .alpha = alpha },
                 .shape = MaterialShape::rounded (bounds, cornerRadius),
                 .bounds = bounds,
                 .fill = list.findColour (juce::ComboBox::backgroundColourId),
                 .edge = list.findColour (focused ? juce::ComboBox::focusedOutlineColourId : juce::ComboBox::outlineColourId),
                 .origin = getWindowOrigin (list) });

    drawListArrow (g, list, bounds, arrowInset);
}

void drawListArrow (juce::Graphics& g, const juce::Component& list, juce::Rectangle<float> bounds, int arrowInset)
{
    g.setColour (list.findColour (juce::ComboBox::arrowColourId).withMultipliedAlpha (list.isEnabled() ? 1.0f : 0.5f));
    drawChevron (g, { bounds.getRight() - (float) arrowInset, bounds.getCentreY() }, listArrowSize, true);
}

juce::Rectangle<float> getListFieldNameArea (juce::Rectangle<float> bounds, int arrowInset)
{
    const auto arrowLeft = bounds.getRight() - (float) arrowInset - listArrowSize / 2.0f;
    return bounds.withTrimmedLeft ((float) Space::xs).withRight (arrowLeft - (float) Space::xs);
}

juce::Font LookAndFeel::getComboBoxFont (juce::ComboBox& box)
{
    // The body size where the list's line holds it (85 % of the box's height, as JUCE's own list takes), else the small size.
    return juce::FontOptions (getTextSizeFor ((float) box.getHeight() * 0.85f));
}

namespace
{
    // A list's name, which places itself again in its list as the list sets it (as the option chosen changes, at once, before
    // the list's next frame), where the list has pictures: whether that name fits beside its picture is its own.
    class ListName : public juce::Label
    {
    protected:
        void textWasChanged() override
        {
            if (auto* box = dynamic_cast<juce::ComboBox*> (getParentComponent());
                box != nullptr && findPicturedList (box) != nullptr && box->getWidth() > 0 && box->getHeight() > 0)
                box->getLookAndFeel().positionComboBoxText (*box, *this);
        }
    };
} // namespace

juce::Label* LookAndFeel::createComboBoxTextBox (juce::ComboBox&)
{
    return new ListName();
}

void LookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    // A list with pictures: its name after the picture of the option chosen, or none beside a picture alone (drawComboBox()).
    const auto shown = getShownPicture (box);
    const auto pictureRoom = shown == ShownPicture::beforeName ? getListPictureRoom() : 0;
    const auto width = shown == ShownPicture::alone ? 0 : std::max (0, box.getWidth() - Space::xl - pictureRoom);
    label.setBounds (Space::xs / 2 + pictureRoom, 1, width, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));

    // Where its text can be typed, the list's own edge says that it has the keys: no second one around the text.
    label.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
}

//==============================================================================
float LookAndFeel::getPopupAlpha() const noexcept
{
    return isFrosted() ? Popup::frostTint : 1.0f;
}

void LookAndFeel::setTransparencyReduced (bool reduced)
{
    transparencyReduced = reduced;

    for (auto* lifted : { liftedShown.get(), liftedSelected.get() })
        if (lifted != nullptr)
            lifted->transparencyReduced = reduced;

    setTheme (theme); // the popups' colours
}

void LookAndFeel::drawCallOutBoxBackground (juce::CallOutBox& box, juce::Graphics& g, const juce::Path& path, juce::Image& cachedImage)
{
    // A soft shadow; then, on frosted glass, what is behind blurred under the raised surface as a tint, or the raised
    // surface itself; outlined in the border colour, rounded as VS Code's widgets are (getCallOutBoxCornerSize()).
    if (cachedImage.isNull())
    {
        cachedImage = { juce::Image::ARGB, box.getWidth(), box.getHeight(), true };
        juce::Graphics shadow (cachedImage);
        juce::DropShadow (juce::Colour (Popup::shadowColour).withAlpha (Popup::shadowAlpha), Popup::shadowRadius, { 0, 2 })
            .drawForPath (shadow, path);
    }

    g.setColour (juce::Colours::black);
    g.drawImageAt (cachedImage, 0, 0);

    const auto* glass = FrostedGlass::findBehind (box);
    const auto frosted = glass != nullptr && glass->isVisible();

    if (frosted)
        glass->paintBlurred (g, path);

    g.setColour (palette.surfaceRaised.withAlpha (frosted ? getPopupAlpha() : 1.0f));
    g.fillPath (path);
    g.setColour (palette.border);
    g.strokePath (path, juce::PathStrokeType (1.0f));
}

std::unique_ptr<juce::DropShadower> LookAndFeel::createDropShadowerForComponent (juce::Component&)
{
    // Menus' and tooltips' shadows, as soft as VS Code's widgets'.
    return std::make_unique<juce::DropShadower> (
        juce::DropShadow (juce::Colour (Popup::shadowColour).withAlpha (Popup::shadowAlpha), Popup::shadowRadius, { 0, 2 }));
}

juce::Component* LookAndFeel::getParentComponentForMenuOptions (const juce::PopupMenu::Options& options)
{
    // A submenu opens where its menu is; a menu from the main window, or opened over it, inside it.
    if (auto* parent = options.getParentComponent())
        return parent;

    if (const auto* target = options.getTopLevelTargetComponent())
        return findWindowForPopups (*target);

    return findWindowForPopups (options.getTargetScreenArea().getCentre());
}

void LookAndFeel::preparePopupMenuWindow (juce::Component& menuWindow)
{
    // A menu inside a window: on frosted glass, with the shadow its window would have had on the desktop, and its keys to
    // itself.
    if (menuWindow.getParentComponent() != nullptr)
    {
        FrostedGlass::putBehind (menuWindow, FrostedGlass::Shape::rounded, true);
        keepKeysInMenu (menuWindow);
    }
}

void LookAndFeel::drawPopupMenuBackgroundWithOptions (juce::Graphics& g, int width, int height, const juce::PopupMenu::Options& options)
{
    const auto background = findColour (juce::PopupMenu::backgroundColourId);
    const auto bounds = juce::Rectangle<int> (width, height).toFloat();
    const auto inside = options.getParentComponent() != nullptr;

    // An opaque menu's window (the high contrast theme's) shows its corners, so it is square.
    if (background.isOpaque() || (! inside && ! juce::Desktop::canUseSemiTransparentWindows()))
    {
        g.fillAll (background.withAlpha (1.0f));
        g.setColour (palette.border);
        g.drawRect (bounds, 1.0f);
        return;
    }

    // Inside a window its colour is a tint over its frosted glass; on the desktop, solid.
    g.setColour (inside ? background : background.withAlpha (1.0f));
    g.fillRoundedRectangle (bounds, cardCornerRadius);
    g.setColour (palette.border);
    g.drawRoundedRectangle (bounds.reduced (0.5f), cardCornerRadius, 1.0f);
}

void LookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                                     bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                                     const juce::String& shortcutKeyText, const juce::Drawable* icon, const juce::Colour* textColour)
{
    drawMenuItem (g, area, isSeparator, isActive, isHighlighted, isTicked, hasSubMenu, text, shortcutKeyText, icon, textColour, nullptr, 0);
}

void LookAndFeel::drawPopupMenuItemWithOptions (juce::Graphics& g, const juce::Rectangle<int>& area, bool isHighlighted,
                                                const juce::PopupMenu::Item& item, const juce::PopupMenu::Options& options)
{
    // An option of a list with pictures (the menu's target): its picture before its name, by its place among the list's items.
    const auto* list = dynamic_cast<const juce::ComboBox*> (options.getTargetComponent());
    const auto* pictures = findListPictures (list);

    if (pictures == nullptr || item.isSeparator || item.itemID == 0)
    {
        juce::LookAndFeel_V4::drawPopupMenuItemWithOptions (g, area, isHighlighted, item, options);
        return;
    }

    drawMenuItem (g, area, false, item.isEnabled, isHighlighted, item.isTicked, item.subMenu != nullptr, item.text,
                  item.shortcutKeyDescription, nullptr, item.colour != juce::Colour() ? &item.colour : nullptr, pictures,
                  list->indexOfItemId (item.itemID));
}

void LookAndFeel::drawMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                                bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                                const juce::Drawable* icon, const juce::Colour* textColour, const OptionPicture* pictures, int option)
{
    const auto& p = palette;

    if (isSeparator)
    {
        g.setColour (p.border);
        g.fillRect (area.toFloat().withSizeKeepingCentre ((float) area.getWidth() - 2.0f * (float) Popup::itemInset, 1.0f));
        return;
    }

    // Inset from the menu's sides, as its headings are: JUCE gives an item its column's whole width, the border's too.
    const auto item = area.toFloat().reduced ((float) Popup::itemInset, 0.0f);

    if (isHighlighted && isActive)
    {
        g.setColour (findColour (juce::PopupMenu::highlightedBackgroundColourId));
        g.fillRoundedRectangle (item, itemCornerRadius);
        g.setColour (p.focus);
        g.drawRoundedRectangle (item.reduced (0.5f), itemCornerRadius, 1.0f);
    }

    const auto colour = (textColour != nullptr ? *textColour : findColour (juce::PopupMenu::textColourId));
    const auto ink = isActive ? colour : p.textMuted;
    auto content = item.reduced ((float) Popup::itemTextInset, 0.0f);

    // A tick in the item's left margin, clear of what follows it, as VS Code's menus put theirs, whatever the item has
    // before its name: an icon, or an option's picture, in its ink.
    if (isTicked)
    {
        g.setColour (ink);
        drawTick (g, item.withWidth ((float) Popup::itemTextInset).withSizeKeepingCentre (8.0f, 8.0f).translated (-1.0f, 0.0f));
    }

    if (pictures != nullptr)
    {
        const auto box = getOptionPictureBox();
        content.removeFromLeft ((float) getMenuPictureGap());
        strokeOptionPicture (g, (*pictures) (option, box.withPosition (content.getX(), content.getCentreY() - box.getHeight() / 2.0f)),
                             ink);
        content.removeFromLeft (box.getWidth() + (float) Space::xs);
    }
    else if (icon != nullptr)
    {
        icon->drawWithin (g, content.removeFromLeft (TextSize::body).withSizeKeepingCentre (TextSize::body, TextSize::body),
                          juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize, isActive ? 1.0f : 0.5f);
        content.removeFromLeft ((float) Space::xs);
    }

    if (hasSubMenu)
    {
        g.setColour (ink);
        drawChevron (g, { content.getRight() - 3.0f, content.getCentreY() }, 8.0f, false);
        content.removeFromRight (TextSize::small);
    }

    const auto font = getPopupMenuFont();
    g.setFont (font);

    if (const auto shortcut = showKeyCharacters (shortcutKeyText); shortcut.isNotEmpty())
    {
        g.setColour (ink.withMultipliedAlpha (Popup::shortcutAlpha));
        g.drawText (shortcut, content, juce::Justification::centredRight, true);
        content.removeFromRight (juce::TextLayout::getStringWidth (font, shortcut) + (float) Popup::itemTextInset);
    }

    g.setColour (ink);
    g.drawFittedText (text, content.toNearestInt(), juce::Justification::centredLeft, 1);
}

void LookAndFeel::drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& sectionName)
{
    // As VS Code's menus' group titles: in semibold, a little lower in its row.
    g.setFont (getPopupMenuFont().boldened());
    g.setColour (findColour (juce::PopupMenu::headerTextColourId));
    g.drawFittedText (sectionName, area.reduced (Popup::itemTextInset, 0).withTrimmedTop (Space::xs), juce::Justification::centredLeft, 1);
}

void LookAndFeel::getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight, int& idealWidth,
                                             int& idealHeight)
{
    if (isSeparator)
    {
        idealWidth = 50;
        idealHeight = Popup::separatorHeight;
        return;
    }

    // The text JUCE measures holds the shortcut too; room for a submenu's chevron after it; at least as wide as VS Code's menus.
    idealHeight = standardMenuItemHeight > 0 ? standardMenuItemHeight : Popup::itemHeight;
    idealWidth =
        juce::jmax (Popup::menuMinimumWidth - 2 * Popup::itemInset,
                    juce::roundToInt (juce::TextLayout::getStringWidth (getPopupMenuFont(), text)) + 2 * Popup::itemTextInset + Space::xl);
}

void LookAndFeel::getIdealPopupMenuItemSizeWithOptions (const juce::String& text, bool isSeparator, int standardMenuItemHeight,
                                                        int& idealWidth, int& idealHeight, const juce::PopupMenu::Options& options)
{
    getIdealPopupMenuItemSize (text, isSeparator, standardMenuItemHeight, idealWidth, idealHeight);

    // An option of a list with pictures: as much wider as its picture and the gaps before and after it take.
    if (! isSeparator && findListPictures (options.getTargetComponent()) != nullptr)
        idealWidth += getMenuPictureGap() + getListPictureRoom();
}

juce::Font LookAndFeel::getPopupMenuFont()
{
    return juce::FontOptions (TextSize::small);
}

//==============================================================================
void LookAndFeel::drawMenuBarBackground (juce::Graphics& g, int width, int height, bool, juce::MenuBarComponent& menuBar)
{
    if (menuBar.getProperties()[onBarProperty])
        return; // the bar behind it paints its background

    g.setColour (palette.surfaceRaised);
    g.fillRect (0, 0, width, height);
}

void LookAndFeel::drawMenuBarItem (juce::Graphics& g, int width, int height, int itemIndex, const juce::String& itemText,
                                   bool isMouseOverItem, bool isMenuOpen, bool, juce::MenuBarComponent& menuBar)
{
    // As VS Code's menu bar: each name in a rounded box under the pointer and while its menu is open, as tall as its status
    // bar's items.
    if (menuBar.isEnabled() && (isMouseOverItem || isMenuOpen))
    {
        g.setColour (palette.hover);
        g.fillRoundedRectangle (juce::Rectangle<int> (width, height)
                                    .toFloat()
                                    .withSizeKeepingCentre ((float) width, (float) juce::jmin (height, Shell::statusItemHeight)),
                                cornerRadius);
    }

    g.setColour (menuBar.isEnabled() ? palette.text : palette.textMuted);
    g.setFont (getMenuBarFont (menuBar, itemIndex, itemText));
    g.drawFittedText (itemText, 0, 0, width, height, juce::Justification::centred, 1);
}

juce::Font LookAndFeel::getMenuBarFont (juce::MenuBarComponent&, int, const juce::String&)
{
    return juce::Font (juce::FontOptions (TextSize::body));
}

int LookAndFeel::getMenuBarItemWidth (juce::MenuBarComponent& menuBar, int itemIndex, const juce::String& itemText)
{
    return juce::roundToInt (juce::GlyphArrangement::getStringWidth (getMenuBarFont (menuBar, itemIndex, itemText), itemText))
           + 2 * Space::s;
}

//==============================================================================
juce::Rectangle<int> LookAndFeel::getTooltipBounds (const juce::String& text, juce::Point<int> screenPosition,
                                                    juce::Rectangle<int> parentArea)
{
    // Beside the pointer, on the side of the screen with more room.
    const auto layout = layOutTooltip (text, juce::Colours::black);
    const auto width = (int) std::ceil (layout.getWidth()) + 2 * Popup::tooltipPaddingX;
    const auto height = (int) std::ceil (layout.getHeight()) + 2 * Popup::tooltipPaddingY;

    return juce::Rectangle<int> (screenPosition.x > parentArea.getCentreX() ? screenPosition.x - (width + Popup::tooltipOffset)
                                                                            : screenPosition.x + 2 * Popup::tooltipOffset,
                                 screenPosition.y > parentArea.getCentreY() ? screenPosition.y - (height + Popup::tooltipOffset / 2)
                                                                            : screenPosition.y + Popup::tooltipOffset / 2,
                                 width, height)
        .constrainedWithin (parentArea);
}

void LookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    paintTooltip (g, text, juce::Rectangle<int> (width, height).toFloat(), false);
}

void LookAndFeel::paintTooltip (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> bounds, bool frosted)
{
    g.setColour (findColour (juce::TooltipWindow::backgroundColourId).withAlpha (frosted ? getPopupAlpha() : 1.0f));
    g.fillRoundedRectangle (bounds, cardCornerRadius);
    g.setColour (findColour (juce::TooltipWindow::outlineColourId));
    g.drawRoundedRectangle (bounds.reduced (0.5f), cardCornerRadius, 1.0f);

    layOutTooltip (text, findColour (juce::TooltipWindow::textColourId))
        .draw (g, bounds.reduced ((float) Popup::tooltipPaddingX, (float) Popup::tooltipPaddingY));
}

//==============================================================================
int LookAndFeel::getTabButtonBestWidth (juce::TabBarButton& button, int tabDepth)
{
    auto width =
        juce::roundToInt (juce::TextLayout::getStringWidth (getTabButtonFont (button, (float) tabDepth), button.getButtonText().trim()))
        + 2 * (TabTint::textInset + (int) TabTint::pillInset);

    if (auto* extra = button.getExtraComponent())
        width += button.getTabbedButtonBar().isVertical() ? extra->getHeight() : extra->getWidth();

    return juce::jlimit (tabDepth, tabDepth * 8, width);
}

void LookAndFeel::drawTabButton (juce::TabBarButton& button, juce::Graphics& g, bool isMouseOver, bool isMouseDown)
{
    // Tabs down a side keep JUCE's look.
    if (button.getTabbedButtonBar().isVertical())
    {
        juce::LookAndFeel_V4::drawTabButton (button, g, isMouseOver, isMouseDown);
        return;
    }

    paintTab (g, button, button.getActiveArea().toFloat(), button.isFrontTab(), isMouseOver, isMouseDown, barTab);
}

juce::Font TabLook::getFont() const
{
    if (medium)
        return juce::Font (juce::FontOptions().withHeight (textSize).withStyle ("Medium")); // not user text: Inter's weight

    return juce::Font (juce::FontOptions (textSize));
}

void paintTab (juce::Graphics& g, juce::Button& tab, juce::Rectangle<float> area, bool front, bool isMouseOver, bool isMouseDown,
               const TabLook& look)
{
    const auto& p = getPalette (tab);
    const auto pill = area.reduced (look.pillInset, 0.0f)
                          .withSizeKeepingCentre (area.getWidth() - 2.0f * look.pillInset, std::min (look.pillHeight, area.getHeight()));
    const auto corner = getCornerInCard (tab, cornerRadius);

    // Under the pointer, the hover wash behind it; none behind the one in front, which a click doesn't change.
    if (! front && (isMouseOver || isMouseDown))
    {
        g.setColour (isMouseDown ? p.selected : p.hover);
        g.fillRoundedRectangle (pill, corner);
    }

    if (isDrawnFocused (tab))
    {
        g.setColour (p.focus);
        g.drawRoundedRectangle (pill.reduced (0.5f), corner, 1.0f);
    }

    const auto font = look.getFont();
    const auto ink = (front ? p.textBright : isMouseOver ? p.text : p.textMuted).withMultipliedAlpha (look.nameAlpha);
    const auto name = tab.getButtonText().trim();
    auto nameArea = pill.withTrimmedLeft (look.leading);
    juce::Rectangle<float> marked; // what the line of the one in front runs along: its name, its icon or its dot
    g.setFont (font);

    if (look.icon != nullptr && look.iconAlone)
    {
        marked = nameArea.withSizeKeepingCentre (look.iconSize, look.iconSize);
        look.icon->draw (g, marked, ink);
    }
    else if (look.badge != 0)
    {
        // Its number on the dot the graph beside it draws for what it shows, fainter behind the one in front; the number in
        // the ink that reads on the dot as it shows over the surface.
        const auto colour = juce::Colour (look.badge);
        const auto strength = front ? 1.0f : isMouseOver ? TabTint::badgeHover : TabTint::badgeBehind;
        marked = juce::Rectangle<float> (2.0f * GraphTint::dotRadius, 2.0f * GraphTint::dotRadius).withCentre (nameArea.getCentre());

        if (look.hollow)
        {
            g.setColour (p.textMuted.withMultipliedAlpha (strength));
            g.drawEllipse (marked.reduced (0.5f), 1.0f);
        }
        else
        {
            g.setColour (colour.withMultipliedAlpha (strength));
            g.fillEllipse (marked);
            g.setColour (getInkFor (p.surface.overlaidWith (colour.withMultipliedAlpha (strength))));
        }

        g.drawFittedText (name, marked.toNearestInt(), juce::Justification::centred, 1, 0.6f);
    }
    else
    {
        // Its icon after its name (the More tab's): what it marks is the two together, or the icon alone without a name.
        juce::Rectangle<float> iconArea;

        if (look.icon != nullptr)
        {
            nameArea = nameArea.reduced (look.iconTextInset, 0.0f);
            iconArea = nameArea.removeFromRight (look.iconSize).withSizeKeepingCentre (look.iconSize, look.iconSize);
            look.icon->draw (g, iconArea, ink);
        }

        marked = nameArea.withSizeKeepingCentre (std::min (nameArea.getWidth(), juce::GlyphArrangement::getStringWidth (font, name)),
                                                 std::min (nameArea.getHeight(), font.getHeight()));

        if (look.icon != nullptr)
            marked = name.isEmpty() ? iconArea : marked.getUnion (iconArea);

        g.setColour (ink);
        g.drawText (name, nameArea, juce::Justification::centred, look.ellipsis);
    }

    // In front: its line, on the side that faces what it shows, as long as what it marks (never shorter than lineLeast).
    if (front)
    {
        const auto along = look.side == TabSide::right ? area.getHeight() : area.getWidth();
        const auto length = juce::jlimit (std::min (TabTint::lineLeast, along), along,
                                          look.side == TabSide::right ? marked.getHeight() : marked.getWidth());
        const auto line =
            look.side == TabSide::right
                ? juce::Rectangle<float> (area.getRight() - TabTint::line, marked.getCentreY() - length / 2.0f, TabTint::line, length)
                : juce::Rectangle<float> (marked.getCentreX() - length / 2.0f, area.getBottom() - TabTint::line, length, TabTint::line);
        g.setColour (look.line != 0 ? juce::Colour (look.line) : p.text);
        g.fillRoundedRectangle (line.constrainedWithin (area), TabTint::line / 2.0f);
    }
}

void LookAndFeel::drawViewTab (juce::TabBarButton& button, juce::Graphics& g, bool isMouseOver, bool isMouseDown)
{
    // A view tab; the line of the one whose editor the time line's commands act on in the accent: one line says where you
    // are, the accent says where your keys go.
    auto look = barTab;
    look.line = isTabInUse (button) ? palette.accent.getARGB() : 0u;
    paintTab (g, button, button.getActiveArea().toFloat(), button.isFrontTab(), isMouseOver, isMouseDown, look);
}

ChoiceChip getChoiceChip (const Palette& p)
{
    return { p.switchedOn, p.switchedOnEdge, p.switchedOnInk, true };
}

void paintChoiceFrame (juce::Graphics& g, const juce::Component& group, juce::Rectangle<float> frame, float alpha)
{
    const auto& p = getPalette (group);
    drawField (g, getLook (group), p,
               { .kind = FieldKind::group,
                 .state = { .enabled = alpha >= 1.0f, .alpha = alpha },
                 .shape = MaterialShape::rounded (frame, itemCornerRadius),
                 .bounds = group.getLocalBounds().toFloat(),
                 .edge = p.controlBorder });
}

void paintChoiceOption (juce::Graphics& g, const juce::Component& option, juce::Rectangle<float> area, const ChoiceChip& chip, bool chosen,
                        bool isMouseOver, bool isMouseDown, bool focused, float alpha)
{
    // The chip inset from the frame, with a control's corners: the frame's (a menu item's) less the inset, one centre for both.
    // A chip in the palette's switch colours gives none of its own: the look lights it as a switch.
    const auto* button = dynamic_cast<const juce::Button*> (&option);
    drawKey (
        g, getLook (option), getPalette (option),
        { .intent = button != nullptr ? getButtonIntent (*button) : std::optional (ButtonIntent::pick),
          .face = KeyFace::choiceOption,
          .state = { .enabled = alpha >= 1.0f, .over = isMouseOver, .down = isMouseDown, .on = chosen, .focused = focused, .alpha = alpha },
          .shape = MaterialShape::rounded (area.reduced (ChoiceTint::chipInset), cornerRadius),
          .bounds = option.getLocalBounds().toFloat(),
          .lit = chosen,
          .litFill = chip.switchColours ? std::nullopt : std::optional (chip.fill),
          .litEdge = chip.switchColours ? std::nullopt : std::optional (chip.edge) });
}

juce::Rectangle<int> getChoiceFrame (const juce::Component& group)
{
    juce::Rectangle<int> frame;

    for (const auto* option : group.getChildren())
        if (option->isVisible())
            frame = frame.isEmpty() ? option->getBounds() : frame.getUnion (option->getBounds());

    return frame;
}

void setOwnModulationLane (juce::Component& knob, bool canShow)
{
    static const juce::Identifier property ("phaziteOwnModulationLane");

    if (hasOwnModulationLane (knob) != canShow)
    {
        knob.getProperties().set (property, canShow);
        knob.repaint();
    }
}

bool hasOwnModulationLane (const juce::Component& knob)
{
    static const juce::Identifier property ("phaziteOwnModulationLane");
    return (bool) knob.getProperties()[property];
}

void setTabInUse (juce::TabBarButton& button, bool inUse)
{
    static const juce::Identifier property ("phaziteTabInUse");

    if (isTabInUse (button) != inUse)
    {
        button.getProperties().set (property, inUse);
        button.repaint();
    }
}

bool isTabInUse (const juce::TabBarButton& button)
{
    static const juce::Identifier property ("phaziteTabInUse");
    return (bool) button.getProperties()[property];
}

float getConcentricCorner (Look look, float gapAcross, float gapDown, float least)
{
    return std::max (least, getPanelCorner (look) - std::max (gapAcross, gapDown));
}

namespace
{
    const juce::Identifier& getCardGapAcrossProperty()
    {
        static const juce::Identifier property ("phaziteCardGapAcross");
        return property;
    }

    const juce::Identifier& getCardGapDownProperty()
    {
        static const juce::Identifier property ("phaziteCardGapDown");
        return property;
    }

    const juce::Identifier& getWithoutCardsProperty()
    {
        static const juce::Identifier property ("phaziteWithoutCards");
        return property;
    }
} // namespace

void setWithoutCards (juce::Component& window)
{
    window.getProperties().set (getWithoutCardsProperty(), true);
}

void setCardCornerGaps (juce::Component& component, std::optional<juce::Point<float>> gaps)
{
    auto& properties = component.getProperties();
    const auto* across = properties.getVarPointer (getCardGapAcrossProperty());
    const auto* down = properties.getVarPointer (getCardGapDownProperty());
    const auto had = across != nullptr && down != nullptr;

    if (had == gaps.has_value()
        && (! had || (juce::exactlyEqual ((float) (double) *across, gaps->x) && juce::exactlyEqual ((float) (double) *down, gaps->y))))
        return;

    if (gaps.has_value())
    {
        properties.set (getCardGapAcrossProperty(), (double) gaps->x);
        properties.set (getCardGapDownProperty(), (double) gaps->y);
    }
    else
    {
        properties.remove (getCardGapAcrossProperty());
        properties.remove (getCardGapDownProperty());
    }

    component.repaint();
}

float getCornerInCard (const juce::Component& component, float own)
{
    const auto& properties = component.getProperties();
    const auto* across = properties.getVarPointer (getCardGapAcrossProperty());
    const auto* down = properties.getVarPointer (getCardGapDownProperty());

    if (across == nullptr || down == nullptr)
        return own;

    // In a window of its own (a panel in its own window), its panel is no card.
    if (const auto* window = component.getTopLevelComponent();
        window != nullptr && (bool) window->getProperties()[getWithoutCardsProperty()])
        return own;

    return getConcentricCorner (getLook (component), (float) (double) *across, (float) (double) *down, own);
}

namespace
{
    const juce::Identifier& getShownFocusedProperty()
    {
        static const juce::Identifier property ("phaziteShownFocused");
        return property;
    }
} // namespace

bool isDrawnFocused (const juce::Component& component, bool trueIfChildIsFocused)
{
    return component.hasKeyboardFocus (trueIfChildIsFocused) || (bool) component.getProperties()[getShownFocusedProperty()];
}

void setShownFocused (juce::Component& component)
{
    component.getProperties().set (getShownFocusedProperty(), true);
    component.repaint();
}

bool isDrawnAsSwitch (const juce::Button& button)
{
    if (! button.getToggleState() || button.getRadioGroupId() != 0)
        return false;

    if (dynamic_cast<const juce::TextButton*> (&button) != nullptr && button.getConnectedEdgeFlags() != 0)
        return false;

    if (const auto* iconButton = dynamic_cast<const IconButton*> (&button); iconButton != nullptr && iconButton->isAccented())
        return false;

    return button.findColour (juce::TextButton::buttonOnColourId) == getPalette (button).accent;
}

bool isOnInOwnColour (const juce::Button& button)
{
    return button.isColourSpecified (juce::TextButton::buttonOnColourId);
}

juce::Font LookAndFeel::getTabButtonFont (juce::TabBarButton&, float)
{
    return barTab.getFont();
}

//==============================================================================
const Palette& getPalette (const juce::Component& component)
{
    if (auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel()))
        return lookAndFeel->getPalette();

    static const auto fallback = getPalette (ThemeName::dark);
    return fallback;
}

namespace
{
    ThemeName getThemeOf (const juce::Component& component)
    {
        const auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel());
        return lookAndFeel != nullptr ? lookAndFeel->getTheme() : ThemeName::dark;
    }
} // namespace

juce::LookAndFeel* findLiftedLook (const juce::Component& component, std::optional<Lift> lift)
{
    const auto* parent = component.getParentComponent();
    auto* look = dynamic_cast<LookAndFeel*> (parent != nullptr ? &parent->getLookAndFeel() : &juce::LookAndFeel::getDefaultLookAndFeel());
    return look != nullptr && lift.has_value() ? &look->getLifted (*lift) : nullptr;
}

juce::Colour getLiftedSurface (juce::Colour surface, const juce::Component& component, Lift lift)
{
    return getLiftedSurface (surface, getThemeOf (component), lift);
}

std::optional<juce::Colour> getLiftEdge (const juce::Component& component, Lift lift)
{
    return getLiftEdge (getThemeOf (component), lift);
}

juce::Font getVoiceTitleFont (const juce::Component& component)
{
    if (auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel()))
        return lookAndFeel->getVoiceTitleFont();

    return juce::Font (juce::FontOptions (TextSize::heading, juce::Font::bold));
}

bool isMotionReduced (const juce::Component& component)
{
    const auto* lookAndFeel = dynamic_cast<const LookAndFeel*> (&component.getLookAndFeel());
    return lookAndFeel != nullptr && lookAndFeel->isMotionReduced();
}

//==============================================================================
namespace
{
    // The palette's colours by their places, which a component keeps of a colour set by role (setThemeColour()).
    constexpr juce::Colour Palette::* paletteRoles[] = {
        &Palette::background,
        &Palette::surface,
        &Palette::surfaceRaised,
        &Palette::border,
        &Palette::controlBorder,
        &Palette::text,
        &Palette::textMuted,
        &Palette::textBright,
        &Palette::accent,
        &Palette::textOnAccent,
        &Palette::focus,
        &Palette::hover,
        &Palette::selected,
        &Palette::selectedInactive,
        &Palette::switchedOn,
        &Palette::switchedOnEdge,
        &Palette::switchedOnInk,
        &Palette::scrollThumb,
        &Palette::indentGuide,
        &Palette::warning,
        &Palette::danger,
        &Palette::loop,
        &Palette::modulation,
        &Palette::frozen,
        &Palette::boost,
        &Palette::playing,
        &Palette::soloed,
        &Palette::heading,
        &Palette::modified,
        &Palette::panelBorder,
        &Palette::toolbarHover,
        &Palette::toolbarActive,
        &Palette::settingsField,
        &Palette::settingsFieldBorder,
        &Palette::settingsDropdown,
        &Palette::settingsDropdownBorder,
        &Palette::checkbox,
        &Palette::checkboxBorder,
        &Palette::checkboxTick,
    };
    static_assert (sizeof (Palette) == std::size (paletteRoles) * sizeof (juce::Colour), "paletteRoles lists every colour of Palette's");

    // The colours a component has set by role, each [its colour ID, its role's place, its alpha, the colour it set].
    const juce::Identifier themeColoursProperty { "phaziteThemeColours" };

    void applyThemeColour (juce::Component& component, juce::var& entry)
    {
        auto& fields = *entry.getArray();
        const auto& role = getPalette (component).*paletteRoles[(int) fields[1]];
        const auto colour = role.withMultipliedAlpha ((float) (double) fields[2]);
        component.setColour ((int) fields[0], colour);
        fields.set (3, (juce::int64) colour.getARGB());
    }

    void refreshThemeIn (juce::Component& component)
    {
        if (auto* entries = component.getProperties().getVarPointer (themeColoursProperty); entries != nullptr && entries->isArray())
            for (auto& entry : *entries->getArray())
                if (const auto colourID = (int) entry[0];
                    component.isColourSpecified (colourID)
                    && (juce::int64) component.findColour (colourID).getARGB() == (juce::int64) entry[3])
                    applyThemeColour (component, entry);

        if (auto* field = dynamic_cast<juce::TextEditor*> (&component))
        {
            // Not as the field's own colour (true would set its textColourId): that would keep this theme's after the next
            // switch, which the look and feel's colour follows.
            field->applyColourToAllText (field->findColour (juce::TextEditor::textColourId), false);

            if (const auto placeholder = field->getTextToShowWhenEmpty(); placeholder.isNotEmpty())
                field->setTextToShowWhenEmpty (placeholder, getPalette (*field).textMuted);
        }

        for (auto* child : component.getChildren())
            refreshThemeIn (*child);
    }
} // namespace

void setThemeColour (juce::Component& component, int colourId, juce::Colour Palette::* role, float alpha)
{
    const auto* found = std::find (std::begin (paletteRoles), std::end (paletteRoles), role);
    jassert (found != std::end (paletteRoles));
    auto& properties = component.getProperties();

    if (! properties.contains (themeColoursProperty))
        properties.set (themeColoursProperty, juce::Array<juce::var>());

    auto& entries = *properties.getVarPointer (themeColoursProperty)->getArray();
    juce::var* entry = nullptr;

    for (auto& each : entries)
        if ((int) each[0] == colourId)
            entry = &each;

    if (entry == nullptr)
    {
        entries.add (juce::Array<juce::var> { colourId, 0, 1.0, 0 });
        entry = &entries.getReference (entries.size() - 1);
    }

    entry->getArray()->set (1, (int) std::distance (std::begin (paletteRoles), found));
    entry->getArray()->set (2, (double) alpha);
    applyThemeColour (component, *entry);
}

void refreshTheme (juce::Component& window)
{
    refreshThemeIn (window);
    window.sendLookAndFeelChange();
}

juce::Colour drawListRow (juce::Graphics& g, const juce::Component& list, juce::Rectangle<float> row, bool selected, bool hovered,
                          bool listHasFocus)
{
    const auto& p = getPalette (list);

    if (selected || hovered)
    {
        g.setColour (selected ? (listHasFocus ? p.selected : p.selectedInactive) : p.hover);
        g.fillRoundedRectangle (row.reduced (ListRow::inset, 0.0f), cornerRadius);
    }

    return selected ? p.textBright : p.text;
}

juce::juce_wchar toKeyCapCase (juce::juce_wchar c)
{
    auto upper = juce::CharacterFunctions::toUpperCase (c);

    if (upper >= 0xe0 && upper <= 0xfe && upper != 0xf7)
        upper -= 0x20;

    return upper;
}

namespace
{
    // A key JUCE writes by its number ("#e9") as its character; any other key as it is.
    juce::String showKeyCharacter (const juce::String& key)
    {
        const auto hex = key.substring (1);

        if (key.startsWithChar ('#') && hex.isNotEmpty() && hex.containsOnly ("0123456789abcdefABCDEF"))
            return juce::String::charToString (toKeyCapCase ((juce::juce_wchar) hex.getHexValue32()));

        return key;
    }
} // namespace

juce::StringArray splitKeyCaps (const juce::String& shortcut)
{
    // At each "+" that ends a key: not one that is the key itself ("Ctrl++", "ctrl + +"), nor numpad's ("Numpad +").
    juce::StringArray keys;
    juce::String current;

    for (const auto c : shortcut)
    {
        const auto trimmed = current.trim();

        if (c == '+' && trimmed.isNotEmpty() && ! (current.endsWithChar (' ') && trimmed.equalsIgnoreCase ("numpad")))
        {
            keys.add (showKeyCharacter (trimmed));
            current.clear();
        }
        else
        {
            current += juce::String::charToString (c);
        }
    }

    if (current.trim().isNotEmpty())
        keys.add (showKeyCharacter (current.trim()));

    return keys;
}

juce::String showKeyCharacters (const juce::String& description)
{
    if (! description.containsChar ('#'))
        return description;

    juce::StringArray parts;
    parts.addTokens (description, " ", {});

    for (auto& part : parts)
        part = showKeyCharacter (part);

    return parts.joinIntoString (" ");
}

float drawKeyCaps (juce::Graphics& g, const Palette& p, const juce::String& shortcut, juce::Rectangle<float> area, juce::Colour text)
{
    // From the last key leftwards ("Ctrl+Shift+P": P, then Shift, then Ctrl).
    const auto keys = splitKeyCaps (shortcut);
    const auto font = juce::Font (juce::FontOptions (KeyCap::textSize));
    g.setFont (font);
    auto right = area.getRight();

    for (int i = keys.size(); --i >= 0;)
    {
        const auto key = keys[i].trim();
        const auto width = juce::jmax (KeyCap::height, juce::TextLayout::getStringWidth (font, key) + 2.0f * KeyCap::padding);
        const auto box = juce::Rectangle<float> (right - width, area.getCentreY() - KeyCap::height / 2.0f, width, KeyCap::height);

        g.setColour (p.textMuted.withAlpha (KeyCap::fill));
        g.fillRoundedRectangle (box, KeyCap::corner);
        g.setColour (p.controlBorder);
        g.drawRoundedRectangle (box.reduced (0.5f), KeyCap::corner, 1.0f);
        g.setColour (text);
        g.drawText (key, box, juce::Justification::centred, false);

        right = box.getX() - KeyCap::gap;
    }

    return area.getRight() - right - KeyCap::gap;
}

float snapToPixels (juce::Graphics& g, float position)
{
    const auto scale = std::max (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    return std::round (position * scale) / scale;
}

juce::Rectangle<float> snapToPixels (juce::Graphics& g, juce::Rectangle<float> area)
{
    const auto left = snapToPixels (g, area.getX()), top = snapToPixels (g, area.getY());
    const auto right = snapToPixels (g, area.getRight()), bottom = snapToPixels (g, area.getBottom());
    return { left, top, std::max (0.0f, right - left), std::max (0.0f, bottom - top) };
}
} // namespace phazite::ui
