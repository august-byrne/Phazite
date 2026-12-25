// SPDX-License-Identifier: AGPL-3.0-or-later
// Makes Phazite Sounds, the free sounds Phazite offers to download when it first opens (docs/design/browser.md, "Phazite
// Sounds"): one-shots of CC0 recordings, mixed from their microphones; drums and effects that Phazite synthesizes itself;
// and loops played from the recordings hit by hit, all through Phazite's own effects as a mix is. The pack and the recipes
// for its sounds (recipes.json) live in their own repository, phazite-sounds, so that Phazite's stays small; this tool,
// built with Phazite, renders them. Every sound is CC0 1.0, so songs made with them carry no conditions, and the pack's
// sources.json records where each came from.
//
// Usage:
//   phazite_soundkit <recipes.json> <folder with the downloaded sources> <pack folder>   renders the sounds
//   phazite_soundkit --only <text> <recipes.json> <sources> <folder>                     those whose file has the text in it, to try them
//   phazite_soundkit --zip <pack folder> <zip file>                                      makes the pack's download
//   phazite_soundkit --info <folder of sounds>                                           measures the sounds
#include "Effects.h"
#include "Loops.h"
#include "Recordings.h"
#include "Sounds.h"
#include "Synthesis.h"

#include <juce_cryptography/juce_cryptography.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace phazite::soundkit
{
namespace
{
    // The pack's date ("2026-10-13"), at noon local time: a zip stores local times, so its files get that date anywhere.
    juce::Time getDate (const juce::String& date)
    {
        const auto parts = juce::StringArray::fromTokens (date, "-", "");

        if (date.length() != 10 || parts.size() != 3 || ! date.containsOnly ("0123456789-"))
            fail ("The pack's \"date\" is written as 2026-10-13, not \"" + date + "\"");

        return juce::Time (parts[0].getIntValue(), parts[1].getIntValue() - 1, parts[2].getIntValue(), 12, 0, 0, 0, true);
    }

    //==============================================================================
    // A sound's file in the pack: a path such as "Drums/Kicks/Kick.flac".
    juce::String getFile (const juce::var& recipe)
    {
        const auto file = recipe["file"].toString();

        if (! file.endsWith (".flac") || file.startsWith ("/") || file.containsAnyOf ("\\:") || file.contains (".."))
            fail ("A \"file\" is a path in the pack, such as \"Drums/Kicks/Kick.flac\": " + juce::JSON::toString (recipe, true));

        return file;
    }

    // The recipe's "shape", every value of which is optional.
    Shape getShape (const juce::var& recipe)
    {
        const auto& values = recipe["shape"];
        checkNames (values, { "maxSeconds", "fadeOutSeconds", "fadeInSeconds", "startDecibels", "reverse", "keepLength" });
        Shape how;
        how.maxSeconds = getNumber (values, "maxSeconds", how.maxSeconds);
        how.fadeOutSeconds = getNumber (values, "fadeOutSeconds", how.fadeOutSeconds);
        how.fadeInSeconds = getNumber (values, "fadeInSeconds", how.fadeInSeconds);
        how.startDecibels = getNumber (values, "startDecibels", how.startDecibels);
        how.reverse = values.getProperty ("reverse", how.reverse);
        how.keepLength = values.getProperty ("keepLength", how.keepLength);

        if (how.keepLength && (values.hasProperty ("maxSeconds") || values.hasProperty ("startDecibels")))
            fail ("A sound that keeps its length isn't trimmed or shortened: " + juce::JSON::toString (values, true));

        return how;
    }

    // How a one-shot was made, for sources.json: from recordings, synthesized as its description says, or both.
    juce::String describeOrigin (const Sources& from, const juce::String& description)
    {
        if (! from.hasFiles())
            return "synthesized by phazite_soundkit (" + description + "), dedicated to the public domain";

        const auto recorded =
            juce::String (from.getNumFiles() == 1 ? "taken from the CC0 source below" : "mixed from the CC0 sources below");
        return from.isSynthesized() ? recorded + ", with a sound synthesized by phazite_soundkit (" + description + ")" : recorded;
    }

    // And a loop: from the recordings and the sounds its parts play.
    juce::String describeLoopOrigin (const Sources& from)
    {
        const juce::String own = "sounds it synthesizes or takes from Phazite's drum sampler (whose real drums are made again from "
                                 "measurements of Virtuosity Drums, by Versilian Studios, CC0)";
        const auto played = from.hasFiles() ? "the CC0 sources below" + (from.isSynthesized() ? " and " + own : juce::String()) : own;
        return "played by phazite_soundkit, to a pattern written for Phazite (recipes.json), from " + played;
    }

    // A sound pumping up again from every beat's part, faster and faster (or slower), as a riser is chopped: so many times a
    // beat at its start and at its end.
    void pulse (Buffer& sound, const juce::var& how, double bpm)
    {
        checkNames (how, { "from", "to", "depth" });
        const auto from = getNumber (how, "from"), to = getNumber (how, "to"), depth = getNumber (how, "depth", 1.0);
        auto phase = 0.0;

        for (int i = 0; i < sound.getNumSamples(); ++i)
        {
            const auto gain = (float) (1.0 - depth * std::exp (-5.0 * phase));

            for (int channel = 0; channel < sound.getNumChannels(); ++channel)
                sound.setSample (channel, i, sound.getSample (channel, i) * gain);

            phase += from * std::pow (to / from, i / (double) sound.getNumSamples()) * bpm / (60.0 * rate);
            phase -= std::floor (phase);
        }
    }

    // One layer of a one-shot, its peak at 0 dB, and how long it is without what rings on in its effects.
    struct Layer
    {
        Buffer audio;
        int length = 0;
    };

    // A hit of a recorded drum, a file as it is, a sound synthesized from its numbers, or one of the drum sampler's own;
    // tuned, chopped and through effects of its own.
    Layer makeLayer (const juce::var& layer, const Recordings& recordings, double bpm, Sources& from)
    {
        Buffer sound;

        if (layer.hasProperty ("recording"))
            sound = recordings.getHit (layer["recording"].toString(), layer["hit"].toString(), from);
        else if (layer.hasProperty ("take"))
            sound = recordings.take (layer["collection"].toString(), layer["take"].toString(), from);
        else if (layer.hasProperty ("synth") || layer.hasProperty ("drum"))
        {
            sound = layer.hasProperty ("synth") ? synthesize (layer["synth"]) : makeFactoryDrum (layer["drum"].toString());
            from.addSynthesized();
        }
        else
            fail ("A layer is a \"recording\" with its \"hit\", a \"take\" with its \"collection\", a \"synth\" or a \"drum\": "
                  + juce::JSON::toString (layer, true));

        if (const auto start = toSamples (getAtLeast (layer, "start", 0.0, 0.0)); start > 0)
            sound = slice (sound, start, juce::jmax (1, sound.getNumSamples() - start));

        if (const auto semitones = getNumber (layer, "semitones", 0.0); ! juce::exactlyEqual (semitones, 0.0))
        {
            sound = tune (sound, semitones);
            from.addTuning (semitones);
        }

        if (const auto length = toSamples (getNumber (layer, "seconds", 0.0)); length > 0 && length < sound.getNumSamples())
        {
            sound = slice (sound, 0, length);
            fadeOut (sound, 0.35 * length / rate);
        }

        if (static_cast<bool> (layer.getProperty ("reverse", false)))
            sound.reverse (0, sound.getNumSamples());

        if (layer.hasProperty ("pulse"))
            pulse (sound, layer["pulse"], bpm);

        const auto effects = readEffects (layer["effects"]);
        from.addEffects (effects);
        const auto length = sound.getNumSamples();
        sound = playThrough (std::move (sound), effects, bpm);
        normalize (sound, 0.0f);
        return { .audio = inStereo (std::move (sound)), .length = length };
    }

    const std::initializer_list<const char*> layerNames { "recording", "hit",     "take",      "collection", "synth",
                                                          "drum",      "start",   "semitones", "seconds",    "reverse",
                                                          "pulse",     "effects", "level",     "late",       "pan" };

    juce::String describeShaping (const Shape& how)
    {
        juce::String text = how.keepLength ? "its exact length kept" : "trimmed from where it is first heard to -60 dB";

        if (how.maxSeconds > 0.0)
            text << ", shortened to " << how.maxSeconds << " s";

        if (how.reverse)
            text << ", reversed";

        return text << ", faded out over " << juce::roundToInt (how.fadeOutSeconds * 1000.0) << " ms, peak-normalized to -1 dBFS";
    }

    // A one-shot: its layers mixed, or one alone, through the effects of the whole, and shaped.
    Buffer makeSound (const juce::var& recipe, const Recordings& recordings, Sources& from)
    {
        checkNames (recipe, { "file", "description", "bpm", "layers", "effects", "loops", "shape" });
        const auto* layers = recipe["layers"].getArray();

        if (layers == nullptr || layers->isEmpty())
            fail ("A sound needs \"layers\": " + juce::JSON::toString (recipe, true));

        const auto bpm = getBpm (recipe, 120.0);
        auto sound = makeSilence (0);
        auto length = 0;

        for (const auto& recipeOfLayer : *layers)
        {
            checkNames (recipeOfLayer, layerNames);
            const auto layer = makeLayer (recipeOfLayer, recordings, bpm, from);
            const auto late = toSamples (getAtLeast (recipeOfLayer, "late", 0.0, 0.0) / 1000.0);
            add (sound, layer.audio, late, juce::Decibels::decibelsToGain (getNumber (recipeOfLayer, "level", 0.0)),
                 getNumber (recipeOfLayer, "pan", 0.0));
            length = juce::jmax (length, late + layer.length);
        }

        const auto effects = readEffects (recipe["effects"]);
        from.addEffects (effects);

        // What goes on without an end, a record's crackle or the sea, repeats without a seam: so many seconds of it, whose
        // start what follows them fades into.
        if (const auto& loops = recipe["loops"]; loops.isObject())
        {
            checkNames (loops, { "seconds", "crossfadeSeconds" });
            const auto round = toSamples (getAtLeast (loops, "seconds", 0.01, 0.0));
            const auto crossfade = getAtLeast (loops, "crossfadeSeconds", 0.0, -1.0);

            if (sound.getNumSamples() < round + toSamples (crossfade))
                sound = slice (sound, 0, round + toSamples (crossfade));

            sound = playThrough (std::move (sound), effects, bpm, 0.05);
            sound = closeLoop (sound, round, crossfade, false);
            normalize (sound);
            return sound;
        }

        // One that keeps its length, a riser of so many bars, ends where its layers do, whatever rings on in the effects.
        const auto how = getShape (recipe);
        sound = playThrough (std::move (sound), effects, bpm);
        return shape (how.keepLength ? slice (sound, 0, length) : std::move (sound), how);
    }

    // Two channels that are the same are one.
    Buffer inMonoWhereItIs (Buffer sound)
    {
        if (sound.getNumChannels() == 2)
        {
            auto most = 0.0f;

            for (int i = 0; i < sound.getNumSamples(); ++i)
                most = juce::jmax (most, std::abs (sound.getSample (0, i) - sound.getSample (1, i)));

            if (most < 1.0e-4f)
                sound.setSize (1, sound.getNumSamples(), true);
        }

        return sound;
    }

    //==============================================================================
    // Rendering the pack, and the list of where each sound came from (sources.json).
    int render (const juce::File& recipesFile, const juce::File& sources, const juce::File& pack, const juce::String& only)
    {
        juce::var recipes;

        if (const auto parsed = juce::JSON::parse (recipesFile.loadFileAsString(), recipes); parsed.failed() || ! recipes.isObject())
            fail ("Can't read " + recipesFile.getFullPathName() + " " + parsed.getErrorMessage());

        checkNames (recipes, { "about", "pack", "collections", "recordings", "sounds", "loops" });
        const auto& about = recipes["pack"];
        checkNames (about, { "name", "version", "date" });
        const auto* sounds = recipes["sounds"].getArray();
        const auto* loops = recipes["loops"].getArray();

        if (about["name"].toString().isEmpty() || ! about["version"].isInt() || sounds == nullptr || loops == nullptr)
            fail (recipesFile.getFileName() + " needs the pack's name and version, and lists of sounds and loops");

        getDate (about["date"].toString()); // checked now, for --zip later
        Recordings recordings (recipes, sources);
        juce::Array<juce::var> manifest;
        juce::StringArray made;
        std::map<juce::String, PackSound> kit;

        const auto write = [&] (const juce::String& file, const Buffer& sound, const juce::String& origin, const Sources& from,
                                const juce::String& processing)
        {
            if (made.contains (file, true))
                fail (file + " is made twice");

            made.add (file);

            if (only.isNotEmpty() && ! file.containsIgnoreCase (only))
                return;

            writeSound (inMonoWhereItIs (sound), pack.getChildFile (file), getSeed (file));
            std::cout << file << std::endl;
            auto* entry = new juce::DynamicObject();
            entry->setProperty ("file", file);
            entry->setProperty ("licence", "CC0-1.0");
            entry->setProperty ("made", origin);

            if (from.hasFiles())
                entry->setProperty ("sources", recordings.describe (from));

            entry->setProperty ("processing", from.describeTreatment() + processing
                                                  + ", and written as 44.1 kHz 16-bit FLAC with triangular dither by phazite_soundkit");
            manifest.add (juce::var (entry));
        };

        // The sounds a loop plays are made for it, whatever else is wanted.
        const auto isWanted = [&] (const juce::String& file)
        {
            if (only.isEmpty() || file.containsIgnoreCase (only))
                return true;

            for (const auto& loop : *loops)
                if (getFile (loop).containsIgnoreCase (only))
                    if (const auto* parts = loop["parts"].getArray())
                        for (const auto& part : *parts)
                            if (part["sound"].toString() == file)
                                return true;

            return false;
        };

        for (const auto& recipe : *sounds)
        {
            const auto file = getFile (recipe);

            if (! isWanted (file))
                continue;

            Sources from;
            auto sound = makeSound (recipe, recordings, from);
            const auto description = recipe["description"].toString();

            if (from.isSynthesized() && description.isEmpty())
                fail (file + " is synthesized, or part of it, so it needs a \"description\" of how");

            write (file, sound, describeOrigin (from, description), from,
                   recipe["loops"].isObject() ? juce::String ("closed so that it repeats without a seam, peak-normalized to -1 dBFS")
                                              : describeShaping (getShape (recipe)));
            kit[file] = { .audio = std::move (sound), .from = std::move (from) };
        }

        for (const auto& recipe : *loops)
        {
            const auto file = getFile (recipe);

            if (only.isNotEmpty() && ! file.containsIgnoreCase (only))
                continue;

            const auto bpm = getBpm (recipe);
            const auto bars = getCount (recipe, "bars");
            const auto length = juce::String (bars) + " bars at " + juce::String (juce::roundToInt (bpm)) + " BPM";
            Sources from;

            if (recipe.hasProperty ("take"))
            {
                // A recorded loop, cut to exactly its bars.
                checkNames (recipe, { "file", "bpm", "bars", "collection", "take", "effects" });
                const auto effects = readEffects (recipe["effects"]);
                from.addEffects (effects);
                auto sound = slice (recordings.take (recipe["collection"].toString(), recipe["take"].toString(), from), 0,
                                    toSamples (barsToSeconds (bars, bpm)));
                fadeOut (sound, 0.005);
                sound = playRound (sound, effects, bpm);
                normalize (sound);
                write (file, sound, "taken from the CC0 source below", from, "cut to exactly " + length + ", peak-normalized to -1 dBFS");
                continue;
            }

            checkNames (recipe, { "file", "bpm", "bars", "swing", "loose", "parts", "effects" });
            auto sound = playLoop (recipe, recordings, kit, getSeed (file), from);
            normalize (sound);
            write (file, sound, describeLoopOrigin (from), from, length + ", peak-normalized to -1 dBFS");
        }

        std::cout << "Wrote " << manifest.size() << " sounds to " << pack.getFullPathName() << std::endl;

        if (only.isNotEmpty())
            return 0;

        auto* root = new juce::DynamicObject();
        root->setProperty (
            "about", "Where each of these sounds came from. All of them are CC0 1.0: in the public domain, free to use in any way, in any "
                     "song, without credit. Made by phazite_soundkit (tools/soundkit in Phazite's repository) from recipes.json; see "
                     "README.txt.");
        root->setProperty ("pack", about["name"]);
        root->setProperty ("version", about["version"]);
        root->setProperty ("date", about["date"]);
        root->setProperty ("sounds", manifest);
        pack.getChildFile ("sources.json").replaceWithText (juce::JSON::toString (juce::var (root)) + "\n", false, false, "\n");

        // Files left from earlier recipes would go out with the pack without being listed.
        auto result = 0;

        for (const auto& entry : juce::RangedDirectoryIterator (pack, true, "*.flac"))
        {
            if (const auto path = entry.getFile().getRelativePathFrom (pack).replaceCharacter ('\\', '/'); ! made.contains (path))
            {
                std::cerr << "Not in " << recipesFile.getFileName() << ", so delete it: " << path << std::endl;
                result = 1;
            }
        }

        return result;
    }

    // The pack's download: every file in a folder named after the pack, in a fixed order and with the pack's date, so the
    // same pack always makes the same zip. FLAC is stored as it is; it doesn't compress any further.
    int makeZip (const juce::File& pack, const juce::File& zipFile)
    {
        const auto manifest = juce::JSON::parse (pack.getChildFile ("sources.json"));
        const auto name = manifest["pack"].toString();

        if (name.isEmpty())
            fail ("No sources.json with the pack's name in " + pack.getFullPathName() + "; render the pack first");

        if (zipFile.isAChildOf (pack))
            fail ("The zip can't go in the pack's folder");

        const auto date = getDate (manifest["date"].toString());
        std::vector<std::pair<juce::String, juce::File>> files;

        for (const auto& entry : juce::RangedDirectoryIterator (pack, true, "*", juce::File::findFiles | juce::File::ignoreHiddenFiles))
            files.emplace_back (entry.getFile().getRelativePathFrom (pack).replaceCharacter ('\\', '/'), entry.getFile());

        std::sort (files.begin(), files.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
        juce::ZipFile::Builder builder;

        for (const auto& [path, file] : files)
        {
            auto stream = std::make_unique<juce::FileInputStream> (file);

            if (! stream->openedOk())
                fail ("Can't read " + file.getFullPathName());

            builder.addEntry (std::move (stream), file.hasFileExtension ("flac") ? 0 : 9, name + "/" + path, date);
        }

        zipFile.deleteFile();

        {
            juce::FileOutputStream out (zipFile);

            if (! out.openedOk() || ! builder.writeToStream (out, nullptr) || ! out.getStatus().wasOk())
                fail ("Can't write " + zipFile.getFullPathName());
        }

        std::cout << zipFile.getFileName() << ": " << files.size() << " files, " << zipFile.getSize() << " bytes, SHA-256 "
                  << juce::SHA256 (zipFile).toHexString() << std::endl;
        return 0;
    }

    // For checking the sounds without listening: each one's length, channels, peak and RMS level, and spectral centroid
    // (where its energy is, on average: low for a kick, high for a hat).
    int describeSounds (const juce::File& folder)
    {
        constexpr int order = 12;
        constexpr int size = 1 << order;

        for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*.flac"))
        {
            const auto sound = readSound (entry.getFile());
            const auto samples = sound.getNumSamples();
            auto sumOfSquares = 0.0, weighted = 0.0, total = 0.0;

            for (int channel = 0; channel < sound.getNumChannels(); ++channel)
                for (int i = 0; i < samples; ++i)
                    sumOfSquares += juce::square ((double) sound.getSample (channel, i));

            // The centroid of the magnitude spectra of its frames, weighted by their energy.
            juce::dsp::FFT fft (order);
            juce::dsp::WindowingFunction<float> window ((size_t) size, juce::dsp::WindowingFunction<float>::hann);
            std::vector<float> frame ((size_t) size * 2);

            for (int start = 0; start < samples; start += size / 2)
            {
                std::fill (frame.begin(), frame.end(), 0.0f);

                for (int i = 0; i < size && start + i < samples; ++i)
                    for (int channel = 0; channel < sound.getNumChannels(); ++channel)
                        frame[(size_t) i] += sound.getSample (channel, start + i);

                window.multiplyWithWindowingTable (frame.data(), (size_t) size);
                fft.performFrequencyOnlyForwardTransform (frame.data());

                for (int bin = 1; bin < size / 2; ++bin)
                {
                    const auto magnitude = (double) frame[(size_t) bin];
                    weighted += magnitude * bin * rate / size;
                    total += magnitude;
                }
            }

            const auto rms = std::sqrt (sumOfSquares / juce::jmax (1, samples * sound.getNumChannels()));
            std::cout << entry.getFile().getRelativePathFrom (folder).replace ("\\", "/") << ": " << juce::String (samples / rate, 3)
                      << " s, " << sound.getNumChannels() << " ch, peak "
                      << juce::String (juce::Decibels::gainToDecibels (getPeak (sound)), 1) << " dB, RMS "
                      << juce::String (juce::Decibels::gainToDecibels ((float) rms), 1) << " dB, centroid "
                      << juce::roundToInt (total > 0.0 ? weighted / total : 0.0) << " Hz" << std::endl;
        }

        return 0;
    }
} // namespace
} // namespace phazite::soundkit

int main (int argc, char* argv[])
{
    using namespace phazite::soundkit;
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    const auto argument = [&] (int index) { return cwd.getChildFile (argv[index]); };
    const juce::String mode (argc > 1 ? argv[1] : "");

    if (argc == 3 && mode == "--info")
        return describeSounds (argument (2));

    if (argc == 4 && mode == "--zip")
        return makeZip (argument (2), argument (3));

    if (argc == 6 && mode == "--only")
        return render (argument (3), argument (4), argument (5), argv[2]);

    if (argc == 4 && ! mode.startsWith ("--"))
        return render (argument (1), argument (2), argument (3), {});

    std::cerr << "Usage: phazite_soundkit <recipes.json> <folder with the downloaded sources> <pack folder>" << std::endl
              << "       phazite_soundkit --only <text> <recipes.json> <folder with the downloaded sources> <folder>" << std::endl
              << "       phazite_soundkit --zip <pack folder> <zip file>" << std::endl
              << "       phazite_soundkit --info <folder of sounds>" << std::endl;
    return 2;
}
