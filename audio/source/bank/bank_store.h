// Spec: sound-bank. Behaviour changes go through it.
#pragma once

#include "bank/memory_budget.h"
#include "bank/sound_decoder.h"
#include "mixer/mixer.h"
#include "mixer/voice.h"
#include "worker/worker.h"

#include <ngen/audio/bank.h>
#include <ngen/error.h>
#include <ngen/handle.h>

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace ngen::audio
{
    // A sound of a Ready bank, as the device plays it.
    struct SoundInfo
    {
        SoundSource source; // for the mixer
        BusId bus;
        float volume = 1.0F;
        uint32_t maxConcurrent = 0; // 0 means no limit; 1 for a streamed sound
        LimitPolicy onLimit = LimitPolicy::StopOldest; // always StopOldest for a streamed sound
        int32_t priority = 0;
        bool looping = false;
        uint64_t soundId = 0;
        uint64_t bankId = 0;
    };

    // Owns every bank and its sounds: their decoded memory and streams, and the memory budget. Runs on
    // the game thread, decoding on the worker and releasing through the mixer. Each load is new:
    // nothing is shared between banks.
    class BankStore
    {
    public:
        // Streams are given `streamBufferFrames` of buffer each.
        BankStore(Worker &worker, Mixer &mixer, size_t memoryBudget, uint32_t streamBufferFrames);

        // Discards its loads still on the worker, waiting for one in progress, then frees every bank,
        // one still loading included. The mixer must no longer read any of it, so the audio thread is
        // stopped first.
        ~BankStore();
        BankStore(const BankStore &) = delete;
        BankStore &operator=(const BankStore &) = delete;

        // Validates the entries and submits the load. Bus indices are the caller's to check.
        [[nodiscard]] std::expected<BankLoad, Error> load(std::span<const BankEntry> entries);

        // Loading or Ready; the load's error once it failed; InvalidArgument for a null or stale handle.
        [[nodiscard]] std::expected<BankState, Error> state(Handle<Bank> bank) const;

        // The bank and its sounds' handles are stale at once; a null or stale handle is ignored.
        void unload(Handle<Bank> bank);

        // The sound of a Ready bank; nullptr otherwise.
        [[nodiscard]] const SoundInfo *sound(Handle<Sound> sound) const;

        // The mixer has let go of the bank: frees its memory.
        void onBankReleased(uint64_t bankId);

        // Sends ReleaseBank again for each unloaded bank whose send the mixer rejected; once a frame.
        void retryReleases();

        // Calls `callback` once for each stream of a Ready bank that ended early since the last call, with
        // the sound's handle (stale once its bank is unloaded), its entry index and the reason. A stream
        // is reported once, however often this is called.
        using StreamFailureCallback = std::function<void(Handle<Sound>, size_t entryIndex, const std::string &reason)>;
        void takeStreamFailures(const StreamFailureCallback &callback);

    private:
        struct BankRecord;
        struct SoundRef
        {
            BankRecord *bank = nullptr;
            size_t index = 0;
        };

        [[nodiscard]] std::expected<void, Error> decodeBank(BankRecord &record, const std::vector<BankEntry> &entries);
        [[nodiscard]] std::expected<void, Error> decodeEntry(BankRecord &record, size_t index,
                                                           const BankEntry &entry);
        [[nodiscard]] std::expected<void, Error> decodeResident(BankRecord &record, SoundDecoder &decoder,
                                                                std::vector<float> &frames);
        [[nodiscard]] bool reserve(BankRecord &record, size_t bytes);
        void finishLoad(BankRecord &record);
        void freeRecord(BankRecord &record);
        void sendRelease(BankRecord &record);

        Worker &worker_;
        Mixer &mixer_;
        MemoryBudget budget_;
        uint32_t streamBufferFrames_;

        HandlePool<Bank, BankRecord *> banks_;
        HandlePool<Sound, SoundRef> sounds_;
        std::unordered_map<uint64_t, std::unique_ptr<BankRecord>> records_; // by bank id
        std::vector<uint64_t> pendingReleases_; // unloaded banks the mixer hasn't accepted ReleaseBank for
        uint64_t nextBankId_ = 1;
        uint64_t nextSoundId_ = 1;
        JobOwner jobs_; // the loads' jobs on the worker
    };
} // namespace ngen::audio
