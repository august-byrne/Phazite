// SPDX-License-Identifier: AGPL-3.0-or-later
// The EQ's editor (roadmap steps 1.6 and S6.4, devices/eq/Equalizer.h), on the editors' frame (DeviceEditorBase.h): one view,
// a part without a title. Along the part's top, the band tabs, one a band, each its number and its Type's picture in its
// colour, faint while the band is off, lit while its controls show; under them its curve over an analyzer of what it plays
// (and, fainter, what comes in; DeviceGraph.h's SpectrumTrace, which shows short sounds too), with a dot for each band to drag
// (frequency and gain, as one undo step, from where it was taken, a fifth as far with Shift, Escape taking it back; the wheel
// over a dot changes its Q; a double-click puts back its frequency, gain and Q; a right-click shows those parameters' menus,
// then its shape, placement and on or off: every graph's grammar, graph::HandleDrag), which the pointer over it shows can be
// grabbed, with their values in the graph's corner, every dot inside the graph. At the right of the tabs and the graph, as
// tall as they are, its corner: the Output, the Phase as two buttons, Min and Lin, and under them the latency Linear plays
// at. Under both, across the whole width, the selected band's row: its switch, named after it, its Type, its Placement, its
// Frequency, its Gain (still for a notch) or for a cut in that cell its Slope, a stepped knob, its Q, and its Dynamic switch,
// with the Dynamic's Amount and Threshold while that is on. The row is one where the width takes it, else two, the Dynamic's
// knobs in a row of their own where theirs hasn't room, the graph giving up the height. A band that isn't on Stereo has its
// placement's letter in its dot, and while any band is on Mid or Side the curve is two, the middle's and the side's (and the
// left's and the right's while any is on Left or Right). A dynamic band's dot has a line to where its gain goes at its whole
// Dynamic, with a handle there that drags the Dynamic, and a mark on it where its gain is now; the curves are drawn with the
// gains as they play now, and with what came in mixed back in at the Mix: under 100 % a cut is filled in, as it is heard.
// Its mix is its row's in the Devices view.
#pragma once

#include "DeviceEditorBase.h"
#include "DeviceGraph.h"
#include "ParameterControls.h"
#include "devices/eq/Equalizer.h"
#include "model/devices/DeviceHandle.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class EqEditor : public DeviceEditorBase,
                 private DisplayTicker::Display
{
public:
    explicit EqEditor (const DeviceHandle&);
    ~EqEditor() override;

    // The band whose controls show: the one clicked last.
    int getSelectedBand() const noexcept { return selectedBand; }
    void selectBand (int band);
    void lookAndFeelChanged() override; // the band's row in its colour in the new theme

    juce::Component& getGraph();
    std::vector<graph::PlacedText> getGraphLabels() const; // its grid's numbers, each in the box it is drawn in

    // A band's tab, in one row over the graph: its number and its Type's picture, in its colour, which shows its controls; and
    // whether it shows the band on (faint while it is off).
    juce::Button& getBandTab (int band) const;

    // The selected band's key, at its title at the head of its row: lit, the band is in the sound (its On); its row's
    // controls faint while it is off.
    juce::Button& getBandSwitch() const;
    bool isBandTabOn (int band) const;

    // A band type's picture: its response as the graph draws it (Eq::getBandShape(), on the graph's scale of frequencies), the
    // band alone in the middle of the range at its other defaults, a bell or a shelf raised (15 dB of the picture's 18 dB above
    // and below the box's middle) or, down, turned over, a cut's and a notch's fall reaching the bottom; worked out once a type.
    // The Type's list and buttons draw each type raised; a band's tab draws its band's, turned over while its gain is below
    // 0 dB, so that the tab shows which way the band moves the sound.
    static juce::Path makeBandPicture (int type, bool down, juce::Rectangle<float> box);

    // Where a band's dot is, in the graph's coordinates; and, for a dynamic band, where the handle that drags its Dynamic is
    // (none for a band that isn't dynamic).
    juce::Point<float> getDotPosition (int band) const;
    std::optional<juce::Point<float>> getDynamicHandlePosition (int band) const;

    // What a dot's right-click menu offers a bell or a shelf that isn't dynamic: its Dynamic at -6 dB, as one undo step, which
    // gives it a handle to drag.
    void makeDynamic (int band);

    // What a band's dot says: its number, and its placement's letter (M, S, L or R) when it isn't on Stereo.
    juce::String getDotText (int band) const;

    // The ways through the EQ whose curves the graph draws (devices::Equalizer::getMagnitude()): Stereo alone while every band
    // is on it; else the middle and the side while any is on Mid or Side, and the left and the right while any is on Left or
    // Right.
    std::vector<devices::Equalizer::Placement> getCurvesShown() const;

    // The gain a band plays now, as the curves are drawn with it: its Gain, moved by its Dynamic as the EQ plays it.
    float getShownGain (int band) const;

    // Brings the curve, the controls and the analyzer up to date; the ticker does it 30 times a second.
    void refresh();

    // How many times the graph has worked its curves out: once for each change of what they show, not at each repaint.
    int getCurvesWorkedOut() const noexcept;

    // A way's curve at a frequency, in decibels, as the graph draws it: what is heard, the Mix among it
    // (devices::Equalizer::getHeardMagnitude()).
    float getCurveDecibels (devices::Equalizer::Placement way, double frequency) const;

    // The colour of a way's curve; and of the spectrum of what the EQ plays on that way, which the graph draws for each way
    // whose curve it draws (the middle's and the side's, the left's and the right's, each in its curve's colour, or with every
    // band on Stereo one trace, the louder of the two sides, in the device's colour), and its level at a frequency, tilted, in
    // decibels (graph::SpectrumTrace).
    juce::Colour getCurveColour (devices::Equalizer::Placement way) const;
    juce::Colour getSpectrumColour (devices::Equalizer::Placement way) const;
    float getSpectrumLevel (devices::Equalizer::Placement way, double frequency) const;

    // What shows under the Phase: the latency the EQ reports while it plays Linear, in milliseconds ("85 ms"); nothing in
    // Minimum.
    juce::String getLatencyText() const;

    // The selected band's Dynamic switch, titled with its Dynamic's name, lit while its Dynamic isn't 0: a click makes it
    // dynamic (makeDynamic()) or puts its Dynamic back to 0, as one undo step, and a right-click shows its Dynamic's menu
    // (Automate, Modulate), changing nothing; faint and still for a shape without a gain, as a grid's control that does nothing
    // is (ParameterEntry::doingSomethingWhile()), its menu still opening; and whether it is still now. And how its row lies now: in one row, and
    // whether the Dynamic's knobs show, in a row of their own.
    juce::Button& getDynamicSwitch() const;
    bool isDynamicSwitchStill() const;
    bool isBandRowOne() const;
    bool showsDynamicKnobs() const;
    bool hasDynamicRowOfItsOwn() const;

private:
    class Graph;
    class BandTab;
    class BandTitle;
    class Panel;
    class Corner;
    class DynamicSwitch;

    std::vector<ParameterHandle> parameters; // every parameter, in the EQ's order, for the curve
    std::vector<float> values;
    std::vector<float> playing; // the same, each dynamic band's gain as it plays now: what the curves show
    int selectedBand = 2;

    std::unique_ptr<Graph> graph;
    juce::OwnedArray<BandTab> bandTabs;
    juce::Component* bandRow = nullptr;    // the selected band's controls, under its key's part switch
    juce::Button* bandSwitch = nullptr;    // its key, at its title
    BandTitle* bandTitle = nullptr;        // its key and name, at the head of its row
    bool titleShowsOn = true;              // whether the title last drew the band on
    ParameterControls* choices = nullptr;  // the band's shape and placement
    ParameterControls* knobs = nullptr;    // its frequency, gain and Q
    ParameterControls* dynamics = nullptr; // its Dynamic's amount and threshold
    std::unique_ptr<DynamicSwitch> dynamicSwitch;
    ParameterHandle dynamicParameter;                 // the selected band's Dynamic, whose menu the switch shows
    std::unique_ptr<ParameterMenuClicks> dynamicMenu; // over the switch
    Panel* panel = nullptr;
    Corner* corner = nullptr;

    graph::SpectrumTrace input, output; // what comes in, and what it plays
    DrawnNumbers drawnGraph;            // what its graph shows

    void tick() override { refresh(); }
    void shownAgain() override;   // the spectra of the sound now, not of what played while nobody looked
    double getSampleRate() const; // the EQ's, for its curve near the top of the range
    std::vector<devices::DeviceParameter> getBandParameters (std::initializer_list<int> fields) const;
};
} // namespace phazite::ui
