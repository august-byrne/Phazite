// SPDX-License-Identifier: AGPL-3.0-or-later
// A sound pack with an instrument in it, for tests: a stand-in for Phazite Grand Piano under its own name and its
// instrument's (a few sines as WAV files, its SFZ, the sources.json that names the pack, Phazite's record of it),
// zipped as its release is, with a release that pins the zip; and the packs' folder the model knows of
// (SamplerInstrumentModel.h: setPacksFolder()), set for as long as a test needs it.
#pragma once

#include "InstrumentFiles.h"
#include "SoundPackTestHelpers.h"
#include "model/devices/SamplerInstrumentModel.h"

namespace phazite::test
{
// The packs' folder the model knows of, from now until this goes, when the one before is back.
struct PacksFolderForTests
{
    explicit PacksFolderForTests (const juce::File& folder)
        : before (getPacksFolder())
    {
        setPacksFolder (folder);
    }

    ~PacksFolderForTests() { setPacksFolder (before); }

    const juce::File before;

    JUCE_DECLARE_NON_COPYABLE (PacksFolderForTests)
};

inline const juce::String pianoPackName = "Phazite Grand Piano";
inline const juce::String pianoInstrumentPath = "pack:Phazite Grand Piano/Grand Piano.sfz";

// The stand-in's folder: three recordings in Samples/ (an instrument's own folder), Grand Piano.sfz across the keys, a README,
// and the sources.json that names the pack; and, for one installed by hand (not one to zip), Phazite's record of it, which
// names Grand Piano.sfz its program and Samples its instrument's folder.
inline juce::File writePianoPack (const juce::File& folder, int version = 1, bool installed = true)
{
    writeTone (folder.getChildFile ("Samples/C3.wav"), 130.81, 0.4);
    writeTone (folder.getChildFile ("Samples/C4.wav"), 261.63, 0.4);
    writeTone (folder.getChildFile ("Samples/C5.wav"), 523.25, 0.4);
    writeText (folder.getChildFile ("Grand Piano.sfz"), "<control>\ndefault_path=Samples/\n"
                                                        "<region> sample=C3.wav lokey=0 hikey=54 pitch_keycenter=48\n"
                                                        "<region> sample=C4.wav lokey=55 hikey=66 pitch_keycenter=60\n"
                                                        "<region> sample=C5.wav lokey=67 hikey=127 pitch_keycenter=72\n");
    writeText (folder.getChildFile ("README.txt"), "A stand-in for the piano's pack.\n");
    writeText (folder.getChildFile ("sources.json"), "{ \"pack\": \"" + pianoPackName + "\", \"version\": " + juce::String (version)
                                                         + ", \"instrumentFolders\": [ \"Samples\" ] }");

    if (installed)
        markInstalled (folder, pianoPackName, version, { "Grand Piano.sfz" }, { "Samples" });

    return folder;
}

// The stand-in zipped as its release is, and the release that pins it (its address a local file, which a download reads
// at once, past any PackServer); and the same release at a web address, which only a PackServer given the zip answers
// (never the web), for a test that holds its download halfway or has it refused.
struct PianoPackRelease
{
    TemporaryFolder temp;
    const juce::File folder = writePianoPack (temp.folder.getChildFile ("piano"), 1, false);
    const juce::File zip = zipFolder (folder, temp.folder.getChildFile ("Phazite-Grand-Piano-1.zip"), pianoPackName + "/");
    const SoundPack::Release release = makePianoRelease (zip);
    const SoundPack::Release served = makeServed (release);

    static SoundPack::Release makePianoRelease (const juce::File& zip)
    {
        auto made = makeRelease (zip);
        made.name = pianoPackName;
        made.id = getPackId (pianoPackName);
        made.topFolder = pianoPackName;
        made.programs = { pianoPackName + "/Grand Piano.sfz" };
        made.instrumentFolders = { pianoPackName + "/Samples" };
        made.page = juce::URL ("https://example.com/grand-piano");
        return made;
    }

    static SoundPack::Release makeServed (SoundPack::Release made)
    {
        made.zip = juce::URL ("https://example.com/Phazite-Grand-Piano-1.zip");
        return made;
    }
};
} // namespace phazite::test
