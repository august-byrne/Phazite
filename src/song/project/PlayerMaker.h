// SPDX-License-Identifier: AGPL-3.0-or-later
// What gives a project context its player (ProjectContext.h, which one can be made without): the app's engine context is one
// (player/engine/EngineContext.h). What a player does is the model's own (internal/ProjectPlayer.h).
#pragma once

#include <memory>

namespace phazite
{
class ProjectPlayer;
struct PlayerListener;

class PlayerMaker
{
public:
    virtual ~PlayerMaker() = default;

    // A player for one context, which it tells what happens (the listener) for as long as the context lives. The maker
    // outlives both. Message thread.
    virtual std::unique_ptr<ProjectPlayer> makePlayer (PlayerListener&) = 0;
};
} // namespace phazite
