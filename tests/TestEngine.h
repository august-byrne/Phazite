// SPDX-License-Identifier: AGPL-3.0-or-later
// The engine the tests play on, for a test that plays its song or asks what plays. A test of a song alone makes its project
// context without one (model/project/ProjectContext.h).
#pragma once

#include "player/engine/EngineContext.h"

namespace phazite::test
{
// The engine context that all tests share, made by TestMain.cpp like the app's (no audio device opened, no plug-in
// scanning), with plug-ins hosted in the tests' helper.
EngineContext& getEngineContext();
} // namespace phazite::test
