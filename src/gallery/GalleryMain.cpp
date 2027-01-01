// SPDX-License-Identifier: AGPL-3.0-or-later
// PhaziteGallery: the design tokens, the base controls and the window's pieces Phazite's UI is made of, on pages, in each
// theme and at each scale, for a designer who edits resources/design (docs/designer-guide.md). Built with Phazite, never
// installed. It reads the theme files from the repository it was built from (PHAZITE_DESIGN_TOKENS_SOURCE), or another
// folder (File > Open Tokens Folder), as they are saved.

#include "Gallery.h"

#include "services/JuceMainThread.h"
#include "ui/components/WindowFrame.h"
#include "ui/theme/LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <memory>

namespace phazite::gallery
{
namespace
{
    // `PhaziteGallery --smoke-test`: every page in every theme laid out and painted once, off screen, and the theme files
    // of the repository read; then it quits, its exit code saying how that went: 0 if well, 1 if a page couldn't be
    // painted, a theme file has a mistake or a JUCE assertion fired (in a Debug build), and 77 where there is no display
    // (Linux without X11 or Wayland), which ctest counts as skipped. ctest runs it (PhaziteGalleryStarts).
    constexpr const char* smokeTestSwitch = "--smoke-test";
    constexpr int smokeTestSkipped = 77;

    bool isSmokeTest (const juce::String& commandLine)
    {
        for (const auto& token : juce::StringArray::fromTokens (commandLine, true))
            if (token.trim().unquoted() == smokeTestSwitch)
                return true;

        return false;
    }

    bool hasDisplay()
    {
#if JUCE_LINUX || JUCE_BSD
        const auto* x11 = std::getenv ("DISPLAY");
        const auto* wayland = std::getenv ("WAYLAND_DISPLAY");
        return (x11 != nullptr && *x11 != 0) || (wayland != nullptr && *wayland != 0);
#else
        return true;
#endif
    }

    // The smoke test's log: every line to stderr, and the JUCE assertions counted (JUCE_LOG_ASSERTIONS, Debug builds).
    class SmokeTestLog final : public juce::Logger
    {
    public:
        int getAssertions() const noexcept { return assertions.load(); }

        void logMessage (const juce::String& message) override
        {
            if (message.startsWith ("JUCE Assertion failure"))
                ++assertions;

            const juce::ScopedLock held (lock);
            std::cerr << message << std::endl;
        }

    private:
        std::atomic<int> assertions { 0 };
        juce::CriticalSection lock;
    };

    // The repository's design tokens, which the build made Phazite's from.
    juce::File getSourceTokensFolder()
    {
        return juce::File (PHAZITE_DESIGN_TOKENS_SOURCE);
    }

    class GalleryWindow final : public ui::FramedWindow<juce::DocumentWindow>
    {
    public:
        explicit GalleryWindow (Gallery& gallery)
            : FramedWindow ("Phazite Gallery", ui::getPalette (gallery).surface, juce::DocumentWindow::allButtons)
        {
            setContentNonOwned (&gallery, false);
            setResizable (true, false);
            centreWithSize (ui::Shell::leftPanelWidth * 5, ui::Shell::leftPanelWidth * 3);
            setVisible (true);
        }

        void closeButtonPressed() override { juce::JUCEApplicationBase::quit(); }
    };
} // namespace

class Application final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Phazite Gallery"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise (const juce::String& commandLine) override
    {
        useJuceMainThread();
        const auto smoke = isSmokeTest (commandLine);

        if (smoke && ! hasDisplay())
        {
            std::cerr << "The gallery's smoke test is skipped: there is no display." << std::endl;
            setApplicationReturnValue (smokeTestSkipped);
            quit();
            return;
        }

        if (smoke)
        {
            smokeTestLog = std::make_unique<SmokeTestLog>();
            juce::Logger::setCurrentLogger (smokeTestLog.get());
        }

        // Inter from the repository: the gallery runs from its build folder, where nothing is copied next to it.
        look = std::make_unique<ui::LookAndFeel> (getSourceTokensFolder().getSiblingFile ("fonts").getChildFile ("Inter"));
        juce::LookAndFeel::setDefaultLookAndFeel (look.get());
        gallery = std::make_unique<Gallery> (*look, getSourceTokensFolder());

        if (smoke)
        {
            gallery->setSize (ui::Shell::leftPanelWidth * 5, ui::Shell::leftPanelWidth * 3);
            const auto painted = gallery->paintEveryPage();

            for (const auto& mistake : gallery->getMistakes())
                std::cerr << "The gallery's smoke test: " << mistake << std::endl;

            for (const auto& button : gallery->getButtonsWithoutIntent())
                std::cerr << "The gallery's smoke test: a button declares no intent (ui::setButtonIntent()): " << button << std::endl;

            std::cerr << "The gallery's smoke test: " << (painted ? "every page painted in every theme." : "failed.") << std::endl;
            setApplicationReturnValue (painted ? 0 : 1);
            quit();
            return;
        }

        window = std::make_unique<GalleryWindow> (*gallery);
    }

    void shutdown() override
    {
        window = nullptr;
        gallery = nullptr;
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        look = nullptr;

        if (smokeTestLog != nullptr)
        {
            if (const auto assertions = smokeTestLog->getAssertions(); assertions > 0)
            {
                std::cerr << "The gallery's smoke test failed: " << assertions << " JUCE assertion(s) fired." << std::endl;
                setApplicationReturnValue (1);
            }

            juce::Logger::setCurrentLogger (nullptr);
            smokeTestLog = nullptr;
        }
    }

    void systemRequestedQuit() override { quit(); }

private:
    std::unique_ptr<SmokeTestLog> smokeTestLog;
    std::unique_ptr<ui::LookAndFeel> look;
    std::unique_ptr<Gallery> gallery;
    std::unique_ptr<GalleryWindow> window;
};
} // namespace phazite::gallery

START_JUCE_APPLICATION (phazite::gallery::Application)
