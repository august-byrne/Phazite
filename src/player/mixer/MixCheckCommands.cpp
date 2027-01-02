// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MixCheckModel.h"
#include "internal/MixCheck.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/scripting/internal/ScriptValues.h"
#include "model/transport/internal/Playhead.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/player-mixer.h>

#include <cmath>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::player::mixer;
namespace categories = ::phazite::text::model::commands::categories;

namespace script
{
    namespace
    {
        // not user text in the block below: the words a script reads, the same in every language
        const char* getName (MixProblemKind kind)
        {
            switch (kind)
            {
                case MixProblemKind::clipping:
                    return "clipping";
                case MixProblemKind::truePeak:
                    return "truePeak";
                case MixProblemKind::tooLoud:
                    return "tooLoud";
                case MixProblemKind::tooQuiet:
                    return "tooQuiet";
                case MixProblemKind::wideRange:
                    return "wideRange";
                case MixProblemKind::narrowRange:
                    return "narrowRange";
                case MixProblemKind::mono:
                    return "mono";
                case MixProblemKind::lowsCancel:
                    return "lowsCancel";
                case MixProblemKind::crowdedLows:
                    return "crowdedLows";
                case MixProblemKind::crowdedMids:
                    return "crowdedMids";
                case MixProblemKind::harsh:
                    return "harsh";
                case MixProblemKind::wideBass:
                    return "wideBass";
                case MixProblemKind::silent:
                    return "silent";
                case MixProblemKind::farQuieter:
                    return "farQuieter";
            }

            return "";
        }

        const char* getName (MixCheckStatus::Stage stage)
        {
            switch (stage)
            {
                case MixCheckStatus::Stage::unchecked:
                    return "unchecked";
                case MixCheckStatus::Stage::running:
                    return "running";
                case MixCheckStatus::Stage::checked:
                    return "checked";
                case MixCheckStatus::Stage::failed:
                    return "failed";
            }

            return "";
        }

        // To a tenth, as the results show it: more digits say nothing of loudness.
        CommandValue toFigure (std::optional<float> value)
        {
            return value.has_value() ? toValue (std::round (*value * 10.0f) / 10.0f) : CommandValue();
        }

        CommandValue describeFinding (const MixFinding& finding)
        {
            auto tracks = CommandValue::makeList();
            auto bars = CommandValue::makeList();

            for (const auto track : finding.tracks)
                tracks.add (toValue (track));

            for (const auto& run : finding.bars)
            {
                auto from = CommandValue::makeRecord();
                from.set ("first", run.first + 1);
                from.set ("last", run.last + 1);
                bars.add (std::move (from));
            }

            auto problem = CommandValue::makeRecord();
            problem.set ("kind", getName (finding.kind));
            problem.set ("problem", finding.problem);
            problem.set ("tracks", std::move (tracks));
            problem.set ("bars", std::move (bars)); // not user text: a member's name
            problem.set ("start", toValue (finding.range.getStart()));
            problem.set ("length", toValue (finding.range.getLength()));
            problem.set ("why", finding.why);
            problem.set ("dismissed", finding.dismissed);
            return problem;
        }
    } // namespace

    CommandResult startMixCheck (ProjectContext& context, ProgressHost& host)
    {
        if (const auto whyNot = getWhyNotCheckMix (context); whyNot.isNotEmpty())
            return CommandResult::failure (whyNot);

        // A person's playing is never stopped for it, nor a window put over what they are in the middle of.
        if (isSongPlaying (*findSong (context)))
            return CommandResult::failure (words::mixCheck::notWhilePlaying);

        if (const auto* check = findMixCheck (context); check != nullptr && check->isRunning())
            return CommandResult::failure (words::mixCheck::alreadyRunning);

        if (host.isShowingProgress() || context.isHoldingForWork() || isAnyEditInProgress())
            return CommandResult::busyNow (words::mixCheck::busy);

        checkMix (context, host);
        auto started = CommandValue::makeRecord();
        started.set ("stage", getName (MixCheckStatus::Stage::running));
        return CommandResult::success (std::move (started));
    }

    CommandResult readMixCheck (const ProjectContext& context)
    {
        const auto status = getMixCheckStatus (context);
        const auto target = getTargetLevel (getMixTarget (context));
        auto problems = CommandValue::makeList();

        for (const auto& finding : status.findings)
            problems.add (describeFinding (finding));

        auto check = CommandValue::makeRecord();
        check.set ("stage", getName (status.stage));
        check.set ("progress", toValue (std::round (status.progress * 100.0f) / 100.0f));
        check.set ("current", status.isCurrent);
        check.set ("error", toTextOrNone (status.whyFailed));
        check.set ("loudness", toFigure (status.loudness));
        check.set ("target", target.has_value() ? toFigure (target->loudness) : CommandValue());
        check.set ("loudnessRange", toFigure (status.loudnessRange));
        check.set ("truePeak", toFigure (status.truePeak));
        check.set ("problems", std::move (problems));
        return CommandResult::success (std::move (check));
    }
} // namespace script

void addMixCheckCommands (CommandRegistry& registry, ProjectContext& context, ProgressHost& host)
{
    namespace check = words::commands::mix::check;
    namespace startCheck = words::commands::mix::startCheck;
    namespace getCheck = words::commands::mix::getCheck;

    // No undo step, none of the three: nothing of the song changes.
    registry.add ({ .id = "mix.check",
                    .name = check::name,
                    .category = categories::song,
                    .description = check::description,
                    .synonyms = splitSynonyms (check::synonyms),
                    .perform = [&context, &host] { checkMix (context, host); },
                    .isEnabled = [&context] { return getWhyNotCheckMix (context).isEmpty(); },
                    .needsPluginStates = true });

    // An assistant's pair, as its call waits only so long for an answer and the check of a long song takes longer.
    registry.add ({ .id = "mix.startCheck",
                    .name = startCheck::name,
                    .category = categories::song,
                    .description = startCheck::description,
                    .needsPluginStates = true,
                    .performWith = [&context, &host] (const CommandValue&) { return script::startMixCheck (context, host); },
                    .leavesSong = true,
                    .assistant = AssistantTools::full });

    registry.add ({ .id = "mix.getCheck",
                    .name = getCheck::name,
                    .category = categories::song,
                    .description = getCheck::description,
                    .performWith = [&context] (const CommandValue&) { return script::readMixCheck (context); },
                    .readsOnly = true,
                    .assistant = AssistantTools::full });
}
} // namespace phazite
