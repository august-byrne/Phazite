// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ModelStore.h"
#include "model/base/SharedFile.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"

#include <PhaziteData.h>
#include <PhaziteText/services.h>

#include <functional>
#include <string_view>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::services;

namespace
{
    // Beside each model, as its licence asks of a copy.
    constexpr const char* licenceFileName = "LICENSE.txt";
    constexpr const char* noticeFileName = "NOTICE.txt";

    // A licence's or a notice's text, from resources/models/.
    juce::String readText (const char* resource)
    {
        int size = 0;
        const auto* data = PhaziteData::getNamedResource (resource, size);
        jassert (data != nullptr);
        return data != nullptr ? juce::String::fromUTF8 (data, size) : juce::String();
    }

    // Why a download didn't arrive, in the words the user reads.
    juce::String describe (const Download::Result& got, const ModelInfo& info, const juce::File& folder)
    {
        const auto domain = got.address.getDomain();

        switch (got.problem)
        {
            case Download::Problem::noFile:
                return words::downloads::noFile (got.address.getLocalFile().getFullPathName());
            case Download::Problem::notHttps:
                return words::downloads::httpsOnly (got.address.toString (false));
            case Download::Problem::noConnection:
                return words::downloads::noConnection (domain);
            case Download::Problem::refusedRedirect:
                return words::downloads::refusedRedirect (domain);
            case Download::Problem::badStatus:
                return words::models::answered (domain, got.status, info.name);
            case Download::Problem::tooLarge:
                return words::downloads::largerThan (info.name);
            case Download::Problem::cannotWrite:
                return words::downloads::cannotWrite (folder.getFullPathName());
            case Download::Problem::none:
            case Download::Problem::cancelled:
                break;
        }

        return {};
    }
} // namespace

//==============================================================================
struct StoredModel::Job final : public juce::Thread
{
    explicit Job (StoredModel& m)
        : juce::Thread ("Phazite model download"), // not user text: a thread's name
          owner (m)
    {
    }

    ~Job() override
    {
        cancel();
        stopThread (-1); // its read cancelled: never ended by force
    }

    void cancel()
    {
        signalThreadShouldExit();
        download.cancel(); // stops a read that waits for the network
    }

    void run() override
    {
        const auto result = fetch();

        // What arrived in part went with fetch(); the folder made for it goes too.
        if (! owner.isInstalled())
            owner.deleteTexts();

        if (result.failed() && ! threadShouldExit())
            owner.update (State::failed, 0.0, result.getErrorMessage());
        else
            owner.update (owner.isInstalled() ? State::installed : State::notInstalled, 0.0);
    }

    juce::Result fetch()
    {
        const auto& model = owner.info;

        // Through a copy: the message thread reads the folder meanwhile.
        if (copyToAsk (owner.folder).createDirectory().failed())
            return juce::Result::fail (words::downloads::couldntMakeFolder (owner.folder.getFullPathName()));

        // Never more than the model, whatever the server sends; byte for byte the model, or nothing.
        const auto got = download.fetch (model.address, owner.folder.getChildFile (model.fileName),
                                         { .maxSize = model.size,
                                           .expectedSize = model.size,
                                           .onProgress = [this] (double done) { owner.update (State::downloading, done); },
                                           .open = owner.opener != nullptr ? owner.opener : Download::Opener (Download::openWeb) });

        if (threadShouldExit())
            return juce::Result::ok();

        if (! got.arrived())
            return juce::Result::fail (describe (got, model, owner.folder));

        if (got.size != model.size)
            return juce::Result::fail (words::downloads::stoppedEarly);

        if (got.sha256 != model.sha256)
            return juce::Result::fail (words::downloads::damaged);

        return owner.putInPlace (*got.file);
    }

    StoredModel& owner;
    Download download;
};

//==============================================================================
StoredModel::StoredModel (ModelInfo i, const juce::File& modelsFolder, Settings& s, Download::Opener open)
    : info (std::move (i)),
      folder (modelsFolder.getChildFile (info.id)),
      settings (s),
      opener (std::move (open))
{
    state = isInstalled() ? State::installed : State::notInstalled;
}

StoredModel::~StoredModel()
{
    job = nullptr; // before the change messages it sends can't go anywhere
}

StoredModel::State StoredModel::getState() const
{
    const juce::ScopedLock sl (lock);
    return state;
}

double StoredModel::getProgress() const
{
    const juce::ScopedLock sl (lock);
    return progress;
}

juce::String StoredModel::getError() const
{
    const juce::ScopedLock sl (lock);
    return error;
}

void StoredModel::update (State newState, double newProgress, const juce::String& newError)
{
    {
        const juce::ScopedLock sl (lock);
        state = newState;
        progress = newProgress;
        error = newError;
    }

    sendChangeMessage(); // to the message thread
}

bool StoredModel::isInstalled() const
{
    const auto file = folder.getChildFile (info.fileName);
    return file.existsAsFile() && file.getSize() == info.size;
}

ModelFile StoredModel::getFile() const
{
    return { .file = folder.getChildFile (info.fileName), .size = info.size, .sha256 = info.sha256 };
}

juce::String StoredModel::getAcceptedLine() const
{
    return info.id + " " + info.sha256;
}

bool StoredModel::needsAccepting() const
{
    return info.needsAcceptance && ! settings.get (Settings::acceptedModels).contains (getAcceptedLine());
}

void StoredModel::accept()
{
    auto accepted = settings.get (Settings::acceptedModels);
    accepted.addIfNotAlreadyThere (getAcceptedLine());
    settings.set (Settings::acceptedModels, accepted);
    sendChangeMessage();
}

bool StoredModel::canDownload() const
{
    return opener != nullptr || info.address.isLocalFile() || Download::canUseWeb();
}

bool StoredModel::download()
{
    if (needsAccepting() || getState() == State::downloading)
        return false;

    if (! canDownload())
    {
        update (State::failed, 0.0, words::models::cantDownload);
        return false;
    }

    job = nullptr; // the last one, which has finished
    update (State::downloading, 0.0);
    job = std::make_unique<Job> (*this);
    job->startThread();
    return true;
}

void StoredModel::cancel()
{
    if (job != nullptr && getState() == State::downloading)
        job->cancel();
}

juce::Result StoredModel::putInPlace (juce::TemporaryFile& arrived) const
{
    const auto licence = getBytes (info.licenceText);
    const auto notice = getBytes (info.notice);

    // Its licence and its notice first, so that the model is never there without them.
    if (auto written = writeWholeFile (folder.getChildFile (licenceFileName), licence.data(), licence.size()); written.failed())
        return written;

    if (info.notice.isNotEmpty())
        if (auto written = writeWholeFile (folder.getChildFile (noticeFileName), notice.data(), notice.size()); written.failed())
            return written;

    if (! arrived.overwriteTargetFileWithTemporary())
        return juce::Result::fail (words::downloads::couldntPut (info.name, folder.getFullPathName()));

    return juce::Result::ok();
}

void StoredModel::deleteTexts() const
{
    folder.getChildFile (licenceFileName).deleteFile();
    folder.getChildFile (noticeFileName).deleteFile();

    // Only what Phazite put there: a folder with anything else in it stays. Through a copy, as the download's thread does this
    // while the message thread reads the folder.
    if (const auto asked = copyToAsk (folder);
        asked.isDirectory() && asked.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0)
        asked.deleteFile();
}

void StoredModel::remove()
{
    if (getState() == State::downloading)
        return;

    const auto file = folder.getChildFile (info.fileName);

    if (! file.deleteFile()) // true where there is none
    {
        update (State::failed, 0.0, words::models::notRemoved (info.name));
        return;
    }

    deleteTexts();
    update (State::notInstalled, 0.0);
}

//==============================================================================
juce::File ModelStore::getDefaultFolder()
{
    return Settings::getFolder().getChildFile ("Models"); // not user text: a folder's name
}

std::vector<ModelInfo> ModelStore::getCatalogue()
{
    std::vector<ModelInfo> catalogue;

    // Spotify's Basic Pitch 0.4.0, the ONNX file its own package ships. Its licence, Apache-2.0, fits Phazite's, but part of
    // what it learned from is for non-commercial use only: so it is never part of Phazite, and each user accepts it before it
    // downloads (docs/design/ai.md).
    catalogue.push_back (
        { .id = basicPitchModel,
          .name = "Basic Pitch", // not user text: a name
          .about = words::models::basicPitchAbout,
          .fileName = "nmp.onnx",
          .address = juce::URL ("https://raw.githubusercontent.com/spotify/basic-pitch/fa5997af0a8210982619003269994a1be25eddf3/"
                                "basic_pitch/saved_models/icassp_2022/nmp.onnx"),
          .page = juce::URL ("https://github.com/spotify/basic-pitch"),
          .size = 230444,
          .sha256 = "2c3c1d144bfa61ad236e92e169c13535c880469a12a047d4e73451f2c059a0ec",
          .licence = "Apache-2.0",
          .licenceText = readText ("basic_pitch_license_txt"),
          .notice = readText ("basic_pitch_notice_txt"),
          .trainingData = words::models::basicPitchTrainingData,
          .needsAcceptance = true });

    return catalogue;
}

ModelStore::ModelStore (Settings& settings, const juce::File& folder, std::vector<ModelInfo> catalogue, const Download::Opener& opener)
{
    for (auto& info : catalogue)
        models.push_back (std::make_unique<StoredModel> (std::move (info), folder, settings, opener));
}

ModelStore::~ModelStore() = default;

StoredModel* ModelStore::find (const juce::String& id) const
{
    for (const auto& model : models)
        if (model->getInfo().id == id)
            return model.get();

    return nullptr;
}
} // namespace phazite
