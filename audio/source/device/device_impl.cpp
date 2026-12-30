// Spec: audio-device. Behaviour changes go through it.
#include "device/device_impl.h"

#include "mixer/vec3_math.h"

#include <cmath>
#include <string>
#include <utility>

namespace ngen::audio
{
    namespace
    {
        // The bank's Tunables default: half a second of each stream buffered.
        constexpr uint32_t kStreamBufferFrames = 24000;

        // Commands the game thread can queue between two blocks of output. The mixer's event queue
        // grows with it, so it is generous without being large.
        constexpr uint32_t kCommandQueueCapacity = 1024;

        [[nodiscard]] bool isFinite(const Vec3 &v)
        {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }

        // Why a spatial play's values are invalid, or nullptr when they are fine.
        [[nodiscard]] const char *spatialProblem(const SpatialParams &spatial)
        {
            if (!isFinite(spatial.position))
            {
                return "play: the spatial position is not finite";
            }
            if (!std::isfinite(spatial.minDistance) || !std::isfinite(spatial.maxDistance))
            {
                return "play: the spatial minDistance or maxDistance is not finite";
            }
            if (spatial.minDistance <= 0.0F)
            {
                return "play: the spatial minDistance must be above 0";
            }
            if (spatial.maxDistance <= spatial.minDistance)
            {
                return "play: the spatial maxDistance must be above minDistance";
            }
            return nullptr;
        }

        // Why a listener is invalid, or nullptr when it is fine.
        [[nodiscard]] const char *listenerProblem(const Listener &listener)
        {
            if (!isFinite(listener.position) || !isFinite(listener.forward) || !isFinite(listener.up))
            {
                return "setListener: the position, forward or up is not finite";
            }
            // The right axis as the mixer derives it, in float: a forward or up so small its square
            // underflows, or so large it overflows, leaves no usable axis just as a zero one does.
            // |forward x up| < 1e-6 |forward| |up| is the parallel case, with forward normalised.
            const Vec3 right = cross(normalise(listener.forward), listener.up);
            const float rightLength = length(right);
            if (!std::isfinite(rightLength) || !(rightLength > 1e-6F * length(listener.up)))
            {
                return "setListener: forward or up has zero length (or is too small or large to use), or the two are "
                       "parallel";
            }
            return nullptr;
        }

        [[nodiscard]] std::expected<void, Error> validate(const AudioDeviceDesc &desc)
        {
            if (desc.buses.empty())
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument, "create: the device needs at least one bus"));
            }
            if (desc.maxVoices == 0)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument, "create: maxVoices must be at least 1"));
            }
            if (desc.memoryBudget == 0)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument, "create: memoryBudget must be above 0"));
            }
            return {};
        }
    } // namespace

    std::expected<std::unique_ptr<DeviceImpl>, Error> DeviceImpl::create(const AudioDeviceDesc &desc,
                                                                         std::unique_ptr<AudioBackend> backend)
    {
        if (auto valid = validate(desc); !valid)
        {
            return std::unexpected(std::move(valid.error()));
        }
        auto worker = Worker::create();
        if (!worker)
        {
            return std::unexpected(std::move(worker.error()));
        }
        auto impl = std::unique_ptr<DeviceImpl>(new DeviceImpl(desc, std::move(*worker), std::move(backend)));
        if (auto started = impl->backend_->start(impl->render_); !started)
        {
            return std::unexpected(std::move(started.error()));
        }
        return impl;
    }

    DeviceImpl::DeviceImpl(const AudioDeviceDesc &desc, std::unique_ptr<Worker> worker,
                           std::unique_ptr<AudioBackend> backend)
        : sink_(desc.messageSink), busCount_(static_cast<uint32_t>(desc.buses.size())), maxVoices_(desc.maxVoices),
          mixer_(MixerDesc{.busCount = busCount_, .maxVoices = maxVoices_, .queueCapacity = kCommandQueueCapacity}),
          worker_(std::move(worker)), banks_(*worker_, mixer_, desc.memoryBudget, kStreamBufferFrames),
          render_(mixer_), backend_(std::move(backend))
    {
    }

    DeviceImpl::~DeviceImpl()
    {
        // The members then go in reverse order: the banks, then the worker, then the mixer.
        backend_->stop();
    }

    std::expected<BankLoad, Error> DeviceImpl::loadBank(const std::span<const BankEntry> entries)
    {
        for (size_t i = 0; i < entries.size(); ++i)
        {
            if (entries[i].bus.index >= busCount_)
            {
                return std::unexpected(makeError(ErrorCode::InvalidArgument,
                                                 "loadBank: entry " + std::to_string(i) + ": bus " +
                                                     std::to_string(entries[i].bus.index) + " is not one of the " +
                                                     std::to_string(busCount_) + " buses"));
            }
        }
        return banks_.load(entries);
    }

    void DeviceImpl::unloadBank(const Handle<Bank> bank)
    {
        banks_.unload(bank);
    }

    std::expected<BankState, Error> DeviceImpl::bankState(const Handle<Bank> bank) const
    {
        return banks_.state(bank);
    }

    Handle<Voice> DeviceImpl::play(const Handle<Sound> sound, const PlayParams &params)
    {
        if (!std::isfinite(params.volume) || !std::isfinite(params.pitch) || !std::isfinite(params.pan))
        {
            report(Severity::Warning, "play: the volume, pitch or pan is not finite");
            return {};
        }
        if (params.spatial)
        {
            if (const char *const problem = spatialProblem(*params.spatial))
            {
                report(Severity::Warning, problem);
                return {};
            }
        }
        const SoundInfo *info = banks_.sound(sound);
        if (info == nullptr)
        {
            report(Severity::Warning, "play: the sound handle is null or stale, or its bank is not Ready");
            return {};
        }
        // Two finite volumes can multiply to infinity, and the mixer requires finite values.
        const float volume = info->volume * params.volume;
        if (!std::isfinite(volume))
        {
            report(Severity::Warning, "play: the entry's volume times the play's volume is not finite");
            return {};
        }
        // Each live handle ends once, so this bounds the events the mixer can have pending.
        if (voices_.size() >= size_t{2} * maxVoices_)
        {
            report(Severity::Warning, "play: every voice handle is in use (2 x maxVoices are live)");
            return {};
        }

        const Handle<Voice> voice = voices_.insert({});
        const SpatialParams spatial = params.spatial.value_or(SpatialParams{});
        const bool sent = mixer_.send(Play{
            .voice = voice,
            .source = info->source,
            .bus = info->bus.index,
            .soundId = info->soundId,
            .bankId = info->bankId,
            .volume = volume,
            .pitch = params.pitch,
            .pan = params.pan,
            .looping = info->looping,
            .priority = info->priority,
            .maxConcurrent = info->maxConcurrent,
            .onLimit = info->onLimit,
            .spatial = params.spatial.has_value(),
            .position = spatial.position,
            .minDistance = spatial.minDistance,
            .maxDistance = spatial.maxDistance,
        });
        if (!sent)
        {
            (void)voices_.remove(voice);
            report(Severity::Warning, "play: the mixer's command queue is full");
            return {};
        }
        return voice;
    }

    void DeviceImpl::stop(const Handle<Voice> voice)
    {
        if (isPlaying(voice))
        {
            sendControl("stop", Stop{voice});
        }
    }

    void DeviceImpl::setVolume(const Handle<Voice> voice, const float volume)
    {
        if (!std::isfinite(volume))
        {
            report(Severity::Warning, "setVolume: the volume is not finite");
        }
        else if (isPlaying(voice))
        {
            sendControl("setVolume", SetVolume{voice, volume});
        }
    }

    void DeviceImpl::setPitch(const Handle<Voice> voice, const float pitch)
    {
        if (!std::isfinite(pitch))
        {
            report(Severity::Warning, "setPitch: the pitch is not finite");
        }
        else if (isPlaying(voice))
        {
            sendControl("setPitch", SetPitch{voice, pitch});
        }
    }

    void DeviceImpl::setPan(const Handle<Voice> voice, const float pan)
    {
        if (!std::isfinite(pan))
        {
            report(Severity::Warning, "setPan: the pan is not finite");
        }
        else if (isPlaying(voice))
        {
            sendControl("setPan", SetPan{voice, pan});
        }
    }

    void DeviceImpl::setPosition(const Handle<Voice> voice, const Vec3 position)
    {
        if (!isFinite(position))
        {
            report(Severity::Warning, "setPosition: the position is not finite");
        }
        else if (isPlaying(voice))
        {
            sendControl("setPosition", SetPosition{voice, position});
        }
    }

    void DeviceImpl::setListener(const Listener &listener)
    {
        if (const char *const problem = listenerProblem(listener))
        {
            report(Severity::Warning, problem);
        }
        else
        {
            sendControl("setListener", SetListener{listener});
        }
    }

    bool DeviceImpl::isPlaying(const Handle<Voice> voice) const
    {
        return voices_.get(voice) != nullptr;
    }

    void DeviceImpl::setBusVolume(const BusId bus, const float volume)
    {
        if (!std::isfinite(volume))
        {
            report(Severity::Warning, "setBusVolume: the volume is not finite");
        }
        else if (bus.index >= busCount_)
        {
            report(Severity::Warning, "setBusVolume: bus " + std::to_string(bus.index) + " is not one of the " +
                                          std::to_string(busCount_) + " buses");
        }
        else
        {
            sendControl("setBusVolume", SetBusVolume{bus.index, volume});
        }
    }

    void DeviceImpl::setMasterVolume(const float volume)
    {
        if (!std::isfinite(volume))
        {
            report(Severity::Warning, "setMasterVolume: the volume is not finite");
        }
        else
        {
            sendControl("setMasterVolume", SetMasterVolume{volume});
        }
    }

    void DeviceImpl::update()
    {
        worker_->runCompleted();
        banks_.retryReleases();

        // Before the events, so a stream whose bank is released below is still reported.
        banks_.takeStreamFailures(
            [this](const Handle<Sound>, const size_t entryIndex, const std::string &reason)
            {
                report(Severity::Warning,
                       "update: the stream of bank entry " + std::to_string(entryIndex) + " ended early: " + reason);
            });

        MixerEvent event;
        while (mixer_.receive(event))
        {
            std::visit([this](const auto &alternative) { handle(alternative); }, event);
        }

        if (const uint64_t underruns = mixer_.underrunCount(); underruns > underruns_)
        {
            report(Severity::Warning, "update: streamed sounds underran " + std::to_string(underruns - underruns_) +
                                          " time(s) since the last update");
            underruns_ = underruns;
        }

        for (const BackendNotice notice : backend_->takeNotices())
        {
            handle(notice);
        }
    }

    void DeviceImpl::sendControl(const std::string_view call, const MixerCommand &command)
    {
        if (!mixer_.send(command))
        {
            report(Severity::Warning, std::string(call) + ": the mixer's command queue is full");
        }
    }

    void DeviceImpl::report(const Severity severity, const std::string_view message) const
    {
        if (sink_)
        {
            sink_(severity, message);
        }
    }

    void DeviceImpl::handle(const VoiceEnded &ended)
    {
        (void)voices_.remove(ended.voice);
    }

    void DeviceImpl::handle(const BankReleased &released)
    {
        banks_.onBankReleased(released.bankId);
    }

    void DeviceImpl::handle(const BackendNotice notice)
    {
        switch (notice)
        {
        case BackendNotice::Rerouted:
            report(Severity::Warning, "update: the output was rerouted to the new default device");
            break;
        case BackendNotice::Stopped:
            if (const auto started = backend_->start(render_); !started)
            {
                report(Severity::Error, "update: restarting the output the system stopped failed: " +
                                            started.error().message);
            }
            break;
        }
    }
} // namespace ngen::audio
