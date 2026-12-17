// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SidechainMenus.h"
#include "model/mixer/MixerModel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-devices.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    constexpr float dotSize = 8.0f;
    constexpr float arrowSize = 8.0f; // the chevron, as a list's (LookAndFeel::drawComboBox())

    // A dot in a track's colour, for its menu item.
    std::unique_ptr<juce::Drawable> makeDot (juce::Colour colour)
    {
        auto dot = std::make_unique<juce::DrawablePath>();
        juce::Path path;
        path.addEllipse (0.0f, 0.0f, dotSize, dotSize);
        dot->setPath (path);
        dot->setFill (colour);
        return dot;
    }

    // A track to listen to, with its colour; one that can't be picked, greyed, with why.
    juce::PopupMenu::Item makeTrackItem (const juce::Component& over, const SidechainChoice& choice, bool ticked,
                                         std::function<void()> action)
    {
        juce::PopupMenu::Item item (
            choice.whyNot.isEmpty() ? choice.name : juce::String (words::sidechainMenus::trackUnavailable (choice.name, choice.whyNot)));
        item.setImage (makeDot (getTrackHue (choice.colour, over)));
        item.setEnabled (choice.whyNot.isEmpty());
        item.setTicked (ticked);
        item.setAction (std::move (action));
        return item;
    }

    juce::String describeNone (const juce::String& meaning)
    {
        return meaning.isEmpty() ? juce::String (::phazite::text::ui::components::buttons::none)
                                 : juce::String (words::sidechainMenus::noneMeaning (meaning));
    }
} // namespace

juce::String getOwnSoundMeaning()
{
    return words::sidechainMenus::ownSound;
}

juce::String getSidechainLabel()
{
    return words::sidechainMenus::sidechain;
}

juce::PopupMenu makeSidechainMenu (const juce::Component& over, ProjectContext& context, DeviceID device,
                                   const std::function<void()>& changed, const juce::String& noneMeaning)
{
    juce::PopupMenu menu;
    const auto source = getSidechainSource (context, device);
    const auto choose = [&context, device, changed] (TrackID track)
    {
        return [&context, device, changed, track]
        {
            setSidechainSource (context, device, track);

            if (changed)
                changed();
        };
    };

    menu.addItem (juce::PopupMenu::Item (describeNone (noneMeaning)).setTicked (! source.isValid()).setAction (choose ({})));
    menu.addSeparator();

    for (const auto& choice : getSidechainChoices (context, device))
        menu.addItem (makeTrackItem (over, choice, choice.track == source, choose (choice.track)));

    return menu;
}

juce::PopupMenu makeDuckUnderMenu (const juce::Component& over, ProjectContext& context, TrackID ducked)
{
    juce::PopupMenu menu;

    for (const auto& choice : getDuckUnderChoices (context, ducked))
        menu.addItem (makeTrackItem (over, choice, false, [&context, ducked, key = choice.track] { duckUnder (context, ducked, key); }));

    return menu;
}

//==============================================================================
SidechainButton::SidechainButton (ProjectContext& c, DeviceID id)
    : juce::Button (getSidechainLabel()),
      context (c),
      device (id)
{
    setButtonIntent (*this, ButtonIntent::open);
    setTitle (getSidechainLabel());
    refresh();
}

void SidechainButton::show (const SidechainChoice& newSource)
{
    source = newSource;
    const auto listens = source.track.isValid();
    const auto none = describeNone (noneMeaning);

    // A plug-in still loading (or gone with its helper, until it is reloaded) hasn't said whether it has a sidechain:
    // nothing to choose until it has.
    const auto canChoose = hasSidechain (context, device);
    setEnabled (canChoose);
    namespace said = words::sidechainMenus;
    setButtonText (listens ? source.name : juce::String (said::none));
    setDescription (listens ? juce::String (said::listensTo (source.name)) : none);
    setTooltip (! canChoose ? juce::String (said::notLoaded)
                : listens   ? juce::String (said::listensToTooltip (source.name))
                            : juce::String (said::chooseTooltip (none)));
    repaint();
}

int getSidechainLabelWidth()
{
    return (int) std::ceil (juce::GlyphArrangement::getStringWidth (juce::FontOptions (TextSize::small), getSidechainLabel())) + Space::xs;
}

void SidechainButton::refresh()
{
    const auto track = getSidechainSource (context, device);
    SidechainChoice shown;

    for (const auto& choice : getSidechainChoices (context, device))
        if (choice.track == track)
            shown = choice;

    show (shown);
}

void SidechainButton::setNoneMeaning (const juce::String& meaning)
{
    noneMeaning = meaning;
    show (source);
}

juce::PopupMenu SidechainButton::getMenu()
{
    const juce::Component::SafePointer<SidechainButton> safeThis (this);
    return makeSidechainMenu (
        *this, context, device,
        [safeThis]
        {
            if (safeThis == nullptr)
                return;

            safeThis->refresh();

            if (safeThis->onChange)
                safeThis->onChange();
        },
        noneMeaning);
}

void SidechainButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    // As a list to pick from (LookAndFeel::drawComboBox()): on the surface, outlined (in the focus colour while it has the
    // keys), its arrow at its right; lit under the pointer, as a button is.
    const auto& p = getPalette (*this);
    const auto bounds = getLocalBounds().toFloat();
    const auto alpha = isEnabled() ? 1.0f : 0.5f;
    g.setColour (p.surface);
    g.fillRoundedRectangle (bounds, getShapeCorner (*this, cornerRadius));

    if (isEnabled() && (isHighlighted || isDown))
    {
        g.setColour (isDown ? p.selected : p.hover);
        g.fillRoundedRectangle (bounds, getShapeCorner (*this, cornerRadius));
    }

    g.setColour ((hasKeyboardFocus (false) ? p.focus : p.controlBorder).withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (bounds.reduced (0.5f), getShapeCorner (*this, cornerRadius), 1.0f);

    const juce::Point<float> arrow { bounds.getRight() - (float) Space::m, bounds.getCentreY() };
    juce::Path chevron;
    chevron.startNewSubPath (arrow.x - arrowSize / 2.0f, arrow.y - arrowSize / 4.0f);
    chevron.lineTo (arrow.x, arrow.y + arrowSize / 4.0f);
    chevron.lineTo (arrow.x + arrowSize / 2.0f, arrow.y - arrowSize / 4.0f);
    g.setColour (p.text.withMultipliedAlpha (alpha));
    g.strokePath (chevron, juce::PathStrokeType (1.25f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // The track's dot, then its name; or a hollow dot and None while it listens to no other track.
    auto area = getLocalBounds().withTrimmedRight (Space::xl).reduced (Space::s, 0);
    const auto dot = area.removeFromLeft ((int) dotSize).toFloat().withSizeKeepingCentre (dotSize, dotSize);
    area.removeFromLeft (Space::s);

    if (source.track.isValid())
    {
        g.setColour (getTrackHue (source.colour, *this).withMultipliedAlpha (alpha));
        g.fillEllipse (dot);
    }
    else
    {
        g.setColour (p.textMuted.withMultipliedAlpha (alpha));
        g.drawEllipse (dot.reduced (0.5f), 1.0f);
    }

    g.setColour ((source.track.isValid() ? p.text : p.textMuted).withMultipliedAlpha (alpha));
    g.setFont (juce::FontOptions (LookAndFeel::getTextSizeFor ((float) getHeight() * 0.85f))); // as a list's (getComboBoxFont())
    g.drawText (getButtonText(), area, juce::Justification::centredLeft, true);
}

void SidechainButton::clicked()
{
    // Under it, at least as wide, as a list's menu opens.
    getMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMinimumWidth (getWidth()));
}
} // namespace phazite::ui
