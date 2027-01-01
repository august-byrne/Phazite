// SPDX-License-Identifier: AGPL-3.0-or-later
// The models Phazite can download, each for one feature that runs it on this computer (services/ModelRunner.h). None is part
// of Phazite or of its installer: each is a file pinned by its address (at one commit of its repository), its size and its
// SHA-256, downloaded only when the user asks, from a window that shows its licence and what it was trained on
// (ui/shell/ModelPanel.h), and refused if a byte differs.
//
// A feature asks for its model by ID: find (basicPitchModel)->isInstalled(), then getFile() for ModelRunner::start(); where it
// isn't installed, it opens that window. A new model is an entry in getCatalogue() (ModelStore.cpp), its words in
// resources/strings/en/services.json, its licence's and notice's texts in resources/models/, and code that runs it, as
// services/BasicPitchNetwork.h runs Basic Pitch.
#pragma once

#include "services/Download.h"
#include "services/ModelRunner.h"
#include "services/Settings.h"

#include <juce_events/juce_events.h>

#include <memory>
#include <vector>

namespace phazite
{
// What Phazite knows of a model before it is downloaded.
struct ModelInfo
{
    juce::String id {};    // never changed, and its folder's name
    juce::String name {};  // as the window and the settings show it
    juce::String about {}; // what Phazite does with it, in a sentence or two
    juce::String fileName {};
    juce::URL address {}; // pinned to a commit, so that what is there never changes
    juce::URL page {};    // its project's page
    juce::int64 size = 0;
    juce::String sha256 {};       // in lowercase hexadecimal
    juce::String licence {};      // its SPDX short name
    juce::String licenceText {};  // whole
    juce::String notice {};       // the NOTICE file its licence asks to go with it, whole; none if it has none
    juce::String trainingData {}; // what it was trained on and under which terms, in a sentence or two

    // Whether the terms of its licence, or of what it was trained on, don't fit Phazite's own licence (the AGPL), as a ban on
    // commercial use doesn't. The user must then accept its licence before it downloads.
    bool needsAcceptance = false;
};

inline constexpr const char* basicPitchModel = "basic-pitch"; // notes from audio

// One model: its state, and what the user does with it. A change message follows every change of what it says. Message
// thread.
class StoredModel : public juce::ChangeBroadcaster
{
public:
    enum class State
    {
        notInstalled,
        downloading,
        installed,
        failed // the last download or removal: getError() says why
    };

    StoredModel (ModelInfo, const juce::File& modelsFolder, Settings&, Download::Opener);
    ~StoredModel() override;

    const ModelInfo& getInfo() const noexcept { return info; }
    juce::File getFolder() const { return folder; } // its file, with its licence and notice beside it

    State getState() const;
    double getProgress() const; // of the download, from 0 to 1
    juce::String getError() const;
    bool isInstalled() const; // its file there, of its size, whatever the last attempt did; asks the disk

    // For ModelRunner, which checks the file against its size and hash before any work on it.
    ModelFile getFile() const;

    // Whether the user has yet to accept its licence, which accept() keeps in the settings for this very file: another
    // version asks again.
    bool needsAccepting() const;
    void accept();

    // Whether this build reaches the web (Download::canUseWeb()), or it was given a stand-in for it.
    bool canDownload() const;

    // Downloads and checks it on a thread of its own. False, having done nothing, while it downloads or needsAccepting().
    bool download();
    void cancel(); // nothing of it stays

    // Deletes its file, with its licence and notice: it can be downloaded again.
    void remove();

private:
    struct Job;

    const ModelInfo info;
    const juce::File folder;
    Settings& settings;
    const Download::Opener opener;
    std::unique_ptr<Job> job;

    mutable juce::CriticalSection lock; // guards what follows, which the job's thread changes
    State state = State::notInstalled;
    double progress = 0.0;
    juce::String error;

    juce::String getAcceptedLine() const; // as the settings keep it
    void update (State, double newProgress, const juce::String& newError = {});
    juce::Result putInPlace (juce::TemporaryFile&) const; // the job's thread
    void deleteTexts() const;                             // the licence, the notice and the folder, if nothing else is in it

    JUCE_DECLARE_NON_COPYABLE (StoredModel)
};

// Every model Phazite offers. Message thread.
class ModelStore
{
public:
    // In the app's data folder, beside the settings.
    static juce::File getDefaultFolder();
    static std::vector<ModelInfo> getCatalogue();

    // Tests give a folder, a catalogue and a stand-in for the web of their own. The settings must outlive this.
    explicit ModelStore (Settings&, const juce::File& folder = getDefaultFolder(), std::vector<ModelInfo> = getCatalogue(),
                         const Download::Opener& = {});
    ~ModelStore();

    int size() const noexcept { return (int) models.size(); }
    StoredModel& operator[] (int index) const { return *models[(size_t) index]; }
    StoredModel* find (const juce::String& id) const; // none for an ID the catalogue hasn't

private:
    std::vector<std::unique_ptr<StoredModel>> models;

    JUCE_DECLARE_NON_COPYABLE (ModelStore)
};
} // namespace phazite
