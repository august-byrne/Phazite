// SPDX-License-Identifier: AGPL-3.0-or-later
// The master's strip in the mixer (docs/design/mixer.md, "The master"): a strip as the channels', its effects from the top and
// its fader level with theirs, with the decibels beside it that all of them are read by; and at its foot, where a channel has
// its pan and where it goes, the song's loudness.
#pragma once

#include "DeviceSlots.h"
#include "StripParts.h"
#include "StripRows.h"
#include "model/project/ProjectContext.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"

#include <array>
#include <optional>

namespace phazite::ui
{
// How loud the song is (MixerModel.h: getLoudness()): the integrated loudness large, the one a song is released at, and under
// it the short-term and the momentary loudness and the true peak. A click starts the integrated loudness and the peak again.
class LoudnessReadout : public juce::Button
{
public:
    explicit LoudnessReadout (ProjectContext&);

    void update(); // at its owner's ticks
    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;
    using juce::Button::clicked; // the overload with the keys held, which this leaves as it is
    void clicked() override;

    static constexpr int height = 78;

private:
    ProjectContext& context;
    DrawnNumbers drawn;                   // the readings it shows, so that its text is made again only when one moved
    std::array<juce::String, 4> readings; // integrated, short-term, momentary, true peak: a dash until enough was measured
};

class MasterStrip : public juce::Component,
                    public juce::DragAndDropTarget,
                    private ProjectContext::Listener,
                    private DisplayTicker::Display
{
public:
    static constexpr int width = strip::stripWidth;
    static int getMinimumHeight() { return strip::getMinimumStripHeight(); } // as ChannelStrip's

    // Shows the open project's master, and nothing while none is open.
    MasterStrip (CommandBridge&, ProjectContext&); // the commands, for the effects' menus
    ~MasterStrip() override;

    // Selected, by a click on it as every other strip is, or the lower panel showing its devices without that (MixerModel.h:
    // getShownChannel()): lighter, as a channel's strip is then.
    void setSelected (bool);
    void setShownBelow (bool);

    // Whether it shows the button that adds an effect, as a channel's strip does (ChannelStrip::isInUse()).
    bool isInUse() const noexcept { return inUse; }

    // Where its scale's numbers begin, from its left: where the line drawn from a channel's fader held ends.
    int getScaleX() const { return volume.getX(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override; // selects the master
    void parentHierarchyChanged() override { updateLift(); }
    void focusOfChildComponentChanged (FocusChangeType) override;

    // An effect, or a preset of one or of a container, dragged from the browser goes onto the master.
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override { setDropping (true); }
    void itemDragExit (const SourceDetails&) override { setDropping (false); }
    void itemDropped (const SourceDetails&) override;

private:
    ProjectContext& context;
    bool selected = false, shownBelow = false, dropping = false, inUse = false, reachedByKeys = false;

    // Tells the strip when the pointer comes into it or leaves it, over its controls as over itself.
    struct Pointer : public juce::MouseListener
    {
        explicit Pointer (MasterStrip& s)
            : strip (s)
        {
        }

        void mouseEnter (const juce::MouseEvent&) override { strip.updateInUse(); }
        void mouseExit (const juce::MouseEvent&) override { strip.updateInUse(); }

        MasterStrip& strip;
    };

    Pointer pointer { *this };
    juce::Label nameLabel;
    DeviceSlots effects;
    juce::Viewport deviceView;
    MeterFader volume;
    strip::PeakNumber peakNumber { volume.meter };
    strip::ValueReadout volumeNumber { volume.fader, strip::describeLevel };
    ParameterAttachment volumeAttachment { volume.fader };
    LoudnessReadout loudness;

    void setDropping (bool);
    void updateInUse();
    std::optional<Lift> getLift() const; // how far it stands from the others
    void updateLift();
    void showProject(); // the open project's master
    void showEffects();
    void projectChanged() override { showProject(); }
    void songChanged (const SongChanges&) override;
    void tick() override; // the loudness and the controls' values, at the displays' ticks, 5 a second while it shows
};

} // namespace phazite::ui
