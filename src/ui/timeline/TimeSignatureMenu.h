// SPDX-License-Identifier: AGPL-3.0-or-later
// How the song's time signatures are changed from a menu (model/transport/TempoModel.h), the same wherever one shows: the menu
// of the one in effect at a place, which its flag in a ruler (RulerBars.h) and the transport bar's time signature open; the
// choices for one from a bar on, in a ruler's menu; and the field that one the menus don't list is typed in.
#pragma once

#include "model/base/Beats.h"
#include "model/transport/TempoValues.h"
#include "ui/components/TypedField.h"
#include "ui/input/CommandBridge.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>

namespace phazite
{
class ProjectContext;
} // namespace phazite

namespace phazite::ui
{
// The field (TypedField.h), over a part of the component that holds this: "7/16" typed, one Phazite doesn't take changing
// nothing.
class TimeSignatureField
{
public:
    explicit TimeSignatureField (juce::Component& owner);
    ~TimeSignatureField();

    // Opens it with one's text, and calls back with what is typed; and closes it, nothing typed (another project).
    void open (juce::Rectangle<int> area, TimeSignature shown, std::function<void (TimeSignature)> then);
    void close() { field = nullptr; }

    TypedField* get() const noexcept { return field.get(); } // while it is open (for tests)

private:
    juce::Component& owner;
    std::unique_ptr<TypedField> field;

    JUCE_DECLARE_WEAK_REFERENCEABLE (TimeSignatureField)
};

// Opens the field for a menu's Other..., where what shows the menu has it.
using TypeTimeSignature = std::function<void (TimeSignature shown, std::function<void (TimeSignature)> then)>;

// The menu of the time signature in effect at a place: headed, in a song of more than one, by it and the bar it starts, from 0
// as what shows the menu counts bars (the piano roll's ruler from its clip's start); the time signatures it can be, with
// Other... to type one, and with from, the same for one from the start of the bar there on, unless it starts there already;
// and for a change, the bar before it completed where it is cut short, and it, or every change, deleted.
juce::PopupMenu makeTimeSignatureMenu (ProjectContext&, CommandBridge&, BeatPosition where, int firstBar, const TypeTimeSignature&,
                                       std::optional<BeatPosition> from = {});

// The time signatures, for one from the start of the bar at a place on, the one in effect there ticked: a submenu's items, or a
// menu of its own, headed by the bar ("From Bar 9 On").
juce::PopupMenu makeTimeSignatureFromBarMenu (ProjectContext&, BeatPosition where, const TypeTimeSignature&, bool headed = false);

// "3/4 from bar 9", for the hint bar and the menu's header: bars from 1. And how much of its bar is missing before a change that
// cuts it short, in the beats of that bar's time signature ("1 beat"); nothing for one that doesn't.
juce::String describeTimeSignatureFrom (TimeSignature, int bar);
juce::String describeTimeMissingBefore (const ProjectContext&, BeatPosition change);
} // namespace phazite::ui
