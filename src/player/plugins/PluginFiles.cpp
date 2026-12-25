// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PluginFiles.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/PluginScanner.h"
#include "player/plugins/internal/PluginHost.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace phazite
{
namespace
{
    // Whether a plug-in's file is in the folder, or is the folder.
    bool isIn (const juce::PluginDescription& type, const juce::File& folder)
    {
        if (! juce::File::isAbsolutePath (type.fileOrIdentifier))
            return false;

        const juce::File file (type.fileOrIdentifier);
        return file == folder || file.isAChildOf (folder);
    }
} // namespace

struct PluginFileScan::Impl
{
    explicit Impl (EngineContext& e)
        : host (getPluginHost (e)),
          scanner (createPluginScanner (host))
    {
    }

    PluginHost& host;
    std::unique_ptr<juce::KnownPluginList::CustomScanner> scanner;
};

PluginFileScan::PluginFileScan (EngineContext& engine)
    : impl (std::make_unique<Impl> (engine))
{
}

PluginFileScan::~PluginFileScan() = default;

int PluginFileScan::scan (const juce::StringArray& files)
{
    // The format the helper scans in, by its name: VST3, the one Phazite hosts.
    juce::AudioPluginFormat* vst3 = nullptr;

    for (auto* format : impl->host.getFormats().getFormats())
        if (format->getName() == "VST3")
            vst3 = format;

    if (vst3 == nullptr)
        return 0;

    auto added = 0;

    for (const auto& file : files)
    {
        juce::OwnedArray<juce::PluginDescription> found;
        impl->scanner->findPluginTypesFor (*vst3, found, file);

        for (const auto* type : found)
        {
            impl->host.getKnownPlugins().addType (*type);
            ++added;
        }
    }

    impl->scanner->scanFinished(); // its helper ends: nothing holds the files it scanned
    return added;
}

void PluginFileScan::cancel()
{
    cancelPluginScan (*impl->scanner);
}

int forgetPluginsIn (EngineContext& engine, const juce::File& folder)
{
    auto& known = getPluginHost (engine).getKnownPlugins();
    auto forgotten = 0;

    for (const auto& type : known.getTypes())
    {
        if (isIn (type, folder))
        {
            known.removeType (type);
            ++forgotten;
        }
    }

    return forgotten;
}

juce::StringArray findPluginsIn (EngineContext& engine, const juce::File& folder)
{
    juce::StringArray names;

    for (const auto& type : getPluginHost (engine).getKnownPlugins().getTypes())
        if (isIn (type, folder))
            names.add (type.name);

    return names;
}
} // namespace phazite
