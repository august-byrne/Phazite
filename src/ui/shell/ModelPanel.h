// SPDX-License-Identifier: AGPL-3.0-or-later
// The window of one model Phazite can download (services/ModelStore.h): what Phazite does with it, its size, its licence with
// the whole text and its notice, what it was trained on, how it stands, and the step that comes next in one button: Accept the
// License where the model asks for it, then Download, Cancel while it downloads, or Try Again. A feature opens it where its
// model isn't there yet, and the Settings' Models group opens it for any (MainWindow::showModel()).
#pragma once

#include "services/ModelStore.h"
#include "ui/components/WrappedLabel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
class ModelPanel : public juce::Component,
                   private juce::ChangeListener
{
public:
    explicit ModelPanel (StoredModel&); // which must outlive it
    ~ModelPanel() override;

    static constexpr int width = 560, height = 560;

    // Told once, as the model is there, however it got there: what the feature that opened the window goes on with. None, or the
    // window closed before: nothing goes on.
    std::function<void()> onInstalled;

    // For tests: what the window says, its buttons, and whether the progress bar shows.
    juce::String getAbout() const { return about.getText(); }
    juce::String getFacts() const { return facts.getText(); }
    juce::String getLicenceText() const { return licenceText.getText(); }
    juce::String getStatus() const { return status.getText(); }
    juce::Button& getActionButton() noexcept { return action; }
    juce::Button& getPageButton() noexcept { return page; }
    bool showsProgress() const { return progressBar.isVisible(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;

private:
    StoredModel& model;
    juce::Label name;
    WrappedLabel about, facts, trainingData, status;
    juce::TextEditor licenceText;
    double progress = 0.0; // what the progress bar shows
    juce::ProgressBar progressBar { progress };
    juce::TextButton action, page;

    void refresh(); // as the model is now
    void runAction();
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    JUCE_DECLARE_NON_COPYABLE (ModelPanel)
};

// How a model stands, in a sentence, for its window and its row in the settings: "Not downloaded.", how far the download is,
// where it is, or why the last download or removal failed.
juce::String describeModelState (const StoredModel&);
} // namespace phazite::ui
