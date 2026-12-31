// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestHelpers.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"

#include <cmath>

TEST_CASE ("Every icon reads as a drawing that can be recolored")
{
    using phazite::ui::Icon;

    for (const auto icon :
         { Icon::play,      Icon::stop,        Icon::record,      Icon::capture,    Icon::keyboard,    Icon::search,    Icon::detach,
           Icon::plus,      Icon::magnet,      Icon::loop,        Icon::metronome,  Icon::collapseAll, Icon::expanded,  Icon::folded,
           Icon::smartTool, Icon::draw,        Icon::paint,       Icon::slice,      Icon::slip,        Icon::mute,      Icon::erase,
           Icon::select,    Icon::zoom,        Icon::folder,      Icon::openFolder, Icon::expandAll,   Icon::addFolder, Icon::favorite,
           Icon::recent,    Icon::sound,       Icon::midi,        Icon::instrument, Icon::effect,      Icon::preview,   Icon::download,
           Icon::close,     Icon::frozen,      Icon::lowLatency,  Icon::power,      Icon::alias,       Icon::normalize, Icon::follow,
           Icon::info,      Icon::error,       Icon::clearSearch, Icon::filter,     Icon::reverse,     Icon::ghost,     Icon::volume,
           Icon::stepBack,  Icon::stepForward, Icon::goesTo,      Icon::question,   Icon::warning })
    {
        CAPTURE ((int) icon);
        const auto drawable = phazite::ui::createIcon (icon);
        REQUIRE (drawable != nullptr);
        CHECK_FALSE (drawable->getDrawableBounds().isEmpty());

        // Drawn in black, so that IconButton can swap black for the theme's color.
        CHECK (drawable->replaceColour (juce::Colours::black, juce::Colours::red));
    }
}

namespace
{
using phazite::ui::Icon;
using phazite::ui::IconFit;

// An icon painted in black on a clear square so many pixels across, in the square less so much at each edge. Painted
// by JUCE's own renderer, the same on every system.
juce::Image paintIcon (Icon icon, int size, IconFit fit, float inset = 0.0f)
{
    const auto drawable = phazite::ui::createIcon (icon);
    REQUIRE (drawable != nullptr);
    juce::Image image (juce::Image::ARGB, size, size, true, juce::SoftwareImageType());

    {
        juce::Graphics g (image);
        phazite::ui::drawIconWithin (g, *drawable, image.getBounds().toFloat().reduced (inset), fit);
    }

    return image;
}

// How much ink a column holds, in pixels: across a line that runs along the image, the line's thickness.
float getInkDown (const juce::Image& image, int x)
{
    auto ink = 0.0f;

    for (int y = 0; y < image.getHeight(); ++y)
        ink += image.getPixelAt (x, y).getFloatAlpha();

    return ink;
}

// The box around the pixels that are inked at least a quarter.
juce::Rectangle<int> getInkBox (const juce::Image& image)
{
    auto left = image.getWidth(), top = image.getHeight(), right = 0, bottom = 0;

    for (int y = 0; y < image.getHeight(); ++y)
    {
        for (int x = 0; x < image.getWidth(); ++x)
        {
            if (image.getPixelAt (x, y).getFloatAlpha() >= 0.25f)
            {
                left = juce::jmin (left, x);
                top = juce::jmin (top, y);
                right = juce::jmax (right, x + 1);
                bottom = juce::jmax (bottom, y + 1);
            }
        }
    }

    return juce::Rectangle<int>::leftTopRightBottom (left, top, right, bottom);
}
} // namespace

TEST_CASE ("An icon's lines are as thick at every size it is drawn at")
{
    // Minimise is one line across its frame's middle.
    for (const auto size : { 10, 12, 14, 16, 24, 48 })
    {
        CAPTURE (size);
        CHECK (getInkDown (paintIcon (Icon::minimiseWindow, size, IconFit::frame), size / 2)
               == doctest::Approx (phazite::ui::iconLineWeight).epsilon (0.05));
        CHECK (getInkDown (paintIcon (Icon::minimiseWindow, size, IconFit::drawing), size / 2)
               == doctest::Approx (phazite::ui::iconLineWeight).epsilon (0.05));
    }

    // One icon keeps its lines as it is drawn at one size, then at another.
    const auto icon = phazite::ui::createIcon (Icon::minimiseWindow);
    REQUIRE (icon != nullptr);

    for (const auto size : { 24, 12, 24 })
    {
        CAPTURE (size);
        juce::Image image (juce::Image::ARGB, size, size, true, juce::SoftwareImageType());

        {
            juce::Graphics g (image);
            phazite::ui::drawIconWithin (g, *icon, image.getBounds().toFloat());
        }

        CHECK (getInkDown (image, size / 2) == doctest::Approx (phazite::ui::iconLineWeight).epsilon (0.05));
    }
}

TEST_CASE ("By its frame, a small icon stays small beside a full one, in the middle of its area")
{
    // In 44 pixels each of the 22 units a drawing takes is 2 pixels. A chevron pointing right is 6 units by 12 between
    // its lines' middles, in the frame's middle; Record's circle fills its frame.
    // Stretched to its area, as JUCE's drawWithin() would, the chevron would be 44 pixels tall.
    const auto chevron = getInkBox (paintIcon (Icon::folded, 44, IconFit::frame));
    CHECK (chevron.getWidth() >= 12);
    CHECK (chevron.getWidth() <= 15);
    CHECK (chevron.getHeight() >= 24);
    CHECK (chevron.getHeight() <= 27);
    CHECK (std::abs (chevron.getCentreX() - 22) <= 1);
    CHECK (std::abs (chevron.getCentreY() - 22) <= 1);

    const auto circle = getInkBox (paintIcon (Icon::record, 44, IconFit::frame));
    CHECK (circle.getX() <= 2);
    CHECK (circle.getY() <= 2);
    CHECK (circle.getRight() >= 42);
    CHECK (circle.getBottom() >= 42);

    // In the 16 pixels of a button's icon, a full icon reaches the edges, its lines as Lucide draws them.
    CHECK (getInkBox (paintIcon (Icon::record, 16, IconFit::frame)) == juce::Rectangle<int> (0, 0, 16, 16));
}

TEST_CASE ("By its drawing, each glyph fills its area, whatever its size beside the others")
{
    // The window's buttons: a line, a square, two squares and a cross, each 10 pixels across in the middle of 20.
    for (const auto icon : { Icon::minimiseWindow, Icon::maximiseWindow, Icon::restoreWindow, Icon::close })
    {
        CAPTURE ((int) icon);
        const auto box = getInkBox (paintIcon (icon, 20, IconFit::drawing, 5.0f));
        CHECK (box.getX() >= 5);
        CHECK (box.getX() <= 6); // a line's round end, or a corner, inks its last pixel less than a quarter
        CHECK (box.getRight() >= 14);
        CHECK (box.getRight() <= 15);

        if (icon != Icon::minimiseWindow)
        {
            CHECK (box.getY() >= 5);
            CHECK (box.getY() <= 6);
            CHECK (box.getBottom() >= 14);
            CHECK (box.getBottom() <= 15);
        }
    }

    // By its frame the cross is smaller: 12 units of the 22 between its lines' middles, 5.5 pixels of the 10.
    const auto framed = getInkBox (paintIcon (Icon::close, 20, IconFit::frame, 5.0f));
    CHECK (framed.getWidth() >= 6);
    CHECK (framed.getWidth() <= 8);
}

TEST_CASE ("In an area that isn't square, an icon is as big as the short side lets it be, in the middle")
{
    // The title bar's search icon gets its row's height; a 16-pixel icon in the middle of 40 by 16, and of 16 by 40.
    const auto drawable = phazite::ui::createIcon (Icon::record);
    REQUIRE (drawable != nullptr);

    for (const auto wide : { true, false })
    {
        CAPTURE (wide);
        juce::Image image (juce::Image::ARGB, wide ? 40 : 16, wide ? 16 : 40, true, juce::SoftwareImageType());

        {
            juce::Graphics g (image);
            phazite::ui::drawIconWithin (g, *drawable, image.getBounds().toFloat());
        }

        CHECK (getInkBox (image) == (wide ? juce::Rectangle<int> (12, 0, 16, 16) : juce::Rectangle<int> (0, 12, 16, 16)));
    }
}

TEST_CASE ("Phazite's logo reads as a drawing in its own colours, a hexagon with a glowing face, and as the window's icon")
{
    const auto logo = phazite::ui::createLogo();
    REQUIRE (logo != nullptr);
    // A hexagon standing on a point, as tall as the app's icon's largest size, which juceaide makes only from a drawing at
    // least that big (CMakeLists.txt).
    const auto bounds = logo->getDrawableBounds();
    CHECK (bounds.getY() == doctest::Approx (0.0f));
    CHECK (bounds.getHeight() == doctest::Approx (256.0f));
    CHECK (bounds.getWidth() / bounds.getHeight() == doctest::Approx (std::sqrt (3.0f) / 2.0f).epsilon (0.001));

    // In its own colours, whatever the theme: transparent around it, a frame of blue faces, and a smaller cube in it in
    // darker, blue-tinted faces.
    const auto image = phazite::ui::createLogoImage (64);
    REQUIRE (image.isValid());
    CHECK (image.getWidth() == 64);
    CHECK (image.getHeight() == 64);
    CHECK (image.getPixelAt (0, 0).getAlpha() == 0); // outside the hexagon: the corner
    const auto frame = image.getPixelAt (10, 32);    // the frame's left face
    CHECK (frame.getAlpha() == 255);
    CHECK (frame.getBlue() > frame.getRed() + 100);
    const auto cube = image.getPixelAt (20, 32); // the cube's left face
    CHECK (cube.getAlpha() == 255);
    CHECK (cube.getBrightness() < frame.getBrightness() - 0.4f);
    const auto cubeTop = image.getPixelAt (32, 22); // the cube's top
    CHECK (cubeTop.getBlue() > cubeTop.getRed() + 60);
    CHECK_FALSE (phazite::ui::createLogoImage (0).isValid());
}
