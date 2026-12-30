# RHI Vulkan context — Spec

> - **Template:** v1 · **ID:** rhi-vulkan-context
> - **Status:** built
> - **Blocked by:** [RHI descriptions](../../rhi/descriptions/descriptions.md), [Core](../../../../../core/documents/specs/core.md), [Platform](../../../../../platform/documents/specs/platform.md)
> - **Background (not needed to build):** Feature: [RHI Vulkan backend](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

The Vulkan context is the instance, debug messenger, physical and logical device, queue and memory
allocator a Vulkan device is built on, and the message sink everything is reported through. It
chooses the physical device, the queue family, the depth format and the sample count, and it maps
Vulkan results to `ngen::Error`.

## Scope

**In:**
- Instance creation on Vulkan 1.1, with portability (MoltenVK) and validation.
- Physical device, queue family, depth format and sample count choice; logical device and VMA
  allocator creation.
- Mapping Vulkan results to `ngen::ErrorCode`.
- The platform's surface extension, its presentation check, and surface creation from
  `Win32Handles`, `AndroidHandles` and `AppleHandles`.

**Out (non-goals):**
- Choosing among several GPUs by any rule beyond the one in *Constraints*.
- Swap chains.

## Constraints and key decisions

- It is internal to `ngen_rhi_vulkan` (under `graphics/rhi_vulkan/source/`), in namespace
  `ngen::rhi::vulkan`.
- The instance requests API version 1.1.
- Instance extensions: `VK_KHR_surface` and the one surface extension for the window kind the
  build's platform uses (`VK_KHR_win32_surface`, `VK_KHR_android_surface` or
  `VK_EXT_metal_surface`), only when a window may be attached;
  `VK_KHR_portability_enumeration`, with the enumerate-portability flag, whenever the loader
  offers it; `VK_EXT_debug_utils` when validation is on.
- Device extensions: `VK_KHR_swapchain` when a window may be attached, and
  `VK_KHR_portability_subset` whenever the device offers it.
- With validation on, `VK_LAYER_KHRONOS_validation` is enabled and a debug messenger for
  warnings and errors (general, validation and performance types) is created, and also chained
  into instance creation; each message goes to the sink as `Warning` or `Error`.
- A physical device is suitable when it has a graphics queue family, supports Vulkan 1.1, and,
  when a window may be attached, has the swap chain extension and a graphics family that can
  present. A discrete GPU is preferred over any other suitable device; otherwise the first
  suitable device is used.
- The device has one queue, from one family used for both graphics and presentation, chosen when
  the context is created, because the surface arrives later. When a window may be attached it is
  the first graphics family the platform reports can present: on Windows,
  `vkGetPhysicalDeviceWin32PresentationSupportKHR`; on Android and Apple, any graphics family.
- `fillModeNonSolid`, `shaderSampledImageArrayDynamicIndexing` and
  `shaderStorageBufferArrayDynamicIndexing` are each enabled where the device has them.
- `imageCubeArray` is enabled where the device has it.
- The memory allocator is VMA (VulkanMemoryAllocator, fetched with `FetchContent`, pinned to tag
  `v3.3.0`).
- The depth format is the first of `D32_SFLOAT`, `X8_D24_UNORM_PACK32` and `D16_UNORM` the
  physical device supports, with optimal tiling, both as a depth attachment and for sampling, fixed for the context's life.
- The sample count is the largest that is not above the one asked for and is in both
  `framebufferColorSampleCounts` and `framebufferDepthSampleCounts`, fixed for the context's life.
- Vulkan results map to `ngen::ErrorCode`: incompatible driver, a missing layer, extension or
  feature, and an unsupported format are `Unsupported`; out-of-memory results are
  `OutOfMemory`; device and surface loss are `DeviceLost` and `SurfaceLost`; any other failure is
  `Internal`.

## Modules and interfaces

### VulkanContext  (graphics/rhi_vulkan/source/vulkan_context.h)

Owns the Vulkan objects every other part of the device is created from, and destroys them in
reverse order of creation.

**Interface:**
- `static create(applicationName, enableValidation, windowExpected, MessageSink, sampleCount = 1, validationLayer = VK_LAYER_KHRONOS_validation) → std::expected<std::unique_ptr<VulkanContext>, ngen::Error>`:
  `windowExpected` enables the surface and swap chain extensions and requires a queue family
  that can present; an empty sink is replaced by `makeDefaultMessageSink()`.
- `report(Severity, message)`: sends a message to the sink.
- Accessors for the instance, physical device, device, queue, queue family, allocator, device
  limits, whether a window is expected, the depth format, the sample count and whether `fillModeNonSolid` and
  `imageCubeArray` are available.

**Requirements:**
- `create` with validation requested when the validation layer is not installed returns
  `Unsupported`, saying the layer is missing.
- `create` with no suitable physical device returns `Unsupported`, saying why each device was
  rejected.
- `create` expecting a window on a platform with no surface extension returns `Unsupported`.
- A physical device supporting none of the depth formats fails `create` with `Unsupported`.

### Device selection  (graphics/rhi_vulkan/source/device_selection.h)

The physical device, queue family, depth format and sample count choices, and what a device refuses for want of cube arrays
or of a sample count, as pure functions of what the devices report, so they are tested without a GPU.

**Interface:**
- `choosePhysicalDevice(candidates, windowExpected) → std::expected<DeviceChoice, std::string>`:
  the device and queue family chosen by the rules in *Constraints*, or why each candidate was
  rejected.
- `chooseDepthFormat(supported) → std::optional<DepthFormat>`: the first supported depth format
  in the order of *Constraints*.
- `chooseSampleCount(requested, supported) → uint32_t`: the largest count in `supported` (a
  `VkSampleCountFlags`) that is not above `requested`; 1 when there is none.
- `depthFormatUsable(VkFormatFeatureFlags) → bool`: whether a format with these optimal-tiling features can be
  the depth format.
- `drawableSampleCounts(VkPhysicalDeviceLimits) → VkSampleCountFlags`: the counts in both
  `framebufferColorSampleCounts` and `framebufferDepthSampleCounts`.
- `checkSampleCountSupport(TextureDescription, supported)` and
  `checkSampleCountSupport(std::span<const PipelineTarget>, supported)`, each →
  `std::expected<void, ngen::Error>`: `Unsupported` for a render target, or a pipeline with a `TextureTarget`, of a
  sample count not in `supported`.
- `checkCubeArraySupport(TextureDescription, imageCubeArray)` and
  `checkCubeArraySupport(std::span<const BindGroupLayout>, imageCubeArray)`, each →
  `std::expected<void, ngen::Error>`: without `imageCubeArray`, `Unsupported` for a `TextureCubeArray` texture,
  and for layouts that have one.

**Acceptance:**
- A discrete GPU listed after a suitable integrated one is chosen; with no discrete GPU, the
  first suitable device is; an unsuitable discrete GPU loses to a suitable integrated one.
- With a window expected, the queue family is the first graphics family that can present;
  without one, no swap chain extension or presentation is needed.
- With no candidates at all, the result is an error.
- With 1 and 4 supported, 8 and 4 choose 4, and 2 and 1 choose 1.

### Surface  (graphics/rhi_vulkan/source/surface.h)

What the build's platform needs to present: its surface extension, whether a queue family can
present before a surface exists, and the surface made from a window's native handles.

**Interface:**
- `platformSurfaceExtension() → const char*`: the instance extension for the window kind the
  build's platform uses; `nullptr` on a platform with none.
- `platformCanPresent(VkPhysicalDevice, queueFamily) → bool`: the platform's presentation check
  of *Constraints*.
- `createSurface(VkInstance, const NativeWindow&) → std::expected<VkSurfaceKHR, ngen::Error>`:
  `Unsupported` for a window kind the build's platform does not use.

### Vulkan results  (graphics/rhi_vulkan/source/vulkan_result.h)

Turns a failed Vulkan call into an `ngen::Error`, by the mapping in *Constraints*.

**Interface:**
- `resultName(VkResult) → const char*`: the enumerator's name, e.g. `VK_ERROR_DEVICE_LOST`, or
  `an unknown VkResult` for one it does not name.
- `vulkanError(what, VkResult) → ngen::Error`: the message
  `<what> failed: <result name> (<the result's integer value>)`, with the mapped code.
