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
} // namespace

void setPackOffer (PackOffer offer, PackKnown known)
{
    getOffer() = std::move (offer);
    getKnown() = std::move (known);
}

bool canOfferPack (const juce::String& pack)
{
    return pack.isNotEmpty() && getOffer() != nullptr && getKnown() != nullptr && getKnown() (pack);
}

bool needsPackOffer (const juce::File& preset)
{
    return getOffer() != nullptr && findPackMissingFor (preset).isNotEmpty();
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

    const auto pack = getOffer() != nullptr ? findPackMissingFor (preset) : juce::String();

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
