// Spec: rhi. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/platform/window.h>
#include <ngen/rhi/command_list.h>
#include <ngen/rhi/descriptions.h>
#include <ngen/rhi/handle.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ngen::rhi
{
    // Up to this many frames are recorded or executing at once.
    constexpr uint32_t kMaxFramesInFlight = 2;

    enum class Severity
    {
        Info,
        Warning,
        Error,
    };

    using MessageSink = std::function<void(Severity, std::string_view)>;

    // Writes warnings and errors to stderr and drops info. Used when a description has no sink.
    MessageSink makeDefaultMessageSink();

    struct DeviceDescription
    {
        std::string applicationName;
        bool enableValidation = false;
        MessageSink messageSink; // empty means makeDefaultMessageSink()
        // The samples per pixel asked for when rendering to the swap chain image: 1, 2, 4 or 8.
        uint32_t sampleCount = 1;
        // What an earlier device's pipelineCacheData() returned, or empty to start with an empty cache. Bytes the device
        // cannot use are no error: it starts with an empty cache, and sends one Info message saying why. One that uses
        // them sends one Info message giving their size.
        std::vector<std::byte> pipelineCache;
    };

    // The interface a graphics backend implements. All calls are made on the thread that created the device.
    class Device
    {
    public:
        Device() = default;
        Device(const Device &) = delete;
        Device &operator=(const Device &) = delete;

        // An implementation waits for the GPU, then frees every resource still alive.
        virtual ~Device() = default;

        [[nodiscard]] virtual std::expected<BufferHandle, ngen::Error> createBuffer(
            const BufferDescription &description) = 0;

        // Copies into the buffer at once; the caller must not write a range a frame in flight is reading.
        [[nodiscard]] virtual std::expected<void, ngen::Error> writeBuffer(BufferHandle buffer, uint64_t offset,
                                                                           std::span<const std::byte> data) = 0;

        [[nodiscard]] virtual std::expected<ShaderHandle, ngen::Error> createShader(
            const ShaderDescription &description) = 0;

        // Unsupported for a pipeline whose layouts have a TextureCubeArray on a device without cube arrays, and for a
        // TextureTarget of a sampleCount that createTexture refuses as one the device cannot draw with.
        [[nodiscard]] virtual std::expected<PipelineHandle, ngen::Error> createPipeline(
            const GraphicsPipelineDescription &description) = 0;

        // The texture starts as transparent black (every byte 0; depth 0 for a Depth one), ready to be sampled.
        // Unsupported for a TextureCubeArray on a device without cube arrays, and for a render target of a sampleCount
        // the device cannot draw with; every device can draw with 1, with 4 and with its own sampleCount().
        [[nodiscard]] virtual std::expected<TextureHandle, ngen::Error> createTexture(
            const TextureDescription &description) = 0;

        // Replaces the whole texture's pixels (textureBytes of them). Waits until the GPU has finished every
        // submitted frame, copies, and returns once the texture holds the new pixels. May be called whether or not
        // a frame is being recorded; that frame sees the new pixels. A null or stale handle or a render target is
        // InvalidArgument and changes nothing.
        [[nodiscard]] virtual std::expected<void, ngen::Error> writeTexture(TextureHandle texture,
                                                                            std::span<const std::byte> pixels) = 0;

        // What the texture was created from; none for a null or stale handle.
        [[nodiscard]] virtual std::optional<TextureDescription> textureDescription(TextureHandle texture) const = 0;

        [[nodiscard]] virtual std::expected<SamplerHandle, ngen::Error> createSampler(
            const SamplerDescription &description) = 0;

        // An immutable group of the given resources, keeping their handles. InvalidArgument naming the binding when
        // an entry names a null or stale handle, its buffer lacks the usage of the binding's kind (Uniform, Storage
        // or Texel), a StorageBuffer's range or whole buffer is above kMaxStorageRange, or a BufferRange's offset, a
        // texel buffer's included, is not a multiple of bufferOffsetAlignment() or the range ends past its buffer's
        // end, a texture's dimension is not its layout binding's, or a texture is a Depth one of more than one sample.
        // May be called while a frame is being recorded, and the group bound later in that frame. Destroying one of its
        // resources leaves the group alive, but binding it afterwards is misuse.
        [[nodiscard]] virtual std::expected<BindGroupHandle, ngen::Error> createBindGroup(
            const BindGroupDescription &description) = 0;

        // Retire the handle at once and free the resource after every frame begun before the call has
        // finished. A null or stale handle is ignored.
        virtual void destroy(BufferHandle buffer) = 0;
        virtual void destroy(ShaderHandle shader) = 0;
        virtual void destroy(PipelineHandle pipeline) = 0;
        virtual void destroy(TextureHandle texture) = 0;
        virtual void destroy(SamplerHandle sampler) = 0;
        virtual void destroy(BindGroupHandle group) = 0;

        // Creates the swap chain; a device holds at most one.
        [[nodiscard]] virtual std::expected<void, ngen::Error> attachWindow(const ngen::platform::NativeWindow &window,
                                                                            ngen::platform::PixelSize size) = 0;

        // The application forwards the window's events. onSuspended while a frame is being recorded takes effect
        // once endFrame has ended that frame. onResumed while a frame is being recorded is misuse: it sends an
        // Error message, returns InvalidArgument and changes nothing.
        virtual void onResized(ngen::platform::PixelSize size) = 0;
        virtual void onSuspended() = 0;
        [[nodiscard]] virtual std::expected<void, ngen::Error> onResumed(const ngen::platform::NativeWindow &window,
                                                                         ngen::platform::PixelSize size) = 0;

        // Waits until a frame slot is free and returns its command list, recording. nullptr (no error) when
        // there is nothing to present to: no window attached, suspended, a 0-sized window or a lost surface.
        // The command list is valid until endFrame.
        [[nodiscard]] virtual std::expected<CommandList *, ngen::Error> beginFrame() = 0;

        // Ends recording, submits and presents. Called only after a beginFrame that returned a command list.
        [[nodiscard]] virtual std::expected<void, ngen::Error> endFrame() = 0;

        // The size of the images being presented, in the display's native orientation; viewports and scissors in a
        // pass to the swap chain are in these image pixels. {0, 0} with no swap chain.
        [[nodiscard]] virtual ngen::platform::PixelSize swapChainSize() const = 0;

        // The swap chain's transform: the rotation content must be drawn with. Identity with no swap chain.
        // This and swapChainWindowSize() change only when the swap chain is created or recreated, and a
        // CommandList from beginFrame records for the values they return during that frame.
        [[nodiscard]] virtual SurfaceTransform swapChainTransform() const = 0;

        // The swap chain's size in window orientation: swapChainSize() with width and height exchanged when
        // the transform is Rotate90 or Rotate270, else equal to it; {0, 0} with no swap chain.
        [[nodiscard]] virtual ngen::platform::PixelSize swapChainWindowSize() const = 0;

        // The device's depth format, of the depth image and of Depth textures, chosen when the device is created and
        // fixed for its life. While a swap chain exists the device owns one depth image of swapChainSize(), created,
        // recreated and destroyed with the swap chain and used by every frame. It is the only depth image the device
        // makes for itself.
        [[nodiscard]] virtual DepthFormat depthFormat() const = 0;

        // The samples per pixel the swap chain image is rendered with, chosen when the device is created and fixed
        // for its life: the largest count the GPU supports that is not above the one asked for. Above 1, the depth
        // image has the same count, and the device owns one multisampled colour image of swapChainSize() beside it.
        // In a pass to the swap chain, rendering goes to that image, the load and store ops apply to it, and a pass
        // that Stores also resolves it into the swap chain image when the pass ends. Commands and tracked states are
        // the same at every count.
        [[nodiscard]] virtual uint32_t sampleCount() const = 0;

        // The device's pipeline cache, for a later device's DeviceDescription. The bytes are opaque, and are used only
        // by a device on the same GPU and driver.
        [[nodiscard]] virtual std::expected<std::vector<std::byte>, ngen::Error> pipelineCacheData() const = 0;

        // Blocks until the GPU has finished all submitted work.
        virtual void waitIdle() = 0;

        // What a BufferRange's offset is a multiple of: a power of two, at most 256, fixed for the device's life, and
        // the same for every kind of binding.
        [[nodiscard]] virtual uint32_t bufferOffsetAlignment() const = 0;

        // How many beginFrame calls have returned a command list.
        [[nodiscard]] virtual uint64_t framesBegun() const = 0;

        // How many of those frames, counted from the first, the device knows the GPU has finished: a buffer range
        // last used while framesBegun() was n has no reader left once this is at least n. It never counts the frame
        // being recorded or one the GPU may still be executing, and never decreases. It is brought up to date by each
        // beginFrame and waitIdle at least, and between them may be behind the GPU. When beginFrame returns a command
        // list it is at least framesBegun() - kMaxFramesInFlight, and after waitIdle on a device that is not lost it
        // counts every frame that has ended. A frame whose endFrame failed is counted like any other: once the GPU has
        // finished whatever of it was submitted, and every frame before it.
        [[nodiscard]] virtual uint64_t framesFinished() const = 0;
    };
} // namespace ngen::rhi
