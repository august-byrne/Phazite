// SPDX-License-Identifier: AGPL-3.0-or-later
// The multiband's editor (devices/dynamics/Multiband.h), on the shared frame (DeviceEditorBase), its bands compared at a
// glance in Main as rows of a table, as Ableton's Multiband Dynamics shows them, and one band opened whole in More
// (docs/design/devices/multiband.md, "Its editor").
//
// - The header: the low cut and the two crossovers as value strips (Low Cut, Low/Mid, Mid/High), the values the picture's
//   edges drag, on every view.
// - Main: the bands across the spectrum, each as high as its level (its Output), in its colour, how far its compressor turns
//   it down drawn hanging from its level (up from it where it turns it up), the spectrum of what the multiband plays over
//   them, the crossovers' slopes (12 or 24 dB) in its top corners: drag a crossover or the low cut's edge left or right, a
//   band up or down for its level; click a band to select it. Under it the table: a row for each of the low, mid and high
//   bands, its name (a click opens it in More), its Solo, its Mode as a list, and its Input, Attack, Release and Output as
//   value strips, in the order the sound goes, each column named once above them; then the Master's row, its Input,
//   Ceiling and Output, and Band Mix, each strip with its name on it. Narrower than its columns (a third of the dock), the
//   table shows a band at a time under the band tabs, each strip named.
// - More: the band opened, picked by the tabs in its title's row (Low, Mid, High, Master): its Mode as three buttons (On, No
//   Compression, Bypass; a list where they don't fit) and its Sidechain over the rest of its controls in the order
//   the sound goes, what Main's table shows of it there alone (the master's Attack and Release, and the three bands'
//   Look-Ahead; Drive beside the Ceiling it drives into); the Sidechain part (the key's picker, its cuts, Listen and the
//   master's Hears Mid, its compressor's other key); the band's curve, as Maximus's envelope editor draws and
//   edits it (DynamicsCurve.h, the compressor's too), lit up to the level its compressor hears, over its tools; and Monitor,
//   the band's last seconds.
//
// Everything under the pointer that a drag moves says so: the pointer shows which way it moves, it lights up, and its
// tooltip, which the hint bar shows, says what it does (the owner, 2026-11-10). Which band is open, Monitor's traces and
// speed, Freeze, Snap and Listen are the editor's for the session, not the project's.
#pragma once

#include "DeviceEditorBase.h"
#include "DynamicsCurve.h"
#include "model/base/IDs.h"
#include "model/mixer/SidechainChoice.h"

#include <array>
#include <optional>
#include <vector>

namespace phazite
{
class ProjectContext;
}

namespace phazite::ui
{
class SidechainButton;

class MultibandEditor : public DeviceEditorBase,
                        private DisplayTicker::Display
{
public:
    // With the open project's context and the device's ID, its Sidechain part has the key's picker (SidechainMenus.h);
    // without them, it hasn't.
    explicit MultibandEditor (const DeviceHandle&, ProjectContext* = nullptr, DeviceID = {});
    ~MultibandEditor() override;

    // The band open in More (Multiband::Band), as its tab picks it, or a click on it in the bands' picture; and a band opened
    // by its name in Main's table: picked, and More shown where it doesn't show beside Main, with where the click's press was
    // if a mouse or a touch made it (DeviceEditorBase::showViewOnClick()).
    int getSelectedBand() const noexcept { return selectedBand; }
    void selectBand (int band);
    void openBand (int band, std::optional<ClickPress> press = std::nullopt);

    // A band's tab in More's title row, its name at the head of its row in Main's table, and its tab over the table where
    // that shows a band at a time (a third of the dock).
    juce::Button& getBandButton (int band);
    juce::Button& getBandRowButton (int band);

    // A band's key, left of its name in Main's table (the master has none): a click mutes the band, a right-click solos it,
    // as a chain's key does (ParameterMuteSolo).
    juce::Button& getBandKey (int band);
    juce::Button& getTableTab (int band);

    // The selected band's curve.
    DynamicsCurve& getCurve() const noexcept;

    // The bands' picture; and where it draws a frequency and a band's level, in its own coordinates; and how far it shows a
    // band turned down (positive) or up (negative) now, in decibels.
    juce::Component& getBandsGraph() const noexcept;
    float getBandsX (double frequency) const;
    float getBandsY (float decibels) const;
    float getShownReduction (int band) const noexcept;

    // Monitor, and whether it shows. And the track it names while the selected band hears the key through it.
    juce::Component& getMonitor() const noexcept;
    bool isMonitorShowing() const;
    juce::String getMonitorKeyName() const;

    // The loudest that Monitor shows of what came into the selected band, over every column it has taken, in decibels (-120
    // for silence): each column the most its meters reached since the one before, drawn across that time.
    float getMonitorLoudest() const;

    // The Sidechain part, and whether it shows. Its key's picker (nullptr without a context) and Listen.
    juce::Component& getSidechainPart() const noexcept;
    bool isSidechainShowing() const;
    SidechainButton* getSidechainButton() const noexcept;
    juce::Button& getListenButton();

    // Takes the meters into Monitor and the picture's reductions, the spectrum into the bands' picture, shows the key's
    // track, keeps the key playing while Listen is on and shows, and repaints what moved; the ticker does it.
    void refresh();

    // The menu of the traces Monitor shows, each ticked while it shows; an item switches it.
    juce::PopupMenu getTracesMenu();

private:
    class Analysis;
    class MonitorPart;
    class BandsGraph;
    class BandsTable;
    class BandTabs;
    class BandDetail;
    class CurvePart;
    class SidechainPart;

    int selectedBand = 3;                    // the master at first, as Maximus opens on it
    std::vector<ParameterHandle> parameters; // every parameter, in the multiband's order, for the curves and the bands
    std::vector<float> values;
    std::array<float, 4> shownHeard { -120.0f, -120.0f, -120.0f, -120.0f }; // what each band's compressor hears, in decibels
    std::array<float, 4> shownReduction {}, shownBoost {};                  // how far each turns down and up, falling back
    DrawnNumbers drawnValues;
    SidechainChoice shownSource; // the track the key comes from, as shown

    CurvePart* curvePart = nullptr;
    Analysis* analysis = nullptr;
    BandsGraph* bandsGraph = nullptr;
    BandsTable* table = nullptr;
    BandTabs* bandTabs = nullptr;
    BandDetail* detail = nullptr;
    SidechainPart* sidechain = nullptr;

    juce::String describeListeners() const; // which bands hear the key
    void tick() override { refresh(); }
    void shownAgain() override; // its meters and spectrum drained, Monitor and the spectrum afresh
};
} // namespace phazite::ui
