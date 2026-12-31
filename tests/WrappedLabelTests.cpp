// SPDX-License-Identifier: AGPL-3.0-or-later
// The label that shows its text whole, on as many lines as it takes (src/ui/components/WrappedLabel.h): what the notices, a
// lesson's card and the Shared Songs window say.
#include "PaintCheck.h"
#include "TestLabels.h"
#include "UiTestHelpers.h"
#include "ui/components/WrappedLabel.h"
#include "ui/theme/DesignTokens.h"

#include <cstdlib>
#include <functional>
#include <initializer_list>

namespace
{
// What an export for another DAW says on Windows: it ends in a path, whose backslashes are no places for a line to end.
constexpr const char* endsInPath = R"(Phazite wrote Demo.dawproject into C:\Users\Me\Documents\Phazite\Projects\Demo\Renders.)";

// Gives a label a text, in the size of most of Phazite's, to be written from its top left.
void showText (juce::Label& label, const juce::String& text)
{
    label.setFont (juce::FontOptions (phazite::ui::TextSize::body));
    label.setJustificationType (juce::Justification::topLeft);
    label.setMinimumHorizontalScale (1.0f);
    label.setText (text, juce::dontSendNotification);
}

// How many pixels of two pictures differ by more than a rounding would make.
int countDifferentPixels (const juce::Image& a, const juce::Image& b)
{
    REQUIRE (a.getBounds() == b.getBounds());
    const juce::Image::BitmapData first (a, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData second (b, juce::Image::BitmapData::readOnly);
    const auto differ = [] (juce::uint8 x, juce::uint8 y) { return std::abs ((int) x - (int) y) > 4; };
    int different = 0;

    for (int y = 0; y < a.getHeight(); ++y)
    {
        for (int x = 0; x < a.getWidth(); ++x)
        {
            const auto one = first.getPixelColour (x, y);
            const auto other = second.getPixelColour (x, y);

            if (differ (one.getAlpha(), other.getAlpha()) || differ (one.getRed(), other.getRed())
                || differ (one.getGreen(), other.getGreen()) || differ (one.getBlue(), other.getBlue()))
                ++different;
        }
    }

    return different;
}
} // namespace

TEST_CASE ("What a label shows of its text is told by the letters it draws")
{
    const phazite::test::AppFontLook look;
    juce::Label label;
    showText (label, "Saved.\nBut the last words need a line of their own.");
    label.setSize (400, 40);
    CHECK (phazite::test::showsWhole (label));
    label.setSize (400, 20); // the first line's height
    CHECK_FALSE (phazite::test::showsWhole (label));

    // Cut short with dots, or with dots of its own.
    showText (label, "Looking for the song's notes");
    CHECK (phazite::test::showsWhole (label));
    label.setSize (100, 20);
    CHECK_FALSE (phazite::test::showsWhole (label));
    showText (label, juce::String::fromUTF8 ("Looking\xe2\x80\xa6"));
    CHECK (phazite::test::showsWhole (label));
}

TEST_CASE ("A wrapped label as tall as it asks to be shows all of its text, however narrow it is and whatever its last word")
{
    const phazite::test::AppFontLook look;

    for (const auto& border : { juce::BorderSize<int> (1, 5, 1, 5), juce::BorderSize<int> (0), juce::BorderSize<int> (12) })
    {
        phazite::ui::WrappedLabel label;
        label.setBorderSize (border);
        CAPTURE (border.getTop());

        for (const auto& text :
             { juce::String ("Phazite saved the song."),
               juce::String ("Phazite couldn't save your changes automatically. Save the project to try again now."),
               juce::String (endsInPath), juce::String (endsInPath) + " It is 3 minutes long.", juce::String::repeatedString ("m", 100),
               juce::String ("Saved.\n\nBut not its sounds."), juce::String ("\n\nSaved.\n") })
        {
            showText (label, text);
            CAPTURE (text);

            for (int width = 60; width <= 460; width += 3)
            {
                CAPTURE (width);
                label.setSize (width, label.getHeightFor (width));
                CHECK (phazite::test::showsWhole (label));
            }
        }

        for (const auto* nothing : { "", " \n" })
        {
            showText (label, nothing);
            CHECK (label.getHeightFor (300) == 0);
        }
    }
}

TEST_CASE ("A wrapped label draws a text just as JUCE's label does, and draws anew what changes of it")
{
    const phazite::test::AppFontLook look;
    phazite::ui::WrappedLabel ours;
    juce::Label theirs;
    juce::Image before;

    const auto change = [&] (const char* what, const std::function<void (juce::Label&)>& make)
    {
        CAPTURE (what);
        make (ours);
        make (theirs);
        CHECK (phazite::test::showsWhole (ours));
        CHECK (phazite::test::showsWhole (theirs));
        const auto picture = phazite::test::paintComponent (ours);
        CHECK (countDifferentPixels (picture, phazite::test::paintComponent (theirs)) == 0);
        CHECK ((before.getBounds() != picture.getBounds() || countDifferentPixels (picture, before) > 0));
        before = picture;
    };

    change ("its size and its text",
            [] (juce::Label& label)
            {
                label.setSize (300, 200); // more than enough for each text
                showText (label, "Phazite couldn't save your changes automatically. Save the project to try again now.");
            });
    change ("its text", [] (juce::Label& label) { label.setText ("Phazite saved the song.", juce::dontSendNotification); });
    change ("its colour", [] (juce::Label& label) { label.setColour (juce::Label::textColourId, juce::Colours::orange); });
    change ("its font", [] (juce::Label& label) { label.setFont (juce::FontOptions (phazite::ui::TextSize::heading)); });
    change ("its place", [] (juce::Label& label) { label.setJustificationType (juce::Justification::centred); });
    change ("its border", [] (juce::Label& label) { label.setBorderSize (juce::BorderSize<int> (0, 100, 0, 0)); });
    change ("its width", [] (juce::Label& label) { label.setSize (240, 200); });
}

TEST_CASE ("JUCE's label cuts a text's last word short where it alone is longer than a line, and a wrapped label doesn't")
{
    // What a wrapped label draws its text itself for: once JUCE's shows this whole too, it needn't.
    const phazite::test::AppFontLook look;
    phazite::ui::WrappedLabel ours;
    juce::Label theirs;

    for (auto* label : std::initializer_list<juce::Label*> { &ours, &theirs })
    {
        showText (*label, endsInPath);
        label->setSize (300, 200); // more than enough for it
    }

    CHECK (phazite::test::showsWhole (ours));
    CHECK_FALSE (phazite::test::showsWhole (theirs));
}
