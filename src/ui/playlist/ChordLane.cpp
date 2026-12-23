// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChordLane.h"
#include "model/arrangement/TimelineModel.h"
#include "model/project/ProjectContext.h"
#include "text/Text.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <juce_audio_basics/juce_audio_basics.h> // MidiMessage::getMidiNoteName()

#include <PhaziteText/ui-playlist.h>
#include <algorithm>
#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::chordLane;
namespace readouts = ::phazite::text::ui::playlist::playlistDrags::readouts;

namespace
{
    const juce::String laneHint (words::laneHint); // made once, not at each move of the mouse

    bool isNear (BeatPosition a, BeatPosition b)
    {
        return std::abs ((a - b).inBeats()) < 1.0e-4;
    }

    bool isSameChord (const Numeral& a, const Numeral& b)
    {
        return a.degree == b.degree && a.accidental == b.accidental && a.type == b.type;
    }

    juce::String describeChoice (const Numeral& numeral, const Key& key)
    {
        return words::menu::choice (getChordNameIn (numeral, key), describeNumeral (numeral));
    }

    // The chords a key offers, the scale's first and then a submenu of the others; choosing one calls back.
    void addChordChoices (juce::PopupMenu& menu, const std::vector<Numeral>& choices, const Key& key, const std::optional<Numeral>& current,
                          const std::function<void (Numeral)>& choose)
    {
        juce::PopupMenu outside;

        for (size_t i = 0; i < choices.size(); ++i)
        {
            auto numeral = choices[i];

            if (current.has_value())
                numeral.inversion = 0;

            const auto ticked = current.has_value() && isSameChord (*current, numeral);
            (i < 7 ? menu : outside).addItem (describeChoice (numeral, key), true, ticked, [choose, numeral] { choose (numeral); });
        }

        menu.addSubMenu (words::menu::outsideKey, outside);
    }

    // Where a chord added at a place goes: the bar there, cut where the chords before and after it end and start.
    BeatRange getNewChordRange (const ProjectContext& context, BeatPosition where)
    {
        const auto bar = getBarAt (context, where);
        auto start = getBarStart (context, bar), end = getBarStart (context, bar + 1);

        for (const auto& chord : getLaneChords (context))
        {
            if (chord.range.getEnd() <= where)
                start = std::max (start, chord.range.getEnd());
            else if (chord.range.getStart() > where)
                end = std::min (end, chord.range.getStart());
        }

        return end > start ? BeatRange (start, end) : BeatRange (where, BeatDuration::fromBeats (1.0));
    }

    void addNewChordChoices (juce::PopupMenu& menu, ProjectContext& context, BeatPosition where)
    {
        auto& ctx = context;
        const auto range = getNewChordRange (context, where);
        const auto key = getLaneKeyAt (context, range.getStart());

        menu.addSectionHeader (words::menu::addInBar (getBarAt (context, where) + 1, describeKey (key)));
        addChordChoices (menu, getChordChoices (context, range.getStart()), key, std::nullopt,
                         [&ctx, range] (Numeral numeral) { addLaneChord (ctx, range, numeral); });
    }
} // namespace

//==============================================================================
// What a chord's drags share: the chord, by where it starts and ends, and where what the drag holds of it would go. The song
// takes it as the mouse goes up, in a step of its own, which the lane shows in that frame, before the song's changes are told.
struct ChordLane::ChordDrag : public TimelineDrag
{
    ChordDrag (ChordLane& l, const LaneChord& dragged)
        : lane (l),
          chord (dragged.range)
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        target = findTarget (e);
        lane.repaint();
        return true;
    }

    void finish (const juce::MouseEvent& e) override
    {
        if (target.has_value())
            put (*target, e.mods);

        lane.chordsChanged();
    }

    std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
    {
        return TimelineEditor::ScrollDirections::sideways;
    }

    virtual BeatPosition findTarget (const juce::MouseEvent&) const = 0;
    virtual void put (BeatPosition, const juce::ModifierKeys&) = 0;
    virtual BeatRange getRangeAt (BeatPosition) const = 0; // where the chord, or its copy, would be
    virtual bool leavesChord() const { return false; }     // a copy goes there, and the chord stays

    ChordLane& lane;
    const BeatRange chord;
    std::optional<BeatPosition> target;
};

// Its right edge, on the grid unless Alt is held, no nearer its start than a quarter beat.
struct ChordLane::StretchChord : public ChordDrag
{
    using ChordDrag::ChordDrag;

    BeatPosition findTarget (const juce::MouseEvent& e) const override
    {
        const auto& timelineEditor = lane.editor;
        return std::max (chord.getStart() + BeatDuration::fromBeats (0.25),
                         timelineEditor.snap (timelineEditor.getView().xToBeat (e.position.x), e.mods));
    }

    void put (BeatPosition end, const juce::ModifierKeys&) override { setLaneChordEnd (lane.context, chord.getStart(), end); }
    BeatRange getRangeAt (BeatPosition end) const override { return { chord.getStart(), end }; }

    juce::String describe() const override
    {
        return target.has_value() ? juce::String (readouts::trimmedEnd (lane.editor.describePlace (*target),
                                                                        lane.editor.describeLength (chord.getStart(), *target)))
                                  : juce::String();
    }
};

// The chord, by the grid's steps from where it was unless Alt is held, as a clip goes (TimelineEditor::snapMove()), and not
// before the song's start; with Ctrl as the mouse goes up, a copy of it.
struct ChordLane::MoveChord : public ChordDrag
{
    using ChordDrag::ChordDrag;

    bool move (const juce::MouseEvent& e) override
    {
        copies = e.mods.isCommandDown(); // as it shows now; the mouse going up says which
        return ChordDrag::move (e);
    }

    BeatPosition findTarget (const juce::MouseEvent& e) const override
    {
        const auto moved = lane.editor.getView().xToBeat (e.position.x) - lane.gesture->startBeat;
        return std::max (BeatPosition(), chord.getStart() + lane.editor.snapMove (chord.getStart(), moved, e.mods));
    }

    void put (BeatPosition start, const juce::ModifierKeys& mods) override
    {
        if (mods.isCommandDown())
            copyLaneChord (lane.context, chord.getStart(), start);
        else
            moveLaneChord (lane.context, chord.getStart(), start);
    }

    BeatRange getRangeAt (BeatPosition start) const override { return { start, chord.getLength() }; }
    bool leavesChord() const override { return copies; }

    juce::String describe() const override
    {
        return target.has_value() ? juce::String (readouts::trimmedStart (lane.editor.describeSpan (*target, *target + chord.getLength())))
                                  : juce::String();
    }

    bool copies = false;
};

//==============================================================================
ChordLane::ChordLane (TimelineEditor& e)
    : editor (e),
      context (e.getContext())
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::title);
    setDescription (laneHint);
}

void ChordLane::showProject()
{
    gesture = nullptr;
    hovered.reset();
    chordsChanged();
}

void ChordLane::chordsChanged()
{
    chords = getLaneChords (context);
    keyChanges = getLaneKeyChanges (context);

    const juce::Font nameFont { juce::FontOptions (TextSize::small, juce::Font::bold) };
    const juce::Font numeralFont { juce::FontOptions (TextSize::small) };
    chordTexts.clear();
    chordTexts.reserve (chords.size());

    for (const auto& chord : chords)
        chordTexts.push_back ({ KeptText (nameFont, chord.name), KeptText (numeralFont, describeNumeral (chord.numeral)) });

    widestName = widestNumeral = 0;

    for (auto& texts : chordTexts)
    {
        widestName = std::max (widestName, (int) std::ceil (texts.name.getWidth()));
        widestNumeral = std::max (widestNumeral, (int) std::ceil (texts.numeral.getWidth()));
    }

    repaint();
}

//==============================================================================
juce::Rectangle<int> ChordLane::getBlockArea (BeatRange range) const
{
    const auto& view = editor.getView();
    const auto left = view.beatToColumn (range.getStart());
    const auto right = view.beatToColumn (range.getEnd());
    return { left, 0, std::max (2, right - left), getHeight() };
}

std::optional<LaneChord> ChordLane::getChordAt (juce::Point<int> position) const
{
    for (const auto& chord : getLaneChords (context))
        if (const auto block = getBlockArea (chord.range); position.x >= block.getX() && position.x < block.getRight())
            return chord;

    return std::nullopt;
}

bool ChordLane::isOnRightEdge (const LaneChord& chord, juce::Point<int> position) const
{
    const auto block = getBlockArea (chord.range);
    const auto width = std::min (ChordTint::grabDistance, block.getWidth() / 3); // narrow chords keep most of their width for clicks
    return position.x >= block.getRight() - width && position.x < block.getRight();
}

const ChordLane::ChordDrag* ChordLane::getDrag() const
{
    return gesture != nullptr && ! gesture->isPending() ? dynamic_cast<const ChordDrag*> (gesture->getDrag()) : nullptr;
}

std::optional<BeatPosition> ChordLane::getDragTarget() const
{
    if (const auto* drag = getDrag())
        return drag->target;

    return std::nullopt;
}

//==============================================================================
void ChordLane::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);
    g.setColour (p.border);
    g.fillRect (getLocalBounds().removeFromBottom (1));

    // The chords and the key's changes as it read them last (chordsChanged()). While one is dragged, and is there still, it shows
    // where it would be, and of the others what it would leave, as the song cuts them once it goes there.
    jassert (chordTexts.size() == chords.size());
    const auto* drag = getDrag();
    const auto isDragged = [drag] (const LaneChord& chord) { return isNear (drag->chord.getStart(), chord.range.getStart()); };
    std::optional<BeatRange> there;

    if (drag != nullptr && drag->target.has_value() && std::any_of (chords.begin(), chords.end(), isDragged))
        there = drag->getRangeAt (*drag->target);

    for (size_t i = 0; i < chords.size() && i < chordTexts.size(); ++i)
    {
        const auto& range = chords[i].range;
        const auto isHovered = hovered.has_value() && isNear (*hovered, range.getStart());

        if (! there.has_value())
        {
            paintChord (g, i, range, isHovered);
            continue;
        }

        if (isDragged (chords[i]))
        {
            paintChord (g, i, *there, true);

            if (! drag->leavesChord())
                continue;
        }

        const auto paintPiece = [&] (BeatPosition from, BeatPosition to)
        {
            if (from < to && ! isNear (from, to))
                paintChord (g, i, { from, to }, isHovered);
        };

        // Not through std::min and std::max, which CI's compiler gets wrong for some beats (known bug 214), these among them.
        if (range.getEnd() <= there->getStart() || range.getStart() >= there->getEnd())
        {
            paintPiece (range.getStart(), range.getEnd());
            continue;
        }

        paintPiece (range.getStart(), there->getStart());
        paintPiece (there->getEnd(), range.getEnd());
    }

    // Where the key changes, after the song's start.
    for (size_t i = 1; i < keyChanges.size(); ++i)
    {
        const auto x = editor.getView().beatToColumn (keyChanges[i].start);
        g.setColour (p.warning.withAlpha (ChordTint::keyChange));
        g.fillRect (x - 1, 0, 2, getHeight());
    }

    // While one is dragged: where it, or its edge, would go.
    if (const auto target = getDragTarget())
    {
        g.setColour (p.accent);
        g.fillRect (editor.getView().beatToColumn (*target) - 1, 0, 3, getHeight());
    }
}

void ChordLane::paintChord (juce::Graphics& g, size_t index, BeatRange range, bool isHovered)
{
    const auto block = getBlockArea (range);

    if (! block.intersects (g.getClipBounds()))
        return;

    const auto& p = getPalette (*this);
    auto& texts = chordTexts[index];
    const auto body = block.toFloat().reduced (0.5f, 2.0f);
    g.setColour (p.accent.withAlpha (isHovered ? ChordTint::hoveredBlock : ChordTint::block));
    g.fillRoundedRectangle (body, cornerRadius);
    g.setColour (p.accent.withAlpha (ChordTint::edge));
    g.fillRect (body.withWidth (2.0f));

    // The chord's name, then its numeral, never cut: zoomed out, a row of names cut to dots says nothing, and the block alone
    // still says where a chord is (the hint bar names the one under the pointer). Each where the block would hold the lane's
    // longest, so that of chords as long as one another all show their names or none does: those whose names happen to be
    // short, shown alone, would read as the song's only chords.
    // By the chord's own length, not its block's, which the screen's pixels round one wider than the next's.
    auto text = block.withTrimmedLeft (Space::xs + 2).withTrimmedRight (Space::xs);
    const auto length = range.getLength().inBeats() * editor.getView().pixelsPerBeat;
    const auto room = (int) std::floor (length) - (block.getWidth() - text.getWidth());

    if (room < widestName)
        return;

    g.setColour (p.text);
    texts.name.draw (g, text, juce::Justification::centredLeft, false);

    if (room >= widestName + Space::xs + widestNumeral)
    {
        text.removeFromLeft (juce::roundToInt (texts.name.getWidth()) + Space::xs);
        g.setColour (p.textMuted);
        texts.numeral.draw (g, text, juce::Justification::centredLeft, false);
    }
}

//==============================================================================
void ChordLane::mouseMove (const juce::MouseEvent& e)
{
    const auto chord = getChordAt (e.getPosition());
    const auto start = chord.has_value() ? std::optional<BeatPosition> (chord->range.getStart()) : std::nullopt;

    if (start != hovered)
    {
        hovered = start;
        repaint();
    }

    if (! chord.has_value())
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        setDescription (laneHint);
        return;
    }

    const auto onEdge = isOnRightEdge (*chord, e.getPosition());
    setMouseCursor (onEdge ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::DraggingHandCursor);

    const auto numeral = describeNumeral (chord->numeral);
    const auto key = describeKey (chord->key);
    setDescription (onEdge ? juce::String (words::onEdge (chord->name, numeral, key))
                           : juce::String (words::onChord (chord->name, numeral, key)));
}

void ChordLane::mouseExit (const juce::MouseEvent&)
{
    hovered.reset();
    setDescription (laneHint);
    repaint();
}

void ChordLane::mouseDown (const juce::MouseEvent& e)
{
    gesture = nullptr;

    if (! context.hasProject())
        return;

    if (e.mods.isPopupMenu())
    {
        getMenuAt (e.getPosition()).showMenuAsync (juce::PopupMenu::Options());
        return;
    }

    // A chord drags, or its right edge; a click shows the menu of what is there.
    gesture = std::make_unique<TimelineGesture>();
    gesture->startPosition = e.getPosition();
    gesture->startBeat = editor.getView().xToBeat (e.position.x);

    if (const auto chord = getChordAt (e.getPosition()))
    {
        if (isOnRightEdge (*chord, e.getPosition()))
            gesture->propose (std::make_unique<StretchChord> (*this, *chord));
        else
            gesture->propose (std::make_unique<MoveChord> (*this, *chord));
    }

    beginDragAutoRepeat (TimelineEditor::autoRepeatInterval); // the time line goes on scrolling while the mouse rests past an edge
}

void ChordLane::mouseDrag (const juce::MouseEvent& e)
{
    if (gesture == nullptr || ! gesture->startIfFarEnough (e))
        return;

    if (const auto directions = gesture->getAutoScrollDirections())
        editor.autoScroll (e, getShownTimeline (*this).toNearestInt(), *directions,
                           [this] (const juce::MouseEvent* again)
                           {
                               if (again != nullptr && gesture != nullptr)
                                   moveDrag (*again);

                               return gesture != nullptr && gesture->getAutoScrollDirections().has_value();
                           });

    moveDrag (e);
}

void ChordLane::moveDrag (const juce::MouseEvent& e)
{
    gesture->move (e);
    editor.setDragReadout (gesture->describe());
}

void ChordLane::mouseUp (const juce::MouseEvent& e)
{
    if (gesture == nullptr)
        return;

    const auto finished = std::move (gesture);
    const auto dragged = ! finished->isPending() && finished->getDrag() != nullptr;
    editor.setDragReadout ({});
    repaint();

    if (dragged)
    {
        finished->finish (e);
        mouseMove (e); // the chord under the pointer now
        return;
    }

    // A click: the menu of what is there.
    if (e.getDistanceFromDragStart() < TimelineGesture::dragThreshold)
        getMenuAt (e.getMouseDownPosition()).showMenuAsync (juce::PopupMenu::Options());
}

bool ChordLane::cancelDrag()
{
    if (gesture == nullptr)
        return false;

    gesture = nullptr;
    editor.setDragReadout ({});
    repaint();
    return true;
}

//==============================================================================
juce::PopupMenu ChordLane::getMenuAt (juce::Point<int> position)
{
    juce::PopupMenu menu;

    if (! context.hasProject())
        return menu;

    const auto where = editor.getView().xToBeat ((double) position.x);
    const auto chord = getChordAt (position);
    const auto keyFrom = chord.has_value() ? chord->range.getStart() : getBarStart (context, getBarAt (context, where));

    if (chord.has_value())
        addChordMenu (menu, *chord);
    else
        addNewChordChoices (menu, context, where);

    // The key from here on, and the rest of what the lane offers.
    menu.addSeparator();
    auto& ctx = context;
    const auto key = getLaneKeyAt (context, keyFrom);
    menu.addSubMenu (words::menu::changeKey, getKeyChoiceMenu (key, [&ctx, keyFrom] (Key chosen) { setLaneKey (ctx, keyFrom, chosen); }));

    for (const auto& change : getLaneKeyChanges (context))
        if (change.start > BeatPosition() && isNear (change.start, keyFrom))
            menu.addItem (words::menu::deleteKeyChange, [&ctx, keyFrom] { removeLaneKeyChange (ctx, keyFrom); });

    menu.addSeparator();
    addCommandItem (menu, editor.getCommands(), "chords.progressions");
    return menu;
}

void ChordLane::addChordMenu (juce::PopupMenu& menu, const LaneChord& chord)
{
    auto& ctx = context;
    const auto start = chord.range.getStart();
    const auto change = [&ctx, start] (Numeral numeral) { changeLaneChord (ctx, start, numeral); };

    menu.addSectionHeader (words::menu::chordHeader (chord.name, describeNumeral (chord.numeral), describeKey (chord.key)));
    addChordChoices (menu, getChordChoices (context, start), chord.key, chord.numeral, change);

    // Its kind and inversion, on the same root.
    juce::PopupMenu kinds, inversions;

    for (const auto& shape : getChordShapes())
    {
        auto numeral = chord.numeral;
        numeral.type = shape.type;
        numeral.inversion = 0;
        kinds.addItem (getChordNameIn (numeral, chord.key), true, chord.numeral.type == shape.type,
                       [change, numeral] { change (numeral); });
    }

    constexpr text::Text inversionNames[] = { words::inversions::root, words::inversions::first, words::inversions::second,
                                              words::inversions::third };
    const auto notes = std::min ((int) getChordIntervals (chord.numeral.type).size(), 4);

    for (int i = 0; i < notes; ++i)
    {
        auto numeral = chord.numeral;
        numeral.inversion = i;
        inversions.addItem (words::menu::inversionItem (inversionNames[i], getChordNameIn (numeral, chord.key)), true,
                            chord.numeral.inversion == i, [change, numeral] { change (numeral); });
    }

    menu.addSubMenu (words::menu::kind, kinds);
    menu.addSubMenu (words::menu::inversionMenu, inversions, notes > 1);
    menu.addSeparator();
    menu.addItem (words::menu::deleteChord, [&ctx, start] { deleteLaneChord (ctx, start); });
}

//==============================================================================
ChordLaneHeader::ChordLaneHeader (TimelineEditor& e)
    : editor (e),
      context (e.getContext()),
      nameLabel ({}, words::title)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::header::title);
    nameLabel.setFont (juce::FontOptions (TextSize::small, juce::Font::bold));
    addAndMakeVisible (nameLabel);

    setButtonIntent (moreButton, ButtonIntent::open);
    moreButton.setTitle (words::header::menuTitle);
    moreButton.setTooltip (words::header::menuTip);
    moreButton.onClick = [this] { getMoreMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&moreButton)); };
    addAndMakeVisible (moreButton);

    update();
}

void ChordLaneHeader::update()
{
    moreButton.setEnabled (context.hasProject());
}

juce::PopupMenu ChordLaneHeader::getMoreMenu()
{
    juce::PopupMenu menu;
    addCommandItem (menu, editor.getCommands(), "chords.progressions");
    menu.addSeparator();
    auto& ctx = context;
    menu.addItem (words::header::deleteAll, hasLaneChords (context), false, [&ctx] { deleteAllLaneChords (ctx); });
    return menu;
}

void ChordLaneHeader::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);
    g.setColour (p.border);
    g.fillRect (getLocalBounds().removeFromBottom (1));
    g.fillRect (getLocalBounds().removeFromRight (1));
}

void ChordLaneHeader::resized()
{
    auto area = getLocalBounds().reduced (Space::s, 1);
    moreButton.setBounds (area.removeFromRight (area.getHeight() + Space::xs));
    area.removeFromRight (Space::xs);
    nameLabel.setBounds (area);
}

//==============================================================================
juce::PopupMenu getAddChordMenu (ProjectContext& context, BeatPosition where)
{
    juce::PopupMenu menu;

    if (context.hasProject())
        addNewChordChoices (menu, context, where);

    return menu;
}

juce::PopupMenu getKeyChoiceMenu (const Key& current, std::function<void (Key)> choose)
{
    juce::PopupMenu menu;

    for (int root = 0; root < 12; ++root)
    {
        juce::PopupMenu scales;

        for (const auto scale : getKeyScales())
        {
            const Key key { root, scale };
            scales.addItem (getScaleName (scale), true, key == current, [choose, key] { choose (key); });
        }

        menu.addSubMenu (juce::MidiMessage::getMidiNoteName (root, true, false, 0), scales, true, nullptr, current.root == root);
    }

    return menu;
}
} // namespace phazite::ui
