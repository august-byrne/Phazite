// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimeSignatureMenu.h"
#include "SongPlaceText.h"
#include "model/arrangement/TimelineModel.h"
#include "model/project/ProjectContext.h"
#include "model/transport/TempoModel.h"
#include "ui/components/ValueText.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/DesignTokens.h"

#include <PhaziteText/ui-timeline.h>

#include <algorithm>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::timeline::timeSignatures;

namespace
{
    // The time signatures most songs are in, the one in effect ticked, before them where it is none of them; and Other...
    void addChoices (juce::PopupMenu& menu, TimeSignature current, const std::function<void (TimeSignature)>& choose,
                     const TypeTimeSignature& type)
    {
        const auto add = [&menu, current, &choose] (TimeSignature signature)
        { menu.addItem (formatTimeSignature (signature), true, signature == current, [choose, signature] { choose (signature); }); };

        if (std::find (commonTimeSignatures.begin(), commonTimeSignatures.end(), current) == commonTimeSignatures.end())
        {
            add (current);
            menu.addSeparator();
        }

        for (const auto signature : commonTimeSignatures)
            add (signature);

        menu.addItem (words::menu::other, [type, current, choose] { type (current, choose); });
    }
} // namespace

//==============================================================================
TimeSignatureField::TimeSignatureField (juce::Component& c)
    : owner (c)
{
}

TimeSignatureField::~TimeSignatureField()
{
    masterReference.clear();
}

void TimeSignatureField::open (juce::Rectangle<int> area, TimeSignature shown, std::function<void (TimeSignature)> then)
{
    auto* parent = TypedField::findParent (owner);

    if (parent == nullptr)
        return;

    field = std::make_unique<TypedField> (owner);
    field->setTitle (words::fieldTitle);
    field->getTarget = [this, area] (const juce::Component& in)
    {
        const auto size = area.withSizeKeepingCentre (std::max (area.getWidth(), TypedField::getMinimumWidth()), controlHeight);
        return in.getLocalArea (&owner, size);
    };
    field->getTexts = [] { return juce::StringArray { formatTimeSignature ({ 32, 16 }) }; };
    field->onApply = [then = std::move (then)] (const juce::String& text)
    {
        if (const auto typed = parseTimeSignature (text))
            then (*typed);
    };
    field->onFinished = [weakThis = juce::WeakReference<TimeSignatureField> (this)]
    {
        juce::MessageManager::callAsync (
            [weakThis]
            {
                if (weakThis != nullptr && weakThis->field != nullptr && weakThis->field->isFinished())
                    weakThis->field = nullptr;
            });
    };

    parent->addAndMakeVisible (*field);
    field->show (formatTimeSignature (shown));
}

//==============================================================================
juce::String describeTimeSignatureFrom (TimeSignature signature, int bar)
{
    return words::fromBar (formatTimeSignature (signature), bar);
}

juce::String describeTimeMissingBefore (const ProjectContext& context, BeatPosition change)
{
    const auto missing = getTimeMissingBefore (context, change);

    if (missing <= BeatDuration())
        return {};

    // Of the time signature before it alone: counted along the song's bars, it would go past the change.
    const auto bars = getBars (context);
    const auto before = bars.getTimeSignatures()[bars.findTimeSignatureAt (change) - 1].signature;
    return formatSongLength (Bars ({ { BeatPosition(), before } }), {}, missing);
}

juce::PopupMenu makeTimeSignatureMenu (ProjectContext& context, CommandBridge& commands, BeatPosition where, int firstBar,
                                       const TypeTimeSignature& type, std::optional<BeatPosition> from)
{
    juce::PopupMenu menu;

    if (! context.hasProject())
        return menu;

    const auto bars = getBars (context);
    const auto index = bars.findTimeSignatureAt (where);
    const auto change = bars.getTimeSignatures()[index];
    const auto isOneOfSeveral = bars.getTimeSignatures().size() > 1;

    if (isOneOfSeveral)
        menu.addSectionHeader (describeTimeSignatureFrom (change.signature, firstBar + 1));

    addChoices (
        menu, change.signature, [&context, start = change.beat] (TimeSignature chosen) { setTimeSignatureAt (context, start, chosen); },
        type);

    if (from.has_value())
        if (const auto bar = bars.getBarAt (*from); bars.getBarStart (bar) > change.beat)
            menu.addSubMenu (words::menu::fromBarOn (bar + 1), makeTimeSignatureFromBarMenu (context, *from, type));

    if (! isOneOfSeveral)
        return menu;

    menu.addSeparator();

    if (index > 0)
    {
        // The bar before it cut short, as what is before it changed after it was put there: how much time completes it.
        if (const auto missing = describeTimeMissingBefore (context, change.beat); missing.isNotEmpty() && firstBar > 0)
            menu.addItem (words::menu::completeBar (firstBar, missing), // the bar before it, from 1
                          [&context, start = change.beat] { completeBarBefore (context, start); });

        menu.addItem (words::menu::deleteChange, [&context, start = change.beat] { deleteTimeSignatureChange (context, start); });
    }

    addCommandItem (menu, commands, "transport.removeTimeSignatureChanges");
    return menu;
}

juce::PopupMenu makeTimeSignatureFromBarMenu (ProjectContext& context, BeatPosition where, const TypeTimeSignature& type, bool headed)
{
    juce::PopupMenu menu;

    if (! context.hasProject())
        return menu;

    if (headed)
        menu.addSectionHeader (words::menu::fromBarOn (getBarAt (context, where) + 1));

    addChoices (
        menu, getTimeSignatureAt (context, where),
        [&context, where] (TimeSignature chosen) { addTimeSignatureChange (context, where, chosen); }, type);
    return menu;
}
} // namespace phazite::ui
