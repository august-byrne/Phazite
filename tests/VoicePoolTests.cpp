// SPDX-License-Identifier: AGPL-3.0-or-later
// An instrument's voices (src/devices/core/VoicePool.h), with a toy voice: which voice a new note takes, how a taken voice's
// copy fades out, and the keys mono mode holds.
#include "PerformanceCounts.h"
#include "TestHelpers.h"
#include "devices/core/VoicePool.h"

#include <cstdint>
#include <vector>

namespace
{
namespace devices = phazite::devices;

struct ToyVoice
{
    int note = -1; // free below 0
    bool held = false;
    float level = 1.0f;
    float fade = 1.0f, fadeStep = 0.0f;
    std::uint64_t started = 0;
    std::vector<float> memory; // what each voice is prepared with, alike in every place
};

// A note takes a voice let go of before one held, and the oldest of those alike; the quietest copy is cut first.
struct ToyRules
{
    static bool isFree (const ToyVoice& voice) noexcept { return voice.note < 0; }

    static bool takesBefore (const ToyVoice& a, const ToyVoice& b) noexcept { return a.held != b.held ? ! a.held : a.started < b.started; }

    static float getLoudness (const ToyVoice& voice) noexcept { return voice.level * voice.fade; }
};

using Pool = devices::VoicePool<ToyVoice, ToyRules, 4>;

void prepare (Pool& pool)
{
    for (auto& voice : pool)
        voice.memory.assign (64, 0.0f);
}

ToyVoice& play (Pool& pool, int note)
{
    auto& voice = pool.find();

    if (! ToyRules::isFree (voice))
        pool.take (voice, 0.25f);

    voice.note = note;
    voice.held = true;
    pool.stamp (voice);
    return voice;
}

int indexOf (const Pool& pool, const ToyVoice& voice)
{
    return (int) (&voice - pool.begin());
}
} // namespace

TEST_CASE ("A new note takes the first free voice among those that play notes")
{
    Pool pool;
    prepare (pool);
    CHECK (Pool::size() == 8u);
    CHECK (pool.playing().size() == 4u);

    CHECK (indexOf (pool, play (pool, 60)) == 0);
    CHECK (indexOf (pool, play (pool, 64)) == 1);

    pool[0].note = -1; // it rang out
    CHECK (indexOf (pool, pool.find()) == 0);

    // A place that fades out a copy is never given a note.
    pool[4].note = 50;
    pool[0].note = 60;
    pool[2].note = 67;
    pool[3].note = 72;
    CHECK (indexOf (pool, pool.find()) < 4);
}

TEST_CASE ("With every voice playing, a new note takes the one the instrument takes first: the first of those it ranks alike")
{
    Pool pool;
    prepare (pool);

    for (const auto note : { 60, 64, 67, 72 })
        play (pool, note);

    // All held: the oldest.
    CHECK (indexOf (pool, pool.find()) == 0);

    // One let go of takes it before the held ones, newer though it is; of two let go of, the older.
    pool[2].held = false;
    CHECK (indexOf (pool, pool.find()) == 2);
    pool[3].held = false;
    CHECK (indexOf (pool, pool.find()) == 2);

    // Ranked alike: the first.
    pool[3].started = pool[2].started;
    CHECK (indexOf (pool, pool.find()) == 2);
}

TEST_CASE ("A taken voice's copy fades out from the first place free, or the quietest, and the voice is left at its full level")
{
    Pool pool;
    prepare (pool);
    auto& voice = pool[0];
    voice.note = 60;
    voice.level = 0.5f;
    voice.fade = 0.75f;
    pool.stamp (voice);
    const auto started = voice.started;

    auto& copy = pool.take (voice, 0.25f);
    CHECK (indexOf (pool, copy) == 4);
    CHECK (copy.note == 60);
    CHECK (copy.started == started);
    CHECK (copy.level == 0.5f);
    CHECK (copy.fade == 0.75f);
    CHECK (copy.fadeStep == 0.25f);
    CHECK (voice.fade == 1.0f);
    CHECK (voice.fadeStep == 0.0f);

    // One already fading faster keeps its own step.
    voice.note = 64;
    voice.fadeStep = 0.5f;
    CHECK (indexOf (pool, pool.take (voice, 0.25f)) == 5);
    CHECK (pool[5].fadeStep == 0.5f);

    // Every place fading: the quietest is cut.
    pool[6].note = 67;
    pool[6].level = 0.1f;
    pool[7].note = 72;
    pool[7].level = 0.05f;
    pool[4].fade = 0.5f; // 0.25
    voice.note = 76;
    voice.fadeStep = 0.0f;
    CHECK (indexOf (pool, pool.take (voice, 0.25f)) == 7);
    CHECK (pool[7].note == 76);

    // Ranked alike: the first.
    pool[6].level = 0.5f;
    pool[7].level = 0.5f;
    pool[4].level = pool[5].level = 0.5f;
    pool[4].fade = pool[5].fade = pool[6].fade = pool[7].fade = 1.0f;
    voice.note = 79;
    CHECK (indexOf (pool, pool.take (voice, 0.25f)) == 4);
}

TEST_CASE ("A voice pool numbers its notes as they start, goes over those that sound in order, and allocates nothing once prepared")
{
    Pool pool;
    prepare (pool);

    auto& first = play (pool, 60);
    auto& second = play (pool, 64);
    CHECK (first.started == 1u);
    CHECK (second.started == 2u);
    CHECK (pool.getNumStarted() == 2u);

    pool.take (first, 0.25f);
    std::vector<int> sounding;
    pool.forEachSounding ([&] (ToyVoice& voice) { sounding.push_back (indexOf (pool, voice)); });
    CHECK (sounding == std::vector<int> { 0, 1, 4 });

    pool.restartCount();
    CHECK (pool.getNumStarted() == 0u);

    // Found, taken, copied and numbered as notes come, with every voice playing and every place fading: nothing allocated.
    for (const auto note : { 67, 72, 76, 79, 84, 88 })
        play (pool, note);

    const auto allocations = phazite::test::countAllocations (
        [&pool]
        {
            for (int note = 0; note < 32; ++note)
                play (pool, note);
        });

    CHECK (allocations.value_or (0) == 0);

    for (const auto& voice : pool)
        CHECK (voice.memory.size() == 64u);
}

TEST_CASE ("Mono mode's held keys: the newest on top, back to the one held before as it comes up")
{
    devices::HeldKeys<3> keys;
    CHECK (keys.isEmpty());

    keys.press (60);
    keys.press (64);
    keys.press (67);
    CHECK (keys.getNewest() == 67);

    keys.release (67);
    CHECK (keys.getNewest() == 64);

    // A key pressed again goes on top, once.
    keys.press (60);
    CHECK (keys.getNewest() == 60);
    keys.release (60);
    CHECK (keys.getNewest() == 64);

    // Full: a new key takes the place of the one pressed last.
    keys.press (60);
    keys.press (67);
    keys.press (72);
    CHECK (keys.getNewest() == 72);
    keys.release (72);
    CHECK (keys.getNewest() == 60);

    keys.clear();
    CHECK (keys.isEmpty());
}
