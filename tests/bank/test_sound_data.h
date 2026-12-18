// Spec: sound-bank. Behaviour changes go through it.
#pragma once

#include <cstddef>
#include <span>

namespace ngen::audio::test
{
    // 0.2 s of a 440 Hz sine, mono: 9 600 frames at 48 kHz once decoded.
    std::span<const std::byte> oggSine();
    // The same sine at 44.1 kHz, mono: about 9 600 frames at 48 kHz once decoded.
    std::span<const std::byte> mp3Sine();
} // namespace ngen::audio::test
