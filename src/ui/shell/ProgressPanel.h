// SPDX-License-Identifier: AGPL-3.0-or-later
// The progress window, of what is in progress (model/base/Progress.h: ProgressItem, a render such as a freeze or a
// bounce, roadmap step 2.11, or a wait): what it does, how far it is, and Cancel, which stops it and leaves the project as
// it was. It owns what it shows.
#pragma once

#include "model/base/Progress.h"
#include "ui/components/DisplayTicker.h"

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
class ProgressPanel : public juce::Component,
                      private DisplayTicker::Display
{
public:
    explicit ProgressPanel (std::unique_ptr<ProgressItem>);
    ~ProgressPanel() override;

    static constexpr int width = 420, height = 128;

    // Cancel stops what it shows (which goes) and closes the dialog window it is in; the second way out, where what it
    // shows has one (getGoOnName()), does what it does first; Escape is Cancel there.
    void cancel();
    void goOn();

    // While it shows a hold (ProgressItem::isHold()), what runs its keys: the window's (KeyDispatcher::keyPressed()), which
    // runs what the window's gate allows while the hold holds (ui/input/InputGate.h).
    std::function<bool (const juce::KeyPress&)> onHeldKey;
    std::function<void (bool isKeyDown)> onHeldKeyState; // and the keys' going down and up, so that a key let go is pressed again
    juce::TextButton& getGoOnButton() noexcept { return goOnButton; }

    // Told once its Cancel has closed it (the next one waiting its turn shows then).
    std::function<void()> onCancelled;

    bool isInProgress() const noexcept { return item != nullptr; }
    bool shows (const ProgressItem* other) const noexcept { return other != nullptr && item.get() == other; } // until its Cancel
    juce::TextButton& getCancelButton() noexcept { return cancelButton; }
    juce::ProgressBar& getProgressBar() noexcept { return progressBar; }

    // A render's wait for a plug-in on its progress bar, "Waiting for Kontakt (12 s)", in the place of its percentage, which
    // comes back once it is over; what the bar shows now is kept in shown. The export's window shows it so too.
    static void showWait (juce::ProgressBar&, juce::String& shown, const std::optional<RenderWait>&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    std::unique_ptr<ProgressItem> item;
    double progress = 0.0; // what the progress bar shows
    juce::Label title;
    juce::ProgressBar progressBar { progress };
    juce::TextButton cancelButton { "Cancel" }, goOnButton;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;
    juce::String shownWait; // what the bar says of a plug-in the render waits for (showWait())

    void tick() override; // the progress, 10 times a second while it shows

    JUCE_DECLARE_NON_COPYABLE (ProgressPanel)
};
} // namespace phazite::ui
