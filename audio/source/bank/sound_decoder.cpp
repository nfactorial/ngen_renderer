// Spec: sound-bank. Behaviour changes go through it.
#include "bank/sound_decoder.h"
#include "mixer/mixer.h"

#include "miniaudio.h"
#include "miniaudio_error.h"

#include <algorithm>
#include <string>
#include <utility>

namespace ngen::audio
{
    namespace
    {
        ma_encoding_format encodingOf(const SoundFormat format)
        {
            switch (format)
            {
            case SoundFormat::Wav:
                return ma_encoding_format_wav;
            case SoundFormat::OggVorbis:
                return ma_encoding_format_vorbis;
            case SoundFormat::Mp3:
                return ma_encoding_format_mp3;
            }
            return ma_encoding_format_unknown;
        }

    } // namespace

    struct SoundDecoder::Impl
    {
        // ma_decoder points into itself and at this object (its callbacks' user data), so it never moves.
        ma_decoder decoder{};
        ReadCallback callback;
        uint64_t position = 0; // where the callback source is, as miniaudio's relative seeks need it
        bool initialised = false;

        static ma_result onRead(ma_decoder *const decoder, void *const buffer, const size_t bytesToRead,
                                size_t *const bytesRead)
        {
            auto &self = *static_cast<Impl *>(decoder->pUserData);
            *bytesRead = self.callback.read(std::span<std::byte>(static_cast<std::byte *>(buffer), bytesToRead));
            self.position += *bytesRead;
            // Some backends (stb_vorbis) retry a read that returns nothing for ever unless told it is the end.
            return *bytesRead == 0 && bytesToRead > 0 ? MA_AT_END : MA_SUCCESS;
        }

        static ma_result onSeek(ma_decoder *const decoder, const ma_int64 offset, const ma_seek_origin origin)
        {
            auto &self = *static_cast<Impl *>(decoder->pUserData);
            // The callback only seeks to absolute offsets, so a seek from the end can't be answered.
            if (origin == ma_seek_origin_end)
            {
                return MA_NOT_IMPLEMENTED;
            }
            const auto base = origin == ma_seek_origin_current ? static_cast<ma_int64>(self.position) : 0;
            if (base + offset < 0 || !self.callback.seek(static_cast<uint64_t>(base + offset)))
            {
                return MA_ERROR;
            }
            self.position = static_cast<uint64_t>(base + offset);
            return MA_SUCCESS;
        }

        Impl() = default;
        Impl(const Impl &) = delete;
        Impl &operator=(const Impl &) = delete;

        ~Impl()
        {
            if (initialised)
            {
                ma_decoder_uninit(&decoder);
            }
        }

        [[nodiscard]] std::expected<void, Error> init(const SoundData &source, const SoundFormat format,
                                                      const ma_uint32 channels)
        {
            ma_decoder_config config = ma_decoder_config_init(ma_format_f32, channels, kSampleRate);
            config.encodingFormat = encodingOf(format);

            ma_result result;
            if (const auto *memory = std::get_if<std::span<const std::byte>>(&source))
            {
                result = ma_decoder_init_memory(memory->data(), memory->size(), &config, &decoder);
            }
            else
            {
                callback = std::get<ReadCallback>(source);
                // Each init reads from the start, and the second one of a downmix follows a first that read.
                position = 0;
                if (!callback.seek(0))
                {
                    return std::unexpected(makeError(ErrorCode::Internal, "ReadCallback seek to offset 0 failed"));
                }
                result = ma_decoder_init(onRead, onSeek, this, &config, &decoder);
            }
            if (result != MA_SUCCESS)
            {
                return std::unexpected(maError("ma_decoder_init", result));
            }
            initialised = true;
            return {};
        }

        void uninit()
        {
            if (initialised)
            {
                ma_decoder_uninit(&decoder);
                initialised = false;
            }
        }
    };

    std::expected<std::unique_ptr<SoundDecoder>, Error> SoundDecoder::create(const SoundData &source,
                                                                           const SoundFormat format)
    {
        auto impl = std::make_unique<Impl>();
        // Channels 0 keeps the file's own count, which says whether it needs the downmix below.
        if (auto opened = impl->init(source, format, 0); !opened)
        {
            return std::unexpected(std::move(opened.error()));
        }
        if (impl->decoder.outputChannels > 2)
        {
            impl->uninit();
            if (auto opened = impl->init(source, format, 2); !opened)
            {
                return std::unexpected(std::move(opened.error()));
            }
        }
        return std::unique_ptr<SoundDecoder>(new SoundDecoder(std::move(impl)));
    }

    SoundDecoder::SoundDecoder(std::unique_ptr<Impl> impl) : impl_(std::move(impl))
    {
    }

    SoundDecoder::~SoundDecoder() = default;

    uint32_t SoundDecoder::channels() const
    {
        return impl_->decoder.outputChannels;
    }

    uint64_t SoundDecoder::lengthFrames() const
    {
        ma_uint64 length = 0;
        if (ma_decoder_get_length_in_pcm_frames(&impl_->decoder, &length) != MA_SUCCESS)
        {
            return 0;
        }
        return length;
    }

    std::expected<uint32_t, Error> SoundDecoder::read(const std::span<float> samples)
    {
        ma_uint64 framesRead = 0;
        const ma_result result =
            ma_decoder_read_pcm_frames(&impl_->decoder, samples.data(), samples.size() / channels(), &framesRead);
        if (result != MA_SUCCESS && result != MA_AT_END)
        {
            return std::unexpected(maError("ma_decoder_read_pcm_frames", result));
        }
        return static_cast<uint32_t>(framesRead);
    }

    std::expected<void, Error> SoundDecoder::seekToStart()
    {
        const ma_result result = ma_decoder_seek_to_pcm_frame(&impl_->decoder, 0);
        if (result != MA_SUCCESS)
        {
            return std::unexpected(maError("ma_decoder_seek_to_pcm_frame", result));
        }
        return {};
    }
} // namespace ngen::audio
