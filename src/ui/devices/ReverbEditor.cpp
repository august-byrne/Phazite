// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ReverbEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "GraphDot.h"
#include "devices/reverb/ImpulseResponse.h"
#include "devices/reverb/Reverb.h"
#include "model/base/RealPath.h"
#include "model/base/Utf8.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::Reverb;

    constexpr double lowestPitch = 50.0, highestPitch = 16000.0; // the map's frequencies, bottom to top
    constexpr int rows = 40;                                     // bands of pitch drawn
    constexpr int historyTicks = 6 * DisplayTicker::ticksPerSecond;

    const juce::String about (words::reverbEditor::texts::howTheTailFades);

    const juce::String aboutImpulse (words::reverbEditor::texts::theResponseTheSound);

    // The blocks of samples a sound's drawing takes its peaks over.
    constexpr int pictureBlock = 64;

    // What the hint bar says of the handle a press takes, by its parameter (-1 for none), in the Impulse space or not.
    juce::String describe (int handle, bool impulse)
    {
        switch (handle)
        {
            case Reverb::decay:
                if (impulse)
                    return words::reverbEditor::texts::dragImpulseDecay;

                return words::reverbEditor::texts::dragDecay;
            case Reverb::predelay:
                return words::reverbEditor::texts::dragPredelay;
            case Reverb::damping:
                return words::reverbEditor::texts::dragDamping;
            case Reverb::lowCut:
                return words::reverbEditor::texts::dragLowCut;
            case Reverb::highCut:
                return words::reverbEditor::texts::dragHighCut;
            default:
                return impulse ? aboutImpulse : about;
        }
    }

    // A sound's drawing: the loudest of its sides in each block of pictureBlock samples, from its first sample within the
    // trim's 60 dB of its loudest (as the reverb takes it in: devices/reverb/ImpulseResponse.h), worked out once for each sound.
    struct SoundPicture
    {
        const devices::impulse::Sound* of = nullptr;
        double sampleRate = 44100.0;
        std::vector<float> peaks;
        double seconds = 0.0; // from its first sample on
    };

    SoundPicture makePicture (const devices::impulse::Sound& sound)
    {
        SoundPicture picture { .of = &sound, .sampleRate = sound.sampleRate, .peaks = {}, .seconds = 0.0 };
        const auto& audio = sound.audio;
        const auto frames = audio.getNumSamples();
        auto loudest = 0.0f;

        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            loudest = std::max (loudest, audio.getMagnitude (channel, 0, frames));

        if (loudest <= 0.0f)
            return picture;

        const auto floor = loudest * (float) juce::Decibels::decibelsToGain (devices::impulse::trimDecibels);
        auto first = frames;

        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int i = 0; i < std::min (first, frames); ++i)
                if (std::abs (audio.getSample (channel, i)) >= floor)
                {
                    first = i;
                    break;
                }

        picture.seconds = sound.sampleRate > 0.0 ? (frames - first) / sound.sampleRate : 0.0;

        for (int start = first; start < frames; start += pictureBlock)
        {
            auto peak = 0.0f;

            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                peak = std::max (peak, audio.getMagnitude (channel, start, std::min (pictureBlock, frames - start)));

            picture.peaks.push_back (peak);
        }

        return picture;
    }
} // namespace

class ReverbEditor::Graph : public juce::Component,
                            public juce::TooltipClient,
                            public juce::DragAndDropTarget,
                            public juce::FileDragAndDropTarget,
                            private DisplayTicker::Display
{
public:
    explicit Graph (const DeviceHandle& d)
        : DisplayTicker::Display (static_cast<juce::Component&> (*this)),
          device (d),
          hits (historyTicks, 0.0f)
    {
        setTitle (words::reverbEditor::titles::reverbDecay);
        setDescription (about);

        parameters = getAllParameters (device, Reverb::info);
        values = getDefaultValues (Reverb::info);
        readValues();

        drag.onCancelled = [this]
        {
            readValues();
            repaint();
        };

        drag.describeElsewhere (about);
        drag.makeHandles = [this] { return makeHandles(); };

        // Its shapes worked out again since (a paint may find the sample rate changed): its handles where they have them now.
        drag.handlesMoved = [this] { return shapesWorkedOut != placedShapes || soundsShown != handlesForSound; };
    }

    ~Graph() override
    {
        if (auto* scope = device.getScope())
            scope->setListening (false);
    }

    // The values as they play, and the tail's shape worked out from them again only when they change (known bug 130): not at
    // each repaint, which hits drifting in make 30 times a second.
    void readValues()
    {
        ui::readValues (parameters, values);
        readSound();

        // The tail's shape worked out again for new values (or a new sample rate): its handles where the shape has them now.
        const auto worked = shapesWorkedOut;
        getDecays();

        if (shapesWorkedOut != worked || isImpulse() != handlesForImpulse || soundsShown != handlesForSound)
            drag.handlesChanged();

        if (const auto impulse = isImpulse() ? 1 : 0; impulse != describedAs)
        {
            describedAs = impulse;
            setDescription (impulse != 0 ? aboutImpulse : about);
            drag.describeElsewhere (impulse != 0 ? aboutImpulse : about);
        }

        if (onValuesRead != nullptr)
            onValuesRead (values);
    }

    // Told of the values each time it reads them: the editor fades what the mode doesn't use.
    std::function<void (const std::vector<float>&)> onValuesRead;

    int getShapesWorkedOut() const noexcept { return shapesWorkedOut; }
    const std::vector<float>& getValues() const noexcept { return values; }

    bool isImpulse() const { return Reverb::getMode (values) == Reverb::impulse; }
    devices::impulse::Source getSource() const { return Reverb::getSource (values); }
    bool isWaitingForSound() const { return isImpulse() && getSource() == devices::impulse::Source::sound && sound == nullptr; }
    bool isDropping() const noexcept { return dropping; }

    // The Impulse space's sound, read only while its Sound source shows: the one the reverb plays, asked for again only when
    // the reverb is given another (its sound's number, read without a lock); or else the one the song names (nothing plays
    // the song), read again only when its name changes, so that a missing file isn't looked for at each tick. Held while it
    // shows; its drawing worked out once for each sound.
    void readSound()
    {
        if (! isImpulse() || getSource() != devices::impulse::Source::sound)
            return;

        if (auto* reverb = device.getProcessor<Reverb>())
        {
            if (const auto number = reverb->getSoundNumber(); number != soundNumberRead)
            {
                soundNumberRead = number;
                show (reverb->getSound(), device.getImpulseName());
            }

            return;
        }

        soundNumberRead = 0; // the reverb's numbers start at 1: one played later is read

        if (const auto name = device.getImpulseName(); name != soundName || ! nameRead)
        {
            nameRead = true;
            show (name.isNotEmpty() ? device.getImpulseSound() : nullptr, name);
        }
    }

    void show (std::shared_ptr<const devices::impulse::Sound> now, const juce::String& name)
    {
        if (now == sound && name == soundName)
            return;

        if (now != sound)
            picture = now != nullptr ? makePicture (*now) : SoundPicture();

        sound = std::move (now);
        soundName = name;
        ++soundsShown;
    }

    // Where a sound's response ends at the Size, however long the Decay (impulse::getSoundEndSeconds()); none for no sound,
    // or a shape.
    std::optional<double> getSoundEnd() const
    {
        if (! isImpulse() || getSource() != devices::impulse::Source::sound || picture.peaks.empty())
            return std::nullopt;

        return devices::impulse::getSoundEndSeconds (picture.seconds, (double) values[Reverb::size]);
    }

    // How long the response plays: the Decay, but a sound's end before it (to its longest).
    double getResponseSeconds() const
    {
        const auto decaySeconds = std::min ((double) values[Reverb::decay], devices::impulse::longestSeconds);
        const auto end = getSoundEnd();
        return end.has_value() ? std::min (decaySeconds, *end) : decaySeconds;
    }

    // What the hint bar says of the Decay's end.
    juce::String getDecayHint() const
    {
        const auto said = describe (Reverb::decay, isImpulse());
        const auto end = describeSoundEnd();
        return end.isEmpty() ? said : said + " " + end;
    }

    // What the hint and the Decay knob add while a sound shows: how long it is at its Size.
    juce::String describeSoundEnd() const
    {
        const auto end = getSoundEnd();
        return end.has_value() ? juce::String (words::reverbEditor::readouts::soundEnd (units::seconds (juce::String (*end, 1))))
                               : juce::String();
    }

    // The response's level at a time from its start, as a part of its loudest: a sound's peaks read at its Size, faded by the
    // Decay; Reverse rising by 60 dB to the Decay; Gate even to it.
    float getLevelAt (double seconds, double secondsPerColumn) const
    {
        const auto decaySeconds = std::min ((double) values[Reverb::decay], devices::impulse::longestSeconds);

        if (seconds < 0.0 || seconds >= decaySeconds)
            return 0.0f;

        switch (getSource())
        {
            case devices::impulse::Source::reverse:
                return (float) std::pow (10.0, 3.0 * (seconds / decaySeconds - 1.0));
            case devices::impulse::Source::gate:
                return 1.0f;
            case devices::impulse::Source::sound:
                break;
        }

        if (picture.peaks.empty())
            return 0.0f;

        const auto speed = devices::impulse::getSizeSpeed ((double) values[Reverb::size]) * picture.sampleRate / pictureBlock;
        const auto first = (int) (seconds * speed), last = std::max (first, (int) ((seconds + secondsPerColumn) * speed));

        if (first >= (int) picture.peaks.size())
            return 0.0f;

        auto peak = 0.0f;

        for (int i = first; i <= std::min (last, (int) picture.peaks.size() - 1); ++i)
            peak = std::max (peak, picture.peaks[(size_t) i]);

        return peak * (float) devices::impulse::getDecayFade (seconds, decaySeconds);
    }

    double getSampleRate() const
    {
        auto* scope = device.getScope();
        return scope != nullptr ? scope->getSampleRate() : 48000.0;
    }

    double getPredelaySeconds() const { return values[Reverb::predelay] * 0.001; }

    // The decays the map draws, each worked out once for the values and the sample rate: a paint, and every handle a press
    // or a pointer asks for, take them from here.
    struct Decays
    {
        std::vector<float> values; // what they were worked out for
        double sampleRate = 0.0;
        std::array<double, rows> byRow {};
        double slowest = 0.0, bass = 0.0, damping = 0.0, middle = 0.0;
    };

    const Decays& getDecays() const
    {
        const auto rate = getSampleRate();
        if (values != decays.values || ! juce::exactlyEqual (rate, decays.sampleRate))
        {
            decays.values = values;
            decays.sampleRate = rate;
            ++shapesWorkedOut;
            decays.slowest = 0.0;

            for (int row = 0; row < rows; ++row)
            {
                decays.byRow[(size_t) row] = Reverb::getDecayAt (values, getPitch ((float) row + 0.5f), rate, lineUpdates);
                decays.slowest = std::max (decays.slowest, decays.byRow[(size_t) row]);
            }

            decays.bass = Reverb::getDecayAt (values, getBassPitch(), rate, lineUpdates);
            decays.damping = Reverb::getDecayAt (values, (double) values[Reverb::damping], rate, lineUpdates);
            decays.middle = Reverb::getDecayAt (values, 500.0, rate, lineUpdates);
        }

        return decays;
    }

    // The work its decays have taken, in the reverb's lines' energies worked out (Reverb::getDecayAt()).
    std::int64_t getDecayLineUpdates() const noexcept { return lineUpdates; }

    double getShownSeconds() const { return (getPredelaySeconds() + getDecays().slowest) * 1.15; }

    // The map, under the line of its readouts, which no edge of it crosses, and over its time scale.
    juce::Rectangle<float> getMapArea() const
    {
        return getLocalBounds()
            .toFloat()
            .reduced (1.0f)
            .withTrimmedTop (getReadoutArea().getHeight())
            .withTrimmedBottom ((float) TextSize::small + 2.0f);
    }

    juce::Rectangle<float> getReadoutArea() const
    {
        return getLocalBounds().toFloat().removeFromTop ((float) TextSize::small + 2.0f * (float) Space::xs);
    }

    float xFor (double seconds) const
    {
        const auto area = getMapArea();
        return area.getX() + (float) (seconds / getShownSeconds()) * area.getWidth();
    }

    double secondsAt (float x) const
    {
        const auto area = getMapArea();
        return (double) ((x - area.getX()) / std::max (1.0f, area.getWidth())) * getShownSeconds();
    }

    // Pitches up the map, on a log scale.
    float yFor (double pitch) const
    {
        const auto area = getMapArea();
        return area.getBottom() - (float) (std::log (pitch / lowestPitch) / std::log (highestPitch / lowestPitch)) * area.getHeight();
    }

    double pitchAt (float y) const
    {
        const auto area = getMapArea();
        return lowestPitch * std::pow (highestPitch / lowestPitch, (double) ((area.getBottom() - y) / std::max (1.0f, area.getHeight())));
    }

    double getPitch (float row) const { return lowestPitch * std::pow (highestPitch / lowestPitch, (double) row / rows); }

    // Where the decay's handle sits up the map: in the bass, above the low cut.
    double getBassPitch() const { return std::max (lowestPitch, (double) values[Reverb::lowCut]) * 1.5; }

    // In the Impulse space, the response's end on its middle line: a sound's end where it ends before the Decay.
    juce::Point<float> getDecayHandle() const
    {
        if (isImpulse())
            return { xFor (getPredelaySeconds() + getResponseSeconds()), getMapArea().getCentreY() };

        const auto bass = getBassPitch();
        return { xFor (getPredelaySeconds() + getDecays().bass), yFor (bass) };
    }

    juce::Point<float> getPredelayHandle() const { return { xFor (getPredelaySeconds()), getMapArea().getCentreY() }; }

    juce::Point<float> getDampingHandle() const
    {
        const auto damping = (double) values[Reverb::damping];
        return { xFor (getPredelaySeconds() + getDecays().damping), yFor (damping) };
    }

    float getLowCutY() const { return yFor (std::max (lowestPitch, (double) values[Reverb::lowCut])); }
    float getHighCutY() const { return yFor (std::min (highestPitch, (double) values[Reverb::highCut])); }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        const auto area = getMapArea();
        graph::paintBackground (g, p, getLook (*this), getLocalBounds().toFloat());

        // Each band of pitch, lit from the pre-delay to where it has faded, fading as it goes; in the Impulse space, the
        // response.
        const auto start = xFor (getPredelaySeconds());
        const auto rowHeight = area.getHeight() / rows;
        const auto impulse = isImpulse();

        const auto& decayed = getDecays();

        if (impulse)
            paintResponse (g, p, tint, area);

        for (int row = 0; row < rows && ! impulse; ++row)
        {
            const auto pitch = getPitch ((float) row + 0.5f);

            if (pitch < values[Reverb::lowCut] || pitch > values[Reverb::highCut])
                continue;

            const auto end = xFor (getPredelaySeconds() + decayed.byRow[(size_t) row]);
            const auto band = juce::Rectangle<float>::leftTopRightBottom (start, area.getBottom() - (float) (row + 1) * rowHeight, end,
                                                                          area.getBottom() - (float) row * rowHeight);
            g.setGradientFill (
                juce::ColourGradient (tint.withAlpha (0.55f), band.getX(), 0.0f, tint.withAlpha (0.05f), band.getRight(), 0.0f, false));
            g.fillRect (band.reduced (0.0f, 0.5f));
        }

        // What played, drifting in after the pre-delay and fading: each peak across the time it covers, since the one before,
        // at its age when it was taken.
        const auto newest = hits.getTime (hits.size() - 1);

        for (int i = 0; i < hits.size(); ++i)
        {
            const auto taken = hits.getTime (i);

            if (taken <= 0.0)
                continue;

            const auto age = (newest - taken) / 1000.0;
            const auto before = i > 0 && hits.getTime (i - 1) > 0.0 ? hits.getTime (i - 1) : taken;
            const auto level = hits.get (i);
            const auto decay = decayed.middle;

            if (level < 0.02f || age > decay)
                continue;

            const auto x = xFor (getPredelaySeconds() + age);
            const auto end = xFor (getPredelaySeconds() + (newest - before) / 1000.0);
            const auto fade = (float) std::pow (10.0, -3.0 * age / decay);
            g.setColour (p.text.withAlpha (std::min (0.6f, level * fade)));
            g.fillRect (juce::Rectangle<float> (x, area.getY(), std::max (2.0f, end - x), area.getHeight()));
        }

        // The edges that drag: the decay's end, the pre-delay's gap, the damping's corner, the low cut's floor and the high
        // cut's ceiling; the one a press takes, under the pointer or dragged, lit.
        const auto lit = drag.getLit().value_or (-1);
        const auto paintLine = [&] (int handle, bool across, float at)
        {
            const auto place = (float) juce::roundToInt (at), thickness = handle == lit ? GraphTint::litWidth : 1.0f;
            g.setColour (handle == lit ? p.text : p.text.withAlpha (GraphTint::marker));
            g.fillRect (across ? juce::Rectangle<float> (area.getX(), place, area.getWidth(), thickness)
                               : juce::Rectangle<float> (place, area.getY(), thickness, area.getHeight()));
        };

        paintLine (Reverb::predelay, false, start);

        if (! impulse)
        {
            paintLine (Reverb::lowCut, true, getLowCutY());
            paintLine (Reverb::highCut, true, getHighCutY());
        }

        for (const auto handle : { (int) Reverb::decay, (int) Reverb::damping })
        {
            if (impulse && handle == Reverb::damping)
                continue;

            const auto at = handle == Reverb::decay ? getDecayHandle() : getDampingHandle();
            g.setColour (tint);
            g.fillEllipse (juce::Rectangle<float> (2.0f * GraphTint::levelDotRadius, 2.0f * GraphTint::levelDotRadius).withCentre (at));

            if (handle == lit)
                paintLitRing (g, p, at, GraphTint::levelDotRadius);
        }

        // Its time scale, and what it says.
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::small));
        const auto seconds = getShownSeconds();
        const auto step = seconds > 8.0 ? 2.0 : seconds > 3.0 ? 1.0 : 0.5;

        for (auto t = step; t < seconds; t += step)
            g.drawText (juce::String (t, step < 1.0 ? 1 : 0) + " s",
                        juce::Rectangle<float> (xFor (t) - 20.0f, area.getBottom(), 40.0f, TextSize::small + 2.0f),
                        juce::Justification::centred, false);

        graph::paintReadouts (g, p, getReadoutArea(), getModeText(), getReadout());

        // A sound dragged over it, from the browser or Explorer.
        if (dropping)
        {
            g.setColour (tint);
            g.drawRect (getLocalBounds().toFloat(), GraphTint::litWidth);
        }
    }

    // The Impulse space's response: its level across its time, after the pre-delay, as a sound's drawing is (its middle line
    // out to each side); a sound's Decay fade drawn over it, from where it starts to the response's end. With no sound to play,
    // where to drop one.
    void paintResponse (juce::Graphics& g, const Palette& p, juce::Colour tint, juce::Rectangle<float> area) const
    {
        if (isWaitingForSound())
        {
            g.setColour (p.textMuted);
            g.setFont (juce::FontOptions (TextSize::body));
            g.drawText (words::reverbEditor::texts::dropASoundHere, area, juce::Justification::centred, false);
            return;
        }

        const auto predelay = getPredelaySeconds();
        const auto left = (int) std::ceil (xFor (predelay)), right = (int) std::floor (area.getRight());
        const auto secondsPerColumn = getShownSeconds() / std::max (1.0f, area.getWidth());
        std::vector<float> levels;
        auto loudest = 0.0f;

        for (int x = left; x < right; ++x)
        {
            levels.push_back (getLevelAt (secondsAt ((float) x) - predelay, secondsPerColumn));
            loudest = std::max (loudest, levels.back());
        }

        const auto centre = area.getCentreY(), half = area.getHeight() * 0.45f;
        g.setColour (tint.withAlpha (0.55f));

        for (int i = 0; i < (int) levels.size(); ++i)
            if (const auto height = loudest > 0.0f ? levels[(size_t) i] / loudest * half : 0.0f; height > 0.0f)
                g.fillRect (juce::Rectangle<float> ((float) (left + i), centre - height, 1.0f, std::max (1.0f, 2.0f * height)));

        // The Decay's fade on a sound: level across the response, then down along its curve to nothing at its end.
        if (getSource() != devices::impulse::Source::sound)
            return;

        const auto decaySeconds = std::min ((double) values[Reverb::decay], devices::impulse::longestSeconds);
        juce::Path fade;
        fade.startNewSubPath (xFor (predelay), centre - half);

        for (int step = 0; step <= 32; ++step)
        {
            const auto seconds = decaySeconds * (1.0 - devices::impulse::decayFadeShare * (1.0 - step / 32.0));
            fade.lineTo (xFor (predelay + seconds), centre - half * (float) devices::impulse::getDecayFade (seconds, decaySeconds));
        }

        g.setColour (p.text.withAlpha (GraphTint::marker));
        g.strokePath (fade, juce::PathStrokeType (1.0f));
    }

    // What no knob says: in the Impulse space, where a sound ends before the Decay, the sound's length, played whole; empty
    // otherwise, as the Decay and the Pre-Delay knobs say theirs.
    juce::String getReadout() const
    {
        const auto end = getSoundEnd();

        if (end.has_value() && *end < std::min ((double) values[Reverb::decay], devices::impulse::longestSeconds))
            return words::reverbEditor::readouts::wholeSound (units::seconds (juce::String (*end, 1)));

        return {};
    }

    // What the mode's own space says, its name being its tab's: in the Impulse space, the sound file it plays (its shape is
    // its Source's buttons'); for a plate, what it holds back: its diffusion where the decay is shorter than its filters would
    // ring, and its size where the decay is shorter than a plate so large fades in (Reverb::getPlateSetting()). Its parts
    // joined by two spaces; empty for a room or a hall.
    juce::String getModeText() const
    {
        juce::StringArray parts;
        const auto kind = Reverb::getMode (values);

        if (kind == Reverb::impulse && getSource() == devices::impulse::Source::sound)
            parts.add (soundName);

        if (kind == Reverb::plate)
        {
            const auto setting = Reverb::getPlateSetting (values);
            const auto size = Reverb::getPlateSize (setting.scale);

            if (setting.diffusion < (double) values[Reverb::diffusion] - 0.005)
                parts.add (juce::String (
                    words::reverbEditor::readouts::diffusion (units::percent (juce::roundToInt (setting.diffusion * 100.0)))));

            if (size < (double) values[Reverb::size] - 0.005)
                parts.add (juce::String (words::reverbEditor::readouts::size (units::percent (juce::roundToInt (size * 100.0)))));
        }

        parts.removeEmptyStrings();
        return parts.joinIntoString ("  ");
    }

    // The handles a press takes, by their parameters: within reach of the decay's end, the damping's corner (the graphs' grab
    // distance), the pre-delay's gap, the low cut's floor and the high cut's ceiling (half of it, as every graph's lines), the first
    // of them; anywhere else in the tail, its length. The pointer says which way each moves, and the hint bar what it does; a
    // value typed opens on the handle it sets (in the tail, at the pointer).
    std::vector<graph::Handle> makeHandles()
    {
        using Shape = graph::Handle::Shape;
        constexpr auto sideways = juce::MouseCursor::LeftRightResizeCursor, upAndDown = juce::MouseCursor::UpDownResizeCursor;
        const auto handleOf = [this] (int parameter, Shape shape, juce::Point<float> at, int rank, auto shownCursor)
        {
            return graph::Handle { .id = parameter,
                                   .parameters = { &parameters[(size_t) parameter] },
                                   .shape = shape,
                                   .at = at,
                                   .reach = shape == Shape::point ? GraphTint::grabDistance : GraphTint::grabDistance * 0.5f,
                                   .rank = rank,
                                   .fieldAtPointer = shape == Shape::area,
                                   .cursor = shownCursor,
                                   .about = [this, parameter, impulse = isImpulse()]
                                   { return parameter == Reverb::decay && impulse ? getDecayHint() : describe (parameter, impulse); } };
        };

        const auto predelayX = getPredelayHandle().x; // the shapes worked out for the values and the sample rate now
        placedShapes = shapesWorkedOut;
        handlesForImpulse = isImpulse();
        handlesForSound = soundsShown;
        auto tail = handleOf (Reverb::decay, Shape::area, {}, 0, sideways);
        tail.across = { graph::justAfter (predelayX), std::numeric_limits<float>::max() };

        // The Impulse space's response has no pitches: its end and its gap.
        if (handlesForImpulse)
            return { handleOf (Reverb::decay, Shape::point, getDecayHandle(), 5, sideways),
                     handleOf (Reverb::predelay, Shape::verticalLine, { predelayX, 0.0f }, 3, sideways), tail };

        return { handleOf (Reverb::decay, Shape::point, getDecayHandle(), 5, sideways),
                 handleOf (Reverb::damping, Shape::point, getDampingHandle(), 4, upAndDown),
                 handleOf (Reverb::predelay, Shape::verticalLine, { predelayX, 0.0f }, 3, sideways),
                 handleOf (Reverb::lowCut, Shape::horizontalLine, { 0.0f, getLowCutY() }, 2, upAndDown),
                 handleOf (Reverb::highCut, Shape::horizontalLine, { 0.0f, getHighCutY() }, 1, upAndDown),
                 tail };
    }

    juce::String getTooltip() override { return drag.getTooltip(); }

    // A press takes the handle and changes nothing; the drag moves it from its value set by hand as far as the pointer goes
    // (graph::HandleDrag), so that a press near a line doesn't move it.
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (const auto* handle = drag.findAt (e.position); handle != nullptr && ! e.mods.isPopupMenu())
        {
            dragStartSeconds = getShownSeconds(); // the scale stays as it was while dragging
            drag.take (*handle);
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto dragged = drag.getDragged().value_or (-1);

        if (dragged < 0 || ! drag.isTaken())
            return;

        // The decay and the pre-delay sideways, by the time the pointer moved across at the scale the drag began with; the
        // pitches up and down.
        const auto secondsMoved = (double) (drag.getMoved (e).x / std::max (1.0f, getMapArea().getWidth())) * dragStartSeconds;

        if (dragged == Reverb::decay)
            drag.set (0, (float) std::max (0.0, drag.getStart (0) + secondsMoved));
        else if (dragged == Reverb::predelay)
            drag.set (0, (float) (drag.getStart (0) + secondsMoved * 1000.0));
        else
            drag.moveAlong (
                0, drag.getMoved (e).y, [this] (float pitch) { return yFor (pitch); }, [this] (float y) { return (float) pitchAt (y); });

        readValues();
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { drag.end(); }

    // A sound file put on it: the reverb plays it in its Impulse space (DeviceHandle::setImpulseFile()).
    bool dropFile (const juce::File& file)
    {
        const auto put = device.setImpulseFile (file);
        readValues();
        repaint();
        return put;
    }

    // From the browser: a sound file; nothing else lights it up (DeviceHandle::canTakeImpulseFile(), by the file's name).
    bool isInterestedInDragSource (const SourceDetails& details) override
    {
        const auto file = getDraggedFile (details.description);
        return file.has_value() && device.canTakeImpulseFile (*file);
    }
    void itemDragEnter (const SourceDetails&) override { setDropping (true); }
    void itemDragExit (const SourceDetails&) override { setDropping (false); }

    void itemDropped (const SourceDetails& details) override
    {
        setDropping (false);

        if (const auto file = getDraggedFile (details.description); file.has_value() && dropFile (*file))
            markPlaced (details.description);
    }

    // From Explorer.
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        return files.size() == 1 && device.canTakeImpulseFile (juce::File (files[0]));
    }
    void fileDragEnter (const juce::StringArray&, int, int) override { setDropping (true); }
    void fileDragExit (const juce::StringArray&) override { setDropping (false); }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        setDropping (false);
        dropFile (getRealPath (juce::File (files[0])));
    }

private:
    DeviceHandle device;
    std::vector<ParameterHandle> parameters; // every parameter, in the reverb's order, for the map
    graph::HandleDrag drag { *this };        // after the handles it moves
    std::vector<float> values;
    mutable int shapesWorkedOut = 0; // the times the decays were worked out again
    int placedShapes = -1;           // and how many times as its handles were made
    graph::LevelHistory hits;        // what came in, a peak a tick, as a gain
    double dragStartSeconds = 1.0;
    mutable Decays decays;
    mutable std::int64_t lineUpdates = 0;
    DrawnNumbers drawn;
    std::shared_ptr<const devices::impulse::Sound> sound; // the Impulse space's, held while it shows
    juce::String soundName;
    SoundPicture picture;
    int soundsShown = 0, handlesForSound = -1;
    std::uint32_t soundNumberRead = 0; // the reverb's sound's number when it was last read (Reverb::getSoundNumber())
    bool nameRead = false;
    bool handlesForImpulse = false, dropping = false;
    int describedAs = -1; // whether it was last described for the Impulse space (1) or not (0)

    void setDropping (bool now)
    {
        if (dropping != now)
        {
            dropping = now;
            repaint();
        }
    }

    void tick() override
    {
        readValues();

        if (auto* scope = device.getScope())
        {
            scope->setListening (true);
            hits.push (juce::Decibels::decibelsToGain (scope->getInputPeak().take(), devices::DeviceScope::silentDecibels),
                       juce::Time::getMillisecondCounterHiRes());
        }

        auto numbers = values;
        numbers.push_back ((float) getSampleRate());
        numbers.push_back ((float) soundsShown); // a new sound, or a new name
        hits.appendTo (numbers);

        if (drawn.changed (std::move (numbers)))
            repaint();
    }

    // Its editor shown again: what came in while nobody looked doesn't drift in.
    void shownAgain() override
    {
        if (auto* scope = device.getScope())
            scope->drain();

        hits.clear (0.0f);
    }

public:
    // The loudest of what came in that it shows drifting in, as a gain (0 for none).
    float getLoudestHit() const
    {
        auto loudest = 0.0f;

        for (int i = 0; i < hits.size(); ++i)
            if (hits.getTime (i) > 0.0)
                loudest = std::max (loudest, hits.get (i));

        return loudest;
    }
};

//==============================================================================
// The Impulse space's row under its map: its Source as buttons, and the button that chooses a sound file for it to play.
class ReverbEditor::SoundRow : public juce::Component
{
public:
    SoundRow (Graph& g, ParameterControls& sourceControls)
        : graph (g),
          source (sourceControls)
    {
        addAndMakeVisible (source);
        setButtonIntent (choose, ButtonIntent::open);
        choose.setButtonText (words::reverbEditor::buttons::chooseSound);
        choose.setTitle (words::reverbEditor::titles::chooseSound);
        choose.setTooltip (words::reverbEditor::tooltips::choosesASoundFile);
        choose.onClick = [this] { chooseFile(); };
        addAndMakeVisible (choose);
    }

    juce::Button& getChooseButton() noexcept { return choose; }

    // The Source's buttons and their name's line, the button beside them as tall as the Source's buttons; or, narrower than
    // both side by side, the button under them.
    int getPreferredWidth() { return source.getPreferredWidth() + Space::m + getChooseWidth(); }
    int getNarrowestWidth() { return std::max (source.getPreferredWidth(), getChooseWidth()); }
    int getHeightAt (int width) { return width >= getPreferredWidth() ? source.getPreferredHeight() : getStackedHeight(); }
    int getStackedHeight() const { return source.getPreferredHeight() + Space::xs + controlHeight; }

    void resized() override
    {
        auto area = getLocalBounds();

        if (area.getWidth() >= getPreferredWidth())
        {
            source.setBounds (area.removeFromLeft (source.getPreferredWidth()));
            area.removeFromLeft (Space::m);
        }
        else
        {
            source.setBounds (
                area.removeFromTop (source.getPreferredHeight()).withWidth (std::min (area.getWidth(), source.getPreferredWidth())));
            area.removeFromTop (Space::xs);
        }

        choose.setBounds (area.withWidth (std::min (area.getWidth(), getChooseWidth())).withHeight (controlHeight));
    }

private:
    Graph& graph;
    ParameterControls& source; // the editor's
    juce::TextButton choose;
    std::unique_ptr<juce::FileChooser> chooser;

    int getChooseWidth() { return choose.getBestWidthForHeight (controlHeight); }

    void chooseFile()
    {
        // not user text: the chooser's pattern of file names, which no one reads as words
        const juce::String pattern ("*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        chooser = std::make_unique<juce::FileChooser> (words::reverbEditor::chooseSound, juce::File(), pattern);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe = juce::Component::SafePointer<SoundRow> (this)] (const juce::FileChooser& chosen)
                              {
                                  if (safe != nullptr && chosen.getResult() != juce::File())
                                      safe->graph.dropFile (getRealPath (chosen.getResult()));
                              });
    }
};

//==============================================================================
namespace
{
    // The row of what sets the space, over the map's other controls: the Decay and the Size, large, and at its right end the
    // Width, what the reverb puts out, compact, their names' lines level. Narrower than that (a third of the dock), the Width
    // goes under them, at the right, and the Decay and the Size wrap where they don't fit side by side.
    class HeroRow : public juce::Component
    {
    public:
        HeroRow (ParameterControls& spaceControls, ParameterControls& outputControls)
            : space (spaceControls),
              output (outputControls)
        {
            space.wrapWhereNarrow();
            addAndMakeVisible (space);
            addAndMakeVisible (output);
        }

        int getPreferredWidth() const { return space.getPreferredWidth() + Space::m + output.getPreferredWidth(); }
        int getPreferredHeight() const { return std::max (space.getPreferredHeight(), output.getPreferredHeight()); }

        // Its heights at a width: in one row where that fits it, else the Width under the Decay and the Size.
        DeviceLayout::Part::Heights getHeightsAt (int width) const
        {
            if (width >= getPreferredWidth())
                return { .height = getPreferredHeight(), .minimum = getPreferredHeight(), .whole = getPreferredHeight() };

            const auto under = Space::xs + output.getPreferredHeight();
            const auto whole = space.getPreferredHeightForWidth (width) + under;
            return { .height = whole, .minimum = space.getHeightForWidth (width) + under, .whole = whole };
        }

        void resized() override
        {
            auto area = getLocalBounds();

            if (area.getWidth() < getPreferredWidth())
            {
                auto under = area.removeFromBottom (output.getPreferredHeight());
                output.setBounds (under.removeFromRight (std::min (under.getWidth(), output.getPreferredWidth())));
                space.setBounds (area.withTrimmedBottom (Space::xs));
                return;
            }

            space.setBounds (area.removeFromLeft (space.getPreferredWidth()).withHeight (space.getPreferredHeight()));
            const auto right = area.removeFromRight (std::min (area.getWidth(), output.getPreferredWidth()));
            output.setBounds (right.withTrimmedTop (std::max (0, space.getPreferredHeight() - output.getPreferredHeight()))
                                  .withHeight (output.getPreferredHeight()));
        }

    private:
        ParameterControls& space;  // the editor's
        ParameterControls& output; // the editor's
    };
} // namespace

ReverbEditor::ReverbEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle)
{
    using Size = ParameterControls::Size;
    using Shown = ParameterEntry::Shown;
    auto& shown = keep (std::make_unique<Graph> (device));
    graph = &shown;

    // What a mode doesn't use shows faint and still: the Diffusion and the Damping in the Impulse space, whose response holds
    // its own, and there its Size for a shape, which reads no sound.
    const auto notImpulse = [] (const std::vector<float>& values) { return Reverb::getMode (values) != Reverb::impulse; };
    const auto readsSize = [] (const std::vector<float>& values)
    { return Reverb::getMode (values) != Reverb::impulse || Reverb::getSource (values) == devices::impulse::Source::sound; };

    // Beside the map, every value its handles move: the Decay and the Size, large, with the Width, what it puts out, at their
    // row's right end, in every mode; then the Pre-Delay, the Damping and the Diffusion, and the cuts, the High Cut's slope
    // beside it. Untitled, as each control names itself.
    auto& spaceControls =
        makeControls ({ ParameterEntry (Reverb::decay), ParameterEntry (Reverb::size).doingSomethingWhile (readsSize) }, 2, Size::large);
    auto& widthControls = makeControls ({ Reverb::width }, 1);
    auto& hero = keep (std::make_unique<HeroRow> (spaceControls, widthControls));
    hero.setTitle (phazite::toString (Reverb::info.parameters[Reverb::decay].name)); // named, under a tab or on a page, by its first
    const DeviceLayout::Part space { .title = {},
                                     .content = &hero,
                                     .width = hero.getPreferredWidth(),
                                     .height = hero.getPreferredHeight(),
                                     .minimumHeight = hero.getPreferredHeight(),
                                     .grows = false,
                                     .minimumWidth = 0,
                                     .titleSwitch = nullptr,
                                     .heightsAt = [kept = &hero] (int rowWidth) { return kept->getHeightsAt (rowWidth); },
                                     .takesWidth = false };
    const auto tone =
        makeControlsPart ({},
                          { ParameterEntry (Reverb::predelay), ParameterEntry (Reverb::damping).doingSomethingWhile (notImpulse),
                            ParameterEntry (Reverb::diffusion).doingSomethingWhile (notImpulse), ParameterEntry (Reverb::lowCut),
                            ParameterEntry (Reverb::highCut),
                            ParameterEntry (Reverb::highCutSlope, words::reverbEditor::texts::slope).showAs (Shown::buttons) },
                          3);

    // The map first, taking the width, untitled, as its readouts name what it shows; in the Impulse space, its Source and the
    // button that chooses a sound under it.
    const DeviceLayout::Part mapPart { .title = {},
                                       .content = &shown,
                                       .width = 300,
                                       .height = space.height + Space::s + tone.height,
                                       .minimumHeight = 110,
                                       .grows = true,
                                       .minimumWidth = GraphTint::minimumWidth,
                                       .titleSwitch = nullptr,
                                       .heightsAt = nullptr,
                                       .takesWidth = true };
    auto& sourceControls = makeControls ({ ParameterEntry (Reverb::source).showAs (Shown::buttons) }, 1);
    auto& row = keep (std::make_unique<SoundRow> (shown, sourceControls));
    soundRow = &row;
    const DeviceLayout::Part rowPart { .title = {},
                                       .content = &row,
                                       .width = row.getPreferredWidth(),
                                       .height = row.getHeightAt (row.getPreferredWidth()),
                                       .minimumHeight = row.getHeightAt (row.getPreferredWidth()),
                                       .grows = false,
                                       .minimumWidth = row.getNarrowestWidth(),
                                       .titleSwitch = nullptr,
                                       .heightsAt =
                                           [kept = &row] (int rowWidth)
                                       {
                                           const auto height = kept->getHeightAt (rowWidth);
                                           return DeviceLayout::Part::Heights { .height = height, .minimum = height, .whole = 0 };
                                       },
                                       .takesWidth = false };

    // Its modes along its top, each its map and those controls; the Impulse space with its row.
    std::vector<ModeParts> modes;

    for (int mode = 0; mode <= Reverb::impulse; ++mode)
    {
        const auto mapColumn = mode == Reverb::impulse ? DeviceLayout::Column { mapPart, rowPart } : DeviceLayout::Column { mapPart };
        modes.push_back (ModeParts { .main = { mapColumn, { space, tone } }, .more = {} });
    }

    setModes (Reverb::mode, std::move (modes),
              { words::reverbEditor::tooltips::room, words::reverbEditor::tooltips::plate, words::reverbEditor::tooltips::hall,
                words::reverbEditor::tooltips::impulse });

    // Its grids show their values, and what is faint, at their own ticks; the map tells the Decay knob the sound's length.
    shown.onValuesRead = [this] (const std::vector<float>&) { showSoundEnd(); };
    showSoundEnd();
}

void ReverbEditor::showSoundEnd()
{
    // The Decay knob says how long a sound is: its value stays the Decay's seconds, which a longer one past the sound's end
    // doesn't lengthen. Told again only when the sound's length changes, not at each tick.
    const auto end = graph != nullptr ? graph->getSoundEnd().value_or (-1.0) : -1.0;
    auto* knob = dynamic_cast<juce::SettableTooltipClient*> (findControl (Reverb::decay));

    if (knob != nullptr && ! juce::exactlyEqual (end, decayHelpEnd))
    {
        if (decayHelpEnd < -1.5)
            decayHelp = knob->getTooltip(); // as its controls made it, the first time

        decayHelpEnd = end;
        const auto told = graph->describeSoundEnd();
        knob->setTooltip (told.isEmpty() ? decayHelp : decayHelp + " " + told);
    }
}

bool ReverbEditor::takesFileDrag (const juce::StringArray& paths) const
{
    return graph->isInterestedInFileDrag (paths);
}

juce::String ReverbEditor::getReadout() const
{
    return graph->getReadout();
}

juce::String ReverbEditor::getDecayHint() const
{
    return graph->getDecayHint();
}

bool ReverbEditor::isFaint (devices::DeviceParameter parameter) const
{
    auto* control = findControl (parameter);
    return control != nullptr && control->getAlpha() < 1.0f;
}

juce::Button& ReverbEditor::getChooseButton() const
{
    return soundRow->getChooseButton();
}

bool ReverbEditor::isWaitingForSound() const
{
    return graph->isWaitingForSound();
}

bool ReverbEditor::dropFile (const juce::File& file)
{
    return graph->dropFile (file);
}

ReverbEditor::~ReverbEditor() = default;

juce::Component& ReverbEditor::getGraph() const noexcept
{
    return *graph;
}

double ReverbEditor::getShownSeconds() const
{
    return graph->getShownSeconds();
}

juce::Point<float> ReverbEditor::getDecayHandle() const
{
    return graph->getDecayHandle();
}

juce::Point<float> ReverbEditor::getPredelayHandle() const
{
    return graph->getPredelayHandle();
}

juce::Point<float> ReverbEditor::getDampingHandle() const
{
    return graph->getDampingHandle();
}

juce::String ReverbEditor::getModeText() const
{
    return graph->getModeText();
}

int ReverbEditor::getShapesWorkedOut() const noexcept
{
    return graph->getShapesWorkedOut();
}

float ReverbEditor::getLoudestHit() const
{
    return graph->getLoudestHit();
}

std::int64_t ReverbEditor::getDecayLineUpdates() const
{
    return graph->getDecayLineUpdates();
}

void ReverbEditor::refresh()
{
    graph->readValues();
    graph->repaint();
}
} // namespace phazite::ui
