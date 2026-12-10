// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RunMarker.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"

namespace phazite
{
RunMarker::RunMarker (juce::File f)
    : file (std::move (f)),
      lastRunEndedBadly (file.existsAsFile())
{
    // Whole or not at all; one that couldn't be written only leaves the next start's crash check out.
    file.getParentDirectory().createDirectory();
    const juce::String text ("Phazite is running, or didn't close properly."); // not user text: the file's, which no window shows

    if (const auto written = writeWholeFile (file, getBytes (text).data(), getBytes (text).size()); written.failed())
        juce::Logger::writeToLog ("Phazite couldn't write its run marker: " + written.getErrorMessage());
}

RunMarker::~RunMarker()
{
    file.deleteFile();
}
} // namespace phazite
