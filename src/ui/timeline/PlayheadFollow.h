// SPDX-License-Identifier: AGPL-3.0-or-later
// How a time line editor's view follows the playhead while the song plays (TimelineEditor.h): it turns the page when the
// playhead reaches the right edge; or, scrolling continuously (View > Scroll Continuously, which the app keeps in its
// settings), keeps the playhead in the middle and scrolls the song under it, as Logic Pro's Scroll in Play and Cubase's
// Stationary Cursor do. Scrolling the view sideways while the song plays pauses either, as in Ableton Live, until playback
// starts again, the playhead is moved or the view is centred on it. And the beat heard at the frame shown, while it plays.
#pragma once

#include "EditorView.h"

#include <optional>

namespace phazite::ui
{
class PlayheadFollow
{
public:
    bool isOn() const noexcept { return on; }
    void setOn (bool shouldFollow) noexcept
    {
        on = shouldFollow;
        paused = false;
    }

    bool isPaused() const noexcept { return paused; }
    void pause() noexcept { paused = true; } // a scroll by the user while the song plays
    void resume() noexcept { paused = false; }

    bool isContinuous() const noexcept { return continuous; }
    void setContinuous (bool shouldScroll) noexcept { continuous = shouldScroll; }

    // Whether the song plays, at each look: playback that started since the last follows again, if a scroll paused it.
    void notePlaying (bool playing) noexcept
    {
        if (playing && ! playedBefore)
            paused = false;

        playedBefore = playing;
    }

    // Whether the view follows the playhead now, as far as following goes: on, not paused, and the song playing. The editor
    // asks too whether it keeps its view fixed, last, as that is a virtual call.
    bool wouldFollow (bool playing) const noexcept { return on && ! paused && playing; }

    // What Follow's button shows: off (0), following (1), or paused by a scroll while the song plays (2).
    int getButtonState (bool playing) const noexcept { return ! on ? 0 : paused && playing ? 2 : 1; }

    // Scrolling continuously, the view moves under the playhead, which stays put (the editor draws it on a whole pixel then).
    bool holdsPlayhead() const noexcept { return holds; }
    void setHoldsPlayhead (bool holdsIt) noexcept { holds = holdsIt; }

    // While playing, the beat heard at the frame shown last (TimelineEditor::showFrame()); nothing once it stops.
    const std::optional<BeatPosition>& getFrameBeat() const noexcept { return frameBeat; }
    void setFrameBeat (std::optional<BeatPosition> beat) noexcept { frameBeat = beat; }

    // Scrolling continuously, where the view goes for the playhead at a beat: by whole steps (EditorView::getStep(), a pixel
    // at 100 %), which what it draws lines up with, and the rest as a shift of what draws the song (less than a step, always
    // left), so that the song glides under the playhead. The view starts at the last step the song has passed with the
    // playhead in the middle, whole pixels from the left of a time line so wide; near the song's start the playhead crosses
    // to the middle first, the view at its earliest, holding nothing.
    struct ContinuousPlace
    {
        BeatPosition start;
        bool holdsPlayhead = false;
        float shift = 0.0f;
    };

    static ContinuousPlace placeContinuously (BeatPosition playhead, const EditorView&, int width);

    // Turning pages, where the view goes for the playhead at a beat: a little before it once it passes the right edge (or
    // jumps back out of view, at a loop's end); nothing while it is in view.
    static std::optional<BeatPosition> turnPage (BeatPosition playhead, const TimelineView&, int width);

private:
    bool on = true, paused = false, continuous = false;
    bool playedBefore = false; // whether the song played at the last look
    bool holds = false;
    std::optional<BeatPosition> frameBeat;
};
} // namespace phazite::ui
