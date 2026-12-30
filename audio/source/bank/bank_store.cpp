// Spec: sound-bank. Behaviour changes go through it.
#include "bank/bank_store.h"

#include "bank/sound_stream.h"

#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace ngen::audio
{
    namespace
    {
        constexpr uint32_t kDecodeChunkFrames = 4096;

        // What the bank keeps of one entry: PCM for a resident sound, a stream for a streamed one.
        struct LoadedSound
        {
            std::vector<float> frames;
            std::unique_ptr<SoundStream> stream;
            uint32_t channels = 1;
        };

        Error outOfMemory(const size_t wanted, const size_t available)
        {
            return makeError(ErrorCode::OutOfMemory, "the memory budget is exceeded: " + std::to_string(wanted) +
                                                         " bytes wanted, " + std::to_string(available) + " free");
        }

        Error inEntry(const size_t index, Error error)
        {
            error.message = "load: entry " + std::to_string(index) + ": " + error.message;
            return error;
        }

        [[nodiscard]] std::expected<void, Error> validate(const std::span<const BankEntry> entries)
        {
            if (entries.empty())
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument, "load: a bank needs at least one entry"));
            }
            for (size_t i = 0; i < entries.size(); ++i)
            {
                const BankEntry &entry = entries[i];
                if (const auto *memory = std::get_if<std::span<const std::byte>>(&entry.source);
                    memory != nullptr && memory->empty())
                {
                    return std::unexpected(inEntry(i, makeError(ErrorCode::InvalidArgument, "the memory source is empty")));
                }
                if (const auto *callback = std::get_if<ReadCallback>(&entry.source);
                    callback != nullptr && (!callback->read || !callback->seek))
                {
                    return std::unexpected(inEntry(i, makeError(ErrorCode::InvalidArgument, "the ReadCallback needs read and seek")));
                }
                // Written so NaN fails too.
                if (!(std::isfinite(entry.volume) && entry.volume >= 0.0F))
                {
                    return std::unexpected(inEntry(i, makeError(ErrorCode::InvalidArgument, "the volume must be finite and 0 or more")));
                }
            }
            return {};
        }
    } // namespace

    // A bank's state. The worker's job writes `loaded`, `reservedBytes` and `result` while the bank is
    // Loading and the game thread leaves them alone until the job's onDone, or until the store's destructor has discarded the job; everything else is the
    // game thread's.
    struct BankStore::BankRecord
    {
        enum class Phase
        {
            Loading,
            Ready,
            Failed,
        };

        uint64_t id = 0;
        Phase phase = Phase::Loading;
        std::optional<Error> error; // set when Failed
        std::vector<Handle<Sound>> sounds;
        std::vector<SoundInfo> infos;
        std::vector<LoadedSound> loaded;
        size_t reservedBytes = 0;
        std::expected<void, Error> result;
        bool unloaded = false;
        bool streamsRegistered = false;
    };

    BankStore::BankStore(Worker &worker, Mixer &mixer, const size_t memoryBudget, const uint32_t streamBufferFrames)
        : worker_(worker), mixer_(mixer), budget_(memoryBudget), streamBufferFrames_(streamBufferFrames)
    {
    }

    BankStore::~BankStore()
    {
        // A load's job and completion refer to this store and its records.
        worker_.discard(jobs_);
        for (auto &[id, record] : records_)
        {
            if (record->streamsRegistered)
            {
                for (LoadedSound &sound : record->loaded)
                {
                    if (sound.stream)
                    {
                        worker_.removeRefillable(*sound.stream);
                    }
                }
            }
            // A bank still loading holds what its job reserved, as a Ready one does.
            budget_.release(record->reservedBytes);
        }
    }

    std::expected<BankLoad, Error> BankStore::load(const std::span<const BankEntry> entries)
    {
        if (auto valid = validate(entries); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }

        auto owned = std::make_unique<BankRecord>();
        BankRecord &record = *owned;
        record.id = nextBankId_++;
        for (const BankEntry &entry : entries)
        {
            record.infos.push_back(SoundInfo{
                .bus = entry.bus,
                .volume = entry.volume,
                // A streamed sound has one stream, so one voice: playing it again cuts the one playing.
                .maxConcurrent = entry.streamed ? 1U : entry.maxConcurrent,
                .onLimit = entry.streamed ? LimitPolicy::StopOldest : entry.onLimit,
                .priority = entry.priority,
                .looping = entry.looping,
                .soundId = nextSoundId_++,
                .bankId = record.id,
            });
            record.sounds.push_back(sounds_.insert(SoundRef{&record, record.sounds.size()}));
        }
        const Handle<Bank> bank = banks_.insert(&record);
        BankLoad loaded{.bank = bank, .sounds = record.sounds};
        records_.emplace(record.id, std::move(owned));

        worker_.submit(
            jobs_, [this, &record, copy = std::vector<BankEntry>(entries.begin(), entries.end())]
            { record.result = decodeBank(record, copy); },
            [this, &record] { finishLoad(record); });
        return loaded;
    }

    std::expected<BankState, Error> BankStore::state(const Handle<Bank> bank) const
    {
        const BankRecord *const *found = banks_.get(bank);
        if (found == nullptr)
        {
            return std::unexpected(makeError(ErrorCode::InvalidArgument, "state: the bank handle is null or stale"));
        }
        const BankRecord &record = **found;
        switch (record.phase)
        {
        case BankRecord::Phase::Loading:
            return BankState::Loading;
        case BankRecord::Phase::Ready:
            return BankState::Ready;
        case BankRecord::Phase::Failed:
            break;
        }
        return std::unexpected(*record.error);
    }

    void BankStore::unload(const Handle<Bank> bank)
    {
        BankRecord *const *found = banks_.get(bank);
        if (found == nullptr)
        {
            return;
        }
        BankRecord &record = **found;
        for (const Handle<Sound> sound : record.sounds)
        {
            (void)sounds_.remove(sound);
        }
        (void)banks_.remove(bank);
        record.unloaded = true;

        switch (record.phase)
        {
        case BankRecord::Phase::Loading:
            // finishLoad frees it, once the worker is done with it.
            break;
        case BankRecord::Phase::Failed:
            records_.erase(record.id); // a failed load holds no memory
            break;
        case BankRecord::Phase::Ready:
            // The stream goes before its memory does; the mixer may still read it until released.
            for (LoadedSound &sound : record.loaded)
            {
                if (sound.stream)
                {
                    worker_.removeRefillable(*sound.stream);
                }
            }
            record.streamsRegistered = false;
            sendRelease(record);
            break;
        }
    }

    const SoundInfo *BankStore::sound(const Handle<Sound> sound) const
    {
        const SoundRef *ref = sounds_.get(sound);
        if (ref == nullptr || ref->bank->phase != BankRecord::Phase::Ready)
        {
            return nullptr;
        }
        return &ref->bank->infos[ref->index];
    }

    void BankStore::onBankReleased(const uint64_t bankId)
    {
        const auto found = records_.find(bankId);
        if (found == records_.end() || !found->second->unloaded)
        {
            return;
        }
        std::erase(pendingReleases_, bankId);
        freeRecord(*found->second);
    }

    void BankStore::retryReleases()
    {
        std::erase_if(pendingReleases_,
                      [this](const uint64_t bankId) { return mixer_.send(ReleaseBank{.bankId = bankId}); });
    }

    void BankStore::takeStreamFailures(const StreamFailureCallback &callback)
    {
        // The callback may reach the game's sink, which may load a bank and rehash `records_`, so it runs
        // only after the scan.
        struct Failure
        {
            Handle<Sound> sound;
            size_t entryIndex;
            std::string reason;
        };
        std::vector<Failure> failures;
        for (auto &[id, record] : records_)
        {
            // A bank still loading belongs to its job; a failed one holds nothing.
            if (record->phase != BankRecord::Phase::Ready)
            {
                continue;
            }
            for (size_t i = 0; i < record->loaded.size(); ++i)
            {
                SoundStream *const stream = record->loaded[i].stream.get();
                if (stream == nullptr)
                {
                    continue;
                }
                if (const auto reason = stream->takeFailure())
                {
                    failures.push_back({record->sounds[i], i, *reason});
                }
            }
        }
        for (const Failure &failure : failures)
        {
            callback(failure.sound, failure.entryIndex, failure.reason);
        }
    }

    void BankStore::sendRelease(BankRecord &record)
    {
        if (!mixer_.send(ReleaseBank{.bankId = record.id}))
        {
            pendingReleases_.push_back(record.id);
        }
    }

    void BankStore::freeRecord(BankRecord &record)
    {
        budget_.release(record.reservedBytes);
        records_.erase(record.id); // destroys `record`
    }

    // Worker thread.
    std::expected<void, Error> BankStore::decodeBank(BankRecord &record, const std::vector<BankEntry> &entries)
    {
        record.loaded.resize(entries.size());
        for (size_t i = 0; i < entries.size(); ++i)
        {
            auto decoded = decodeEntry(record, i, entries[i]);
            if (!decoded)
            {
                // Nothing of a failed bank stays, in memory or in the budget.
                record.loaded.clear();
                budget_.release(record.reservedBytes);
                record.reservedBytes = 0;
                return std::unexpected(inEntry(i, std::move(decoded.error())));
            }
        }
        return {};
    }

    // Worker thread. Fills record.loaded[index] from the entry.
    std::expected<void, Error> BankStore::decodeEntry(BankRecord &record, const size_t index, const BankEntry &entry)
    {
        auto opened = SoundDecoder::create(entry.source, entry.format);
        if (!opened)
        {
            return std::unexpected(std::move(opened.error()));
        }
        std::unique_ptr<SoundDecoder> decoder = std::move(*opened);
        LoadedSound &sound = record.loaded[index];
        sound.channels = decoder->channels();

        if (!entry.streamed)
        {
            return decodeResident(record, *decoder, sound.frames);
        }

        const size_t bytes = static_cast<size_t>(streamBufferFrames_) * sound.channels * sizeof(float);
        if (!reserve(record, bytes))
        {
            return std::unexpected(outOfMemory(bytes, budget_.free()));
        }
        sound.stream = std::make_unique<SoundStream>(std::move(decoder), streamBufferFrames_, entry.looping);
        // Not on the worker's list yet, so this is the only thread touching it: the first buffer is
        // full by the time the bank is Ready.
        sound.stream->refill();
        return {};
    }

    // Worker thread. Counts each chunk against the budget before it keeps it, so a sound too big for
    // the budget fails without being decoded whole.
    std::expected<void, Error> BankStore::decodeResident(BankRecord &record, SoundDecoder &decoder,
                                                         std::vector<float> &frames)
    {
        const uint32_t channels = decoder.channels();
        const size_t frameBytes = static_cast<size_t>(channels) * sizeof(float);

        // Formats that know their length (not Ogg Vorbis) fail up front, and allocate once.
        size_t counted = 0;
        if (const uint64_t length = decoder.lengthFrames(); length > 0)
        {
            counted = static_cast<size_t>(length) * frameBytes;
            if (!reserve(record, counted))
            {
                return std::unexpected(outOfMemory(counted, budget_.free()));
            }
            frames.reserve(static_cast<size_t>(length) * channels);
        }

        std::vector<float> chunk(static_cast<size_t>(kDecodeChunkFrames) * channels);
        for (;;)
        {
            const auto read = decoder.read(chunk);
            if (!read)
            {
                return std::unexpected(std::move(read.error()));
            }
            if (*read == 0)
            {
                break;
            }
            const size_t needed = (frames.size() / channels + *read) * frameBytes;
            if (needed > counted)
            {
                if (!reserve(record, needed - counted))
                {
                    return std::unexpected(outOfMemory(needed - counted, budget_.free()));
                }
                counted = needed;
            }
            frames.insert(frames.end(), chunk.begin(), chunk.begin() + static_cast<size_t>(*read) * channels);
        }

        // Chunked growth can leave capacity the budget doesn't count.
        frames.shrink_to_fit();

        // The length was an estimate that decoding came in under.
        if (const size_t actual = frames.size() * sizeof(float); counted > actual)
        {
            budget_.release(counted - actual);
            record.reservedBytes -= counted - actual;
        }
        return {};
    }

    // Worker thread.
    bool BankStore::reserve(BankRecord &record, const size_t bytes)
    {
        if (!budget_.tryReserve(bytes))
        {
            return false;
        }
        record.reservedBytes += bytes;
        return true;
    }

    // Game thread, once the job is done.
    void BankStore::finishLoad(BankRecord &record)
    {
        if (!record.result)
        {
            if (record.unloaded)
            {
                records_.erase(record.id);
            }
            else
            {
                record.phase = BankRecord::Phase::Failed;
                record.error = record.result.error();
            }
            return;
        }
        if (record.unloaded)
        {
            freeRecord(record);
            return;
        }

        for (size_t i = 0; i < record.loaded.size(); ++i)
        {
            LoadedSound &sound = record.loaded[i];
            if (sound.stream)
            {
                record.infos[i].source = &sound.stream->buffer();
                worker_.addRefillable(*sound.stream);
            }
            else
            {
                record.infos[i].source = ResidentSound{sound.frames.data(), sound.channels, sound.frames.size() / sound.channels};
            }
        }
        record.streamsRegistered = true;
        record.phase = BankRecord::Phase::Ready;
    }
} // namespace ngen::audio
