// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Icons.h"
#include "LookAndFeel.h"
#include "Materials.h"

#include <PhaziteData.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <utility>

namespace phazite::ui
{
namespace
{
    constexpr float iconSize = 16.0f;

    const char* getFileName (Icon icon)
    {
        switch (icon)
        {
            case Icon::play:
                return "play.svg";
            case Icon::stop:
                return "square.svg";
            case Icon::record:
                return "circle.svg";
            case Icon::capture:
                return "clock-arrow-down.svg";
            case Icon::keyboard:
                return "keyboard-music.svg";
            case Icon::search:
                return "search.svg";
            case Icon::detach:
                return "app-window.svg";
            case Icon::plus:
                return "plus.svg";
            case Icon::magnet:
                return "magnet.svg";
            case Icon::loop:
                return "repeat.svg";
            case Icon::metronome:
                return "metronome.svg";
            case Icon::expanded:
                return "chevron-down.svg";
            case Icon::folded:
                return "chevron-right.svg";
            case Icon::collapseAll:
                return "fold-vertical.svg";
            case Icon::expandAll:
                return "unfold-vertical.svg";
            case Icon::stepBack:
                return "chevron-left.svg";
            case Icon::stepForward:
                return "chevron-right.svg";
            case Icon::smartTool:
                return "mouse-pointer-2.svg";
            case Icon::draw:
                return "pencil.svg";
            case Icon::paint:
                return "paintbrush.svg";
            case Icon::slice:
                return "scissors.svg";
            case Icon::slip:
                return "move-horizontal.svg";
            case Icon::mute:
                return "volume-x.svg";
            case Icon::erase:
                return "eraser.svg";
            case Icon::select:
                return "square-dashed.svg";
            case Icon::zoom:
                return "zoom-in.svg";
            case Icon::follow:
                return "locate-fixed.svg";
            case Icon::info:
                return "info.svg";
            case Icon::error:
                return "circle-x.svg";
            case Icon::folder:
                return "folder.svg";
            case Icon::openFolder:
                return "folder-open.svg";
            case Icon::addFolder:
                return "folder-plus.svg";
            case Icon::returnTrack:
                return "corner-down-left.svg";
            case Icon::favorite:
                return "star.svg";
            case Icon::recent:
                return "clock.svg";
            case Icon::sound:
                return "audio-lines.svg";
            case Icon::midi:
                return "music.svg";
            case Icon::instrument:
                return "piano.svg";
            case Icon::effect:
                return "sliders-horizontal.svg";
            case Icon::preview:
                return "headphones.svg";
            case Icon::download:
                return "download.svg";
            case Icon::close:
                return "x.svg";
            case Icon::frozen:
                return "snowflake.svg";
            case Icon::lowLatency:
                return "zap.svg";
            case Icon::power:
                return "power.svg";
            case Icon::alias:
                return "link.svg";
            case Icon::normalize:
                return "arrow-up-to-line.svg";
            case Icon::reverse:
                return "rewind.svg";
            case Icon::ghost:
                return "ghost.svg";
            case Icon::volume:
                return "volume-2.svg";
            case Icon::maximizePanel:
                return "maximize-2.svg";
            case Icon::restorePanels:
                return "minimize-2.svg";
            case Icon::library:
                return "library.svg";
            case Icon::project:
                return "clipboard-list.svg";
            case Icon::reload:
                return "rotate-cw.svg";
            case Icon::history:
                return "rotate-ccw-clock.svg";
            case Icon::settings:
                return "settings.svg";
            case Icon::check:
                return "check.svg";
            case Icon::branch:
                return "git-branch.svg";
            case Icon::moreActions:
                return "ellipsis.svg";
            case Icon::song:
                return "file-music.svg";
            case Icon::menu:
                return "menu.svg";
            case Icon::undo:
                return "undo-2.svg";
            case Icon::redo:
                return "redo-2.svg";
            case Icon::layout:
                return "layout-dashboard.svg";
            case Icon::minimiseWindow:
                return "minus.svg";
            case Icon::maximiseWindow:
                return "square.svg";
            case Icon::restoreWindow:
                return "copy.svg";
            case Icon::clearSearch:
                return "list-x.svg";
            case Icon::filter:
                return "funnel.svg";
        }

        return "";
    }

    // A file compiled into the app (PhaziteData), by its name, as text; empty if there is none.
    juce::String getResourceText (const juce::String& fileName)
    {
        for (int i = 0; i < PhaziteData::namedResourceListSize; ++i)
        {
            if (fileName != PhaziteData::originalFilenames[i])
                continue;

            int size = 0;

            if (const auto* data = PhaziteData::getNamedResource (PhaziteData::namedResourceList[i], size))
                return juce::String::fromUTF8 (data, size);
        }

        return {};
    }
} // namespace

namespace
{
    // Each icon read from its SVG once, and copied for each that shows it: reading one (parsing it and stroking its lines)
    // is most of what a button with an icon costs as it is made, and the window makes dozens as it starts. Message thread;
    // deleted as JUCE shuts down.
    class ReadIcons final : private juce::DeletedAtShutdown
    {
    public:
        ~ReadIcons() override { clearSingletonInstance(); }

        const juce::Drawable* get (Icon icon, bool filled)
        {
            auto& read = icons[{ icon, filled }];

            if (read == nullptr)
            {
                // Lucide draws in "currentColor", which JUCE reads as black (madeIconColour): the colour that the icons'
                // tints replace.
                auto text = getResourceText (getFileName (icon));

                if (text.isEmpty())
                    return nullptr;

                if (filled)
                    // not user text: an icon's SVG markup
                    text = text.replace ("fill=\"none\"", "fill=\"#000000\"");

                read = juce::Drawable::createFromSVGString (text);
            }

            return read.get();
        }

        JUCE_DECLARE_SINGLETON_INLINE (ReadIcons, false)

    private:
        std::map<std::pair<Icon, bool>, std::unique_ptr<juce::Drawable>> icons;
    };
} // namespace

std::unique_ptr<juce::Drawable> createIcon (Icon icon, bool filled)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const auto* read = ReadIcons::getInstance()->get (icon, filled);
    return read != nullptr ? read->createCopy() : nullptr;
}

std::unique_ptr<juce::Drawable> createLogo()
{
    const auto text = getResourceText ("phazite.svg");
    return text.isEmpty() ? nullptr : juce::Drawable::createFromSVGString (text);
}

juce::Image createLogoImage (int size)
{
    const auto logo = createLogo();

    if (logo == nullptr || size <= 0)
        return {};

    juce::Image image (juce::Image::ARGB, size, size, true);
    juce::Graphics g (image);
    logo->drawWithin (g, image.getBounds().toFloat(), juce::RectanglePlacement::centred, 1.0f);
    return image;
}

//==============================================================================
namespace
{
    // Lucide draws every icon in a frame of 24 units and keeps it a unit inside the frame's edges, so the frame less
    // that padding is what a full-size icon fills.
    constexpr float framePadding = 1.0f;

    // Each path of an icon, as JUCE reads an SVG: paths, in groups. The functions below take the paths and their groups
    // as Lucide's are, in the frame's own units: none scaled by a transform of its own.
    template <typename Function>
    void forEachPath (juce::Drawable& drawable, Function&& function)
    {
        if (auto* group = dynamic_cast<juce::DrawableComposite*> (&drawable))
        {
            for (int i = 0; i < group->getNumChildren(); ++i)
                forEachPath (group->getChild (i), function);
        }
        else if (auto* path = dynamic_cast<juce::DrawablePath*> (&drawable))
        {
            function (*path);
        }
    }

    // The icon's lines made so thick, in its drawing's units; those that are so already stay as they are, so an icon
    // drawn again at the size it was drawn at last costs nothing here.
    void setLineThickness (juce::Drawable& icon, float thickness)
    {
        forEachPath (icon,
                     [thickness] (juce::DrawablePath& path)
                     {
                         const auto now = path.getStrokeType().getStrokeThickness();

                         if (now > 0.0f && ! juce::approximatelyEqual (now, thickness, juce::absoluteTolerance (0.001f)))
                             path.setStrokeThickness (thickness);
                     });
    }

    // The box around the middles of an icon's lines and around what it fills, or nothing if it draws nothing. A line
    // straight across or down has a box with no height or width, which a union of rectangles would leave out.
    std::optional<juce::Rectangle<float>> getLinesBox (juce::Drawable& icon)
    {
        std::optional<juce::Rectangle<float>> all;

        forEachPath (icon,
                     [&all] (juce::DrawablePath& path)
                     {
                         if (path.getPath().isEmpty())
                             return;

                         const auto box = path.getPath().getBoundsTransformed (path.getDrawableTransform());
                         all = all.has_value() ? juce::Rectangle<float>::leftTopRightBottom (juce::jmin (all->getX(), box.getX()),
                                                                                             juce::jmin (all->getY(), box.getY()),
                                                                                             juce::jmax (all->getRight(), box.getRight()),
                                                                                             juce::jmax (all->getBottom(), box.getBottom()))
                                               : box;
                     });

        return all;
    }
} // namespace

void drawIconWithin (juce::Graphics& g, juce::Drawable& icon, juce::Rectangle<float> area, IconFit fit, float opacity)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (area.isEmpty())
        return;

    if (fit == IconFit::frame)
    {
        // The frame is the SVG's own (JUCE gives a parsed SVG's as its content bounds).
        const auto frame = icon.getContentBounds().reduced (framePadding);

        if (frame.isEmpty())
            return;

        const auto scale = juce::jmin (area.getWidth() / frame.getWidth(), area.getHeight() / frame.getHeight());
        setLineThickness (icon, iconLineWeight / scale);
        icon.draw (g, opacity, juce::RectanglePlacement (juce::RectanglePlacement::centred).getTransformToFit (frame, area));
        return;
    }

    // What it draws fills the area: its lines' outer edges, which are half a line outside their middles, reach the
    // area's, in the direction that fills first.
    const auto lines = getLinesBox (icon);

    if (! lines.has_value())
        return;

    const auto scaleAlong = [] (float room, float length) { return length > 0.0f ? room / length : std::numeric_limits<float>::max(); };
    const auto scale = juce::jmin (scaleAlong (area.getWidth() - iconLineWeight, lines->getWidth()),
                                   scaleAlong (area.getHeight() - iconLineWeight, lines->getHeight()));

    if (scale <= 0.0f || scale >= std::numeric_limits<float>::max())
        return;

    setLineThickness (icon, iconLineWeight / scale);
    icon.draw (g, opacity,
               juce::AffineTransform::translation (-lines->getCentreX(), -lines->getCentreY())
                   .scaled (scale)
                   .translated (area.getCentreX(), area.getCentreY()));
}

//==============================================================================
TintedIcon::TintedIcon (Icon i)
    : icon (i),
      drawable (createIcon (i))
{
}

void TintedIcon::draw (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour newColour, IconFit fit)
{
    if (drawable == nullptr)
        return;

    if (newColour != colour)
    {
        drawable->replaceColour (colour, newColour);
        colour = newColour;
    }

    drawIconWithin (g, *drawable, area, fit);
}

namespace
{
    // An icon's picture, drawOnPixels()'s: its icon, its size, the window's scale, where it starts within a pixel and its colour.
    struct IconPictureKey
    {
        Icon icon {};
        float width = 0.0f, height = 0.0f, scale = 0.0f;
        juce::Point<float> phase {};
        juce::uint32 colour = 0;

        bool operator== (const IconPictureKey& other) const
        {
            return icon == other.icon && juce::exactlyEqual (width, other.width) && juce::exactlyEqual (height, other.height)
                   && juce::exactlyEqual (scale, other.scale) && juce::exactlyEqual (phase.x, other.phase.x)
                   && juce::exactlyEqual (phase.y, other.phase.y) && colour == other.colour;
        }
    };

    struct IconPicture
    {
        IconPictureKey key {};
        juce::Image image {};
        juce::uint64 used = 0;
    };

    // The pictures, shared by every TintedIcon, up to a limit, past which the one used longest ago is made again as the new
    // one: a window shows a few kinds (a switch on, off, under the pointer, soloed; a few sizes), each at up to four places
    // within a pixel along each side at a scale that isn't whole, which a view scrolled there walks through (as the looks'
    // parts' pictures are kept: Materials.cpp, drawPart()).
    class KeptIconPictures final : private juce::DeletedAtShutdown
    {
    public:
        ~KeptIconPictures() override { clearSingletonInstance(); }

        template <typename Make>
        const juce::Image& find (const IconPictureKey& key, Make&& make)
        {
            ++clock;

            for (auto& picture : pictures)
            {
                if (picture.key == key)
                {
                    picture.used = clock;
                    return picture.image;
                }
            }

            ++made;
            auto& picture = pictures.size() < limit ? pictures.emplace_back()
                                                    : *std::min_element (
                                                          pictures.begin(), pictures.end(),
                                                          [] (const IconPicture& a, const IconPicture& b) { return a.used < b.used; });
            picture = { .key = key, .image = make(), .used = clock };
            return picture.image;
        }

        int made = 0;

        JUCE_DECLARE_SINGLETON_SINGLETHREADED_INLINE (KeptIconPictures, false)

    private:
        static constexpr size_t limit = 64;
        std::deque<IconPicture> pictures; // a deque: a picture found stays where it is as others are added
        juce::uint64 clock = 0;
    };
} // namespace

void TintedIcon::drawOnPixels (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour newColour, juce::Point<float> origin)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (drawable == nullptr || area.isEmpty())
        return;

    // Where it starts in its window's pixels: the whole pixel it starts in, and its place within it in quarters of a pixel,
    // as a shape's parts' pictures are placed (Materials.cpp, drawPart(); JUCE workaround W75). At the window's own scale,
    // below 100 % too, so that its thin lines are drawn at the pixels they show on, sharp.
    constexpr float steps = 4.0f;
    const auto scale = g.getInternalContext().getPhysicalPixelScaleFactor();
    const auto at = (origin + area.getTopLeft()) * scale;
    const auto whole = juce::Point<float> (std::floor (at.x * steps + 0.5f), std::floor (at.y * steps + 0.5f)) / steps;
    const auto first = juce::Point<float> (std::floor (whole.x), std::floor (whole.y));
    const IconPictureKey key { .icon = icon,
                               .width = area.getWidth(),
                               .height = area.getHeight(),
                               .scale = scale,
                               .phase = whole - first,
                               .colour = newColour.getARGB() };

    const auto& picture = KeptIconPictures::getInstance()->find (
        key,
        [&]
        {
            // A pixel round it for its lines' soft edges.
            const auto width = (int) std::ceil (area.getWidth() * scale + key.phase.x) + 2;
            const auto height = (int) std::ceil (area.getHeight() * scale + key.phase.y) + 2;
            juce::Image image (juce::Image::ARGB, width, height, true, juce::SoftwareImageType());

            {
                juce::Graphics inPicture (image);
                inPicture.addTransform (juce::AffineTransform::scale (scale).translated (key.phase.x + 1.0f, key.phase.y + 1.0f));
                draw (inPicture, area.withPosition (0.0f, 0.0f), newColour);
            }

            return juce::NativeImageType().convert (image);
        });

    // Whole, as JUCE draws an image at the opacity of the colour set last, where the picture holds its own colour's; and on
    // whole pixels: at a scale that isn't whole the transform JUCE makes of this one and its own lands a hair off the whole
    // pixel the picture starts in, as 1 / 1.5 isn't exact, which the low resampling quality rounds to it, where a better one
    // blended the picture over the pixels beside it (RenderingHelpers' renderImage(), juce_graphics/native/
    // juce_RenderingHelpers.h). JUCE workaround 77 (docs/juce-workarounds.md)
    const juce::Graphics::ScopedSaveState state (g);
    g.setOpacity (1.0f);
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImageTransformed (picture,
                            juce::AffineTransform::translation (first.x - 1.0f, first.y - 1.0f).scaled (1.0f / scale).translated (-origin));
}

int getIconPicturesMade()
{
    return KeptIconPictures::getInstance()->made;
}

//==============================================================================
IconButton::IconButton (const juce::String& title, Icon i)
    : juce::Button ({}),
      icon (i),
      drawable (createIcon (i))
{
    setName (title);
    setTitle (title);
}

void IconButton::setIcon (Icon newIcon)
{
    if (icon == newIcon && drawable != nullptr)
        return;

    icon = newIcon;
    drawable = createIcon (newIcon);
    drawableColour = juce::Colour (madeIconColour);
    repaint();
}

void IconButton::setQuiet (bool shouldBeQuiet)
{
    quiet = shouldBeQuiet;
    repaint();
}

void IconButton::setBare (bool shouldBeBare)
{
    bare = shouldBeBare;
    repaint();
}

void IconButton::setToolbarStyle (bool isToolbar)
{
    toolbar = isToolbar;
    repaint();
}

void IconButton::setAccented (bool shouldBeAccented)
{
    accented = shouldBeAccented;
    repaint();
}

void IconButton::setAttention (bool shouldAskForAttention)
{
    if (std::exchange (attention, shouldAskForAttention) != shouldAskForAttention)
        repaint();
}

void IconButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    const auto& p = getPalette (*this);
    const bool on = getToggleState() || accented;

    if (bare)
    {
        // Its focus outline alone, as a quiet key draws it (ui/theme/Materials.h), with no wash.
        if (isDrawnFocused (*this))
        {
            const auto bounds = getLocalBounds().toFloat();
            drawKey (g, getLook (*this), p,
                     { .intent = getButtonIntent (*this),
                       .face = KeyFace::quiet,
                       .legend = KeyLegend::icon,
                       .state = { .enabled = isEnabled(), .focused = true, .alpha = isEnabled() ? 1.0f : 0.5f },
                       .shape = MaterialShape::rounded (bounds, cornerRadius),
                       .bounds = bounds,
                       .origin = getWindowOrigin (*this) });
        }
    }
    else if (attention && ! on)
    {
        getLookAndFeel().drawButtonBackground (g, *this, p.surfaceRaised.interpolatedWith (p.warning, attentionTint), isHighlighted,
                                               isDown);
    }
    else if ((toolbar || quiet) && (! on || getButtonRole (*this) == ButtonRole::neither))
    {
        // A key of a toolbar (ui/theme/Materials.h): as VS Code's toolbars' buttons, no border, the hover wash under the
        // pointer, the focus outline with the keyboard; the window's toolbars' in their own washes, with a menu item's corners.
        // On, it is drawn as a button that is on is (LookAndFeel::drawButtonBackground()): lit while it is a switch, else
        // filled in its on colour, in the button's shape. In a corner of its panel's card, its corners concentric with the
        // card's (getCornerInCard()).
        const auto bounds = getLocalBounds().toFloat();
        const auto focused = isDrawnFocused (*this);
        const auto corner = getCornerInCard (*this, toolbar && ! on ? itemCornerRadius : cornerRadius);
        drawKey (g, getLook (*this), p,
                 { .intent = getButtonIntent (*this),
                   .face = toolbar ? KeyFace::toolbar : KeyFace::quiet,
                   .legend = KeyLegend::icon,
                   .state = { .enabled = isEnabled(),
                              .over = isHighlighted,
                              .down = isDown,
                              .on = on,
                              .focused = focused,
                              .alpha = isEnabled() ? 1.0f : 0.5f },
                   .shape = on ? MaterialShape::joined (bounds, corner, isConnectedOnLeft(), isConnectedOnRight())
                               : MaterialShape::rounded (bounds, corner),
                   .bounds = bounds,
                   .fill = on ? findColour (juce::TextButton::buttonOnColourId) : juce::Colour(),
                   .joinLine = findColour (juce::TextButton::textColourOnId).withAlpha (0.4f),
                   .lit = on && isDrawnAsSwitch (*this),
                   .accented = accented,
                   .litIn = isOnInOwnColour (*this) ? LitIn::ownColour : LitIn::switchColours,
                   .origin = getWindowOrigin (*this) });
    }
    else
    {
        getLookAndFeel().drawButtonBackground (
            g, *this, findColour (on ? juce::TextButton::buttonOnColourId : juce::TextButton::buttonColourId), isHighlighted, isDown);
    }

    // Lit, in a lit key's ink (ui/theme/Materials.h): a switch that is on, or a key filled in its on colour.
    const auto look = getLook (*this);
    const auto intent = getButtonIntent (*this);
    const auto ink = isDrawnAsSwitch (*this) ? getLitInk (look, p, { .kind = LitKind::switchedOn, .intent = intent })
                     : on                    ? getLitInk (look, p,
                                                          { .kind = LitKind::filled,
                                                            .intent = intent,
                                                            .ink = p.textOnAccent,
                                                            .onColour = findColour (juce::TextButton::buttonOnColourId),
                                                            .accented = accented || getButtonRole (*this) != ButtonRole::neither })
                     : bare                  ? (isHighlighted || isDown ? p.text : p.textMuted)
                     : toolbar               ? p.textMuted
                                             : p.text;
    const auto colour = ink.withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f);
    const auto label = getButtonText();
    const auto font = juce::Font (juce::FontOptions (TextSize::body));
    const auto gap = label.isEmpty() ? 0.0f : (float) Space::s;
    const auto textWidth = label.isEmpty() ? 0.0f : juce::GlyphArrangement::getStringWidth (font, label);

    // The icon and the text, centered together. A button too small for the usual margins gets smaller ones.
    const auto margin = juce::jlimit (0.0f, (float) Space::s, ((float) getWidth() - iconSize) / 2.0f);
    const auto area = getLocalBounds().toFloat().reduced (margin, 0.0f);
    auto content = area.withSizeKeepingCentre (juce::jmin (area.getWidth(), iconSize + gap + textWidth), area.getHeight());

    if (drawable != nullptr)
    {
        if (drawableColour != colour)
        {
            drawable->replaceColour (drawableColour, colour);
            drawableColour = colour;
        }

        drawIconWithin (g, *drawable, content.removeFromLeft (iconSize).withSizeKeepingCentre (iconSize, iconSize));
    }

    if (label.isNotEmpty())
    {
        content.removeFromLeft (gap);
        g.setColour (colour);
        g.setFont (font);
        g.drawText (label, content, juce::Justification::centredLeft, true);
    }
}
} // namespace phazite::ui
