// SPDX-License-Identifier: AGPL-3.0-or-later
// The browser's tree state as values (src/ui/browser/TreeState.h): rows opened and closed by their paths, what a folder no
// longer holds forgotten, and the open rows as the settings keep them between sessions.
#include "TestHelpers.h"
#include "ui/browser/TreeState.h"

using phazite::ui::OpenRow;
using phazite::ui::OpenRows;
using phazite::ui::TreeState;

TEST_CASE ("The open rows open a row with the rows it is in, in the order of their names, and closing one forgets what is open "
           "within it")
{
    OpenRows open;
    CHECK (open.getOpenWithin ({}).empty());

    open.setOpen ({ "place:Sounds", "Drums" }, true);
    CHECK (open.firstLevel == std::vector<OpenRow> { { "place:Sounds", { { "Drums", {} } } } });

    // The same rows opened in another order: the same rows open; opened again, nothing changes.
    open.setOpen ({ "place:Sounds", "Loops" }, true);
    open.setOpen ({ "place:Effects" }, true);
    OpenRows other;
    other.setOpen ({ "place:Effects" }, true);
    other.setOpen ({ "place:Sounds", "Loops" }, true);
    other.setOpen ({ "place:Sounds", "Drums" }, true);
    CHECK (open == other);
    open.setOpen ({ "place:Sounds", "Drums" }, true);
    CHECK (open == other);
    CHECK (open.getOpenWithin ({ "place:Sounds" }) == std::vector<OpenRow> { { "Drums", {} }, { "Loops", {} } });
    REQUIRE (phazite::ui::findOpenRow (open.firstLevel, "place:Sounds") != nullptr);
    CHECK (phazite::ui::findOpenRow (open.firstLevel, "place:Sounds")->within.size() == 2);
    CHECK (phazite::ui::findOpenRow (open.firstLevel, "place:Recent") == nullptr);

    // Closed, then opened again: nothing open within it.
    open.setOpen ({ "place:Sounds" }, false);
    CHECK (open.getOpenWithin ({ "place:Sounds" }).empty());
    CHECK (open.getOpenWithin ({}) == std::vector<OpenRow> { { "place:Effects", {} } });
    open.setOpen ({ "place:Sounds" }, true);
    CHECK (open.getOpenWithin ({ "place:Sounds" }).empty());

    // What isn't open closed, and the hidden root: nothing changes.
    const auto before = open;
    open.setOpen ({ "place:Recent", "Kick" }, false);
    open.setOpen ({}, false);
    CHECK (open == before);

    // The tree's state whole: its open rows, the row selected and the scroll.
    const TreeState state { open, {}, 0 };
    auto changed = state;
    changed.selected = { "place:Effects", "EQ" };
    CHECK_FALSE (changed == state);
    changed.selected.clear();
    changed.scroll = 40;
    CHECK_FALSE (changed == state);
    changed.scroll = 0;
    CHECK (changed == state);
}

TEST_CASE ("The open rows forget what was open of rows a folder no longer holds, and keep the rest")
{
    OpenRows open;
    open.setOpen ({ "place:Sounds", "Drums", "Fills" }, true);
    open.setOpen ({ "place:Sounds", "Loops" }, true);
    open.setOpen ({ "place:Effects" }, true);

    // Loops gone from Sounds; Drums, with Fills open in it, there still.
    open.keepOpenOf ({ "place:Sounds" }, { "Drums", "Kick" });
    CHECK (open.getOpenWithin ({ "place:Sounds" }) == std::vector<OpenRow> { { "Drums", { { "Fills", {} } } } });

    // A folder that isn't open: nothing.
    const auto before = open;
    open.keepOpenOf ({ "place:Recent" }, {});
    CHECK (open == before);

    // A folder that holds nothing now: nothing open within it.
    open.keepOpenOf ({ "place:Sounds", "Drums" }, {});
    CHECK (open.getOpenWithin ({ "place:Sounds", "Drums" }).empty());

    // The places: Effects gone.
    open.keepOpenOf ({}, { "place:Sounds" });
    CHECK (open.getOpenWithin ({}).size() == 1);
}

TEST_CASE ("The open rows are kept between sessions as JUCE's tree keeps its openness, and read back the same")
{
    // Names as the rows give them: a file's path, with its slashes, a place's key, and a name with what XML escapes.
    OpenRows open;
    open.setOpen ({ "4:Sounds:C:\\Sounds", "C:\\Sounds\\Drums" }, true);
    open.setOpen ({ "2:Effects:" }, true);
    open.setOpen ({ "4:Sounds:C:\\Sounds", "C:\\Sounds\\\"Rock\" & <Roll> 'Kits'" }, true);

    const auto xml = phazite::ui::writeOpenRows (open);
    REQUIRE (xml != nullptr);
    CHECK (xml->hasTagName ("OPEN"));
    CHECK (xml->getStringAttribute ("id") == juce::String ("root"));
    REQUIRE (xml->getNumChildElements() == 2);
    CHECK (xml->getChildElement (0)->getStringAttribute ("id") == juce::String ("2:Effects:"));
    CHECK (xml->getChildElement (1)->getStringAttribute ("id") == juce::String ("4:Sounds:C:\\Sounds"));
    CHECK (xml->getChildElement (1)->getNumChildElements() == 2);

    // As the settings hold it, a line of text, and back.
    const auto text = xml->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader());
    CHECK_FALSE (text.containsChar ('\n'));
    const auto parsed = juce::parseXML (text);
    REQUIRE (parsed != nullptr);
    CHECK (phazite::ui::readOpenRows (*parsed) == open); // the quoted name among them, as it was

    // What JUCE's own tree writes besides (a CLOSED row, the rows selected) is no open row; nor is another element.
    const auto juces =
        juce::parseXML (R"(<OPEN id="root"><CLOSED id="2:Effects:"/><SELECTED id="/root/x"/><OPEN id="b"/><OPEN id="a"/></OPEN>)");
    REQUIRE (juces != nullptr);
    CHECK (phazite::ui::readOpenRows (*juces).firstLevel == std::vector<OpenRow> { { "a", {} }, { "b", {} } });
    CHECK (phazite::ui::readOpenRows (juce::XmlElement ("CLOSED")) == OpenRows());
}
