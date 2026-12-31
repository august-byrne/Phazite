// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PluginWindow.h"
#include "SandboxedEditor.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/DevicesValue.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/plugins/internal/DeviceStore.h"
#include "model/presets/PresetModel.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/PluginInstances.h"
#include "services/Library.h"
#include "services/Settings.h"
#include "ui/browser/Browser.h"
#include "ui/components/WindowFrame.h"
#include "ui/devices/DeviceWindowContent.h"
#include "ui/devices/DrumSamplerEditor.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/input/PluginKeys.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/app.h>
#include <PhaziteText/model-arrangement.h>
#include <PhaziteText/ui-browser.h>
#include <PhaziteText/ui-components.h>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::app;
namespace buttons = ::phazite::text::ui::components::buttons;
namespace browserWords = ::phazite::text::ui::browser::browser;
namespace arrangementWords = ::phazite::text::model::arrangement;

namespace
{
    constexpr int checksPerSecond = 2; // how often a window looks whether what it shows is still there
    constexpr int cascadeOffset = 30;  // how far right and down of the last a window opens, when it has no place kept

    constexpr int keyPickerWidth = 160; // the header's sidechain, at its right end, after its label

    // How the settings know a plug-in in every project: by its format, maker and name ("VST3/Xfer Records/Serum").
    juce::String getIdentity (const PluginIdentity& plugin)
    {
        return plugin.format + "/" + plugin.maker + "/" + plugin.name;
    }

    void updateWindowsKeys(); // every open window's, after a plug-in's switch changed

    // What a plug-in's window knows of its presets' folders without asking the disk, for its menu to list them as it opens
    // (ui::makeDevicePresetMenu()): the index's rows, where it holds the folders whole (which its patches keep up to date);
    // else what the window's listings gave last (Library::startListing(): the disk read on a listing thread), each folder's
    // folders listed in their turn as its rows come. The window lists its folders as it opens, and again each time its menu
    // is used (lookAgain()), keeping what it knows until the new rows land: the menu open now can't change, the next one shows
    // them. Nothing for a folder not listed yet.
    class KnownPresets
    {
    public:
        explicit KnownPresets (const Library& l)
            : library (l)
        {
        }

        // Listed, unless it is already.
        void list (const juce::Array<juce::File>& folders)
        {
            if (const auto key = getKey (folders); listings.count (key) == 0)
                start (key, folders);
        }

        // Every folder it knows listed again: where the index holds one whole, its rows at once and the disk read beside them,
        // which patches the index where it differs (a preset copied in from outside); elsewhere the disk's rows, once read.
        // Not a folder whose listing hasn't given its rows yet: a read under way isn't given up for a new one, which would
        // only join it.
        void lookAgain()
        {
            std::vector<std::pair<juce::String, juce::Array<juce::File>>> all;

            for (const auto& [key, each] : listings)
                if (! each.waiting)
                    all.emplace_back (key, each.folders);

            for (const auto& [key, folders] : all)
                start (key, folders);
        }

        std::optional<std::optional<std::vector<LibraryItem>>> find (const juce::Array<juce::File>& folders) const
        {
            if (auto fromIndex = library.knowFolders (folders))
                return fromIndex;

            if (const auto found = known.find (getKey (folders)); found != known.end())
                return std::optional<std::optional<std::vector<LibraryItem>>> (std::in_place, found->second);

            return std::nullopt;
        }

    private:
        // A folder's listing, and the one before it, kept until the next: what it gave on its way to the message thread as a new
        // one started (Library::FolderListing: one cancelled gives nothing more) still lands.
        struct Listing
        {
            juce::Array<juce::File> folders;
            std::unique_ptr<Library::FolderListing> listing, previous;
            bool waiting = false; // its rows not given yet
        };

        const Library& library;
        std::map<juce::String, Listing> listings;                              // by their folders' paths
        std::map<juce::String, std::optional<std::vector<LibraryItem>>> known; // what each gave last

        static juce::String getKey (const juce::Array<juce::File>& folders)
        {
            juce::StringArray paths;

            for (const auto& folder : folders)
                paths.add (folder.getFullPathName());

            return paths.joinIntoString ("\n");
        }

        void start (const juce::String& key, const juce::Array<juce::File>& folders)
        {
            // Waiting before it starts: a listing the index answers gives its rows, and lists their folders, before it returns.
            auto& each = listings[key];
            each.folders = folders;
            each.waiting = true;
            auto listing = library.startListing (folders, [this, key] (std::optional<std::vector<LibraryItem>> rows)
                                                 { listed (key, std::move (rows)); });
            auto& now = listings[key];
            now.previous = std::move (now.listing);
            now.listing = std::move (listing);
        }

        void listed (const juce::String& key, std::optional<std::vector<LibraryItem>> rows)
        {
            listings[key].waiting = false;

            if (rows.has_value())
                for (const auto& item : *rows)
                    if (item.kind == LibraryItem::Kind::folder)
                        list (library.getPresetFoldersWith (item.file));

            known[key] = std::move (rows);
        }
    };

    // The menu bar's one menu (docs/design.md, section 9; roadmap step 2.12).
    class PluginMenu : public juce::MenuBarModel
    {
    public:
        PluginMenu (ProjectContext& c, DeviceID d, juce::Component& w, const PluginWindowServices* given)
            : context (c),
              id (d),
              window (w),
              services (given)
        {
            if (const auto* song = findSong (context))
            {
                if (const auto* device = findDevice (*song, id); device != nullptr && device->isPlugin())
                {
                    name = getDeviceName (*song, id);
                    identity = getIdentity (device->plugin);
                }
            }

            // Its presets' folders listed as it opens, for the menu, which reads no disk.
            if (isInOpenProject())
            {
                knownPresets = std::make_unique<KnownPresets> (services->library);
                knownPresets->list (getPresetFolders());
            }
        }

        juce::StringArray getMenuBarNames() override { return juce::StringArray (juce::String (words::pluginWindow::menu)); }

        juce::PopupMenu getMenuForIndex (int, const juce::String&) override
        {
            juce::PopupMenu menu;
            const auto inProject = isInOpenProject();
            menu.addItem (browserWords::menu::savePreset, inProject, false, whileOpen ([this] { savePreset(); }));

            const auto presets = inProject && knownPresets != nullptr ? makePresetMenu() : juce::PopupMenu();
            menu.addSubMenu (words::pluginWindow::loadPreset, presets, presets.getNumItems() > 0);

            menu.addSeparator();
            menu.addItem (words::pluginWindow::sendAllKeys, services != nullptr && identity.isNotEmpty(), getsAllKeys(),
                          whileOpen ([this] { toggleAllKeys(); }));

            // The presets' folders looked at again in the background, for the next time it opens.
            lookAgainAtPresets();
            return menu;
        }

        void menuBarActivated (bool isActive) override
        {
            if (isActive)
                lookAgainAtPresets();
        }

        void menuItemSelected (int, int) override {} // each item runs its own action

        // Tells the window's keys whether the plug-in gets them all, as the settings say.
        void updateKeys()
        {
            if (services != nullptr)
                services->keys.setSendsAllKeys (window, getsAllKeys());
        }

    private:
        ProjectContext& context;
        const DeviceID id;
        juce::Component& window;
        const PluginWindowServices* const services; // none in tests
        juce::String name, identity;                // the plug-in's, as its window opened
        std::unique_ptr<juce::FileChooser> chooser;
        std::unique_ptr<KnownPresets> knownPresets; // while it is a device of the open project as it opened

        // An item's action, which JUCE runs once the menu has closed: nothing if the window, and this menu with it, has
        // gone meanwhile.
        std::function<void()> whileOpen (std::function<void()> action)
        {
            return [open = juce::Component::SafePointer<juce::Component> (&window), run = std::move (action)]
            {
                if (open != nullptr)
                    run();
            };
        }

        // Presets go to and from the devices of the project the services have open only, while its song has the device.
        bool isInOpenProject() const
        {
            if (services == nullptr || &services->context != &context)
                return false;

            const auto* song = findSong (context);
            return song != nullptr && holdsDevice (*song, id);
        }

        // Its folder among the user's presets, named after it in the plug-ins' folder (PresetModel.h: getPresetFolderName()).
        juce::File getPresetFolder() const
        {
            return services->library.getPresetsFolder().getChildFile (getPresetFolderName (services->context, id));
        }

        // Its folders among the presets (in the user's, and in Phazite's, which has none for plug-ins).
        juce::Array<juce::File> getPresetFolders() const
        {
            return services->library.getPresetFolders (getPresetFolderName (services->context, id));
        }

        void lookAgainAtPresets()
        {
            if (knownPresets != nullptr && isInOpenProject())
                knownPresets->lookAgain();
        }

        // The presets saved for it, in its folder and the folders in it, from what the window knows of them: none read from the
        // disk as the menu opens.
        juce::PopupMenu makePresetMenu()
        {
            return ui::makeDevicePresetMenu (
                services->library,
                [this] (const juce::Array<juce::File>& folders)
                {
                    // One it doesn't know yet (a folder the index has that the window hasn't listed) is listed for next time.
                    auto found = knownPresets->find (folders);

                    if (! found.has_value())
                        knownPresets->list (folders);

                    return found;
                },
                getPresetFolderName (services->context, id), name,
                [this, open = juce::Component::SafePointer<juce::Component> (&window)] (const juce::File& file)
                {
                    if (open != nullptr)
                        loadPreset (file);
                });
        }

        void savePreset()
        {
            if (! isInOpenProject())
                return;

            ui::askWhereToSavePreset (chooser, getPresetFolder(), name,
                                      [this] (const juce::File& file)
                                      {
                                          if (! isInOpenProject())
                                              return;

                                          // Once the plug-in's state is in (known bug 166); a save that failed says why itself
                                          // (PresetModel.h: saveDevicePreset()).
                                          services->context.withPluginStates (
                                              [context = &services->context, library = &services->library, device = id, file,
                                               open = juce::Component::SafePointer<juce::Component> (&window), this] (bool go)
                                              {
                                                  if (! go || ! saveDevicePreset (*context, device, file))
                                                      return;

                                                  library->notePresetSaved (file); // the browser shows it

                                                  // And this menu, where the index doesn't hold its folders: what it shows stays until then.
                                                  if (open != nullptr && knownPresets != nullptr && isInOpenProject())
                                                      knownPresets->lookAgain();
                                              });
                                      });
        }

        void loadPreset (const juce::File& file)
        {
            if (! isInOpenProject())
                return;

            // Once the plug-in's state is in, so that an undo brings back what it has now (known bug 166).
            loadPresetWithPluginStates (
                services->context, id, file,
                [file, plugin = name] (bool loaded)
                {
                    if (! loaded)
                        showProblem (plugin, words::pluginWindow::couldntLoadPreset (file.getFileNameWithoutExtension(), plugin));
                });
        }

        // One that comes after its window may have gone (a load that waited for the plug-in's state).
        static void showProblem (const juce::String& title, const juce::String& message)
        {
            juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                              .withIconType (juce::MessageBoxIconType::WarningIcon)
                                              .withTitle (title)
                                              .withMessage (message)
                                              .withButton (buttons::ok, 0),
                                          nullptr);
        }

        void showProblem (const juce::String& message)
        {
            juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                              .withIconType (juce::MessageBoxIconType::WarningIcon)
                                              .withTitle (name)
                                              .withMessage (message)
                                              .withButton (buttons::ok, 0)
                                              .withAssociatedComponent (&window),
                                          nullptr);
        }

        bool getsAllKeys() const
        {
            return services != nullptr && identity.isNotEmpty()
                   && services->settings.get (Settings::pluginsGettingAllKeys).contains (identity);
        }

        // For every project, and every window of the plug-in.
        void toggleAllKeys()
        {
            if (services == nullptr || identity.isEmpty())
                return;

            auto plugins = services->settings.get (Settings::pluginsGettingAllKeys);

            if (plugins.contains (identity))
                plugins.removeString (identity);
            else
                plugins.add (identity);

            services->settings.set (Settings::pluginsGettingAllKeys, plugins);
            updateKeys();
            updateWindowsKeys();
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginMenu)
    };

    //==============================================================================
    // What a device's window does, a plug-in's or one of Phazite's own devices': it opens where it was last (kept as view
    // state in the song: model/mixer/internal/Mixer.h), on a screen that is there; it floats over the main window; and it
    // closes through its owner, as its close button is pressed and as what it shows goes.
    class DeviceWindowFrame : public ui::FramedWindow<juce::DocumentWindow>,
                              private juce::Timer
    {
    public:
        DeviceWindowFrame (DeviceWindows& windows, const PluginWindowServices* given, Song& s, DeviceID d)
            : FramedWindow (juce::String(), juce::Colour(), juce::DocumentWindow::closeButton, false), // on the desktop once placed
              owner (windows),
              services (given),
              song (&s),
              id (d)
        {
            setBackgroundColour (ui::getPalette (*this).surface);
            getConstrainer()->setMinimumOnscreenAmounts (0x10000, 50, 30, 50);
        }

        ~DeviceWindowFrame() override
        {
            if (auto* keys = getKeys())
                keys->unwatch (*this);
        }

        // Whether it has something to show (an editor).
        virtual bool hasEditor() const = 0;

        // Puts it on the desktop there, on a screen that is there, floating over a window (the main window, if there is one):
        // above it but not above other apps, minimised and moved with it, and off the taskbar (JUCE's associated component).
        // Then its moves are kept.
        void place (juce::Component* over, juce::Point<int> topLeft)
        {
            setBounds (onScreen (getBounds().withPosition (topLeft)));
            setAssociatedComponent (over);
            addToDesktop();
            placed = keepMoves = true;
            startTimerHz (checksPerSecond);
        }

        void closeButtonPressed() override { owner.close (id); } // deletes this

        void lookAndFeelChanged() override // the theme changed
        {
            FramedWindow::lookAndFeelChanged();
            setBackgroundColour (ui::getPalette (*this).surface);
        }

        void moved() override
        {
            // As view state, for the next time it opens (model/plugins/internal/DeviceStore.h).
            if (auto* shown = song.get(); keepMoves && shown != nullptr)
                setWindowPlace (*shown, id, { .x = getX(), .y = getY() });
        }

    protected:
        DeviceWindows& owner;
        const PluginWindowServices* const services; // the main window's; none in tests
        const juce::WeakReference<Song> song;
        const DeviceID id;

        // The keys Phazite takes over it, the main window's: none without its services.
        ui::PluginKeys* getKeys() const noexcept { return services != nullptr ? &services->keys : nullptr; }

        // Whether it was shown; and, as it closes, that what it does then is no move to keep.
        bool wasPlaced() const noexcept { return placed; }
        void stopKeepingMoves() noexcept { keepMoves = false; }

        // Twice a second, while the song has its device: whether it still has something to show (else it goes), and what
        // it shows of the device that changes.
        virtual bool refresh (Song&) = 0;

    private:
        bool placed = false, keepMoves = false;

        // A window kept where it was on a screen that isn't there any more (a project saved with a second screen beside
        // it) comes back to the nearest one.
        static juce::Rectangle<int> onScreen (juce::Rectangle<int> bounds)
        {
            const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (bounds);

            if (display == nullptr)
                return bounds;

            const auto area = display->userBounds.toNearestInt();
            return bounds.withPosition (
                juce::jlimit (area.getX(), std::max (area.getX(), area.getRight() - bounds.getWidth()), bounds.getX()),
                juce::jlimit (area.getY(), std::max (area.getY(), area.getBottom() - bounds.getHeight()), bounds.getY()));
        }

        void timerCallback() override
        {
            // A device the song no longer has (deleted, its track deleted, or the step that made it undone), or whose track
            // is frozen, shows nothing: its window goes. (This deletes the window, which a timer's callback may do.)
            auto* shown = song.get();

            if (shown == nullptr || ! holdsDevice (*shown, id) || isFrozenDevice (*shown, id) || ! refresh (*shown))
                owner.close (id);
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeviceWindowFrame)
    };

    //==============================================================================
    // A plug-in's window: its own editor, under the header with the Plug-in menu and, for a plug-in with a sidechain, its key.
    // It shows its instance in the song's playback session (player/plugins/internal/PluginInstances.h), and that instance's
    // editor again after the plug-in was reloaded.
    class PluginWindow final : public DeviceWindowFrame
    {
    public:
        // With its editor, made already (DeviceWindows::show()), of its instance as reloaded so many times.
        PluginWindow (DeviceWindows& windows, const PluginWindowServices* given, ProjectContext& context, Song& s, DeviceID d,
                      std::unique_ptr<SandboxedEditor> made, int madeGeneration)
            : DeviceWindowFrame (windows, given, s, d),
              menu (context, d, *this, given)
        {
            setName (getDeviceName (s, d));
            setMenuBar (&menu); // the bar's height, then the header in its place, which the window owns
            header = new PluginWindowHeader (context, d, menu);
            setMenuBarComponent (header);

            if (made != nullptr)
            {
                instance = made->getInstance();
                generation = madeGeneration;
                setEditor (std::move (made));
            }
        }

        ~PluginWindow() override
        {
            stopKeepingMoves();

            // What the plug-in changed in the window, into the song, outside the undo history.
            if (auto* shown = song.get(); shown != nullptr && wasPlaced())
                if (auto* session = findSession (*shown))
                    session->getPlugins().store (id);

            remaking = nullptr;
            setEditor (nullptr);
            header = nullptr;
            setMenuBar (nullptr); // before the menu goes, the header with it
        }

        bool hasEditor() const override { return editor != nullptr || remaking != nullptr || getContentComponent() == &loadingNote; }
        void updateKeys() { menu.updateKeys(); }

    private:
        PluginMenu menu;
        PluginWindowHeader* header = nullptr;   // the window's, along its top
        std::shared_ptr<HostedPlugin> instance; // what the editor shows
        int generation = 0;                     // the instance's reloads, as the editor was made
        std::unique_ptr<SandboxedEditor> editor;
        std::unique_ptr<SandboxedEditorRequest> remaking; // the editor of another instance, or of one reloaded, to come
        juce::Label loadingNote;                          // in its place while another instance loads

        // Another instance's editor (the song got the device back), or the same one's after it was reloaded, asked of its
        // helper without waiting (known bug 166): the window shows nothing of the plug-in meanwhile, and goes if none comes.
        void showEditorOf (std::shared_ptr<HostedPlugin> newInstance, int newGeneration)
        {
            remaking = nullptr;
            setEditor (nullptr); // first: the editor going lets go of the instance's callbacks, which the next one takes
            instance = std::move (newInstance);
            generation = newGeneration;
            remaking = requestSandboxedEditor (instance, getKeys(),
                                               [this] (std::unique_ptr<SandboxedEditor> made)
                                               {
                                                   remaking = nullptr;

                                                   if (made == nullptr)
                                                       owner.close (id); // deletes this
                                                   else
                                                       setEditor (std::move (made));
                                               });
        }

        // While another instance of it loads: no editor, a word that says so in its place, at the window's size.
        void showLoading()
        {
            if (getContentComponent() == &loadingNote)
                return;

            remaking = nullptr;
            setEditor (nullptr);
            instance = nullptr;
            generation = -1;
            loadingNote.setText (words::pluginWindow::loading (getName()), juce::dontSendNotification);
            loadingNote.setTitle (words::pluginWindow::loadingTitle);
            loadingNote.setJustificationType (juce::Justification::centred);
            ui::setThemeColour (loadingNote, juce::Label::textColourId, &ui::Palette::textMuted);
            setContentNonOwned (&loadingNote, false);
        }

        void setEditor (std::unique_ptr<SandboxedEditor> newEditor)
        {
            setConstrainer (nullptr);
            clearContentComponent();
            editor = std::move (newEditor);

            if (editor == nullptr)
                return;

            setContentNonOwned (editor.get(), true);
            setResizable (editor->isResizable(), false);

            // Play and stop, and the computer keyboard, work while the plug-in is being tweaked (ui/input/PluginKeys.h),
            // unless it gets every key.
            if (auto* keys = getKeys())
            {
                keys->watch (*this);
                menu.updateKeys();
            }
        }

        // Its plug-in gone (the window goes), or loaded again: another instance (the song got the device back), or the same
        // one opened again after its helper went, whose editor it then shows.
        bool refresh (Song& shown) override
        {
            auto* session = findSession (shown);
            auto current = session != nullptr ? session->getPlugins().find (id) : nullptr;

            // Another instance of it still loading, in the background, as the song got the device back (a version brought
            // back, Discard, a branch switched to in place): the window stays, saying so, and shows its editor once it is
            // in (the review of known bug 166: it closed).
            if (current == nullptr && session != nullptr && getPluginStatus (shown, id) == PluginInstances::Status::loading)
            {
                showLoading();
                return true;
            }

            if (current == nullptr)
                return false;

            if (const auto now = session->getPlugins().getGeneration (id); current != instance || now != generation)
            {
                showEditorOf (std::move (current), now);
                return hasEditor();
            }

            if (header != nullptr)
                header->refresh();

            return true;
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginWindow)
    };

    // One of Phazite's own devices out of the Devices view, when the user wants it: its editor, in a window named after it
    // and its channel ("EQ - Bass"), as large as its editor at first and then as the user makes it, its key's picker in it
    // (a compressor's, a vocoder's). The Devices view says meanwhile where it is, and its row there keeps its switch and mix.
    class DeviceWindow final : public DeviceWindowFrame
    {
    public:
        DeviceWindow (DeviceWindows& windows, const PluginWindowServices* given, ProjectContext& context, Song& s, DeviceID d)
            : DeviceWindowFrame (windows, given, s, d),
              content (context, d)
        {
            setName (getTitleOf (s, d));
            setContentNonOwned (&content, true);
            setResizable (true, false);
            setContentLimits (content.getMinimumWidth(), std::min (content.getHeight(), content.getMinimumHeight()), 8192, 8192);

            // A drum sampler's pads swap their sounds from the main window's browser.
            if (auto* drums = dynamic_cast<ui::DrumSamplerEditor*> (content.getEditor());
                drums != nullptr && services != nullptr && services->swap != nullptr)
                drums->onSwap = [swap = services->swap, d] (int pad) { swap (d, pad); };

            // It is Phazite's own: every shortcut works in it, and the computer keyboard, as in the main window, while the
            // app's keys are there (until the main window goes).
            if (auto* keys = getKeys())
                keys->watchAsOwnWindow (*this);
        }

        ~DeviceWindow() override
        {
            stopKeepingMoves();
            clearContentComponent();
        }

        bool hasEditor() const override { return content.hasEditor(); }

        bool keyPressed (const juce::KeyPress& key) override
        {
            auto* keys = getKeys();
            return (keys != nullptr && keys->keyPressedAfterListeners (*this, key)) || DeviceWindowFrame::keyPressed (key);
        }

        void activeWindowStatusChanged() override
        {
            DeviceWindowFrame::activeWindowStatusChanged();

            // Keys released in another window would never reach this one.
            if (auto* keys = getKeys(); keys != nullptr && ! isActiveWindow())
                keys->releaseKeys (*this);
        }

    private:
        ui::DeviceWindowContent content;

        // "EQ - Bass": the device and its channel (the track it is on, or whose container it is in), or the master; the device
        // alone on a track called by it.
        static juce::String getTitleOf (const Song& itsSong, DeviceID device)
        {
            const auto channel = getDeviceChannel (itsSong, device);
            const auto onTrack = channel.isValid() && ! isMaster (itsSong, channel);
            const auto name = getDeviceName (itsSong, device);
            const auto on = onTrack ? getTrackName (itsSong, channel) : juce::String (arrangementWords::names::master);
            return on == name ? name : juce::String (words::pluginWindow::title (name, on));
        }

        bool refresh (Song& shown) override // the device or its track renamed
        {
            if (const auto title = getTitleOf (shown, id); title != getName())
                setName (title);

            return true;
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeviceWindow)
    };

    void updateWindowsKeys()
    {
        auto& desktop = juce::Desktop::getInstance();

        for (int i = 0; i < desktop.getNumComponents(); ++i)
            if (auto* window = dynamic_cast<PluginWindow*> (desktop.getComponent (i)))
                window->updateKeys();
    }
} // namespace

//==============================================================================
DeviceWindows::DeviceWindows (ProjectContext& c, juce::Component* over, const PluginWindowServices* given)
    : context (c),
      openOver (over),
      services (given)
{
    context.addListener (this);
    setDeviceWindows (context, this);
}

DeviceWindows::~DeviceWindows()
{
    if (getDeviceWindows (context) == this)
        setDeviceWindows (context, nullptr);

    closeAll();
    context.removeListener (this);
}

void DeviceWindows::show (DeviceID id)
{
    if (auto* open = findWindow (id))
    {
        open->toFront (true);
        return;
    }

    auto* song = findSong (context);

    if (song == nullptr || ! holdsDevice (*song, id) || isFrozenDevice (*song, id))
        return;

    // Asked again while it opens: the wait given up (a helper alive that never makes the editor kept it for ever: the second
    // review of known bug 166), its editor dropped if it comes; the next ask asks again.
    if (opening.contains (id))
    {
        close (id);
        return;
    }

    // A plug-in's own editor, once the plug-in has loaded, if it still loads, and its helper has made the editor, which it
    // is asked for without waiting (known bug 166); or one of Phazite's own devices' out of the Devices view. Containers show
    // there only.
    if (opensWindow (*song, id))
    {
        opening[id] = {};
        lookAtOpening();
        return;
    }

    if (popsOut (*song, id))
        place (id, std::make_unique<DeviceWindow> (*this, services, context, *song, id));
}

void DeviceWindows::place (DeviceID id, std::unique_ptr<juce::DocumentWindow> made)
{
    auto* window = dynamic_cast<DeviceWindowFrame*> (made.get());
    auto* song = findSong (context);

    if (window == nullptr || song == nullptr || ! window->hasEditor())
        return; // a plug-in that makes no editor

    const auto kept = getWindowPlace (*song, id);
    window->place (openOver, kept.has_value() ? juce::Point<int> (kept->x, kept->y) : choosePosition (*window));
    window->setVisible (true);
    window->toFront (false);
    windows[id] = std::move (made);
}

bool DeviceWindows::isOpening (DeviceID id) const
{
    return opening.contains (id);
}

void DeviceWindows::lookAtOpening()
{
    ++openingLooks;

    // Each plug-in's window to open: dropped once its device has gone or is frozen, or once its plug-in didn't load or makes
    // no editor; its editor asked for once its plug-in has loaded; and the window shown once the editor has come.
    auto* song = findSong (context);
    auto* session = song != nullptr ? findSession (*song) : nullptr;

    for (auto it = opening.begin(); it != opening.end();)
    {
        const auto id = it->first;
        auto& waiting = it->second;

        if (song == nullptr || session == nullptr || ! holdsDevice (*song, id) || isFrozenDevice (*song, id))
        {
            it = opening.erase (it);
            continue;
        }

        // The instance asked for no longer the song's (an undo or a redo replaced it, or it was reloaded): its editor dropped
        // as it comes (the helper closes it), and the instance there is now asked once it has loaded (the review of known bug
        // 166: a window opened on the old one, whose turns went nowhere).
        auto& plugins = session->getPlugins();

        if (waiting.request != nullptr && (plugins.find (id) != waiting.instance || plugins.getGeneration (id) != waiting.generation))
            waiting = {};

        if (waiting.request == nullptr)
        {
            if (getPluginStatus (*song, id) == PluginInstances::Status::loading)
            {
                ++it;
                continue;
            }

            waiting.instance = plugins.find (id);
            waiting.generation = plugins.getGeneration (id);
            waiting.request =
                requestSandboxedEditor (waiting.instance, services != nullptr ? &services->keys : nullptr,
                                        [this, id] (std::unique_ptr<SandboxedEditor> made) { editorMade (id, std::move (made)); });

            if (waiting.request == nullptr)
            {
                it = opening.erase (it); // one that didn't load, crashed, or has no editor
                continue;
            }
        }

        ++it;
    }

    if (opening.empty())
        stopTimer();
    else if (! isTimerRunning())
        startTimer (lookMilliseconds);
}

void DeviceWindows::editorMade (DeviceID id, std::unique_ptr<SandboxedEditor> made)
{
    // Its request goes first (this is its call): what it made is the window's from now on, if its instance is still the
    // song's, as reloaded as often; else it is dropped, and the one there is now asked for its own.
    const auto found = opening.find (id);
    const auto generation = found != opening.end() ? found->second.generation : 0;
    const auto asked = found != opening.end() ? found->second.instance : nullptr;
    opening.erase (id);
    auto* song = findSong (context);
    auto* session = song != nullptr ? findSession (*song) : nullptr;

    if (session == nullptr || ! holdsDevice (*song, id))
        return;

    // Whatever came, editor or none, of an instance the song no longer has (an undo or a redo replaced it before the timer
    // looked, or its helper refused one it was closing): the instance there now is asked once it has loaded.
    if (session->getPlugins().find (id) != asked || session->getPlugins().getGeneration (id) != generation)
    {
        made = nullptr;
        opening[id] = {};
        lookAtOpening();
        return;
    }

    if (made == nullptr)
        return;

    place (id, std::make_unique<PluginWindow> (*this, services, context, *song, id, std::move (made), generation));
}

void DeviceWindows::timerCallback()
{
    lookAtOpening();
}

juce::Point<int> DeviceWindows::choosePosition (const juce::Component& window) const
{
    // Over the middle of the main window (or the window in front), each one opened then a little right and down of the
    // last, so that none hides another.
    const juce::Component* over = openOver != nullptr ? openOver : juce::TopLevelWindow::getActiveTopLevelWindow();
    auto centre = over != nullptr ? over->getScreenBounds().getCentre() : juce::Point<int>();

    if (over == nullptr)
        if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
            centre = display->userBounds.getCentre().toInt();

    const auto cascade = cascadeOffset * (int) windows.size();
    return centre - juce::Point<int> (window.getWidth() / 2, window.getHeight() / 2) + juce::Point<int> (cascade, cascade);
}

bool DeviceWindows::isOpen (DeviceID id) const
{
    return windows.contains (id);
}

void DeviceWindows::close (DeviceID id)
{
    opening.erase (id); // one still to open doesn't: the editor its helper makes is closed there

    const auto found = windows.find (id);

    if (found == windows.end())
        return;

    // Out of the list first: as it goes, it shows no more.
    auto window = std::move (found->second);
    windows.erase (found);
    window = nullptr;
}

void DeviceWindows::closeAll()
{
    opening.clear();
    stopTimer();

    while (! windows.empty())
        close (windows.begin()->first);
}

juce::DocumentWindow* DeviceWindows::findWindow (DeviceID id) const
{
    const auto found = windows.find (id);
    return found != windows.end() ? found->second.get() : nullptr;
}

bool DeviceWindows::isInPluginWindow (const juce::Component& component)
{
    return dynamic_cast<const PluginWindow*> (component.getTopLevelComponent()) != nullptr;
}

bool DeviceWindows::isInDeviceWindow (const juce::Component& component)
{
    return dynamic_cast<const DeviceWindow*> (component.getTopLevelComponent()) != nullptr;
}

std::unique_ptr<juce::MenuBarModel> createPluginMenu (ProjectContext& context, DeviceID id, juce::Component& window,
                                                      const PluginWindowServices* services)
{
    return std::make_unique<PluginMenu> (context, id, window, services);
}

//==============================================================================
struct PluginWindowHeader::Parts
{
    Parts (ProjectContext& c, DeviceID id, juce::MenuBarModel& model)
        : context (c),
          bar (&model)
    {
        if (hasSidechain (context, id))
            key = std::make_unique<ui::SidechainButton> (context, id);
    }

    ProjectContext& context;
    juce::MenuBarComponent bar;
    juce::Label keyLabel { {}, ui::getSidechainLabel() };
    std::unique_ptr<ui::SidechainButton> key; // a plug-in's with a sidechain
    int shownSongVersion = -1;
};

PluginWindowHeader::PluginWindowHeader (ProjectContext& context, DeviceID id, juce::MenuBarModel& model)
    : parts (std::make_unique<Parts> (context, id, model))
{
    setTitle (words::pluginWindow::headerTitle);
    parts->bar.getProperties().set (ui::LookAndFeel::onBarProperty, true); // on the header's background
    addAndMakeVisible (parts->bar);

    if (auto* key = parts->key.get())
    {
        parts->keyLabel.setFont (juce::FontOptions (ui::TextSize::small));
        parts->keyLabel.setJustificationType (juce::Justification::centredRight);
        parts->keyLabel.setAccessible (false); // the picker's title says it
        parts->keyLabel.setInterceptsMouseClicks (false, false);
        ui::setThemeColour (parts->keyLabel, juce::Label::textColourId, &ui::Palette::textMuted);
        addAndMakeVisible (parts->keyLabel);
        addAndMakeVisible (*key);
    }
}

PluginWindowHeader::~PluginWindowHeader() = default;

juce::Component* PluginWindowHeader::getKeyPicker() const noexcept
{
    return parts->key.get();
}

void PluginWindowHeader::refresh()
{
    if (parts->key != nullptr && parts->context.getSongVersion() != parts->shownSongVersion)
    {
        parts->shownSongVersion = parts->context.getSongVersion();
        parts->key->refresh();
    }
}

void PluginWindowHeader::paint (juce::Graphics& g)
{
    g.fillAll (ui::getPalette (*this).surfaceRaised); // as a plug-in window's menu bar is
}

void PluginWindowHeader::resized()
{
    // The menu at the left; the key at the right end, as wide as it has room for, beside half of the row.
    auto area = getLocalBounds();

    if (auto* key = parts->key.get())
    {
        const auto labelWidth = ui::getSidechainLabelWidth();
        auto right = area.removeFromRight (std::min (labelWidth + ui::Space::xs + keyPickerWidth, area.getWidth() / 2))
                         .withTrimmedRight (ui::Space::xs)
                         .reduced (0, 2);
        parts->keyLabel.setBounds (right.removeFromLeft (labelWidth));
        right.removeFromLeft (ui::Space::xs);
        key->setBounds (right);
    }

    parts->bar.setBounds (area);
}
} // namespace phazite
