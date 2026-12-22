// SPDX-License-Identifier: AGPL-3.0-or-later
// A frozen track's snowflake (model/mixer/FreezeModel.h), in its playlist header, its mixer strip and the inspector: it shows
// while the track plays a file of its sound, and a click plays the track live again.
#pragma once

#include "model/base/IDs.h"
#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite
{
class ProjectContext;
}

namespace phazite::ui
{
class FrozenButton : public IconButton
{
public:
    explicit FrozenButton (ProjectContext&);

    void setTrack (TrackID); // an empty ID for none
    void update();           // whether its track is frozen, and its name, as they are now
    bool isTrackFrozen() const noexcept { return frozen; }

private:
    ProjectContext& context;
    TrackID track;
    bool frozen = false;
};
} // namespace phazite::ui
