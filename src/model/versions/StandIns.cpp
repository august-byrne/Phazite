// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/StandIns.h"
#include "internal/ApplySong.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/Schema.h"

#include <map>

namespace phazite
{
bool StandIn::isIn (const juce::Identifier& songChild) const
{
    const auto prefix = songChild.toString() + ":";
    return path.isEmpty() ? type == songChild : path[0].startsWith (prefix);
}

juce::String orderOf (const juce::Identifier& parentType, const juce::Identifier& type)
{
    const auto isChannel = parentType == schema::TRACK.getName() || parentType == schema::MASTER.getName();

    if (isChannel && (type == schema::DEVICE.getName() || type == schema::CONTAINER.getName()))
        return "devices";

    if (type == schema::MODULATOR.getName() || type == schema::MACRO.getName())
        return "modulation";

    return type.toString();
}

namespace
{
    template <ElementView View>
    juce::String nameOf (const View& element)
    {
        return element.getType().toString() + ":" + schema::getElementKey (element);
    }

    template <ElementView View>
    bool isStandIn (const View& element)
    {
        return element.hasProperty (schema::versions::missing);
    }

    template <ElementView View>
    bool holdsStandIn (const View& element)
    {
        if (isStandIn (element))
            return true;

        for (const auto child : element)
            if (holdsStandIn (child))
                return true;

        return false;
    }

    // The IDs of the items an element is or holds but tracks and notes: each element's own (Schema.h: holdsID()) but a
    // TRACK's and the MASTER's (theirs and their faders' and VCAs' are the tracks'), a note's and an alias group's (clipLink).
    template <ElementView View>
    void addItemIDs (const View& element, std::vector<std::uint64_t>& ids)
    {
        if (element.hasType (schema::NOTE))
            return;

        if (! element.hasType (schema::TRACK) && ! element.hasType (schema::MASTER))
            for (int i = 0; i < element.getNumProperties(); ++i)
                if (const auto name = element.getPropertyName (i); name != schema::clipLink && schema::holdsID (element.getType(), name))
                    ids.push_back (element.getProperty (i).id());

        for (const auto child : element)
            addItemIDs (child, ids);
    }

    // The IDs of what automation names that an element is or holds, none in a track or a clip (SongDiff.cpp:
    // addAutomatableIDs()).
    template <ElementView View>
    void addAutomatable (const View& element, std::vector<std::uint64_t>& ids)
    {
        if (element.hasType (schema::TRACK) || element.hasType (schema::CLIP))
            return;

        for (const auto* type : { &schema::DEVICE, &schema::CONTAINER, &schema::CHAIN, &schema::SEND, &schema::MODULATOR, &schema::MACRO })
            if (element.hasType (*type))
                ids.push_back (element[schema::deviceID].id());

        for (const auto child : element)
            addAutomatable (child, ids);
    }

    template <ElementView View>
    StandIn describe (const View& element, const juce::StringArray& path, int place)
    {
        StandIn standIn;
        standIn.type = element.getType();
        standIn.key = schema::getElementKey (element);
        standIn.path = path;
        standIn.place = place;
        standIn.largestID = findLargestID (element);

        if (element.hasProperty (schema::trackID))
            standIn.id = element[schema::trackID].id();

        addItemIDs (element, standIn.itemIDs);
        addAutomatable (element, standIn.automatable);

        if (element.hasType (schema::CURVE))
            standIn.parameter = readCurveParameter (element);

        // Its properties only while the tests compare the calls (StandIns.h: properties).
        if (getApplyReference() != nullptr)
            for (int i = 0; i < element.getNumProperties(); ++i)
                if (const auto name = element.getPropertyName (i); name != schema::versions::missing)
                    standIn.properties.set (name, element.getProperty (i).text());

        return standIn;
    }

    template <ElementView View>
    void collect (const View& parent, const juce::StringArray& path, StandIns& found, std::vector<View>* elements)
    {
        std::map<juce::String, int> counted; // the parent's elements of each order so far

        for (const auto child : parent)
        {
            const auto order = orderOf (parent.getType(), child.getType());
            const auto place = counted[order]++;

            // A modulator or a macro holding one stands in whole.
            const auto isModulation = child.hasType (schema::MODULATOR) || child.hasType (schema::MACRO);

            if (isStandIn (child) || (isModulation && holdsStandIn (child)))
            {
                found.all.push_back (describe (child, path, place));

                if (elements != nullptr)
                    elements->push_back (child);

                continue;
            }

            auto inside = path;
            inside.add (nameOf (child));
            collect (child, inside, found, elements);
        }
    }
} // namespace

template <ElementView View>
StandIns findStandIns (const View& song, std::vector<View>* elements)
{
    StandIns found;
    collect (song, {}, found, elements);
    return found;
}

template StandIns findStandIns (const NodeView&, std::vector<NodeView>*);
template StandIns findStandIns (const ElementTree&, std::vector<ElementTree>*);
} // namespace phazite
