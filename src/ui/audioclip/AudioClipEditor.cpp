// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AudioClipEditor.h"
#include "model/mixer/MixerModel.h"
#include "ui/components/ValueText.h"
#include "ui/input/CommandUI.h"
#include "ui/playlist/ClipComponent.h"
#include "ui/playlist/ClipWaveform.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"
#include "ui/timeline/TimelineGesture.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <utility>
#include <vector>

#include <PhaziteText/ui-audioclip.h>
#include <PhaziteText/ui-playlist.h>
#include <PhaziteText/ui-timeline.h>
#include <PhaziteText/units.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::audioclip::audioClipEditor;
namespace units = ::phazite::text::units;

namespace
{
    // The fields in the tab row, each as wide as its longest value reads ("-60.0 dB", "+48 st", "+50 ct", "240.00 BPM"), and
    // how much each of the row's settings is needed where the row is too narrow for them all (ToolRow.h): the gain and the
    // pitch most, which every clip uses, then what a clip that follows the tempo needs, the fine tuning least.
    constexpr int gainWidth = 64, pitchWidth = 52, fineWidth = 52, tempoWidth = 84;
    constexpr int gainPriority = 70, pitchPriority = 68, normalizePriority = 60, followPriority = 58, reversePriority = 55,
                  tempoPriority = 50, finePriority = 40;
    constexpr double viewMargin = 0.02; // how much of the audio's length shows on either side of it, for its edges' grips

    // How far past the view's edges what the audio is drawn with may be placed: far enough for the largest handle to show
    // whole at an edge, and near enough that a float keeps every whole pixel (an edge of a four-minute file zoomed in to its
    // samples is tens of millions of pixels away).
    constexpr double drawReach = 64.0;

    // How the fields show their values.
    constexpr devices::ParameterInfo gainInfo { .id = "gain",
                                                .name = words::fields::gain,
                                                .minimum = minClipGain,
                                                .maximum = maxClipGain,
                                                .defaultValue = 0.0f,
                                                .unit = devices::Unit::decibels };
    constexpr devices::ParameterInfo pitchInfo { .id = "pitch",
                                                 .name = words::fields::pitch,
                                                 .minimum = -maxClipPitch,
                                                 .maximum = maxClipPitch,
                                                 .defaultValue = 0.0f,
                                                 .unit = devices::Unit::semitones };
    constexpr devices::ParameterInfo fineInfo { .id = "fine",
                                                .name = words::fields::fine,
                                                .minimum = -50.0f,
                                                .maximum = 50.0f,
                                                .defaultValue = 0.0f,
                                                .unit = devices::Unit::cents };

    // A pitch as whole semitones and the cents above or below them: within half a semitone, +50 cents rather than -50.
    std::pair<double, double> splitPitch (float pitch)
    {
        const auto semitones = std::ceil ((double) pitch - 0.5);
        return { semitones, std::round (((double) pitch - semitones) * 100.0) };
    }

    juce::String describeChannels (int channels)
    {
        return channels == 1   ? juce::String (words::channels::mono)
               : channels == 2 ? juce::String (words::channels::stereo)
                               : juce::String (words::channels::many (channels));
    }
} // namespace

//==============================================================================
// The clip's audio, with its handles, as one of the editor's parts that draw the time line (TimelineEditor::addTimelinePart()):
// its x 0 is the view's start. The hint bar shows what a drag does where the pointer is.
struct AudioClipEditor::Waveform : public juce::Component
{
    explicit Waveform (AudioClipEditor& e)
        : editor (e)
    {
        setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
        setTitle (words::audioTitle);
    }

    enum class Zone
    {
        none,
        trimStart,
        trimEnd,
        fadeIn,
        fadeOut,
        bendIn, // the handle in the middle of the fade's curve
        bendOut,
        warpMarker, // in the warp strip along the top: a marker, which drags
        hit,        // there, a hit in the audio, which a drag makes a marker of and moves
        warpStrip,  // the rest of it, over the audio: a double-click adds a marker
        audio       // inside the clip: moves its audio
    };

    AudioClipEditor& editor;
    std::unique_ptr<ClipWaveform> drawing; // the shown clip's, made by the editor's maker (none without one)
    ClipID drawnClip;
    Zone hovered = Zone::none, dragging = Zone::none; // under the pointer, and what the mouse went down on, lit while it is down
    std::unique_ptr<TimelineGesture> gesture;         // from mouse down to mouse up

    // Warping (AudioClipModel.h): the clip's markers and the hits in its audio as shown last (the hits once they are found),
    // and the time in the file of the marker or hit under the pointer, and of the one dragged.
    std::vector<WarpMarker> markers;
    std::optional<std::vector<WarpMarker>> hits;
    double hoveredTime = 0.0, draggedTime = 0.0;

    // Snapping: where what the drag places may go besides the grid, as it was as the drag began (the clip's start and end, its
    // markers and its hits, not what is dragged), and where it went, if onto one of them.
    std::vector<BeatPosition> snapTargets;
    std::optional<BeatPosition> snapped;

    static bool isBend (Zone zone) { return zone == Zone::bendIn || zone == Zone::bendOut; }
    static bool isWarp (Zone zone) { return zone == Zone::warpMarker || zone == Zone::hit || zone == Zone::warpStrip; }

    float beatToX (BeatPosition beat) const { return (float) editor.getView().beatToX (beat); }
    double xOf (BeatPosition beat) const { return editor.getView().beatToX (beat); } // exact, however far from the view
    int beatToColumn (BeatPosition beat) const { return editor.getView().beatToColumn (beat); }
    BeatPosition xToBeat (float x) const { return editor.getView().xToBeat (x); }

    // A place to draw at: within drawReach of the view, where a float holds it to well under a pixel.
    float near (double x) const { return (float) juce::jlimit (-drawReach, (double) getWidth() + drawReach, x); }
    bool isNear (int column) const { return column >= -(int) drawReach && column <= getWidth() + (int) drawReach; }

    void clipChanged()
    {
        if (drawnClip != editor.clip)
        {
            drawnClip = editor.clip;
            drawing = editor.clip.isValid() && editor.waveformMaker != nullptr
                          ? editor.waveformMaker->makeWaveform (editor.context, editor.clip, [this] { repaint(); })
                          : nullptr;
        }
        else if (drawing != nullptr)
        {
            drawing->readClip(); // the clip as it is now, which it paints from
        }

        repaint();
    }

    //==============================================================================
    // Where things are, in this component's coordinates.
    // The clip, its edges placed near the view (near()).
    juce::Rectangle<float> getClipArea() const
    {
        const auto& range = editor.info->clip.range;
        const auto x0 = near (xOf (range.getStart())), x1 = near (xOf (range.getEnd()));
        return { x0, 0.0f, x1 - x0, (float) getHeight() };
    }

    const FadeCurve& getCurve (bool fadeIn) const { return fadeIn ? editor.info->clip.fadeInCurve : editor.info->clip.fadeOutCurve; }

    // Where a fade starts, silent, at the clip's edge, and where it reaches full volume, exactly.
    double getFadeStart (bool fadeIn) const { return xOf (fadeIn ? editor.info->clip.range.getStart() : editor.info->clip.range.getEnd()); }

    double getFadeEnd (bool fadeIn) const
    {
        const auto& shown = editor.info->clip;
        const auto start = xOf (shown.range.getStart()), end = xOf (shown.range.getEnd());
        const auto fade = (fadeIn ? shown.fadeIn : shown.fadeOut) * (end - start);
        return fadeIn ? start + fade : end - fade;
    }

    // A fade's handle: at the top, where the fade reaches full volume, within the clip.
    juce::Point<float> getFadeHandle (bool fadeIn) const
    {
        const auto& range = editor.info->clip.range;
        const auto start = xOf (range.getStart()), end = xOf (range.getEnd());
        const auto radius = (double) AudioClipTint::handleRadius;
        const auto x = juce::jlimit (start + radius, std::max (start + radius, end - radius), getFadeEnd (fadeIn));
        return { near (x), AudioClipTint::handleRadius + (float) Space::xs };
    }

    // The handle that bends a fade: on its curve, half way along it, while the fade is wide enough to bend.
    std::optional<juce::Point<float>> getBendHandle (bool fadeIn) const
    {
        const auto silent = getFadeStart (fadeIn), full = getFadeEnd (fadeIn);

        if (std::abs (full - silent) < (double) AudioClipTint::minimumBendWidth)
            return {};

        // As paintFade() draws it, from the bottom (silence) to the top.
        const auto height = (float) getHeight();
        return juce::Point<float> (near ((silent + full) / 2.0), height - height * getFadeGain (getCurve (fadeIn), 0.5f));
    }

    // An edge's grip, in the middle of its height.
    juce::Rectangle<float> getGrip (bool start) const
    {
        const auto area = getClipArea();
        const auto x = start ? area.getX() : area.getRight();
        return juce::Rectangle<float> ((float) AudioClipTint::gripWidth, (float) AudioClipTint::gripHeight)
            .withCentre ({ x, area.getCentreY() });
    }

    //==============================================================================
    // Snapping, with Snap on and Alt not held (TimelineEditor::snaps()): the nearest target within AudioClipTint::snapReach
    // of a place, if any.
    std::optional<BeatPosition> findTarget (BeatPosition beat, juce::ModifierKeys mods) const
    {
        if (! editor.snaps (mods))
            return {};

        std::optional<BeatPosition> found;
        auto distance = (double) AudioClipTint::snapReach;
        const auto x = xOf (beat);

        for (const auto target : snapTargets)
            if (const auto away = std::abs (xOf (target) - x); away <= distance)
            {
                distance = away;
                found = target;
            }

        return found;
    }

    void showSnap (std::optional<BeatPosition> at)
    {
        if (snapped != at)
        {
            snapped = at;
            repaint();
        }
    }

    // Where a drag places what it moves at a beat: on a target within reach, which a line shows, else on the grid where it
    // snaps to the grid at all.
    BeatPosition place (BeatPosition beat, juce::ModifierKeys mods, bool onGrid)
    {
        showSnap (findTarget (beat, mods));
        return snapped.value_or (onGrid ? editor.snap (beat, mods) : beat);
    }

    // The targets a drag from a zone may snap to: the clip's edges but one it trims, and the markers and hits but the one it
    // drags (by its time in the file). A marker's drag stretches the audio between the markers either side of it, and the
    // clip's end with it where no marker comes after it: what is in there moves with the drag, and is no target.
    void takeSnapTargets (Zone zone)
    {
        snapTargets.clear();
        snapped.reset();
        const auto& range = editor.info->clip.range;
        const auto dragsMarker = zone == Zone::warpMarker || zone == Zone::hit;
        auto before = -std::numeric_limits<double>::infinity(), after = std::numeric_limits<double>::infinity();

        if (dragsMarker)
        {
            for (const auto& marker : markers)
            {
                if (marker.time < draggedTime - 1.0e-7)
                    before = std::max (before, marker.time);
                else if (marker.time > draggedTime + 1.0e-7)
                    after = std::min (after, marker.time);
            }
        }

        if (zone != Zone::trimStart && zone != Zone::trimEnd)
        {
            snapTargets.push_back (range.getStart());

            if (! dragsMarker || std::isfinite (after))
                snapTargets.push_back (range.getEnd());
        }

        for (const auto& marker : markers)
            if (! dragsMarker || std::abs (marker.time - draggedTime) >= 1.0e-7)
                snapTargets.push_back (marker.beat);

        if (hits.has_value())
            for (const auto& hit : *hits)
                if (! dragsMarker || hit.time <= before || hit.time >= after)
                    snapTargets.push_back (hit.beat);
    }

    // In the warp strip along the top, over the audio: the marker or else the hit nearest the pointer within reach, with its
    // time in the file; or the strip itself.
    std::optional<std::pair<Zone, double>> getWarpAt (juce::Point<float> point) const
    {
        if (! editor.info.has_value() || point.y >= (float) AudioClipTint::warpStrip || editor.info->state == AudioState::missing
            || point.x < beatToX (editor.info->content.getStart()) || point.x > beatToX (editor.info->content.getEnd()))
            return std::nullopt;

        const auto nearest = [this, point] (const std::vector<WarpMarker>& among) -> std::optional<double>
        {
            std::optional<double> found;
            auto distance = (float) AudioClipTint::grabDistance;

            for (const auto& marker : among)
                if (const auto away = std::abs (beatToX (marker.beat) - point.x); away <= distance)
                {
                    distance = away;
                    found = marker.time;
                }

            return found;
        };

        if (const auto marker = nearest (markers))
            return std::pair { Zone::warpMarker, *marker };

        if (const auto hit = hits.has_value() ? nearest (*hits) : std::nullopt)
            return std::pair { Zone::hit, *hit };

        return std::pair { Zone::warpStrip, 0.0 };
    }

    Zone getZoneAt (juce::Point<float> point) const
    {
        if (! editor.info.has_value())
            return Zone::none;

        const auto grab = (float) AudioClipTint::grabDistance;
        const auto reaches = [point, grab] (juce::Point<float> centre, float radius)
        { return point.getDistanceFrom (centre) <= radius + grab / 2.0f; };

        // The handles first, which sit inside the clip's edges.
        for (const auto fadeIn : { true, false })
            if (const auto bend = getBendHandle (fadeIn); bend.has_value() && reaches (*bend, AudioClipTint::bendRadius))
                return fadeIn ? Zone::bendIn : Zone::bendOut;

        for (const auto fadeIn : { true, false })
            if (reaches (getFadeHandle (fadeIn), AudioClipTint::handleRadius))
                return fadeIn ? Zone::fadeIn : Zone::fadeOut;

        // Then the warp strip along the top, over the edges too.
        if (const auto warp = getWarpAt (point))
            return warp->first;

        const auto area = getClipArea();

        if (std::abs (point.x - area.getX()) <= grab)
            return Zone::trimStart;

        if (std::abs (point.x - area.getRight()) <= grab)
            return Zone::trimEnd;

        return area.contains (point) ? Zone::audio : Zone::none;
    }

    static juce::String describe (Zone zone)
    {
        switch (zone)
        {
            case Zone::trimStart:
                return ::phazite::text::ui::timeline::smartTool::zones::trimStart;
            case Zone::trimEnd:
                return ::phazite::text::ui::timeline::smartTool::zones::trimEnd;
            case Zone::fadeIn:
                return words::hints::fadeIn;
            case Zone::fadeOut:
                return words::hints::fadeOut;
            case Zone::bendIn:
                return words::hints::bendIn;
            case Zone::bendOut:
                return words::hints::bendOut;
            case Zone::audio:
                return words::hints::audio;
            case Zone::warpMarker:
                return words::hints::warpMarker;
            case Zone::hit:
                return words::hints::hit;
            case Zone::warpStrip:
                return words::hints::warpStrip;
            case Zone::none:
            default:
                return {};
        }
    }

    void setHovered (Zone zone, double time = 0.0)
    {
        if (hovered != zone || ! juce::exactlyEqual (hoveredTime, time))
        {
            hovered = zone;
            hoveredTime = time;
            repaint();
        }

        setDescription (describe (zone));
        setMouseCursor (zone == Zone::audio                             ? juce::MouseCursor::DraggingHandCursor
                        : zone == Zone::none || zone == Zone::warpStrip ? juce::MouseCursor::NormalCursor
                        : isBend (zone)                                 ? juce::MouseCursor::UpDownResizeCursor
                                                                        : juce::MouseCursor::LeftRightResizeCursor);
    }

    // What is under the pointer: its zone, and a marker's or a hit's time in the file.
    void hover (juce::Point<float> point)
    {
        const auto zone = getZoneAt (point);
        const auto warp = isWarp (zone) ? getWarpAt (point) : std::nullopt;
        setHovered (zone, warp.has_value() ? warp->second : 0.0);
    }

    //==============================================================================
    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        g.fillAll (p.background);
        paintGridLines (g, editor, getLocalBounds());

        if (! editor.info.has_value())
        {
            g.setColour (p.textMuted);
            g.setFont (juce::FontOptions (TextSize::body));
            g.drawFittedText (editor.hasProject() ? juce::String (words::states::nothing) : juce::String(),
                              getShownTimeline (*this).toNearestInt().reduced (Space::l), juce::Justification::centred, 2);
            return;
        }

        const auto& shown = *editor.info;
        const auto colour = editor.trackColour.has_value() ? getTrackHue (*editor.trackColour, *this) : p.accent;
        const auto clipArea = getClipArea();
        const auto audioArea = getLocalBounds().reduced (0, Space::s);

        // The audio its edges trim off, muted, and then the clip's own, in its track's color over a wash of it.
        g.setColour (colour.withAlpha (AudioClipTint::clipWash));
        g.fillRect (clipArea);

        // The file's audio in view, as one span that the waveform keeps between paints (ClipWaveform.h), and its parts in their
        // colours through clip regions.
        const auto left = std::max (0, beatToColumn (shown.content.getStart()));
        const auto right = std::min (getWidth(), beatToColumn (shown.content.getEnd()));

        if (drawing != nullptr && shown.state != AudioState::missing && right > left)
        {
            const auto shownAudio = audioArea.withX (left).withWidth (right - left);
            const BeatRange span { xToBeat ((float) left), xToBeat ((float) right) };

            const auto paintPart = [&] (BeatRange part, juce::Colour partColour)
            {
                // Near the view: a part's far edge, tens of millions of pixels away when zoomed in to the samples, put the
                // near one a few pixels off as a float.
                const auto x0 = (int) near (beatToColumn (part.getStart())), x1 = (int) near (beatToColumn (part.getEnd()));
                juce::Graphics::ScopedSaveState state (g);

                if (g.reduceClipRegion (shownAudio.withX (x0).withWidth (std::max (0, x1 - x0))))
                {
                    g.setColour (partColour);
                    drawing->paintSpan (g, shownAudio, span);
                }
            };

            const auto trimmed = p.textMuted.withAlpha (AudioClipTint::trimmedAudio);
            paintPart ({ shown.content.getStart(), shown.clip.range.getStart() }, trimmed);
            paintPart ({ shown.clip.range.getEnd(), shown.content.getEnd() }, trimmed);
            paintPart (shown.clip.range, colour);
        }

        // The fades, over the clip's height, drawn across what of them is near the view.
        const juce::Range<double> across (-drawReach, getWidth() + drawReach);

        for (const auto fadeIn : { true, false })
            if ((fadeIn ? shown.clip.fadeIn : shown.clip.fadeOut) > 0.0)
                paintFade (g, getFadeStart (fadeIn), getFadeEnd (fadeIn), 0.0f, (float) getHeight(), getCurve (fadeIn), across);

        // The warp strip along the top: the hits found in the audio, and its markers, each with a line down the audio.
        paintWarp (g);

        // Where a drag snapped to the clip's start or end, a marker or a hit: a line in the accent colour.
        if (snapped.has_value() && isNear (beatToColumn (*snapped)))
        {
            g.setColour (p.accent);
            g.fillRect (TimelineView::getColumnMiddle (beatToColumn (*snapped)) - 0.5f, 0.0f, 1.0f, (float) getHeight());
        }

        // Its edges as brackets, with their grips, and the fades' handles; the one under the pointer in the text color, which
        // stands out on a track of any color.
        const auto isLit = [this] (Zone zone) { return hovered == zone || dragging == zone; };
        const auto height = (float) getHeight();

        for (const auto start : { true, false })
        {
            const auto lit = isLit (start ? Zone::trimStart : Zone::trimEnd);
            const auto line = lit ? AudioClipTint::hoveredEdgeWidth : AudioClipTint::edgeWidth;
            const auto x = start ? clipArea.getX() - line / 2.0f : clipArea.getRight() + line / 2.0f;
            const auto tickX = start ? x : x - AudioClipTint::bracketLength;
            g.setColour (lit ? p.text : colour);
            g.fillRect (juce::Rectangle<float> (start ? x : x - line, 0.0f, line, height));
            g.fillRect (juce::Rectangle<float> (tickX, 0.0f, AudioClipTint::bracketLength, line));
            g.fillRect (juce::Rectangle<float> (tickX, height - line, AudioClipTint::bracketLength, line));
            g.fillRoundedRectangle (getGrip (start), cornerRadius);
        }

        for (const auto fadeIn : { true, false })
        {
            const auto lit = isLit (fadeIn ? Zone::fadeIn : Zone::fadeOut);
            const auto radius = lit ? AudioClipTint::hoveredHandleRadius : AudioClipTint::handleRadius;
            const auto circle = juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (getFadeHandle (fadeIn));
            g.setColour (lit ? p.text : colour);
            g.fillEllipse (circle);
            g.setColour (p.text);
            g.drawEllipse (circle, AudioClipTint::handleRing);
        }

        // The bends' handles, hollow as an automation lane's, filled under the pointer.
        for (const auto fadeIn : { true, false })
        {
            if (const auto centre = getBendHandle (fadeIn))
            {
                const auto lit = isLit (fadeIn ? Zone::bendIn : Zone::bendOut);
                const auto radius = lit ? AudioClipTint::hoveredBendRadius : AudioClipTint::bendRadius;
                const auto ring = juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (*centre);
                g.setColour (lit ? p.text : p.background);
                g.fillEllipse (ring);
                g.setColour (p.text);
                g.drawEllipse (ring, AudioClipTint::handleRing);
            }
        }

        // While Phazite renders the audio, or without its file, say so: in what shows of the clip, which stays put on the
        // screen while the view scrolls by parts of a pixel.
        if (shown.state != AudioState::ready)
        {
            g.setColour (p.textMuted);
            g.setFont (juce::FontOptions (TextSize::body));
            g.drawFittedText (shown.state == AudioState::preparing ? juce::String (words::states::preparing)
                              : shown.state == AudioState::failed  ? juce::String (words::states::failed)
                                                                   : juce::String (words::states::missing (shown.fileName)),
                              clipArea.getIntersection (getShownTimeline (*this)).toNearestInt().reduced (Space::s),
                              juce::Justification::centred, 2);
        }
    }

    void paintWarp (juce::Graphics& g)
    {
        const auto& p = getPalette (*this);
        const auto strip = (float) AudioClipTint::warpStrip;
        const auto flag = AudioClipTint::warpFlag;
        const auto flagAt = [strip, flag] (float x)
        {
            juce::Path triangle;
            triangle.addTriangle (x - flag / 2.0f, strip - flag, x + flag / 2.0f, strip - flag, x, strip);
            return triangle;
        };

        // The hits and the markers, each a pixel wide in the column the grid draws its beat in (TimelineView::beatToColumn()):
        // centred on its exact place, a line went sharp or soft with that place, and a pixel off the grid's line for a marker
        // quantized onto it.
        const auto lineAt = [this] (BeatPosition beat) { return TimelineView::getColumnMiddle (beatToColumn (beat)); };

        // The hits, as ticks along the strip's foot; one under the pointer shows the marker a drag would make of it, hollow.
        if (hits.has_value())
        {
            g.setColour (p.textMuted.withAlpha (AudioClipTint::hitAlpha));

            for (const auto& hit : *hits)
                if (isNear (beatToColumn (hit.beat)))
                    g.fillRect (lineAt (hit.beat) - 0.5f, strip - AudioClipTint::hitTick, 1.0f, AudioClipTint::hitTick);

            if (hovered == Zone::hit && dragging == Zone::none)
                for (const auto& hit : *hits)
                    if (juce::exactlyEqual (hit.time, hoveredTime) && isNear (beatToColumn (hit.beat)))
                    {
                        g.setColour (p.text);
                        g.strokePath (flagAt (lineAt (hit.beat)), juce::PathStrokeType (1.0f));
                    }
        }

        // The markers, each a flag at the strip's foot with a line down the audio; the one under the pointer, or dragged, lit.
        for (const auto& marker : markers)
        {
            if (! isNear (beatToColumn (marker.beat)))
                continue;

            const auto drags = (dragging == Zone::warpMarker || dragging == Zone::hit) && std::abs (marker.time - draggedTime) < 1.0e-7;
            const auto lit = drags || (hovered == Zone::warpMarker && juce::exactlyEqual (marker.time, hoveredTime));
            const auto colour = lit ? p.text : p.warning;
            const auto x = lineAt (marker.beat);
            g.setColour (colour.withAlpha (AudioClipTint::warpLine));
            g.fillRect (x - 0.5f, strip, 1.0f, (float) getHeight() - strip);
            g.setColour (colour);
            g.fillPath (flagAt (x));
        }
    }

    //==============================================================================
    void mouseMove (const juce::MouseEvent& e) override { hover (e.position); }
    void mouseExit (const juce::MouseEvent&) override { setHovered (Zone::none); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        hover (e.position);
        dragging = Zone::none;

        if (! editor.info.has_value())
            return;

        if (e.mods.isPopupMenu())
        {
            if (isWarp (hovered))
                showWarpMenu();
            else if (isBend (hovered))
                showShapeMenu (hovered == Zone::bendIn);
            else
                showMenu();

            return;
        }

        dragging = hovered;
        draggedTime = hoveredTime;
        takeSnapTargets (dragging);
        gesture = std::make_unique<TimelineGesture>();
        gesture->startPosition = e.getPosition();
        gesture->startBeat = xToBeat (e.position.x);
        gesture->propose (makeDrag (dragging));

        // The view stays as it is while a drag that moves or stretches the audio goes on, the audio growing past it or shrinking
        // in it; and goes on scrolling while the mouse rests past an edge.
        if (dragging == Zone::audio || dragging == Zone::warpMarker || dragging == Zone::hit)
            editor.holdView (true);

        beginDragAutoRepeat (TimelineEditor::autoRepeatInterval);
    }

    //==============================================================================
    // What a drag from a handle or the audio does (ui/timeline/TimelineGesture.h), each one undo step from where the mouse has
    // moved far enough.
    struct EditDrag : public TimelineDrag
    {
        EditDrag (Waveform& w, const juce::String& stepName)
            : waveform (w),
              editor (w.editor),
              name (stepName)
        {
        }

        bool start (const juce::MouseEvent&) override
        {
            waveform.gesture->beginStep (editor.context, name);
            return true;
        }

        // Past the view's edges, it scrolls along time.
        std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override
        {
            return TimelineEditor::ScrollDirections::sideways;
        }

        Waveform& waveform;
        AudioClipEditor& editor;
        const juce::String name;
    };

    // A clip's start or end, trimmed to the pointer: onto a warp marker or a hit near it, else the grid, unless Alt is held;
    // the hint bar says where it is, with the clip's length.
    struct TrimEdge : public EditDrag
    {
        TrimEdge (Waveform& w, bool trimsStart)
            : EditDrag (w, trimsStart ? words::steps::trimStart : words::steps::trimEnd),
              atStart (trimsStart)
        {
        }

        bool move (const juce::MouseEvent& e) override
        {
            const auto beat = waveform.place (waveform.xToBeat (e.position.x), e.mods, true);

            if (atStart)
                trimClipStart (editor.context, editor.clip, beat);
            else
                trimClipEnd (editor.context, editor.clip, beat);

            return true;
        }

        juce::String describe() const override
        {
            const auto& shown = editor.info;

            if (! shown.has_value())
                return {};

            const auto start = shown->clip.range.getStart(), end = shown->clip.range.getEnd();
            return atStart ? juce::String (words::trim::startsAt (editor.describeSpan (start, end)))
                           : juce::String (::phazite::text::ui::playlist::playlistDrags::readouts::trimmedEnd (
                                 editor.describePlace (end), editor.describeLength (start, end)));
        }

        const bool atStart;
    };

    // A fade, as long as the pointer is far from the clip's edge: onto the clip's other edge, a warp marker or a hit near it,
    // unless Alt is held; not onto the grid, which a fade's length has nothing to do with.
    struct FadeEdge : public EditDrag
    {
        FadeEdge (Waveform& w, bool fadesIn)
            : EditDrag (w, fadesIn ? words::steps::fadeIn : words::steps::fadeOut),
              fadeIn (fadesIn)
        {
        }

        bool move (const juce::MouseEvent& e) override
        {
            fadeClipTo (editor.context, editor.clip, fadeIn, waveform.place (waveform.xToBeat (e.position.x), e.mods, false));
            return true;
        }

        const bool fadeIn;
    };

    // A fade's curve, by the handle in its middle: up bows the curve up, to full volume sooner, whichever way the fade goes;
    // half the clip's height bends it all the way from straight.
    struct BendFade : public EditDrag
    {
        BendFade (Waveform& w, bool fadesIn)
            : EditDrag (w, fadesIn ? words::steps::bendFadeIn : words::steps::bendFadeOut),
              fadeIn (fadesIn),
              curveAtStart (w.getCurve (fadesIn))
        {
        }

        bool move (const juce::MouseEvent& e) override
        {
            const auto up =
                ((float) waveform.gesture->startPosition.y - e.position.y) / std::max (1.0f, (float) waveform.getHeight() / 2.0f);
            auto curve = curveAtStart;
            curve.bend = juce::jlimit (-1.0f, 1.0f, curveAtStart.bend + up * AudioClipTint::bendPerHalfHeight);
            setFadeCurve (editor.context, editor.clip, fadeIn, curve);
            return true;
        }

        std::optional<TimelineEditor::ScrollDirections> getAutoScrollDirections() const override { return std::nullopt; } // up and down

        const bool fadeIn;
        const FadeCurve curveAtStart; // the bent fade's, when the drag began
    };

    // The audio under the clip, which stays where it is in the song, as the playlist's Slip tool slips it: with the pointer,
    // a hit or a marker of the audio onto the clip's start or end near it, else by the grid's steps, unless Alt is held.
    struct SlipAudio : public EditDrag
    {
        explicit SlipAudio (Waveform& w)
            : EditDrag (w, words::steps::slip),
              startOffset (getSlipOffset (w.editor.context, w.editor.clip)),
              edges { w.editor.info->clip.range.getStart(), w.editor.info->clip.range.getEnd() }
        {
            for (const auto& marker : w.markers)
                moving.push_back (marker.beat);

            if (w.hits.has_value())
                for (const auto& hit : *w.hits)
                    moving.push_back (hit.beat);
        }

        bool move (const juce::MouseEvent& e) override
        {
            const auto& press = *waveform.gesture;
            const auto pointer = waveform.xToBeat (e.position.x);
            const auto distance = pointer - press.startBeat;

            // The hit or marker that comes nearest an edge of the clip, within reach.
            std::optional<BeatDuration> onto;
            std::optional<BeatPosition> edgeSnapped;

            if (editor.snaps (e.mods))
            {
                auto reach = (double) AudioClipTint::snapReach;

                for (const auto edge : edges)
                    for (const auto beat : moving)
                        if (const auto away = std::abs (waveform.xOf (beat + distance) - waveform.xOf (edge)); away <= reach)
                        {
                            reach = away;
                            onto = edge - beat;
                            edgeSnapped = edge;
                        }
            }

            waveform.showSnap (edgeSnapped);

            if (onto.has_value())
                slipClip (editor.context, editor.clip, startOffset, press.startBeat, press.startBeat + *onto);
            else
                slipClip (editor.context, editor.clip, startOffset, editor.snap (press.startBeat, e.mods), editor.snap (pointer, e.mods));

            return true;
        }

        const double startOffset;              // the clip's offset when the drag began
        const std::vector<BeatPosition> edges; // the clip's start and end
        std::vector<BeatPosition> moving;      // its audio's markers and hits, as the drag began
    };

    // A warp marker, or a hit, which becomes a marker the drag moves, in its step: onto the clip's start or end, another marker
    // or a hit near it, else the grid, unless Alt is held. Meanwhile the view stays as it is, the audio growing and shrinking in
    // it.
    struct MoveWarpMarker : public EditDrag
    {
        MoveWarpMarker (Waveform& w, bool fromHit)
            : EditDrag (w, words::steps::moveWarpMarker),
              hit (fromHit),
              time (w.draggedTime)
        {
        }

        bool start (const juce::MouseEvent& e) override
        {
            EditDrag::start (e);

            if (hit && ! addWarpMarker (editor.context, editor.clip, time))
            {
                waveform.dragging = Zone::none; // a marker is there already
                return false;
            }

            return true;
        }

        bool move (const juce::MouseEvent& e) override
        {
            moveWarpMarker (editor.context, editor.clip, time, waveform.place (waveform.xToBeat (e.position.x), e.mods, true));
            return true;
        }

        // Where it is, and how many times as long as it plays straight the audio is between it and the markers either side
        // ("×1.00" where none is: it plays straight there).
        juce::String describe() const override
        {
            const auto& shown = editor.info;
            const auto& all = waveform.markers;
            const auto found =
                std::find_if (all.begin(), all.end(), [this] (const WarpMarker& m) { return std::abs (m.time - time) < 1.0e-7; });

            if (! shown.has_value() || found == all.end())
                return {};

            const auto beatsPerSecond = shown->tempo / 60.0;
            const auto stretch = [beatsPerSecond] (const WarpMarker& from, const WarpMarker& to)
            {
                const auto straight = (to.time - from.time) * beatsPerSecond;
                return straight > 0.0 ? std::abs ((to.beat - from.beat).inBeats()) / straight : 1.0;
            };

            const auto before = found == all.begin() ? 1.0 : stretch (*std::prev (found), *found);
            const auto after = std::next (found) == all.end() ? 1.0 : stretch (*found, *std::next (found));
            return words::warp::readout (editor.describePlace (found->beat), units::multiple (juce::String (before, 2)),
                                         units::multiple (juce::String (after, 2)));
        }

        const bool hit;
        const double time; // the marker's or the hit's time in the file
    };

    // What a press on a zone drags, if anything.
    std::unique_ptr<TimelineDrag> makeDrag (Zone zone)
    {
        switch (zone)
        {
            case Zone::trimStart:
            case Zone::trimEnd:
                return std::make_unique<TrimEdge> (*this, zone == Zone::trimStart);
            case Zone::fadeIn:
            case Zone::fadeOut:
                return std::make_unique<FadeEdge> (*this, zone == Zone::fadeIn);
            case Zone::bendIn:
            case Zone::bendOut:
                return std::make_unique<BendFade> (*this, zone == Zone::bendIn);
            case Zone::audio:
                return std::make_unique<SlipAudio> (*this);
            case Zone::warpMarker:
            case Zone::hit:
                return std::make_unique<MoveWarpMarker> (*this, zone == Zone::hit);
            case Zone::warpStrip: // a double-click adds a marker; a drag there drags nothing, and opens no undo step
            case Zone::none:
            default:
                return nullptr;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragTo (e))
            return;

        // Past an edge of what shows of the audio, the time line scrolls along, and the drag goes on in the view it scrolled to.
        if (const auto directions = gesture->getAutoScrollDirections())
            editor.autoScroll (e, getShownTimeline (*this).toNearestInt(), *directions,
                               [this] (const juce::MouseEvent* again)
                               {
                                   if (again != nullptr)
                                       dragTo (*again);

                                   return gesture != nullptr && dragging != Zone::none && gesture->getAutoScrollDirections().has_value();
                               });
    }

    // Moves the drag to where the mouse is now, once it has gone far enough; returns whether it runs.
    bool dragTo (const juce::MouseEvent& e)
    {
        if (gesture == nullptr || dragging == Zone::none || ! gesture->startIfFarEnough (e))
            return false;

        gesture->move (e);
        editor.refresh();

        // Where what it moves is now, for the hint bar: a trimmed edge.
        if (const auto readout = gesture->describe(); readout.isNotEmpty())
            editor.setDragReadout (readout);

        return true;
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (gesture != nullptr)
            gesture->finish (e);

        endDrag(); // keeps the drag's change as its undo step
        hover (e.position);
    }

    // The drag ends where it is, keeping what it did (another project opened: it did it in the song before); or, with Escape,
    // what the press and the drag did goes, leaving nothing to redo, and the mouse does nothing more until it goes up.
    void endDrag()
    {
        gesture = nullptr;
        dragging = Zone::none;
        snapTargets.clear();
        showSnap (std::nullopt);
        editor.setDragReadout ({});
        editor.holdView (false); // within the clip's audio as it is now
    }

    bool cancelDrag()
    {
        if (gesture == nullptr)
            return false;

        gesture->cancel (editor.context);
        endDrag();
        return true;
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const auto zone = getZoneAt (e.position);

        if (! editor.info.has_value())
            return;

        // Warping: a marker goes; a hit, or the audio under the pointer, is pinned where it plays with one.
        if (isWarp (zone))
        {
            auto& project = editor.context;
            const auto time = getWarpAt (e.position).value_or (std::pair { zone, 0.0 }).second;

            if (zone == Zone::warpMarker)
                removeWarpMarker (project, editor.clip, time);
            else if (zone == Zone::hit)
                addWarpMarker (project, editor.clip, time);
            else
                addWarpMarker (project, editor.clip, getAudioTimeAt (project, editor.clip, xToBeat (e.position.x)));

            editor.refresh();
            return;
        }

        // A bend's handle: straight again, its shape kept for the next bend.
        if (isBend (zone))
        {
            const auto fadeIn = zone == Zone::bendIn;
            auto curve = getCurve (fadeIn);
            curve.bend = 0.0f;
            setFadeCurve (editor.context, editor.clip, fadeIn, curve);
            editor.refresh();
            return;
        }

        // A fade's handle: no fade any more.
        if (zone != Zone::fadeIn && zone != Zone::fadeOut)
            return;

        const auto fadeIn = zone == Zone::fadeIn;
        const auto& range = editor.info->clip.range;
        TimelineGesture step;
        step.beginStep (editor.context, fadeIn ? words::steps::removeFadeIn : words::steps::removeFadeOut);
        fadeClipTo (editor.context, editor.clip, fadeIn, fadeIn ? range.getStart() : range.getEnd());
        step.endStep();
        editor.refresh();
    }

    // The fades' shapes, which the clip's menu in the playlist has too: commands for the selected clips, so the clip is
    // selected first.
    void showMenu()
    {
        auto& selection = editor.context.getSongSelection();

        if (selection.getClips() != std::vector<ClipID> { editor.clip })
        {
            selection.clear();
            selection.add (editor.clip);
        }

        juce::PopupMenu menu;
        menu.addSectionHeader (words::menus::fadeShape);
        addCommandItems (menu, editor.getCommands(), { "clip.fadeLinear", "clip.fadeConvex", "clip.fadeConcave", "clip.fadeSCurve" });
        menu.showMenuAsync (juce::PopupMenu::Options());
    }

    // A right-click in the warp strip: on a marker, to take it away; and the clip's hits to the editor's grid, or all its
    // markers away.
    void showWarpMenu()
    {
        auto& project = editor.context;
        const auto edited = editor.clip;
        const auto time = hoveredTime;
        const auto step = BeatDuration::fromBeats (editor.getGridStepInBeats());
        juce::PopupMenu menu;
        menu.addSectionHeader (words::menus::warp);

        if (hovered == Zone::warpMarker)
            menu.addItem (words::menus::deleteWarpMarker, [&project, edited, time] { removeWarpMarker (project, edited, time); });

        menu.addItem (words::quantizeAudio, true, false, [&project, edited, step] { quantizeAudio (project, { edited }, step); });
        menu.addItem (words::menus::deleteWarpMarkers, ! markers.empty(), false,
                      [&project, edited] { removeWarpMarkers (project, edited); });
        menu.showMenuAsync (juce::PopupMenu::Options());
    }

    // A bend's handle's: one fade's shape, a curve or an S-curve, bent as far as it is (a straight one all the way, so that
    // the change shows).
    void showShapeMenu (bool fadeIn)
    {
        const auto current = getCurve (fadeIn);
        auto& song = editor.context;
        const auto edited = editor.clip;
        juce::PopupMenu menu;
        menu.addSectionHeader (fadeIn ? words::menus::fadeIn : words::menus::fadeOut);

        for (const auto& [shape, name] :
             { std::pair { FadeShape::curve, words::menus::curve }, std::pair { FadeShape::sCurve, words::menus::sCurve } })
        {
            const FadeCurve chosen { shape, juce::exactlyEqual (current.bend, 0.0f) ? 1.0f : current.bend };
            menu.addItem (juce::PopupMenu::Item (name)
                              .setTicked (current.shape == shape)
                              .setAction ([&song, edited, fadeIn, chosen] { setFadeCurve (song, edited, fadeIn, chosen); }));
        }

        menu.showMenuAsync (juce::PopupMenu::Options());
    }
};

//==============================================================================
AudioClipEditor::AudioClipEditor (CommandBridge& bridge, ProjectContext& projectContext, ClipWaveformMaker* maker)
    : TimelineEditor (bridge, projectContext, GridOwner::pianoRoll), // the editor dock's one grid, which the piano roll keeps
      context (projectContext),
      waveformMaker (maker),
      gainField (words::fields::gain, minClipGain, maxClipGain, 0.5, 0.0),
      pitchField (words::fields::pitch, -maxClipPitch, maxClipPitch, 1.0, 0.0),
      fineField (words::fields::fineTuning, fineInfo.minimum, fineInfo.maximum, 1.0, 0.0),
      tempoField (words::fields::clipTempo, minClipTempo, maxClipTempo, 1.0, 120.0),
      normalizeButton (words::buttons::normalize, Icon::normalize),
      reverseButton (words::buttons::reverse, Icon::reverse),
      followButton (words::buttons::followTempo, Icon::metronome),
      waveform (std::make_unique<Waveform> (*this)),
      preparingCheck (*this, 4.0,
                      [this]
                      {
                          if (waitsForAudio)
                              lookAgain();
                      })
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::title);
    toolRow.setTitle (words::toolsTitle);
    setDescription (words::description);

    // The clip's audio stays in view while the song plays, as the piano roll's notes do; View > Follow Playback turns
    // following on. The overview of the audio along the time bar's top scrolls and zooms it, as the piano roll's does: no
    // scroll bar under the audio.
    setFollowingPlayback (false);
    horizontalScrollBar.setVisible (false);
    addAndMakeVisible (getOverview());

    showAsParameter (gainField, gainInfo);
    showAsParameter (pitchField, pitchInfo);
    showAsParameter (fineField, fineInfo);
    tempoField.textFromValueFunction = [] (double bpm) { return formatTempo (bpm); };
    tempoField.valueFromTextFunction = [this] (const juce::String& text) { return parseTempo (text).value_or (tempoField.getValue()); };

    gainField.setTooltip (words::tooltips::gain);
    setButtonIntent (normalizeButton, ButtonIntent::act);
    normalizeButton.setTooltip (words::tooltips::normalize (units::decibels (juce::String (normalizedPeak, 0))));
    pitchField.setTooltip (words::tooltips::pitch);
    fineField.setTooltip (words::tooltips::fine);
    tempoField.setTooltip (words::tooltips::tempo);
    setButtonIntent (reverseButton, ButtonIntent::toggle); // lit while the clip plays backwards, as every option is
    reverseButton.setTooltip (words::tooltips::reverse);
    setButtonIntent (followButton, ButtonIntent::toggle);
    followButton.setTooltip (words::tooltips::followTempo);

    // Each drag of a field is one undo step; a typed value, a notch of the wheel and a key press are one each.
    setUpField (gainField, words::steps::changeGain, [this] { setClipGain (context, clip, (float) gainField.getValue()); });
    setUpField (pitchField, words::steps::changePitch, [this] { changePitch(); });
    setUpField (fineField, words::steps::changePitch, [this] { changePitch(); });
    setUpField (tempoField, words::steps::changeTempo, [this] { setClipTempo (context, clip, tempoField.getValue()); });
    normalizeButton.onClick = [this]
    {
        normalizeClip (context, clip);
        refresh();
    };

    reverseButton.setClickingTogglesState (true);
    reverseButton.onClick = [this] { setReversed (reverseButton.getToggleState()); };
    followButton.setClickingTogglesState (true);
    followButton.onClick = [this] { setFollowsTempo (followButton.getToggleState()); };

    // In the tab row, after Snap and the grid: the gain with Normalize, the pitch and its fine tuning, Reverse, and Follow
    // Tempo with the clip's tempo. A click leaves the keys where they were, as one on the row's other buttons.
    for (auto* button : { &normalizeButton, &reverseButton, &followButton })
    {
        button->setQuiet (true);
        button->setMouseClickGrabsKeyboardFocus (false);
    }

    const auto addButtonToRow = [this] (IconButton& button, int priority, int gapBefore, std::function<void (juce::PopupMenu&)> addToMenu)
    {
        toolRow.add ({ .control = &button,
                       .getWidth = [] { return ToolRowTint::button; },
                       .addToMenu = std::move (addToMenu),
                       .priority = priority,
                       .gapBefore = gapBefore });
    };

    addFieldToRow (gainField, gainWidth, gainPriority, ToolRowTint::groupGap);
    addButtonToRow (
        normalizeButton, normalizePriority, ToolRowTint::gap, [this] (juce::PopupMenu& menu)
        { menu.addItem (words::buttons::normalize, normalizeButton.isEnabled(), false, [this] { normalizeButton.onClick(); }); });
    addFieldToRow (pitchField, pitchWidth, pitchPriority, ToolRowTint::groupGap);
    addFieldToRow (fineField, fineWidth, finePriority, ToolRowTint::gap);
    addButtonToRow (reverseButton, reversePriority, ToolRowTint::groupGap,
                    [this] (juce::PopupMenu& menu)
                    {
                        menu.addItem (words::buttons::reverse, reverseButton.isEnabled(), reverseButton.getToggleState(),
                                      [this] { setReversed (! reverseButton.getToggleState()); });
                    });
    addButtonToRow (followButton, followPriority, ToolRowTint::gap,
                    [this] (juce::PopupMenu& menu)
                    {
                        menu.addItem (words::buttons::followTempo, followButton.isEnabled(), followButton.getToggleState(),
                                      [this] { setFollowsTempo (! followButton.getToggleState()); });
                    });
    addFieldToRow (tempoField, tempoWidth, tempoPriority, ToolRowTint::gap);
    addTimelinePart (*waveform); // the audio draws the time line, through a window of its own (TimelineEditor::addTimelinePart())

    // Its file, written at the audio's foot, over it: clicks go through it to the audio.
    fileLabel.setFont (juce::FontOptions (TextSize::small));
    fileLabel.setMinimumHorizontalScale (1.0f); // a long name ends in "..."
    fileLabel.setInterceptsMouseClicks (false, false);
    fileLabel.setTitle (words::fileTitle);
    setThemeColour (fileLabel, juce::Label::textColourId, &Palette::textMuted);
    setThemeColour (fileLabel, juce::Label::backgroundColourId, &Palette::background);
    addChildComponent (fileLabel);

    context.getSongSelection().addChangeListener (this);
    context.addListener (this);
    projectChanged();
}

AudioClipEditor::~AudioClipEditor()
{
    fieldDrag = nullptr; // ends a drag in progress, keeping its change
    context.removeListener (this);
    context.getSongSelection().removeChangeListener (this);
}

void AudioClipEditor::setReversed (bool reversed)
{
    setClipReversed (context, clip, reversed);
    refresh();
}

void AudioClipEditor::setFollowsTempo (bool follows)
{
    setClipFollowsTempo (context, clip, follows);
    refresh();
}

void AudioClipEditor::addFieldToRow (NumberField& field, int width, int priority, int gapBefore)
{
    // Out of the row, it is an item of the More menu that says its value, and opens a field to type another in.
    toolRow.add ({ .control = &field,
                   .getWidth = [width] { return width; },
                   .addToMenu =
                       [this, &field] (juce::PopupMenu& menu)
                   {
                       menu.addItem (words::menus::fieldItem (field.getTitle(), field.getTextFromValue (field.getValue())),
                                     field.isEnabled(), false, [this, &field] { typeValueOf (field); });
                   },
                   .priority = priority,
                   .gapBefore = gapBefore });
}

void AudioClipEditor::typeValueOf (NumberField& field)
{
    // Over the row's More button, whose menu asked for it: what is typed is set as a value typed in the field itself is, one
    // undo step.
    auto& anchor = toolRow.getMoreButton();
    auto* parent = TypedField::findParent (anchor);

    if (parent == nullptr)
        return;

    typedField = std::make_unique<TypedField> (anchor);
    typedField->getTarget = [&anchor] (const juce::Component& in) { return in.getLocalArea (&anchor, anchor.getLocalBounds()); };
    typedField->getTexts = [&field]
    {
        return juce::StringArray { field.getTextFromValue (field.getMinimum()), field.getTextFromValue (field.getMaximum()),
                                   field.getTextFromValue (field.getValue()) };
    };
    typedField->onApply = [&field] (const juce::String& text)
    { field.setValue (juce::jlimit (field.getMinimum(), field.getMaximum(), field.getValueFromText (text)), juce::sendNotificationSync); };
    typedField->onFinished = [safeThis = juce::Component::SafePointer<AudioClipEditor> (this)]
    {
        juce::MessageManager::callAsync (
            [safeThis]
            {
                if (safeThis != nullptr && safeThis->typedField != nullptr && safeThis->typedField->isFinished())
                    safeThis->typedField = nullptr;
            });
    };
    parent->addAndMakeVisible (*typedField);
    typedField->show (field.getTextFromValue (field.getValue()));
}

void AudioClipEditor::setUpField (NumberField& field, const juce::String& undoName, std::function<void()> change)
{
    field.updateText();
    field.onDragStart = [this, undoName] { fieldDrag = std::make_unique<SongGesture> (context, undoName); };
    field.onDragEnd = [this] { fieldDrag = nullptr; };
    field.onValueChange = [this, change = std::move (change)]
    {
        change();
        refresh(); // its own edit, shown in this frame, before the song's changes are told
    };

    // Escape during the drag: what it changed goes, leaving nothing to redo.
    field.onDragCancelled = [this]
    {
        if (fieldDrag != nullptr)
            fieldDrag->rollBack();

        fieldDrag = nullptr;
    };
}

void AudioClipEditor::changePitch()
{
    setClipPitch (context, clip, (float) (pitchField.getValue() + fineField.getValue() / 100.0));
}

//==============================================================================
void AudioClipEditor::projectChanged()
{
    // The same project again (after a save, say) keeps the view as it is.
    if (shownProject == context.getProjectNumber())
        return;

    shownProject = context.getProjectNumber();
    followedTrack.reset();
    fieldDrag = nullptr;
    waveform->endDrag(); // a drag going on ends, holding the clip by an ID that the new project's clips can have too
    showProject();
    setClip ({});
}

bool AudioClipEditor::cancelDrag()
{
    return waveform->cancelDrag();
}

void AudioClipEditor::songChanged (const SongChanges& changes)
{
    // The clip and its fades, where it is (a tempo change moves it), and its track's color. (The tempo map its view and grid
    // are worked out of is taken already: KeptSong (ui/timeline/KeptSong.h) is told first.) Read at the version the changes end
    // at, or since, by its own edit (a field or a handle dragged reads the clip as it changes it, to show it in that frame), it
    // shows them already: read once for each step of a drag, not twice.
    if ((changes.clips || changes.tempo || changes.tracks) && readAt < changes.version)
    {
        const auto trackBefore = getShownTrack();
        refresh();

        // Its clip gone (deleted, or with its track): the lower panel's track's clip, as for a track selected. Its clip moved to
        // another track: the lower panel shows that one. The lower panel's track another with the selection as it was (an
        // Undo or a Redo of a track selected): that one's.
        if (const auto track = getShownTrack(); ! track.isValid())
            followLowerPanel();
        else if (track != trackBefore)
            tellLowerPanel();
        else if (getShownChannel (context) != followedTrack)
            followLowerPanel();
    }
}

void AudioClipEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // A message with the selection as it was tells only that the lower panel's track moved (model/mixer/MixerModel.h:
    // followClipEditor()): what the selection asks of this was done already, and doing it again would undo a clip opened.
    const auto& selection = context.getSongSelection();
    const auto changes = selection.getChangeCount();

    if (std::exchange (selectionFollowed, changes) != changes)
    {
        if (const auto toShow = getAudioClipToEdit (context, getPlayheadBeat()))
        {
            if (*toShow != clip)
                setClip (*toShow);

            return;
        }
    }

    followLowerPanel();
}

void AudioClipEditor::followLowerPanel()
{
    // The lower panel's track (the one chosen, or as a project opens the one it shows for want of one), where it is another
    // than its clip's, or its clip is gone: that track's audio clip at the playhead, or the nearest.
    const auto shown = getShownChannel (context);
    followedTrack = shown;

    if (shown.has_value() && shown->isValid() && *shown != getShownTrack())
        if (const auto nearest = getAudioClipNearest (context, *shown, getPlayheadBeat()))
            setClip (*nearest);
}

void AudioClipEditor::showClip (ClipID toShow)
{
    setClip (toShow);
}

TrackID AudioClipEditor::getShownTrack() const
{
    return info.has_value() ? info->clip.track : TrackID();
}

void AudioClipEditor::tellLowerPanel()
{
    // The clip it edits, while it is the one the clip editor shows (model/mixer/MixerModel.h: followClipEditor()).
    if (getShownTrack().isValid() && isVisible())
        followClipEditor (context, clip);

    followedTrack = getShownChannel (context);
}

ClipID AudioClipEditor::getClip() const
{
    return getAudioClip (context, clip).has_value() ? clip : ClipID();
}

void AudioClipEditor::setClip (ClipID toShow)
{
    fieldDrag = nullptr;
    const auto shown = getAudioClip (context, toShow).has_value() ? toShow : ClipID();

    // Another clip opens on its whole audio; the same one stays where it is.
    if (shown != clip)
        fitDue = true;

    clip = shown;
    refresh();
    tellLowerPanel();
}

void AudioClipEditor::refresh()
{
    info = clip.isValid() ? getAudioClip (context, clip) : std::nullopt;
    readAt = context.getSongVersion();
    ++reads;
    const auto row = info.has_value() ? getTrackRow (context, info->clip.track) : std::nullopt;
    trackColour = row.has_value() ? std::optional (row->colour) : std::nullopt;
    updateControls();

    // Its warp markers, and the hits in its audio, where they play now: the hits once they are found.
    const auto hasAudio = info.has_value() && info->state != AudioState::missing;
    waveform->markers = hasAudio ? getWarpMarkers (context, clip) : std::vector<WarpMarker>();
    waveform->hits = hasAudio ? getTransients (context, clip) : std::optional<std::vector<WarpMarker>>();
    waveform->clipChanged();

    // The view, within the audio as it is now (it may have grown, shrunk or moved in the song), as far in as a sample of it,
    // unless a drag holds it; and the overview's marks, where they moved.
    keepView();

    if (const auto marks = getOverviewMarks(); ! std::equal (marks.begin(), marks.end(), shownMarks.begin(), shownMarks.end(),
                                                             [] (const OverviewMark& a, const OverviewMark& b)
                                                             {
                                                                 return juce::exactlyEqual (a.start, b.start)
                                                                        && juce::exactlyEqual (a.end, b.end) && a.colour == b.colour
                                                                        && a.faint == b.faint;
                                                             }))
    {
        shownMarks = marks;
        overviewContentChanged();
    }

    // Nothing tells the editor when the audio's render is ready, or its hits are found: look again until they are. A render
    // that failed is tried again as its source changes (the file fixed), and may come good: look again while it has failed
    // too, as the playlist's clip does.
    const auto waitsForRender = info.has_value() && (info->state == AudioState::preparing || info->state == AudioState::failed);

    waitsForAudio = waitsForRender || (hasAudio && ! waveform->hits.has_value());
}

void AudioClipEditor::lookAgain()
{
    // Refreshed at each look, it fitted the view, read the hits and repainted the waveform four times a second for as long as
    // a render had failed (2026-11-14): only what changed is shown again.
    const auto now = clip.isValid() ? getAudioClip (context, clip) : std::nullopt;
    const auto stateChanged = now.has_value() != info.has_value() || (now.has_value() && info.has_value() && now->state != info->state);
    const auto hitsFound =
        info.has_value() && info->state != AudioState::missing && ! waveform->hits.has_value() && getTransients (context, clip).has_value();

    if (stateChanged || hitsFound)
        refresh();
}

bool AudioClipEditor::canQuantizeSelection() const
{
    return info.has_value() && info->state != AudioState::missing && canQuantizeAudio (context, { clip });
}

juce::String AudioClipEditor::getQuantizeName() const
{
    return words::quantizeAudio;
}

void AudioClipEditor::quantizeSelection()
{
    if (canQuantizeSelection())
        quantizeAudio (context, { clip }, BeatDuration::fromBeats (getGridStepInBeats()));
}

bool AudioClipEditor::isTypingInField() const
{
    const auto* focused = juce::Component::getCurrentlyFocusedComponent();

    if (dynamic_cast<const juce::TextEditor*> (focused) == nullptr)
        return false;

    for (const auto* field : { &gainField, &pitchField, &fineField, &tempoField })
        if (field->isParentOf (focused))
            return true;

    return false;
}

void AudioClipEditor::updateControls()
{
    const auto shown = info.has_value();

    for (auto* c : std::initializer_list<juce::Component*> { &gainField, &pitchField, &fineField, &reverseButton, &followButton })
        c->setEnabled (shown);

    tempoField.setEnabled (shown && info->followsTempo);
    normalizeButton.setEnabled (shown && info->state != AudioState::missing); // which it reads the peak of

    // Which clip, and what it plays: its file's name, rate, channels and length. (Where it is in the song, the ruler says.)
    const auto hasFile = shown && info->state != AudioState::missing;
    fileLabel.setText (! shown     ? juce::String()
                       : ! hasFile ? info->clip.name
                                   : juce::String (words::fileLine (info->clip.name, info->fileName, formatSampleRate (info->sampleRate),
                                                                    describeChannels (info->channels), formatDuration (info->seconds))),
                       juce::dontSendNotification);
    fileLabel.setVisible (shown);
    placeFileLabel();

    if (! shown)
        return;

    // Not while a field is dragged or typed in: what it shows is what is being set.
    if (fieldDrag == nullptr && ! isTypingInField())
    {
        const auto [semitones, cents] = splitPitch (info->pitch);
        gainField.setValue (info->gain, juce::dontSendNotification);
        pitchField.setValue (semitones, juce::dontSendNotification);
        fineField.setValue (cents, juce::dontSendNotification);

        if (info->followsTempo)
            tempoField.setValue (info->tempo, juce::dontSendNotification);
    }

    reverseButton.setToggleState (info->reversed, juce::dontSendNotification);
    followButton.setToggleState (info->followsTempo, juce::dontSendNotification);
}

void AudioClipEditor::fitView()
{
    if (const auto bounds = getViewBounds())
        zoomTo (*bounds);
}

void AudioClipEditor::holdView (bool hold)
{
    if (hold)
    {
        heldBounds = getViewBounds();
        return;
    }

    if (! std::exchange (heldBounds, std::nullopt).has_value())
        return;

    refresh(); // the clip as the drag left it, and the view within its audio as it is now
}

void AudioClipEditor::keepView()
{
    // No clip shown (another selected, another project): the scroll bar for none, rather than the last one's end until the
    // song next changes (TimelineEditor asks again only then).
    if (! info.has_value())
    {
        updateScrollBar();
        return;
    }

    if (heldBounds.has_value())
        return;

    mostPixelsPerBeat = std::max (TimelineView::maxPixelsPerBeat, getMostSamplesPerBeat (context, clip) * AudioClipTint::deepestSample);

    if (getTimelineArea().getWidth() <= 0)
        return; // fitted once it is laid out (resized())

    // Another clip, or the view left wholly outside the audio (the clip moved far in the song): all of it. Otherwise where it
    // was, by beats, within the audio as it is now and as far in as it goes.
    const auto bounds = getViewBounds();
    const auto& view = getView();
    const auto viewEnd = view.xToBeat (getTimelineArea().getWidth());

    if (std::exchange (fitDue, false) || (bounds.has_value() && (viewEnd <= bounds->getStart() || view.start >= bounds->getEnd())))
        fitView();
    else
        keepViewWithinBounds();
}

//==============================================================================
juce::Rectangle<int> AudioClipEditor::getHandleBounds (Handle handle) const
{
    if (! info.has_value())
        return {};

    const auto around = [] (juce::Point<float> centre, float radius)
    { return juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (centre).toNearestInt(); };

    switch (handle)
    {
        case Handle::trimStart:
            return waveform->getGrip (true).toNearestInt();
        case Handle::trimEnd:
            return waveform->getGrip (false).toNearestInt();
        case Handle::fadeIn:
            return around (waveform->getFadeHandle (true), AudioClipTint::handleRadius);
        case Handle::fadeOut:
            return around (waveform->getFadeHandle (false), AudioClipTint::handleRadius);
        case Handle::bendIn:
        case Handle::bendOut:
        default:
            if (const auto centre = waveform->getBendHandle (handle == Handle::bendIn))
                return around (*centre, AudioClipTint::bendRadius);

            return {};
    }
}

juce::Component& AudioClipEditor::getWaveformComponent() noexcept
{
    return *waveform;
}

juce::Rectangle<int> AudioClipEditor::getTimelineArea() const
{
    return getTimelineParts().getArea (*waveform);
}

juce::Range<double> AudioClipEditor::getZoomLimits() const
{
    return { TimelineView::minPixelsPerBeat, mostPixelsPerBeat };
}

std::optional<BeatRange> AudioClipEditor::getViewBounds() const
{
    if (heldBounds.has_value())
        return heldBounds;

    if (! info.has_value())
        return {};

    // The clip and all of its audio, and a little room either side, for its edges' grips.
    const auto shown = getContentRange();
    const auto margin = shown.getLength() * viewMargin;
    return BeatRange { shown.getStart() - margin, shown.getEnd() + margin };
}

std::vector<OverviewMark> AudioClipEditor::getOverviewMarks() const
{
    // All of its audio, faint, as its edges trim it off; the clip's part of it; and its warp markers, from top to bottom, all
    // in its track's colour.
    if (! info.has_value())
        return {};

    const auto colour = trackColour;
    std::vector<OverviewMark> marks { { info->content.getStart().inBeats(), info->content.getEnd().inBeats(), 0.25f, 0.75f, colour, true },
                                      { info->clip.range.getStart().inBeats(), info->clip.range.getEnd().inBeats(), 0.25f, 0.75f, colour,
                                        false } };

    for (const auto& marker : waveform->markers)
        marks.push_back ({ marker.beat.inBeats(), marker.beat.inBeats(), 0.0f, 1.0f, colour, false });

    return marks;
}

std::optional<BeatPosition> AudioClipEditor::getSnappedBeat() const
{
    return waveform->snapped;
}

BeatRange AudioClipEditor::getContentRange() const
{
    if (! info.has_value())
        return { getTimeOrigin(), getTimeOrigin() + BeatDuration::fromBeats (16.0) };

    // The clip and all of its audio.
    const auto& clipRange = info->clip.range;
    return { std::max (BeatPosition(), std::min (clipRange.getStart(), info->content.getStart())),
             std::max (clipRange.getEnd(), info->content.getEnd()) };
}

void AudioClipEditor::timelineChanged()
{
    waveform->repaint();
}

//==============================================================================
void AudioClipEditor::paint (juce::Graphics& g)
{
    paintEditorBackground (g);
}

void AudioClipEditor::placeFileLabel()
{
    // At the audio's foot, at its left, as wide as its text, within the audio.
    const auto area = getTimelineArea().reduced (Space::s);
    const auto width = juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (fileLabel.getFont(), fileLabel.getText())))
                       + fileLabel.getBorderSize().getLeftAndRight() + 1;
    const auto height = juce::roundToInt (std::ceil (fileLabel.getFont().getHeight())) + Space::xs;
    fileLabel.setBounds (area.getX(), area.getBottom() - height, std::min (width, area.getWidth()), height);
    fileLabel.toFront (false);
}

void AudioClipEditor::resized()
{
    // Its settings are in its area's tab row (TimelineEditor::getToolRow()): the audio takes its whole width, under the
    // overview of it and the ruler.
    auto area = getLocalBounds();
    getOverview().setBounds (area.removeFromTop (overviewHeight));
    placeTimelinePart (ruler, area.removeFromTop (rulerHeight));
    placeTimelinePart (*waveform, area);
    placeFileLabel();

    // Where it was, at the zoom it had, unless a clip waits to be fitted at a width.
    if (fitDue && info.has_value())
        keepView();
    else
        setViewStart (getScrollTarget());
}

void AudioClipEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // As in the piano roll: Ctrl+wheel zooms around the pointer, as in FL Studio. It has no rows, so the wheel either way
    // scrolls along time.
    if (e.mods.isCommandDown())
    {
        zoomByWheel (e.getEventRelativeTo (waveform.get()).position.x, wheel.deltaY);
        return;
    }

    if (const auto along = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
        ! juce::exactlyEqual (along, 0.0f))
        scrollByWheel (along);
}
} // namespace phazite::ui
