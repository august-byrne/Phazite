// SPDX-License-Identifier: AGPL-3.0-or-later
// Devices' windows (docs/design.md, section 9): a plug-in's own window, with the plug-in's editor (SandboxedEditor.h); and,
// when the user wants one (roadmap step 2.17), one of Phazite's own devices' editors out of the Devices view
// (ui/mixer/DevicesView.h), named after it and its channel ("EQ - Bass"), which can be made larger or smaller; containers
// show in the Devices view only. The windows float over the main window (above it but not above other apps, minimised and
// moved with it) and open where they were last, which the project keeps as view state. Play and stop, and the computer
// keyboard, work in a plug-in's (ui/input/PluginKeys.h), and every shortcut in one of Phazite's own, as in the main window.
// A plug-in's has a menu bar with one menu, Plug-in (roadmap step 2.12): Save Preset..., Load Preset (the presets saved for
// the plug-in) and Send All Keys to the Plug-in; and at its right end, for a plug-in with a sidechain, what the sidechain
// listens to, its key, picked there (ui/devices/SidechainMenus.h), as Logic's and Cubase's plug-in windows have theirs: the
// one place to choose it, inside the plug-in, beside its own controls. They are the app's: the model asks for them by the
// devices' IDs (model/mixer/MixerModel.h: showDeviceWindow()), through the project context's DeviceWindowHost, which
// DeviceWindows is.
#pragma once

#include "SandboxedEditor.h"
#include "model/base/IDs.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <map>
#include <memory>

namespace phazite::ui
{
class PluginKeys;
}

namespace phazite
{
class Library;
class Settings;

// What devices' windows work with, the main window's: the open project, the user's presets, and the settings, which keep for
// each plug-in whether it gets every key, for the plug-in windows' menus; the keys Phazite takes over a plug-in's window and
// gives every shortcut in one of Phazite's own (ui/input/PluginKeys.h); and what a drum sampler's Swap in its own window
// asks (the browser's, which tries its sounds on the pad: ui/browser/Browser.h). Without them (in tests), the menus' items are
// off, no key is taken, and the pads have no Swap.
struct PluginWindowServices
{
    ProjectContext& context;
    Library& library;
    Settings& settings;
    ui::PluginKeys& keys;
    std::function<void (DeviceID, int pad)> swap {};
};

// The windows of a project context's devices, one for each device that shows one, which this owns: it shows them for the
// model from when it is made (it is the context's DeviceWindowHost until it goes) and closes them all as it goes and as
// another project opens. A window closes by itself when the song no longer has its device, when the device's track is
// frozen, and, a plug-in's, when its instance is gone; a plug-in's makes its editor again after the plug-in was reloaded.
// Closing a plug-in's window stores what the plug-in changed in it into the song, outside the undo history. The main
// window owns the app's. Message thread only.
class DeviceWindows final : public DeviceWindowHost,
                            private ProjectContext::Listener,
                            private juce::Timer // the plug-ins' windows opening
{
public:
    // New windows open over a window (the main window), the first time; without one, over the window in front. They work
    // with the services given (the main window's), which outlive this, or without any.
    explicit DeviceWindows (ProjectContext&, juce::Component* openOver = nullptr, const PluginWindowServices* = nullptr);
    ~DeviceWindows() override;

    // A device's window, shown, or brought to the front if it shows: nothing for a device that has none to show (a plug-in
    // that didn't load, or makes no editor, a frozen device, a container). A plug-in's opens without the message thread
    // waiting (known bug 166): once the plug-in has loaded, if it still loads, and once its helper has made its editor,
    // which it is asked for then. Meanwhile it is opening: shown again, nothing more is asked; closed, or its device gone or
    // frozen, or another project opened, it doesn't open.
    void show (DeviceID) override;
    bool isOpen (DeviceID) const override;
    bool isOpening (DeviceID) const override;
    void close (DeviceID) override;
    void closeAll();

    // A device's window while it shows, or nullptr.
    juce::DocumentWindow* findWindow (DeviceID) const;

    // Whether a component is in a plug-in's window, or in one of Phazite's own devices' (or is that window).
    static bool isInPluginWindow (const juce::Component&);
    static bool isInDeviceWindow (const juce::Component&);

    // How often the windows still opening have been looked at so far (for the tests).
    int countOpeningLooks() const noexcept { return openingLooks; }

private:
    ProjectContext& context;
    juce::Component* const openOver;
    const PluginWindowServices* const services;
    std::map<DeviceID, std::unique_ptr<juce::DocumentWindow>> windows;

    // A plug-in's window to open: its editor asked for, once the plug-in has loaded, of that instance as reloaded so often.
    struct Opening
    {
        std::unique_ptr<SandboxedEditorRequest> request;
        std::shared_ptr<HostedPlugin> instance;
        int generation = 0;
    };

    std::map<DeviceID, Opening> opening;
    static constexpr int lookMilliseconds = 20; // how often what opens is looked at
    int openingLooks = 0;                       // countOpeningLooks()

    juce::Point<int> choosePosition (const juce::Component& window) const;
    void place (DeviceID, std::unique_ptr<juce::DocumentWindow>);
    void lookAtOpening();
    void editorMade (DeviceID, std::unique_ptr<SandboxedEditor>);
    void timerCallback() override;
    void projectChanged() override { closeAll(); }

    JUCE_DECLARE_NON_COPYABLE (DeviceWindows)
};

// The menu bar of a plug-in's window, for a plug-in of a project context's song, the window given, with the services given (none in
// tests): its keys (ui/input/PluginKeys.h) follow the menu's switch. Its presets are those of the services' project only.
std::unique_ptr<juce::MenuBarModel> createPluginMenu (ProjectContext&, DeviceID, juce::Component& window,
                                                      const PluginWindowServices* = nullptr);

// The header row of a plug-in's window, along its top: the menu bar of a menu (createPluginMenu()), which must outlive it,
// and at its right end, for a plug-in with a sidechain, its key's picker, titled "Key".
class PluginWindowHeader : public juce::Component
{
public:
    PluginWindowHeader (ProjectContext&, DeviceID, juce::MenuBarModel&);
    ~PluginWindowHeader() override;

    juce::Component* getKeyPicker() const noexcept; // nullptr for a plug-in without a sidechain

    // Shows what the key is now, after a change made elsewhere (an undo); the window does it, twice a second.
    void refresh();

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Parts;
    std::unique_ptr<Parts> parts;
};
} // namespace phazite
