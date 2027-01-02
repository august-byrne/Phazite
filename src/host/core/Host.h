// SPDX-License-Identifier: AGPL-3.0-or-later
// The helper program's side of Phazite: the pipe Phazite made, which it connects to, Phazite's requests, each handled
// on the helper's message thread (where plug-ins are made, as their formats ask) and answered with the request's
// number, the instances it hosts with their editors (Editor.h), and what they change themselves, told to Phazite thirty
// times a second at most (a key Phazite takes over an editor at once, and what an instance changed in a render before the
// answer to its being given back); and the plug-in scan, a file at a time. It quits when Phazite asks or the pipe goes
// (Phazite closed or crashed).
#pragma once

#include "Editor.h"
#include "Instance.h"
#include "sandbox/core/Protocol.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <map>
#include <memory>

namespace phazite::host
{
// The plug-in formats the program hosts: the app's (src/host/app/Formats.cpp), or the tests' helper's, with their
// stand-ins (tests/host/TestFormats.cpp).
void addPluginFormats (juce::AudioPluginFormatManager&);

class Host final : private juce::Timer
{
public:
    Host();
    ~Host() override;

    // Connects to the pipe named by the program's command line ("--PhaziteSandbox:<pipe>"); false if there is none.
    bool connect (const juce::String& commandLine);

private:
    class Pipe;

    juce::AudioPluginFormatManager formats;
    std::unique_ptr<Pipe> pipe;
    std::map<std::int64_t, std::unique_ptr<Instance>> instances;
    std::map<std::int64_t, std::unique_ptr<Editor>> editors; // by their instances' IDs: each goes before its instance
    std::shared_ptr<void> endsWithPhazite;                   // endWithPhazite()'s, while connected

    void received (const juce::MemoryBlock&);
    void handle (const juce::MemoryBlock&); // on the message thread
    void send (const juce::MemoryBlock&);
    void timerCallback() override;

    // A request read whole, handled and answered with its reply under its number; a notice read whole, handled. One that
    // doesn't read whole is dropped.
    template <typename Request, typename Reply>
    void answer (sandbox::MessageReader&, Reply (Host::*) (const Request&));

    template <typename Notice>
    void take (sandbox::MessageReader&, void (Host::*) (const Notice&));

    Instance* findInstance (std::int64_t id) const;

    // Phazite's requests and notices (sandbox/core/Protocol.h), each by its handler.
    sandbox::messages::Hello::Reply hello (const sandbox::messages::Hello&);
    sandbox::messages::Done heartbeat (const sandbox::messages::Heartbeat&);
    sandbox::messages::OpenInstance::Reply openInstance (const sandbox::messages::OpenInstance&);
    sandbox::messages::Done closeInstance (const sandbox::messages::CloseInstance&);
    sandbox::messages::PrepareInstance::Reply prepareInstance (const sandbox::messages::PrepareInstance&);
    sandbox::messages::GetState::Reply getState (const sandbox::messages::GetState&);
    sandbox::messages::Done setState (const sandbox::messages::SetState&);
    sandbox::messages::ParameterText::Reply parameterText (const sandbox::messages::ParameterText&);
    sandbox::messages::ParameterValue::Reply parameterValue (const sandbox::messages::ParameterValue&);
    sandbox::messages::Stats::Reply stats (const sandbox::messages::Stats&);
    sandbox::messages::Done setProgram (const sandbox::messages::SetProgram&);
    sandbox::messages::OpenEditor::Reply openEditor (const sandbox::messages::OpenEditor&);
    sandbox::messages::Done closeEditor (const sandbox::messages::CloseEditor&);
    sandbox::messages::Scan::Reply scan (const sandbox::messages::Scan&);
    sandbox::messages::Done playLive (const sandbox::messages::PlayLive&);
    void quit (const sandbox::messages::Quit&);
    void setParameter (const sandbox::messages::SetParameter&);
    void placeEditor (const sandbox::messages::PlaceEditor&);
    void setEditorKeys (const sandbox::messages::SetEditorKeys&);
};

// The helper process ends at once when a plug-in crashes it, rather than with the operating system's dialog. Its CPU
// time so far, in seconds, and its memory: what of it is in memory and no other process's, in bytes.
void endQuietlyOnCrashes();

// On Windows, the helper process kept out of Windows' power throttling, which it would otherwise be in while none of its
// windows shows (no plug-in's editor open): neither run at reduced speed, nor its timer asks ignored (Windows 11), which
// would make its sleeps of a millisecond (a render's wait for the offline switch) last a whole tick of 15.6 ms. A Windows
// that doesn't know either is left as it is. Nothing elsewhere.
void keepFullSpeed();

double getProcessCpuSeconds();
std::int64_t getProcessMemoryBytes();

// The helper ends as Phazite does, however Phazite ends (a crash, or ended from outside), whatever its own message
// thread is doing (the pipe's loss quits it through that thread, which a plug-in may keep). On Windows Phazite has put it
// in a job that ends it before it ran (sandbox/client/HelperProcess_windows.cpp): nothing to do. On Linux and macOS a
// thread watches for its parent to go (its parent's ID changes as it is orphaned), four times a second, and ends the
// process a second after unless it has quit by then (Linux's PR_SET_PDEATHSIG would end it as the thread that started it
// ends, which needn't be Phazite's end). Kept while connected: what is returned stops the watching as it goes.
std::shared_ptr<void> endWithPhazite();

// Built with a sanitizer on Linux and macOS: what the helper writes to stderr goes to the copy of Phazite's that its
// command line names ("--PhaziteSandboxErrors:<descriptor>"), first thing as it starts. Nothing without that argument.
void writeErrorsTo (const juce::String& commandLine);
} // namespace phazite::host
