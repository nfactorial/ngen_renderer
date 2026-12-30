// Spec: audio-example. Behaviour changes go through it.
#include <ngen/audio/audio_device.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <conio.h>
#else
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace
{
    using namespace ngen::audio;

    constexpr BusId kMusicBus{0};
    constexpr BusId kSfxBus{1};

    constexpr float kOrbitPeriodSeconds = 8.0F;
    constexpr float kRadiusStep = 1.25F;
    constexpr float kMinRadius = 1.0F;
    constexpr float kMaxRadius = 40.0F;
    constexpr float kTwoPi = 6.28318530717958647692F;

    // Angle 0 is straight ahead (-z), increasing towards the listener's right (+x).
    Vec3 orbitPosition(const float radius, const float angle)
    {
        return {radius * std::sin(angle), 0.0F, -radius * std::cos(angle)};
    }

    // Reads keys without Enter and restores the terminal on exit.
    class Console
    {
    public:
        Console(const Console &) = delete;
        Console &operator=(const Console &) = delete;

#ifdef _WIN32
        Console() = default;

        std::optional<char> readKey()
        {
            if (_kbhit() == 0)
            {
                return std::nullopt;
            }
            return static_cast<char>(_getch());
        }
#else
        Console()
        {
            if (tcgetattr(STDIN_FILENO, &saved_) == 0)
            {
                termios raw = saved_;
                raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO);
                raw.c_cc[VMIN] = 0;
                raw.c_cc[VTIME] = 0;
                changed_ = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
            }
        }

        ~Console()
        {
            if (changed_)
            {
                tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
            }
        }

        std::optional<char> readKey()
        {
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(STDIN_FILENO, &fds);
            timeval none{0, 0};
            if (select(STDIN_FILENO + 1, &fds, nullptr, nullptr, &none) <= 0)
            {
                return std::nullopt;
            }
            char key = 0;
            if (read(STDIN_FILENO, &key, 1) != 1)
            {
                return std::nullopt;
            }
            return key;
        }

    private:
        termios saved_{};
        bool changed_ = false;
#endif
    };

    std::optional<std::vector<std::byte>> readFile(const std::string &path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            return std::nullopt;
        }
        const std::vector<char> chars((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        std::vector<std::byte> bytes(chars.size());
        for (size_t i = 0; i < chars.size(); ++i)
        {
            bytes[i] = static_cast<std::byte>(chars[i]);
        }
        return bytes;
    }

    void printSink(const Severity severity, const std::string_view message)
    {
        std::cerr << (severity == Severity::Error ? "error: " : "warning: ") << message << '\n';
    }

    int run(const std::string &musicPath, const std::string &effectPath)
    {
        // The bytes outlive the device: a streamed entry reads its memory until the bank is unloaded.
        const auto music = readFile(musicPath);
        if (!music)
        {
            std::cerr << "first_sounds: cannot read " << musicPath << '\n';
            return 1;
        }
        const auto effect = readFile(effectPath);
        if (!effect)
        {
            std::cerr << "first_sounds: cannot read " << effectPath << '\n';
            return 1;
        }

        AudioDeviceDesc desc;
        desc.buses = {"Music", "SFX"};
        desc.messageSink = printSink;
        auto device = AudioDevice::create(desc);
        if (!device)
        {
            std::cerr << "first_sounds: " << device.error().message << '\n';
            return 1;
        }

        std::vector<BankEntry> entries(2);
        entries[0].source = std::span<const std::byte>(*music);
        entries[0].format = SoundFormat::OggVorbis;
        entries[0].streamed = true;
        entries[0].bus = kMusicBus;
        entries[0].looping = true;
        entries[1].source = std::span<const std::byte>(*effect);
        entries[1].format = SoundFormat::Wav;
        entries[1].bus = kSfxBus;
        entries[1].maxConcurrent = 8;
        entries[1].onLimit = LimitPolicy::StopOldest;

        const auto load = device->loadBank(entries);
        if (!load)
        {
            std::cerr << "first_sounds: " << load.error().message << '\n';
            return 1;
        }

        for (;;)
        {
            device->update();
            const auto state = device->bankState(load->bank);
            if (!state)
            {
                std::cerr << "first_sounds: loading failed: " << state.error().message << '\n';
                return 1;
            }
            if (*state == BankState::Ready)
            {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // Spatial with the default distances, in front of the default listener at the origin.
        float radius = 1.0F;
        PlayParams musicParams;
        musicParams.spatial = SpatialParams{.position = orbitPosition(radius, 0.0F)};
        const auto musicVoice = device->play(load->sounds[0], musicParams);
        std::cout << "space: play the effect, m: mute or unmute the music, o: start or stop the orbit, "
                     "+/-: widen or narrow the orbit, q: quit\n";

        Console console;
        bool musicMuted = false;
        bool orbiting = false;
        float orbitSeconds = 0.0F;
        auto lastLoop = std::chrono::steady_clock::now();
        for (;;)
        {
            const auto now = std::chrono::steady_clock::now();
            if (orbiting)
            {
                orbitSeconds += std::chrono::duration<float>(now - lastLoop).count();
            }
            lastLoop = now;

            bool moved = orbiting;
            while (const auto key = console.readKey())
            {
                if (*key == 'q')
                {
                    return 0;
                }
                if (*key == ' ')
                {
                    device->play(load->sounds[1]);
                }
                else if (*key == 'm')
                {
                    musicMuted = !musicMuted;
                    device->setBusVolume(kMusicBus, musicMuted ? 0.0F : 1.0F);
                }
                else if (*key == 'o')
                {
                    orbiting = !orbiting;
                }
                else if (*key == '+' || *key == '=' || *key == '-')
                {
                    const float factor = *key == '-' ? 1.0F / kRadiusStep : kRadiusStep;
                    radius = std::clamp(radius * factor, kMinRadius, kMaxRadius);
                    moved = true;
                }
            }
            if (moved)
            {
                device->setPosition(musicVoice, orbitPosition(radius, kTwoPi * orbitSeconds / kOrbitPeriodSeconds));
            }
            device->update();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
} // namespace

int main(const int argc, char **argv)
{
    if (argc != 3)
    {
        std::cerr << "usage: first_sounds <music.ogg> <effect.wav>\n";
        return 1;
    }
    return run(argv[1], argv[2]);
}
