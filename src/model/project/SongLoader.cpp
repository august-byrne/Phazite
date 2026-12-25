// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongLoader.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/automation/internal/Automation.h"
#include "model/base/Json.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/Devices.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/ModulationValue.h"
#include "model/base/internal/SavedValues.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksOutside.h"
#include "model/base/internal/TracksValue.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/internal/Parameters.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/internal/SoundLoops.h"
#include "model/project/internal/Project.h"

#include <PhaziteText/model-project.h>
#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace phazite
{
namespace projectWords = ::phazite::text::model::project;

namespace
{
    std::atomic<int> loaderRuns { 0 }; // countLoaderRuns()

    namespace consistent
    {
        using xml::NameID;

        // The view of a NodeRef, which the readers take (each instantiated for NodeView and ElementTree: ElementView.h).
        const NodeView& view (const NodeRef& element) noexcept
        {
            return element;
        }

        bool isKnown (const NodeView& element)
        {
            return element.isKnown();
        }

        // Where each element goes, as getPlaces() has it, by the names' numbers.
        bool belongsIn (NameID parent, NameID child)
        {
            static const auto places = []
            {
                std::unordered_map<NameID, std::vector<NameID>> table;
                const auto& names = schema::getNameTable();

                for (const auto& [parentName, children] : schema::getPlaces())
                    for (const auto& childName : children)
                        table[names.find (parentName.toRawUTF8())].push_back (names.find (childName.toRawUTF8()));

                return table;
            }();

            const auto found = places.find (parent);
            return found != places.end() && std::find (found->second.begin(), found->second.end(), child) != found->second.end();
        }

        // The IDs a song gives stay well below where counting them on would overflow (Schema.h): every ID below maxID (2^62);
        // and where an ID or the next ID reaches renumberMark (3 * 2^60), every ID at or past maxCountedID (2^61) given anew,
        // what names it following, counted on from below maxCountedID. Any other song keeps its IDs and its next ID.
        constexpr auto maxID = schema::maxID;
        constexpr auto maxCountedID = schema::maxCountedID;

        bool isHexID (const Held& value, int digits)
        {
            return value.isText() && schema::isVersionsID (value.text(), digits);
        }

        // Whether a number's text is the one Phazite writes for the number it reads as (SongText.h: writeValue()), told from
        // the text alone, without writing the number, for the forms nearly every number of a song has: a whole number's
        // digits (up to 15, no leading zero, not "-0"); or a decimal from 0.001 up, of up to six significant digits, no
        // exponent, no leading or trailing zero, which Phazite writes as it is, as a float's fewest digits or in 15 (a float
        // holds about seven, so no other text of six or fewer reads as the same float, and none shorter). Anything else is
        // left to isSameValue().
        bool isPlainlyAsWritten (std::string_view text)
        {
            const auto isDigit = [] (char c) { return c >= '0' && c <= '9'; };
            size_t i = text.starts_with ('-') ? 1 : 0;
            const auto wholeStart = i;

            while (i < text.size() && isDigit (text[i]))
                ++i;

            const auto wholeDigits = i - wholeStart;
            const auto belowOne = wholeDigits == 1 && text[wholeStart] == '0';

            if (wholeDigits == 0 || wholeDigits > 15 || (wholeDigits > 1 && text[wholeStart] == '0'))
                return false;

            if (i == text.size())
                return ! (belowOne && wholeStart == 1); // "-0" is written "0"

            if (text[i] != '.' || text.back() == '0')
                return false;

            const auto fractionStart = ++i;

            while (i < text.size() && isDigit (text[i]))
                ++i;

            const auto fractionDigits = i - fractionStart;

            if (i != text.size() || fractionDigits == 0)
                return false;

            if (! belowOne)
                return wholeDigits + fractionDigits <= 6;

            const auto zeros = text.find_first_not_of ('0', fractionStart) - fractionStart;
            return zeros <= 2 && fractionDigits - zeros <= 6;
        }

        bool isPlainlyAsWritten (const Held& value)
        {
            std::optional<std::string> buffer;
            const auto text = value.unescaped (buffer); // a file's text's bytes as they are (Held.h)
            return text.has_value() && isPlainlyAsWritten (*text);
        }

        // A number within its range: brought in, made whole, or for what is no finite number, its fallback (or none); and
        // held as Phazite writes it (SongText.h: writeValue()), so that a number another tool wrote otherwise ("120.0",
        // "0.7943282127380371") is the same value as the song's own, which the versions' changes and the project's
        // comparison with its saved copy compare as text.
        void keepInRange (NodeRef element, const schema::Name& property, const schema::Range& range)
        {
            const auto held = element[property];
            const auto number = held.number();

            if (! number.has_value() || ! std::isfinite (*number))
            {
                if (range.fallback.has_value())
                    element.setProperty (property, range.whole ? juce::var ((juce::int64) *range.fallback) : juce::var (*range.fallback));
                else
                    element.removeProperty (property);

                return;
            }

            const auto kept = keepRanged (*number, range); // SongText.h: the readers' rule too

            if (const auto value = range.whole ? juce::var ((juce::int64) kept) : juce::var (kept);
                ! juce::exactlyEqual (kept, *number) || ! (isPlainlyAsWritten (held) || isSameValue (held, value)))
                element.setProperty (property, value);
        }

        // Whether a number lies outside its range, made whole first where it is a whole one (a number that is none isn't).
        bool isOutside (const Held& value, const schema::Range& range)
        {
            const auto number = value.number();

            return number.has_value() && std::isfinite (*number) && isOutsideRange (*number, range);
        }

        bool isAmong (const juce::Identifier& property, const std::vector<const schema::PropertyDescription*>& list)
        {
            for (const auto* each : list)
                if (each->getName() == property)
                    return true;

            return false;
        }

        // Whether a property holds a number Schema.h writes down, which a reader takes as a double: one Schema.h gives a range,
        // a device's or a modulator's value set by hand (VALUES), a point's position; or numbers separated by spaces
        // (inList, Form::numbers): a step sequencer's steps, the sampler's slices.
        bool holdsNumbers (const NodeView& element, const juce::Identifier& type, const juce::Identifier& property, bool& inList,
                           const schema::Tables& tables)
        {
            const auto& described = tables.on (type);
            inList = isAmong (property, described.lists);

            if (inList || element.hasType (schema::VALUES) || (element.hasType (schema::POINT) && property == schema::pointValue))
                return true;

            return isAmong (property, described.ranged);
        }

        // The names of the properties that hold or name an ID of the song's (schema::holdsID(), namesID()), which their
        // elements' types then tell apart.
        bool mayHoldID (const juce::Identifier& property)
        {
            return schema::getTables().mayHoldID (property);
        }

        // An ID as Phazite writes one: its whole number, its digits alone, the first not 0.
        bool isWrittenAsPhazitesID (std::string_view text)
        {
            return ! text.empty() && text.size() <= 19 && text.front() != '0'
                   && std::all_of (text.begin(), text.end(), [] (char c) { return c >= '0' && c <= '9'; });
        }

        // A number of a list within its range (Schema.h, Form::numbers): a step sequencer's steps from -1 to 1, 0 for what is
        // no finite number; the sampler's slices from 0 to 1, without what is none. One within it stays as it is written.
        void keepListInRange (NodeRef element, const schema::PropertyDescription& property, double low, double high,
                              std::optional<double> none)
        {
            if (! element.hasProperty (property))
                return;

            auto numbers = juce::StringArray::fromTokens (element[property].text(), " ", {});
            auto changed = false;

            for (auto i = numbers.size(); --i >= 0;)
            {
                if (numbers[i].isEmpty())
                    continue;

                const auto number = readValueNumber (juce::var (numbers[i]));
                const auto finite = number.has_value() && std::isfinite (*number);

                if (finite && *number >= low && *number <= high)
                    continue;

                changed = true;

                if (! finite && ! none.has_value())
                    numbers.remove (i);
                else
                    numbers.set (i, juce::String (finite ? juce::jlimit (low, high, *number) : *none));
            }

            if (changed)
                element.setText (property, numbers.joinIntoString (" "));
        }

        // The switches of each type (Project.h: getSwitchProperties()), by their elements' numbers.
        const std::vector<const SwitchProperty*>& getSwitchesOf (NameID type)
        {
            static const auto switchesByType = []
            {
                std::unordered_map<NameID, std::vector<const SwitchProperty*>> table;

                for (const auto& each : getSwitchProperties())
                    table[each.type->getNameID()].push_back (&each);

                return table;
            }();

            static const std::vector<const SwitchProperty*> none;
            const auto found = switchesByType.find (type);
            return found != switchesByType.end() ? found->second : none;
        }

        // One walk through the song's elements, before anything reads a number of it, with what other tools write in forms of
        // their own: each number whose exponent JUCE's reader would overflow (Json.h: hasExponentTooLongToRead(); known bug
        // 170) the same number in a text it reads, past every double's or 0, which the ranges then take as no finite number
        // (a name that reads as such a number stays); and each switch and ID as Phazite writes it, where another tool wrote it
        // otherwise ("true", "false", "12.0"), as the song plays it (a switch as juce::var reads it, an ID as readID() does),
        // so that the versions, which compare text, see no change where there is none (known bug 179); and each list's
        // numbers within their range. What Phazite wrote stays as it is.
        void keepTexts (NodeRef element, bool exponentsOnly, const schema::Tables& tables)
        {
            const auto type = element.getType();

            for (auto i = element.getNumProperties(); --i >= 0;)
            {
                const auto value = element.getProperty (i);
                std::optional<std::string> buffer;
                const auto unescaped = value.unescaped (buffer); // a file's text (one a pass set is no other form's)

                if (! unescaped.has_value())
                    continue;

                const auto text = *unescaped;
                const auto nameID = element.getPropertyNameID (i);

                // An exponent needs its e: the cheap test first, on its UTF-8 (no other character's bytes are an e's).
                auto inList = false;

                if (text.find_first_of ("eE") != std::string_view::npos
                    && holdsNumbers (element, type, element.getPropertyName (i), inList, tables))
                {
                    const auto written = juce::String::fromUTF8 (text.data(), (int) text.size());
                    auto kept = written;

                    if (inList)
                    {
                        auto numbers = juce::StringArray::fromTokens (written, " ", {});
                        auto changed = false;

                        for (auto& number : numbers)
                            if (const auto readable = makeExponentReadable (number); readable != number)
                            {
                                number = readable;
                                changed = true;
                            }

                        if (changed)
                            kept = numbers.joinIntoString (" ");
                    }
                    else
                    {
                        kept = makeExponentReadable (written);
                    }

                    if (kept != written)
                        element.setPropertyAt (i, kept);
                }
                else if (! exponentsOnly && nameID != xml::unknownName)
                {
                    const auto& property = schema::getIdentifier (nameID);

                    if (mayHoldID (property) && ! isWrittenAsPhazitesID (text)
                        && (schema::holdsID (type, property) || schema::namesID (type, property)
                            || (element.hasType (schema::NOTE) && property == schema::noteID)))
                    {
                        if (const auto id = value.id(); id > 0 && id < maxID)
                            element.setPropertyAt (i, juce::String ((juce::int64) id));
                    }
                }
            }

            for (const auto* each : exponentsOnly ? getSwitchesOf (xml::unknownName) : getSwitchesOf (element.getTypeID()))
            {
                if (! element.hasProperty (*each->property))
                    continue;

                const auto value = element[*each->property];

                if (value.isSwitch() || (value.isText() && (value.equalsText ("1") || value.equalsText ("0"))))
                    continue;

                if (value.isOn())
                    element.setProperty (*each->property, juce::var (true));
                else if (each->offIsNone)
                    element.removeProperty (*each->property);
                else
                    element.setProperty (*each->property, juce::var (false));
            }

            if (! exponentsOnly)
                for (const auto* list : tables.on (type).lists)
                    keepListInRange (element, *list, list->getRange()->low, list->getRange()->high, list->getRange()->fallback);

            for (auto child : element)
                if (isKnown (child))
                    keepTexts (child, exponentsOnly, tables);
        }

        // Whether a text is taken for a full path on some system: this one's (juce::File::isAbsolutePath(): from a
        // separator, or any character and a ':' on Windows), one from a root ("/home/...", "\..."), or a Windows drive's
        // ("C:..."). A ':' anywhere else is part of a file's name, which Linux allows ("Audio/Loop 1:2.wav"). A path from the
        // home folder ("~...") is judged before this.
        bool isFullPath (const juce::String& path)
        {
            return juce::File::isAbsolutePath (path) || path.startsWithChar ('\\') || path.startsWithChar ('/')
                   || (path.length() >= 2 && path[1] == ':');
        }

        // Whether a value is one of a property's words, as Schema.h describes them.
        bool isOneOfWords (const Held& value, const schema::PropertyDescription& property)
        {
            const auto& words = property.getWords();
            return std::any_of (words.begin(), words.end(), [&value] (const char* word) { return value.equalsText (word); });
        }

        // Whether two clips hold the same events: their NOTEs and CONTROLs, each kind in its order, each element alike
        // (ElementView.h: isEquivalent(), as ElementTree::isEquivalentTo() compares).
        bool holdTheSameEvents (const NodeView& a, const NodeView& b)
        {
            const auto isEvent = [] (const NodeView& child) { return child.hasType (schema::NOTE) || child.hasType (schema::CONTROL); };
            auto i = a.begin(), j = b.begin();

            for (;;)
            {
                while (i != a.end() && ! isEvent (*i))
                    ++i;

                while (j != b.end() && ! isEvent (*j))
                    ++j;

                if (i == a.end() || j == b.end())
                    return i == a.end() && j == b.end();

                if (! isEquivalent (*i, *j))
                    return false;

                ++i;
                ++j;
            }
        }

        // An ID written as another was: a device that a lane, a curve or a modulation names is text ("1042"); the other IDs
        // numbers (Schema.h: writeIDLike()).
        juce::var writeIDLike (const Held& old, std::uint64_t id)
        {
            return old.isText() ? juce::var (juce::String ((juce::int64) id)) : juce::var ((juce::int64) id);
        }

        //==============================================================================
        struct Keeper
        {
            xml::Document& document;
            NodeRef song;                 // the Document's song, made consistent in place
            juce::File folder;            // the project's, or none
            bool readInPart = false;      // ReadAs::inPart: what names an ID the song hasn't may lead into what wasn't read
            const schema::Tables& tables; // the description's ranges, words and hexadecimal ids, which a test may change

            // The song's devices, containers and chains, each its own properties alone (DevicesValue.h: readDevicesFields(),
            // which reads no device's values set by hand nor its sounds), read once for the checks of the curves and the MIDI
            // links (keepCurves(), keepMidiLinks()), which find each there by its ID and read none whole.
            SongDevices heldDevices {};

            // The song's tracks and the master, and their order, and its sends, read once for the same checks at the first look
            // that needs them (TracksValue.h: readTracksValue(), readTrackOrder(); SendsValue.h: readSendsValue()), which find a
            // fader's channel and a send among them: a song without curves or links reads none.
            std::optional<SongTracks> heldTracks {};
            TrackOrder heldOrder {};
            SongSends heldSends {};

            // A parameter a curve or a link names, located among the devices and the tracks held (Parameters.h).
            std::optional<FoundParameter> locateHeld (const ParameterRef& parameter)
            {
                if (! heldTracks.has_value())
                {
                    heldTracks = readTracksValue (view (song));
                    heldOrder = readTrackOrder (view (song));
                    heldSends = readSendsValue (view (song));
                }

                return locateParameterWith (
                    parameter, [this] (ModulatorID id) { return readModulatorValueIn (view (song), id); }, heldDevices, *heldTracks,
                    heldOrder.order, heldSends);
            }

            //==============================================================================
            // Each element of a type Phazite knows where Schema.h puts it; one somewhere else goes, with everything in it. One
            // of a type it doesn't know stays as it is (isKnown()).
            void keepPlaces (NodeRef parent)
            {
                for (auto child : parent)
                {
                    if (! isKnown (child))
                        continue;

                    if (child.hasType (schema::TRACK) && ! isOneOfWords (child[schema::trackKind], schema::trackKind))
                        child.setProperty (
                            schema::trackKind,
                            juce::var (child.getChildWithName (schema::TRACK).isValid() ? schema::trackIsFolder : schema::trackIsTrack));

                    const auto belongs =
                        belongsIn (parent.getTypeID(), child.getTypeID())
                        && ! (child.hasType (schema::TRACK) && parent.hasType (schema::TRACK)
                              && ! parent[schema::trackKind].equalsText (schema::trackIsFolder))
                        && ! (child.hasType (schema::CLIP) && ! parent[schema::trackKind].equalsText (schema::trackIsTrack))
                        && ! (child.hasType (schema::CLIP) && ! isOneOfWords (child[schema::clipKind], schema::clipKind))
                        && ! ((child.hasType (schema::NOTE) || child.hasType (schema::CONTROL))
                              && ! parent[schema::clipKind].equalsText (schema::clipIsMidi))
                        && ! (child.hasType (schema::WARP) && ! parent[schema::clipKind].equalsText (schema::clipIsAudio))
                        && ! (child.hasType (schema::CONTROL) && ! isOneOfWords (child[schema::controlKind], schema::controlKind));

                    if (! belongs)
                        child.remove();
                    else
                        keepPlaces (child); // in an element nothing goes in, only what Phazite doesn't know stays
                }
            }

            //==============================================================================
            // Every device of a type Phazite has, and its values set by hand, as every modulator's, of parameters it has,
            // within their ranges. A parameter by its ID, as a device's or a modulator's description finds it (by an index of
            // its own for one of many: the drum sampler's 3,201), or none.
            using FindParameter = std::function<const devices::ParameterInfo*(std::string_view id)>;

            void keepValuesSetByHand (NodeRef element, const FindParameter& find)
            {
                auto values = element.getChildWithName (schema::VALUES);

                for (auto i = values.getNumProperties(); --i >= 0;)
                {
                    const auto saved = values.getProperty (i);
                    const auto* parameter = find (values.getPropertyNameText (i));

                    if (parameter == nullptr)
                    {
                        values.removePropertyAt (i);
                        continue;
                    }

                    if (parameter->unit == devices::Unit::choice && saved.isText())
                    {
                        if (! devices::findChoice (*parameter, saved.text().toStdString()).has_value())
                            values.removePropertyAt (i);

                        continue;
                    }

                    // Held as Phazite writes it, as keepInRange() holds a number: "1.0" or "5e-1" from another tool is the
                    // value Phazite's own file would hold, which the versions compare as text.
                    if (const auto number = saved.number(); ! number.has_value() || ! std::isfinite (*number))
                        values.removePropertyAt (i);
                    else if (const auto kept = devices::constrain (*parameter, (float) *number);
                             ! juce::exactlyEqual ((double) kept, *number) || ! isSameValue (saved, toSavedValue (*parameter, kept)))
                        values.setPropertyAt (i, toSavedValue (*parameter, kept));
                }
            }

            void keepDevices (NodeRef parent)
            {
                for (auto child : parent)
                {
                    if (child.hasType (schema::DEVICE))
                    {
                        const auto type = child[schema::deviceType].text();

                        if (const auto* info = findOwnDevice (type.toStdString()))
                        {
                            keepValuesSetByHand (child,
                                                 [info] (std::string_view id) -> const devices::ParameterInfo*
                                                 {
                                                     const auto index = devices::findParameter (*info, id);
                                                     return index >= 0 ? &info->parameters[(size_t) index] : nullptr;
                                                 });
                        }
                        else if (type == schema::deviceIsPlugin)
                        {
                            if (auto values = child.getChildWithName (schema::VALUES); values.isValid())
                                values.remove(); // a plug-in's are its VALUEs
                        }
                        else
                        {
                            child.remove();
                        }

                        continue;
                    }

                    if (child.hasType (schema::MODULATOR))
                    {
                        if (const auto kind = readModulatorKind (view (child)))
                            keepValuesSetByHand (child,
                                                 [modulator = *kind] (std::string_view id) -> const devices::ParameterInfo*
                                                 {
                                                     const auto index = devices::findModulatorParameter (modulator, id);
                                                     return index >= 0 ? &devices::getModulatorParameters (modulator)[(size_t) index]
                                                                       : nullptr;
                                                 });
                        else
                            child.remove();

                        continue;
                    }

                    if (isKnown (child))
                        keepDevices (child);
                }
            }

            //==============================================================================
            // Every number Schema.h gives a range within it, every word one of its words, and every id written as text one.
            void keepNumbers (NodeRef element)
            {
                // What Schema.h describes on the element's type, looked up once for each element.
                const auto& described = tables.on (element.getType());

                for (const auto* id : described.hexIDs)
                    if (element.hasProperty (*id) && ! isHexID (element[*id], id->getHexDigits()))
                        element.removeProperty (*id);

                for (const auto* property : described.ranged)
                {
                    if (! element.hasProperty (*property))
                        continue;

                    if (const auto& range = *property->getRange(); range.outsideGoes && isOutside (element[*property], range))
                        element.removeProperty (*property); // and what needs it with it (keepMidiLinks())
                    else
                        keepInRange (element, *property, range);
                }

                for (const auto* property : described.worded)
                    if (element.hasProperty (*property) && ! isOneOfWords (element[*property], *property))
                        element.removeProperty (*property);

                for (auto child : element)
                    if (isKnown (child))
                        keepNumbers (child);
            }

            //==============================================================================
            // Every item's ID its own, a note's in its clip; one that isn't, or none, given a new one; and a track whose ID is
            // given anew unfrozen, as a frozen track's file is found by its track's ID (model/mixer/internal/Freeze.h), which
            // may be another's. An alias group's past maxID goes, its clips each alone.
            // Where the song is given its IDs anew (renumbering, Schema.h: mustGiveIDsAnew()), so is every ID at or past
            // maxCountedID below maxID: an item's, a fader's or a VCA's, which what named it then names (renumbered,
            // keepRenumberedNames()); an alias group's, all its clips in the new group (relinked); and a note's, the same new
            // one in each clip of its alias group (linkedNotes), so that its clips keep following each other.
            bool renumbering {};
            std::map<std::uint64_t, std::uint64_t> renumbered {}, relinked {};
            std::map<std::uint64_t, std::map<std::uint64_t, std::uint64_t>> linkedNotes {};

            // The song's next ID (nextID, from 1, as Song::makeID() gives one), the count moved on past it.
            std::uint64_t makeID() { return makeIDIn (song); }

            static std::uint64_t readNextID (const NodeView& root)
            {
                const auto held = root[schema::nextID];
                return held.isNone() ? 0 : (std::uint64_t) held.wholeLarge();
            }

            static std::uint64_t makeIDIn (NodeRef root)
            {
                // From 1, as a song counts (Song::getIDCount()); the count written only where it moves.
                const auto id = std::max ((std::uint64_t) 1, readNextID (root));
                jassert (id < schema::maxID);
                root.setProperty (schema::nextID, juce::var ((juce::int64) (id + 1)));
                return id;
            }

            // The largest ID below a bound that a name names (schema::namesID()), anywhere in the song.
            static std::uint64_t findLargestName (const NodeView& tree, std::uint64_t below)
            {
                std::uint64_t largest = 0;
                const auto type = tree.getType();

                for (int p = 0; p < tree.getNumProperties(); ++p)
                    if (const auto id = tree.getPropertyNameID (p); id != xml::unknownName)
                        if (const auto& property = schema::getIdentifier (id); mayHoldID (property) && schema::namesID (type, property))
                            if (const auto named = tree.getProperty (p).id(); named < below)
                                largest = std::max (largest, named);

                for (const auto child : tree)
                    largest = std::max (largest, findLargestName (child, below));

                return largest;
            }

            // The song stamped with the numbering its IDs are given anew in (Schema.h: idNumbering), made from the song's text as
            // it is before they are (ElementSink.h: writeProjectText()): what they are given depends on that alone, so the same
            // song gets the same IDs and the same stamp, at every opening of its file and every reading of a version of it, and
            // a song given them otherwise another stamp.
            void stampNumbering()
            {
                juce::MemoryOutputStream text;
                writeProjectText (text, view (song));
                const auto hash = juce::SHA256 (text.getData(), text.getDataSize()).toHexString();
                song.setText (schema::idNumbering, hash.substring (0, schema::idNumberingDigits));
            }

            // A note's new ID where it has none of its own after the above (none, one past maxID, or one its clip holds
            // already): in a clip of an alias group, the same in every clip of the group for the note at the same place among
            // its clip's notes with the same old ID (givenInGroups, by the group's link), so that clips that held the same
            // notes still do and stay a group (keepAliasGroups()); clips whose notes differ still differ.
            std::map<std::uint64_t, std::map<std::pair<int, std::uint64_t>, std::uint64_t>> givenInGroups {};

            std::uint64_t giveNoteAnew (const NodeView& clip, int place, std::uint64_t old, std::set<std::uint64_t>& noteIDs)
            {
                std::map<std::pair<int, std::uint64_t>, std::uint64_t>* given = nullptr;

                if (clip.hasType (schema::CLIP) && clip.hasProperty (schema::clipLink))
                {
                    given = &givenInGroups[clip[schema::clipLink].id()];

                    if (const auto found = given->find ({ place, old }); found != given->end() && noteIDs.insert (found->second).second)
                        return found->second;
                }

                const auto made = makeID();
                noteIDs.insert (made);

                if (given != nullptr)
                    given->try_emplace ({ place, old }, made);

                return made;
            }

            bool isToGiveAnew (std::uint64_t id) const { return id == 0 || id >= maxID || (renumbering && id >= maxCountedID); }
            bool isRenumbered (std::uint64_t id) const { return renumbering && id >= maxCountedID && id < maxID; }

            void keepIDs (NodeRef tree, std::set<std::uint64_t>& seen)
            {
                std::optional<std::set<std::uint64_t>> notes; // the clip's notes' IDs, made as a note is first checked one by one

                // A clip's notes' new IDs by their old, where the song is given its IDs anew: its alias group's, or its own.
                // Made only then, and only for a clip with a note to give anew.
                std::optional<std::map<std::uint64_t, std::uint64_t>> ownNotes;

                const auto getNotesGiven = [this, &tree, &ownNotes]() -> std::map<std::uint64_t, std::uint64_t>&
                {
                    if (tree.hasType (schema::CLIP) && tree.hasProperty (schema::clipLink))
                        return linkedNotes[tree[schema::clipLink].id()];

                    if (! ownNotes.has_value())
                        ownNotes.emplace();

                    return *ownNotes;
                };

                // Whether its notes' IDs are each their own already, as nearly every clip's are: found by sorting them, without
                // a set's node for each note.
                std::optional<bool> notesAreTheirOwn;

                const auto areTheirOwn = [this, &tree]
                {
                    std::vector<std::uint64_t> ids;

                    for (const auto child : view (tree))
                    {
                        if (! child.hasType (schema::NOTE))
                            continue;

                        const auto id = child[schema::noteID].id();

                        if (isToGiveAnew (id))
                            return false;

                        ids.push_back (id);
                    }

                    std::sort (ids.begin(), ids.end());
                    return std::adjacent_find (ids.begin(), ids.end()) == ids.end();
                };

                auto notePlace = 0; // the next note's place among the clip's notes

                for (auto child : tree)
                {
                    if (! isKnown (child))
                        continue;

                    if (child.hasType (schema::CLIP) && child.hasProperty (schema::clipLink))
                    {
                        if (const auto link = child[schema::clipLink].id(); link == 0 || link >= maxID)
                        {
                            child.removeProperty (schema::clipLink);
                        }
                        else if (isRenumbered (link))
                        {
                            auto found = relinked.find (link);

                            if (found == relinked.end())
                                found = relinked.emplace (link, makeID()).first;

                            child.setProperty (schema::clipLink, juce::var ((juce::int64) found->second));
                        }
                    }

                    if (child.hasType (schema::NOTE))
                    {
                        const auto place = notePlace++;

                        if (! notesAreTheirOwn.has_value())
                            notesAreTheirOwn = areTheirOwn();

                        if (*notesAreTheirOwn)
                            continue;

                        const auto old = child[schema::noteID].id();
                        auto id = old;

                        if (isRenumbered (old))
                        {
                            auto& notesGiven = getNotesGiven();
                            auto found = notesGiven.find (old);

                            if (found == notesGiven.end())
                                found = notesGiven.emplace (old, makeID()).first;

                            id = found->second;
                        }
                        else if (isToGiveAnew (old))
                        {
                            id = 0;
                        }

                        auto& noteIDs = notes.has_value() ? *notes : notes.emplace();

                        if (id == 0 || ! noteIDs.insert (id).second)
                            id = giveNoteAnew (tree, place, old, noteIDs);

                        if (id != old)
                            child.setProperty (schema::noteID, juce::var ((juce::int64) id));

                        continue;
                    }

                    const auto type = child.getType();

                    for (const auto* property : { &schema::trackID, &schema::channelFader, &schema::channelVCA })
                    {
                        if (! schema::holdsID (type, *property) || (property != &schema::trackID && ! child.hasProperty (*property)))
                            continue;

                        if (const auto id = child[*property].id(); isToGiveAnew (id) || ! seen.insert (id).second)
                        {
                            const auto made = makeID();
                            seen.insert (made);
                            child.setProperty (*property, juce::var ((juce::int64) made));

                            if (isRenumbered (id))
                                renumbered.try_emplace (id, made); // the first of its ID's, as for an ID held twice

                            if (property == &schema::trackID && child.hasType (schema::TRACK))
                                child.removeProperty (schema::trackFrozen);
                        }
                    }

                    if (child.hasChildren()) // no walk, nor the walk's sets, for each controller, point or marker
                        keepIDs (child, seen);
                }
            }

            // Where the song was given its IDs anew: what named one at or past maxCountedID names its new one, or nothing if
            // none had it (then left out as any name of nothing is: keepRouting(), keepNames()). A macro's curve, which
            // names the macro by its ID as its parameter too (model/devices/internal/Parameters.h), has its device followed
            // alone: its parameter then names no macro's value, and the curve goes (keepCurves()), in a file no Phazite
            // writes.
            void keepRenumberedNames (NodeRef tree)
            {
                for (auto child : tree)
                {
                    if (! isKnown (child))
                        continue;

                    const auto type = child.getType();

                    for (int p = 0; p < child.getNumProperties(); ++p)
                    {
                        const auto nameID = child.getPropertyNameID (p);

                        if (nameID == xml::unknownName)
                            continue;

                        if (const auto& property = schema::getIdentifier (nameID);
                            ! mayHoldID (property) || ! schema::namesID (type, property))
                            continue;

                        const auto held = child.getProperty (p);
                        const auto old = held.id();

                        if (! isRenumbered (old))
                            continue;

                        // Nothing's: gone where 0 would say it names none.
                        const auto found = renumbered.find (old);

                        if (const auto* described = schema::getTables().findProperty (type, schema::getIdentifier (nameID));
                            found == renumbered.end() && described != nullptr && described->isZeroForNone())
                        {
                            child.removeProperty (schema::getIdentifier (nameID));
                            --p;
                            continue;
                        }

                        child.setPropertyAt (p, writeIDLike (held, found != renumbered.end() ? found->second : (std::uint64_t) 0));
                    }

                    keepRenumberedNames (child);
                }
            }

            //==============================================================================
            // Where the channels' sound goes, kept as the model keeps it. First what the model never makes: a saved output
            // (Schema.h: trackOutput), none (0) too, on a plain folder, one naming the channel itself or what has no sound
            // (TracksValue.h: isOutputHeld()), and a send that can't be (model/mixer/
            // internal/SoundLoops.h: findSendsRefusedIn(): to a channel the song hasn't, as deleting it takes the sends to
            // it, on or to what has no sound, a channel's second to another). Then each that closes a loop of sound, as the
            // model lets them go (findSoundLoopsIn()). A send that goes takes its ID along, so that what names it goes too
            // (keepNames(), after this). In a song read in part, whose missing tracks and sends another part may hold, an
            // output naming a track that isn't here and every send stay (the versions let go of them once it is whole:
            // removeBrokenReferences()).
            void keepRouting (std::set<std::uint64_t>& items)
            {
                // Most songs' tracks save none of these: they aren't read as values for it.
                const auto elements = listTrackElements (view (song));
                const auto isRouted = [] (const auto& track)
                {
                    return track.hasProperty (schema::trackOutput) || track.hasProperty (schema::trackPadDevice)
                           || track.getChildWithName (schema::SEND).isValid();
                };

                if (std::none_of (elements.begin(), elements.end(), isRouted))
                    return;

                auto tracks = readTracksValue (view (song));
                auto sends = readSendsValue (view (song));
                std::set<std::uint64_t> outputs, sendsGone;

                for (const auto& track : elements)
                {
                    const auto id = readTrackElementID (track);
                    const auto* value = tracks.tracks.find (id.getRaw());

                    if (value == nullptr)
                        continue;

                    if (value->output.isValid() && ! isOutputHeld (tracks, *value)
                        && (! readInPart || tracks.tracks.find (value->output.getRaw()) != nullptr))
                        outputs.insert (id.getRaw());

                    if (value->noOutput && ! value->hasSound())
                        outputs.insert (id.getRaw());
                }

                if (! readInPart)
                    for (const auto send : findSendsRefusedIn (tracks, sends))
                        sendsGone.insert (send.getRaw());

                // What is left, looked through for loops.
                for (const auto id : outputs)
                {
                    auto value = *tracks.tracks.find (id);
                    value.setOutput ({});
                    tracks = withTrack (tracks, std::move (value));
                }

                for (const auto id : sendsGone)
                    sends = withoutSend (sends, DeviceID::fromRaw (id));

                const auto loops = findSoundLoopsIn (tracks, readTrackOrder (view (song)).order, readDevicesFields (view (song)), sends);

                std::set<std::uint64_t> pads;

                for (const auto id : loops.pads)
                    pads.insert (id.getRaw());

                for (const auto id : loops.outputs)
                    outputs.insert (id.getRaw());

                if (! readInPart)
                    for (const auto id : loops.sends)
                        sendsGone.insert (id.getRaw());

                for (const auto& track : elements)
                {
                    const auto id = readTrackElementID (track).getRaw();
                    NodeRef element (document, track.getIndex());

                    if (outputs.contains (id))
                        element.removeProperty (schema::trackOutput);

                    if (pads.contains (id))
                    {
                        element.removeProperty (schema::trackPadDevice);
                        element.removeProperty (schema::trackPad);
                    }

                    for (auto child : element)
                    {
                        if (child.hasType (schema::SEND) && sendsGone.contains (child[schema::sendID].id()))
                        {
                            items.erase (child[schema::sendID].id());
                            child.remove();
                        }
                    }
                }
            }

            // Whether a name says it names none on purpose (Schema.h: zeroForNone).
            static bool saysNone (const juce::Identifier& type, const juce::Identifier& property, const Held& held)
            {
                const auto* described = schema::getTables().findProperty (type, property);
                return described != nullptr && described->isZeroForNone() && isZero (held);
            }

            // What names an item naming one the song has: a lane, a curve and a modulation of what isn't there go, and so does
            // a sidechain or a pad's track's sampler; and one without a text its description says it always holds (a lane's
            // parameter). A name that says it names none stays.
            void keepNames (NodeRef tree, const std::set<std::uint64_t>& items)
            {
                for (auto child : tree)
                {
                    if (! isKnown (child))
                        continue;

                    auto gone = false;
                    const auto type = child.getType();

                    // A text every element of its type holds, without words (Schema.h: always: a lane's parameter), empty or
                    // missing: it names nothing, and goes, in a song read in part too.
                    for (const auto* property : tables.on (type).all)
                        if (property->isAlways() && property->getWords().empty() && child[*property].text().isEmpty())
                            gone = true;

                    // Those that name an ID, listed first, as taking one away moves the others; no list for an element that
                    // names none, as nearly all (a note) don't.
                    const auto namesOne = [&child, &type] (int p)
                    {
                        const auto nameID = child.getPropertyNameID (p);

                        if (nameID == xml::unknownName)
                            return false;

                        const auto& property = schema::getIdentifier (nameID);
                        return mayHoldID (property) && schema::namesID (type, property);
                    };

                    auto anyNamed = false;

                    for (int p = 0; p < child.getNumProperties() && ! anyNamed; ++p)
                        anyNamed = namesOne (p);

                    if (anyNamed)
                    {
                        std::vector<juce::Identifier> properties;

                        for (int p = 0; p < child.getNumProperties(); ++p)
                            if (namesOne (p))
                                properties.push_back (child.getPropertyName (p));

                        for (const auto& property : properties)
                        {
                            if (items.count (child[property].id()) > 0 || readInPart || saysNone (type, property, child[property]))
                                continue;

                            if (child.hasType (schema::LANE) || child.hasType (schema::CURVE) || child.hasType (schema::MODULATES)
                                || child.hasType (schema::MIDILINK))
                                gone = true;
                            else if (property == schema::trackPadDevice)
                                child.removeProperty (schema::trackPad);

                            child.removeProperty (property);
                        }
                    }

                    if (gone)
                        child.remove();
                    else
                        keepNames (child, items);
                }
            }

            //==============================================================================
            // A device that would hear its own track's sound round a loop loses its sidechain, by the model's one rule
            // (model/mixer/internal/SoundLoops.h: findSidechainLoopsIn()), of the song's devices (their own fields alone) read
            // once, and, where one listens to a sidechain, its tracks and sends read once.
            void forgetSidechainLoops()
            {
                const auto devices = readDevicesFields (view (song));
                auto listens = false;

                for (const auto& entry : devices.devices)
                    listens = listens || entry.second.sidechain.isValid();

                if (! listens)
                    return;

                const auto loops = findSidechainLoopsIn (readTracksValue (view (song)), readTrackOrder (view (song)).order, devices,
                                                         readSendsValue (view (song)));

                if (loops.empty())
                    return;

                // A track's DEVICEs, and those in its CONTAINERs' CHAINs.
                const auto forget = [&loops] (NodeRef device)
                {
                    if (device.hasType (schema::DEVICE)
                        && std::find (loops.begin(), loops.end(), readDeviceElementID (view (device))) != loops.end())
                        device.removeProperty (schema::deviceSidechain);
                };

                for (const auto& track : listTrackElements (view (song)))
                {
                    for (auto child : NodeRef (document, track.getIndex()))
                    {
                        forget (child);

                        if (child.hasType (schema::CONTAINER))
                            for (auto chain : child)
                                if (chain.hasType (schema::CHAIN))
                                    for (auto device : chain)
                                        forget (device);
                    }
                }
            }

            //==============================================================================
            // The key no two of a parent's elements may share: the versions' (schema::getElementKey()), but with the device a
            // curve, a lane or a modulation names read as a number, as readID() reads it, so that one device written two ways
            // ("14", "0014") is one parameter. keepTexts() writes most such IDs as Phazite does before this, not one it can't
            // read as an ID, which a song read in part keeps. The versions key their pieces by the text (their test vectors).
            static juce::String readLoadedKey (const NodeView& element)
            {
                const auto byDevice = [&element] (const schema::Name& device, const schema::Name& parameter)
                { return juce::String ((juce::int64) element[device].id()) + "/" + element[parameter].text(); };

                if (element.hasType (schema::CURVE))
                    return byDevice (schema::curveDevice, schema::curveParameter);

                if (element.hasType (schema::LANE))
                    return byDevice (schema::laneDevice, schema::laneParameter);

                if (element.hasType (schema::MODULATES))
                    return byDevice (schema::modulatesDevice, schema::modulatesParameter);

                return schema::getElementKey (element);
            }

            // Whether two of a parent's elements with one key are for another pass: items, whose key is their ID, which keepIDs()
            // makes their own; and curves and MIDI links, of which the first stays that is left once those that name nothing or
            // hold nothing went (keepCurves(), keepMidiLinks()).
            static bool isKeyKeptLater (const juce::Identifier& type)
            {
                return type == schema::CURVE || type == schema::MIDILINK
                       || (type != schema::MASTER && schema::holdsID (type, schema::trackID));
            }

            // No two of a parent's other elements with one key: the first stays.
            void keepKeys (NodeRef tree)
            {
                if (! tree.hasChildren())
                    return; // no set made for each note

                std::set<juce::String> keys;

                for (auto child : tree)
                {
                    if (! isKnown (child))
                        continue;

                    if (! isKeyKeptLater (child.getType()))
                    {
                        if (const auto key = readLoadedKey (child);
                            key.isNotEmpty() && ! keys.insert (child.getType().toString() + "/" + key).second)
                        {
                            child.remove();
                            continue;
                        }
                    }

                    keepKeys (child);
                }
            }

            //==============================================================================
            // Each curve's points at positions along the control's travel, 0 to 1, one without a position, or with one that is no
            // number, left out (0 would be silence on a volume's lane), and a curve that had points and is left without gone;
            // a curve's children of a type Phazite doesn't know left out, so that a curve's points are its children, counted
            // alike by what reads and what edits them (one that held only those stays, without points, as one that never had
            // any); and no curve of a parameter its device hasn't. A plug-in tells its parameters only once it plays: its curves
            // are kept, as its element says it is one, never asked of its instance (a song that belongs to no session, one read
            // from the versions on the history's thread, has none). A chain's crossover is kept while its container isn't split
            // into bands, or while it is the first chain, which have none for now (describeParameter() finds none); and a
            // device's in what wasn't read, which the song that takes it in knows. Of the curves left of one parameter, the first.
            void keepCurves()
            {
                std::set<juce::String> kept;

                for (auto curve : song.getChildWithName (schema::AUTOMATION))
                {
                    if (! curve.hasType (schema::CURVE))
                        continue; // one of a type Phazite doesn't know

                    const ParameterRef parameter { DeviceID::fromRaw (curve[schema::curveDevice].id()),
                                                   curve[schema::curveParameter].text() };
                    const auto* device = heldDevices.find (parameter.device);
                    const auto isChain = device != nullptr && device->form == DeviceValue::Form::chain && device->place.container.isValid();

                    if (! (device != nullptr && device->isPlugin()) && ! locateHeld (parameter).has_value()
                        && ! (isChain && parameter.parameter == schema::crossoverParameter) && ! readInPart)
                    {
                        curve.remove();
                        continue;
                    }

                    auto hadPoints = false;
                    auto numPoints = 0;

                    for (auto point : curve)
                    {
                        if (! point.hasType (schema::POINT))
                        {
                            point.remove(); // one of a type Phazite doesn't know
                            continue;
                        }

                        hadPoints = true;

                        if (const auto number = point[schema::pointValue].number(); ! number.has_value() || ! std::isfinite (*number))
                        {
                            point.remove();
                            continue;
                        }

                        keepInRange (point, schema::pointValue, *schema::pointValue.getRange());
                        ++numPoints;
                    }

                    if ((hadPoints && numPoints == 0) || ! kept.insert (readLoadedKey (curve)).second)
                        curve.remove();
                }
            }

            //==============================================================================
            // Each MIDI link with its controller (one outside what a link takes went: keepNumbers()) and its parameter, a
            // parameter the song has (a plug-in's as its curves are, kept while its element says it is one); and one link of a
            // controller and one of a parameter, the first staying, as after a merge (keepOneMidiLinkEach()).
            void keepMidiLinks()
            {
                auto links = song.getChildWithName (schema::MIDILINKS);

                for (auto link : links)
                {
                    if (! link.hasType (schema::MIDILINK))
                        continue; // one of a type Phazite doesn't know, which stays

                    const auto parameter = readMidiLinkParameterIn (view (song), view (link));
                    const auto* device = heldDevices.find (parameter.device);
                    const auto isThere = readInPart || locateHeld (parameter).has_value() || (device != nullptr && device->isPlugin());

                    if (! link.hasProperty (schema::midiLinkChannel) || ! link.hasProperty (schema::midiLinkNumber) || ! parameter.isValid()
                        || ! isThere)
                        link.remove();
                }

                // The rule the song's value keeps (MidiLinksValue.h: keepOneLinkEach()), on the links as the loader reads them
                // before anything else does: those the rule keeps are those it reads, in their order, less those it lets go (a
                // link equal to one kept before it went: so each kept is the first element alike that is left).
                if (! links.isValid())
                    return;

                const auto kept = keepOneLinkEach (readMidiLinksValue (view (links)));
                size_t next = 0;

                for (auto link : links)
                {
                    if (! link.hasType (schema::MIDILINK))
                        continue;

                    if (next < kept.links.size() && readMidiLinkEntry (view (link)) == kept.links[next])
                        ++next;
                    else
                        link.remove();
                }
            }

            //==============================================================================
            // Every sound file where this computer can look for it without going elsewhere, judged by where its path leads
            // (WholeFile.h: walkPathWithin(), readSongPath()), never by its text alone, stays as it is: a path within the
            // project's folder; one from the user's home folder within it ("~/Music/Kick.wav"); and a full path of this
            // computer's or another's whose rest stays below its root, as Phazite writes one where a file couldn't be copied in
            // (Import.h: copyIntoProject()). One that no Phazite writes is looked for in the project's Audio folder by its
            // name, which the Project view lists as missing until it is found: a network share's, which Windows would connect
            // to as it looks ("\\server\share", "\\?\UNC\..."), and any path that leaves where it starts, by ".." or a root
            // or a drive after "~/" ("~/a/../../..//server/share", "C:/..//server/share", "~/C:/Windows"), which juce::File
            // would make a network path, another drive's or a relative one of (JUCE workaround W66,
            // docs/juce-workarounds.md). And an audio clip without a file goes.
            void keepPath (NodeRef element, int place)
            {
                const auto path = element.getProperty (place).text();

                if (path.isEmpty() || folder == juce::File())
                    return;

                const auto kept = path.startsWithChar ('~') ? isHomePath (path)
                                  : isFullPath (path)       ? isFullPathWithin (path)
                                                            : readSongPath (path, folder) != juce::File();

                if (kept)
                    return;

                const auto name = path.fromLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("\\", false, false);
                // not user text: a path in the project's folder
                element.setPropertyAt (place, "Audio/" + (! name.containsOnly (". ") ? name : juce::String ("missing")));
            }

            // A sampler's instrument, named where it is and never copied in (InstrumentPaths.h), kept by the same rule; one
            // that leads elsewhere, or isn't an SFZ file, is taken off (the sampler names none), as nothing is in the project's
            // folder to find it by its name.
            void keepInstrumentPath (NodeRef element, int place)
            {
                const auto path = element.getProperty (place).text();

                if (path.isEmpty() || folder == juce::File())
                    return;

                // One in a pack by the pack's form, judged by its text alone (the pack may not be here, nor any packs'
                // folder: its load says so).
                const auto kept = path.endsWithIgnoreCase (".sfz")
                                  && (isInPackForm (path)         ? isPackInstrumentPath (path)
                                      : path.startsWithChar ('~') ? isHomePath (path)
                                      : isFullPath (path)         ? isFullPathWithin (path)
                                                                  : readSongPath (path, folder) != juce::File());

                if (! kept)
                    element.removePropertyAt (place);
            }

            void keepPaths (NodeRef tree)
            {
                for (auto child : tree)
                {
                    if (! isKnown (child))
                        continue;

                    if (child.hasType (schema::CLIP))
                    {
                        if (child[schema::clipKind].equalsText (schema::clipIsAudio) && child[schema::clipFile].text().isEmpty())
                        {
                            child.remove();
                            continue;
                        }

                        if (const auto place = child.findPlace (schema::clipFile.getNameID(), {}); place >= 0)
                            keepPath (child, place);
                    }

                    if (child.hasType (schema::SOUNDS))
                    {
                        for (auto p = child.getNumProperties(); --p >= 0;)
                        {
                            if (child.getPropertyNameID (p) == xml::unknownName)
                                continue;

                            if (schema::isSoundFileProperty (child.getPropertyName (p)))
                                keepPath (child, p);
                            else if (schema::isInstrumentFileProperty (child.getPropertyName (p)))
                                keepInstrumentPath (child, p);
                        }
                    }

                    keepPaths (child);
                }
            }

            //==============================================================================
            // Every alias group holding together (Schema.h: clipLink): a clip whose kind, or whose notes and controllers' values
            // (each with every property, in the same order), or, of audio clips, whose file, tempo, pitch, direction or warp
            // markers (AudioClips.h: shareTheSound()), differ from the group's first clip's in the song's order is made a clip of its
            // own, its link removed and what it holds kept; then a group left with one clip loses its link. Last, once
            // every clip that goes has gone (keepPaths()). Not in a song read in part, whose groups' other clips may be in
            // what wasn't read. Clips are compared as values (as ElementTree::isEquivalentTo() compares them: numbers that are
            // the same within JUCE's own tolerance are the same), the group's first against each other, as the check
            // compares them (SongCheck.cpp).
            void collectLinkedClips (const NodeRef& tree, std::map<std::uint64_t, std::vector<NodeRef>>& groups)
            {
                for (auto child : tree)
                {
                    if (! isKnown (child))
                        continue;

                    if (child.hasType (schema::CLIP) && child.hasProperty (schema::clipLink))
                        groups[child[schema::clipLink].id()].push_back (child);
                    else if (child.hasType (schema::TRACKS) || child.hasType (schema::TRACK))
                        collectLinkedClips (child, groups);
                }
            }

            void keepAliasGroups()
            {
                if (readInPart)
                    return;

                std::map<std::uint64_t, std::vector<NodeRef>> groups;
                collectLinkedClips (song, groups);

                for (auto& group : groups)
                {
                    const auto& clips = group.second;
                    auto first = clips.front();
                    auto kept = 1;

                    for (size_t i = 1; i < clips.size(); ++i)
                    {
                        auto clip = clips[i]; // the same element, which loses its link

                        if (clip[schema::clipKind].text() == first[schema::clipKind].text() && holdTheSameEvents (view (first), view (clip))
                            && (! isAudioState (view (first)) || shareTheSound (view (first), view (clip))))
                            ++kept;
                        else
                            clip.removeProperty (schema::clipLink);
                    }

                    if (kept == 1)
                        first.removeProperty (schema::clipLink);
                }
            }

            void keep()
            {
                keepTexts (song, false, tables); // first: before anything reads a number
                keepPlaces (song);
                keepDevices (song);
                keepNumbers (song);
                keepKeys (song); // before the IDs: what goes with a second element (a second TRACKS or MASTER) is nothing to name

                // The song's next ID past what it holds (not past an ID too large to count on from), counted as the song
                // counts them (findLargestID(), findNextID()), then each its own. A song whose IDs reach the mark (Schema.h:
                // renumberMark) is stamped with its new numbering first (idNumbering, stampNumbering()), then counts on from
                // below maxCountedID, its IDs past it given anew, and past every ID a name below it names (a curve of a device
                // deleted, which goes as the song opens: no new ID may become what it names); every merge waiting in it
                // (MERGING) goes, as its record names IDs inside its text, which nothing translates: a merge under way in a
                // file with IDs past the mark is nobody's work.
                const auto saved = song[schema::nextID].id();
                const auto largest = findLargestID (view (song));
                renumbering = mustGiveIDsAnew (largest, saved);

                if (renumbering)
                {
                    stampNumbering();
                    const auto counted = std::max (findLargestID (view (song), maxCountedID), findLargestName (view (song), maxCountedID));
                    song.setProperty (schema::nextID, juce::var ((juce::int64) std::max (counted + 1, saved < maxCountedID ? saved : 0)));

                    for (auto child : song)
                        if (child.hasType (schema::MERGING))
                            child.remove();
                }
                else
                {
                    song.setProperty (schema::nextID, juce::var ((juce::int64) std::max (largest + 1, saved < maxID ? saved : 0)));
                }

                std::set<std::uint64_t> items;
                keepIDs (song, items); // each new one from the song's next ID, which stays past every ID it holds

                if (renumbering)
                    keepRenumberedNames (song);

                keepRouting (items); // what the model refuses: a channel's sound coming back to it
                keepNames (song, items);
                forgetSidechainLoops(); // and a device hearing its own track's sound round a loop
                heldDevices = readDevicesFields (view (song));
                keepCurves();
                keepMidiLinks();
                keepPaths (song);
                keepAliasGroups();
            }
        };

        //==============================================================================
        // What every song has that a file's may lack, once the loader made it consistent, before the song is read: its MASTER,
        // with IDs of the song's count for the master and its fader (made after every ID the loader gave); its count of IDs
        // past every ID it holds; and without the curves of what is gone, which no undo can bring back now (Automation.h:
        // forgetCurvesOfGoneDevices()). Its tempo map's tempo and time signature at its start, where it has none of a kind,
        // are its reader's (TempoMapValue.h: readHeldTempoMap()), and an empty track list is none.
        void complete (xml::Document& document)
        {
            auto song = NodeRef::root (document);

            if (! song.getChildWithName (schema::MASTER).isValid())
            {
                const auto* type = schema::MASTER.getCharPointer().getAddress();
                NodeRef master (document, document.addElement (song.getIndex(), schema::MASTER.getNameID(), type));
                master.setProperty (schema::trackID, juce::var ((juce::int64) Keeper::makeIDIn (song)));
                master.setProperty (schema::channelFader, juce::var ((juce::int64) Keeper::makeIDIn (song)));
            }

            // As a song counts (countIDs()): from 1, past every ID it holds; written only where it moves.
            const auto counted = Keeper::readNextID (song);

            if (const auto next = std::max ((std::uint64_t) 1, std::max (counted, findLargestID (view (song)) + 1)); next != counted)
                song.setProperty (schema::nextID, juce::var ((juce::int64) next));

            forgetCurvesOfGoneDevices (song);
        }
    } // namespace consistent
} // namespace

void makeExponentsReadable (xml::Document& document)
{
    if (! document.isEmpty())
        consistent::keepTexts (NodeRef::root (document), true, schema::getTables());
}

void makeDocumentConsistent (xml::Document& document, const juce::File& projectFolder, ReadAs read, const schema::Tables& tables)
{
    if (document.isEmpty())
        return;

    ++loaderRuns;

    // A version's stand-ins (xml::Node::keptOut, and an element some of whose pieces couldn't be read) are elements of a type
    // the passes don't know while they run, each left as it is with everything in it, as any element of a type Phazite
    // doesn't know; their types are theirs again after.
    std::vector<std::pair<std::uint32_t, xml::NameID>> keptOut;

    for (std::uint32_t i = 0; i < document.getNumNodes(); ++i)
    {
        if ((document.node (i).flags & xml::Node::keptOut) != 0)
        {
            keptOut.emplace_back (i, document.node (i).type);
            document.setType (i, xml::unknownName);
        }
    }

    consistent::Keeper { document, NodeRef::root (document), projectFolder, read == ReadAs::inPart, tables }.keep();

    for (const auto& [element, type] : keptOut)
        document.setType (element, type);
}

std::optional<SongState> loadSong (xml::Document& document, const juce::File& projectFolder, ReadAs read, const schema::Tables& tables)
{
    if (! NodeView::root (document).hasType (schema::PHAZITE))
        return std::nullopt;

    makeDocumentConsistent (document, projectFolder, read, tables);
    return readConsistentSong (document);
}

std::optional<SongState> readConsistentSong (xml::Document& document)
{
    if (! NodeView::root (document).hasType (schema::PHAZITE))
        return std::nullopt;

    consistent::complete (document);
    return readSongElements (NodeView::root (document));
}

std::optional<SongState> readSongText (std::shared_ptr<const juce::MemoryBlock> bytes, const juce::File& projectFolder,
                                       juce::String& whyNot)
{
    auto read = xml::read (std::move (bytes), schema::getNameTable());

    if (read.problem != xml::Problem::none)
    {
        whyNot = read.describe();
        return std::nullopt;
    }

    auto state = loadSong (read.document, projectFolder);

    if (! state.has_value())
        whyNot = projectWords::songFiles::holdsNoSong;

    return state;
}

std::optional<SongState> readSongFile (const juce::File& file, juce::String& whyNot)
{
    auto bytes = std::make_shared<juce::MemoryBlock>();

    if (! file.loadFileAsData (*bytes))
    {
        whyNot = projectWords::songFiles::cantBeRead;
        return std::nullopt;
    }

    return readSongText (std::move (bytes), file.getParentDirectory(), whyNot);
}

bool isNumberWrittenAsPhazite (const juce::var& value)
{
    if (! value.isString())
        return false;

    const auto text = value.toString();
    return consistent::isPlainlyAsWritten (std::string_view (text.toRawUTF8())); // its bytes as they are
}

int countLoaderRuns()
{
    return loaderRuns.load();
}
} // namespace phazite
