// Test helpers shared by the audio tests. Behaviour changes go through the spec of the thing under test.
#pragma once

#include <ngen/audio/bank.h>

#include <cstddef>
#include <span>

namespace ngen::audio::test
{
    // 0.2 s of a 440 Hz sine, mono: 9 600 frames at 48 kHz once decoded.
    std::span<const std::byte> oggSine();
    // The same sine at 44.1 kHz, mono: about 9 600 frames at 48 kHz once decoded.
    std::span<const std::byte> mp3Sine();

    // A ReadCallback over `data`, which the test keeps alive.
    ReadCallback callbackOver(std::span<const std::byte> data);
} // namespace ngen::audio::test
