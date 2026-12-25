// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Recordings.h"

#include "Synthesis.h"

#include <juce_cryptography/juce_cryptography.h>

#include <cmath>
#include <functional>
#include <utility>

namespace phazite::soundkit
{
namespace
{
    constexpr const char* hitMark = "{hit}";

    // What several microphones heard of a hit together, each at its level.
    Buffer mix (const juce::var& microphones, const std::function<Buffer (const juce::String& path)>& read)
    {
        const auto* list = microphones.getDynamicObject();

        if (list == nullptr || list->getProperties().isEmpty())
            fail ("\"microphones\" names each file and its level in decibels: " + juce::JSON::toString (microphones, true));

        auto sound = makeSilence (0);

        for (const auto& microphone : list->getProperties())
        {
            const auto file = microphone.name.toString();
            add (sound, read (file), 0, juce::Decibels::decibelsToGain (getNumber (microphones, file.toRawUTF8())));
        }

        return sound;
    }

    // From where it is first heard, 30 dB under its peak, and a little before.
    Buffer trimStart (const Buffer& sound)
    {
        const auto threshold = 0.03f * getPeak (sound);
        auto start = 0;

        while (start < sound.getNumSamples() && std::abs (sound.getSample (0, start)) <= threshold
               && std::abs (sound.getSample (sound.getNumChannels() - 1, start)) <= threshold)
            ++start;

        start = juce::jmax (0, start - toSamples (0.0005));
        return slice (sound, start, sound.getNumSamples() - start);
    }
} // namespace

void Sources::add (const juce::String& collection, const juce::String& path)
{
    paths[collection].addIfNotAlreadyThere (path);
}

void Sources::add (const Sources& other)
{
    for (const auto& [collection, files] : other.paths)
        for (const auto& path : files)
            add (collection, path);

    effects.addArray (other.effects);
    effects.removeDuplicates (false);
    synthesized = synthesized || other.synthesized;
    tuned = tuned || other.tuned;
}

void Sources::addEffects (const std::vector<Effect>& list)
{
    effects.addArray (getNames (list));
    effects.removeDuplicates (false);
}

void Sources::addTuning (double semitones)
{
    tuned = tuned || ! juce::exactlyEqual (semitones, 0.0);
}

int Sources::getNumFiles() const
{
    auto count = 0;

    for (const auto& [collection, files] : paths)
        count += files.size();

    return count;
}

juce::String Sources::describeTreatment() const
{
    juce::String text = tuned ? "tuned, " : "";

    if (effects.isEmpty())
        return text;

    auto names = effects;
    names.sort (false);
    const auto last = names[names.size() - 1];
    names.remove (names.size() - 1);
    return text + "put through Phazite's own " + (names.isEmpty() ? last : names.joinIntoString (", ") + " and " + last) + ", ";
}

Recordings::Recordings (const juce::var& recipes, juce::File sourcesFolder)
    : recordings (recipes["recordings"]),
      folder (std::move (sourcesFolder))
{
    if (const auto* object = recipes["collections"].getDynamicObject())
    {
        for (const auto& property : object->getProperties())
        {
            const auto& values = property.value;
            checkNames (values, { "title", "author", "url", "licenceEvidence", "archive", "names" });
            Collection collection { values["title"].toString(),           values["author"].toString(),  values["url"].toString(),
                                    values["licenceEvidence"].toString(), values["archive"].toString(), values["names"] };

            if (collection.title.isEmpty() || collection.author.isEmpty() || ! collection.url.startsWith ("https://")
                || collection.licenceEvidence.isEmpty())
                fail ("The collection \"" + property.name.toString() + "\" needs a title, an author, an https url and licenceEvidence");

            collections[property.name.toString()] = std::move (collection);
        }
    }
}

const juce::var& Recordings::find (const juce::String& recording) const
{
    const auto& found = recordings[juce::Identifier (recording)];

    if (found.getDynamicObject() == nullptr)
        fail ("No recording \"" + recording + "\"");

    checkNames (found, { "collection", "microphones", "room", "hits", "semitones", "seconds", "effects" });
    return found;
}

juce::File Recordings::getFile (const juce::String& collection, const juce::String& path) const
{
    if (collections.find (collection) == collections.end())
        fail ("No collection \"" + collection + "\" for " + path);

    auto file = folder.getChildFile (collection).getChildFile (path);

    if (! file.existsAsFile())
        fail ("Missing source " + file.getFullPathName());

    return file;
}

Buffer Recordings::take (const juce::String& collection, const juce::String& path, Sources& from) const
{
    from.add (collection, path);
    return readSound (getFile (collection, path));
}

Buffer Recordings::getHit (const juce::String& recording, const juce::String& hit, Sources& from) const
{
    const auto& recipe = find (recording);
    const auto read = [&] (const juce::String& path) { return take (recipe["collection"].toString(), path.replace (hitMark, hit), from); };
    auto sound = mix (recipe["microphones"], read);

    // The room's microphones apart, where they are treated apart: squashed, say, until the room breathes.
    if (const auto& room = recipe["room"]; room.isObject())
    {
        checkNames (room, { "microphones", "effects", "level" });
        const auto effects = readEffects (room["effects"]);
        const auto heard = playThrough (mix (room["microphones"], read), effects, 120.0, 1.0);
        from.addEffects (effects);
        add (sound, heard, 0,
             juce::Decibels::decibelsToGain (getNumber (room, "level", 0.0)) * getPeak (sound) / juce::jmax (1.0e-6f, getPeak (heard)));
    }

    sound = trimStart (sound);

    if (const auto semitones = getNumber (recipe, "semitones", 0.0); ! juce::exactlyEqual (semitones, 0.0))
    {
        sound = tune (sound, semitones);
        from.addTuning (semitones);
    }

    if (const auto length = toSamples (getNumber (recipe, "seconds", 0.0)); length > 0 && length < sound.getNumSamples())
    {
        sound = slice (sound, 0, length);
        fadeOut (sound, 0.35 * length / rate);
    }

    const auto effects = readEffects (recipe["effects"]);
    from.addEffects (effects);
    return playThrough (std::move (sound), effects, 120.0, 1.0);
}

const Drum& Recordings::getDrum (const juce::String& recording)
{
    if (const auto made = drums.find (recording); made != drums.end())
        return made->second;

    const auto* strengths = find (recording)["hits"].getArray();

    if (strengths == nullptr || strengths->isEmpty())
        fail (recording + " needs its \"hits\" by strength, from soft to hard, to play in a loop");

    auto& drum = drums[recording];

    for (const auto& entry : *strengths)
    {
        auto& strength = drum.strengths.emplace_back();
        auto power = 0.0;

        for (const auto& hit : entry.isArray() ? *entry.getArray() : juce::Array<juce::var> { entry })
        {
            strength.takes.push_back (getHit (recording, hit.toString(), drum.sources));
            power += std::pow (10.0, getHitLevel (strength.takes.back()) / 10.0);
        }

        strength.level = 10.0 * std::log10 (power / (double) strength.takes.size());
    }

    // As loud as recorded against each other, the hardest peaking at 0 dB.
    auto peak = 1.0e-6f;

    for (const auto& hit : drum.strengths.back().takes)
        peak = juce::jmax (peak, getPeak (hit));

    for (auto& strength : drum.strengths)
    {
        strength.level -= juce::Decibels::gainToDecibels ((double) peak);

        for (auto& hit : strength.takes)
            hit.applyGain (1.0f / peak);
    }

    return drum;
}

juce::Array<juce::var> Recordings::describe (const Sources& from) const
{
    juce::Array<juce::var> list;

    for (const auto& [name, paths] : from.getPaths())
    {
        const auto& collection = collections.at (name);

        const auto write = [&collection, &list] (const juce::String& title, const juce::String& url, const juce::String& sha256)
        {
            auto* source = new juce::DynamicObject();
            source->setProperty ("title", title);
            source->setProperty ("author", collection.author);
            source->setProperty ("url", url);
            source->setProperty ("licence", "CC0-1.0");
            source->setProperty ("licenceEvidence", collection.licenceEvidence);
            source->setProperty ("sha256", sha256);
            list.add (juce::var (source));
            return source;
        };

        // Out of an archive: the archive, once, with the files taken from it.
        if (collection.archive.isNotEmpty())
        {
            juce::Array<juce::var> files;

            for (const auto& path : paths)
                files.add (path);

            write (collection.title, collection.url, collection.archive)->setProperty ("files", files);
            continue;
        }

        for (const auto& path : paths)
        {
            const auto own = collection.names.getProperty (juce::Identifier (path), path).toString();
            write (collection.title + ": " + own, collection.url + own.replace (" ", "%20").replace (",", "%2C").replace ("#", "%23"),
                   juce::SHA256 (getFile (name, path)).toHexString());
        }
    }

    return list;
}
} // namespace phazite::soundkit
