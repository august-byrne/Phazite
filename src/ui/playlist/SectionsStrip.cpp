// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SectionsStrip.h"
#include "ChordLane.h"
#include "model/arrangement/Outlines.h"
#include "model/transport/TempoModel.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::sectionsStrip;
namespace readouts = ::phazite::text::ui::playlist::playlistDrags::readouts;

namespace
{
    constexpr int edgeWidth = 6; // dragging this close to a section's right edge resizes it

    // Made once, not at each move of the mouse.
    const juce::String emptyHint (words::hints::empty);
    const juce::String edgeHint (words::hints::edge);
    const juce::String moveHint (words::hints::move);

    bool isNear (BeatPosition a, BeatPosition b)
    {
        return std::abs ((a - b).inBeats()) < 1.0e-4;
    }
} // namespace

//==============================================================================
// What a section's drags share: the section, and where it would go, which the strip and the playlist show while it drags
// and the song takes as the mouse goes up.
struct SectionsStrip::SectionDrag : public TimelineDrag
{
    SectionDrag (SectionsStrip& s, SectionID dragged)
        : strip (s),
          section (dragged)
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        if (const auto shown = getSongSection (strip.context, section))
        {
            target = findTarget (*shown, e);
            strip.dragChanged();
        }

        return true;
    }

    void finish (const juce::MouseEvent& e) override
    {
        if (const auto shown = getSongSection (strip.context, section); shown.has_value() && target.has_value())
            put (*shown, *target, e.mods);
    }

    // Sideways, while the section is there: once it is gone, nothing scrolls, and where it would go stays as it was.
    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        if (! getSongSection (strip.context, section).has_value())
            return std::nullopt;

        return TimelineEditor::ScrollDirections::sideways;
    }

    juce::String describe() const override
    {
        const auto shown = getSongSection (strip.context, section);
        return shown.has_value() && target.has_value() ? describeTarget (*shown, *target) : juce::String();
    }

    virtual BeatPosition findTarget (const SongSection&, const juce::MouseEvent&) const = 0;
    virtual void put (const SongSection&, BeatPosition, const juce::ModifierKeys&) = 0;
    virtual juce::String describeTarget (const SongSection&, BeatPosition) const = 0; // for the hint bar

    SectionsStrip& strip;
    const SectionID section;
    std::optional<BeatPosition> target; // where it would go
};

// The section with everything in it, to the boundary nearest the pointer; with Ctrl, a copy goes there, and with Ctrl and
// Shift, a copy as aliases, which is selected.
struct SectionsStrip::MoveSection : public SectionDrag
{
    using SectionDrag::SectionDrag;

    BeatPosition findTarget (const SongSection& shown, const juce::MouseEvent& e) const override
    {
        return strip.findNearestBoundary (shown, e.position.x);
    }

    void put (const SongSection& shown, BeatPosition to, const juce::ModifierKeys& mods) override
    {
        const auto copy = mods.isCommandDown();
        const auto alias = copy && mods.isShiftDown();

        if (copy)
        {
            if (const auto copied = copySection (strip.context, shown.id, to, alias); copied.isValid())
                strip.selection.selectOnly (copied);
        }
        else if (! isNear (to, shown.range.getStart()) && ! isNear (to, shown.range.getEnd()))
        {
            moveSection (strip.context, shown.id, to);
        }
    }

    juce::String describeTarget (const SongSection&, BeatPosition to) const override
    {
        return readouts::goesTo (strip.editor.describePlace (to));
    }
};

// Its right edge, on the grid unless Alt is held, at least a beat from its start; what comes after it moves along, unless
// Shift is held as the mouse goes up.
struct SectionsStrip::ResizeSection : public SectionDrag
{
    using SectionDrag::SectionDrag;

    BeatPosition findTarget (const SongSection& shown, const juce::MouseEvent& e) const override
    {
        return BeatPosition::max (shown.range.getStart() + BeatDuration::fromBeats (1.0),
                                  strip.editor.snap (strip.editor.getView().xToBeat (e.position.x), e.mods));
    }

    void put (const SongSection& shown, BeatPosition to, const juce::ModifierKeys& mods) override
    {
        if (! isNear (to, shown.range.getEnd()))
            resizeSection (strip.context, shown.id, to - shown.range.getStart(), ! mods.isShiftDown());
    }

    juce::String describeTarget (const SongSection& shown, BeatPosition to) const override
    {
        return readouts::trimmedEnd (strip.editor.describePlace (to), strip.editor.describeLength (shown.range.getStart(), to));
    }
};

//==============================================================================
SectionsStrip::SectionsStrip (TimelineEditor& e)
    : editor (e),
      context (e.getContext()),
      selection (context.getSongSelection()),
      range (context.getSongRange())
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::title);
    setDescription (emptyHint);
    selection.addChangeListener (this);

    // Enter or clicking elsewhere keeps the new name; Esc keeps the old one. JUCE calls onEditorHide before it
    // takes the typed name, and onTextChange after, so the name is kept there.
    nameLabel.setTitle (words::nameTitle);
    nameLabel.setFont (juce::FontOptions (TextSize::small, juce::Font::bold));
    nameLabel.onTextChange = [this] { renamed(); };
    nameLabel.onEditorHide = [this]
    {
        nameLabel.setVisible (false);
        repaint();
    };
    addChildComponent (nameLabel);
}

SectionsStrip::~SectionsStrip()
{
    selection.removeChangeListener (this);
}

void SectionsStrip::showProject()
{
    // The other project's sections can have the same IDs.
    renaming = {};
    nameLabel.hideEditor (true);
    gesture = nullptr;
    selectedShown = selection.getSections();
    sectionsChanged();
}

void SectionsStrip::sectionsChanged()
{
    sections = getSongSections (context);
    sectionsReadAt = context.getSongVersion();
    repaint();
}

void SectionsStrip::changeListenerCallback (juce::ChangeBroadcaster*)
{
    selectedShown = selection.getSections();
    repaint();
}

void SectionsStrip::readOwnEdit()
{
    // Its own edit or selection shows in the frame it made it, before the song's changes or the selection's are told: what it
    // keeps of both read again, and the lanes behind the tracks, which paint the same, repainted. Each press and release asks,
    // so only what differs from what it shows repaints, and the sections are read again only where the song changed since.
    auto changed = false;

    if (auto selectedNow = selection.getSections(); selectedNow != selectedShown)
    {
        selectedShown = std::move (selectedNow);
        changed = true;
    }

    if (context.getSongVersion() != sectionsReadAt)
    {
        auto now = getSongSections (context);
        sectionsReadAt = context.getSongVersion();

        const auto same = [] (const SongSection& a, const SongSection& b)
        {
            return a.id == b.id && a.name == b.name && a.range == b.range && a.colour == b.colour && a.tip == b.tip
                   && juce::exactlyEqual (a.energy, b.energy);
        };

        if (! std::equal (now.begin(), now.end(), sections.begin(), sections.end(), same))
        {
            sections = std::move (now);
            changed = true;
        }
    }

    if (! changed)
        return;

    repaint();

    if (onDragChanged != nullptr)
        onDragChanged();
}

void SectionsStrip::clearRange()
{
    if (range.isEmpty())
        return;

    range.clear();

    if (onDragChanged != nullptr)
        onDragChanged();
}

bool SectionsStrip::isSelectedAsShown (SectionID id) const
{
    return std::find (selectedShown.begin(), selectedShown.end(), id) != selectedShown.end();
}

//==============================================================================
juce::Rectangle<int> SectionsStrip::getBlockArea (const SongSection& section) const
{
    const auto& view = editor.getView();
    const auto left = view.beatToColumn (section.range.getStart());
    const auto right = view.beatToColumn (section.range.getEnd());
    return { left, 0, std::max (2, right - left), getHeight() };
}

std::optional<SongSection> SectionsStrip::getSectionAt (juce::Point<int> position) const
{
    for (const auto& section : getSongSections (context))
        if (const auto block = getBlockArea (section); position.x >= block.getX() && position.x < block.getRight())
            return section;

    return std::nullopt;
}

bool SectionsStrip::isOnRightEdge (const SongSection& section, juce::Point<int> position) const
{
    const auto block = getBlockArea (section);
    const auto width = std::min (edgeWidth, block.getWidth() / 4); // narrow sections keep most of their width for moving
    return position.x >= block.getRight() - width && position.x < block.getRight();
}

BeatPosition SectionsStrip::findNearestBoundary (const SongSection& section, double x) const
{
    const auto& view = editor.getView();
    auto nearest = section.range.getStart();

    for (const auto boundary : getSectionBoundaries (context))
        if (std::abs (view.beatToX (boundary) - x) < std::abs (view.beatToX (nearest) - x))
            nearest = boundary;

    return nearest;
}

//==============================================================================
void SectionsStrip::paint (juce::Graphics& g)
{
    // Part of the time bar, as the ruler under it is.
    const auto& p = getPalette (*this);
    g.fillAll (p.surfaceRaised);

    if (sections.empty())
        return; // the hint bar says what to do here

    const auto clip = g.getClipBounds();

    // Each section a light block in its color, with its name: no lines (the owner, 2026-11-06), the gap between blocks marks
    // where one ends.
    for (const auto& section : sections)
    {
        const auto block = getBlockArea (section);

        if (! block.intersects (clip))
            continue;

        const auto selected = isSelectedAsShown (section.id);
        const auto body = block.toFloat().reduced (0.5f, 1.5f);

        g.setColour (getTrackHue (section.colour, *this).withAlpha (selected ? 0.6f : 0.3f));
        g.fillRoundedRectangle (body, SectionTint::corner);

        if (selected)
        {
            g.setColour (p.text);
            g.drawRoundedRectangle (body, SectionTint::corner, 1.0f);
        }

        if (! (nameLabel.isVisible() && renaming == section.id))
        {
            g.setColour (p.text);
            g.setFont (juce::FontOptions (TextSize::small, juce::Font::bold));
            g.drawText (section.name, block.withTrimmedLeft (Space::xs + 2).withTrimmedRight (Space::xs), juce::Justification::centredLeft,
                        true);
        }
    }

    // While dragging: where the section would go, or where its end would be.
    if (const auto target = getDragTarget())
    {
        const auto x = editor.getView().beatToColumn (*target);
        const auto* dragged = getDrag();

        const auto section =
            std::find_if (sections.begin(), sections.end(), [dragged] (const SongSection& s) { return s.id == dragged->section; });

        if (section != sections.end() && dynamic_cast<const ResizeSection*> (dragged) != nullptr)
        {
            const auto end = getBlockArea (*section).getRight();
            g.setColour (p.accent.withAlpha (0.25f));
            g.fillRect (std::min (x, end), 0, std::abs (x - end), getHeight());
        }

        g.setColour (p.accent);
        g.fillRect (x - 1, 0, 3, getHeight());
    }
}

//==============================================================================
void SectionsStrip::mouseMove (const juce::MouseEvent& e)
{
    // The hint bar shows the section's tip, and what the mouse does here.
    if (const auto section = getSectionAt (e.getPosition()))
    {
        const auto onEdge = isOnRightEdge (*section, e.getPosition());
        setMouseCursor (onEdge ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::DraggingHandCursor);
        const auto& hint = onEdge ? edgeHint : moveHint;
        setDescription (section->tip.isNotEmpty() ? juce::String (words::tipAndHint (section->name, section->tip, hint)) : hint);
        return;
    }

    setMouseCursor (juce::MouseCursor::NormalCursor);
    setDescription (emptyHint);
}

void SectionsStrip::mouseExit (const juce::MouseEvent&)
{
    setDescription (emptyHint);
}

void SectionsStrip::mouseDown (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { readOwnEdit(); } }; // what its edit or selection changed, shown at once
    const SongSelection::ByPointer byPointer (selection);

    nameLabel.hideEditor (false); // keeps a name being typed
    gesture = nullptr;
    const auto section = getSectionAt (e.getPosition());

    if (e.mods.isPopupMenu())
    {
        if (section.has_value() && ! selection.isSelected (section->id))
            selection.selectOnly (section->id);

        getMenu (section, editor.getView().xToBeat (e.position.x)).showMenuAsync (juce::PopupMenu::Options());
        return;
    }

    if (! section.has_value())
    {
        if (! selection.getSections().empty())
            selection.clear();

        return;
    }

    // A plain click selects the section at once, so a drag takes it; Ctrl waits to see whether it is a
    // click (adding it to the selection) or a drag (copying it).
    auto selectionAtPress = SelectionAtPress::take (context);
    clearRange();

    if (! e.mods.isCommandDown())
        selection.selectOnly (section->id);

    gesture = std::make_unique<TimelineGesture>();
    gesture->selectionAtPress = std::move (selectionAtPress);
    pressed = section->id;

    if (isOnRightEdge (*section, e.getPosition()))
        gesture->propose (std::make_unique<ResizeSection> (*this, section->id));
    else
        gesture->propose (std::make_unique<MoveSection> (*this, section->id));

    beginDragAutoRepeat (TimelineEditor::autoRepeatInterval); // the time line goes on scrolling while the mouse rests past an edge
}

const SectionsStrip::SectionDrag* SectionsStrip::getDrag() const
{
    return gesture != nullptr && ! gesture->isPending() ? dynamic_cast<const SectionDrag*> (gesture->getDrag()) : nullptr;
}

void SectionsStrip::mouseDrag (const juce::MouseEvent& e)
{
    const SongSelection::ByPointer byPointer (selection);

    if (gesture == nullptr || ! gesture->startIfFarEnough (e))
        return;

    // Past an edge of what shows of it (its window, a pixel narrower), the time line scrolls along.
    if (const auto directions = gesture->getAutoScrollDirections())
        editor.autoScroll (e, getShownTimeline (*this).toNearestInt(), *directions,
                           [this] (const juce::MouseEvent* again)
                           {
                               const SongSelection::ByPointer byPointerAgain (selection);

                               if (again != nullptr && gesture != nullptr)
                                   moveDrag (*again);

                               return gesture != nullptr && gesture->getAutoScrollDirections().has_value();
                           });

    moveDrag (e);
}

void SectionsStrip::moveDrag (const juce::MouseEvent& e)
{
    gesture->move (e);
    editor.setDragReadout (gesture->describe());
}

bool SectionsStrip::cancelDrag()
{
    if (gesture == nullptr)
        return false;

    const auto cancelled = std::move (gesture);
    cancelled->cancel (context); // what was selected as the mouse went down
    editor.setDragReadout ({});
    dragChanged();
    readOwnEdit();
    return true;
}

void SectionsStrip::mouseUp (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { readOwnEdit(); } }; // what its edit or selection changed, shown at once
    const SongSelection::ByPointer byPointer (selection);

    if (gesture == nullptr)
        return;

    const auto finished = std::move (gesture);
    editor.setDragReadout ({});
    dragChanged();

    if (! finished->isPending())
    {
        finished->finish (e);
        return;
    }

    // A Ctrl-click adds the section to the selection, or takes it out.
    if (getSongSection (context, pressed).has_value() && e.mods.isCommandDown())
    {
        if (selection.isSelected (pressed))
            selection.remove (pressed);
        else
            selection.add (pressed);
    }
}

void SectionsStrip::mouseDoubleClick (const juce::MouseEvent& e)
{
    const SongSelection::ByPointer byPointer (selection);

    if (const auto section = getSectionAt (e.getPosition()))
    {
        startRenaming (section->id);
        return;
    }

    addSectionAt (editor.getView().xToBeat (e.position.x));
}

//==============================================================================
void SectionsStrip::addSectionAt (BeatPosition beat)
{
    if (phazite::addSectionAt (context, beat).isValid())
        clearRange();

    readOwnEdit();
}

juce::PopupMenu SectionsStrip::getMenuAt (BeatPosition where)
{
    // As a right-click on the section there would.
    std::optional<SongSection> section;

    for (const auto& each : getSongSections (context))
        if (each.range.contains (where))
            section = each;

    if (section.has_value() && ! selection.isSelected (section->id))
        selection.selectOnly (section->id);

    return getMenu (section, where);
}

void SectionsStrip::showMenuAt (BeatPosition where)
{
    getMenuAt (where).showMenuAsync (juce::PopupMenu::Options());
}

void SectionsStrip::startRenaming (SectionID id)
{
    const auto section = getSongSection (context, id);

    if (! section.has_value())
        return;

    nameLabel.hideEditor (false);
    renaming = id;

    nameLabel.setText (section->name, juce::dontSendNotification);
    placeNameField (*section);
    nameLabel.setVisible (true);
    nameLabel.showEditor();
    repaint();
}

void SectionsStrip::viewChanged()
{
    if (! nameLabel.isVisible())
        return;

    // At each frame the song scrolls: of the sections as it keeps them.
    const auto section = std::find_if (sections.begin(), sections.end(), [this] (const SongSection& s) { return s.id == renaming; });

    if (section != sections.end())
        placeNameField (*section);
}

void SectionsStrip::placeNameField (const SongSection& section)
{
    const auto block = getBlockArea (section);
    nameLabel.setBounds (block.withWidth (std::max (120, block.getWidth())));
}

void SectionsStrip::renamed()
{
    renameSection (context, renaming, nameLabel.getText().trim());
    renaming = {};
    readOwnEdit();
}

juce::PopupMenu SectionsStrip::getMenu (const std::optional<SongSection>& section, BeatPosition where)
{
    auto& bridge = editor.getCommands();
    const juce::Component::SafePointer<SectionsStrip> safeThis (this);
    juce::PopupMenu menu;

    if (section.has_value())
    {
        const auto id = section->id;

        menu.addItem (words::menu::rename,
                      [safeThis, id]
                      {
                          if (safeThis != nullptr)
                              safeThis->startRenaming (id);
                      });

        menu.addItem (words::menu::color,
                      [safeThis, id]
                      {
                          if (safeThis == nullptr)
                              return;

                          if (const auto shown = getSongSection (safeThis->context, id))
                              showColourMenu (*safeThis, shown->colour,
                                              [safeThis, id] (TrackColourKey colour)
                                              {
                                                  if (safeThis != nullptr)
                                                  {
                                                      setSectionColour (safeThis->context, id, colour);
                                                      safeThis->readOwnEdit();
                                                  }
                                              });
                      });

        menu.addSeparator();
        addCommandItem (menu, bridge, "section.loop");
        menu.addSeparator();
        addCommandItems (menu, bridge, { "edit.duplicate", "edit.duplicateAsAlias", "edit.delete" });
        menu.addSeparator();
    }

    menu.addItem (words::menu::addSection,
                  [safeThis, where]
                  {
                      if (safeThis != nullptr)
                          safeThis->addSectionAt (where);
                  });

    // A chord there: a song's first shows the chord lane. A tempo change there, on the grid, at the tempo there, which shows the
    // tempo lane. And a time signature from the bar there on, which the rulers' flags show.
    menu.addSubMenu (words::menu::addChord, getAddChordMenu (context, where));
    auto& ctx = context;
    const auto tempoBeat = BeatPosition::max (BeatPosition(), editor.snap (where, {}));
    menu.addItem (::phazite::text::ui::playlist::tempoLane::menu::addTempoChange, context.hasProject(), false,
                  [&ctx, tempoBeat] { addTempoChange (ctx, tempoBeat); });
    editor.addTimeSignatureItem (menu, where);

    // Each outline lays out the whole song; it replaces the sections there are.
    juce::PopupMenu outlines;

    for (const auto& outline : getBuiltInOutlines())
        addCommandItem (outlines, bridge, getOutlineCommandID (outline.id));

    menu.addSubMenu (words::menu::outline, outlines);
    addCommandItem (menu, bridge, "section.genreGuide"); // how a genre's songs are usually built

    // Where playback loops: the whole song, unless something else is looped on purpose; and whether Record punches into it.
    menu.addSeparator();
    addCommandItems (menu, bridge, { "transport.loop", "transport.loopSong", "transport.loopSelection", "transport.punch" });
    return menu;
}

std::optional<BeatPosition> SectionsStrip::getDragTarget() const
{
    if (const auto* dragged = getDrag())
        return dragged->target;

    return std::nullopt;
}

void SectionsStrip::dragChanged()
{
    repaint();

    if (onDragChanged != nullptr)
        onDragChanged();
}
} // namespace phazite::ui
