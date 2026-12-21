// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Inspector.h"
#include "StripParts.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongSelection.h"
#include "model/arrangement/TimelineModel.h"
#include "model/automation/AutomationModel.h"
#include "model/base/Json.h"
#include "model/base/Numbers.h"
#include "model/base/UnitText.h"
#include "model/chords/ChordModel.h"
#include "model/commands/SongGesture.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/NotesModel.h"
#include "model/transport/TempoModel.h"
#include "model/transport/TransportModel.h"
#include "ui/components/Controls.h"
#include "ui/components/ParameterText.h"
#include "ui/components/PictureList.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/TrackSwitch.h"
#include "ui/components/ValueText.h"
#include "ui/components/ViewTitle.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/CommandUI.h"
#include "ui/input/TextFieldRelease.h"
#include "ui/playlist/ChordLane.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/ui-playlist.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;
namespace units = ::phazite::text::units;

using namespace strip;

namespace
{
    // What a value typed that is no finite number passes on as, which the model's setters refuse (known bug 148).
    constexpr auto noNumber = std::numeric_limits<float>::quiet_NaN();

    constexpr int nameWidth = 84;         // a row's name, on its left
    constexpr int stackWidth = 140;       // a control needs this much beside its name, or the name goes above it
    constexpr int stackedNameHeight = 16; // a name above its control
    constexpr int tipLines = 3;           // a section's tip, wrapped

    // "Bar 5", or "Bar 5, beat 3" for a place after a bar's first beat, its beats its time signature's (eighths in 6/8); bars
    // count from 1, as the time line's do.
    juce::String describePlace (const ProjectContext& context, BeatPosition place)
    {
        const auto bar = getBarAt (context, place); // from 0
        const auto barStart = getBarStart (context, bar);
        const auto intoBar = (place - barStart) / getBeatLength (context, barStart); // in its beats

        if (intoBar < 0.001)
            return words::inspector::place::atBar (bar + 1);

        return words::inspector::place::atBeat (bar + 1,
                                                juce::String (1.0 + intoBar, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."));
    }

    // "2 bars", "1 bar, 2 beats" or "3 beats", in the time signature where it starts: its bars and its beats.
    juce::String describeLength (const ProjectContext& context, BeatRange range)
    {
        const auto length = range.getLength();
        const auto bar = getBarLength (context, range.getStart());
        const auto bars = (int) std::floor (length / bar + 0.0001);
        const auto rest = std::max (0.0, (length - bar * (double) bars) / getBeatLength (context, range.getStart()));
        const auto restText = rest < 0.001 ? juce::String() : juce::String (rest, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
        const juce::String barsText (units::beats::bars (bars));

        // The beats as the units write a part of one ("1 beat") or a number with decimals ("2 beats", "1.5 beats").
        const juce::String beatsText (std::abs (rest - 1.0) < 0.001 ? units::beats::partOfOne (restText)
                                                                    : units::beats::decimal (restText));

        if (bars == 0)
            return beatsText;

        return restText.isEmpty() ? barsText : juce::String (words::inspector::place::barsAndBeats (barsText, beatsText));
    }

    // A track colour, drawn in the look's hue, which a click on offers the palette's others.
    struct ColourButton : public juce::Button
    {
        explicit ColourButton (const juce::String& title)
            : juce::Button (title)
        {
            setButtonIntent (*this, ButtonIntent::open);
            setTitle (title);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool) override
        {
            const auto area = getLocalBounds().toFloat().reduced (1.0f).withWidth ((float) controlHeight * 2.0f);
            if (colour.has_value())
            {
                g.setColour (getTrackHue (*colour, *this));
                g.fillRoundedRectangle (area, cornerRadius);
            }

            g.setColour (highlighted ? getPalette (*this).text : getPalette (*this).border);
            g.drawRoundedRectangle (area, cornerRadius, 1.0f);
        }

        std::optional<TrackColourKey> colour; // nothing while nothing is shown
    };

    // A row's text, in the text color, cut short with dots when it doesn't fit.
    void setUpValueLabel (juce::Label& label)
    {
        label.setFont (juce::FontOptions (TextSize::body));
        label.setMinimumHorizontalScale (1.0f);
    }

    // What a track's switch for mute and solo shows, in words ("Playing", "Soloed"), and the switch, at the row's right end,
    // where every element's switch is.
    struct SwitchRow : public juce::Component
    {
        explicit SwitchRow (ProjectContext& context)
            : trackSwitch (context)
        {
            setUpValueLabel (state);
            state.setInterceptsMouseClicks (false, false);
            state.setAccessible (false); // the switch says it
            addAndMakeVisible (trackSwitch);
            addAndMakeVisible (state);
        }

        void setTrack (TrackID track)
        {
            trackSwitch.setTrack (track);
            update();
        }

        void update()
        {
            trackSwitch.update();
            state.setText (trackSwitch.getStateText(), juce::dontSendNotification);
        }

        void resized() override
        {
            auto area = getLocalBounds();
            // As large to click as a track header's where the row is as tall, its key in the middle (getSwitchKey()).
            const auto switchSize = juce::jmin (SwitchTint::trackHitSize, area.getHeight());
            trackSwitch.setBounds (area.removeFromRight (switchSize).withSizeKeepingCentre (switchSize, switchSize));
            state.setBounds (area);
        }

        TrackSwitch trackSwitch;
        juce::Label state;
    };

    // A single-line field that changes something when Enter is pressed or the focus leaves it. Enter and Escape let the keys
    // go back to the window's shortcuts, as a press elsewhere does (TextFieldRelease.h); each apply changes nothing when the
    // text is what is shown already.
    void setUpNameEditor (juce::TextEditor& editor, std::function<void (const juce::String&)> apply)
    {
        const auto release = [&editor]
        {
            clearSelection (editor);
            editor.giveAwayKeyboardFocus();
        };

        editor.setFont (juce::FontOptions (TextSize::body));
        editor.setSelectAllWhenFocused (true);
        editor.onReturnKey = [&editor, apply, release]
        {
            apply (editor.getText());
            release();
        };
        editor.onFocusLost = [&editor, apply] { apply (editor.getText()); };
        editor.onEscapeKey = release;
    }

    // The numbers in a text, as words and commas part them ("Bar 5, beat 3.5": 5 and 3.5).
    juce::StringArray getNumbers (const juce::String& text)
    {
        juce::StringArray numbers;
        numbers.addTokens (text.retainCharacters ("0123456789.-, ").replaceCharacter (',', ' '), " ", {});
        numbers.removeEmptyStrings();
        return numbers;
    }

    // A place typed as describePlace() writes it ("Bar 5, beat 3"), or as a bar and a beat ("5.3", "5 3.5", "5"), each
    // counted from 1. Nothing without a bar.
    std::optional<BeatPosition> parsePlace (const ProjectContext& context, const juce::String& text)
    {
        auto numbers = getNumbers (text);

        if (numbers.size() == 1 && numbers[0].containsChar ('.'))
            numbers = juce::StringArray::fromTokens (numbers[0], ".", {});

        if (numbers.isEmpty() || numbers[0].isEmpty())
            return {};

        // A beat that is no finite number ("1e999", four hundred digits) places nothing.
        const auto bar = std::max (1, numbers[0].getIntValue());
        const auto beat = numbers.size() > 1 ? readFiniteDouble (numbers[1]) : std::optional (1.0);

        if (! beat.has_value())
            return {};

        const auto barStart = getBarStart (context, bar - 1);
        const auto place = barStart + getBeatLength (context, barStart) * (std::max (1.0, *beat) - 1.0);
        return std::isfinite (place.inBeats()) ? std::optional (place) : std::nullopt;
    }

    // Whether a length typed (in lower case) names bars, in the words describeLength() writes them in ("1 bar", "2 bars").
    bool namesBars (const juce::String& lower)
    {
        auto endings = getUnitEndings (units::beats::bars_one);
        endings.addArray (getUnitEndings (units::beats::bars_other));
        return std::any_of (endings.begin(), endings.end(), [&lower] (const juce::String& ending) { return lower.contains (ending); });
    }

    // A length typed as describeLength() writes it ("1 bar, 2 beats", "3 beats"), as a note value ("1/16", of a whole note
    // of four quarter notes, whatever the time signature), or in beats alone ("0.5"), in the time signature at a place.
    std::optional<BeatDuration> parseLength (const ProjectContext& context, const juce::String& text, BeatPosition at)
    {
        const auto lower = text.toLowerCase();

        // What is no finite number ("inf/inf", "1e999/1") is no length.
        const auto finite = [] (BeatDuration length) { return std::isfinite (length.inBeats()) ? std::optional (length) : std::nullopt; };

        if (lower.containsChar ('/'))
        {
            const auto over = readFiniteDouble (lower.upToFirstOccurrenceOf ("/", false, false));
            const auto under = readFiniteDouble (lower.fromFirstOccurrenceOf ("/", false, false));

            if (! over.has_value() || ! under.has_value() || *over <= 0.0 || *under <= 0.0)
                return {};

            return finite (BeatDuration::fromBeats (4.0 * *over / *under));
        }

        const auto numbers = getNumbers (lower);
        const auto first = numbers.isEmpty() ? std::nullopt : readFiniteDouble (numbers[0]);
        const auto second = numbers.size() > 1 ? readFiniteDouble (numbers[1]) : std::optional (0.0);

        if (! first.has_value() || ! second.has_value())
            return {};

        const auto beat = getBeatLength (context, at);

        if (! namesBars (lower))
            return finite (beat * *first);

        return finite (getBarLength (context, at) * *first + beat * *second);
    }

    // A note's name, with middle C as C4 (the keys' and the top bar's), and one typed so ("F#3", "Bb2") or as its number.
    juce::String getPitchName (int pitch)
    {
        return juce::MidiMessage::getMidiNoteName (pitch, true, true, 4);
    }

    std::optional<double> parsePitch (const juce::String& text)
    {
        const auto name = text.trim().toUpperCase();

        if (name.isEmpty())
            return {};

        if (name.containsOnly ("0123456789"))
            return (double) juce::jlimit (0, 127, name.getIntValue());

        constexpr int semitones[] = { 9, 11, 0, 2, 4, 5, 7 }; // A to G
        const auto letter = (int) name[0] - 'A';

        if (! juce::isPositiveAndBelow (letter, 7) || ! name.containsAnyOf ("0123456789"))
            return {};

        auto semitone = semitones[letter];
        auto rest = name.substring (1);

        if (rest.startsWithChar ('#'))
            ++semitone;
        else if (rest.startsWithChar ('B')) // a flat, as "Bb" reads in capitals
            --semitone;

        rest = rest.trimCharactersAtStart ("#B");
        return (double) juce::jlimit (0, 127, (rest.getIntValue() + 1) * 12 + semitone);
    }

    //==============================================================================
    // A value of one item or of several, as Logic Pro's inspector shows one for several regions: the lowest of theirs, or
    // their range while they differ ("64 to 100"). Dragged, scrolled or stepped with the arrow keys, each item changes by as
    // much as the field, by whole steps from where it was (change; a drag is one undo step); a value typed goes to set.
    struct MultiField : public NumberField
    {
        MultiField (ProjectContext& c, const juce::String& title, double minimum, double maximum, double stepSize, juce::String undoName)
            : NumberField (title, minimum, maximum, stepSize, minimum),
              context (c),
              dragName (std::move (undoName))
        {
            textFromValueFunction = [this] (double value)
            {
                if (beingRead.isNotEmpty())
                    return beingRead;

                const auto text = format (value);
                return highest - lowest > getStep() / 1000.0 ? juce::String (units::range (text, format (value + highest - lowest))) : text;
            };

            valueFromTextFunction = [this] (const juce::String& text)
            {
                // Read later where it is (a plug-in's value, which its helper reads without the message thread waiting: known
                // bug 166), then set: the field shows what was typed meanwhile, then the value's text.
                if (parseLater != nullptr)
                {
                    beingRead = text;
                    parseLater (text,
                                [safeThis = juce::Component::SafePointer<MultiField> (this), text] (std::optional<double> value)
                                {
                                    if (safeThis == nullptr || safeThis->beingRead != text)
                                        return;

                                    safeThis->beingRead = {};

                                    if (value.has_value())
                                        safeThis->set (*value);

                                    safeThis->updateText();
                                });
                    return getValue();
                }

                typed = parse (text);

                // A value typed that JUCE's slider takes for the field's (the lowest item's) changes no slider value, so the
                // slider tells no one: it compares them approximately, before and after keeping the value to its range
                // (Slider::Pimpl::textChanged() and setValue()). Set the items to it here; any other value the slider's
                // change sets (onValueChange), so that it is never left over for the next step or drag.
                if (typed.has_value()
                    && (juce::approximatelyEqual (*typed, getValue())
                        || juce::approximatelyEqual (getNormalisableRange().snapToLegalValue (*typed), getValue())))
                    set (*std::exchange (typed, std::nullopt));

                return typed.value_or (getValue());
            };

            // A drag is one step; a value typed (which JUCE hands over as a drag's start and end) is the model's own step.
            onDragStart = [this]
            {
                dragFrom = getValue();

                if (! typed.has_value())
                    gesture = std::make_unique<SongGesture> (context, dragName);
            };

            onDragEnd = [this]
            {
                gesture = nullptr;
                typed.reset(); // a value typed is set within its "drag", or not at all
            };

            // Escape during a drag: the items as they were, nothing to redo.
            onDragCancelled = [this]
            {
                if (gesture != nullptr)
                    gesture->rollBack();

                gesture = nullptr;
                shown = dragFrom;
            };

            onValueChange = [this]
            {
                const auto now = getValue();

                if (const auto value = std::exchange (typed, std::nullopt))
                    set (*value);
                else
                    change (now - shown);

                shown = now;
            };
        }

        ~MultiField() override { gesture = nullptr; } // ends a drag in progress, keeping its change

        // What the items have now: their lowest value and their highest.
        void show (double low, double high)
        {
            lowest = low;
            highest = std::max (low, high);

            if (! isMouseButtonDown (true))
            {
                shown = low;
                setValue (low, juce::dontSendNotification);
            }

            updateText();
        }

        // A drag changes the items by whole steps from where they were.
        double snapValue (double attemptedValue, DragMode dragMode) override
        {
            if (dragMode == notDragging)
                return attemptedValue;

            const auto steps = std::round ((attemptedValue - dragFrom) / getStep());
            return juce::jlimit (getMinimum(), getMaximum(), dragFrom + steps * getStep());
        }

        // Only a value typed is one to set.
        void mouseDown (const juce::MouseEvent& e) override
        {
            typed.reset();
            NumberField::mouseDown (e);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            typed.reset();
            NumberField::mouseWheelMove (e, wheel);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            typed.reset();
            return NumberField::keyPressed (key);
        }

        std::function<juce::String (double)> format = [] (double value) { return juce::String (value); };
        std::function<std::optional<double> (const juce::String&)> parse = [] (const juce::String& text) -> std::optional<double>
        { return text.containsAnyOf ("0123456789") ? readFiniteDouble (text) : std::nullopt; };
        std::function<void (double amount)> change = [] (double) {};
        std::function<void (double value)> set = [] (double) {};

        // Where set, what is typed is read by it in place of parse, calling back later (above); its call must come after
        // it has returned.
        std::function<void (const juce::String&, std::function<void (std::optional<double>)>)> parseLater;

    private:
        ProjectContext& context;
        const juce::String dragName;
        std::unique_ptr<SongGesture> gesture;
        std::optional<double> typed; // the value typed, until it is set
        juce::String beingRead;      // what was typed, while parseLater reads it
        double lowest = 0.0, highest = 0.0;
        double shown = 0.0;    // the lowest, as the items have it, which a change is from
        double dragFrom = 0.0; // the field's value as the drag started
    };
} // namespace

//==============================================================================
struct Inspector::Page : public juce::Component
{
    struct Row
    {
        std::unique_ptr<juce::Label> name;
        juce::Component* control = nullptr;
        int height = controlHeight;
        bool visible = true;
    };

    explicit Page (const juce::String& kindName)
        : kind (kindName)
    {
        setTitle (kindName);
    }

    virtual void refresh() {}      // the song changed: what it shows, as it is now
    virtual void updateValues() {} // the inspector's ticks: the faders' and switches' values

    // Shows what the selection points to now in place of what it showed, if it is of its kind (another track or section, other
    // notes or clips, or points of the same parameter), exactly as a page made for it would: true if it does. (The song's page
    // never has another to take.)
    virtual bool take (const Inspector::Target&) { return false; }

    // "Note" or "Notes", "Clip" or "Clips", as it shows one or several.
    void setKind (const juce::String& kindName)
    {
        kind = kindName;
        setTitle (kindName);
    }

    // A row: its name on the left, a control filling the rest. A row without a control is a heading.
    void addRow (const juce::String& name, juce::Component* control, int height = controlHeight)
    {
        auto label = std::make_unique<juce::Label> (juce::String(), name);
        label->setFont (juce::FontOptions (control != nullptr ? TextSize::small : TextSize::body,
                                           control != nullptr ? juce::Font::plain : juce::Font::bold));
        setThemeColour (*label, juce::Label::textColourId, &Palette::textMuted);
        label->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*label);

        if (control != nullptr)
            addAndMakeVisible (control);

        rows.push_back ({ std::move (label), control, height, true });
    }

    // Shows or hides a row, by its control: rows that don't apply (an audio clip's fades for a MIDI clip) take no room.
    void setRowVisible (juce::Component& control, bool visible)
    {
        for (auto& row : rows)
        {
            if (row.control == &control && row.visible != visible)
            {
                row.visible = visible;
                row.name->setVisible (visible);
                control.setVisible (visible);
                resized();
            }
        }
    }

    // In a narrow panel each name goes above its control, so that the control has the whole width.
    static bool isStacked (int width) { return width < 2 * nameWidth + stackWidth; }
    static bool hasNameAbove (const Row& row) { return row.control != nullptr && row.name->getText().isNotEmpty(); }

    int getPreferredHeight (int width) const
    {
        auto height = 0;

        for (const auto& row : rows)
            if (row.visible)
                height += row.height + Space::xs + (isStacked (width) && hasNameAbove (row) ? stackedNameHeight : 0);

        return height + Space::m;
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (Space::m, 0).withTrimmedBottom (Space::m);
        const auto stacked = isStacked (getWidth());

        for (auto& row : rows)
        {
            if (! row.visible)
                continue;

            if (row.control == nullptr)
            {
                row.name->setBounds (area.removeFromTop (row.height));
                area.removeFromTop (Space::xs);
                continue;
            }

            if (stacked && hasNameAbove (row))
                row.name->setBounds (area.removeFromTop (stackedNameHeight));

            auto line = area.removeFromTop (row.height);
            area.removeFromTop (Space::xs);

            if (! stacked)
                row.name->setBounds (line.removeFromLeft (nameWidth).removeFromTop (controlHeight));

            row.control->setBounds (line);
        }
    }

    juce::String kind;
    std::optional<TrackColourKey> colour; // the track colour of what it shows, drawn beside its title; nothing for none
    ViewTitle title { {} };               // the inspector shows it, over the rows, which scroll
    std::vector<Row> rows;
};

namespace
{
    //==============================================================================
    // A track's name, color, level, routing, devices and automation.
    struct TrackPage : public Inspector::Page
    {
        TrackPage (CommandBridge& bridge, ProjectContext& c, TrackID id)
            : Page (words::inspector::texts::track),
              commands (bridge),
              context (c),
              track (id),
              colourButton (words::inspector::texts::color),
              muteSolo (c)
        {
            setUpNameEditor (nameEditor,
                             [this] (const juce::String& text)
                             {
                                 if (const auto row = getTrackRow (context, track); row.has_value() && text != row->name)
                                     renameTrack (context, track, text);
                             });
            nameEditor.setTitle (words::inspector::titles::name);
            nameEditor.setTooltip (words::inspector::tooltips::theTracksNameType);
            colourButton.setTooltip (words::inspector::tooltips::theTracksColorWhich);
            colourButton.onClick = [this]
            {
                showColourMenu (colourButton, colourButton.colour, [&projectContext = context, shownTrack = track] (TrackColourKey chosen)
                                { setTrackColours (projectContext, { shownTrack }, chosen); });
            };

            showAsDecibels (volume);
            volume.setTooltip (words::shared::volumeTip);
            showAsPan (pan);
            pan.setTooltip (words::shared::panTip);

            setButtonIntent (instrumentButton, ButtonIntent::open);
            instrumentButton.onClick = [this] { instrumentClicked(); };
            setButtonIntent (effectsButton, ButtonIntent::open);
            effectsButton.setTooltip (words::inspector::tooltips::showsTheTracksEffects);
            effectsButton.onClick = [this]
            {
                if (const auto effects = getEffects (context, track); ! effects.empty())
                {
                    context.getSongSelection().selectOnly (effects.front().id);
                    commands.invoke ("device.show");
                }
            };

            setButtonIntent (addSendButton, ButtonIntent::add);
            addSendButton.setTooltip (describeNewSend());
            addSendButton.onClick = [this] { showNewSendMenu (context, track, addSendButton); }; // the returns there are have rows

            for (const auto mode : { AutomationMode::read, AutomationMode::touch, AutomationMode::latch, AutomationMode::write })
                modeBox.addItem (getAutomationModeName (mode), (int) mode + 1);

            modeBox.setTitle (words::inspector::titles::automationMode);
            modeBox.setTooltip (::phazite::text::ui::playlist::playlistAutomation::header::modeTip);
            modeBox.onChange = [this] { setAutomationMode (context, track, (AutomationMode) (modeBox.getSelectedId() - 1)); };
            setButtonIntent (lanesButton, ButtonIntent::open);
            lanesButton.setTooltip (words::inspector::tooltips::showsTheTracksAutomation);
            lanesButton.onClick = [this]
            {
                context.getSongSelection().selectOnly (track);
                commands.invoke ("automation.showLanes");
            };

            setButtonIntent (outputButton, ButtonIntent::open);
            outputButton.setTitle (words::inspector::titles::output);
            outputButton.onClick = [this] { strip::showOutputMenu (context, commands, track, outputButton); };

            for (auto* label : { &kindLabel })
                setUpValueLabel (*label);

            addRow (words::inspector::rows::name, &nameEditor);
            addRow (words::inspector::rows::color, &colourButton);
            addRow (words::inspector::rows::kind, &kindLabel);
            addRow (words::inspector::rows::volume, &volume);
            addRow (words::inspector::rows::pan, &pan);
            addRow (words::inspector::rows::muteSolo, &muteSolo);
            addRow (words::inspector::rows::output, &outputButton);
            addRow (words::inspector::rows::instrument, &instrumentButton);
            addRow (words::inspector::rows::effects, &effectsButton);
            addRow (words::inspector::rows::automation, &modeBox);
            addRow (words::inspector::rows::lanes, &lanesButton);
            sendsHeadingIndex = (int) rows.size();
            showTrack();
        }

        // Another track: its controls pointed at it, and all it shows read again, as a page made for it shows it.
        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::track)
                return false;

            track = selected.track;
            showTrack();
            return true;
        }

        void showTrack()
        {
            volumeAttachment.setParameter (getVolume (context, track));
            panAttachment.setParameter (getPan (context, track));
            muteSolo.setTrack (track);
            refresh();
        }

        void refresh() override
        {
            channel = getChannel (context, track);

            if (! channel.has_value())
                return;

            title.setText (channel->name);
            colour = channel->colour;
            colourButton.colour = channel->colour;
            colourButton.repaint();

            if (! nameEditor.hasKeyboardFocus (true))
                nameEditor.setText (channel->name, juce::dontSendNotification);

            // A track others play into says which, as its strip does ("Track, from Lead, Pad").
            const auto comingIn = strip::describeComingIn (channel);
            kindLabel.setText (comingIn.isNotEmpty() ? comingIn : describeKind (channel->kind), juce::dontSendNotification);
            outputButton.setButtonText (channel->kind == ChannelKind::plainFolder
                                            ? juce::String (::phazite::text::ui::components::peakBar::readout::noSoundOfItsOwn)
                                        : channel->output.isNotEmpty() ? channel->output
                                                                       : juce::String (words::inspector::texts::master));

            // A track, a bus or a return chooses where its sound goes; a plain folder has no sound.
            const auto chooses = channel->kind != ChannelKind::plainFolder && canChooseOutput (context, track);
            outputButton.setEnabled (chooses);
            outputButton.setTooltip (chooses ? words::inspector::tooltips::whereTheSoundGoes : words::shared::whereTheSoundGoes);

            // A track's instrument; or a button that asks for one while the track's notes make no sound.
            const auto instrument = getInstrument (context, track);
            instrumentButton.setEnabled (canHoldInstrument (context, track));
            instrumentButton.setButtonText (instrument.has_value()     ? instrument->name
                                            : channel->needsInstrument ? juce::String (words::inspector::texts::chooseInstrument)
                                                                       : juce::String (words::inspector::texts::instrument));
            instrumentButton.setTooltip (instrument.has_value() ? words::inspector::tooltips::showsTheInstrumentIn
                                                                : words::inspector::tooltips::addsAnInstrumentWhich);

            const auto effects = getEffects (context, track);
            juce::StringArray names;

            for (const auto& effect : effects)
                names.add (effect.name);

            effectsButton.setButtonText (names.isEmpty() ? juce::String (words::inspector::track::noEffects)
                                                         : juce::String (text::joinList (names)));
            effectsButton.setEnabled (! effects.empty());

            modeBox.setSelectedId ((int) getAutomationMode (context, track) + 1, juce::dontSendNotification);
            const auto lanes = (int) getAutomationLanes (context, track).size();
            lanesButton.setButtonText (lanes == 0 ? juce::String (words::inspector::track::showVolumeLane)
                                                  : juce::String (words::inspector::track::lanes (lanes)));

            refreshSends();
            repaint();
        }

        void refreshSends()
        {
            // A row for every return the track can send to (tracks, buses and returns send; plain folders don't).
            const auto canSend = strip::sendsFrom (channel);
            const auto targets = canSend ? getSendTargets (context, track) : std::vector<SendTarget>();
            const auto changed = sendRows.show (context, track, targets, *this);
            const auto& controls = sendRows.getControls();

            // The same controls: each row's name as its return's is now.
            if (! changed && (rows.size() > (size_t) sendsHeadingIndex) == canSend)
            {
                for (size_t i = 0; i < controls.size(); ++i)
                    rows[(size_t) sendsHeadingIndex + 1 + i].name->setText (words::inspector::track::sendTo (targets[i].name),
                                                                            juce::dontSendNotification);

                return;
            }

            // The rows after the heading: a row for each return, then the button that makes a new one.
            rows.resize ((size_t) sendsHeadingIndex);

            if (canSend)
            {
                addRow (words::inspector::rows::sends, nullptr);

                for (size_t i = 0; i < controls.size(); ++i)
                    addRow (words::inspector::track::sendTo (targets[i].name), controls[i]);

                addRow ({}, &addSendButton);
            }
            else
            {
                removeChildComponent (&addSendButton);
            }

            // Laid out now, whether the page's size changes or not (a panel taller than the rows keeps it).
            resized();

            if (auto* inspector = findParentComponentOfClass<Inspector>())
                inspector->resized();
        }

        void updateValues() override
        {
            volumeAttachment.update();
            panAttachment.update();
            muteSolo.update();
            sendRows.update();
        }

        void instrumentClicked()
        {
            if (const auto instrument = getInstrument (context, track))
                showDevice (context, commands, *instrument);
            else
                showInstrumentMenu (context, track, instrumentButton);
        }

        CommandBridge& commands;
        ProjectContext& context;
        TrackID track;
        std::optional<Channel> channel;
        juce::TextEditor nameEditor;
        ColourButton colourButton;
        juce::Label kindLabel;
        juce::TextButton outputButton;
        Fader volume { Fader::Direction::horizontal, words::inspector::texts::volume, decibelsToFaderPosition (0.0f) };
        Fader pan { Fader::Direction::horizontal, words::inspector::texts::pan, 0.0 };
        ParameterAttachment volumeAttachment { volume }, panAttachment { pan };
        SwitchRow muteSolo;
        juce::TextButton instrumentButton, effectsButton, lanesButton, addSendButton { words::inspector::texts::send };
        juce::ComboBox modeBox;
        SendControls sendRows { SendControl::Style::row }; // one for each return the track can send to
        int sendsHeadingIndex = 0;
    };

    //==============================================================================
    // Clips: one's name, kind, place and length, whether it plays, and whether it is an alias; an audio clip's gain, pitch
    // and fades. Several share the fields and switches, which act on all of them.
    struct ClipsPage : public Inspector::Page
    {
        ClipsPage (CommandBridge& bridge, ProjectContext& c, std::vector<ClipID> shown)
            : Page (shown.size() == 1 ? words::inspector::texts::clip : words::inspector::texts::clips),
              commands (bridge),
              context (c),
              clips (std::move (shown))
        {
            for (auto* label : { &kindLabel, &trackLabel, &aliasLabel, &fadeInLabel, &fadeOutLabel })
                setUpValueLabel (*label);

            // Where they start and how long they are, their gain and pitch, each changed or set for all of them.
            const auto setUp = [this] (MultiField& field, ClipProperty property, const juce::String& tooltip)
            {
                field.setTooltip (tooltip);
                field.change = [this, property] (double amount) { changeClips (context, clips, property, amount); };
                field.set = [this, property] (double value) { setClipsTo (context, clips, property, value); };
            };

            setUp (startField, ClipProperty::start, words::inspector::texts::whereTheClipsStart);
            startField.format = [this] (double beat) { return describePlace (context, BeatPosition::fromBeats (beat)); };
            startField.parse = [this] (const juce::String& text) -> std::optional<double>
            {
                const auto place = parsePlace (context, text);
                return place.has_value() ? std::optional (place->inBeats()) : std::nullopt;
            };

            setUp (lengthField, ClipProperty::length, words::inspector::texts::howLongTheClips);
            lengthField.format = [this] (double beats) { return describeLength (context, { start, BeatDuration::fromBeats (beats) }); };
            lengthField.parse = [this] (const juce::String& text) -> std::optional<double>
            {
                const auto length = parseLength (context, text, start);
                return length.has_value() ? std::optional (length->inBeats()) : std::nullopt;
            };

            setUp (gainField, ClipProperty::gain, words::inspector::texts::howLoudTheClips);
            gainField.format = [] (double dB) { return formatDecibels (dB); };
            gainField.parse = [] (const juce::String& text) { return parseDecibels (text); };

            setUp (pitchField, ClipProperty::pitch, words::inspector::texts::howFarTheClips);
            pitchField.format = [] (double semitones)
            {
                return units::semitones ((semitones > 0.0 ? "+" : "")
                                         + juce::String (semitones, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."));
            };

            // Their key in the title, as a track's: lit, they play (the owner, 2026-12-20).
            playsKey.setClickingTogglesState (false); // it shows what the song holds
            playsKey.setTooltip (words::inspector::tooltips::playsTheClipsOr);
            playsKey.onClick = [this] { invokeOnClips ("edit.mute"); }; // Mute, one undo step, as the playlist's
            title.addAction (playsKey);
            setButtonIntent (makeUniqueButton, ButtonIntent::act);
            makeUniqueButton.setTooltip (words::inspector::tooltips::makesTheClipsCopies);
            makeUniqueButton.onClick = [this] { invokeOnClips ("clip.makeUnique"); };

            // A name of their own, which the playlist shows over them; none, and each is called after its track.
            setUpNameEditor (nameEditor,
                             [this] (const juce::String& text)
                             {
                                 if (text.trim() != shownName)
                                     renameClips (context, clips, text);
                             });
            nameEditor.setTitle (words::inspector::titles::name);
            nameEditor.setTooltip (words::inspector::tooltips::aNameThePlaylist);

            // The fade shapes are commands, ticked for the shape the clips have.
            for (int i = 0; i < (int) std::size (fadeShapes); ++i)
                shapeBox.addItem (fadeShapes[i].name, i + 1);

            shapeBox.setTitle (words::inspector::titles::fadeShape);
            shapeBox.setTooltip (words::inspector::tooltips::howTheClipsFades);
            shapeBox.onChange = [this]
            {
                if (const auto index = shapeBox.getSelectedId() - 1; juce::isPositiveAndBelow (index, (int) std::size (fadeShapes)))
                    invokeOnClips (fadeShapes[index].command);
            };

            addRow (words::inspector::rows::name, &nameEditor);
            addRow (words::inspector::rows::kind, &kindLabel);
            addRow (words::inspector::rows::track, &trackLabel);
            addRow (words::inspector::rows::starts, &startField);
            addRow (words::inspector::rows::length, &lengthField);
            addRow (words::inspector::rows::alias, &aliasLabel);
            addRow ({}, &makeUniqueButton);
            addRow (words::inspector::rows::gain, &gainField);
            addRow (words::inspector::rows::pitch, &pitchField);
            addRow (words::inspector::rows::fadeIn, &fadeInLabel);
            addRow (words::inspector::rows::fadeOut, &fadeOutLabel);
            addRow (words::inspector::rows::fadeShape, &shapeBox);
            refresh();
        }

        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::clips)
                return false;

            clips = selected.clips;
            setKind (clips.size() == 1 ? words::inspector::texts::clip : words::inspector::texts::clips);
            refresh();
            return true;
        }

        // A command that acts on the selected clips, with these selected.
        void invokeOnClips (const juce::String& id)
        {
            auto& selection = context.getSongSelection();

            if (selection.getClips() != clips)
            {
                selection.clear();

                for (const auto clip : clips)
                    selection.add (clip);
            }

            commands.invoke (id);
        }

        void refresh() override
        {
            std::vector<ClipInfo> infos;

            for (const auto id : clips)
                if (const auto info = getClip (context, id))
                    infos.push_back (*info);

            if (infos.empty())
                return;

            const auto& first = infos.front();
            const auto row = getTrackRow (context, first.track);
            colour = row.has_value() ? std::optional (row->colour) : std::nullopt;
            title.setText (infos.size() == 1 ? (first.name.isNotEmpty() ? first.name : juce::String (words::inspector::clips::clip))
                                             : juce::String (words::inspector::clips::clipCount (infos.size())));

            const auto allAudio =
                std::all_of (infos.begin(), infos.end(), [] (const ClipInfo& info) { return info.kind == ClipType::audio; });
            const auto allMidi =
                std::all_of (infos.begin(), infos.end(), [] (const ClipInfo& info) { return info.kind == ClipType::midi; });
            kindLabel.setText (allMidi    ? words::inspector::clips::midi
                               : allAudio ? words::inspector::clips::audio
                                          : words::inspector::clips::midiAndAudio,
                               juce::dontSendNotification);
            trackLabel.setText (row.has_value() ? row->name : juce::String(), juce::dontSendNotification);

            // Each field the range of the clips' values.
            const auto showRange = [] (MultiField& field, const std::vector<double>& values)
            {
                if (! values.empty())
                    field.show (*std::min_element (values.begin(), values.end()), *std::max_element (values.begin(), values.end()));
            };

            std::vector<double> starts, lengths, gains, pitches;

            for (const auto& info : infos)
            {
                starts.push_back (info.range.getStart().inBeats());
                lengths.push_back (info.range.getLength().inBeats());

                if (const auto audio = getAudioClip (context, info.id))
                {
                    gains.push_back (audio->gain);
                    pitches.push_back (audio->pitch);
                }
            }

            // Stepped by the time signature's beat where the earliest starts, as their text counts (an eighth in 6/8).
            start = BeatPosition::fromBeats (*std::min_element (starts.begin(), starts.end()));
            startField.setStep (getBeatLength (context, start).inBeats());
            lengthField.setStep (getBeatLength (context, start).inBeats());
            showRange (startField, starts);
            showRange (lengthField, lengths);
            showRange (gainField, gains);
            showRange (pitchField, pitches);
            setRowVisible (gainField, allAudio);
            setRowVisible (pitchField, allAudio);
            playsKey.setToggleState (! std::all_of (infos.begin(), infos.end(), [] (const ClipInfo& info) { return info.muted; }),
                                     juce::dontSendNotification);

            const auto linked = std::any_of (infos.begin(), infos.end(), [] (const ClipInfo& info) { return info.linked; });
            aliasLabel.setText (linked ? words::inspector::clips::aliasYes : words::inspector::clips::aliasNo, juce::dontSendNotification);
            setRowVisible (makeUniqueButton, linked);

            // Their own name, if they share one; else nothing, over the name each is called after, or "Several names".
            const auto sameName = std::all_of (infos.begin(), infos.end(), [&first] (const ClipInfo& info)
                                               { return info.name == first.name && info.namedAfterTrack == first.namedAfterTrack; });
            shownName = sameName && ! first.namedAfterTrack ? first.name : juce::String();

            if (! nameEditor.hasKeyboardFocus (true))
            {
                nameEditor.setText (shownName, juce::dontSendNotification);
                nameEditor.setTextToShowWhenEmpty (! sameName              ? juce::String (words::inspector::clips::severalNames)
                                                   : first.namedAfterTrack ? juce::String (words::inspector::clips::tracksName (first.name))
                                                                           : juce::String(),
                                                   getPalette (*this).textMuted);
            }

            // An audio clip's fades, as parts of its length; a MIDI clip has none.
            fadeInLabel.setText (words::inspector::clips::fadeLength (units::percent (juce::roundToInt (first.fadeIn * 100.0))),
                                 juce::dontSendNotification);
            fadeOutLabel.setText (words::inspector::clips::fadeLength (units::percent (juce::roundToInt (first.fadeOut * 100.0))),
                                  juce::dontSendNotification);

            for (auto* fadeRow : std::initializer_list<juce::Component*> { &fadeInLabel, &fadeOutLabel, &shapeBox })
                setRowVisible (*fadeRow, allAudio);

            refreshShape();
            repaint();
        }

        void refreshShape()
        {
            auto ticked = 0;

            for (int i = 0; i < (int) std::size (fadeShapes) && context.getSongSelection().getClips() == clips; ++i)
                if (const auto* command = commands.getRegistry().find (fadeShapes[i].command))
                    if (command->isTicked != nullptr && command->isTicked())
                        ticked = i + 1;

            shapeBox.setSelectedId (ticked, juce::dontSendNotification);
        }

        void updateValues() override
        {
            if (! shapeBox.isPopupActive())
                refreshShape();
        }

        struct FadeShape
        {
            text::Text name;
            const char* command;
            FadeCurve curve; // the curve its command gives the fades
        };

        static constexpr FadeShape fadeShapes[] = { { words::inspector::fadeShapes::linear, "clip.fadeLinear", linearFade },
                                                    { words::inspector::fadeShapes::convex, "clip.fadeConvex", convexFade },
                                                    { words::inspector::fadeShapes::concave, "clip.fadeConcave", concaveFade },
                                                    { words::inspector::fadeShapes::sCurve, "clip.fadeSCurve", sCurveFade } };

        // A fade shape's picture: a fade in across the box, its gain from the bottom to the top as the engine plays it
        // (getFadeGain()).
        static juce::Path drawFadeShape (int shape, juce::Rectangle<float> box)
        {
            constexpr int points = 24;
            const auto curve = fadeShapes[(size_t) juce::jlimit (0, (int) std::size (fadeShapes) - 1, shape)].curve;
            juce::Path picture;

            for (int i = 0; i <= points; ++i)
            {
                const auto along = (float) i / (float) points;
                const juce::Point<float> at { box.getX() + along * box.getWidth(),
                                              box.getBottom() - getFadeGain (curve, along) * box.getHeight() };

                if (i == 0)
                    picture.startNewSubPath (at);
                else
                    picture.lineTo (at);
            }

            return picture;
        }

        CommandBridge& commands;
        ProjectContext& context;
        std::vector<ClipID> clips;
        BeatPosition start; // the earliest clip's, where lengths are counted in bars
        juce::Label kindLabel, trackLabel, aliasLabel, fadeInLabel, fadeOutLabel;
        MultiField startField { context, words::inspector::texts::starts, 0.0, 100000.0, 1.0, words::inspector::texts::moveClips };
        MultiField lengthField {
            context, words::inspector::texts::length, 0.0, 100000.0, 1.0, words::inspector::texts::changeClipLength
        }; // the model keeps a 64th at least
        MultiField gainField { context, words::inspector::texts::gain,          minClipGain, maxClipGain,
                               0.5,     words::inspector::texts::changeClipGain };
        MultiField pitchField { context, words::inspector::texts::pitch,          -maxClipPitch, maxClipPitch,
                                1.0,     words::inspector::texts::changeClipPitch };
        PowerSwitch playsKey { words::inspector::titles::plays };
        juce::TextButton makeUniqueButton { words::inspector::texts::makeUnique };
        PictureList shapeBox { drawFadeShape }; // each shape beside its picture
        juce::TextEditor nameEditor;
        juce::String shownName; // what the name field shows: their own name, if they share one, else nothing
    };

    //==============================================================================
    // Notes selected in the piano roll: where they start, how long they are, their pitch, velocity and MIDI channel, whether
    // they play, and the clip they are in. Several share the fields, which act on all of them, as Bitwig's inspector edits notes.
    struct NotesPage : public Inspector::Page
    {
        NotesPage (CommandBridge& bridge, ProjectContext& c, std::vector<NoteRef> shown)
            : Page (shown.size() == 1 ? words::inspector::texts::note : words::inspector::texts::notes),
              commands (bridge),
              context (c),
              notes (std::move (shown))
        {
            setUpValueLabel (clipLabel);

            const auto setUp = [this] (MultiField& field, NoteProperty property, const juce::String& tooltip)
            {
                field.setTooltip (tooltip);
                field.change = [this, property] (double amount) { changeNotes (context, notes, property, amount); };
                field.set = [this, property] (double value) { setNotesTo (context, notes, property, value); };
            };

            setUp (startField, NoteProperty::start, words::inspector::texts::whereTheNotesStart);
            startField.format = [this] (double beat) { return describePlace (context, BeatPosition::fromBeats (beat)); };
            startField.parse = [this] (const juce::String& text) -> std::optional<double>
            {
                const auto place = parsePlace (context, text);
                return place.has_value() ? std::optional (place->inBeats()) : std::nullopt;
            };

            setUp (lengthField, NoteProperty::length, words::inspector::texts::howLongTheNotes);
            lengthField.format = [this] (double beats) { return describeLength (context, { start, BeatDuration::fromBeats (beats) }); };
            lengthField.parse = [this] (const juce::String& text) -> std::optional<double>
            {
                const auto length = parseLength (context, text, start);
                return length.has_value() ? std::optional (length->inBeats()) : std::nullopt;
            };

            setUp (pitchField, NoteProperty::pitch, words::inspector::texts::theNotesPitchDrag);
            pitchField.format = [] (double pitch) { return getPitchName ((int) std::lround (pitch)); };
            pitchField.parse = [] (const juce::String& text) { return parsePitch (text); };

            setUp (velocityField, NoteProperty::velocity, words::inspector::texts::howHardTheNotes);
            velocityField.format = [] (double velocity) { return juce::String ((int) std::lround (velocity)); };

            setUp (channelField, NoteProperty::channel, words::inspector::texts::theNotesMidiChannel);
            channelField.format = [] (double channel) { return juce::String ((int) std::lround (channel)); };

            // Their key in the title, as a clip's.
            playsKey.setClickingTogglesState (false); // it shows what the song holds
            playsKey.setTooltip (words::inspector::tooltips::playsTheNotesOr);
            playsKey.onClick = [this] { commands.invoke ("edit.mute"); }; // the selected notes, which these are
            title.addAction (playsKey);

            addRow (words::inspector::rows::starts, &startField);
            addRow (words::inspector::rows::length, &lengthField);
            addRow (words::inspector::rows::pitch, &pitchField);
            addRow (words::inspector::rows::velocity, &velocityField);
            addRow (words::inspector::rows::channel, &channelField);
            addRow (words::inspector::rows::clip, &clipLabel);
            refresh();
        }

        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::notes)
                return false;

            notes = selected.notes;
            setKind (notes.size() == 1 ? words::inspector::texts::note : words::inspector::texts::notes);
            refresh();
            return true;
        }

        void refresh() override
        {
            std::vector<NoteData> shown;

            for (const auto ref : notes)
                if (const auto note = getNote (context, ref))
                    shown.push_back (*note);

            if (shown.empty())
                return;

            const auto range = [&shown] (auto&& valueOf)
            {
                auto lowest = valueOf (shown.front()), highest = lowest;

                for (const auto& note : shown)
                {
                    lowest = std::min (lowest, valueOf (note));
                    highest = std::max (highest, valueOf (note));
                }

                return std::pair (lowest, highest);
            };

            const auto [firstStart, lastStart] = range ([] (const NoteData& note) { return note.start.inBeats(); });
            start = BeatPosition::fromBeats (firstStart);
            startField.show (firstStart, lastStart);
            const auto [shortest, longest] = range ([] (const NoteData& note) { return note.length.inBeats(); });
            lengthField.show (shortest, longest);
            const auto [lowest, highest] = range ([] (const NoteData& note) { return (double) note.pitch; });
            pitchField.show (lowest, highest);
            const auto [softest, hardest] = range ([] (const NoteData& note) { return (double) note.velocity; });
            velocityField.show (softest, hardest);
            const auto [firstChannel, lastChannel] = range ([] (const NoteData& note) { return (double) note.channel; });
            channelField.show (firstChannel, lastChannel);

            playsKey.setToggleState (! std::all_of (shown.begin(), shown.end(), [] (const NoteData& note) { return note.muted; }),
                                     juce::dontSendNotification);

            title.setText (shown.size() == 1 ? getPitchName (shown.front().pitch)
                                             : juce::String (words::inspector::notes::noteCount (shown.size())));

            // Their clip's (the first's, of several), in its track's color.
            const auto clip = getNoteClip (context, shown.front().clip);
            colour = clip.has_value() ? std::optional (clip->colour) : std::nullopt;
            clipLabel.setText (clip.has_value() ? clip->name : juce::String(), juce::dontSendNotification);
            repaint();
        }

        CommandBridge& commands;
        ProjectContext& context;
        std::vector<NoteRef> notes;
        BeatPosition start; // the earliest note's, where lengths are counted in bars
        MultiField startField { context, words::inspector::texts::starts, 0.0, 100000.0, 0.25, words::inspector::texts::moveNotes };
        MultiField lengthField {
            context, words::inspector::texts::length, 0.0, 1024.0, 0.25, words::inspector::texts::changeNoteLength
        }; // the model keeps a 64th at least
        MultiField pitchField { context, words::inspector::texts::pitch, 0.0, 127.0, 1.0, words::inspector::texts::transposeNotes };
        MultiField velocityField { context, words::inspector::texts::velocity, 1.0, 127.0, 1.0, words::inspector::texts::changeVelocity };
        MultiField channelField { context, words::inspector::texts::channel, 1.0, 16.0, 1.0, words::inspector::texts::changeChannel };
        PowerSwitch playsKey { words::inspector::titles::plays };
        juce::Label clipLabel;
    };

    //==============================================================================
    // Automation points selected in a lane: the parameter they move, where they are, their value, and how the line after
    // each bends. Several share the fields, which act on all of them.
    struct AutomationPage : public Inspector::Page
    {
        AutomationPage (ProjectContext& c, const ParameterRef& ref, std::vector<int> shown)
            : Page (words::inspector::texts::automation),
              context (c),
              parameter (ref),
              indices (std::move (shown)),
              handle (getParameter (c, ref)),
              target (getAutomationTarget (c, ref))
        {
            setUpValueLabel (parameterLabel);

            positionField.setTooltip (words::inspector::tooltips::whereThePointsAre);
            positionField.format = [this] (double beat) { return describePlace (context, BeatPosition::fromBeats (beat)); };
            positionField.parse = [this] (const juce::String& text) -> std::optional<double>
            {
                const auto place = parsePlace (context, text);
                return place.has_value() ? std::optional (place->inBeats()) : std::nullopt;
            };
            positionField.change = [this] (double amount)
            { moveAutomationPoints (context, parameter, indices, BeatDuration::fromBeats (amount), 0.0f); };
            positionField.set = [this] (double value)
            { moveAutomationPoints (context, parameter, indices, BeatDuration::fromBeats (value - earliest), 0.0f); };

            // The field holds the points' positions along the control's travel, so that a drag or a scroll moves them evenly
            // along it, as their lane does; it shows and takes them in the parameter's own units.
            valueField.setTooltip (words::inspector::tooltips::thePointsValueDrag);
            // A plug-in's as it writes and reads them, asked of its helper without waiting (known bug 166): the field shows its
            // text again once it has come, and sets a value typed once the plug-in has read it.
            valueField.format = [this] (double position)
            {
                return formatParameterText (handle, getParameterKind(), fromControlPosition (handle.getRange(), (float) position),
                                            [safeField = juce::Component::SafePointer<MultiField> (&valueField)]
                                            {
                                                if (safeField != nullptr)
                                                    safeField->updateText();
                                            });
            };
            valueField.parse = [this] (const juce::String& text) { return parseValue (text); };
            valueField.change = [this] (double amount)
            { moveAutomationPoints (context, parameter, indices, {}, toFloat (amount, noNumber)); };
            valueField.set = [this] (double position)
            { setAutomationPointPositions (context, parameter, indices, toFloat (position, noNumber)); };

            if (handle.readsTextLater())
                valueField.parseLater = [this] (const juce::String& text, std::function<void (std::optional<double>)> then)
                {
                    parseParameterText (
                        valueField, handle, getParameterKind(), text,
                        [then = std::move (then), range = handle.getRange()] (std::optional<float> value)
                        { then (value.has_value() ? std::optional ((double) toControlPosition (range, *value)) : std::nullopt); });
                };

            curveField.setTooltip (words::inspector::tooltips::howTheLineAfter);
            curveField.format = [] (double bend) { return juce::String (units::percent (juce::roundToInt (bend * 100.0))); };
            curveField.parse = [] (const juce::String& text) -> std::optional<double>
            {
                const auto read = text.containsAnyOf ("0123456789") ? readFiniteDouble (text) : std::nullopt;
                return read.has_value() ? std::optional (*read / 100.0) : std::nullopt;
            };
            curveField.change = [this] (double)
            { setAutomationCurves (context, parameter, indices, toFloat (curveField.getValue(), noNumber)); };
            curveField.set = [this] (double value) { setAutomationCurves (context, parameter, indices, toFloat (value, noNumber)); };

            addRow (words::inspector::rows::parameter, &parameterLabel);
            addRow (words::inspector::rows::position, &positionField);
            addRow (words::inspector::rows::value, &valueField);
            addRow (words::inspector::rows::curve, &curveField);
            refresh();
        }

        // Other points of the same parameter (another parameter's have another handle).
        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::automation || selected.parameter != parameter)
                return false;

            indices = selected.points;
            refresh();
            return true;
        }

        // A value as the parameter's lane and control show it, and one typed so, as the position along the travel it is at.
        ParameterKind getParameterKind() const { return target.has_value() ? target->kind : ParameterKind::other; }

        std::optional<double> parseValue (const juce::String& text) const
        {
            const auto value = parseParameterText (handle, getParameterKind(), text);
            return value.has_value() ? std::optional ((double) toControlPosition (handle.getRange(), *value)) : std::nullopt;
        }

        void refresh() override
        {
            const auto points = getAutomationPoints (context, parameter);
            std::vector<AutomationPoint> shown;

            for (const auto index : indices)
                if (juce::isPositiveAndBelow (index, (int) points.size()))
                    shown.push_back (points[(size_t) index]);

            if (shown.empty())
                return;

            const auto range = [&shown] (auto&& valueOf)
            {
                auto lowest = valueOf (shown.front()), highest = lowest;

                for (const auto& point : shown)
                {
                    lowest = std::min (lowest, valueOf (point));
                    highest = std::max (highest, valueOf (point));
                }

                return std::pair (lowest, highest);
            };

            const auto [first, last] = range ([] (const AutomationPoint& point) { return point.beat.inBeats(); });
            earliest = first;
            positionField.show (first, last);
            const auto [lowest, highest] = range ([] (const AutomationPoint& point) { return (double) point.position; });
            valueField.show (lowest, highest);
            const auto [least, most] = range ([] (const AutomationPoint& point) { return (double) point.curve; });
            curveField.show (least, most);

            const auto name = target.has_value()
                                  ? juce::String (words::inspector::automation::parameterOfDevice (target->deviceName, target->name))
                                  : handle.getName();
            parameterLabel.setText (name, juce::dontSendNotification);
            title.setText (shown.size() == 1 ? juce::String (words::inspector::automation::point)
                                             : juce::String (words::inspector::automation::points (shown.size())));

            if (const auto row = target.has_value() ? getTrackRow (context, target->track) : std::nullopt)
                colour = row->colour;

            repaint();
        }

        ProjectContext& context;
        const ParameterRef parameter;
        std::vector<int> indices;
        const ParameterHandle handle;
        const std::optional<AutomationTarget> target;
        double earliest = 0.0; // the earliest point's beat
        juce::Label parameterLabel;
        MultiField positionField { context, words::inspector::texts::position,
                                   0.0,     100000.0,
                                   0.25,    words::inspector::texts::moveAutomationPoints };
        MultiField valueField {
            context, words::inspector::texts::value, 0.0, 1.0, 0.01, words::inspector::texts::moveAutomationPoints
        }; // along the travel
        MultiField curveField { context, words::inspector::texts::curve, -1.0, 1.0, 0.01, words::inspector::texts::bendAutomation };
    };

    //==============================================================================
    // A section: its name, color, place, length, energy and tip.
    struct SectionPage : public Inspector::Page
    {
        SectionPage (ProjectContext& c, SectionID id)
            : Page (words::inspector::texts::section),
              context (c),
              section (id),
              colourButton (words::inspector::texts::color)
        {
            setUpNameEditor (nameEditor,
                             [this] (const juce::String& text)
                             {
                                 if (const auto shown = getSongSection (context, section); shown.has_value() && text != shown->name)
                                     renameSection (context, section, text);
                             });
            nameEditor.setTitle (words::inspector::titles::name);
            nameEditor.setTooltip (words::inspector::tooltips::theSectionsNameType);
            colourButton.setTooltip (words::inspector::tooltips::theSectionsColorBehind);
            colourButton.onClick = [this]
            {
                showColourMenu (colourButton, colourButton.colour,
                                [&projectContext = context, shownSection = section] (TrackColourKey chosen)
                                { setSectionColour (projectContext, shownSection, chosen); });
            };

            for (auto* label : { &startLabel, &lengthLabel, &energyLabel, &tipLabel })
                setUpValueLabel (*label);

            tipLabel.setJustificationType (juce::Justification::topLeft);
            addRow (words::inspector::rows::name, &nameEditor);
            addRow (words::inspector::rows::color, &colourButton);
            addRow (words::inspector::rows::starts, &startLabel);
            addRow (words::inspector::rows::length, &lengthLabel);
            addRow (words::inspector::rows::energy, &energyLabel);
            addRow (words::inspector::rows::tip, &tipLabel, tipLines * controlHeight);
            refresh();
        }

        bool take (const Inspector::Target& selected) override
        {
            if (selected.kind != Inspector::Target::Kind::section)
                return false;

            section = selected.section;
            refresh();
            return true;
        }

        void refresh() override
        {
            const auto shown = getSongSection (context, section);

            if (! shown.has_value())
                return;

            title.setText (shown->name);
            colour = shown->colour;
            colourButton.colour = shown->colour;
            colourButton.repaint();

            if (! nameEditor.hasKeyboardFocus (true))
                nameEditor.setText (shown->name, juce::dontSendNotification);

            startLabel.setText (describePlace (context, shown->range.getStart()), juce::dontSendNotification);
            lengthLabel.setText (describeLength (context, shown->range), juce::dontSendNotification);
            energyLabel.setText (words::inspector::section::energy (units::percent (juce::roundToInt (shown->energy * 100.0f))),
                                 juce::dontSendNotification);
            tipLabel.setText (shown->tip.isNotEmpty() ? shown->tip : juce::String (words::inspector::texts::noTip),
                              juce::dontSendNotification);
            repaint();
        }

        ProjectContext& context;
        SectionID section;
        juce::TextEditor nameEditor;
        ColourButton colourButton;
        juce::Label startLabel, lengthLabel, energyLabel, tipLabel;
    };

    //==============================================================================
    // With nothing selected, the song: its tempo, time signature, key, length, tracks and sections.
    struct SongPage : public Inspector::Page
    {
        explicit SongPage (ProjectContext& c)
            : Page (words::inspector::texts::song),
              context (c)
        {
            title.setText (words::inspector::labels::song);

            for (auto* label : { &tempoLabel, &signatureLabel, &lengthLabel, &tracksLabel, &sectionsLabel, &hintLabel })
                setUpValueLabel (*label);

            // The key the chord lane's chords are in, from the song's start (a change of key further on is the lane's).
            setButtonIntent (keyButton, ButtonIntent::open);
            keyButton.setTitle (words::inspector::titles::key);
            keyButton.setTooltip (words::inspector::tooltips::theSongsKeyThe);
            keyButton.onClick = [this]
            {
                auto& projectContext = context;
                getKeyChoiceMenu (getLaneKeyAt (context, {}), [&projectContext] (Key key) { setLaneKey (projectContext, {}, key); })
                    .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&keyButton));
            };

            hintLabel.setText (words::inspector::labels::selectATrackClips, juce::dontSendNotification);
            hintLabel.setJustificationType (juce::Justification::topLeft);
            addRow (words::inspector::rows::tempo, &tempoLabel);
            addRow (words::inspector::rows::time, &signatureLabel);
            addRow (words::inspector::rows::key, &keyButton);
            addRow (words::inspector::rows::length, &lengthLabel);
            addRow (words::inspector::rows::tracks, &tracksLabel);
            addRow (words::inspector::rows::sections, &sectionsLabel);
            addRow ({}, &hintLabel, 2 * controlHeight);
            refresh();
        }

        void refresh() override
        {
            tempoLabel.setText (describeSongTempo(), juce::dontSendNotification);
            const auto signature = getTimeSignature (context).value_or (TimeSignature {});
            signatureLabel.setText (juce::String (signature.numerator) + "/" + juce::String (signature.denominator),
                                    juce::dontSendNotification);
            keyButton.setButtonText (describeKey (getLaneKeyAt (context, {})));
            lengthLabel.setText (describeLength (context, { BeatPosition(), getTimelineEnd (context) }), juce::dontSendNotification);
            tracksLabel.setText (juce::String ((int) getAllPlaylistTracks (context).size()), juce::dontSendNotification);
            sectionsLabel.setText (juce::String ((int) getSongSections (context).size()), juce::dontSendNotification);
        }

        // The song's tempo, "120 BPM"; or, while it changes along the song (the tempo lane), how far: "50 to 260 BPM".
        juce::String describeSongTempo() const
        {
            const auto tempos = getTempoChanges (context);

            if (tempos.size() <= 1)
                return formatTempo (getTempoHandle (context).getValue());

            const auto [lowest, highest] = std::minmax_element (tempos.begin(), tempos.end(),
                                                                [] (const TempoChange& a, const TempoChange& b) { return a.bpm < b.bpm; });
            return units::tempo (units::range (formatTempoValue (lowest->bpm), formatTempoValue (highest->bpm)));
        }

        ProjectContext& context;
        juce::Label tempoLabel, signatureLabel, lengthLabel, tracksLabel, sectionsLabel, hintLabel;
        juce::TextButton keyButton;
    };
} // namespace

//==============================================================================
Inspector::Inspector (CommandBridge& bridge, ProjectContext& projectContext)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 10.0),
      commands (bridge),
      context (projectContext)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::inspector::titles::inspector);
    view.setTitle (words::inspector::titles::properties); // what a screen reader says as the keys go to it, to scroll it
    view.setScrollBarsShown (true, false);
    view.setScrollBarThickness (6);
    addAndMakeVisible (view);
    context.addListener (this);
    context.getSongSelection().addChangeListener (this);
    showTarget();
}

Inspector::~Inspector()
{
    context.getSongSelection().removeChangeListener (this);
    context.removeListener (this);
}

juce::String Inspector::getShown() const
{
    return page != nullptr ? page->kind : juce::String();
}

Inspector::Target Inspector::getTarget() const
{
    if (! context.hasProject())
        return {};

    const auto& selection = context.getSongSelection();

    // Notes and automation points are selected on their own, with nothing else.
    if (auto notes = selection.getNotes(); ! notes.empty())
        return { .kind = Target::Kind::notes, .notes = std::move (notes) };

    if (auto points = selection.getSelectedAutomationPoints(); points.parameter.isValid() && ! points.indices.empty())
        return { .kind = Target::Kind::automation, .parameter = points.parameter, .points = std::move (points.indices) };

    if (auto clips = selection.getClips(); ! clips.empty())
        return { .kind = Target::Kind::clips, .clips = std::move (clips) };

    if (const auto sections = selection.getSections(); ! sections.empty())
        return { .kind = Target::Kind::section, .section = sections.front() };

    // A device's track (the master's has none here: the Devices view shows it).
    if (const auto devices = selection.getDevices(); ! devices.empty())
        if (const auto channel = getDeviceChannel (context, devices.front()); channel.has_value() && channel->isValid())
            return { .kind = Target::Kind::track, .track = *channel };

    if (const auto tracks = selection.getTracks(); ! tracks.empty() && getChannel (context, tracks.front()).has_value())
        return { .kind = Target::Kind::track, .track = tracks.front() };

    return { .kind = Target::Kind::song };
}

void Inspector::showTarget()
{
    if (! isInSight (*this))
    {
        stale = true;
        return;
    }

    const auto wasStale = std::exchange (stale, false);
    const auto target = getTarget();

    if (target == shown && page != nullptr)
    {
        // The song may have changed while it couldn't be seen.
        if (wasStale)
        {
            page->refresh();
            layOutPage();
        }

        return;
    }

    // A page of the same kind takes what is selected now (another track, a rubber band's notes, clips or points, more at each
    // turn of the drag), rather than being made anew; but not while one of its controls is in the middle of an edit (a name
    // typed, a field dragged), which would go on to act on the items selected now.
    if (page != nullptr && ! page->hasKeyboardFocus (true) && ! page->isMouseButtonDown (true) && page->take (target))
    {
        // Another track or section at its top, as a page made for it shows it; clips, notes or points that a rubber band
        // selects more of at each turn of its drag stay where they were scrolled.
        if (target.kind == Target::Kind::track || target.kind == Target::Kind::section)
            view.setViewPosition (0, 0);

        shown = target;
        resized();
        return;
    }

    shown = target;
    view.setViewedComponent (nullptr, false);
    page = nullptr;

    switch (shown.kind)
    {
        case Target::Kind::track:
            page = std::make_unique<TrackPage> (commands, context, shown.track);
            break;
        case Target::Kind::clips:
            page = std::make_unique<ClipsPage> (commands, context, shown.clips);
            break;
        case Target::Kind::notes:
            page = std::make_unique<NotesPage> (commands, context, shown.notes);
            break;
        case Target::Kind::automation:
            page = std::make_unique<AutomationPage> (context, shown.parameter, shown.points);
            break;
        case Target::Kind::section:
            page = std::make_unique<SectionPage> (context, shown.section);
            break;
        case Target::Kind::song:
            page = std::make_unique<SongPage> (context);
            break;
        case Target::Kind::none:
        default:
            break;
    }

    if (page != nullptr)
    {
        view.setViewedComponent (page.get(), false);
        addAndMakeVisible (page->title); // over the rows, which scroll under it
    }

    resized();
}

void Inspector::layOutPage()
{
    if (page != nullptr)
    {
        const auto width = std::max (1, view.getWidth() - view.getScrollBarThickness());
        page->setSize (width, std::max (view.getHeight(), page->getPreferredHeight (width)));
    }

    repaint(); // the title's colour mark
}

void Inspector::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);

    // The color of what it shows as its mark beside its title, as a track's header has its track's down its left: as tall as
    // the name, in the room before it.
    if (page != nullptr && page->colour.has_value())
        drawTrackMark (
            g, getLook (*this), getPalette (*this),
            { .area = getTitleRow().withTrimmedLeft (TrackStrip::margin).withWidth (TrackStrip::width).reduced (0, Space::s).toFloat(),
              .colour = getTrackHue (*page->colour, *this),
              .ground = getPalette (*this).surface });
}

void Inspector::resized()
{
    // The page's title over its rows, which scroll under it: a title as the left panel's views have (ViewTitle), its name as
    // far in, as tall and in the same text, the panel's X where their actions are.
    auto area = getLocalBounds();
    area.removeFromTop (SideBar::titleHeight + Space::xs);

    if (page != nullptr)
        page->title.setBounds (getTitleRow().withTrimmedRight (std::max (SideBar::titlePadding, titleRoom)));

    view.setBounds (area);
    layOutPage();
}

juce::Rectangle<int> Inspector::getTitleRow() const
{
    return getLocalBounds().withHeight (SideBar::titleHeight);
}

void Inspector::setTitleRoom (int room)
{
    if (std::exchange (titleRoom, room) != room)
        resized();
}

void Inspector::projectChanged()
{
    page = nullptr; // another project's items can have the same IDs
    showTarget();
}

void Inspector::songChanged (const SongChanges& changes)
{
    if (changes.isLoopAlone())
        return; // nothing it shows is of the loop

    // What it shows may be gone, or changed.
    showTarget();

    if (! stale && page != nullptr
        && (changes.tracks || changes.clips || changes.sections || changes.chords || changes.devices || changes.automation
            || changes.tempo))
    {
        page->refresh();
        layOutPage();
    }
}

void Inspector::changeListenerCallback (juce::ChangeBroadcaster*)
{
    showTarget();
}

void Inspector::showWhereStale()
{
    if (stale && isInSight (*this))
        showTarget();
}

void Inspector::tick()
{
    if (page != nullptr)
        page->updateValues();
}
} // namespace phazite::ui
