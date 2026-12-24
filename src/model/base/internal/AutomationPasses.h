// SPDX-License-Identifier: AGPL-3.0-or-later
// The automation written by hand as a song plays, in touch, latch and write (model/automation/AutomationValues.h:
// AutomationMode), as editing sees it: the passes that write it, what editing tells them, and what it asks of them. What
// plays the song writes them, and sets them on it while it is there (Song::setAutomationPasses()). A song that nothing plays
// has none (one outside a project, a copy, an old version's as it is bounced or exported): nobody is told, no parameter is
// being written and no pass is under way. Message thread.
#pragma once

namespace phazite
{
struct ParameterRef;

class AutomationPasses
{
public:
    virtual ~AutomationPasses() = default;

    // A control grabbed (model/devices/ParameterHandle.h), its drag's undo step begun or joined: from here its moves are
    // written as its track's mode says, or, grabbed while the song is stopped, from where playback starts. What
    // grabTakenBack() goes back to is noted here.
    virtual void controlGrabbed (const ParameterRef&) = 0;

    // A parameter moved for the first time by a MIDI controller's burst (model/midi/internal/MidiLinks.h), in the burst's
    // step: written as a grabbed control's, but nothing takes it back, and playback that starts meanwhile doesn't begin it.
    virtual void controllerTurned (const ParameterRef&) = 0;

    // The control or the controller let go of, told while the step it changed things in is still open: what its pass wrote
    // joins that step.
    virtual void letGo (const ParameterRef&) = 0;

    // Let go of having changed nothing, with no step open (a burst that set every value as it was): nothing is written. A
    // pass in touch goes, as if never grabbed; one in latch or write writes on, as one not grabbed does.
    virtual void letGoUnchanged (const ParameterRef&) = 0;

    // A control's drag taken back (Escape), told just before its step is rolled back: what its pass recorded since the grab
    // goes, and the pass is as it was before the grab.
    virtual void grabTakenBack (const ParameterRef&) = 0;

    // A parameter that its curve names otherwise from now on (a folder's volume, as the folder is made a bus or a plain
    // folder: model/mixer/internal/Buses.h): a pass that writes it writes on by its new name, so that what was ridden is
    // written.
    virtual void parameterRenamed (const ParameterRef& from, const ParameterRef& to) = 0;

    // Whether a pass writes a parameter now, which plays its value set by hand meanwhile: a value set by hand moves no
    // curve's one point then (model/automation/internal/Automation.h: moveOnlyPoint()).
    virtual bool isWriting (const ParameterRef&) const = 0;

    // Whether any pass is under way, or what one finished waits to be written (a drag's end): its points are the song's it
    // began on, so a version opened in the song's place (model/versions/VersionsModel.h) waits for Stop, and so does Back to
    // Now from one, whose undos and redos it would record.
    virtual bool isPassUnderWay() const = 0;
};
} // namespace phazite
