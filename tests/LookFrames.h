// SPDX-License-Identifier: AGPL-3.0-or-later
// The window's frames in each look and mode (ui::Look, ui::ThemeMode), painted as the window paints them, for the
// benchmark of a frame by look (Benchmarks.cpp) and its gate (BenchmarkGates.cpp): the main window's content as the app
// builds it (AppScreen.h), in the app's look and feel set as every component's (as Main.cpp sets it), with the audio
// clips' waveforms and the example song House Groove open; each frame painted into one image of the window's size, by
// the platform's renderer (Direct2D on Windows, its device held as the window holds it; JUCE's software renderer on
// Linux), which says which drew them (getRenderer()).
//
// Two scenes. Scrolling: the song playing, the playlist scrolling continuously at 22 pixels a beat, each frame the song
// a frame on, the window given the display's frame (TestWindow::showFrame()) as the app's window is given it, so that
// what follows the display's frames moves as in the app (the playlist and its playhead, and the top bar's position and
// time on the transport's display), then what the window asked to repaint painted. Mixing: the Mix layout (the mixer
// over the Devices view, which shows the selected track's Synth, its editor's knobs), the song stopped, each frame the
// whole window at once, as a theme switch or a window brought back repaints it: plates, keys, lamps, knobs, faders,
// fields and the transport's display on screen.
#pragma once

#include "ui/theme/LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>
#include <memory>
#include <string>

namespace phazite
{
class PlaybackSession;
} // namespace phazite

namespace phazite::ui
{
class Playlist;
} // namespace phazite::ui

namespace phazite::test
{
struct AppScreen;

class LookFrames
{
public:
    enum class Scene
    {
        scrolling,
        mixing
    };

    LookFrames();
    ~LookFrames();

    // The scene, the window at this size, its frames painted into the platform's kind of image, and for the scrolling
    // scene the display's frames a second (how far the song moves in a frame); then the whole window painted, and
    // painted again once the waveforms of the audio clips it shows have every level they will have (waited for, not
    // timed), so that no frame measured draws them anew. The mixing scene's layout stays: show the scrolling scene
    // first.
    void show (Scene, int width, int height, double framesPerSecond = 60.0);

    // The look and mode as Settings sets them (MainWindow::applyTheme()): the look and feel's theme, the colours
    // components set from the palette set again and every component told (ui::refreshTheme()), with what that posts
    // delivered.
    void setTheme (ui::ThemeName);

    // A run of frames from its start: the scrolling song back where every run starts (bar 17), so that each look
    // scrolls over the same bars. Its first frame repaints what the jump moved: count it as warming up.
    void startRun();

    // A frame's times, in milliseconds: the window's paint; and with the image's Graphics made and ended, which on
    // Direct2D adds a device context made for the frame, the end of its drawing (EndDraw, where Direct2D draws what it
    // put off and hands it to the graphics card, or to the processor where it draws without one), as a window's frame
    // ends, and JUCE's copy of the image back to memory, which a window's frame doesn't do. The copy waits for the
    // graphics card at the end of every frame, so that no frame's drawing runs into the next one's paint: without it
    // (juce::Image::setBackupEnabled (false)) the gate's ratios spread two thirds further from run to run (five runs
    // each, 2026-12-13).
    struct Frame
    {
        double paint = 0.0;
        double withEnd = 0.0;
    };

    // A frame: its work (the scrolling song moved on a frame and the display's frame given, and what that posts), then
    // its paint.
    Frame paintFrame();

    // The window's paint by kind of component over a number of frames, in milliseconds a frame, by its class's name, as
    // JUCE times them (ComponentListener::componentPainted()): each kind's own paint (its paint() and
    // paintOverChildren(), where the look and feel draws for it); for one kept as a picture, the picture drawn ("<its
    // class> (picture)"); and what lies between the components' paints (betweenPaints): their clips set and taken back.
    // Direct2D draws later what it is asked to, and does the drawing it put off where it must (a clip taken back, text
    // drawn), so a kind's time and the time between paints can hold drawing asked for before them.
    std::map<std::string, double> paintByKind (int frames);
    static constexpr const char* betweenPaints = "(between the paints: clips set and taken back)";

    // What drew the frames painted so far: Direct2D on a graphics card; Direct2D on Microsoft's Basic Render Driver
    // (WARP, which draws on the processor), where the machine has no graphics card, as CI's runners haven't; or JUCE's
    // software renderer (juce::LowLevelGraphicsSoftwareRenderer), which Linux's images are drawn by, and which JUCE
    // falls back to on Windows where Direct2D can't draw: one frame drawn by it makes it this.
    enum class Renderer
    {
        direct2DOnGraphicsCard,
        direct2DOnWarp,
        software
    };

    Renderer getRenderer() const;
    juce::String describeRenderer() const; // the same in words, with the graphics adapter's name on Windows

private:
    class Waveforms;

    ui::LookAndFeel lookAndFeel;
    std::unique_ptr<Waveforms> waveforms; // as the main window has them, which the window's views outlive

    // A native image held throughout, as the window holds Direct2D's device while it is open.
    juce::Image keepsDevice;
    std::unique_ptr<AppScreen> screen;
    ui::Playlist* playlist = nullptr;
    PlaybackSession* session = nullptr; // the scrolling song's, while it plays
    juce::Image image;
    Scene scene = Scene::scrolling;
    bool mixed = false;
    bool drawnBySoftware = false; // a frame drawn by JUCE's software renderer
    double framesPerSecond = 60.0, beat = 0.0, seconds = 0.0;

    juce::RectangleList<int> moveOn(); // a frame's work; what it asked to repaint
    Frame paint (const juce::RectangleList<int>&);
};
} // namespace phazite::test
