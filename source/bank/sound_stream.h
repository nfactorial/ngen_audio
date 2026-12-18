// Spec: sound-bank. Behaviour changes go through it.
#pragma once

#include "bank/sound_decoder.h"
#include "mixer/stream_buffer.h"
#include "worker/refillable.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace ngen::audio
{
    // A streamed sound: its decoder and the StreamBuffer the mixer reads. The worker keeps the buffer
    // full through refill(); a looping stream seeks its decoder back to frame 0 at the end and keeps
    // writing, so it never ends, and any other stream marks the buffer ended at its end. A decode
    // failure ends the stream early, because refill() has nowhere to report it.
    class SoundStream final : public Refillable
    {
    public:
        SoundStream(std::unique_ptr<SoundDecoder> decoder, uint32_t bufferFrames, bool looping);

        void refill() override;

        [[nodiscard]] StreamBuffer &buffer()
        {
            return buffer_;
        }

    private:
        std::unique_ptr<SoundDecoder> decoder_;
        StreamBuffer buffer_;
        bool looping_;
        std::vector<float> scratch_; // one read's frames, so a refill allocates nothing
    };
} // namespace ngen::audio
