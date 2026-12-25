// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LookFrames.h"

#include "AppScreen.h"
#include "model/base/Beats.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Playhead.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/transport/internal/Playback.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/MixerView.h"
#include "ui/playlist/ClipWaveform.h"
#include "ui/playlist/Playlist.h"

#include <chrono>
#include <functional>
#include <typeinfo>
#include <utility>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif

 // Windows' own headers, whose warnings aren't Phazite's.
 #pragma warning(push, 0)
 #include <windows.h>

 #include <dxgi1_2.h>
 #pragma warning(pop)

 #pragma comment(lib, "dxgi.lib")
#endif

namespace phazite::test
{
namespace
{
    constexpr double startBeat = 64.0;     // bar 17 in 4/4
    constexpr double tempo = 124.0;        // House Groove's
    constexpr double pixelsPerBeat = 22.0; // as the owner played a song: about 0.75 of a pixel a frame at 60 Hz

    double millisecondsOf (const std::function<void()>& work)
    {
        const auto start = std::chrono::steady_clock::now();
        work();
        return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count();
    }

#if JUCE_WINDOWS
    struct Adapter
    {
        juce::String name { "no graphics adapter" };
        bool onProcessor = false; // Microsoft's Basic Render Driver: WARP, which draws on the processor
    };

    // The graphics adapter Direct2D draws with: JUCE's default, the first DXGI lists (juce_DirectX_windows.cpp,
    // DxgiAdapters::getDefaultAdapter()).
    Adapter findDefaultAdapter()
    {
        Adapter found;
        IDXGIFactory1* factory = nullptr;

        if (FAILED (CreateDXGIFactory1 (__uuidof (IDXGIFactory1), reinterpret_cast<void**> (&factory))) || factory == nullptr)
            return found;

        IDXGIAdapter1* adapter = nullptr;

        if (SUCCEEDED (factory->EnumAdapters1 (0, &adapter)) && adapter != nullptr)
        {
            DXGI_ADAPTER_DESC1 description {};

            if (SUCCEEDED (adapter->GetDesc1 (&description)))
            {
                found.name = juce::String (description.Description).trim();
                found.onProcessor = (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0
                                    || (description.VendorId == 0x1414 && description.DeviceId == 0x8c);
            }

            adapter->Release();
        }

        factory->Release();
        return found;
    }
#endif
} // namespace

// The main window's waveforms (ui::ClipWaveforms), each counted from its first paint over the part being painted, where
// it opens its file, until it is first told that its levels came (its loaded()): which, with no file's reader alive
// (each let go as it paints once every level of its file is in), says that the waveforms shown have every level they
// will have. One that never paints (in a view that doesn't show) never opens its file, and isn't waited for.
class LookFrames::Waveforms final : public ui::ClipWaveformMaker
{
public:
    std::unique_ptr<ui::ClipWaveform> makeWaveform (ProjectContext& context, ClipID clip, std::function<void()> loaded) override
    {
        auto counted = std::make_unique<Counted> (waiting);
        auto* made = counted.get();
        counted->waveform = inner.makeWaveform (context, clip,
                                                [made, tellView = std::move (loaded)]
                                                {
                                                    made->levelsCame();

                                                    if (tellView != nullptr)
                                                        tellView();
                                                });

        if (counted->waveform == nullptr)
            return {};

        return counted;
    }

    // Whether every waveform painted has been told its levels came, and every file's reader is let go.
    bool areIn() const { return *waiting == 0 && inner.countFiles().readersAlive == 0; }

private:
    class Counted final : public ui::ClipWaveform
    {
    public:
        explicit Counted (std::shared_ptr<int> counts)
            : waitingFor (std::move (counts))
        {
        }

        ~Counted() override
        {
            waveform = nullptr; // which tells nothing as it goes
            levelsCame();
        }

        void levelsCame()
        {
            if (! std::exchange (came, true) && painted)
                --*waitingFor;
        }

        void paint (juce::Graphics& g, juce::Rectangle<int> area, int width) override
        {
            paintedOver (g, area);
            waveform->paint (g, area, width);
        }

        void paintSpan (juce::Graphics& g, juce::Rectangle<int> area, BeatRange span) override
        {
            paintedOver (g, area);
            waveform->paintSpan (g, area, span);
        }

        void forgetDrawing() override { waveform->forgetDrawing(); }
        bool readClip() override { return waveform->readClip(); }

        std::unique_ptr<ui::ClipWaveform> waveform;

    private:
        const std::shared_ptr<int> waitingFor;
        bool painted = false, came = false;

        // As the waveform paints only over the part being painted (ClipWaveform.cpp).
        void paintedOver (const juce::Graphics& g, juce::Rectangle<int> area)
        {
            if (area.intersects (g.getClipBounds()) && ! std::exchange (painted, true) && ! came)
                ++*waitingFor;
        }
    };

    ui::ClipWaveforms inner;
    const std::shared_ptr<int> waiting = std::make_shared<int> (0); // waveforms painted not yet told their levels came
};

LookFrames::LookFrames()
    : waveforms (std::make_unique<Waveforms>()),
      keepsDevice (juce::Image::ARGB, 1, 1, true)
{
    // Painted once, so that Direct2D's device is made now, not in the first frame measured.
    {
        juce::Graphics g (keepsDevice);
    }

    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    screen = std::make_unique<AppScreen> (waveforms.get());
    screen->session.openAtStartup();

    // An automation lane, an audio loop, a Synth selected.
    REQUIRE (screen->registry.invoke ("help.example.houseGroove"));

    // The library's walk of the sounds, which starts with the window, done: no thread of its own beside the frames.
    REQUIRE (runTimersUntil ([this] { return ! screen->services.library.isIndexing(); }));
    playlist = findAll<ui::Playlist> (screen->shell).getFirst();
    REQUIRE (playlist != nullptr);
    seconds = juce::Time::getMillisecondCounterHiRes() / 1000.0;
}

LookFrames::~LookFrames()
{
    if (auto* song = findSong (screen->session.getContext()); song != nullptr && isSongPlaying (*song))
        playOrStop (*song);

    screen = nullptr;
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

void LookFrames::show (Scene newScene, int width, int height, double newFramesPerSecond)
{
    auto* song = findSong (screen->session.getContext());
    REQUIRE (song != nullptr);
    REQUIRE_MESSAGE (! (mixed && newScene == Scene::scrolling), "the mixing scene's layout stays: show the scrolling scene first");
    scene = newScene;
    framesPerSecond = newFramesPerSecond;
    screen->window.setSize (width, height);
    dispatchPendingMessages();
    image = juce::Image (juce::Image::ARGB, width, height, true, juce::NativeImageType());

    if (scene == Scene::scrolling)
    {
        auto* lanes = findComponentWithTitle (*playlist, "Tracks");
        REQUIRE (lanes != nullptr);
        playlist->setScrollingContinuously (true);
        playlist->zoomTo ({ BeatPosition(), BeatPosition::fromBeats (lanes->getParentComponent()->getWidth() / pixelsPerBeat) });

        if (! isSongPlaying (*song))
            playOrStop (*song);

        REQUIRE (isSongPlaying (*song));
        session = findPlayingSession (*song);
        REQUIRE (session != nullptr);
    }
    else
    {
        if (isSongPlaying (*song))
            playOrStop (*song);

        session = nullptr;
        mixed = true;
        REQUIRE (screen->registry.invoke ("view.layoutMix"));
        dispatchPendingMessages();

        const auto showing = [] (auto* found) { return found != nullptr && found->isShowing(); };
        REQUIRE (showing (findAll<ui::MixerView> (screen->shell).getFirst()));
        auto* devices = findAll<ui::DevicesView> (screen->shell).getFirst();
        REQUIRE (showing (devices));
        REQUIRE (devices->getShownBody() != nullptr); // the lead's Synth, which House Groove selects as it opens
    }

    // The whole window, which makes the clips' pictures and their waveforms, painted until the waveforms have every
    // level they will have (each opens its file as it first paints, and lets go of its reader as it paints once every
    // level is in); and once more after what their last levels posted.
    startRun();
    const juce::RectangleList<int> everything (screen->window.getLocalBounds());
    REQUIRE_MESSAGE (dispatchMessagesUntil (
                         [this, &everything]
                         {
                             paint (everything);
                             return waveforms->areIn();
                         }),
                     "the audio clips' waveforms never had their levels");
    dispatchPendingMessages();
    paint (everything);
    dispatchPendingMessages();
    paint (everything);
    screen->window.takeRepaintedArea();
}

void LookFrames::setTheme (ui::ThemeName theme)
{
    lookAndFeel.setTheme (theme);
    ui::refreshTheme (screen->window);
    dispatchPendingMessages();
}

void LookFrames::startRun()
{
    beat = startBeat;

    if (session != nullptr)
        session->locate (BeatPosition::fromBeats (beat));
}

juce::RectangleList<int> LookFrames::moveOn()
{
    if (scene == Scene::mixing)
    {
        dispatchPendingMessages();
        screen->window.takeRepaintedArea();
        return juce::RectangleList<int> (screen->window.getLocalBounds());
    }

    // Where the song is at this frame: the tests' engine plays no blocks, so the song waits where it is put.
    beat += tempo / 60.0 / framesPerSecond;
    seconds += 1.0 / framesPerSecond;
    session->locate (BeatPosition::fromBeats (beat));
    screen->window.showFrame (seconds);
    dispatchPendingMessages();
    return screen->window.takeRepaintedArea();
}

LookFrames::Frame LookFrames::paint (const juce::RectangleList<int>& area)
{
    Frame frame;
    frame.withEnd = millisecondsOf (
        [&]
        {
            juce::Graphics g (image);

            if (dynamic_cast<juce::LowLevelGraphicsSoftwareRenderer*> (&g.getInternalContext()) != nullptr)
                drawnBySoftware = true;

            if (g.reduceClipRegion (area))
                frame.paint = millisecondsOf ([&] { screen->window.paintEntireComponent (g, false); });
        });
    return frame;
}

LookFrames::Frame LookFrames::paintFrame()
{
    return paint (moveOn());
}

std::map<std::string, double> LookFrames::paintByKind (int frames)
{
    struct Times final : juce::ComponentListener
    {
        void componentPainted (juce::Component& component, const juce::ComponentPaintDiagnostics& d) override
        {
            auto& times = byComponent[&component];
            times.total += d.totalPaintDuration.get<juce::Milliseconds>();

            if (d.readFromCache && ! d.wroteToCache)
                times.picture = true;
            else
                times.own += d.paintDuration.get<juce::Milliseconds>() + d.paintOverChildrenDuration.get<juce::Milliseconds>();
        }

        struct Spent
        {
            double total = 0.0, own = 0.0;
            bool picture = false;
        };

        std::map<juce::Component*, Spent> byComponent;
    };

    std::map<std::string, double> byKind;

    for (int f = 0; f < frames; ++f)
    {
        Times times;
        const auto area = moveOn();

        // After the frame's work, which makes and deletes clips.
        const auto all = findAll<juce::Component> (screen->window);

        for (auto* component : all)
            component->addComponentListener (&times);

        paint (area);

        for (auto* component : all)
            component->removeComponentListener (&times);

        for (const auto& [component, spent] : times.byComponent)
        {
            const std::string kind = typeid (*component).name();

            if (spent.picture)
            {
                byKind[kind + " (picture)"] += spent.total;
                continue;
            }

            byKind[kind] += spent.own;
            auto between = spent.total - spent.own;

            for (auto* child : component->getChildren())
                if (const auto found = times.byComponent.find (child); found != times.byComponent.end())
                    between -= found->second.total;

            byKind[betweenPaints] += between;
        }
    }

    for (auto& [kind, milliseconds] : byKind)
        milliseconds /= frames;

    return byKind;
}

LookFrames::Renderer LookFrames::getRenderer() const
{
#if JUCE_WINDOWS
    if (! drawnBySoftware)
        return findDefaultAdapter().onProcessor ? Renderer::direct2DOnWarp : Renderer::direct2DOnGraphicsCard;
#endif

    return Renderer::software;
}

juce::String LookFrames::describeRenderer() const
{
#if JUCE_WINDOWS
    if (! drawnBySoftware)
    {
        const auto adapter = findDefaultAdapter();
        return "Direct2D on " + adapter.name + (adapter.onProcessor ? " (WARP, on the processor)" : "");
    }
#endif

    return "JUCE's software renderer";
}
} // namespace phazite::test
