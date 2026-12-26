// SPDX-License-Identifier: AGPL-3.0-or-later
// One request of the web's, as Download.h and ChatExchange.h make theirs: JUCE's web stream, which on Windows and macOS is the
// system's own client; or on Linux, where JUCE has none, one over libcurl with the same names (CurlStream.h).
#pragma once

#include <juce_core/juce_core.h>

#if JUCE_LINUX || JUCE_BSD
    #include "CurlStream.h"
#endif

namespace phazite
{
#if JUCE_LINUX || JUCE_BSD
using WebStream = CurlStream;
#else
using WebStream = juce::WebInputStream;
#endif
} // namespace phazite
