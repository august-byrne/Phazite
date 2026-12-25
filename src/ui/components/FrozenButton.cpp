// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FrozenButton.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/mixer/FreezeModel.h"
#include "ui/theme/ButtonRole.h"

#include <PhaziteText/ui-components.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::components::frozenButton;

FrozenButton::FrozenButton (ProjectContext& projectContext)
    : IconButton (words::unfreeze, Icon::frozen),
      context (projectContext)
{
    setButtonIntent (*this, ButtonIntent::act);
    setQuiet (true);
    setMouseClickGrabsKeyboardFocus (false);
    onClick = [this] { unfreezeTrack (context, track); };
}

void FrozenButton::setTrack (TrackID newTrack)
{
    track = newTrack;
    update();
}

void FrozenButton::update()
{
    const auto row = getTrackRow (context, track);
    frozen = row.has_value() && row->frozen;
    setTooltip (frozen ? juce::String (words::tooltip (row->name)) : juce::String());
}
} // namespace phazite::ui
