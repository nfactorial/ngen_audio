// Spec: audio-device. Behaviour changes go through it.
#include <ngen/audio/audio_device.h>

#include "bank/test_sound_data.h"

#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace ngen::audio;
using namespace std::chrono_literals;
using ngen::Handle;

namespace
{
    // Generous, so a loaded machine never fails a test that would pass.
    constexpr auto kTimeout = 10s;

    // Calls update() about every 10 ms, as a game's frames would, until `condition` holds; false if it
    // never does.
    bool updateUntil(AudioDevice &device, const std::function<bool()> &condition)
    {
        const auto deadline = std::chrono::steady_clock::now() + kTimeout;
        for (;;)
        {
            device.update();
            if (condition())
            {
                return true;
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            std::this_thread::sleep_for(10ms);
        }
    }
} // namespace

TEST(AudioDeviceOutput, PlayingASoundToItsEndOnTheDefaultOutputSendsNothingToTheSink)
{
    std::vector<std::string> messages;
    {
        auto created = AudioDevice::create(AudioDeviceDesc{
            .buses = {"sfx"},
            .messageSink = [&messages](Severity, const std::string_view text) { messages.emplace_back(text); },
        });
        ASSERT_TRUE(created.has_value()) << created.error().message;
        AudioDevice device = std::move(*created);

        const std::vector<BankEntry> entries{BankEntry{.source = test::oggSine(), .format = SoundFormat::OggVorbis}};
        const auto loaded = device.loadBank(entries);
        ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
        ASSERT_TRUE(updateUntil(device, [&] { return device.bankState(loaded->bank) == BankState::Ready; }));

        const Handle<Voice> voice = device.play(loaded->sounds[0]);
        ASSERT_FALSE(voice.isNull());
        EXPECT_TRUE(updateUntil(device, [&] { return !device.isPlaying(voice); }));
    }

    for (const std::string &message : messages)
    {
        ADD_FAILURE() << "message sink: " << message;
    }
}
