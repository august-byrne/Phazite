// SPDX-License-Identifier: AGPL-3.0-or-later
// Whether the app's session is doing nothing (app/SessionState.h): every operation it began (an open, a save, a close, a
// quit, an import, a command's wait) has ended, as a test that drives one through its questions and waits leaves it. For
// the tests of the session (SessionStateTests.cpp, AppTests.cpp, SandboxedPluginTests.cpp).
#pragma once

#include "TestHelpers.h"
#include "app/ProjectSession.h"

namespace phazite::test
{
// Fails the test where something is still under way, saying what.
inline void checkSessionIdle (const ProjectSession& session)
{
    INFO ("the session is still doing: " << session.getState().describe().toStdString());
    CHECK (session.getState().isIdle());
}
} // namespace phazite::test
