// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ListenerNotesLane.h"

#include "model/arrangement/TimelineModel.h"
#include "model/commands/CommandRegistry.h"
#include "model/project/ProjectContext.h"
#include "model/transport/TransportModel.h"
#include "model/versions/VersionsModel.h"
#include "player/transport/RecordingModel.h"
#include "text/Text.h"
#include "ui/components/ListenerNoteText.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/timeline/TimelineGesture.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-versions.h>
#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-playlist.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::listenerNotesLane;
namespace shared = ::phazite::text::ui::components;
namespace commandWords = ::phazite::text::ui::playlist::commands;
namespace versionWords = ::phazite::text::model::versions::commands::version;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    const juce::String laneHint (words::laneHint); // made once, not at each move of the mouse

    constexpr int mostLettersOnMark = 80, mostLettersInMenu = 60, mostLettersInTip = 300;
    constexpr size_t mostNotesInTip = 8;

    juce::String describe (const ListenerNote& note, int mostLetters)
    {
        return words::placeAndWords (describeListenerNote (note), getWordsOnOneLine (note, mostLetters));
    }

    // A place in the song in bars, from 1, as the page counts it on which a listener hears the song: the part of a bar by how
    // long that bar is, in time, wherever a time signature after it cuts it short and whatever its tempo does. And the beat there.
    double getBarPlace (const ProjectContext& context, BeatPosition beat)
    {
        const auto bars = getBars (context);
        const auto bar = bars.getBarAt (beat);
        const auto start = getSecondsAt (context, bars.getBarStart (bar)), end = getSecondsAt (context, bars.getBarStart (bar + 1));
        return bar + 1 + (getSecondsAt (context, beat) - start) / (end - start);
    }

    BeatPosition getBeatAtPlace (const ProjectContext& context, const Bars& bars, double place)
    {
        const auto bar = std::max (1, (int) std::floor (place));
        const auto line = bars.getBarStart (bar - 1);

        if (place <= bar)
            return line;

        const auto start = getSecondsAt (context, line), end = getSecondsAt (context, bars.getBarStart (bar));
        return getBeatAtSeconds (context, start + (place - bar) * (end - start));
    }

    // Whether the song is a version now: the one open in its place, or, with none open, the one it grew from with no change.
    bool isSongAt (const ProjectContext& context, const juce::String& version)
    {
        if (const auto open = getOpenVersion (context); open.isNotEmpty())
            return open == version;

        const auto base = getBaseVersion (context);
        return base.has_value() && base->id == version && ! mayHaveChangesSinceLastVersion (context);
    }
} // namespace

//==============================================================================
ListenerNotesLane::ListenerNotesLane (TimelineEditor& e)
    : editor (e),
      context (e.getContext())
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (shared::listenerNote::title);
    setDescription (laneHint);

    askToDelete = [this] (const ListenerNote&, std::function<void (bool)> callback)
    {
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                          .withTitle (words::ask::title)
                                          .withMessage (words::ask::message)
                                          .withButton (shared::buttons::deleteIt, 1)
                                          .withButton (shared::buttons::cancel, 0)
                                          .withAssociatedComponent (this),
                                      [answer = std::move (callback)] (int result) { answer (result == 1); });
    };
}

ListenerNotesLane::~ListenerNotesLane()
{
    if (notes != nullptr)
        notes->removeChangeListener (this);
}

void ListenerNotesLane::setNotes (ListenerNotes* now)
{
    if (notes != nullptr)
        notes->removeChangeListener (this);

    notes = now;
    asked = {};

    if (notes != nullptr)
        notes->addChangeListener (this);

    change();
}

void ListenerNotesLane::setShowsNotes (bool should)
{
    if (std::exchange (isShowing, should) != should)
        change();
}

const ListenerNote* ListenerNotesLane::getChosen() const
{
    const auto* chosen = notes != nullptr ? notes->getChosen() : nullptr;
    return chosen != nullptr ? &chosen->said : nullptr;
}

int ListenerNotesLane::getNumOpen() const
{
    return notes != nullptr ? notes->getNumOpen() : 0;
}

void ListenerNotesLane::changeListenerCallback (juce::ChangeBroadcaster*)
{
    change();

    if (! asked.has_value() || notes->isLooking())
        return;

    const auto look = *std::exchange (asked, {});

    if (onLooked != nullptr && look.project == context.getProjectNumber())
        onLooked (notes->getProblem(),
                  (int) std::ranges::count_if (notes->getAll(), [&look] (const ListenerNotes::Note& note)
                                               { return std::ranges::find (look.known, note.name) == look.known.end(); }));
}

void ListenerNotesLane::look()
{
    asked = { .project = context.getProjectNumber() };

    for (const auto& note : notes->getAll())
        asked->known.push_back (note.name);

    notes->look();
}

void ListenerNotesLane::change()
{
    read();

    if (onChange != nullptr)
        onChange();
}

void ListenerNotesLane::barsChanged()
{
    read();
}

void ListenerNotesLane::viewChanged()
{
    if (! juce::exactlyEqual (laidOutFor, editor.getView().pixelsPerBeat))
        layOut();

    repaint();
}

void ListenerNotesLane::versionsChanged()
{
    if (opening.has_value() && opening->project != context.getProjectNumber())
        opening.reset();

    if (! opening.has_value())
        return;

    if (! isSongAt (context, opening->version))
    {
        // The project waits for work of its own from before its versions tell of a read until just before they tell of its end.
        const auto wasBeingRead = std::exchange (opening->isBeingRead, context.isHoldingForWork());

        if (! wasBeingRead || opening->isBeingRead)
            return;

        opening.reset();

        if (const auto why = getReadingProblem (context); why.isNotEmpty() && onHeardVersionNotOpened != nullptr)
            onHeardVersionNotOpened (why);

        return;
    }

    // The playlist hears of the song that is open now, whose bars may be others, at the next turn of the message loop: after that.
    juce::MessageManager::callAsync (
        [safeThis = juce::Component::SafePointer<ListenerNotesLane> (this), note = std::exchange (opening, {})->note]
        {
            if (safeThis != nullptr)
                safeThis->goToHeard (note);
        });
}

//==============================================================================
void ListenerNotesLane::read()
{
    shown.clear();
    const auto* chosen = notes != nullptr ? notes->getChosen() : nullptr;

    if (opening.has_value() && (chosen == nullptr || chosen->name != opening->note))
        opening.reset(); // the version opens all the same, but nothing goes to that note any more

    if (notes != nullptr && isShowing)
    {
        const juce::Font font { juce::FontOptions (TextSize::small) };
        const auto bars = getBars (context);

        for (const auto& note : notes->getAll())
            if (! note.said.isDone || &note == chosen)
                shown.push_back ({ .name = note.name,
                                   .beat = getBeatAtPlace (context, bars, note.said.bar),
                                   .words = { font, getWordsOnOneLine (note.said, mostLettersOnMark) },
                                   .isDone = note.said.isDone,
                                   .isChosen = &note == chosen });
    }

    layOut();
    repaint();
}

void ListenerNotesLane::layOut()
{
    marks.clear();
    setHovered ({});
    laidOutFor = editor.getView().pixelsPerBeat;

    const auto getDistance = [this] (size_t from, size_t to) { return (shown[to].beat - shown[from].beat).inBeats() * laidOutFor; };
    const juce::Font bold { juce::FontOptions (TextSize::small, juce::Font::bold) };

    for (size_t note = 0; note < shown.size(); ++note)
    {
        if (! marks.empty() && getDistance (marks.back().first, note) < ListenerNoteTint::shortestBlock)
            ++marks.back().count;
        else
            marks.push_back ({ .first = note, .spoken = note, .number = { bold, {} } });
    }

    for (size_t index = 0; index < marks.size(); ++index)
    {
        auto& mark = marks[index];
        mark.isDone = true;

        for (size_t note = mark.first; note < mark.first + mark.count; ++note)
        {
            mark.isDone = mark.isDone && shown[note].isDone;
            mark.isChosen = mark.isChosen || shown[note].isChosen;

            if (shown[note].isChosen)
                mark.spoken = note;
        }

        // A column between it and the next, whichever pixels the two are rounded to.
        auto most = (int) ListenerNoteTint::longestBlock;

        if (index + 1 < marks.size())
            most = (int) std::min ((double) most, std::floor (getDistance (mark.first, marks[index + 1].first)) - 1.0);

        auto width = 2 + 2 * Space::xs; // its edge, and what is on either side of what it says

        if (mark.count > 1)
        {
            mark.number.setText (juce::String (mark.count));
            width += (int) std::ceil (mark.number.getWidth()) + Space::xs;
        }

        const auto spoken = (int) std::ceil (shown[mark.spoken].words.getWidth());
        mark.hasWords = most - width >= std::min (spoken, (int) ListenerNoteTint::shortestWords);

        if (mark.hasWords)
            width += spoken;

        mark.width = std::min (most, std::max (width, (int) ListenerNoteTint::shortestBlock));
    }
}

BeatPosition ListenerNotesLane::getBeat (const ListenerNote& note) const
{
    return getBeatAtPlace (context, getBars (context), note.bar);
}

//==============================================================================
juce::Rectangle<int> ListenerNotesLane::getMarkArea (int index) const
{
    if (! juce::isPositiveAndBelow (index, getNumMarks()))
        return {};

    const auto& mark = marks[(size_t) index];
    return { editor.getView().beatToColumn (shown[mark.first].beat), 0, mark.width, getHeight() };
}

juce::String ListenerNotesLane::getMarkText (int index) const
{
    if (! juce::isPositiveAndBelow (index, getNumMarks()))
        return {};

    const auto& mark = marks[(size_t) index];
    juce::StringArray parts { mark.number.getText() };

    if (mark.hasWords)
        parts.add (shown[mark.spoken].words.getText());

    parts.removeEmptyStrings();
    return parts.joinIntoString (" ");
}

std::vector<ListenerNotes::Name> ListenerNotesLane::getMarkNotes (int index) const
{
    std::vector<ListenerNotes::Name> names;

    if (juce::isPositiveAndBelow (index, getNumMarks()))
        for (size_t i = 0; i < marks[(size_t) index].count; ++i)
            names.push_back (shown[marks[(size_t) index].first + i].name);

    return names;
}

std::optional<size_t> ListenerNotesLane::findMark (juce::Point<int> position) const
{
    for (int index = 0; index < getNumMarks(); ++index)
        if (getMarkArea (index).contains (position))
            return (size_t) index;

    return std::nullopt;
}

void ListenerNotesLane::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto clip = g.getClipBounds();
    g.fillAll (p.surface);
    g.setColour (p.border);
    g.fillRect (getLocalBounds().removeFromBottom (1));

    for (int index = 0; index < getNumMarks(); ++index)
    {
        const auto area = getMarkArea (index);

        if (! area.intersects (clip))
            continue;

        auto& mark = marks[(size_t) index];
        const auto body = area.toFloat().reduced (0.0f, 2.0f);
        const auto colour = mark.isDone ? p.textMuted : p.warning;
        g.setColour (colour.withAlpha (mark.isChosen               ? ListenerNoteTint::chosenBlock
                                       : hovered == (size_t) index ? ListenerNoteTint::hoveredBlock
                                                                   : ListenerNoteTint::block));
        g.fillRoundedRectangle (body, cornerRadius);
        g.setColour (colour.withAlpha (ListenerNoteTint::edge));
        g.fillRect (body.withWidth (2.0f)); // where it is in the song

        auto texts = area.withTrimmedLeft (2 + Space::xs).withTrimmedRight (Space::xs);
        g.setColour (mark.isDone ? p.textMuted : p.text);

        if (mark.count > 1)
        {
            const auto width = (int) std::ceil (mark.number.getWidth());
            mark.number.draw (g, texts.removeFromLeft (width), juce::Justification::centredLeft, false);
            texts.removeFromLeft (Space::xs);
        }

        if (mark.hasWords)
            shown[mark.spoken].words.draw (g, texts, juce::Justification::centredLeft, true);
    }
}

//==============================================================================
void ListenerNotesLane::setHovered (std::optional<size_t> mark)
{
    if (std::exchange (hovered, mark) == mark)
        return;

    juce::StringArray said;

    if (mark.has_value())
        for (const auto& name : getMarkNotes ((int) *mark))
            if (const auto* note = notes->find (name))
                said.add (describe (note->said, mostLettersInTip));

    if (said.isEmpty())
    {
        setTooltip ({});
        setDescription (laneHint);
    }
    else
    {
        setDescription (words::markHint (said[0]));

        if (said.size() > (int) mostNotesInTip)
        {
            said.removeRange ((int) mostNotesInTip, said.size());
            said.add (juce::String::charToString (0x2026)); // "…"
        }

        setTooltip (said.joinIntoString ("\n"));
    }

    repaint();
}

void ListenerNotesLane::mouseMove (const juce::MouseEvent& e)
{
    setHovered (findMark (e.getPosition()));
}

void ListenerNotesLane::mouseExit (const juce::MouseEvent&)
{
    setHovered ({});
}

void ListenerNotesLane::mouseDown (const juce::MouseEvent& e)
{
    pressed.clear();

    if (e.mods.isPopupMenu())
        getMenuAt (e.getPosition()).showMenuAsync (juce::PopupMenu::Options());
    else if (const auto mark = findMark (e.getPosition()))
        pressed = getMarkNotes ((int) *mark);
}

void ListenerNotesLane::mouseUp (const juce::MouseEvent& e)
{
    if (const auto clicked = std::exchange (pressed, {}); ! clicked.empty() && ! TimelineGesture::isPastDragThreshold (e))
        click (clicked);
}

bool ListenerNotesLane::cancelPress()
{
    return ! std::exchange (pressed, {}).empty();
}

void ListenerNotesLane::click (const std::vector<ListenerNotes::Name>& names)
{
    const auto* chosen = notes->getChosen();
    auto next = chosen != nullptr ? std::ranges::find (names, chosen->name) : names.end();

    // Back to a note that has the mark to itself, which plays its place again; and on from one that shares it, wherever the
    // playhead is: while the song plays, it has always moved on.
    if (next == names.end())
        goTo (names.front());
    else if (names.size() == 1 && ! isPlayheadAt (chosen->said) && ! isRecording (context))
        goTo (*next);
    else if (++next != names.end())
        goTo (*next);
    else
        close();
}

juce::PopupMenu ListenerNotesLane::getMenuAt (juce::Point<int> position)
{
    juce::PopupMenu menu;

    if (const auto mark = findMark (position))
    {
        const auto names = getMarkNotes ((int) *mark);

        if (names.size() == 1)
        {
            notes->choose (names.front());
            change();
            addCommandItems (menu, editor.getCommands(),
                             { "project.listenerNoteDone", "project.openListenerNoteVersion", "project.deleteListenerNote" });
        }
        else
            for (const auto& name : names)
                if (const auto* note = notes->find (name))
                    menu.addItem (describe (note->said, mostLettersInMenu), true, note == notes->getChosen(),
                                  [safeThis = juce::Component::SafePointer<ListenerNotesLane> (this), name]
                                  {
                                      if (safeThis != nullptr)
                                          safeThis->goTo (name);
                                  });

        menu.addSeparator();
    }

    addMenuForAll (menu);
    return menu;
}

void ListenerNotesLane::addMenuForAll (juce::PopupMenu& menu) const
{
    auto& commands = editor.getCommands();
    addCommandItems (menu, commands, { "project.lookForListenerNotes", "project.allListenerNotesDone", "project.sharedSongs" });
    menu.addSeparator();
    addCommandItem (menu, commands, "view.listenerNotes");
}

//==============================================================================
bool ListenerNotesLane::isPlayheadAt (const ListenerNote& note) const
{
    return std::abs ((editor.getPlayheadBeat() - getBeat (note)).inBeats()) < 1.0e-3;
}

void ListenerNotesLane::goTo (const ListenerNotes::Name& name)
{
    const auto* note = notes != nullptr ? notes->find (name) : nullptr;

    if (note == nullptr)
        return;

    notes->choose (name);

    if (! isRecording (context))
        editor.movePlayheadTo (getBeat (note->said));

    change();
    juce::AccessibilityHandler::postAnnouncement (describe (note->said, mostLettersInTip),
                                                  juce::AccessibilityHandler::AnnouncementPriority::medium);
}

const ListenerNotes::Note* ListenerNotesLane::findNext (bool forward) const
{
    if (notes == nullptr || ! context.hasProject())
        return nullptr;

    constexpr double pressedAgain = 1.0; // seconds, as for the way back to a section (model/transport/Playhead.cpp)
    const auto playhead = editor.getPlayheadBeat();
    auto bar = getBarPlace (context, playhead);

    // From the chosen one still, where the song has just played on from there, or the playhead couldn't go there.
    if (const auto* chosen = getChosen())
    {
        const auto passed = getSecondsAt (context, playhead) - getSecondsAt (context, getBeat (*chosen));

        if (isRecording (context) || (isPlaying (context) && passed >= 0.0 && passed < pressedAgain))
            bar = chosen->bar;
    }

    return notes->findNext (bar, forward);
}

bool ListenerNotesLane::canGoToNext (bool forward) const
{
    return findNext (forward) != nullptr;
}

void ListenerNotesLane::goToNext (bool forward)
{
    if (const auto* next = findNext (forward))
        goTo (ListenerNotes::Name (next->name));
}

void ListenerNotesLane::close()
{
    if (notes != nullptr)
    {
        notes->choose ({});
        change();
    }
}

void ListenerNotesLane::toggleDone()
{
    if (const auto* chosen = notes != nullptr ? notes->getChosen() : nullptr)
    {
        notes->setDone (ListenerNotes::Name (chosen->name), ! chosen->said.isDone);
        change();
    }
}

void ListenerNotesLane::deleteChosen()
{
    if (const auto* chosen = notes != nullptr ? notes->getChosen() : nullptr)
        askToDelete (chosen->said,
                     [safeThis = juce::Component::SafePointer<ListenerNotesLane> (this), seen = *chosen] (bool deletes)
                     {
                         if (safeThis == nullptr || ! deletes || safeThis->notes == nullptr)
                             return;

                         safeThis->notes->remove (seen); // but not what its writer has made of it meanwhile
                         safeThis->change();
                     });
}

//==============================================================================
juce::String ListenerNotesLane::getHeardVersion() const
{
    const auto* chosen = notes != nullptr ? notes->getChosen() : nullptr;
    return chosen != nullptr ? notes->findVersion (*chosen) : juce::String();
}

bool ListenerNotesLane::isHeardVersionOpen() const
{
    const auto open = getOpenVersion (context);
    return open.isNotEmpty() && open == getHeardVersion();
}

juce::String ListenerNotesLane::whyNotToggleHeardVersion() const
{
    if (isHeardVersionOpen())
        return whyNotBackToNow (context);

    const auto version = getHeardVersion();

    if (version.isEmpty())
        return words::heardVersion::notKnown;

    if (! hasVersion (context, version))
        return isReadingVersions (context) ? words::heardVersion::beingRead : words::heardVersion::gone;

    return whyNotOpenVersion (context, version);
}

void ListenerNotesLane::toggleHeardVersion()
{
    const auto* chosen = notes != nullptr ? notes->getChosen() : nullptr;

    if (chosen == nullptr || whyNotToggleHeardVersion().isNotEmpty())
        return;

    if (isHeardVersionOpen())
    {
        editor.getCommands().invoke ("version.backToNow");
        return;
    }

    const auto version = getHeardVersion();
    selectVersion (context, version); // the one that the command opens
    auto onItsWay = std::exchange (opening, Opening { .project = context.getProjectNumber(), .note = chosen->name, .version = version });
    const auto letGo = [safeThis = juce::Component::SafePointer<ListenerNotesLane> (this)]
    {
        if (safeThis != nullptr)
            safeThis->opening.reset();
    };

    // Refused, say as it is asked for a second time while the plug-ins' settings are waited for: as it was.
    if (! editor.getCommands().getRegistry().invoke ("version.open", letGo))
        opening = std::move (onItsWay);
}

void ListenerNotesLane::goToHeard (const ListenerNotes::Name& name)
{
    const auto* chosen = notes != nullptr ? notes->getChosen() : nullptr;

    if (chosen == nullptr || chosen->name != name)
        return;

    if (! isRecording (context))
    {
        editor.movePlayheadTo (getBeat (chosen->said));
        editor.turnPageToPlayhead();
    }

    if (const auto open = describeOpenVersion (context); open.isNotEmpty())
        juce::AccessibilityHandler::postAnnouncement (open, juce::AccessibilityHandler::AnnouncementPriority::medium);
}

juce::String ListenerNotesLane::describeToggle() const
{
    if (isHeardVersionOpen())
        return describeBackToNow (context);

    // With why it can't, as Open Version's own name says it.
    namespace said = commandWords::project::openListenerNoteVersion;
    const auto why = getChosen() != nullptr ? whyNotToggleHeardVersion() : juce::String();
    return why.isEmpty() ? juce::String (said::name) : juce::String (said::cant (why.trimCharactersAtEnd (".")));
}

//==============================================================================
void ListenerNotesLane::addCommands (CommandRegistry& registry)
{
    if (notes == nullptr)
        return;

    const auto hasChosen = [this] { return getChosen() != nullptr; };

    registry.add ({ .id = "transport.previousListenerNote",
                    .name = commandWords::transport::previousListenerNote::name,
                    .category = categories::transport,
                    .description = commandWords::transport::previousListenerNote::description,
                    .synonyms = phazite::splitSynonyms (commandWords::transport::previousListenerNote::synonyms),
                    .perform = [this] { goToNext (false); },
                    .isEnabled = [this] { return canGoToNext (false); },
                    .movesPlayhead = true });

    registry.add ({ .id = "transport.nextListenerNote",
                    .name = commandWords::transport::nextListenerNote::name,
                    .category = categories::transport,
                    .description = commandWords::transport::nextListenerNote::description,
                    .synonyms = phazite::splitSynonyms (commandWords::transport::nextListenerNote::synonyms),
                    .perform = [this] { goToNext (true); },
                    .isEnabled = [this] { return canGoToNext (true); },
                    .movesPlayhead = true });

    registry.add ({ .id = "project.listenerNoteDone",
                    .name = commandWords::project::listenerNoteDone::name,
                    .category = categories::project,
                    .description = commandWords::project::listenerNoteDone::description,
                    .synonyms = phazite::splitSynonyms (commandWords::project::listenerNoteDone::synonyms),
                    .perform = [this] { toggleDone(); },
                    .isEnabled = hasChosen,
                    .currentName =
                        [this]
                    {
                        namespace said = commandWords::project::listenerNoteDone;
                        const auto* chosen = getChosen();
                        return juce::String (chosen != nullptr && chosen->isDone ? said::notDone : said::name);
                    } });

    registry.add ({ .id = "project.openListenerNoteVersion",
                    .name = commandWords::project::openListenerNoteVersion::name,
                    .category = categories::project,
                    .description = commandWords::project::openListenerNoteVersion::description,
                    .synonyms = phazite::splitSynonyms (commandWords::project::openListenerNoteVersion::synonyms),
                    .perform = [this] { toggleHeardVersion(); },
                    .isEnabled = [this] { return getChosen() != nullptr && whyNotToggleHeardVersion().isEmpty(); },
                    .currentName = [this] { return describeToggle(); } });

    registry.add ({ .id = "project.deleteListenerNote",
                    .name = commandWords::project::deleteListenerNote::name,
                    .category = categories::project,
                    .description = commandWords::project::deleteListenerNote::description,
                    .synonyms = phazite::splitSynonyms (commandWords::project::deleteListenerNote::synonyms),
                    .perform = [this] { deleteChosen(); },
                    .isEnabled = hasChosen });

    registry.add ({ .id = "project.allListenerNotesDone",
                    .name = commandWords::project::allListenerNotesDone::name,
                    .category = categories::project,
                    .description = commandWords::project::allListenerNotesDone::description,
                    .synonyms = phazite::splitSynonyms (commandWords::project::allListenerNotesDone::synonyms),
                    .perform =
                        [this]
                    {
                        notes->setAllDone();
                        change();
                    },
                    .isEnabled = [this] { return getNumOpen() > 0; } });

    registry.add ({ .id = "project.lookForListenerNotes",
                    .name = commandWords::project::lookForListenerNotes::name,
                    .category = categories::project,
                    .description = commandWords::project::lookForListenerNotes::description,
                    .synonyms = phazite::splitSynonyms (commandWords::project::lookForListenerNotes::synonyms),
                    .perform = [this] { look(); },
                    .isEnabled = [this] { return notes->canLook(); } });
}

//==============================================================================
ListenerNotesHeader::ListenerNotesHeader (ListenerNotesLane& l, CommandBridge&)
    : lane (l),
      nameLabel ({}, shared::listenerNote::title)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (shared::listenerNote::title);
    nameLabel.setFont (juce::FontOptions (TextSize::small, juce::Font::bold));
    addAndMakeVisible (nameLabel);

    numberLabel.setFont (juce::FontOptions (TextSize::small));
    setThemeColour (numberLabel, juce::Label::textColourId, &Palette::textMuted);
    addAndMakeVisible (numberLabel);

    setButtonIntent (moreButton, ButtonIntent::open);
    moreButton.setTitle (words::header::menuTitle);
    moreButton.setTooltip (words::header::menuTip);
    moreButton.onClick = [this] { getMoreMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&moreButton)); };
    addAndMakeVisible (moreButton);
}

void ListenerNotesHeader::update()
{
    numberLabel.setText (juce::String (lane.getNumOpen()), juce::dontSendNotification);
    numberLabel.setTitle (words::header::number (lane.getNumOpen()));
}

juce::PopupMenu ListenerNotesHeader::getMoreMenu()
{
    juce::PopupMenu menu;
    lane.addMenuForAll (menu);
    return menu;
}

void ListenerNotesHeader::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);
    g.setColour (p.border);
    g.fillRect (getLocalBounds().removeFromBottom (1));
    g.fillRect (getLocalBounds().removeFromRight (1));
}

void ListenerNotesHeader::resized()
{
    auto area = getLocalBounds().reduced (Space::s, 1);
    moreButton.setBounds (area.removeFromRight (area.getHeight() + Space::xs));
    area.removeFromRight (Space::xs);

    const auto border = nameLabel.getBorderSize().getLeftAndRight();
    const auto name = (int) std::ceil (juce::GlyphArrangement::getStringWidth (nameLabel.getFont(), nameLabel.getText()));
    nameLabel.setBounds (area.removeFromLeft (std::min (area.getWidth(), name + border)));
    numberLabel.setBounds (area);
}

//==============================================================================
ListenerNoteBand::ListenerNoteBand (ListenerNotesLane& l, CommandBridge& bridge)
    : lane (l),
      commands (bridge),
      doneButton (shared::buttons::done),
      previousButton (words::band::previousTitle, StepButton::Direction::back, {}),
      nextButton (words::band::nextTitle, StepButton::Direction::forward, {}),
      deleteButton (words::band::deleteNote),
      closeButton (words::band::closeTitle, Icon::close),
      heading (juce::FontOptions (TextSize::small), {})
{
    setOpaque (true);      // it fills itself, so what is behind it needn't repaint with it
    setAlwaysOnTop (true); // before the playhead's line, which would strike through what it says
    setTitle (words::band::title);

    setButtonIntent (doneButton, ButtonIntent::toggle);
    doneButton.onClick = [this]
    {
        commands.invoke ("project.listenerNoteDone");
        update(); // as the note is, whatever the click made of the box
    };

    previousButton.onClick = [this] { commands.invoke ("transport.previousListenerNote"); };
    nextButton.onClick = [this] { commands.invoke ("transport.nextListenerNote"); };
    setButtonIntent (versionButton, ButtonIntent::act);
    versionButton.onClick = [this] { commands.invoke ("project.openListenerNoteVersion"); };
    setButtonIntent (deleteButton, ButtonIntent::act);
    deleteButton.setTitle (words::band::deleteTitle);
    deleteButton.onClick = [this] { commands.invoke ("project.deleteListenerNote"); };
    setButtonIntent (closeButton, ButtonIntent::act);
    closeButton.setToolbarStyle (true);
    closeButton.setTooltip (words::band::closeTip);
    closeButton.onClick = [this] { lane.close(); };

    // Space still plays after a click on them.
    for (auto* button :
         std::initializer_list<juce::Button*> { &doneButton, &previousButton, &nextButton, &versionButton, &deleteButton, &closeButton })
    {
        button->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (button);
    }

    refreshShortcutTexts();
}

void ListenerNoteBand::makeTextBox()
{
    textBox = std::make_unique<juce::TextEditor>();
    textBox->setTitle (words::band::textTitle);
    textBox->setReadOnly (true);
    textBox->setMultiLine (true, true);
    textBox->setScrollbarsShown (true);
    textBox->setCaretVisible (false);
    textBox->setFont (juce::FontOptions (TextSize::body));
    textBox->setBorder ({});
    textBox->setIndents (0, 0);

    for (const auto colour :
         { juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId })
        textBox->setColour (colour, juce::Colours::transparentBlack);

    addAndMakeVisible (*textBox);
    resized();
}

void ListenerNoteBand::refreshShortcutTexts()
{
    doneButton.setTooltip (withShortcut (commands, words::band::doneTip, "project.listenerNoteDone"));
    previousButton.setTooltip (withShortcut (commands, words::band::previousTip, "transport.previousListenerNote"));
    nextButton.setTooltip (withShortcut (commands, words::band::nextTip, "transport.nextListenerNote"));
    deleteButton.setTooltip (withShortcut (commands, words::band::deleteTip, "project.deleteListenerNote"));
    updateVersion();
}

void ListenerNoteBand::update()
{
    const auto* note = lane.getChosen();

    if (note == nullptr)
        return; // it hides

    if (textBox == nullptr)
        makeTextBox();

    doneButton.setToggleState (note->isDone, juce::dontSendNotification);
    previousButton.setEnabled (lane.canGoToNext (false));
    nextButton.setEnabled (lane.canGoToNext (true));
    updateVersion();

    if (const auto text = describeListenerNoteWithTime (*note); text != heading.getText())
    {
        heading.setText (text);
        textBox->setDescription (text);
        repaint();
    }

    // What is selected in it to copy, and how far it was scrolled, stay while its words do.
    if (note->text != textBox->getText())
        textBox->setText (note->text, false);
}

void ListenerNoteBand::updateVersion()
{
    const auto isOpen = lane.isHeardVersionOpen();
    const auto why = lane.whyNotToggleHeardVersion();
    versionButton.setButtonText (isOpen ? versionWords::backToNow::name : versionWords::open::name);
    versionButton.setEnabled (why.isEmpty());
    versionButton.setTooltip (why.isNotEmpty() ? why
                              : isOpen         ? withShortcut (commands, words::band::backToNowTip, "version.compare")
                                               : withShortcut (commands, words::band::openVersionTip, "project.openListenerNoteVersion"));
}

void ListenerNoteBand::setHeaderWidth (int width)
{
    if (std::exchange (headerWidth, width) != width)
        resized();
}

bool ListenerNoteBand::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey)
        return false;

    lane.close();
    return true;
}

void ListenerNoteBand::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);
    g.setColour (p.border);
    g.fillRect (getLocalBounds().removeFromBottom (1));
    g.fillRect (getLocalBounds().removeFromLeft (headerWidth).removeFromRight (1));
    g.setColour (p.textMuted);
    heading.draw (g, headingArea, juce::Justification::centredLeft, true);
}

void ListenerNoteBand::resized()
{
    auto area = getLocalBounds().withTrimmedBottom (1);
    auto left = area.removeFromLeft (headerWidth).reduced (Space::s, Space::xs);
    auto row = left.removeFromTop (controlHeight);
    nextButton.setBounds (row.removeFromRight (StepButtonTint::width));
    previousButton.setBounds (row.removeFromRight (StepButtonTint::width));
    row.removeFromRight (Space::s);
    doneButton.setBounds (row);
    left.removeFromTop (Space::s);
    versionButton.setBounds (left.removeFromTop (controlHeight));

    area = area.reduced (Space::s, Space::xs);
    row = area.removeFromTop (controlHeight);
    closeButton.setBounds (row.removeFromRight (controlHeight));
    row.removeFromRight (Space::xs);
    deleteButton.setBounds (row.removeFromRight (std::min (row.getWidth(), deleteButton.getBestWidthForHeight (controlHeight))));
    row.removeFromRight (Space::s);
    headingArea = row;

    if (textBox != nullptr)
        textBox->setBounds (area);
}
} // namespace phazite::ui
