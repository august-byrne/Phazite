// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WheelLatch.h"

#include "WheelBurst.h"

namespace phazite::ui
{
namespace
{
    // The turn of the wheel open, or the last one.
    struct Turn
    {
        bool open = false;
        bool decided = false;                                // its first notch was asked for
        int first = 0;                                       // its first notch, by the desktop's count of them
        int last = 0;                                        // and its last, which a notch heard again is too
        bool anyNotch = false;                               // last holds a notch
        juce::int64 lastTime = 0;                            // its last notch's time, in milliseconds
        juce::Point<float> pointer;                          // where the pointer was on the screen at the last notch or move
        juce::Component::SafePointer<juce::Component> taker; // the control that took it, if one did
    };

    Turn& getTurn()
    {
        static Turn turn;
        return turn;
    }

    // Closer than this, on the screen, the pointer hasn't moved: a place worked out from what is under it again as that slid.
    constexpr float samePlace = 0.5f;

    juce::Point<float> getScreenPosition (const juce::MouseEvent& e)
    {
        return e.eventComponent != nullptr ? e.eventComponent->localPointToGlobal (e.position) : e.position;
    }

    // Which notch this is: the desktop counts each as JUCE delivers it, before what it reaches or the desktop's listeners hear
    // it. Not its time: on Windows that is the message's, in steps of 10 to 16 ms, and a fast wheel sends several in a step.
    int getNotch()
    {
        return juce::Desktop::getInstance().getMouseWheelMoveCounter();
    }

    // A notch, heard from the control that asks for it or from the desktop, whichever hears it first.
    void hear (const juce::MouseEvent& e)
    {
        auto& turn = getTurn();
        const auto notch = getNotch();
        const auto time = e.eventTime.toMilliseconds();

        if (turn.anyNotch && notch == turn.last)
            return;

        if (! (turn.open && time >= turn.lastTime && time - turn.lastTime < WheelBurst::restMilliseconds))
        {
            turn.open = true;
            turn.decided = false;
            turn.first = notch;
            turn.taker = nullptr;
        }

        turn.last = notch;
        turn.lastTime = time;
        turn.anyNotch = true;
        turn.pointer = getScreenPosition (e);
    }

    void move (const juce::MouseEvent& e)
    {
        auto& turn = getTurn();
        const auto where = getScreenPosition (e);

        if (where.getDistanceFrom (turn.pointer) < samePlace)
            return;

        turn.pointer = where;

        if (! turn.open)
            return;

        const auto* taker = turn.taker.getComponent();
        const auto leftTaker = taker != nullptr && ! taker->getLocalBounds().toFloat().contains (taker->getLocalPoint (nullptr, where));

        if (leftTaker || e.eventTime.toMilliseconds() - turn.lastTime >= WheelLatch::nudgeMilliseconds)
            WheelLatch::end();
    }

    // The desktop's: it hears every notch, move and press, after what they reach.
    struct Everywhere final : public juce::MouseListener
    {
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails&) override { hear (e); }
        void mouseMove (const juce::MouseEvent& e) override { move (e); }
        void mouseDown (const juce::MouseEvent&) override { WheelBurst::endAll(); }

        static Everywhere& get()
        {
            static Everywhere everywhere;
            return everywhere;
        }
    };

    int hearings = 0;
} // namespace

bool WheelLatch::mayTake (juce::Component& control, const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    JUCE_ASSERT_MESSAGE_THREAD
    hear (e);
    auto& turn = getTurn();

    if (turn.open && ! turn.decided && getNotch() == turn.first)
    {
        turn.decided = true;

        if (! wheel.isInertial)
            turn.taker = &control;
    }

    return turn.open && turn.taker == &control;
}

void WheelLatch::end() noexcept
{
    // The last notch stays: heard again, it begins nothing.
    auto& turn = getTurn();
    turn.open = false;
    turn.taker = nullptr;
}

WheelLatch::Hearing::Hearing()
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (hearings++ == 0)
        juce::Desktop::getInstance().addGlobalMouseListener (&Everywhere::get());
}

WheelLatch::Hearing::~Hearing()
{
    if (--hearings == 0)
    {
        // Not a new desktop, for a control destroyed after JUCE's own have gone.
        if (auto* desktop = juce::Desktop::getInstanceWithoutCreating())
            desktop->removeGlobalMouseListener (&Everywhere::get());

        end();
    }
}
} // namespace phazite::ui
