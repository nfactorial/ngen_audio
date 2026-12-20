// Spec: sound-bank. Behaviour changes go through it.
#include "bank/sound_stream.h"

#include <algorithm>
#include <utility>

namespace ngen::audio
{
    namespace
    {
        constexpr uint32_t kReadChunkFrames = 4096;
    } // namespace

    SoundStream::SoundStream(std::unique_ptr<SoundDecoder> decoder, const uint32_t bufferFrames, const bool looping)
        : decoder_(std::move(decoder)), buffer_(decoder_->channels(), bufferFrames), looping_(looping),
          scratch_(static_cast<size_t>(kReadChunkFrames) * decoder_->channels())
    {
    }

    void SoundStream::refill()
    {
        const uint32_t channels = buffer_.channels();
        // A looping sound that yields nothing straight after a seek to 0 has nothing to loop.
        bool justRewound = false;

        for (uint32_t writable = buffer_.writableFrames(); writable > 0; writable = buffer_.writableFrames())
        {
            const uint32_t wanted = std::min(writable, kReadChunkFrames);
            const auto read = decoder_->read(std::span<float>(scratch_.data(), static_cast<size_t>(wanted) * channels));
            if (!read)
            {
                buffer_.markEnded();
                return;
            }
            if (*read == 0)
            {
                if (!looping_ || justRewound || !decoder_->seekToStart())
                {
                    buffer_.markEnded();
                    return;
                }
                justRewound = true;
                continue;
            }
            justRewound = false;
            (void)buffer_.write(std::span<const float>(scratch_.data(), static_cast<size_t>(*read) * channels));
        }
    }
} // namespace ngen::audio
