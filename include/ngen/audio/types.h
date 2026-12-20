// Spec: audio-mixer. Behaviour changes go through it.
#pragma once

namespace ngen::audio
{
    // Tag for Handle<Voice>: one playing instance of a sound.
    struct Voice;

    // What a play does when its sound already has its limit of voices playing.
    enum class LimitPolicy
    {
        Ignore,       // the new play is dropped
        StopOldest,   // the sound's oldest voice is stolen
        StopQuietest, // the sound's quietest voice is stolen, the oldest on a tie
    };
} // namespace ngen::audio
