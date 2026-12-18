// Spec: sound-bank. Behaviour changes go through it.
#include "bank/bank_store.h"
#include "bank/test_sound_data.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <numbers>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using namespace ngen::audio;
using namespace std::chrono_literals;
using ngen::ErrorCode;
using ngen::Handle;

namespace
{
    // Generous, so a loaded machine never fails a test that would pass.
    constexpr auto kTimeout = 10s;
    constexpr size_t kBytesPerFrame = sizeof(float);

    void putU16(std::vector<std::byte> &out, const uint16_t value)
    {
        out.push_back(static_cast<std::byte>(value & 0xFF));
        out.push_back(static_cast<std::byte>(value >> 8));
    }

    void putU32(std::vector<std::byte> &out, const uint32_t value)
    {
        putU16(out, static_cast<uint16_t>(value & 0xFFFF));
        putU16(out, static_cast<uint16_t>(value >> 16));
    }

    void putTag(std::vector<std::byte> &out, const char *const tag)
    {
        for (int i = 0; i < 4; ++i)
        {
            out.push_back(static_cast<std::byte>(tag[i]));
        }
    }

    // A 16-bit PCM WAV of a 440 Hz sine, the same on every channel.
    std::vector<std::byte> makeWav(const uint32_t sampleRate, const uint16_t channels, const uint32_t frames)
    {
        const uint32_t dataBytes = frames * channels * 2;
        std::vector<std::byte> wav;
        putTag(wav, "RIFF");
        putU32(wav, 36 + dataBytes);
        putTag(wav, "WAVE");
        putTag(wav, "fmt ");
        putU32(wav, 16);
        putU16(wav, 1); // PCM
        putU16(wav, channels);
        putU32(wav, sampleRate);
        putU32(wav, sampleRate * channels * 2);
        putU16(wav, static_cast<uint16_t>(channels * 2));
        putU16(wav, 16);
        putTag(wav, "data");
        putU32(wav, dataBytes);
        for (uint32_t frame = 0; frame < frames; ++frame)
        {
            const float phase = 2.0F * std::numbers::pi_v<float> * 440.0F * static_cast<float>(frame) /
                                static_cast<float>(sampleRate);
            const auto sample = static_cast<int16_t>(std::sin(phase) * 16000.0F);
            for (uint16_t channel = 0; channel < channels; ++channel)
            {
                putU16(wav, static_cast<uint16_t>(sample));
            }
        }
        return wav;
    }

    BankEntry wavEntry(const std::vector<std::byte> &wav)
    {
        return BankEntry{.source = std::span<const std::byte>(wav), .format = SoundFormat::Wav};
    }

    // A ReadCallback over `data`, which the test keeps alive.
    ReadCallback callbackOver(const std::span<const std::byte> data)
    {
        const auto position = std::make_shared<size_t>(0);
        return ReadCallback{
            .read =
                [data, position](const std::span<std::byte> out)
            {
                const size_t count = std::min(out.size(), data.size() - *position);
                std::memcpy(out.data(), data.data() + *position, count);
                *position += count;
                return count;
            },
            .seek =
                [data, position](const uint64_t offset)
            {
                if (offset > data.size())
                {
                    return false;
                }
                *position = static_cast<size_t>(offset);
                return true;
            }};
    }

    bool waitUntil(const std::function<bool()> &condition)
    {
        const auto deadline = std::chrono::steady_clock::now() + kTimeout;
        while (!condition())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }

    class BankStoreTest : public ::testing::Test
    {
    protected:
        static constexpr uint32_t kStreamFrames = 4800;

        void makeStore(const size_t budget, const uint32_t queueCapacity = 16)
        {
            // A test may call this twice; the store goes before the mixer and worker it uses.
            store_.reset();
            mixer_.reset();
            worker_.reset();
            worker_ = std::move(*Worker::create());
            mixer_ = std::make_unique<Mixer>(MixerDesc{.busCount = 1, .maxVoices = 4, .queueCapacity = queueCapacity});
            store_ = std::make_unique<BankStore>(*worker_, *mixer_, budget, kStreamFrames);
        }

        // Submits `entries` and returns once the load has finished, loaded or failed.
        BankLoad loadAndWait(const std::vector<BankEntry> &entries)
        {
            const auto loaded = store_->load(entries);
            EXPECT_TRUE(loaded.has_value());
            if (!loaded)
            {
                return {};
            }
            EXPECT_TRUE(waitUntil(
                [&]
                {
                    worker_->runCompleted();
                    const auto state = store_->state(loaded->bank);
                    return !state || *state != BankState::Loading;
                }));
            return *loaded;
        }

        void waitForJobsDone()
        {
            bool done = false;
            worker_->submit(testJobs_, [] {}, [&done] { done = true; });
            EXPECT_TRUE(waitUntil(
                [&]
                {
                    worker_->runCompleted();
                    return done;
                }));
        }

        // Lets the audio thread's work happen: applies queued commands and collects the events.
        std::vector<MixerEvent> renderAndReceive()
        {
            std::vector<float> output(2 * 64);
            mixer_->render(output);
            std::vector<MixerEvent> events;
            MixerEvent event;
            while (mixer_->receive(event))
            {
                events.push_back(event);
            }
            return events;
        }

        // Unloads, and runs the mixer so it releases the bank, as the device does each frame.
        void unloadAndRelease(const Handle<Bank> bank, const uint64_t bankId)
        {
            store_->unload(bank);
            for (const MixerEvent &event : renderAndReceive())
            {
                if (const auto *released = std::get_if<BankReleased>(&event); released != nullptr)
                {
                    EXPECT_EQ(released->bankId, bankId);
                    store_->onBankReleased(released->bankId);
                }
            }
        }

        ngen::ErrorCode loadError(const BankLoad &loaded) const
        {
            const auto state = store_->state(loaded.bank);
            return state ? ErrorCode::Internal : state.error().code;
        }

        // Declared in this order so the store is destroyed first, freeing its banks while the worker and
        // mixer it uses are alive, and the test's own jobs' owner last, once the worker is gone.
        JobOwner testJobs_;
        std::unique_ptr<Worker> worker_;
        std::unique_ptr<Mixer> mixer_;
        std::unique_ptr<BankStore> store_;
    };

    constexpr size_t kBigBudget = 1U << 24;
} // namespace

TEST_F(BankStoreTest, Load_Mono441WavBecomesReadyAsResident48kSound)
{
    makeStore(kBigBudget);
    const auto wav = makeWav(44100, 1, 44100);

    const BankLoad loaded = loadAndWait({wavEntry(wav)});

    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    ASSERT_EQ(loaded.sounds.size(), 1U);
    const SoundInfo *info = store_->sound(loaded.sounds[0]);
    ASSERT_NE(info, nullptr);
    const auto *resident = std::get_if<ResidentSound>(&info->source);
    ASSERT_NE(resident, nullptr);
    EXPECT_EQ(resident->frameCount, 48000U);
    EXPECT_EQ(resident->channels, 1U);
}

TEST_F(BankStoreTest, Load_SoundsAreInEntryOrderWithTheEntrySettings)
{
    makeStore(kBigBudget);
    const auto first = makeWav(48000, 1, 100);
    const auto second = makeWav(48000, 2, 200);
    BankEntry a = wavEntry(first);
    a.bus = BusId{0};
    a.volume = 0.5F;
    a.maxConcurrent = 3;
    a.onLimit = LimitPolicy::Ignore;
    a.priority = 7;
    a.looping = true;
    const BankEntry b = wavEntry(second);

    const BankLoad loaded = loadAndWait({a, b});

    ASSERT_EQ(loaded.sounds.size(), 2U);
    const SoundInfo *infoA = store_->sound(loaded.sounds[0]);
    const SoundInfo *infoB = store_->sound(loaded.sounds[1]);
    ASSERT_NE(infoA, nullptr);
    ASSERT_NE(infoB, nullptr);
    EXPECT_EQ(std::get<ResidentSound>(infoA->source).frameCount, 100U);
    EXPECT_EQ(std::get<ResidentSound>(infoB->source).frameCount, 200U);
    EXPECT_EQ(std::get<ResidentSound>(infoB->source).channels, 2U);
    EXPECT_EQ(infoA->volume, 0.5F);
    EXPECT_EQ(infoA->maxConcurrent, 3U);
    EXPECT_EQ(infoA->onLimit, LimitPolicy::Ignore);
    EXPECT_EQ(infoA->priority, 7);
    EXPECT_TRUE(infoA->looping);
    EXPECT_EQ(infoA->bankId, infoB->bankId);
    EXPECT_NE(infoA->soundId, infoB->soundId);
}

TEST_F(BankStoreTest, Load_MoreThanTwoChannelsAreDownmixedToStereo)
{
    makeStore(kBigBudget);
    const auto wav = makeWav(48000, 6, 500);

    const BankLoad loaded = loadAndWait({wavEntry(wav)});

    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    const auto &resident = std::get<ResidentSound>(store_->sound(loaded.sounds[0])->source);
    EXPECT_EQ(resident.channels, 2U);
    EXPECT_EQ(resident.frameCount, 500U);
}

TEST_F(BankStoreTest, Load_MoreThanTwoChannelsFromAReadCallbackAreDownmixedToStereo)
{
    makeStore(kBigBudget);
    const auto wav = makeWav(48000, 6, 500);

    const BankLoad loaded = loadAndWait({BankEntry{.source = callbackOver(wav), .format = SoundFormat::Wav}});

    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    const auto &resident = std::get<ResidentSound>(store_->sound(loaded.sounds[0])->source);
    EXPECT_EQ(resident.channels, 2U);
    EXPECT_EQ(resident.frameCount, 500U);
}

TEST_F(BankStoreTest, Load_Mp3AndOggDecodeToResidentSounds)
{
    makeStore(kBigBudget);

    const BankLoad loaded = loadAndWait({BankEntry{.source = test::mp3Sine(), .format = SoundFormat::Mp3},
                                         BankEntry{.source = test::oggSine(), .format = SoundFormat::OggVorbis}});

    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    // 0.2 s at 48 kHz; the MP3 pads its ends a little.
    const auto &mp3 = std::get<ResidentSound>(store_->sound(loaded.sounds[0])->source);
    const auto &ogg = std::get<ResidentSound>(store_->sound(loaded.sounds[1])->source);
    EXPECT_NEAR(static_cast<double>(mp3.frameCount), 9600.0, 2500.0);
    EXPECT_EQ(mp3.channels, 1U);
    EXPECT_NEAR(static_cast<double>(ogg.frameCount), 9600.0, 100.0);
    EXPECT_EQ(ogg.channels, 1U);
    float peak = 0.0F;
    for (uint64_t i = 0; i < ogg.frameCount; ++i)
    {
        peak = std::max(peak, std::abs(ogg.frames[i]));
    }
    EXPECT_GT(peak, 0.1F);
}

TEST_F(BankStoreTest, Load_ResidentSoundFromAReadCallbackDecodes)
{
    makeStore(kBigBudget);
    const auto wav = makeWav(48000, 1, 1000);

    const BankLoad loaded = loadAndWait({BankEntry{.source = callbackOver(wav), .format = SoundFormat::Wav}});

    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    EXPECT_EQ(std::get<ResidentSound>(store_->sound(loaded.sounds[0])->source).frameCount, 1000U);
}

TEST_F(BankStoreTest, Load_RejectsInvalidEntriesNamingTheEntry)
{
    makeStore(kBigBudget);
    const auto wav = makeWav(48000, 1, 100);
    const BankEntry good = wavEntry(wav);
    BankEntry emptyMemory = good;
    emptyMemory.source = std::span<const std::byte>();
    BankEntry noRead = good;
    noRead.source = ReadCallback{.read = nullptr, .seek = [](uint64_t) { return true; }};
    BankEntry noSeek = good;
    noSeek.source = ReadCallback{.read = [](std::span<std::byte>) { return size_t{0}; }, .seek = nullptr};
    BankEntry negative = good;
    negative.volume = -0.1F;

    const auto none = store_->load(std::vector<BankEntry>{});
    ASSERT_FALSE(none.has_value());
    EXPECT_EQ(none.error().code, ErrorCode::InvalidArgument);

    for (const BankEntry &bad : {emptyMemory, noRead, noSeek, negative})
    {
        const auto result = store_->load(std::vector<BankEntry>{good, bad});
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ErrorCode::InvalidArgument);
        EXPECT_NE(result.error().message.find("entry 1"), std::string::npos) << result.error().message;
    }
}

TEST_F(BankStoreTest, Load_StereoWavCountsItsPcmBytesAgainstTheBudget)
{
    const auto wav = makeWav(48000, 2, 1000); // 1000 frames x 2 channels x 4 bytes = 8000

    makeStore(7999);
    const BankLoad tooBig = loadAndWait({wavEntry(wav)});
    EXPECT_EQ(loadError(tooBig), ErrorCode::OutOfMemory);

    makeStore(8000);
    const BankLoad fits = loadAndWait({wavEntry(wav)});
    EXPECT_EQ(*store_->state(fits.bank), BankState::Ready);
}

TEST_F(BankStoreTest, Load_AFailedBankFreesWhatItTook)
{
    makeStore(7999);
    const auto big = makeWav(48000, 2, 1000);
    const auto small = makeWav(48000, 1, 1000); // 4000 bytes

    const BankLoad failed = loadAndWait({wavEntry(big)});
    ASSERT_EQ(loadError(failed), ErrorCode::OutOfMemory);
    const BankLoad fits = loadAndWait({wavEntry(small)});

    EXPECT_EQ(*store_->state(fits.bank), BankState::Ready);
}

TEST_F(BankStoreTest, Load_AnEarlierEntrysMemoryIsFreedWhenALaterOneFails)
{
    makeStore(8000);
    const auto first = makeWav(48000, 1, 1000); // 4000 bytes
    const auto second = makeWav(48000, 2, 1000); // 8000 bytes: with the first, over the budget
    const auto third = makeWav(48000, 2, 1000);

    const BankLoad failed = loadAndWait({wavEntry(first), wavEntry(second)});
    ASSERT_EQ(loadError(failed), ErrorCode::OutOfMemory);
    const BankLoad fits = loadAndWait({wavEntry(third)});

    EXPECT_EQ(*store_->state(fits.bank), BankState::Ready);
}

TEST_F(BankStoreTest, Load_ACorruptEntryFailsTheBankNamingTheEntryAndTheCall)
{
    makeStore(kBigBudget);
    const auto wav = makeWav(48000, 1, 100);
    const std::vector<std::byte> garbage(64, std::byte{0x5A});

    const BankLoad loaded = loadAndWait({wavEntry(wav), wavEntry(garbage)});

    const auto state = store_->state(loaded.bank);
    ASSERT_FALSE(state.has_value());
    EXPECT_NE(state.error().message.find("entry 1"), std::string::npos) << state.error().message;
    EXPECT_NE(state.error().message.find("ma_decoder_init"), std::string::npos) << state.error().message;
    // The call's result: its description after " failed: " and the code in brackets.
    EXPECT_NE(state.error().message.find(" failed: "), std::string::npos) << state.error().message;
    EXPECT_NE(state.error().message.find("("), std::string::npos) << state.error().message;
    EXPECT_NE(state.error().message.find(")"), std::string::npos) << state.error().message;
    EXPECT_EQ(store_->sound(loaded.sounds[0]), nullptr);
}

TEST_F(BankStoreTest, State_IsInvalidArgumentForNullAndStaleHandles)
{
    makeStore(kBigBudget);
    const auto wav = makeWav(48000, 1, 100);
    const BankLoad loaded = loadAndWait({wavEntry(wav)});
    store_->unload(loaded.bank);

    const auto null = store_->state(Handle<Bank>{});
    const auto stale = store_->state(loaded.bank);

    ASSERT_FALSE(null.has_value());
    EXPECT_EQ(null.error().code, ErrorCode::InvalidArgument);
    ASSERT_FALSE(stale.has_value());
    EXPECT_EQ(stale.error().code, ErrorCode::InvalidArgument);
    store_->unload(loaded.bank); // ignored
    store_->unload(Handle<Bank>{});
}

TEST_F(BankStoreTest, Unload_StalesHandlesAtOnceAndCountsMemoryUntilReleased)
{
    makeStore(8000);
    const auto wav = makeWav(48000, 2, 1000);
    const BankLoad loaded = loadAndWait({wavEntry(wav)});
    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    const uint64_t bankId = store_->sound(loaded.sounds[0])->bankId;

    store_->unload(loaded.bank);

    EXPECT_EQ(store_->state(loaded.bank).error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(store_->sound(loaded.sounds[0]), nullptr);
    // Still counted: the mixer hasn't released it, so an equal bank doesn't fit.
    const BankLoad blocked = loadAndWait({wavEntry(wav)});
    EXPECT_EQ(loadError(blocked), ErrorCode::OutOfMemory);

    // The mixer applies ReleaseBank and reports it.
    bool released = false;
    for (const MixerEvent &event : renderAndReceive())
    {
        if (const auto *e = std::get_if<BankReleased>(&event))
        {
            EXPECT_EQ(e->bankId, bankId);
            store_->onBankReleased(e->bankId);
            released = true;
        }
    }
    ASSERT_TRUE(released);
    const BankLoad fits = loadAndWait({wavEntry(wav)});
    EXPECT_EQ(*store_->state(fits.bank), BankState::Ready);
}

TEST_F(BankStoreTest, Unload_WithAFullMixerQueueKeepsTheMemoryUntilRetryReleasesSendsIt)
{
    makeStore(8000, 2);
    const auto wav = makeWav(48000, 2, 1000);
    const BankLoad loaded = loadAndWait({wavEntry(wav)});
    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    const uint64_t bankId = store_->sound(loaded.sounds[0])->bankId;
    ASSERT_TRUE(mixer_->send(SetMasterVolume{.volume = 1.0F}));
    ASSERT_TRUE(mixer_->send(SetMasterVolume{.volume = 1.0F}));
    ASSERT_FALSE(mixer_->send(SetMasterVolume{.volume = 1.0F})); // the queue is full

    store_->unload(loaded.bank);
    store_->retryReleases(); // still full: rejected again

    // The release never reached the mixer, so the audio thread reports nothing and the memory stays.
    EXPECT_TRUE(renderAndReceive().empty());
    EXPECT_EQ(loadError(loadAndWait({wavEntry(wav)})), ErrorCode::OutOfMemory);

    store_->retryReleases(); // the render emptied the queue: accepted
    const std::vector<MixerEvent> events = renderAndReceive();
    ASSERT_EQ(events.size(), 1U);
    EXPECT_EQ(std::get<BankReleased>(events[0]), BankReleased{bankId});
    store_->onBankReleased(bankId);
    const BankLoad fits = loadAndWait({wavEntry(wav)});
    EXPECT_EQ(*store_->state(fits.bank), BankState::Ready);
}

TEST_F(BankStoreTest, Unload_WhileLoadingFreesItsMemoryAndNothingBecomesReady)
{
    makeStore(8000);
    const auto wav = makeWav(48000, 2, 1000);
    const auto loading = store_->load(std::vector<BankEntry>{wavEntry(wav)});
    ASSERT_TRUE(loading.has_value());

    store_->unload(loading->bank);
    waitForJobsDone(); // jobs run in order, so the load's completion has run too

    EXPECT_EQ(store_->state(loading->bank).error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(store_->sound(loading->sounds[0]), nullptr);
    // No release went to the mixer: it never knew the bank.
    EXPECT_TRUE(renderAndReceive().empty());
    const BankLoad fits = loadAndWait({wavEntry(wav)});
    EXPECT_EQ(*store_->state(fits.bank), BankState::Ready);
}

TEST_F(BankStoreTest, Load_StreamedOggFromAReadCallbackIsReadyWithItsFirstFramesBuffered)
{
    makeStore(kBigBudget);
    BankEntry entry{.source = callbackOver(test::oggSine()), .format = SoundFormat::OggVorbis, .streamed = true};
    entry.maxConcurrent = 5;

    const BankLoad loaded = loadAndWait({entry});

    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    const SoundInfo *info = store_->sound(loaded.sounds[0]);
    ASSERT_NE(info, nullptr);
    EXPECT_EQ(info->maxConcurrent, 1U); // one stream, one voice
    StreamBuffer *buffer = std::get<StreamBuffer *>(info->source);
    ASSERT_NE(buffer, nullptr);
    EXPECT_EQ(buffer->channels(), 1U);
    EXPECT_EQ(buffer->capacityFrames(), kStreamFrames);
    // The clip is longer than the buffer, so it is full before anything has read it.
    EXPECT_EQ(buffer->writableFrames(), 0U);
    std::vector<float> frames(1000);
    ASSERT_EQ(buffer->read(frames), 1000U);
    EXPECT_GT(*std::max_element(frames.begin(), frames.end()), 0.1F);
}

TEST_F(BankStoreTest, Stream_ALoopingStreamKeepsRefillingPastItsEnd)
{
    makeStore(kBigBudget);
    BankEntry entry{.source = callbackOver(test::oggSine()), .format = SoundFormat::OggVorbis, .streamed = true};
    entry.looping = true;
    const BankLoad loaded = loadAndWait({entry});
    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    StreamBuffer *buffer = std::get<StreamBuffer *>(store_->sound(loaded.sounds[0])->source);

    // The clip is about 9 600 frames; read four times that.
    uint64_t total = 0;
    std::vector<float> frames(512);
    const bool reached = waitUntil(
        [&]
        {
            total += buffer->read(frames);
            return total >= 40000;
        });

    EXPECT_TRUE(reached);
    EXPECT_FALSE(buffer->ended());
}

TEST_F(BankStoreTest, Stream_ANonLoopingStreamEndsAtTheEndOfItsSound)
{
    makeStore(kBigBudget);
    const BankLoad loaded =
        loadAndWait({BankEntry{.source = test::oggSine(), .format = SoundFormat::OggVorbis, .streamed = true}});
    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    StreamBuffer *buffer = std::get<StreamBuffer *>(store_->sound(loaded.sounds[0])->source);

    uint64_t total = 0;
    std::vector<float> frames(512);
    const bool ended = waitUntil(
        [&]
        {
            total += buffer->read(frames);
            return buffer->ended();
        });

    EXPECT_TRUE(ended);
    EXPECT_NEAR(static_cast<double>(total), 9600.0, 100.0);
}

TEST_F(BankStoreTest, Stream_CountsItsBufferBytesAgainstTheBudget)
{
    const size_t bufferBytes = kStreamFrames * kBytesPerFrame; // mono

    makeStore(bufferBytes - 1);
    const BankLoad tooBig =
        loadAndWait({BankEntry{.source = test::oggSine(), .format = SoundFormat::OggVorbis, .streamed = true}});
    EXPECT_EQ(loadError(tooBig), ErrorCode::OutOfMemory);

    makeStore(bufferBytes);
    const BankLoad fits =
        loadAndWait({BankEntry{.source = test::oggSine(), .format = SoundFormat::OggVorbis, .streamed = true}});
    EXPECT_EQ(*store_->state(fits.bank), BankState::Ready);
}

TEST_F(BankStoreTest, Unload_AStreamedBankIsRemovedFromTheWorkerAndFreedOnRelease)
{
    makeStore(kStreamFrames * kBytesPerFrame);
    const BankEntry entry{.source = test::oggSine(), .format = SoundFormat::OggVorbis, .streamed = true,
                          .looping = true};
    const BankLoad loaded = loadAndWait({entry});
    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    const uint64_t bankId = store_->sound(loaded.sounds[0])->bankId;
    // Let the worker run its refills while it is registered.
    std::this_thread::sleep_for(30ms);

    unloadAndRelease(loaded.bank, bankId);

    const BankLoad again = loadAndWait({entry});
    EXPECT_EQ(*store_->state(again.bank), BankState::Ready);
}

TEST_F(BankStoreTest, Load_AStreamedEntryPlaysOneVoiceStoppingTheOldestWhateverItsLimitSettings)
{
    makeStore(kBigBudget);
    BankEntry entry{.source = test::oggSine(), .format = SoundFormat::OggVorbis, .streamed = true};
    entry.onLimit = LimitPolicy::Ignore;

    const BankLoad loaded = loadAndWait({entry});

    ASSERT_EQ(*store_->state(loaded.bank), BankState::Ready);
    const SoundInfo *info = store_->sound(loaded.sounds[0]);
    ASSERT_NE(info, nullptr);
    EXPECT_EQ(info->maxConcurrent, 1U);
    EXPECT_EQ(info->onLimit, LimitPolicy::StopOldest);
}

TEST_F(BankStoreTest, Destroy_WhileALoadIsOnTheWorkerReturnsOnceItsWorkEndsAndRunsNoCompletion)
{
    makeStore(kBigBudget);
    const auto wav = makeWav(48000, 1, 1000);
    std::atomic<bool> readStarted{false};
    std::atomic<bool> release{false};
    std::atomic<bool> readReturned{false};

    // Another owner's job, finished before the load starts: its completion is pending.
    std::atomic<bool> otherRan{false};
    bool otherDone = false;
    worker_->submit(testJobs_, [&otherRan] { otherRan = true; }, [&otherDone] { otherDone = true; });
    ASSERT_TRUE(waitUntil([&otherRan] { return otherRan.load(); }));

    // A streamed load whose first read blocks until released. The token lives as long as any copy of
    // the source, so it shows whether the store freed the loading bank's stream.
    std::weak_ptr<int> sourceAlive;
    {
        const auto token = std::make_shared<int>(0);
        sourceAlive = token;
        ReadCallback blocking = callbackOver(wav);
        blocking.read = [inner = blocking.read, token, &readStarted, &release,
                         &readReturned](const std::span<std::byte> out)
        {
            if (!readStarted.exchange(true))
            {
                waitUntil([&release] { return release.load(); });
                readReturned = true;
            }
            return inner(out);
        };
        const BankEntry entry{.source = std::move(blocking), .format = SoundFormat::Wav, .streamed = true};
        ASSERT_TRUE(store_->load(std::vector<BankEntry>{entry}).has_value());
    }
    ASSERT_TRUE(waitUntil([&readStarted] { return readStarted.load(); }));

    // Ends the load's read only once the destructor has had time to begin waiting for it.
    std::thread releaser([&release] {
        std::this_thread::sleep_for(50ms);
        release = true;
    });
    store_.reset();
    EXPECT_TRUE(readReturned);
    EXPECT_TRUE(sourceAlive.expired()); // the loading bank was freed, its stream and decoder included
    EXPECT_FALSE(otherDone); // the destructor ran no completion

    // The load's completion would touch the destroyed store; only the other owner's runs.
    worker_->runCompleted();
    EXPECT_TRUE(otherDone);

    releaser.join();
}
