// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SweepPicture.h"
#include "DeviceTint.h"
#include "ParameterControls.h"
#include "WavePicture.h"
#include "devices/core/Values.h"
#include "devices/dsp/SyncedLfo.h"
#include "devices/motion/Motion.h"
#include "model/base/Utf8.h"
#include "player/devices/PlayedDevice.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>

#include <algorithm>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;

namespace
{
    using devices::Motion;
    using Lfo = devices::dsp::SyncedLfo;

    constexpr float lfoDotRadius = 4.0f;
    constexpr float gainStep = 12.0f; // the response's grid's lines and numbers, every so many decibels

    // Each of the LFO's shapes: its name and how it sweeps.
    std::vector<juce::String> describeShapes()
    {
        const auto& names = Motion::info.parameters[Motion::shape].choices;
        jassert (names.size() == 2); // sine, triangle
        return { words::motionEditor::shapes::sine (phazite::toString (names[0])),
                 words::motionEditor::shapes::triangle (phazite::toString (names[1])) };
    }
} // namespace

SweepPicture::SweepPicture (const DeviceHandle& d, juce::Range<float> responseLevels, int strip)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      device (d),
      parameters (getAllParameters (d, Motion::info)),
      values (getDefaultValues (Motion::info)),
      levelRange (responseLevels),
      stripHeight (strip),
      shapes (d, Motion::shape, getWavePictures (WaveSet::sweep), describeShapes())
{
    addAndMakeVisible (shapes);
    readValues();
}

SweepPicture::~SweepPicture()
{
    if (auto* scope = findScope (device))
        scope->setListening (false);
}

juce::Rectangle<float> SweepPicture::getResponseArea() const
{
    auto area = getLocalBounds().toFloat().reduced (1.0f);
    area.removeFromBottom ((float) (lfoHeight + Space::xs));

    if (stripHeight > 0)
        area.removeFromBottom ((float) (stripHeight + Space::xs));

    return area;
}

juce::Rectangle<float> SweepPicture::getStripArea() const
{
    if (stripHeight <= 0)
        return {};

    auto area = getLocalBounds().toFloat().reduced (1.0f);
    area.removeFromBottom ((float) (lfoHeight + Space::xs));
    return area.removeFromBottom ((float) stripHeight);
}

juce::Rectangle<float> SweepPicture::getLfoArea() const
{
    return getLocalBounds().toFloat().reduced (1.0f).removeFromBottom ((float) lfoHeight);
}

float SweepPicture::getLfoValue (int channel) const
{
    return getSweepValue (getVoicePhase (channel, 0));
}

double SweepPicture::getVoicePhase (int channel, int) const
{
    return (double) phase + (channel == 1 ? 0.5 * (double) values[Motion::stereo] : 0.0);
}

float SweepPicture::getSweepValue (double at) const
{
    return Lfo::getValue (devices::choice<Lfo::Shape> (values, Motion::shape, (int) Lfo::Shape::triangle + 1), at);
}

double SweepPicture::getSampleRate() const
{
    auto* scope = findScope (device);
    return scope != nullptr ? scope->getSampleRate() : 48000.0;
}

void SweepPicture::readValues()
{
    ui::readValues (parameters, values);
}

void SweepPicture::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto tint = getDeviceTint (*this);
    const auto area = getResponseArea();
    const auto frequencies = getFrequencies();
    graph::paintBackground (g, p, getLook (*this), area);
    graph::paintFrequencyGrid (g, p, frequencies);
    graph::paintLevelLines (g, p, getLevels(), gainStep, false);

    // What comes in, faint; what goes out, lit; then 0, which the response is measured from, over them.
    const auto spectrumLevels = graph::SpectrumTrace::getLevels (area);
    input.paint (g, frequencies, spectrumLevels, p.textMuted.withAlpha (GraphTint::spectrumFill),
                 p.textMuted.withAlpha (GraphTint::spectrumLine));
    output.paint (g, frequencies, spectrumLevels, tint.withAlpha (GraphTint::spectrumFill), tint.withAlpha (GraphTint::spectrumLine));
    graph::paintZeroLine (g, p, getLevels());
    paintAxisLabels (g, p);

    paintResponse (g, p, tint);
    paintLfo (g, p, tint);
}

void SweepPicture::resized()
{
    shapes.placeIn (getLfoArea().toNearestInt(), GraphChoice::Where::left);
    placeLabels();
}

void SweepPicture::lookAndFeelChanged()
{
    placeLabels();
}

void SweepPicture::placeLabels()
{
    // Under the readout's row, where the dot's readout shows under the pointer.
    const auto area = getResponseArea();
    placeAxisLabels (getFrequencies(), getLevels(), gainStep, area, area.withBottom (graph::getReadoutRow (area).getBottom()));
}

void SweepPicture::paintLfo (juce::Graphics& g, const Palette& p, juce::Colour tint) const
{
    const auto area = getLfoArea();
    graph::paintBackground (g, p, getLook (*this), area);

    // One cycle of its sweep, the bottom of the sweep at the bottom, after its shape's buttons.
    const auto curveArea =
        area.withLeft (std::min (area.getRight(), (float) shapes.getRight())).reduced ((float) Space::s, lfoDotRadius + 2.0f);
    const auto yFor = [&curveArea] (float value) { return curveArea.getCentreY() - value * curveArea.getHeight() * 0.5f; };
    const auto curve = graph::makeCurve (curveArea, [&] (float x)
                                         { return yFor (getSweepValue ((double) ((x - curveArea.getX()) / curveArea.getWidth()))); });
    g.setColour (tint.withAlpha (GraphTint::marker));
    g.strokePath (curve, juce::PathStrokeType (1.5f));

    // Each side's copies where they are now: the left's filled, the right's rings.
    for (int channel = 1; channel >= 0; --channel)
    {
        for (int voice = 0; voice < getNumVoices(); ++voice)
        {
            auto at = getVoicePhase (channel, voice);
            at -= std::floor (at);
            const auto copy = juce::Rectangle<float> (2.0f * lfoDotRadius, 2.0f * lfoDotRadius)
                                  .withCentre ({ curveArea.getX() + (float) at * curveArea.getWidth(), yFor (getSweepValue (at)) });
            g.setColour (tint);

            if (channel == 0)
                g.fillEllipse (copy);
            else
                g.drawEllipse (copy, 1.5f);
        }
    }
}

void SweepPicture::shownAgain()
{
    // The spectra of the sound now, not of what played while nobody looked.
    if (auto* scope = findScope (device))
        scope->drain();

    input.clear();
    output.clear();
}

void SweepPicture::tick()
{
    readValues();
    phase = readPhase();
    auto spectraMoved = false;

    if (auto* scope = findScope (device))
    {
        scope->setListening (true);
        input.setSampleRate (scope->getSampleRate());
        output.setSampleRate (scope->getSampleRate());

        if (auto* tap = scope->getInput())
            input.pull (*tap);

        if (auto* tap = scope->getOutput())
            output.pull (*tap);

        spectraMoved = input.update();
        spectraMoved = output.update() || spectraMoved;
    }

    // The response and the LFO, at the values and where the LFO is (it rests while the device sleeps on silence).
    auto numbers = values;
    numbers.insert (numbers.end(), { phase, (float) getSampleRate() });

    if (drawn.changed (std::move (numbers)) || spectraMoved)
        repaint();
}
} // namespace phazite::ui
