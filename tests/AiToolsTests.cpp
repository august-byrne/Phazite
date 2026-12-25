// SPDX-License-Identifier: AGPL-3.0-or-later
// The tools AI Control offers, made from the commands (src/services/AiTools.h): their names (the rule, one each, at most 64
// characters), their schemas for every kind of parameter, and the two sets in the registry's order.
#include "TestHelpers.h"
#include "model/commands/CommandRegistry.h"
#include "services/AiTools.h"

namespace
{
using phazite::AssistantTools;
using phazite::CommandParameter;
using phazite::CommandValue;
using Kind = CommandValue::Kind;

phazite::Command makeCommand (const juce::String& id, AssistantTools assistant, std::vector<CommandParameter> parameters = {})
{
    return { .id = id,
             .name = "Name of " + id,
             .description = "What " + id + " does.",
             .perform = [] {},
             .parameters = std::move (parameters),
             .assistant = assistant };
}
} // namespace

TEST_CASE ("A tool's name is its command's id as one word of small letters, digits and '_'")
{
    using phazite::makeAiToolName;

    CHECK (makeAiToolName ("song.describe") == "song_describe");
    CHECK (makeAiToolName ("track.setMute") == "track_set_mute");
    CHECK (makeAiToolName ("section.outline.hipHop") == "section_outline_hip_hop");
    CHECK (makeAiToolName ("options.theme.highcontrast") == "options_theme_highcontrast");
    CHECK (makeAiToolName ("export.MIDIFile") == "export_midi_file");
    CHECK (makeAiToolName ("export.midiFile") == "export_midi_file");
    CHECK (makeAiToolName ("note.transposeUp12") == "note_transpose_up12");
    CHECK (makeAiToolName ("note.up12Steps") == "note_up12_steps");
    CHECK (makeAiToolName ("Track.Add") == "track_add");
    CHECK (makeAiToolName ("a..b--c") == "a_b_c");
    CHECK (makeAiToolName (".edge.") == "edge");
    CHECK (makeAiToolName (juce::String::fromUTF8 ("caf\xc3\xa9.go")) == "caf_go");
    CHECK (makeAiToolName ("") == "");

    for (const auto* id : { "song.describe", "section.outline.hipHop", "a..b--c", "export.MIDIFile" })
    {
        const auto name = makeAiToolName (id);
        CHECK (name.containsOnly ("abcdefghijklmnopqrstuvwxyz0123456789_"));
        CHECK_FALSE (name.contains ("__"));
        CHECK_FALSE (name.startsWith ("_"));
        CHECK_FALSE (name.endsWith ("_"));
    }
}

TEST_CASE ("The small set is the commands marked small, the full set those marked small or full, in the registry's order; "
           "the rest are no tools")
{
    phazite::CommandRegistry registry;
    REQUIRE (registry.add (makeCommand ("a.full", AssistantTools::full)));
    REQUIRE (registry.add (makeCommand ("b.small", AssistantTools::small)));
    REQUIRE (registry.add (makeCommand ("c.none", AssistantTools::none)));
    REQUIRE (registry.add (makeCommand ("d.small", AssistantTools::small)));

    const auto names = [&registry] (phazite::AiToolSet set)
    {
        juce::StringArray found;

        for (const auto& tool : phazite::makeAiTools (registry, set))
            found.add (tool.name);

        return found;
    };

    CHECK (names (phazite::AiToolSet::small) == juce::StringArray { "b_small", "d_small" });
    CHECK (names (phazite::AiToolSet::full) == juce::StringArray { "a_full", "b_small", "d_small" });

    const auto tools = phazite::makeAiTools (registry, phazite::AiToolSet::full);
    const auto* found = phazite::findAiTool (tools, "b_small");
    REQUIRE (found != nullptr);
    CHECK (found->commandID == "b.small");
    CHECK (found->title == "Name of b.small");
    CHECK (found->description == "What b.small does.");
    CHECK_FALSE (found->readsOnly);
    CHECK (phazite::findAiTool (tools, "c_none") == nullptr);
    CHECK (phazite::findAiTool (tools, "b.small") == nullptr);
}

TEST_CASE ("Two commands whose ids make one tool's name, or one whose name passes 64 characters, are left out and said")
{
    phazite::CommandRegistry registry;
    REQUIRE (registry.add (makeCommand ("track.setMute", AssistantTools::small)));
    REQUIRE (registry.add (makeCommand ("track.set_mute", AssistantTools::small)));
    REQUIRE (registry.add (makeCommand ("track.SetMute", AssistantTools::full)));

    const auto sixtyFour = "a." + juce::String::repeatedString ("b", 62);
    const auto sixtyFive = "a." + juce::String::repeatedString ("b", 63);
    REQUIRE (registry.add (makeCommand (sixtyFour, AssistantTools::small)));
    REQUIRE (registry.add (makeCommand (sixtyFive, AssistantTools::small)));
    REQUIRE (registry.add (makeCommand ("...", AssistantTools::small)));

    juce::StringArray problems;
    const auto tools = phazite::makeAiTools (registry, phazite::AiToolSet::full, &problems);
    CHECK (problems == juce::StringArray { "track.set_mute", "track.SetMute", sixtyFive, "..." });
    REQUIRE (tools.size() == 2);
    CHECK (tools[0].name == "track_set_mute");
    CHECK (tools[1].name.length() == phazite::maxAiToolName);
}

TEST_CASE ("A tool's input schema is a JSON Schema of an object, made from its parameters of every kind, with their ranges, "
           "choices, descriptions and which are required, and no other property")
{
    const std::vector<CommandParameter> parameters {
        { .name = "on", .kind = Kind::boolean, .description = "Whether it is on.", .required = true },
        { .name = "track", .kind = Kind::integer, .description = "The track's ID.", .required = true, .minimum = 1.0 },
        { .name = "count", .kind = Kind::integer, .description = "How many.", .minimum = 0.0, .maximum = 16.0 },
        { .name = "gain", .kind = Kind::number, .description = "In decibels.", .minimum = -60.5, .maximum = 6.0 },
        { .name = "name", .kind = Kind::text, .description = "Its name." },
        { .name = "mode", .kind = Kind::text, .description = "How.", .choices = { "fast", "slow" } },
        { .name = "notes",
          .kind = Kind::list,
          .description = "The notes.",
          .parts = { { .name = "note",
                       .kind = Kind::record,
                       .description = "A note.",
                       .parts = { { .name = "pitch",
                                    .kind = Kind::integer,
                                    .description = "Its pitch.",
                                    .required = true,
                                    .minimum = 0.0,
                                    .maximum = 127.0 },
                                  { .name = "start", .kind = Kind::number, .description = "Its start, in beats." } } } } },
        { .name = "ids", .kind = Kind::list, .description = "Some IDs.", .parts = { { .name = "id", .kind = Kind::integer } } },
        { .name = "where", .kind = Kind::record, .description = "A place.", .parts = {} },
    };

    CHECK (phazite::writeJson (phazite::makeInputSchema (parameters))
           == R"({"type":"object","properties":{)"
              R"("on":{"type":"boolean","description":"Whether it is on."},)"
              R"("track":{"type":"integer","minimum":1,"description":"The track's ID."},)"
              R"("count":{"type":"integer","minimum":0,"maximum":16,"description":"How many."},)"
              R"("gain":{"type":"number","minimum":-60.5,"maximum":6.0,"description":"In decibels."},)"
              R"("name":{"type":"string","description":"Its name."},)"
              R"("mode":{"type":"string","enum":["fast","slow"],"description":"How."},)"
              R"("notes":{"type":"array","items":{"type":"object","properties":{)"
              R"("pitch":{"type":"integer","minimum":0,"maximum":127,"description":"Its pitch."},)"
              R"("start":{"type":"number","description":"Its start, in beats."}},)"
              R"("required":["pitch"],"additionalProperties":false,"description":"A note."},"description":"The notes."},)"
              R"("ids":{"type":"array","items":{"type":"integer"},"description":"Some IDs."},)"
              R"("where":{"type":"object","properties":{},"additionalProperties":false,"description":"A place."}},)"
              R"("required":["on","track"],"additionalProperties":false})");

    // None: an object with no properties.
    CHECK (phazite::writeJson (phazite::makeInputSchema ({})) == R"({"type":"object","properties":{},"additionalProperties":false})");

    // A whole number's bound that isn't whole stays a number.
    CHECK (phazite::writeJson (phazite::makeInputSchema ({ { .name = "x", .kind = Kind::integer, .minimum = 0.5 } }))
           == R"({"type":"object","properties":{"x":{"type":"integer","minimum":0.5}},"additionalProperties":false})");
}

TEST_CASE ("A tool as tools/list gives it: its name, title, description, schema, and whether it only reads")
{
    phazite::CommandRegistry registry;
    auto command = makeCommand ("song.describe", AssistantTools::small);
    command.readsOnly = true;
    REQUIRE (registry.add (std::move (command)));

    const auto tools = phazite::makeAiTools (registry, phazite::AiToolSet::small);
    REQUIRE (tools.size() == 1);
    CHECK (tools[0].readsOnly);
    CHECK (phazite::writeJson (tools[0].toJson())
           == R"({"name":"song_describe","title":"Name of song.describe","description":"What song.describe does.",)"
              R"("inputSchema":{"type":"object","properties":{},"additionalProperties":false},)"
              R"("annotations":{"readOnlyHint":true,"openWorldHint":false}})");
}
