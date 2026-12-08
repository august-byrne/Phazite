// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PresetPick.h"
#include "LibraryDrag.h"
#include "model/presets/PresetModel.h"
#include "model/project/ProjectContext.h"

#include <memory>

namespace phazite::ui
{
namespace
{
    PackOffer& getOffer()
    {
        static PackOffer offer;
        return offer;
    }

    PackKnown& getKnown()
    {
        static PackKnown known;
        return known;
    }

    PacksWaiting& getWaiting()
    {
        static PacksWaiting waiting;
        return waiting;
    }

    // The pack a preset needs: one missing, or one in whose presets asked for before still wait to be put (the preset read
    // again only while some wait).
    juce::String findPackToOffer (const juce::File& preset)
    {
        if (getOffer() == nullptr)
            return {};

        if (auto missing = findPackMissingFor (preset); missing.isNotEmpty())
            return missing;

        const auto waiting = getWaiting() != nullptr ? getWaiting()() : juce::StringArray();

        if (waiting.isEmpty())
            return {};

        const auto info = readPresetInfo (preset);
        return info.has_value() && waiting.contains (info->pack) ? info->pack : juce::String();
    }
} // namespace

void setPackOffer (PackOffer offer, PackKnown known, PacksWaiting waiting)
{
    getOffer() = std::move (offer);
    getKnown() = std::move (known);
    getWaiting() = std::move (waiting);
}

bool canOfferPack (const juce::String& pack)
{
    return pack.isNotEmpty() && getOffer() != nullptr && getKnown() != nullptr && getKnown() (pack);
}

bool needsPackOffer (const juce::File& preset)
{
    return findPackToOffer (preset).isNotEmpty();
}

bool offerPack (const ProjectContext& context, const juce::String& pack, const juce::String& forName, std::function<void()> whenInstalled)
{
    if (getOffer() == nullptr || pack.isEmpty())
        return false;

    // Called once the pack is in, for the project that was open as it was offered.
    const auto project = context.getProjectNumber();
    return getOffer() (pack, forName,
                       [&context, project, whenInstalled = std::move (whenInstalled)]
                       {
                           if (context.hasProject() && context.getProjectNumber() == project && whenInstalled != nullptr)
                               whenInstalled();
                       });
}

PresetPick pickPreset (const ProjectContext& context, const juce::File& preset, std::function<bool()> put,
                       std::function<void()> whenPutLater)
{
    if (put == nullptr)
        return PresetPick::refused;

    const auto pack = findPackToOffer (preset);

    // Put once the pack is in, wherever it was to go, if that is still there (put() finds it gone and puts nothing); now,
    // for a pack the offer doesn't know.
    const auto shared = std::make_shared<std::function<bool()>> (std::move (put));

    if (pack.isNotEmpty()
        && offerPack (context, pack, preset.getFileNameWithoutExtension(),
                      [shared, whenPutLater = std::move (whenPutLater)]
                      {
                          if ((*shared)() && whenPutLater != nullptr)
                              whenPutLater();
                      }))
        return PresetPick::offered;

    return (*shared)() ? PresetPick::put : PresetPick::refused;
}

PresetPick placePreset (ProjectContext& context, const juce::File& preset, TrackID track, std::function<void()> whenPutLater)
{
    return pickPreset (
        context, preset, [&context, preset, track] { return loadPreset (context, preset, track); }, std::move (whenPutLater));
}

bool dropPreset (ProjectContext& context, const juce::var& description, const juce::File& preset, TrackID track)
{
    return placePreset (context, preset, track, [description] { notePlacedLater (description); }) == PresetPick::put;
}
} // namespace phazite::ui
